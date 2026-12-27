#include "effects.h"

#include <math.h>
#include <string.h>

#define PI    3.14159265f
#define BLOCK 256
#define TINY  1e-4f /* added where sound goes round in circles: numbers too small for the processor to be quick with never appear */

void effects_defaults(Effects *fx)
{
    memset(fx, 0, sizeof *fx);
    fx->speed = 100;
}

bool effects_process_any(const Effects *fx)
{
    return fx->blurry || fx->karaoke || fx->radio || fx->underwater || fx->bits || fx->around ||
           fx->reverb != REVERB_OFF || fx->echo != ECHO_OFF;
}

bool effects_any(const Effects *fx)
{
    return effects_process_any(fx) || fx->speed != 100;
}

void effects_reset(EffectsState *s)
{
    memset(s, 0, sizeof *s);
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int16_t to_sample(float v)
{
    if (v >= 32767.0f)
        return 32767;
    if (v <= -32768.0f)
        return -32768;
    return (int16_t)(v < 0.0f ? v - 0.5f : v + 0.5f);
}

/* How much of the new sample a one-step low-pass filter takes in. */
static float one_pole(float hz, float rate)
{
    return 1.0f - expf(-2.0f * PI * hz / rate);
}

static const struct {
    float size, feedback, damp, wet, dry;
} k_reverbs[REVERB_COUNT] = {
    [REVERB_ROOM]      = { 0.75f, 0.70f, 0.35f, 0.24f, 0.88f },
    [REVERB_HALL]      = { 1.15f, 0.83f, 0.30f, 0.26f, 0.80f },
    [REVERB_CATHEDRAL] = { 1.55f, 0.91f, 0.22f, 0.25f, 0.70f },
};

static const struct {
    float seconds, feedback, level;
} k_echoes[ECHO_COUNT] = {
    [ECHO_SHORT] = { 0.16f, 0.35f, 0.45f },
    [ECHO_LONG]  = { 0.42f, 0.45f, 0.45f },
};

static int scaled(float samples, float scale, int most)
{
    int n = (int)(samples * scale);
    return n < 8 ? 8 : (n > most ? most : n);
}

/* Gets the delays ready; those of an effect that changed start silent. */
static void prepare(EffectsState *s, const Effects *fx, unsigned rate)
{
    bool all = s->rate != rate;
    if (all) {
        effects_reset(s);
        s->rate = rate;
    }
    if (all || s->now.reverb != fx->reverb) {
        static const float combs[EFFECTS_COMBS] = { 1116.0f, 1277.0f, 1422.0f, 1557.0f };
        static const float passes[2][2] = { { 556.0f, 225.0f }, { 579.0f, 248.0f } };
        float scale = (float)rate / 44100.0f;
        memset(s->comb, 0, sizeof s->comb);
        memset(s->pass, 0, sizeof s->pass);
        for (int i = 0; i < EFFECTS_COMBS; i++)
            s->comb[i].length = scaled(combs[i], scale * k_reverbs[fx->reverb].size, EFFECTS_COMB_MAX - i * 97);
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < 2; i++)
                s->pass[c][i].length = scaled(passes[c][i], scale, EFFECTS_PASS_MAX - c * 23);
    }
    if (all || s->now.echo != fx->echo) {
        memset(s->echo, 0, sizeof s->echo);
        s->echo_at = 0;
        s->echo_length = scaled(k_echoes[fx->echo].seconds, (float)rate, EFFECTS_ECHO_MAX);
    }
    s->now = *fx;
}

static void do_middle(EffectsState *s, bool keep_bass, float *l, float *r, int n, float rate)
{
    float take = one_pole(160.0f, rate), low = s->low[0], low2 = s->low[1];
    for (int i = 0; i < n; i++) {
        float side = (l[i] - r[i]) * 0.9f;
        low += ((l[i] + r[i]) * 0.5f - low) * take;
        low2 += (low - low2) * take;
        l[i] = r[i] = keep_bass ? side + low2 * 1.1f : side;
    }
    s->low[0] = low;
    s->low[1] = low2;
}

static void do_radio(EffectsState *s, float *x, int n, int c, float rate)
{
    float low_take = one_pole(2600.0f, rate), high_take = one_pole(420.0f, rate);
    float high = s->high[c], low = s->radio[c][0], low2 = s->radio[c][1];
    for (int i = 0; i < n; i++) {
        high += (x[i] - high) * high_take;     /* what is below 420 Hz... */
        low += ((x[i] - high) - low) * low_take; /* ...taken away, and what is above 2600 Hz */
        low2 += (low - low2) * low_take;
        float v = low2 * (2.8f / 32768.0f);    /* driven a little too hard */
        v = clampf(v, -1.5f, 1.5f);
        x[i] = (v - v * v * v * (4.0f / 27.0f)) * 24000.0f;
    }
    s->high[c] = high;
    s->radio[c][0] = low;
    s->radio[c][1] = low2;
}

static void do_reverb(EffectsState *s, int preset, float *l, float *r, int n)
{
    const float feedback = k_reverbs[preset].feedback, damp = k_reverbs[preset].damp;
    const float wet = k_reverbs[preset].wet, dry = k_reverbs[preset].dry;
    float sum[BLOCK] = { 0 };
    for (int k = 0; k < EFFECTS_COMBS; k++) {
        float *buffer = s->comb[k].buffer, last = s->comb[k].damp;
        int at = s->comb[k].at, length = s->comb[k].length;
        for (int i = 0; i < n; i++) {
            float out = buffer[at];
            last = out + (last - out) * damp;
            buffer[at] = (l[i] + r[i]) * 0.5f + last * feedback + TINY;
            sum[i] += out;
            if (++at == length)
                at = 0;
        }
        s->comb[k].at = at;
        s->comb[k].damp = last;
    }
    for (int c = 0; c < 2; c++) {
        float side[BLOCK];
        memcpy(side, sum, (size_t)n * sizeof *side);
        for (int k = 0; k < 2; k++) {
            float *buffer = s->pass[c][k].buffer;
            int at = s->pass[c][k].at, length = s->pass[c][k].length;
            for (int i = 0; i < n; i++) {
                float old = buffer[at];
                buffer[at] = side[i] + old * 0.5f + TINY;
                side[i] = old - side[i];
                if (++at == length)
                    at = 0;
            }
            s->pass[c][k].at = at;
        }
        float *x = c ? r : l;
        for (int i = 0; i < n; i++)
            x[i] = x[i] * dry + side[i] * wet;
    }
}

void effects_process(EffectsState *s, const Effects *fx, int16_t *samples, size_t frames, unsigned channels,
                     unsigned rate)
{
    if (channels < 1 || channels > 2 || rate == 0)
        return;
    if (!effects_process_any(fx)) {
        s->now = *fx; /* so echo and reverb start silent when they are turned on again */
        return;
    }
    prepare(s, fx, rate);
    const float hz = (float)rate;
    const bool stereo = channels == 2;

    while (frames > 0) {
        int n = frames < BLOCK ? (int)frames : BLOCK;
        float l[BLOCK], r[BLOCK];
        for (int i = 0; i < n; i++) {
            l[i] = samples[(size_t)i * channels];
            r[i] = stereo ? samples[(size_t)i * 2 + 1] : l[i];
        }

        /* A song with one channel has nothing but a middle: it is left as it is rather than silenced. */
        if ((fx->blurry || fx->karaoke) && stereo)
            do_middle(s, fx->karaoke, l, r, n, hz);
        if (fx->radio) {
            do_radio(s, l, n, 0, hz);
            do_radio(s, r, n, 1, hz);
        }
        if (fx->underwater) {
            s->wobble += 2.0f * PI * 0.35f * (float)n / hz;
            if (s->wobble > 2.0f * PI)
                s->wobble -= 2.0f * PI;
            float take = one_pole(520.0f + 220.0f * sinf(s->wobble), hz);
            for (int c = 0; c < 2; c++) {
                float *x = c ? r : l, a = s->muffle[c][0], b = s->muffle[c][1];
                for (int i = 0; i < n; i++) {
                    a += (x[i] - a) * take;
                    b += (a - b) * take;
                    x[i] = b * 1.5f;
                }
                s->muffle[c][0] = a;
                s->muffle[c][1] = b;
            }
        }
        if (fx->bits) {
            const float step = 8000.0f / hz; /* 8000 samples a second, of 5 bits */
            for (int i = 0; i < n; i++) {
                s->hold += step;
                if (s->hold >= 1.0f) {
                    s->hold -= 1.0f;
                    s->held[0] = floorf(l[i] / 2048.0f + 0.5f) * 2048.0f;
                    s->held[1] = floorf(r[i] / 2048.0f + 0.5f) * 2048.0f;
                }
                l[i] = s->held[0] * 0.9f;
                r[i] = s->held[1] * 0.9f;
            }
        }
        if (fx->around && stereo) {
            float before = sinf(s->phase);
            s->phase += 2.0f * PI * 0.12f * (float)n / hz;
            if (s->phase > 2.0f * PI)
                s->phase -= 2.0f * PI;
            float pan = before, move = (sinf(s->phase) - before) / (float)n;
            for (int i = 0; i < n; i++, pan += move) {
                float middle = (l[i] + r[i]) * 0.5f;
                l[i] = (l[i] * 0.35f + middle * 0.65f) * (0.62f - 0.5f * pan);
                r[i] = (r[i] * 0.35f + middle * 0.65f) * (0.62f + 0.5f * pan);
            }
        }
        if (fx->echo != ECHO_OFF) {
            const float feedback = k_echoes[fx->echo].feedback, level = k_echoes[fx->echo].level;
            for (int i = 0; i < n; i++) {
                int16_t *old = s->echo[s->echo_at];
                float el = old[0], er = old[1];
                /* Crossing over: each repeat comes from the other side. */
                old[0] = to_sample(l[i] * 0.8f + er * feedback);
                old[1] = to_sample(r[i] * 0.8f + el * feedback);
                l[i] = l[i] * 0.85f + el * level;
                r[i] = r[i] * 0.85f + er * level;
                if (++s->echo_at >= s->echo_length)
                    s->echo_at = 0;
            }
        }
        if (fx->reverb != REVERB_OFF)
            do_reverb(s, fx->reverb, l, r, n);

        for (int i = 0; i < n; i++) {
            if (stereo) {
                samples[(size_t)i * 2] = to_sample(l[i]);
                samples[(size_t)i * 2 + 1] = to_sample(r[i]);
            } else {
                samples[i] = to_sample((l[i] + r[i]) * 0.5f);
            }
        }
        samples += (size_t)n * channels;
        frames -= (size_t)n;
    }
}
