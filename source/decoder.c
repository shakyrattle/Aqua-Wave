#include "decoder.h"

#include "m4a.h"
#include "oggopus.h"
#include "sound.h"
#include "tags.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Declarations only; the implementations are compiled in codec_*.c. */
#include "third_party/dr_flac.h"
#include "third_party/dr_mp3.h"
#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_PUSHDATA_API
#include "third_party/stb_vorbis.c"

#define IO_BUFFER_SIZE   (32 * 1024) /* larger reads are much faster on the 3DS SD card */
#define WAV_CHUNK_FRAMES 1024

typedef struct {
    FILE *file;
    long  base; /* where dr_mp3's "start of stream" is in the file */
} Mp3Stream;

struct Decoder {
    AudioFormat  format;
    FILE        *file;
    char        *io_buffer;
    DecoderInfo  info;
    bool         failed;

    /* MP3: dr_mp3 reads through mp3_stream, which can start part-way into the file after a seek */
    drmp3       *mp3;
    Mp3Stream    mp3_stream;
    uint64_t     mp3_data_start;  /* first audio frame after tags (whole-file offsets) */
    uint64_t     mp3_data_end;
    bool         mp3_has_toc;     /* Xing table of contents, for seeking in VBR files */
    unsigned char mp3_toc[100];
    uint64_t     mp3_toc_start;
    uint64_t     mp3_toc_bytes;
    /* FLAC (and the scratch buffer for files with more than two channels) */
    drflac      *flac;
    int16_t     *scratch;
    size_t       scratch_frames;
    /* Ogg Vorbis */
    stb_vorbis  *vorbis;
#ifdef HAVE_OPUS
    OggOpus     *opus;            /* also for .ogg files with Opus inside */
#endif
#ifdef HAVE_AAC
    M4a         *m4a;
#endif
    /* WAV */
    unsigned     wav_format;      /* 1 = integer PCM, 3 = IEEE float */
    unsigned     wav_channels;
    unsigned     wav_bits;
    unsigned     wav_block_align;
    long         wav_data_start;
    uint64_t     wav_data_bytes;
    uint64_t     wav_bytes_left;
    unsigned char *wav_buffer;
};

/* ---- File callbacks shared by dr_mp3 and dr_flac --------------------------------------------- */

static size_t cb_read(void *user, void *out, size_t bytes)
{
    return fread(out, 1, bytes, (FILE *)user);
}

static int seek_whence(int origin_set, int origin_cur, int origin)
{
    return origin == origin_set ? SEEK_SET : (origin == origin_cur ? SEEK_CUR : SEEK_END);
}

static size_t mp3_read(void *user, void *out, size_t bytes)
{
    return fread(out, 1, bytes, ((Mp3Stream *)user)->file);
}

static drmp3_bool32 mp3_seek(void *user, int offset, drmp3_seek_origin origin)
{
    Mp3Stream *stream = user;
    if (origin == DRMP3_SEEK_SET)
        return fseek(stream->file, stream->base + offset, SEEK_SET) == 0;
    return fseek(stream->file, offset, origin == DRMP3_SEEK_CUR ? SEEK_CUR : SEEK_END) == 0;
}

static drmp3_bool32 mp3_tell(void *user, drmp3_int64 *cursor)
{
    Mp3Stream *stream = user;
    long pos = ftell(stream->file);
    if (pos < stream->base)
        return DRMP3_FALSE;
    *cursor = pos - stream->base;
    return DRMP3_TRUE;
}

static drflac_bool32 flac_seek(void *user, int offset, drflac_seek_origin origin)
{
    return fseek((FILE *)user, offset, seek_whence(DRFLAC_SEEK_SET, DRFLAC_SEEK_CUR, origin)) == 0;
}

static drflac_bool32 flac_tell(void *user, drflac_int64 *cursor)
{
    long pos = ftell((FILE *)user);
    if (pos < 0)
        return DRFLAC_FALSE;
    *cursor = pos;
    return DRFLAC_TRUE;
}

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

static unsigned le16(const unsigned char *p)
{
    return (unsigned)(p[1] << 8 | p[0]);
}

/* ---- MP3 ---------------------------------------------------------------------------------- */

/*
 * Estimates the length of a constant-bitrate MP3 without a Xing/Info header
 * from its first frame's bitrate and the size of the audio data.
 */
static uint64_t mp3_estimate_frames(FILE *f, uint64_t data_start, uint64_t data_end)
{
    static const unsigned short k_bitrates[2][3][15] = {
        { /* MPEG-1: layer I, II, III */
            { 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 },
            { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384 },
            { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 } },
        { /* MPEG-2 and 2.5 */
            { 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256 },
            { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 },
            { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 } },
    };
    static const unsigned k_rates[3] = { 44100, 48000, 32000 };

    if (data_end <= data_start || fseek(f, (long)data_start, SEEK_SET) != 0)
        return 0;
    unsigned char buf[4096];
    size_t n = fread(buf, 1, sizeof buf, f);
    for (size_t i = 0; i + 4 <= n; i++) {
        if (buf[i] != 0xFF || (buf[i + 1] & 0xE0) != 0xE0)
            continue;
        unsigned version = (buf[i + 1] >> 3) & 3; /* 0 = 2.5, 2 = 2, 3 = 1 */
        unsigned layer = (buf[i + 1] >> 1) & 3;   /* 1 = III, 2 = II, 3 = I */
        unsigned bitrate_index = buf[i + 2] >> 4;
        unsigned rate_index = (buf[i + 2] >> 2) & 3;
        if (version == 1 || layer == 0 || bitrate_index == 0 || bitrate_index == 15 || rate_index == 3)
            continue;
        unsigned kbps = k_bitrates[version == 3 ? 0 : 1][3 - layer][bitrate_index];
        unsigned rate = k_rates[rate_index] >> (version == 3 ? 0 : (version == 2 ? 1 : 2));
        return (data_end - data_start - i) * 8u * rate / ((uint64_t)kbps * 1000u);
    }
    return 0;
}

/* Reads the Xing/Info header's table of contents, if the first frame has one. */
static void mp3_read_toc(Decoder *d)
{
    FILE *f = d->file;
    unsigned char buf[4096];
    long start = 0;
    if (fseek(f, 0, SEEK_SET) != 0 || fread(buf, 1, 10, f) != 10)
        return;
    if (memcmp(buf, "ID3", 3) == 0) {
        start = 10 + (long)((buf[6] & 0x7F) << 21 | (buf[7] & 0x7F) << 14 | (buf[8] & 0x7F) << 7 | (buf[9] & 0x7F));
        if (buf[5] & 0x10)
            start += 10;
    }
    if (fseek(f, start, SEEK_SET) != 0)
        return;
    size_t n = fread(buf, 1, sizeof buf, f);
    for (size_t i = 0; i + 4 <= n; i++) {
        if (buf[i] != 0xFF || (buf[i + 1] & 0xE0) != 0xE0)
            continue;
        unsigned version = (buf[i + 1] >> 3) & 3;
        unsigned layer = (buf[i + 1] >> 1) & 3;
        if (version == 1 || layer != 1 || (buf[i + 2] >> 4) == 15 || ((buf[i + 2] >> 2) & 3) == 3)
            continue;
        bool mono = ((buf[i + 3] >> 6) & 3) == 3;
        size_t side = version == 3 ? (mono ? 17 : 32) : (mono ? 9 : 17);
        size_t at = i + 4 + side;
        if (at + 8 > n || (memcmp(buf + at, "Xing", 4) != 0 && memcmp(buf + at, "Info", 4) != 0))
            return;
        uint32_t flags = be32(buf + at + 4);
        size_t p = at + 8;
        if (flags & 1)
            p += 4; /* frame count: dr_mp3 reads that one */
        uint64_t bytes = 0;
        if ((flags & 2) && p + 4 <= n) {
            bytes = be32(buf + p);
            p += 4;
        }
        if ((flags & 4) && p + 100 <= n) {
            memcpy(d->mp3_toc, buf + p, 100);
            d->mp3_has_toc = true;
            d->mp3_toc_start = (uint64_t)start + i;
            d->mp3_toc_bytes = bytes;
        }
        return;
    }
}

static bool open_mp3(Decoder *d, DecoderError *error)
{
    d->mp3 = malloc(sizeof *d->mp3);
    if (!d->mp3) {
        *error = DECODER_ERR_MEMORY;
        return false;
    }
    mp3_read_toc(d);
    d->mp3_stream.file = d->file;
    d->mp3_stream.base = 0;
    if (fseek(d->file, 0, SEEK_SET) != 0 ||
        !drmp3_init(d->mp3, mp3_read, mp3_seek, mp3_tell, NULL, &d->mp3_stream, NULL)) {
        free(d->mp3);
        d->mp3 = NULL;
        *error = DECODER_ERR_FORMAT;
        return false;
    }
    d->info.channels = d->mp3->channels > 2 ? 2 : d->mp3->channels;
    d->info.sample_rate = d->mp3->sampleRate;
    d->mp3_data_start = d->mp3->streamStartOffset;
    d->mp3_data_end = d->mp3->streamLength;
    if (d->mp3_has_toc && d->mp3_toc_bytes == 0 && d->mp3_data_end > d->mp3_toc_start)
        d->mp3_toc_bytes = d->mp3_data_end - d->mp3_toc_start;

    if (d->mp3->totalPCMFrameCount != DRMP3_UINT64_MAX) {
        /* The Xing/Info count includes encoder delay and padding, which dr_mp3 trims from its output. */
        uint64_t total = d->mp3->totalPCMFrameCount;
        uint64_t trimmed = (uint64_t)d->mp3->delayInPCMFrames + d->mp3->paddingInPCMFrames;
        d->info.total_frames = trimmed < total ? total - trimmed : total;
    } else {
        long resume = ftell(d->file);
        d->info.total_frames = mp3_estimate_frames(d->file, d->mp3->streamStartOffset, d->mp3->streamLength);
        if (resume < 0 || fseek(d->file, resume, SEEK_SET) != 0) {
            *error = DECODER_ERR_OPEN;
            return false;
        }
    }
    return true;
}

/* ---- FLAC --------------------------------------------------------------------------------- */

static bool open_flac(Decoder *d, DecoderError *error)
{
    d->flac = drflac_open(cb_read, flac_seek, flac_tell, d->file, NULL);
    if (!d->flac) {
        *error = DECODER_ERR_FORMAT;
        return false;
    }
    d->info.channels = d->flac->channels > 2 ? 2 : d->flac->channels;
    d->info.sample_rate = d->flac->sampleRate;
    d->info.total_frames = d->flac->totalPCMFrameCount;
    return true;
}

/* ---- Ogg Vorbis --------------------------------------------------------------------------- */

static bool file_mentions(FILE *f, const char *needle)
{
    unsigned char buf[128];
    if (fseek(f, 0, SEEK_SET) != 0)
        return false;
    size_t n = fread(buf, 1, sizeof buf, f);
    size_t len = strlen(needle);
    for (size_t i = 0; i + len <= n; i++) {
        if (memcmp(buf + i, needle, len) == 0)
            return true;
    }
    return false;
}

#ifdef HAVE_OPUS
static bool open_opus(Decoder *d, DecoderError *error)
{
    d->format = AUDIO_OPUS;
    d->opus = oggopus_open(d->file, &d->info, error);
    return d->opus != NULL;
}
#endif

static bool open_vorbis(Decoder *d, DecoderError *error)
{
#ifdef HAVE_OPUS
    if (file_mentions(d->file, "OpusHead"))
        return open_opus(d, error);
    rewind(d->file);
#endif
    int err = 0;
    d->vorbis = stb_vorbis_open_file(d->file, 0, &err, NULL);
    if (!d->vorbis) {
        *error = file_mentions(d->file, "OpusHead") ? DECODER_ERR_CODEC : DECODER_ERR_FORMAT;
        return false;
    }
    stb_vorbis_info info = stb_vorbis_get_info(d->vorbis);
    d->info.channels = info.channels > 2 ? 2 : (unsigned)info.channels;
    d->info.sample_rate = info.sample_rate;
    d->info.total_frames = stb_vorbis_stream_length_in_samples(d->vorbis);
    return true;
}

/* ---- WAV ---------------------------------------------------------------------------------- */

static bool open_wav(Decoder *d, DecoderError *error)
{
    unsigned char h[12];
    if (fread(h, 1, 12, d->file) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0) {
        *error = DECODER_ERR_FORMAT;
        return false;
    }

    bool have_format = false;
    for (int chunk = 0; chunk < 256; chunk++) {
        unsigned char c[8];
        if (fread(c, 1, 8, d->file) != 8)
            break;
        uint32_t len = le32(c + 4);

        if (memcmp(c, "fmt ", 4) == 0 && len >= 16 && len <= 256) {
            unsigned char fmt[256];
            if (fread(fmt, 1, len, d->file) != len)
                break;
            d->wav_format = le16(fmt);
            d->wav_channels = le16(fmt + 2);
            d->info.sample_rate = le32(fmt + 4);
            d->wav_block_align = le16(fmt + 12);
            d->wav_bits = le16(fmt + 14);
            if (d->wav_format == 0xFFFE && len >= 26)
                d->wav_format = le16(fmt + 24); /* WAVE_FORMAT_EXTENSIBLE: use the sub-format */
            if (len & 1)
                fseek(d->file, 1, SEEK_CUR);
            have_format = true;
            continue;
        }

        if (memcmp(c, "data", 4) == 0) {
            if (!have_format)
                break;
            bool pcm = d->wav_format == 1 && (d->wav_bits == 8 || d->wav_bits == 16 || d->wav_bits == 24 || d->wav_bits == 32);
            bool fp = d->wav_format == 3 && d->wav_bits == 32;
            unsigned bytes = d->wav_bits / 8;
            if ((!pcm && !fp) || d->wav_channels == 0 || d->info.sample_rate == 0 ||
                d->wav_block_align != d->wav_channels * bytes) {
                *error = DECODER_ERR_CODEC;
                return false;
            }

            /* Some writers leave the size unset; trust the file length instead. */
            long here = ftell(d->file);
            if (here >= 0 && fseek(d->file, 0, SEEK_END) == 0) {
                long end = ftell(d->file);
                if (end > here && (uint64_t)(end - here) < len)
                    len = (uint32_t)(end - here);
                fseek(d->file, here, SEEK_SET);
            }

            d->wav_data_start = ftell(d->file);
            d->wav_data_bytes = len - len % d->wav_block_align;
            d->wav_bytes_left = d->wav_data_bytes;
            d->info.channels = d->wav_channels > 2 ? 2 : d->wav_channels;
            d->info.total_frames = d->wav_bytes_left / d->wav_block_align;
            d->wav_buffer = malloc((size_t)d->wav_block_align * WAV_CHUNK_FRAMES);
            if (!d->wav_buffer) {
                *error = DECODER_ERR_MEMORY;
                return false;
            }
            return true;
        }

        if (fseek(d->file, (long)len + (long)(len & 1), SEEK_CUR) != 0)
            break;
    }
    *error = DECODER_ERR_FORMAT;
    return false;
}

static int16_t wav_sample(const Decoder *d, const unsigned char *p)
{
    switch (d->wav_bits) {
    case 8:
        return (int16_t)((p[0] - 128) * 256);
    case 16:
        return (int16_t)(p[0] | p[1] << 8);
    case 24:
        return (int16_t)(p[1] | p[2] << 8);
    default:
        if (d->wav_format == 3) {
            union { uint32_t u; float f; } v = { le32(p) };
            float x = v.f;
            if (x > 1.0f)
                x = 1.0f;
            else if (x < -1.0f)
                x = -1.0f;
            return (int16_t)(x * 32767.0f);
        }
        return (int16_t)(p[2] | p[3] << 8);
    }
}

static size_t read_wav(Decoder *d, int16_t *out, size_t frames)
{
    size_t done = 0;
    unsigned bytes = d->wav_bits / 8;
    while (done < frames && d->wav_bytes_left > 0) {
        size_t want = frames - done;
        if (want > WAV_CHUNK_FRAMES)
            want = WAV_CHUNK_FRAMES;
        if ((uint64_t)want * d->wav_block_align > d->wav_bytes_left)
            want = (size_t)(d->wav_bytes_left / d->wav_block_align);

        size_t got = fread(d->wav_buffer, d->wav_block_align, want, d->file);
        if (got == 0) {
            if (ferror(d->file))
                d->failed = true;
            d->wav_bytes_left = 0;
            break;
        }
        d->wav_bytes_left -= (uint64_t)got * d->wav_block_align;

        for (size_t i = 0; i < got; i++) {
            const unsigned char *frame = d->wav_buffer + i * d->wav_block_align;
            for (unsigned c = 0; c < d->info.channels; c++)
                out[(done + i) * d->info.channels + c] = wav_sample(d, frame + c * bytes);
        }
        done += got;
    }
    return done;
}

/* ---- Public interface ------------------------------------------------------------------------ */

static volatile bool s_loudness;

void decoder_read_loudness(bool on)
{
    s_loudness = on;
}

Decoder *decoder_open(const char *path, AudioFormat format, DecoderError *error)
{
    DecoderError ignored;
    if (!error)
        error = &ignored;
    *error = DECODER_OK;

    Decoder *d = calloc(1, sizeof *d);
    if (!d) {
        *error = DECODER_ERR_MEMORY;
        return NULL;
    }
    d->format = format;
    d->file = fopen(path, "rb");
    if (!d->file) {
        free(d);
        *error = DECODER_ERR_OPEN;
        return NULL;
    }
    d->io_buffer = malloc(IO_BUFFER_SIZE);
    if (d->io_buffer)
        setvbuf(d->file, d->io_buffer, _IOFBF, IO_BUFFER_SIZE);
    d->info.gain = 1.0f;
    if (s_loudness) {
        TrackTags tags;
        tags_read_file(d->file, format, &tags);
        d->info.gain = sound_gain(&tags.loudness);
        rewind(d->file);
    }

    bool ok;
    switch (format) {
    case AUDIO_MP3:  ok = open_mp3(d, error); break;
    case AUDIO_FLAC: ok = open_flac(d, error); break;
    case AUDIO_OGG:  ok = open_vorbis(d, error); break;
    case AUDIO_WAV:  ok = open_wav(d, error); break;
#ifdef HAVE_OPUS
    case AUDIO_OPUS: ok = open_opus(d, error); break;
#endif
#ifdef HAVE_AAC
    case AUDIO_M4A:  d->m4a = m4a_open(d->file, &d->info, error); ok = d->m4a != NULL; break;
#endif
    default:         ok = false; *error = DECODER_ERR_CODEC; break;
    }

    if (ok && (d->info.channels == 0 || d->info.sample_rate == 0)) {
        ok = false;
        *error = DECODER_ERR_FORMAT;
    }
    if (!ok) {
        decoder_close(d);
        return NULL;
    }
    return d;
}

DecoderInfo decoder_info(const Decoder *d)
{
    return d->info;
}

static size_t read_flac(Decoder *d, int16_t *out, size_t frames)
{
    unsigned source = d->flac->channels;
    if (source <= 2)
        return (size_t)drflac_read_pcm_frames_s16(d->flac, frames, out);

    /* More than two channels: decode all, keep the first two. */
    if (d->scratch_frames < frames) {
        int16_t *grown = realloc(d->scratch, frames * source * sizeof *grown);
        if (!grown) {
            d->failed = true;
            return 0;
        }
        d->scratch = grown;
        d->scratch_frames = frames;
    }
    size_t got = (size_t)drflac_read_pcm_frames_s16(d->flac, frames, d->scratch);
    for (size_t i = 0; i < got; i++) {
        out[i * 2] = d->scratch[i * source];
        out[i * 2 + 1] = d->scratch[i * source + 1];
    }
    return got;
}

size_t decoder_read(Decoder *d, int16_t *out, size_t frames)
{
    if (!d || d->failed || frames == 0)
        return 0;

    switch (d->format) {
    case AUDIO_MP3: {
        if (d->mp3 && d->mp3->channels <= 2)
            return (size_t)drmp3_read_pcm_frames_s16(d->mp3, frames, out);
        return 0; /* MP3 is at most stereo */
    }
    case AUDIO_FLAC:
        return read_flac(d, out, frames);
    case AUDIO_OGG: {
        int got = stb_vorbis_get_samples_short_interleaved(d->vorbis, (int)d->info.channels, out,
                                                           (int)(frames * d->info.channels));
        return got > 0 ? (size_t)got : 0;
    }
    case AUDIO_WAV:
        return read_wav(d, out, frames);
#ifdef HAVE_OPUS
    case AUDIO_OPUS:
        return oggopus_read(d->opus, out, frames);
#endif
#ifdef HAVE_AAC
    case AUDIO_M4A:
        return m4a_read(d->m4a, out, frames);
#endif
    default:
        return 0;
    }
}

/*
 * MP3 has no index, so jump to an estimated byte position (from the Xing table
 * of contents when there is one) and restart dr_mp3 there. Accurate to about a
 * second on typical files, and instant even on the 3DS's SD card.
 */
static bool seek_mp3(Decoder *d, uint64_t frame)
{
    uint64_t total = d->info.total_frames;
    if (total == 0)
        return false;
    double fraction = (double)frame / (double)total;
    uint64_t byte = 0;
    if (frame > 0) {
        if (d->mp3_has_toc && d->mp3_toc_bytes > 0) {
            double percent = fraction * 100.0;
            int i = (int)percent;
            if (i > 99)
                i = 99;
            double a = d->mp3_toc[i];
            double b = i < 99 ? d->mp3_toc[i + 1] : 256.0;
            double x = a + (b - a) * (percent - i);
            byte = d->mp3_toc_start + (uint64_t)(x / 256.0 * (double)d->mp3_toc_bytes);
        } else {
            byte = d->mp3_data_start + (uint64_t)(fraction * (double)(d->mp3_data_end - d->mp3_data_start));
        }
    }

    drmp3_uninit(d->mp3);
    d->mp3_stream.base = (long)byte;
    if (fseek(d->file, d->mp3_stream.base, SEEK_SET) == 0 &&
        drmp3_init(d->mp3, mp3_read, mp3_seek, mp3_tell, NULL, &d->mp3_stream, NULL))
        return true;

    /* Could not restart there (e.g. right at the end): go back to the beginning. */
    d->mp3_stream.base = 0;
    if (fseek(d->file, 0, SEEK_SET) != 0 || !drmp3_init(d->mp3, mp3_read, mp3_seek, mp3_tell, NULL, &d->mp3_stream, NULL)) {
        free(d->mp3);
        d->mp3 = NULL;
        d->failed = true;
    }
    return false;
}

bool decoder_seek(Decoder *d, uint64_t frame)
{
    if (!d || d->failed)
        return false;
    if (d->info.total_frames && frame > d->info.total_frames)
        frame = d->info.total_frames;

    switch (d->format) {
    case AUDIO_MP3:
        return seek_mp3(d, frame);
    case AUDIO_FLAC:
        return drflac_seek_to_pcm_frame(d->flac, frame) != 0;
    case AUDIO_OGG:
        return stb_vorbis_seek(d->vorbis, (unsigned)frame) != 0;
#ifdef HAVE_OPUS
    case AUDIO_OPUS:
        return oggopus_seek(d->opus, frame);
#endif
#ifdef HAVE_AAC
    case AUDIO_M4A:
        return m4a_seek(d->m4a, frame);
#endif
    case AUDIO_WAV: {
        uint64_t offset = frame * d->wav_block_align;
        if (offset > d->wav_data_bytes || fseek(d->file, d->wav_data_start + (long)offset, SEEK_SET) != 0)
            return false;
        d->wav_bytes_left = d->wav_data_bytes - offset;
        return true;
    }
    default:
        return false;
    }
}

bool decoder_failed(const Decoder *d)
{
    return d && d->failed;
}

void decoder_close(Decoder *d)
{
    if (!d)
        return;
    if (d->mp3) {
        drmp3_uninit(d->mp3);
        free(d->mp3);
    }
    if (d->flac)
        drflac_close(d->flac);
    if (d->vorbis)
        stb_vorbis_close(d->vorbis);
#ifdef HAVE_OPUS
    oggopus_close(d->opus);
#endif
#ifdef HAVE_AAC
    m4a_close(d->m4a);
#endif
    if (d->file)
        fclose(d->file);
    free(d->io_buffer);
    free(d->scratch);
    free(d->wav_buffer);
    free(d);
}

const char *decoder_error_text(DecoderError error)
{
    switch (error) {
    case DECODER_ERR_OPEN:   return "The file could not be read from the SD card.";
    case DECODER_ERR_FORMAT: return "The file seems to be damaged or isn't really this format.";
    case DECODER_ERR_CODEC:  return "The file uses an encoding this player can't play.";
    case DECODER_ERR_MEMORY: return "There wasn't enough memory to play it.";
    case DECODER_OK:
    default:                 return "";
    }
}
