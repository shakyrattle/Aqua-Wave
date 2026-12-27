#ifndef SOUND_H
#define SOUND_H

/*
 * What happens to the sound between decoding and playing: the volume evened
 * out between songs (from their loudness tags) and the equalizer.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 */

#include <stddef.h>
#include <stdint.h>

#include "tags.h"

/* Settings > Music > Equalizer. */
typedef enum {
    EQ_OFF,
    EQ_BASS,      /* Bass boost */
    EQ_VOCAL,     /* voices forward, a little less bass */
    EQ_SPEAKERS,  /* for the 3DS's own small speakers: no deep bass they can't play, more body and clarity */
    EQ_CUSTOM,    /* the listener's own: a level for each of five bands */
    EQ_COUNT
} EqPreset;

#define EQ_BANDS 5     /* at most: the presets use three */
#define EQ_LEVEL_MAX 12 /* decibels, up or down, for EQ_CUSTOM's bands */
extern const char *const k_eq_band_names[EQ_BANDS]; /* "80 Hz" ... "10 kHz" */

typedef struct {
    int      preset;
    int      bands;                  /* in use */
    int8_t   levels[EQ_BANDS];       /* EQ_CUSTOM: what they are set to */
    unsigned rate;
    float    preamp;                 /* turned down a little first, so what is boosted doesn't distort */
    struct {
        float b0, b1, b2, a1, a2;
    } band[EQ_BANDS];
    float    state[2][EQ_BANDS][2];  /* per channel */
} Equalizer;

/* Gets the equalizer ready for a preset (`levels` in decibels for EQ_CUSTOM, else NULL) and sample rate. Does nothing (and keeps the sound going) if it already is. */
void equalizer_set(Equalizer *eq, int preset, const int8_t *levels, unsigned rate);

/*
 * How much to multiply a song by so it is about as loud as the others: its
 * ReplayGain, the song's or else the album's. A quiet song is only made louder
 * as far as its loudest moment allows (not at all when that isn't known).
 * 1 for a song without loudness tags.
 */
float sound_gain(const TagLoudness *loudness);

/* Applies the gain, then the equalizer, to interleaved samples in place. */
void sound_process(Equalizer *eq, float gain, int16_t *samples, size_t frames, unsigned channels);

#endif
