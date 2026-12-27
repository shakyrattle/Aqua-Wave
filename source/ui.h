#ifndef UI_H
#define UI_H

/*
 * Drawing toolkit on top of citro2d: glossy panels, buttons, text and icons.
 *
 * Mostly drawn from primitives at runtime, so the look stays sharp at native
 * resolution (a few visualizers use pictures from assets/). Text uses the
 * console's system font, or a rounded cute font for some visualizers.
 */

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>

#define UI_DEPTH 0.5f

typedef enum {
    UI_ALIGN_LEFT,
    UI_ALIGN_CENTER,
    UI_ALIGN_RIGHT
} UiAlign;

typedef enum {
    UI_BUTTON_PRIMARY,    /* aqua, for the main action */
    UI_BUTTON_SECONDARY   /* white glass */
} UiButtonStyle;

typedef struct {
    float x, y, w, h;
} UiRect;

bool ui_init(void);
void ui_exit(void);
void ui_begin_frame(void); /* call after C3D_FrameBegin */

bool ui_rect_contains(UiRect r, float x, float y);

/*
 * Moves and fades everything drawn until the matching ui_pop() (they nest).
 * Used for transitions: sliding lists, overlays fading in.
 */
void ui_push(float dx, float dy, float alpha);
void ui_pop(void);
/*
 * Draws what follows `scale` times smaller or larger, with its origin (0, 0)
 * at (x, y) (inside any ui_push offset). Used for the picker's previews,
 * which are laid out at one size and shown smaller. Not nested.
 */
void ui_view_begin(float x, float y, float scale);
void ui_view_end(void);
/* Everything drawn until ui_turn_end is turned by `angle` radians around (cx, cy) (text included); it may sit inside a
 * view, but not inside another turn. */
void ui_turn_begin(float cx, float cy, float angle);
void ui_turn_end(void);
uint32_t ui_with_alpha(uint32_t color, uint8_t alpha);

/*
 * Stereoscopic 3D: the upper screen is drawn once for each eye (ui_set_eye: -1 left, 1 right, times how far the 3D
 * slider is up; 0 when it is off). What is drawn between ui_depth and ui_pop lies `depth` pixels behind the screen
 * (or in front of it, below 0): each eye sees it that far to its own side. Keep it between -5 and 6, so eyes don't tire.
 * A plain background stays at 0: a shifted one would leave a gap at the screen's edge, and nobody can see how deep a
 * plain colour is.
 */
void ui_set_eye(float eye);
float ui_eye(void);
void ui_depth(float depth);

/* ---- Shapes ---------------------------------------------------------------- */

void ui_rect(float x, float y, float w, float h, uint32_t color);
void ui_rect_vgrad(float x, float y, float w, float h, uint32_t top, uint32_t bottom);
void ui_round_rect(float x, float y, float w, float h, float r, uint32_t color);
void ui_round_rect_vgrad(float x, float y, float w, float h, float r, uint32_t top, uint32_t bottom);
void ui_circle(float cx, float cy, float r, uint32_t color);
void ui_ellipse(float x, float y, float w, float h, uint32_t color);
void ui_line(float x0, float y0, float x1, float y1, float thickness, uint32_t color);

/* Soft highlight across the upper part of a shape (the "Aero" sheen). */
void ui_gloss(float x, float y, float w, float h, float r);

/* White glass panel with an edge, drop shadow and sheen. */
void ui_panel(float x, float y, float w, float h, float r);

/* Glossy button background. Returns the vertical offset to apply to its content. */
float ui_button(UiRect r, UiButtonStyle style, bool pressed, bool enabled);

/* ---- Text -------------------------------------------------------------------- */

typedef enum {
    UI_FONT_SYSTEM, /* the console's font */
    UI_FONT_CUTE,   /* Cherry Bomb One (Cute Cat); text with a character it lacks uses the system font */
    UI_FONT_MONO,   /* Bitstream Vera Sans Mono (Terminal), every character the same width; the same fallback */
    UI_FONT_MARKER, /* Permanent Marker (Okay Hey), a hand-drawn brush; the same fallback */
    UI_FONT_SANS,   /* Droid Sans Bold (for themes from the SD card); the same fallback */
    UI_FONT_COUNT
} UiFont;

/* The font for the text functions below until changed again (set it back to UI_FONT_SYSTEM after use). */
void ui_set_font(UiFont font);

float ui_line_height(float scale);
float ui_text_width(const char *s, float scale);
float ui_text_measure(const char *s, float scale); /* the same without the text cache: for many words measured once (lyrics) */

/* Single line; shortened with "..." when wider than max_w (0 = no limit). */
void ui_text(const char *s, float x, float y, float scale, uint32_t color, UiAlign align, float max_w);

/* Single line vertically centred in a band of height h. */
void ui_text_vcenter(const char *s, float x, float y, float h, float scale, uint32_t color,
                     UiAlign align, float max_w);

/* Word-wrapped left-aligned text; the last allowed line is shortened. Returns lines drawn. */
int ui_text_wrapped(const char *s, float x, float y, float scale, uint32_t color, float max_w,
                    int max_lines, UiAlign align);

/* Button-hint badge such as (A) or [SELECT], drawn from x. Returns its width. */
float ui_key_badge(const char *label, float x, float cy);
float ui_key_badge_width(const char *label);

/* Small rounded label such as a format tag, drawn from x. Returns its width. */
float ui_chip(const char *label, float x, float cy, uint32_t background, uint32_t ink);
float ui_chip_width(const char *label);

/* ---- Cover art ------------------------------------------------------------------------ */

/* Replaces the cover picture: COVER_SIZE x COVER_SIZE RGBA pixels (see cover.h). */
bool ui_cover_upload(const uint8_t *rgba);
/* Small covers for Home's cards (a COVER_SIZE square, shown halved), in numbered slots. */
#define UI_LIST_COVER  9   /* the first of those for lists */
#define UI_LIST_COVERS 24
#define UI_HOME_COVERS (UI_LIST_COVER + UI_LIST_COVERS)
bool ui_home_cover_upload(int slot, const uint8_t *rgba);
void ui_home_cover_draw(int slot, float x, float y, float size);
/* Draws the cover picture as a square of `size` pixels. */
void ui_cover_draw(float x, float y, float size);
/* The cover turned by `angle` radians around (cx, cy), tinted: blend 0 keeps its colours, 1 paints it in `tint`. */
void ui_cover_draw_rotated(float cx, float cy, float size, float angle, uint32_t tint, float blend);
/*
 * A vertical slice of the cover (from u0 to u1 across, 0..1) stretched over the
 * rectangle: side by side, slices of different heights draw it in perspective.
 */
void ui_cover_draw_slice(float u0, float u1, float x, float y, float w, float h, uint32_t tint);
/* The blurred copy (COVER_BLUR_SIZE square, see cover.h), drawn around (cx, cy), turned by `angle` radians. */
bool ui_blur_upload(const uint8_t *rgba);
void ui_blur_draw(float cx, float cy, float size, float angle, float alpha);
/* A soft, wispy puff of smoke w x h around (cx, cy), in `color` (its alpha sets how thick). */
void ui_smoke_draw(float cx, float cy, float w, float h, float angle, uint32_t color);

/* Soft pictures made from code at start, for the visualizers. */
#define UI_THEME_PICTURES 6   /* VT_PICTURES */
#define UI_THEME_PREVIEWS 24
typedef enum {
    UI_SPRITE_SMOKE,   /* a wispy white puff */
    UI_SPRITE_GLOW,    /* a soft round white light */
    UI_SPRITE_BUBBLE,  /* a soap bubble with a rim, rainbow sheen and highlights (its own colours) */
    UI_SPRITE_FLARE,   /* a twinkle: a bright point with a glow and two crossing rays */
    UI_SPRITE_HOLE,    /* a black hole with its glowing disc, bent over and under it (its own colours; draw it 2:1) */
    /* Cute Cat's, from pictures in assets/: */
    UI_SPRITE_PAW,     /* a paw print (white) */
    UI_SPRITE_FISH,    /* a little fish, facing left, with an eye (white) */
    UI_SPRITE_YARN,    /* a ball of yarn with its loose thread going up to the right (white, about 2:1 across) */
    UI_SPRITE_HEART,   /* a heart (white) */
    UI_SPRITE_SPARK,   /* a four-pointed sparkle (white) */
    UI_SPRITE_CAT,     /* a calico cat peeking up with its front paws, in the lower middle half (its own colours) */
    /* Spritesheets (draw a part with ui_sprite_part): */
    UI_SPRITE_RAIN,    /* Rainy Window's window, day and night, and a photo frame (512 x 512, see make_rain_sheet.py) */
    UI_SPRITE_RAIN_SKY,/* Rainy Window's view outside, out of focus: day on top, night below (512 x 512) */
    UI_SPRITE_RAIN_GLASS, /* Rainy Window's glass: tiny drops and mist, day and night; rain streaks, trails */
    UI_SPRITE_RAIN_DROPS, /* Rainy Window's drops, each refracting the view where it sits (32 x 32 cells) */
    UI_SPRITE_OKAY,    /* Okay Hey's grunge, brush strokes and splatters, white (512 x 512, make_okay_sheet.py) */
    /* Read from the SD card (ui_picture_file): the shown theme's pictures, and the themes' previews for the picker. */
    UI_SPRITE_THEME,
    UI_SPRITE_THEME_LAST = UI_SPRITE_THEME + UI_THEME_PICTURES - 1,
    UI_SPRITE_PREVIEW,
    UI_SPRITE_PREVIEW_LAST = UI_SPRITE_PREVIEW + UI_THEME_PREVIEWS - 1,
    UI_SPRITE_COUNT
} UiSprite;

/*
 * Which PNG file a UI_SPRITE_THEME or UI_SPRITE_PREVIEW sprite is ("" for none): read the first time it is drawn, as the
 * built-in ones are. A theme's picture keeps its size, in the top left of a `size` x `size` texture; a preview is
 * stretched over its whole texture. It changes at the start of the next frame, when nothing is being drawn with the old one.
 */
void ui_picture_file(UiSprite sprite, const char *path, int size, bool sharp);
/* Asks for a sprite without drawing it. */
void ui_sprite_prepare(UiSprite sprite);

/*
 * Draws a sprite stretched to w x h around (cx, cy), turned by `angle` radians.
 * blend 1 paints it in `color`; blend 0 keeps its own colours. The alpha of
 * `color` fades it either way.
 */
/*
 * Sprites are made the first time they are drawn, at most one a frame (decoding a big picture is slow), except while
 * eager (the upper screen's visualizer: everything it draws must be there). ui_sprites_waiting says one was put off
 * during the last frame, so the screens must be drawn again.
 */
void ui_sprites_eager(bool eager);
bool ui_sprites_waiting(void);
unsigned ui_put_off_count(void); /* goes up each time a sprite or font was left out: the same after drawing = all there */
void ui_sprite(UiSprite sprite, float cx, float cy, float w, float h, float angle, uint32_t color, float blend);
/*
 * Draws the part of a spritesheet at (sx, sy), sw x sh of its pixels, stretched to
 * w x h around (cx, cy), turned by `angle` and mirrored left to right with flip_x.
 */
void ui_sprite_part(UiSprite sheet, int sx, int sy, int sw, int sh, float cx, float cy, float w, float h, float angle,
                    bool flip_x, uint32_t color, float blend);

/* The cover reduced to 32 x 32 blocks in an 8-bit console's colours, drawn with hard edges. */
void ui_cover_draw_pixel(float x, float y, float size);

/* ---- Icons (centred on cx, cy; s is the nominal size in pixels) -------------- */

void ui_icon_play(float cx, float cy, float s, uint32_t color);
void ui_icon_pause(float cx, float cy, float s, uint32_t color);
void ui_icon_prev(float cx, float cy, float s, uint32_t color);
void ui_icon_next(float cx, float cy, float s, uint32_t color);
void ui_icon_note(float cx, float cy, float s, uint32_t color);
void ui_icon_folder(float cx, float cy, float s);
void ui_icon_warning(float cx, float cy, float s);
void ui_icon_error(float cx, float cy, float s);
void ui_icon_info(float cx, float cy, float s);
void ui_icon_chevron(float cx, float cy, float s, bool left, uint32_t color);
void ui_icon_levels(float cx, float cy, float s, uint32_t color, unsigned frame, bool animate);
/* percent: 0-100 charge, filled in proportion. */
void ui_icon_battery(float x, float y, int percent, bool charging);
void ui_icon_gear(float cx, float cy, float s, uint32_t color, uint32_t hole);
void ui_icon_person(float cx, float cy, float s, uint32_t color);
void ui_icon_search(float cx, float cy, float s, uint32_t color, uint32_t background); /* magnifier */
void ui_icon_heart(float cx, float cy, float s, uint32_t color);
void ui_icon_heart_outline(float cx, float cy, float s, float thickness, uint32_t color);
void ui_icon_clock(float cx, float cy, float s, uint32_t color, uint32_t background);
void ui_icon_rising(float cx, float cy, float s, uint32_t color); /* three bars, rising: most played */
void ui_icon_disc(float cx, float cy, float s, uint32_t color, uint32_t hole);
void ui_icon_check(float cx, float cy, float s, uint32_t color);
void ui_icon_list(float cx, float cy, float s, uint32_t color);
void ui_icon_queue(float cx, float cy, float s, bool first, uint32_t color);
void ui_triangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t color);
/* Shapes whose colour blends between their corners (soft ribbons and glows). */
void ui_triangle_grad(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2,
                      uint32_t c2);
void ui_quad_grad(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2, uint32_t c2,
                  float x3, float y3, uint32_t c3);
/* A four-pointed twinkle of radius r. */
void ui_sparkle(float cx, float cy, float r, uint32_t color);
void ui_icon_plus(float cx, float cy, float s, uint32_t color);
void ui_icon_minus(float cx, float cy, float s, uint32_t color);
void ui_icon_arrow(float cx, float cy, float s, bool up, uint32_t color);
void ui_icon_pencil(float cx, float cy, float s, uint32_t color);
void ui_icon_trash(float cx, float cy, float s, uint32_t color, uint32_t background);
void ui_icon_export(float cx, float cy, float s, uint32_t color);
void ui_icon_copy(float cx, float cy, float s, uint32_t color, uint32_t background);
void ui_icon_shuffle(float cx, float cy, float s, uint32_t color);
void ui_icon_repeat(float cx, float cy, float s, bool one, uint32_t color);
void ui_icon_moon(float cx, float cy, float s, uint32_t color, uint32_t background);
void ui_spinner(float cx, float cy, float r, uint32_t color, unsigned frame);

#endif
