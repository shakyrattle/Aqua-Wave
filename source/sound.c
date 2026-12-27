#include "sound.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define PI 3.14159265f

typedef enum { LOW_SHELF, PEAK, HIGH_SHELF, HIGH_PASS } BandKind;

typedef struct {
    BandKind kind;
    float    hz, db, q;
} BandDesign;

static const struct {
    float      preamp_db;
    BandDesign band[3];
} k_presets[EQ_COUNT] = {
    [EQ_BASS]     = { -4.5f, { { LOW_SHELF, 110.0f, 6.5f, 0.7f }, { PEAK, 350.0f, -1.5f, 0.9f },
                               { HIGH_SHELF, 9000.0f, 1.0f, 0.7f } } },
    [EQ_VOCAL]    = { -3.0f, { { LOW_SHELF, 160.0f, -3.5f, 0.7f }, { PEAK, 2200.0f, 4.5f, 0.7f },
                               { HIGH_SHELF, 9000.0f, -1.0f, 0.7f } } },
    [EQ_SPEAKERS] = { -2.5f, { { HIGH_PASS, 160.0f, 0.0f, 0.7f }, { PEAK, 420.0f, 3.5f, 0.8f },
                               { HIGH_SHELF, 5000.0f, 3.0f, 0.7f } } },
};

static const BandDesign k_custom[EQ_BANDS] = {
    { LOW_SHELF, 80.0f, 0.0f, 0.7f }, { PEAK, 250.0f, 0.0f, 0.8f }, { PEAK, 1000.0f, 0.0f, 0.8f },
    { PEAK, 3500.0f, 0.0f, 0.8f }, { HIGH_SHELF, 10000.0f, 0.0f, 0.7f },
};
const char *const k_eq_band_names[EQ_BANDS] = { "80 Hz", "250 Hz", "1 kHz", "3.5 kHz", "10 kHz" };

/* The usual second-order filters (Robert Bristow-Johnson's formulas). */
static void design(const BandDesign *d, float rate, float *b0, float *b1, float *b2, float *a1, float *a2)
{
    float hz = d->hz < rate * 0.45f ? d->hz : rate * 0.45f;
    float w = 2.0f * PI * hz / rate;
    float cs = cosf(w), alpha = sinf(w) / (2.0f * d->q);
    float a = powf(10.0f, d->db / 40.0f);
    float r = 2.0f * sqrtf(a) * alpha;
    float n0, n1, n2, d0, d1, d2;
    switch (d->kind) {
    case LOW_SHELF:
        n0 = a * ((a + 1.0f) - (a - 1.0f) * cs + r);
        n1 = 2.0f * a * ((a - 1.0f) - (a + 1.0f) * cs);
        n2 = a * ((a + 1.0f) - (a - 1.0f) * cs - r);
        d0 = (a + 1.0f) + (a - 1.0f) * cs + r;
        d1 = -2.0f * ((a - 1.0f) + (a + 1.0f) * cs);
        d2 = (a + 1.0f) + (a - 1.0f) * cs - r;
        break;
    case HIGH_SHELF:
        n0 = a * ((a + 1.0f) + (a - 1.0f) * cs + r);
        n1 = -2.0f * a * ((a - 1.0f) + (a + 1.0f) * cs);
        n2 = a * ((a + 1.0f) + (a - 1.0f) * cs - r);
        d0 = (a + 1.0f) - (a - 1.0f) * cs + r;
        d1 = 2.0f * ((a - 1.0f) - (a + 1.0f) * cs);
        d2 = (a + 1.0f) - (a - 1.0f) * cs - r;
        break;
    case HIGH_PASS:
        n0 = n2 = (1.0f + cs) * 0.5f;
        n1 = -(1.0f + cs);
        d0 = 1.0f + alpha;
        d1 = -2.0f * cs;
        d2 = 1.0f - alpha;
        break;
    case PEAK:
    default:
        n0 = 1.0f + alpha * a;
        n1 = d1 = -2.0f * cs;
        n2 = 1.0f - alpha * a;
        d0 = 1.0f + alpha / a;
        d2 = 1.0f - alpha / a;
        break;
    }
    *b0 = n0 / d0;
    *b1 = n1 / d0;
    *b2 = n2 / d0;
    *a1 = d1 / d0;
    *a2 = d2 / d0;
}

void equalizer_set(Equalizer *eq, int preset, const int8_t *levels, unsigned rate)
{
    static const int8_t flat[EQ_BANDS];
    if (preset < 0 || preset >= EQ_COUNT || rate == 0)
        preset = EQ_OFF;
    if (!levels || preset != EQ_CUSTOM)
        levels = flat;
    if (preset == EQ_CUSTOM && memcmp(levels, flat, sizeof flat) == 0)
        preset = EQ_OFF; /* nothing to do */
    bool same = eq->preset == preset && (eq->rate == rate || preset == EQ_OFF);
    if (same && memcmp(eq->levels, levels, sizeof eq->levels) == 0)
        return;
    if (!same) /* while a slider moves, the sound carries on from where it was: no clicks */
        memset(eq, 0, sizeof *eq);
    eq->preset = preset;
    eq->rate = rate;
    memcpy(eq->levels, levels, sizeof eq->levels);
    if (preset == EQ_OFF)
        return;
    const BandDesign *designs = preset == EQ_CUSTOM ? k_custom : k_presets[preset].band;
    float preamp = preset == EQ_CUSTOM ? 0.0f : k_presets[preset].preamp_db;
    eq->bands = preset == EQ_CUSTOM ? EQ_BANDS : 3;
    for (int i = 0; i < eq->bands; i++) {
        BandDesign d = designs[i];
        if (preset == EQ_CUSTOM) {
            int level = levels[i] > EQ_LEVEL_MAX ? EQ_LEVEL_MAX : (levels[i] < -EQ_LEVEL_MAX ? -EQ_LEVEL_MAX : levels[i]);
            d.db = (float)level;
            if (-0.7f * d.db < preamp)
                preamp = -0.7f * d.db;
        }
        design(&d, (float)rate, &eq->band[i].b0, &eq->band[i].b1, &eq->band[i].b2, &eq->band[i].a1, &eq->band[i].a2);
    }
    eq->preamp = powf(10.0f, preamp / 20.0f);
}

float sound_gain(const TagLoudness *l)
{
    float db, peak;
    if (l->has_track) {
        db = l->track_gain;
        peak = l->track_peak;
    } else if (l->has_album) {
        db = l->album_gain;
        peak = l->album_peak;
    } else {
        return 1.0f;
    }
    if (!(db > -40.0f && db < 40.0f))
        return 1.0f; /* nonsense */
    float gain = powf(10.0f, db / 20.0f);
    if (gain > 1.0f) {
        float most = peak > 0.0f ? 1.0f / peak : 1.0f;
        if (most < 1.0f)
            most = 1.0f;
        if (gain > most)
            gain = most;
        if (gain > 4.0f)
            gain = 4.0f;
    }
    return gain;
}

static int16_t to_sample(float v)
{
    if (v >= 32767.0f)
        return 32767;
    if (v <= -32768.0f)
        return -32768;
    return (int16_t)(v < 0.0f ? v - 0.5f : v + 0.5f);
}

void sound_process(Equalizer *eq, float gain, int16_t *samples, size_t frames, unsigned channels)
{
    if (channels < 1 || channels > 2)
        return;
    if (eq->preset == EQ_OFF) {
        int g = (int)(gain * 4096.0f + 0.5f);
        if (g == 4096)
            return;
        for (size_t i = 0; i < frames * channels; i++) {
            int v = (samples[i] * g) >> 12;
            samples[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
        }
        return;
    }
    float in = gain * eq->preamp;
    for (unsigned c = 0; c < channels; c++) {
        /* A block at a time, one band after another, each keeping its state in local variables: quick on the 3DS. */
        for (size_t start = 0; start < frames; start += 256) {
            size_t n = frames - start < 256 ? frames - start : 256;
            int16_t *s = samples + start * channels + c;
            float x[256];
            for (size_t i = 0; i < n; i++)
                x[i] = (float)s[i * channels] * in;
            for (int b = 0; b < eq->bands; b++) {
                const float b0 = eq->band[b].b0, b1 = eq->band[b].b1, b2 = eq->band[b].b2;
                const float a1 = eq->band[b].a1, a2 = eq->band[b].a2;
                float z0 = eq->state[c][b][0], z1 = eq->state[c][b][1];
                for (size_t i = 0; i < n; i++) {
                    float v = x[i], y = b0 * v + z0;
                    z0 = b1 * v - a1 * y + z1;
                    z1 = b2 * v - a2 * y;
                    x[i] = y;
                }
                /* silence: no ever smaller numbers */
                eq->state[c][b][0] = z0 > -1e-6f && z0 < 1e-6f ? 0.0f : z0;
                eq->state[c][b][1] = z1 > -1e-6f && z1 < 1e-6f ? 0.0f : z1;
            }
            for (size_t i = 0; i < n; i++)
                s[i * channels] = to_sample(x[i]);
        }
    }
}
