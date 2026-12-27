#ifndef THEME_H
#define THEME_H

/*
 * Visual identity: colour roles, type scale and screen layout.
 *
 * Follows docs/DESIGN.md: light, airy surfaces (or a calm dark variant), one
 * identity colour chosen by the listener (aqua blue by default), and a warm
 * contrasting highlight for focus and active states.
 *
 * Colours are computed at runtime by theme_apply() from the light/dark mode
 * and the accent preset, so the COL_* names below read the current palette.
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 */

#include <stdbool.h>
#include <stdint.h>

/* Colour in citro2d's format (same layout as C2D_Color32), usable in constant expressions. */
#define UI_RGBA(r, g, b, a) \
    ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16) | ((uint32_t)(a) << 24))

typedef enum {
    THEME_LIGHT,
    THEME_DARK
} ThemeMode;

typedef struct {
    /* Background: quiet support for the content. */
    uint32_t bg_top_high, bg_top_low, bg_bottom, list_bg, decor_soft, decor_tint;
    /* Surfaces: solid panels that carry text. */
    uint32_t panel_top, panel_bottom, panel_edge, shadow, gloss_top, gloss_bottom, scrim;
    /* Primary: the identity (accent) colour, for navigation and the main action. */
    uint32_t primary_light, primary, primary_dark, primary_pressed, header_top, header_bottom;
    uint32_t primary_ink;  /* accent-coloured text and small icons on surfaces */
    uint32_t icon;         /* accent-coloured larger icons on surfaces */
    /* Focus: selected, focused and active states. */
    uint32_t focus, focus_soft;
    /* Neutral: labels, dividers and secondary information. */
    uint32_t text, text_muted, text_on_primary, text_shadow, divider, chip_bg, pressed_row;
    uint32_t scroll_track, scroll_thumb, key_bg;
    uint32_t disabled_top, disabled_bottom, disabled_edge, disabled_icon;
    uint32_t art_idle_top, art_idle_bottom, art_idle_icon;
    /* Status backgrounds and text (always paired with an icon or words). */
    uint32_t warning_text, warning_soft, error_text, error_soft, info_soft;
} ThemeColors;

extern ThemeColors g_colors;

/* Rebuilds g_colors. An out-of-range accent falls back to the default. */
void theme_apply(ThemeMode mode, int accent);

/* Accent presets. Index 0 is the default (aqua blue). */
int         theme_accent_count(void);
int         theme_accent_default(void);
const char *theme_accent_key(int accent);    /* stable id stored in settings, e.g. "aqua" */
const char *theme_accent_name(int accent);   /* display name, e.g. "Aqua" */
uint32_t    theme_accent_swatch(int accent); /* the preset's main colour */
int         theme_accent_find(const char *key); /* -1 if unknown */

/* WCAG contrast ratio between two opaque colours (1.0 to 21.0). */
float theme_contrast(uint32_t a, uint32_t b);

/*
 * The current colours for the computer transfer web page, as JSON:
 * {"dark":true,"colors":{"--primary":"#1f9ed6",...}} with the page's CSS
 * variable names. Returns false if `out` is too small.
 */
#include <stdbool.h>
#include <stddef.h>
bool theme_web_json(ThemeMode mode, char *out, size_t size);
uint32_t theme_mix(uint32_t a, uint32_t b, float t);

/* ---- Palette roles (current theme) ---------------------------------------- */

#define COL_BG_TOP_HIGH      (g_colors.bg_top_high)
#define COL_BG_TOP_LOW       (g_colors.bg_top_low)
#define COL_BG_BOTTOM        (g_colors.bg_bottom)
#define COL_LIST_BG          (g_colors.list_bg)
#define COL_DECOR_SOFT       (g_colors.decor_soft)
#define COL_DECOR_TINT       (g_colors.decor_tint)

#define COL_PANEL_TOP        (g_colors.panel_top)
#define COL_PANEL_BOTTOM     (g_colors.panel_bottom)
#define COL_PANEL_EDGE       (g_colors.panel_edge)
#define COL_SHADOW           (g_colors.shadow)
#define COL_GLOSS_TOP        (g_colors.gloss_top)
#define COL_GLOSS_BOTTOM     (g_colors.gloss_bottom)
#define COL_SCRIM            (g_colors.scrim)

#define COL_PRIMARY_LIGHT    (g_colors.primary_light)
#define COL_PRIMARY          (g_colors.primary)
#define COL_PRIMARY_DARK     (g_colors.primary_dark)
#define COL_PRIMARY_PRESSED  (g_colors.primary_pressed)
#define COL_HEADER_TOP       (g_colors.header_top)
#define COL_HEADER_BOTTOM    (g_colors.header_bottom)
#define COL_PRIMARY_INK      (g_colors.primary_ink)
#define COL_ICON             (g_colors.icon)

#define COL_FOCUS            (g_colors.focus)
#define COL_FOCUS_SOFT       (g_colors.focus_soft)

#define COL_TEXT             (g_colors.text)
#define COL_TEXT_MUTED       (g_colors.text_muted)
#define COL_TEXT_ON_PRIMARY  (g_colors.text_on_primary)
#define COL_TEXT_SHADOW      (g_colors.text_shadow)
#define COL_DIVIDER          (g_colors.divider)
#define COL_CHIP_BG          (g_colors.chip_bg)
#define COL_PRESSED_ROW      (g_colors.pressed_row)
#define COL_SCROLL_TRACK     (g_colors.scroll_track)
#define COL_SCROLL_THUMB     (g_colors.scroll_thumb)
#define COL_KEY_BG           (g_colors.key_bg)
#define COL_DISABLED_TOP     (g_colors.disabled_top)
#define COL_DISABLED_BOTTOM  (g_colors.disabled_bottom)
#define COL_DISABLED_EDGE    (g_colors.disabled_edge)
#define COL_DISABLED_ICON    (g_colors.disabled_icon)
#define COL_ART_IDLE_TOP     (g_colors.art_idle_top)
#define COL_ART_IDLE_BOTTOM  (g_colors.art_idle_bottom)
#define COL_ART_IDLE_ICON    (g_colors.art_idle_icon)

#define COL_WARNING_TEXT     (g_colors.warning_text)
#define COL_WARNING_SOFT     (g_colors.warning_soft)
#define COL_ERROR_TEXT       (g_colors.error_text)
#define COL_ERROR_SOFT       (g_colors.error_soft)
#define COL_INFO_SOFT        (g_colors.info_soft)

/* Fixed colours, the same in every theme. */
#define COL_WHITE            UI_RGBA(0xFF, 0xFF, 0xFF, 0xFF)
#define COL_INK_DARK         UI_RGBA(0x14, 0x2A, 0x38, 0xFF) /* marks drawn on bright icons */
#define COL_FOLDER_BODY      UI_RGBA(0xF7, 0xC5, 0x4C, 0xFF)
#define COL_FOLDER_TAB       UI_RGBA(0xE0, 0xA3, 0x2A, 0xFF)
#define COL_WARNING          UI_RGBA(0xF2, 0xA3, 0x1B, 0xFF)
#define COL_ERROR            UI_RGBA(0xD2, 0x45, 0x45, 0xFF)
#define COL_SUCCESS          UI_RGBA(0x2E, 0x9E, 0x5B, 0xFF)
#define COL_HEART            UI_RGBA(0xF0, 0x4E, 0x7A, 0xFF) /* a favourite's heart */

/* ---- Type scale (system font: 30px line at scale 1.0) ---------------------- */

#define TEXT_TITLE   0.62f
#define TEXT_HEADING 0.55f
#define TEXT_BODY    0.50f
#define TEXT_SMALL   0.44f
#define TEXT_TINY    0.38f

/* ---- Screens -------------------------------------------------------------- */

#define TOP_W     400
#define BOTTOM_W  320
#define SCREEN_H  240

/* Lower screen: header, scrolling list, transport bar. */
#define HEADER_H     30
#define LIST_Y       30
#define LIST_H       168
#define ROW_H        28
#define TRANSPORT_Y  (LIST_Y + LIST_H)
#define TRANSPORT_H  (SCREEN_H - TRANSPORT_Y)
#define LIST_RIGHT   306   /* rows end here; the scroll bar sits to the right */

/* Timing, in frames (the 3DS draws 60 per second). */
#define LOADING_DELAY_FRAMES 8    /* only show "loading" when a read is not instant */
#define TOAST_FRAMES         165
#define FLASH_FRAMES         8
#define TRACK_FLASH_FRAMES   30

#endif
