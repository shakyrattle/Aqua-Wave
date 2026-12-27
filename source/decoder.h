#ifndef DECODER_H
#define DECODER_H

/*
 * Audio decoding: turns an MP3, WAV, FLAC, Ogg Vorbis, Opus or M4A (AAC) file into 16-bit PCM.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 * MP3 uses dr_mp3, FLAC dr_flac and Ogg stb_vorbis (source/third_party);
 * Opus libopus (oggopus.c, only when it is installed), AAC
 * FDK AAC (m4a.c, third_party/fdk-aac); WAV is read directly. Output is interleaved signed 16-bit samples with one
 * or two channels (files with more channels keep their first two).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "formats.h"

typedef enum {
    DECODER_OK,
    DECODER_ERR_OPEN,    /* the file could not be opened or read */
    DECODER_ERR_FORMAT,  /* not a valid file of its type */
    DECODER_ERR_CODEC,   /* a valid file using an encoding we can't play (e.g. Apple Lossless, ADPCM WAV) */
    DECODER_ERR_MEMORY
} DecoderError;

typedef struct {
    unsigned channels;      /* 1 or 2 */
    unsigned sample_rate;   /* frames per second */
    uint64_t total_frames;  /* 0 when the length is unknown */
    float    gain;          /* multiply by this to even out the volume (decoder_read_loudness); 1: as it is */
} DecoderInfo;

typedef struct Decoder Decoder;

/* Whether songs' loudness tags are read as they are opened (Settings > Music > Even volume). Off at first. */
void        decoder_read_loudness(bool on);

Decoder    *decoder_open(const char *path, AudioFormat format, DecoderError *error);
DecoderInfo decoder_info(const Decoder *d);

/* Decodes up to `frames` frames into `out`. Returns 0 at the end of the stream or on error. */
size_t decoder_read(Decoder *d, int16_t *out, size_t frames);

/*
 * Moves to `frame` (clamped to the end). Exact for WAV, FLAC and Ogg; MP3 lands
 * on an estimated position close to it. Returns false if the position didn't change.
 */
bool decoder_seek(Decoder *d, uint64_t frame);

/* True if decoding stopped because of an error rather than the end of the file. */
bool decoder_failed(const Decoder *d);

void decoder_close(Decoder *d);

/* A short, friendly explanation of an error, for messages on screen. */
const char *decoder_error_text(DecoderError error);

#endif
