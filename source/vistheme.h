#ifndef VISTHEME_H
#define VISTHEME_H

/*
 * Visualizer themes from the SD card: a folder with a theme.txt and PNG pictures.
 *
 * theme.txt is a list of layers (pictures, shapes, text, the cover) whose places,
 * sizes and so on are little formulas, worked out again for every frame, so they
 * can move with the music. docs/THEMES.md is the guide for people who make them.
 *
 * Portable: no 3DS dependencies, unit-tested on the host. This part reads the
 * file and works out the numbers; visualizers.c draws. Theme files come from
 * anyone, so nothing in one can read or write out of bounds, name a file outside
 * its folder, or run for ever: functions can only use earlier ones (no loops),
 * and a frame's sums stop at VT_FUEL steps.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VT_FILE        "theme.txt"
#define VT_FILE_MAX    (96 * 1024)
#define VT_NAME_MAX    40
#define VT_ERROR_MAX   120
#define VT_PICTURES    6
#define VT_PICTURE_MAX 512                 /* pixels a side */
#define VT_PIXELS_MAX  (4 * 512 * 512)     /* all of a theme's pictures, as the textures they become */
#define VT_LAYERS      64
#define VT_SETS        8
#define VT_PARTICLES   320
#define VT_SET_MAX     128                 /* particles of one kind */
#define VT_KEEP_MAX    12
#define VT_COPIES_MAX  512                 /* of one layer */
#define VT_FUEL        120000              /* steps of arithmetic for one frame */
#define VT_COLORS      8

/* The music and the song, as formulas see them. */
typedef struct {
    float t;          /* seconds, for things that move by themselves (0 with animations off) */
    float level, bass, beat;
    bool  on_beat;    /* a beat right now (one step) */
    bool  playing, anim, dark, cover, lyrics, line, new_song;
    float line_time;  /* seconds since the lyric line began */
    float seconds, length;
    int   upcoming;   /* songs after this one */
    const float *bands;  /* 0..1, low to high */
    int   band_count;
    const float *wave;   /* -1..1 */
    int   wave_count;
} VtMusic;

typedef enum {
    VT_GRADIENT, VT_BOX, VT_CIRCLE, VT_LINE, VT_PICTURE, VT_COVER, VT_TEXT, VT_LYRIC, VT_SONG
} VtLayerType;

/* A layer's numbers. */
typedef enum {
    VP_X, VP_Y, VP_W, VP_H, VP_X2, VP_Y2, VP_RADIUS, VP_ANGLE, VP_ALPHA, VP_FLIP, VP_TINT, VP_PICK, VP_SIZE, VP_MIN,
    VP_LINES, VP_ARTIST_SIZE, VP_ARTIST_MIN, VP_LYRIC_SIZE, VP_LYRIC_MIN, VP_LYRIC_LINES, VP_GAP, VP_WHICH, VP_DEPTH,
    VP_PART_X, VP_PART_Y, VP_PART_W, VP_PART_H, VP_COUNT
} VtProp;

typedef enum { VT_FONT_SYSTEM, VT_FONT_CUTE, VT_FONT_MONO, VT_FONT_MARKER, VT_FONT_SANS, VT_FONT_PIXEL } VtFont;
typedef enum {
    VT_SAY_TITLE, VT_SAY_ARTIST, VT_SAY_ALBUM, VT_SAY_LYRIC, VT_SAY_NEXT_TITLE, VT_SAY_NEXT_ARTIST, VT_SAY_TIME,
    VT_SAY_LENGTH, VT_SAY_WORDS
} VtSay;
typedef enum { VT_ALIGN_LEFT, VT_ALIGN_CENTER, VT_ALIGN_RIGHT } VtAlign;
typedef enum { VT_BUILTIN_GLOW, VT_BUILTIN_FLARE, VT_BUILTIN_SMOKE, VT_BUILTIN_BUBBLE, VT_BUILTIN_HEART,
               VT_BUILTIN_SPARK, VT_BUILTIN_COUNT } VtBuiltin;

typedef enum { VC_RGBA, VC_ACCENT, VC_ACCENT_LIGHT, VC_COVER1, VC_COVER2, VC_COVER3 } VtColorKind;
typedef struct {
    uint8_t kind;
    uint8_t r, g, b, a;
} VtColor;
/* The colours to pick from, in the light look and in the dark one. */
typedef struct {
    uint8_t count[2];
    VtColor c[2][VT_COLORS];
} VtColors;

typedef struct {
    uint8_t  type;
    int8_t   each;          /* the particles it is drawn for, or -1 */
    int8_t   picture;       /* the theme's picture, or -1 - VtBuiltin */
    uint8_t  say, align, font;
    bool     sharp, shadow, typed, lyric; /* `sharp`: the 8-bit look of a box or the cover; `lyric`: a song's lyric line */
    uint32_t has;           /* which VtProps the theme gives (bits) */
    VtColors color, color2, color3;
    char     words[96];
    int      code[VP_COUNT], count, show;
    int      let_first, let_count;
    float    height;        /* of a song or text the last time it was drawn (vistheme_measured) */
    float    slide;         /* a song's lyric part, sliding (kept by the drawing code) */
    char     name[24];
} VtLayer;

typedef struct {
    char file[64];
    char name[24];
    bool sharp;             /* hard-edged pixels */
    int  w, h;              /* filled in by vistheme_load */
} VtPicture;

typedef struct VisTheme VisTheme;

/* Reads a theme from its text. NULL, and what is wrong ("Line 12: ..."), if it can't be used. */
VisTheme *vistheme_parse(const char *text, char *error, size_t error_size);
/* The same from a folder, looking at its pictures too (their sizes; they are loaded by whoever draws). */
VisTheme *vistheme_load(const char *folder, char *error, size_t error_size);
void      vistheme_free(VisTheme *t);

/* Only the name (and preview picture's file name, "" if none) from a folder's theme.txt. False if there is none. */
bool vistheme_peek(const char *folder, char *name, size_t name_size, char *preview, size_t preview_size);

const char      *vistheme_name(const VisTheme *t);
int              vistheme_picture_count(const VisTheme *t);
const VtPicture *vistheme_picture(const VisTheme *t, int i);
/* What the clock at the top is read against: 1 light, 0 dark, -1 like the app's look. */
int              vistheme_light(const VisTheme *t);

/* The side of the square texture a picture needs (a power of two from 8 up), or 0 if it is too big. */
int vistheme_texture_size(int w, int h);
/* A PNG file's size, from its first 24 bytes. */
bool vistheme_png_size(const uint8_t *head, size_t size, int *w, int *h);

/* Starts it over: particles gone, values at 0. */
void vistheme_start(VisTheme *t, uint32_t seed);
/* A 60th of a second. With animations off only its plain values are worked out. */
void vistheme_step(VisTheme *t, const VtMusic *m);

/* Drawing: vistheme_frame, then for each layer vistheme_begin and vistheme_next until it returns NULL. */
void           vistheme_frame(VisTheme *t, const VtMusic *m);
int            vistheme_layer_count(const VisTheme *t);
void           vistheme_begin(VisTheme *t, int layer);
/* The layer's next copy, its numbers in out[VP_COUNT]; NULL after the last. */
VtLayer       *vistheme_next(VisTheme *t, float *out);
/* The colour a copy uses: `pick` counts round the list. */
const VtColor *vistheme_color(const VtColors *c, bool dark, float pick);
/* True once a frame needed more than VT_FUEL steps (what came after was left out). */
bool           vistheme_too_heavy(const VisTheme *t);

/* For tests: works out one formula. */
bool vistheme_eval(VisTheme *t, const char *formula, float *value, char *error, size_t error_size);

#endif
