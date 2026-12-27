#include "spectrum.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

static float s_window[SPECTRUM_SIZE];
static float s_cos[SPECTRUM_SIZE / 2];
static float s_sin[SPECTRUM_SIZE / 2];
static bool  s_tables;

static void make_tables(void)
{
    if (s_tables)
        return;
    for (int i = 0; i < SPECTRUM_SIZE; i++)
        s_window[i] = 0.5f - 0.5f * cosf(2.0f * PI_F * (float)i / (float)(SPECTRUM_SIZE - 1));
    for (int i = 0; i < SPECTRUM_SIZE / 2; i++) {
        s_cos[i] = cosf(2.0f * PI_F * (float)i / (float)SPECTRUM_SIZE);
        s_sin[i] = -sinf(2.0f * PI_F * (float)i / (float)SPECTRUM_SIZE);
    }
    s_tables = true;
}

void spectrum_init(Spectrum *s)
{
    memset(s, 0, sizeof *s);
    make_tables();
}

/* In-place iterative radix-2 FFT. */
static void fft(float *re, float *im)
{
    const int n = SPECTRUM_SIZE;
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int step = n / len;
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < len / 2; k++) {
                float wr = s_cos[k * step], wi = s_sin[k * step];
                float xr = re[i + k + len / 2], xi = im[i + k + len / 2];
                float tr = xr * wr - xi * wi;
                float ti = xr * wi + xi * wr;
                re[i + k + len / 2] = re[i + k] - tr;
                im[i + k + len / 2] = im[i + k] - ti;
                re[i + k] += tr;
                im[i + k] += ti;
            }
        }
    }
}

static float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* Loudness in decibels mapped to 0..1 (-54 dB .. 0 dB). */
static float db01(float magnitude)
{
    if (magnitude <= 1e-9f)
        return 0.0f;
    return clamp01((20.0f * log10f(magnitude) + 54.0f) / 54.0f);
}

/*
 * Where each band reads the spectrum: bins k0..k1-1 (their loudest), or, for a band narrower than one bin (the low
 * end), between bins k0 and k0 + 1 at t; and its lift for the highs. They depend only on the sample rate, so they are
 * worked out once for it rather than every update.
 */
typedef struct {
    int   k0, k1;   /* k1 == 0: read between k0 and k0 + 1 at t */
    float t, tilt;
} BandRead;

static BandRead s_bands[SPECTRUM_BANDS];
static int      s_bands_rate;

static void make_bands(int sample_rate)
{
    if (s_bands_rate == sample_rate)
        return;
    s_bands_rate = sample_rate;
    const float bin_hz = (float)sample_rate / (float)SPECTRUM_SIZE;
    const float low = 80.0f, high = 16000.0f;
    for (int b = 0; b < SPECTRUM_BANDS; b++) {
        BandRead *r = &s_bands[b];
        float f0 = low * powf(high / low, (float)b / SPECTRUM_BANDS);
        float f1 = low * powf(high / low, (float)(b + 1) / SPECTRUM_BANDS);
        if (f1 - f0 < bin_hz) {
            /* Narrower than one bin (the low end): read between the bins at the band's centre. */
            float pos = (f0 + f1) * 0.5f / bin_hz;
            int k = (int)pos;
            if (k < 1)
                k = 1;
            if (k >= SPECTRUM_SIZE / 2 - 1)
                k = SPECTRUM_SIZE / 2 - 2;
            float t = pos - (float)k;
            r->k0 = k;
            r->k1 = 0;
            r->t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        } else {
            int k0 = (int)(f0 / bin_hz + 0.5f);
            int k1 = (int)(f1 / bin_hz + 0.5f);
            if (k0 < 1)
                k0 = 1;
            if (k1 <= k0)
                k1 = k0 + 1;
            if (k1 > SPECTRUM_SIZE / 2)
                k1 = SPECTRUM_SIZE / 2;
            r->k0 = k0;
            r->k1 = k1;
            r->t = 0.0f;
        }
        /* Music has less energy up high: lift the highs a little (about 3 dB per octave). */
        float tilt = sqrtf((f0 + f1) * 0.5f / 300.0f);
        r->tilt = tilt < 1.0f ? 1.0f : tilt;
    }
}

void spectrum_update(Spectrum *s, const int16_t *samples, int count, int sample_rate)
{
    make_tables();
    if (sample_rate <= 0)
        sample_rate = 44100;
    static float re[SPECTRUM_SIZE], im[SPECTRUM_SIZE];
    float energy = 0.0f;
    for (int i = 0; i < SPECTRUM_SIZE; i++) {
        float v = i < count ? (float)samples[i] / 32768.0f : 0.0f;
        energy += v * v;
        re[i] = v * s_window[i];
        im[i] = 0.0f;
    }
    for (int i = 0; i < 64; i++) {
        int k = i * SPECTRUM_SIZE / 64;
        s->wave[i] = k < count ? (float)samples[k] / 32768.0f : 0.0f;
    }
    fft(re, im);

    /* A full-scale sine through the Hann window peaks at about SIZE / 4. */
    const float norm = (float)SPECTRUM_SIZE / 4.0f;
    make_bands(sample_rate);
    static float mag[SPECTRUM_SIZE / 2];
    for (int k = 0; k < SPECTRUM_SIZE / 2; k++)
        mag[k] = sqrtf(re[k] * re[k] + im[k] * im[k]) / norm;
    for (int b = 0; b < SPECTRUM_BANDS; b++) {
        const BandRead *r = &s_bands[b];
        float best;
        if (r->k1 == 0) {
            best = mag[r->k0] * (1.0f - r->t) + mag[r->k0 + 1] * r->t;
        } else {
            best = 0.0f;
            for (int k = r->k0; k < r->k1; k++)
                if (mag[k] > best)
                    best = mag[k];
        }
        float v = db01(best * r->tilt);
        float old = s->bands[b];
        s->bands[b] = v > old ? old + (v - old) * 0.65f : old * 0.86f + v * 0.14f;
        float peak = s->peaks[b] * 0.985f - 0.003f;
        s->peaks[b] = s->bands[b] > peak ? s->bands[b] : (peak > 0.0f ? peak : 0.0f);
    }

    float rms = sqrtf(energy / (float)SPECTRUM_SIZE);
    float level = db01(rms * 1.41f);
    s->level = level > s->level ? s->level + (level - s->level) * 0.5f : s->level * 0.9f + level * 0.1f;
    float bass = 0.0f;
    for (int b = 0; b < 6; b++)
        bass += s->bands[b];
    bass /= 6.0f;
    s->bass = bass;

    /* A beat: the bass jumps well above its recent average. */
    s->beat *= 0.86f;
    s->since_beat++;
    if (bass > 0.35f && bass > s->bass_average * 1.25f && s->since_beat > 10) {
        s->beat = 1.0f;
        s->since_beat = 0;
    }
    s->bass_average = s->bass_average * 0.94f + bass * 0.06f;
}

void spectrum_decay(Spectrum *s)
{
    for (int b = 0; b < SPECTRUM_BANDS; b++) {
        s->bands[b] *= 0.9f;
        s->peaks[b] *= 0.95f;
    }
    for (int i = 0; i < 64; i++)
        s->wave[i] *= 0.8f;
    s->level *= 0.9f;
    s->bass *= 0.9f;
    s->beat *= 0.86f;
}
