#ifndef AUDIO_H
#define AUDIO_H

/*
 * Sound output on the 3DS (NDSP), fed by a decoding thread.
 *
 * The main thread asks for a file to be played and reads back a status
 * snapshot each frame; opening and decoding happen on the audio thread so
 * the interface never waits on the SD card.
 */

#include <stdbool.h>
#include <stdint.h>

#include "decoder.h"
#include "effects.h"
#include "formats.h"

typedef enum {
    AUDIO_IDLE,     /* nothing loaded */
    AUDIO_LOADING,  /* opening the file */
    AUDIO_PLAYING,  /* playing or paused (see AudioStatus.paused) */
    AUDIO_ENDED,    /* the song played to the end */
    AUDIO_FAILED    /* the song could not be played; see AudioStatus.error */
} AudioState;

typedef struct {
    AudioState   state;
    unsigned     request;      /* which audio_play() call this describes */
    bool         paused;
    uint32_t     position_ms;
    uint32_t     duration_ms;  /* 0 when unknown */
    DecoderError error;
    uint32_t     start_ms;     /* how long the last song asked for took from audio_play() to its first sound */
} AudioStatus;

/* Starts NDSP. False when sound is unavailable (on hardware: no DSP firmware dump). */
bool audio_init(void);
void audio_exit(void);

/* What the sound thread has done so far, for the timing file. It goes before the screens' drawing. */
typedef struct {
    uint32_t opened, opened_us, open_worst_us;     /* songs that weren't opened ahead */
    uint32_t buffers, buffers_us, buffer_worst_us; /* pieces of sound (about 93 ms each) decoded */
} AudioWork;
AudioWork audio_work(void);

/* Stops whatever is playing and starts `path`. Returns the request number. */
unsigned audio_play(const char *path, AudioFormat format, bool paused);
void     audio_set_paused(bool paused);

/* Jumps to a position in the current song (keeps play/pause). */
void     audio_seek(uint32_t position_ms);
/* Overall output volume, 0.0 to 1.0 (used to fade out for the sleep timer). */
void     audio_set_volume(float volume);

/*
 * Even volume between songs (from the next song opened; off at once) and the
 * equalizer (EqPreset, heard within a second). May be called before audio_init.
 */
void     audio_set_sound(bool even_volume, int equalizer, const int8_t *levels);
/* Effects for fun (effects.h), and the speed. */
void     audio_set_effects(const Effects *effects);
/* While effects or the equalizer are being tried: less sound is made ahead, so changes are heard in a third of a second. */
void     audio_set_quick(bool quick);

/*
 * Names the song that follows the current one (NULL for none). It is opened a
 * moment into the current one, so audio_play starts it at once. When the
 * current song ends, it starts straight away: without any gap when both have
 * the same sample rate and channels. Its AudioStatus.request is the returned
 * number. Starting another song with audio_play forgets it.
 */
unsigned audio_set_next(const char *path, AudioFormat format);
/*
 * Copies up to `count` mono samples of what is being heard now (for
 * visualizers). Returns how many; 0 when nothing is playing.
 */
int      audio_get_samples(int16_t *out, int count, int *sample_rate);

/* Drops the next song and waits until its file is closed. */
bool     audio_forget_next(void);
/* Stops and waits (up to a second) until the song's file is closed, so it can be replaced. */
bool     audio_release_file(void);
void     audio_get_status(AudioStatus *out);

#endif
