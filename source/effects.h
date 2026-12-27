#ifndef EFFECTS_H
#define EFFECTS_H

/*
 * Sound effects, for fun (Now Playing > Effects): filters that can be combined,
 * echo and reverb. The speed is only kept here: the audio engine plays the
 * samples faster or slower, so the pitch goes with it, like a tape.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { REVERB_OFF, REVERB_ROOM, REVERB_HALL, REVERB_CATHEDRAL, REVERB_COUNT } ReverbPreset;
typedef enum { ECHO_OFF, ECHO_SHORT, ECHO_LONG, ECHO_COUNT } EchoPreset;

#define SPEED_MIN  50   /* percent */
#define SPEED_MAX  200
#define SPEED_STEP 5

typedef struct {
    bool blurry;      /* only what differs between left and right: what is in the middle (often the voice) goes */
    bool karaoke;     /* the same, but the bass stays */
    bool radio;       /* a small old radio */
    bool underwater;  /* muffled, slowly wobbling */
    bool bits;        /* few, coarse samples, like an old game console */
    bool around;      /* the sound slowly circles from side to side */
    int  reverb;      /* ReverbPreset */
    int  echo;        /* EchoPreset */
    int  speed;       /* percent */
} Effects;

void effects_defaults(Effects *fx);        /* everything off, normal speed */
bool effects_any(const Effects *fx);       /* something is on (the speed too) */
bool effects_process_any(const Effects *fx); /* something effects_process has to do */

#define EFFECTS_COMBS     4
#define EFFECTS_COMB_MAX  2600
#define EFFECTS_PASS_MAX  700
#define EFFECTS_ECHO_MAX  22000 /* frames: 0.45 s at 48 kHz */

typedef struct {
    Effects  now;            /* what the state below belongs to */
    unsigned rate;
    float    low[2], high[2], radio[2][2], muffle[2][2]; /* simple filters' memory, per channel */
    float    phase, wobble;
    float    held[2];
    float    hold;
    struct {
        float buffer[EFFECTS_COMB_MAX];
        int   length, at;
        float damp;
    } comb[EFFECTS_COMBS];
    struct {
        float buffer[EFFECTS_PASS_MAX];
        int   length, at;
    } pass[2][2];            /* per channel: different lengths make the reverb wide */
    int16_t  echo[EFFECTS_ECHO_MAX][2];
    int      echo_length, echo_at;
} EffectsState;

/* Forgets the sound so far (another song, a jump), so no old echo is heard. */
void effects_reset(EffectsState *s);
/* Applies the effects to interleaved samples in place. */
void effects_process(EffectsState *s, const Effects *fx, int16_t *samples, size_t frames, unsigned channels,
                     unsigned rate);

#endif
