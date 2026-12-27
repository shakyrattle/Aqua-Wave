#ifndef SETTINGS_H
#define SETTINGS_H

/*
 * User settings and their file on the SD card.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 * The file is plain text, one "key = value" per line, so it can be read and
 * fixed by hand. Unknown keys and values are ignored, and anything missing
 * keeps its default, so older and newer versions of the app can share a file.
 */

#include <stdbool.h>
#include <stddef.h>

#include "sound.h"
#include "theme.h"

/* What the upper screen shows (Now Playing > Visualizer). */
typedef enum {
    VIS_CLASSIC,    /* the song card */
    VIS_LYRICS,     /* lyrics, when the song has them (else the card) */
    VIS_NOSTALGIC,  /* rainbow shapes zooming out of the middle, like the media players of old */
    VIS_FLOW,       /* the cover over a slowly moving blur of itself */
    VIS_BUBBLES,    /* glossy aero bubbles in a sky (day or night with the theme) */
    VIS_SPECTRUM,   /* bars over drifting particles and smoke */
    VIS_AURORA,     /* ribbons of light (pale or night sky with the theme) */
    VIS_DISC,       /* a spinning disc out of its case over a chrome grid (with the theme) */
    VIS_WII,        /* a grid of rounded tiles and a curved bar, after the console menus of the late 2000s ("tiles" before) */
    VIS_VAPOR,      /* a striped sun, palm trees and a neon grid floor (vaporwave) */
    VIS_3DS,        /* drifting squares in the cover's colours around a slowly turning disc case (handheld home menu) */
    VIS_VINYL,      /* a record player: the cover as the label of a spinning record, the sleeve beside it */
    VIS_MOVIE,      /* lyric videos of the late 2000s: the cover panning, word art lyrics, cheesy transitions */
    VIS_MEDIA,      /* a desktop media player of the early 2000s: blue window, bars and a wave */
    VIS_AMP,        /* a skinnable desktop player of the late 1990s: dark panel, green readout, spectrum */
    VIS_GALAXY,     /* a black hole in blues and purples, its disc of gas bent over it, and the Milky Way */
    VIS_SIMPLE,     /* only the cover, title and artist, white on black, still */
    VIS_PIXEL,      /* a music player as an 8-bit home console game would draw it: pixel font, chunky bars */
    VIS_CAT,        /* cute cats: a pattern of paws, fish and yarn, a peeking cat, a gentle wave */
    VIS_TERMINAL,   /* a text terminal in the accent colour: the song, bars and lyrics drawn with characters */
    VIS_BLOCKS,     /* a falling-blocks game playing itself to the music */
    VIS_RAIN,       /* a window with rain running down it over a cloudy sky (pictures from assets/) */
    VIS_OKAY,       /* black and white: a scrolling waveform and big brush-lettered lyrics, word by word */
    VIS_COUNT,
    VIS_CUSTOM = VIS_COUNT /* a theme from the SD card (vistheme.h), named by its folder */
} Visualizer;

#define VIS_THEME_FOLDER 64

/* The settings file's word for a built-in visualizer, and back (-1 if unknown). A theme is "theme:" and its folder. */
const char *visualizer_key(int visualizer);
int         visualizer_find(const char *key);

typedef struct {
    ThemeMode theme;
    int       accent;      /* index into the theme's accent presets */
    bool      animations;  /* transitions and motion; off saves battery */
    bool      smooth;      /* 2x2 anti-aliased drawing; off is lighter on the GPU and battery */
    bool      offline;     /* never use the network (no lyrics downloads, no computer transfer, no updates) */
    bool      updates;     /* ask GitHub now and then whether there is a new version */
    int       updates_day; /* when it last did (days since 1970) */
    bool      dim;         /* screens at a lower backlight level while the app runs */
    bool      screen_off;  /* the lower screen's light turns off after a while without input */
    bool      half_rate;   /* draw 30 frames a second instead of 60 */
    bool      even_volume; /* every song about as loud, from its loudness tags */
    int       equalizer;   /* EqPreset (sound.h) */
    int8_t    eq_levels[EQ_BANDS]; /* EQ_CUSTOM: decibels for each band */
    int       seek_step;   /* seconds Left/Right jump on the time bar (one of k_seek_steps) */
    int       language;    /* a Language (lang.h); LANG_AUTO follows the console */
    bool      clock_12h;   /* the clock as 2:05 PM rather than 14:05 */
    bool      list_spaced; /* library rows taller and easier to touch (Spaced) instead of Compact */
    int       visualizer;  /* Visualizer: what the upper screen shows while music plays */
    char      vis_theme[VIS_THEME_FOLDER]; /* VIS_CUSTOM: the theme's folder */
    bool      shuffle;
    int       repeat;      /* RepeatMode: 0 off, 1 all, 2 one */
    bool      welcomed;    /* the first-launch welcome was finished (or skipped) */
} Settings;

void settings_defaults(Settings *s);

/* Seek step choices, in seconds. */
#define SEEK_STEP_COUNT 4
extern const int k_seek_steps[SEEK_STEP_COUNT];
int  settings_seek_index(const Settings *s);   /* index into k_seek_steps */

/* The time of day as the clock shows it: "14:05", or "2:05 PM" with clock_12h. */
void settings_format_clock(const Settings *s, int hour, int minute, char *out, size_t size);

/* Battery saving: the options Settings > Battery saving turns on together. */
typedef enum { SAVER_OFF, SAVER_SOME, SAVER_ALL } SaverState;
SaverState settings_saver_state(const Settings *s);
void       settings_set_saver(Settings *s, bool on);   /* every option on, or the defaults (off) */

/* Applies every recognised "key = value" line of text to s. */
void settings_parse(Settings *s, const char *text);

/* Writes the settings file contents into out. Returns false if it does not fit. */
bool settings_format(const Settings *s, char *out, size_t out_size);

/* Reads the file into s. Returns false (leaving s unchanged) if it cannot be read.
   A file without a "welcome" line comes from a version before the welcome: it counts as seen. */
bool settings_load(Settings *s, const char *path);

/* Writes the file, creating its folders first. Returns false on failure. */
bool settings_save(const Settings *s, const char *path);

#endif
