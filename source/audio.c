#include "audio.h"

#include <3ds.h>
#include <string.h>

#include "sound.h"
#include "textutil.h"
#include "worker.h"

#define CHANNEL          0
#define BUFFER_COUNT     8
#define BUFFER_FRAMES    4096      /* about 93 ms at 44.1 kHz; eight are queued: enough for a slow SD card */
#define FILL_FIRST       2         /* buffers filled at once; the rest one at a time, leaving the screens time to draw */
#define PACE_FROM        3         /* with this many queued (about 280 ms) there is no hurry: ... */
#define PACE_MS          30        /* ... one more at most every 30 ms. This thread goes before the screens' */
#define OPEN_NEXT_AFTER_MS 1500    /* into a song, when the next one is opened: not while songs are being skipped */
#define THREAD_STACK     (128 * 1024)
#define PATH_MAX_LEN     768

typedef enum {
    COMMAND_NONE,
    COMMAND_PLAY,
    COMMAND_STOP
} Command;

typedef struct {
    ndspWaveBuf wave;
    int16_t    *samples;
    uint64_t    start_frame;  /* position of its first frame in the song */
    unsigned    request;      /* the song it belongs to (two can be queued around a change of song) */
} Buffer;

/* Shared between the main thread and the audio thread; guarded by s_lock. */
static LightLock   s_lock;
static LightEvent  s_wake;
static Thread      s_thread;
static bool        s_ready;
static bool        s_quit;
static Command     s_command;
static char        s_command_path[PATH_MAX_LEN];
static AudioFormat s_command_format;
static bool        s_paused;        /* what the listener wants, applied to every song */
static unsigned    s_next_request;    /* the song commands and seeks are about */
static unsigned    s_request_counter; /* numbers for audio_play and audio_set_next */
static bool        s_seek_pending;
static uint32_t    s_seek_ms;
static unsigned    s_seek_request;    /* the song the seek was asked for */
static AudioStatus s_status;
static uint64_t    s_last_position;

/* The song to follow the current one without a gap (audio_set_next), guarded by s_lock. */
static char        s_next_path[PATH_MAX_LEN];
static AudioFormat s_next_format;
static unsigned    s_next_id;
static unsigned    s_next_generation;   /* changes whenever the next song changes */
static bool        s_pending_open;      /* the next song's file is open */

/* Owned by the audio thread (and read under the lock where noted). */
static Buffer      s_buffers[BUFFER_COUNT];
static Decoder    *s_decoder;
static DecoderInfo s_info;
static uint64_t    s_submitted;   /* frames queued so far (under lock) */
static bool        s_decoded_all;
static unsigned    s_feed_request;   /* the song being decoded into the buffers */
static uint32_t    s_feed_duration;
static uint64_t    s_song_began;     /* when this song's sound was set up (osGetTime) */
static Equalizer   s_equalizer;
static Decoder    *s_pending;        /* the next song, opened ahead */
static DecoderInfo s_pending_info;
static char        s_pending_path[PATH_MAX_LEN];
static unsigned    s_pending_id;
static unsigned    s_pending_generation;
static unsigned    s_tried_generation;  /* the next song that was opened, or couldn't be */

/* The next song being opened on its own thread, so a slow SD card never holds up the sound. */
static struct {
    bool        active;
    char        path[PATH_MAX_LEN];
    AudioFormat format;
    unsigned    id, generation;
    Decoder    *decoder;
} s_opening;

/* Set by the main thread at any time. */
static volatile bool s_even_volume;
static volatile int  s_preset;
static int8_t       s_levels[EQ_BANDS];  /* guarded by s_lock, like the next two */
static Effects      s_effects = { .speed = 100 };
static bool         s_quick;
static EffectsState s_effects_state;     /* audio thread */

/* How long songs take from being asked for to being heard (guarded by s_lock). */
static uint64_t    s_asked_ms;
static uint64_t    s_filled_ms; /* when a buffer was last filled (audio thread) */
static AudioWork   s_work;      /* guarded by s_lock */

static void dsp_frame_callback(void *data)
{
    (void)data;
    LightEvent_Signal(&s_wake);
}

/* ---- Audio thread ------------------------------------------------------------------------- */

static void set_state(AudioState state, DecoderError error)
{
    LightLock_Lock(&s_lock);
    s_status.state = state;
    s_status.error = error;
    LightLock_Unlock(&s_lock);
}

static uint32_t ticks_us(uint64_t ticks)
{
    return (uint32_t)(ticks * 1000000u / SYSCLOCK_ARM11); /* the counter runs at the same speed on every model */
}

static bool s_file_open; /* a song file is open (guarded by s_lock) */

static void close_song(void)
{
    ndspChnWaveBufClear(CHANNEL);
    for (int i = 0; i < BUFFER_COUNT; i++)
        s_buffers[i].wave.status = NDSP_WBUF_FREE;
    decoder_close(s_decoder);
    s_decoder = NULL;
    s_decoded_all = false;
    LightLock_Lock(&s_lock);
    s_file_open = false;
    LightLock_Unlock(&s_lock);
}

/* Whether a file other than the playing song's is open. */
static void set_pending_open(bool open)
{
    LightLock_Lock(&s_lock);
    s_pending_open = open;
    LightLock_Unlock(&s_lock);
}

static void drop_pending(void)
{
    if (!s_pending)
        return;
    decoder_close(s_pending);
    s_pending = NULL;
    set_pending_open(s_opening.active);
}

static void open_job(void *arg)
{
    (void)arg;
    DecoderError error;
    s_opening.decoder = decoder_open(s_opening.path, s_opening.format, &error);
}

/* Takes the next song once its thread has opened it (with `wait`, waits for that); drops it if another is wanted now. */
static void take_opened(bool wait)
{
    if (!s_opening.active)
        return;
    if (wait)
        songs_wait();
    else if (songs_busy())
        return;
    s_opening.active = false;
    LightLock_Lock(&s_lock);
    bool wanted = s_opening.generation == s_next_generation;
    LightLock_Unlock(&s_lock);
    Decoder *decoder = s_opening.decoder;
    s_opening.decoder = NULL;
    if (!wanted) {
        decoder_close(decoder);
        set_pending_open(s_pending != NULL);
        return;
    }
    drop_pending();
    s_tried_generation = s_opening.generation;
    s_pending = decoder; /* NULL: it will fail again when played normally, and be skipped with a message */
    if (decoder) {
        s_pending_info = decoder_info(decoder);
        s_pending_id = s_opening.id;
        s_pending_generation = s_opening.generation;
        text_copy(s_pending_path, sizeof s_pending_path, s_opening.path);
    }
    set_pending_open(decoder != NULL);
}

/* The song at `path`, if it is the one opened (or being opened) ahead. */
static Decoder *opened_ahead(const char *path)
{
    Decoder *decoder = NULL;
    if (s_opening.active && strcmp(s_opening.path, path) == 0) {
        songs_wait();
        s_opening.active = false;
        decoder = s_opening.decoder;
        s_opening.decoder = NULL;
    } else if (s_pending && strcmp(s_pending_path, path) == 0) {
        decoder = s_pending;
        s_pending = NULL;
    }
    drop_pending();
    set_pending_open(s_opening.active);
    return decoder;
}

static uint32_t duration_of(const DecoderInfo *info)
{
    return info->total_frames && info->sample_rate ? (uint32_t)(info->total_frames * 1000u / info->sample_rate) : 0;
}

/* With s_lock held: samples played faster or slower take the pitch with them, like a tape. */
static void apply_speed(void)
{
    if (s_info.sample_rate)
        ndspChnSetRate(CHANNEL, (float)s_info.sample_rate * (float)s_effects.speed / 100.0f);
}

/* Sets the channel up for an open decoder and makes it the playing song. */
static void begin_song(Decoder *decoder, DecoderInfo info, unsigned request)
{
    LightLock_Lock(&s_lock);
    s_file_open = true;
    LightLock_Unlock(&s_lock);

    float mix[12] = { 0 };
    mix[0] = 1.0f;
    mix[1] = 1.0f;
    ndspChnReset(CHANNEL);
    ndspChnSetInterp(CHANNEL, NDSP_INTERP_POLYPHASE);
    ndspChnSetFormat(CHANNEL, info.channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    ndspChnSetMix(CHANNEL, mix);

    LightLock_Lock(&s_lock);
    s_decoder = decoder;
    s_info = info;
    apply_speed();
    effects_reset(&s_effects_state);
    s_submitted = 0;
    s_last_position = 0;
    s_decoded_all = false;
    s_feed_request = request;
    s_feed_duration = duration_of(&info);
    s_next_request = request;
    s_song_began = osGetTime();
    ndspChnSetPaused(CHANNEL, s_paused); /* under the lock, so a pause pressed meanwhile isn't lost */
    s_status.request = request;
    s_status.state = AUDIO_PLAYING;
    s_status.error = DECODER_OK;
    s_status.paused = s_paused;
    s_status.position_ms = 0;
    s_status.duration_ms = s_feed_duration;
    LightLock_Unlock(&s_lock);
}

static void open_song(const char *path, AudioFormat format, unsigned request)
{
    close_song();

    DecoderError error = DECODER_OK;
    Decoder *decoder = opened_ahead(path);
    if (!decoder) {
        uint64_t began = svcGetSystemTick();
        decoder = decoder_open(path, format, &error);
        uint32_t took = ticks_us(svcGetSystemTick() - began);
        LightLock_Lock(&s_lock);
        s_work.opened++;
        s_work.opened_us += took;
        if (took > s_work.open_worst_us)
            s_work.open_worst_us = took;
        LightLock_Unlock(&s_lock);
    }
    if (!decoder) {
        set_state(AUDIO_FAILED, error);
        return;
    }
    begin_song(decoder, decoder_info(decoder), request);
}

/*
 * Opens the next song ahead of time, so it starts at once when this one ends
 * or Next is pressed. It is kept until it is needed or the app picks another.
 * With `wait`, returns once it is open.
 */
static void prepare_next(bool wait)
{
    take_opened(wait);
    if (s_opening.active)
        return; /* one at a time */
    LightLock_Lock(&s_lock);
    unsigned generation = s_next_generation;
    s_opening.id = s_next_id;
    s_opening.format = s_next_format;
    memcpy(s_opening.path, s_next_path, sizeof s_opening.path);
    LightLock_Unlock(&s_lock);
    if (s_tried_generation == generation)
        return;
    drop_pending();
    if (!s_opening.path[0]) {
        s_tried_generation = generation;
        return;
    }
    s_opening.generation = generation;
    s_opening.decoder = NULL;
    s_opening.active = true;
    set_pending_open(true);
    if (!songs_start(open_job, NULL)) {
        open_job(NULL); /* no thread: open it here */
        wait = true;
    }
    if (wait)
        take_opened(true);
}

/*
 * The current song is fully decoded: when the next one has the same sample
 * rate and channels, it continues straight into the same queue (no gap).
 */
static bool continue_gapless(void)
{
    if (decoder_failed(s_decoder) || s_submitted == 0)
        return false;
    prepare_next(true);
    if (!s_pending || s_pending_info.sample_rate != s_info.sample_rate ||
        s_pending_info.channels != s_info.channels)
        return false;
    decoder_close(s_decoder);
    LightLock_Lock(&s_lock);
    s_decoder = s_pending;
    s_info = s_pending_info;
    s_submitted = 0;
    s_feed_request = s_pending_id;
    s_feed_duration = duration_of(&s_pending_info);
    s_next_request = s_pending_id;   /* seeks from now on are for the new song */
    s_pending_open = false;
    LightLock_Unlock(&s_lock);
    s_pending = NULL;
    s_decoded_all = false;
    s_song_began = osGetTime();
    return true;
}

/* Jumps within the open song: drop what is queued and continue from the new spot. */
static void seek_song(uint32_t ms)
{
    if (!s_decoder || !s_info.sample_rate)
        return;
    uint64_t frame = (uint64_t)ms * s_info.sample_rate / 1000u;
    ndspChnWaveBufClear(CHANNEL);
    for (int i = 0; i < BUFFER_COUNT; i++)
        s_buffers[i].wave.status = NDSP_WBUF_FREE;
    decoder_seek(s_decoder, frame);
    effects_reset(&s_effects_state);
    s_decoded_all = false;

    LightLock_Lock(&s_lock);
    s_submitted = frame;
    s_last_position = frame;
    s_status.position_ms = ms;
    LightLock_Unlock(&s_lock);
}

/* Refills every finished buffer, and notices when the song has played out. */
static void feed(void)
{
    if (!s_decoder)
        return;

    int queued = 0;
    for (int i = 0; i < BUFFER_COUNT; i++)
        if (s_buffers[i].wave.status == NDSP_WBUF_QUEUED || s_buffers[i].wave.status == NDSP_WBUF_PLAYING)
            queued++;
    bool busy = queued > 0;
    int filled = 0;
    LightLock_Lock(&s_lock);
    int most = s_quick ? (s_effects.speed > 100 ? 5 : 3) : BUFFER_COUNT;
    LightLock_Unlock(&s_lock);
    for (int i = 0; i < BUFFER_COUNT; i++) {
        Buffer *b = &s_buffers[i];
        if (b->wave.status == NDSP_WBUF_QUEUED || b->wave.status == NDSP_WBUF_PLAYING)
            continue;
        if (s_decoded_all || (filled > 0 && queued + filled >= FILL_FIRST))
            break; /* the rest on the next calls, 5 ms apart */
        if (queued + filled >= most)
            break;
        if (queued + filled >= PACE_FROM && osGetTime() - s_filled_ms < PACE_MS)
            break;

        uint64_t began = svcGetSystemTick();
        size_t frames = decoder_read(s_decoder, b->samples, BUFFER_FRAMES);
        if (frames == 0) {
            s_decoded_all = true;
            if (!continue_gapless())
                continue;
            frames = decoder_read(s_decoder, b->samples, BUFFER_FRAMES);
            if (frames == 0) {
                s_decoded_all = true;
                continue;
            }
        }
        LightLock_Lock(&s_lock);
        int8_t levels[EQ_BANDS];
        memcpy(levels, s_levels, sizeof levels);
        Effects effects = s_effects;
        LightLock_Unlock(&s_lock);
        equalizer_set(&s_equalizer, s_preset, levels, s_info.sample_rate);
        sound_process(&s_equalizer, s_even_volume ? s_info.gain : 1.0f, b->samples, frames, s_info.channels);
        effects_process(&s_effects_state, &effects, b->samples, frames, s_info.channels, s_info.sample_rate);
        DSP_FlushDataCache(b->samples, (u32)(frames * s_info.channels * sizeof(int16_t)));
        b->wave.nsamples = (u32)frames;
        b->wave.looping = false;
        uint32_t took = ticks_us(svcGetSystemTick() - began);
        s_filled_ms = osGetTime();

        LightLock_Lock(&s_lock);
        b->start_frame = s_submitted;
        b->request = s_feed_request;
        s_submitted += frames;
        s_work.buffers++;
        s_work.buffers_us += took;
        if (took > s_work.buffer_worst_us)
            s_work.buffer_worst_us = took;
        if (s_asked_ms) {
            s_status.start_ms = (uint32_t)(osGetTime() - s_asked_ms) + 1; /* the first sound of a song asked for */
            s_asked_ms = 0;
        }
        LightLock_Unlock(&s_lock);

        ndspChnWaveBufAdd(CHANNEL, &b->wave);
        busy = true;
        filled++;
    }
    if (filled == 0 && !s_decoded_all && osGetTime() - s_song_began >= OPEN_NEXT_AFTER_MS)
        prepare_next(false);

    if (s_decoded_all && !busy) {
        bool failed = decoder_failed(s_decoder);
        bool nothing_played = s_submitted == 0;
        /* A next song in another format starts as soon as this one has played out. */
        if (!failed && !nothing_played) {
            prepare_next(true);
            if (s_pending) {
                Decoder *next = s_pending;
                DecoderInfo info = s_pending_info;
                unsigned id = s_pending_id;
                s_pending = NULL;
                LightLock_Lock(&s_lock);
                s_pending_open = false;
                LightLock_Unlock(&s_lock);
                close_song();
                begin_song(next, info, id);
                feed();
                return;
            }
        }
        close_song();
        if (failed || nothing_played)
            set_state(AUDIO_FAILED, DECODER_ERR_FORMAT);
        else
            set_state(AUDIO_ENDED, DECODER_OK);
    }
}

static void audio_thread(void *arg)
{
    (void)arg;
    char path[PATH_MAX_LEN];

    for (;;) {
        LightEvent_Wait(&s_wake);

        LightLock_Lock(&s_lock);
        bool quit = s_quit;
        Command command = s_command;
        AudioFormat format = s_command_format;
        unsigned request = s_next_request;
        if (command == COMMAND_PLAY)
            memcpy(path, s_command_path, sizeof path);
        s_command = COMMAND_NONE;
        if (command != COMMAND_NONE) {
            s_status.request = request;
            s_status.state = command == COMMAND_PLAY ? AUDIO_LOADING : AUDIO_IDLE;
            s_status.position_ms = 0;
            s_status.duration_ms = 0;
            s_status.error = DECODER_OK;
        }
        bool seek = s_seek_pending;
        uint32_t seek_ms = s_seek_ms;
        unsigned seek_request = s_seek_request;
        s_seek_pending = false;
        bool next_changed = s_pending && s_pending_generation != s_next_generation;
        LightLock_Unlock(&s_lock);
        if (next_changed && command != COMMAND_PLAY)
            drop_pending();
        if (command == COMMAND_NONE)
            take_opened(false);

        if (quit)
            break;
        if (command == COMMAND_PLAY) {
            open_song(path, format, request);
        } else if (command == COMMAND_STOP) {
            close_song();
            take_opened(true);
            drop_pending();
        }
        if (seek && seek_request == request)
            seek_song(seek_ms);
        feed();
    }
    close_song();
    take_opened(true);
    drop_pending();
}

/* ---- Main-thread interface ------------------------------------------------------------------- */

bool audio_init(void)
{
    if (s_ready)
        return true;
    if (R_FAILED(ndspInit()))
        return false;

    for (int i = 0; i < BUFFER_COUNT; i++) {
        memset(&s_buffers[i], 0, sizeof s_buffers[i]);
        s_buffers[i].samples = linearAlloc(BUFFER_FRAMES * 2 * sizeof(int16_t));
        if (!s_buffers[i].samples) {
            for (int k = 0; k < i; k++)
                linearFree(s_buffers[k].samples);
            ndspExit();
            return false;
        }
        s_buffers[i].wave.data_vaddr = s_buffers[i].samples;
    }

    LightLock_Init(&s_lock);
    LightEvent_Init(&s_wake, RESET_ONESHOT);
    memset(&s_status, 0, sizeof s_status);
    s_quit = false;
    s_command = COMMAND_NONE;

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetCallback(dsp_frame_callback, NULL);

    /* Slightly higher priority than the interface, on the application core. */
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    priority = priority > 0x19 ? priority - 1 : 0x18;
    s_thread = threadCreate(audio_thread, NULL, THREAD_STACK, priority, -2, false);
    if (!s_thread) {
        ndspSetCallback(NULL, NULL);
        for (int i = 0; i < BUFFER_COUNT; i++)
            linearFree(s_buffers[i].samples);
        ndspExit();
        return false;
    }
    s_ready = true;
    return true;
}

void audio_exit(void)
{
    if (!s_ready)
        return;
    LightLock_Lock(&s_lock);
    s_quit = true;
    LightLock_Unlock(&s_lock);
    LightEvent_Signal(&s_wake);
    threadJoin(s_thread, U64_MAX);
    threadFree(s_thread);
    ndspSetCallback(NULL, NULL);
    ndspChnReset(CHANNEL);
    for (int i = 0; i < BUFFER_COUNT; i++)
        linearFree(s_buffers[i].samples);
    ndspExit();
    s_ready = false;
}

unsigned audio_play(const char *path, AudioFormat format, bool paused)
{
    if (!s_ready)
        return 0;
    LightLock_Lock(&s_lock);
    unsigned request = ++s_request_counter;
    s_next_request = request;
    s_next_path[0] = '\0'; /* a new song: the app says again what follows it */
    s_next_generation++;
    s_command = COMMAND_PLAY;
    text_copy(s_command_path, sizeof s_command_path, path);
    s_command_format = format;
    s_paused = paused;
    s_status.paused = paused;
    s_asked_ms = osGetTime();
    s_status.start_ms = 0;
    LightLock_Unlock(&s_lock);
    LightEvent_Signal(&s_wake);
    return request;
}

AudioWork audio_work(void)
{
    if (!s_ready)
        return s_work; /* the thread has ended (the timing file is written after it) or never ran */
    LightLock_Lock(&s_lock);
    AudioWork work = s_work;
    LightLock_Unlock(&s_lock);
    return work;
}

void audio_set_paused(bool paused)
{
    if (!s_ready)
        return;
    LightLock_Lock(&s_lock);
    s_paused = paused;
    s_status.paused = paused;
    ndspChnSetPaused(CHANNEL, paused);
    LightLock_Unlock(&s_lock);
}

void audio_seek(uint32_t position_ms)
{
    if (!s_ready)
        return;
    LightLock_Lock(&s_lock);
    s_seek_pending = true;
    s_seek_ms = position_ms;
    s_seek_request = s_next_request;
    LightLock_Unlock(&s_lock);
    LightEvent_Signal(&s_wake);
}

void audio_set_volume(float volume)
{
    if (!s_ready)
        return;
    ndspSetMasterVol(volume < 0.0f ? 0.0f : (volume > 1.0f ? 1.0f : volume));
}

void audio_set_sound(bool even_volume, int equalizer, const int8_t *levels)
{
    decoder_read_loudness(even_volume);
    if (s_ready)
        LightLock_Lock(&s_lock);
    s_even_volume = even_volume;
    s_preset = equalizer;
    memcpy(s_levels, levels, sizeof s_levels);
    if (s_ready)
        LightLock_Unlock(&s_lock);
}

void audio_set_effects(const Effects *effects)
{
    if (!s_ready)
        return;
    LightLock_Lock(&s_lock);
    s_effects = *effects;
    if (s_effects.speed < SPEED_MIN || s_effects.speed > SPEED_MAX)
        s_effects.speed = 100;
    apply_speed();
    LightLock_Unlock(&s_lock);
}

void audio_set_quick(bool quick)
{
    if (!s_ready)
        return;
    LightLock_Lock(&s_lock);
    s_quick = quick;
    LightLock_Unlock(&s_lock);
}

static void audio_stop(void)
{
    if (!s_ready)
        return;
    LightLock_Lock(&s_lock);
    s_next_request = ++s_request_counter;
    s_next_path[0] = '\0';
    s_next_generation++;
    s_command = COMMAND_STOP;
    LightLock_Unlock(&s_lock);
    LightEvent_Signal(&s_wake);
}

bool audio_release_file(void)
{
    if (!s_ready)
        return true;
    audio_stop();
    for (int i = 0; i < 200; i++) {
        LightLock_Lock(&s_lock);
        bool open = s_file_open || s_pending_open || s_command != COMMAND_NONE;
        LightLock_Unlock(&s_lock);
        if (!open)
            return true;
        svcSleepThread(5 * 1000 * 1000LL); /* 5 ms */
    }
    return false;
}

int audio_get_samples(int16_t *out, int count, int *sample_rate)
{
    if (!s_ready || count <= 0)
        return 0;
    int got = 0;
    LightLock_Lock(&s_lock);
    if (s_status.state == AUDIO_PLAYING && s_info.sample_rate && !s_paused) {
        *sample_rate = (int)(s_info.sample_rate * (unsigned)s_effects.speed / 100u); /* as it is heard */
        int channels = s_info.channels == 2 ? 2 : 1;
        u16 sequence = ndspChnGetWaveBufSeq(CHANNEL);
        const Buffer *b = NULL;
        for (int i = 0; i < BUFFER_COUNT && !b; i++) {
            if (s_buffers[i].wave.sequence_id == sequence && s_buffers[i].wave.status == NDSP_WBUF_PLAYING)
                b = &s_buffers[i];
        }
        uint32_t pos = b ? ndspChnGetSamplePos(CHANNEL) : 0;
        /* From the play position onward, through the buffers queued after it (same song). */
        while (b && got < count) {
            uint32_t frames = b->wave.nsamples;
            for (; pos < frames && got < count; pos++) {
                const int16_t *f = b->samples + (size_t)pos * (size_t)channels;
                out[got++] = channels == 2 ? (int16_t)(((int)f[0] + (int)f[1]) / 2) : f[0];
            }
            uint64_t next_start = b->start_frame + frames;
            unsigned request = b->request;
            const Buffer *next = NULL;
            for (int i = 0; i < BUFFER_COUNT && !next; i++) {
                const Buffer *c = &s_buffers[i];
                if (c->request == request && c->start_frame == next_start &&
                    (c->wave.status == NDSP_WBUF_QUEUED || c->wave.status == NDSP_WBUF_PLAYING))
                    next = c;
            }
            b = next;
            pos = 0;
        }
    }
    LightLock_Unlock(&s_lock);
    return got;
}

bool audio_forget_next(void)
{
    if (!s_ready)
        return true;
    audio_set_next(NULL, AUDIO_NONE);
    for (int i = 0; i < 200; i++) {
        LightLock_Lock(&s_lock);
        bool open = s_pending_open;
        LightLock_Unlock(&s_lock);
        if (!open)
            return true;
        svcSleepThread(5 * 1000 * 1000LL);
    }
    return false;
}

unsigned audio_set_next(const char *path, AudioFormat format)
{
    if (!s_ready)
        return 0;
    LightLock_Lock(&s_lock);
    unsigned id = 0;
    if (path && path[0]) {
        id = ++s_request_counter;
        text_copy(s_next_path, sizeof s_next_path, path);
        s_next_format = format;
    } else {
        s_next_path[0] = '\0';
    }
    s_next_id = id;
    s_next_generation++;
    LightLock_Unlock(&s_lock);
    LightEvent_Signal(&s_wake);
    return id;
}

void audio_get_status(AudioStatus *out)
{
    if (!s_ready) {
        memset(out, 0, sizeof *out);
        return;
    }
    LightLock_Lock(&s_lock);
    *out = s_status;
    if (s_status.state == AUDIO_PLAYING && s_info.sample_rate) {
        /* The buffer the DSP is on tells where in the song we are. */
        u16 sequence = ndspChnGetWaveBufSeq(CHANNEL);
        for (int i = 0; i < BUFFER_COUNT; i++) {
            const Buffer *b = &s_buffers[i];
            if (b->wave.sequence_id == sequence && b->wave.status == NDSP_WBUF_PLAYING) {
                if (b->request != s_status.request && b->request == s_feed_request) {
                    /* The next song has started (without a gap). */
                    s_status.request = b->request;
                    s_status.duration_ms = s_feed_duration;
                    out->request = b->request;
                    out->duration_ms = s_feed_duration;
                }
                s_last_position = b->start_frame + ndspChnGetSamplePos(CHANNEL);
                break;
            }
        }
        out->position_ms = (uint32_t)(s_last_position * 1000u / s_info.sample_rate);
    }
    LightLock_Unlock(&s_lock);
}
