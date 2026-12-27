#ifndef SPECTRUM_H
#define SPECTRUM_H

/*
 * Turns a slice of the music being heard into what visualizers react to:
 * frequency bands, overall loudness, bass, and beats.
 *
 * Portable: plain C, unit-tested on the host. A 512-point FFT per update
 * (a Hann window, then bands spaced evenly in pitch from 80 Hz to 16 kHz).
 * Values rise quickly and fall slowly, so they move smoothly at 60 frames a
 * second, and settle to zero when the music stops.
 */

#include <stdbool.h>
#include <stdint.h>

#define SPECTRUM_SIZE  512
#define SPECTRUM_BANDS 48

typedef struct {
    float bands[SPECTRUM_BANDS];   /* 0..1, low to high */
    float peaks[SPECTRUM_BANDS];   /* slowly falling maxima of the bands */
    float level;                   /* overall loudness, 0..1 */
    float bass;                    /* low end, 0..1 */
    float beat;                    /* 1 on a beat, then fades */
    float wave[64];                /* the waveform, -1..1, for oscilloscope-style drawing */
    float bass_average;
    int   since_beat;              /* updates since the last beat */
} Spectrum;

void spectrum_init(Spectrum *s);

/* Analyses SPECTRUM_SIZE mono samples (fewer are padded with silence). */
void spectrum_update(Spectrum *s, const int16_t *samples, int count, int sample_rate);

/* Nothing is playing: everything falls back toward zero. */
void spectrum_decay(Spectrum *s);

#endif
