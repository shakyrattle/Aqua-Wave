#include "theme.h"

#include <stddef.h>
#include <stdio.h>

#include <math.h>
#include <string.h>

#define RGB(r, g, b) UI_RGBA(r, g, b, 0xFF)

ThemeColors g_colors;

/*
 * Accent presets. Each pairs the identity colour (light, base and dark shades)
 * with a contrasting highlight used for focus and the playing state.
 * Keys are stored in the settings file, so never rename an existing key.
 */
typedef struct {
    const char *key;
    const char *name;
    uint32_t    light;
    uint32_t    base;
    uint32_t    dark;
    uint32_t    focus;
} AccentPreset;

static const AccentPreset k_accents[] = {
    { "aqua",   "Aqua",   RGB(0x5C, 0xCB, 0xF2), RGB(0x17, 0x93, 0xC9), RGB(0x0B, 0x5F, 0x8A), RGB(0xFF, 0x7E, 0x4F) },
    { "indigo", "Indigo", RGB(0x8E, 0xA4, 0xF7), RGB(0x3F, 0x5C, 0xD8), RGB(0x24, 0x38, 0x96), RGB(0xF2, 0x8A, 0x2E) },
    { "grape",  "Grape",  RGB(0xB7, 0x98, 0xF2), RGB(0x7B, 0x4D, 0xC7), RGB(0x4A, 0x2A, 0x84), RGB(0xF0, 0x90, 0x2A) },
    { "berry",  "Berry",  RGB(0xF4, 0x92, 0xBD), RGB(0xC8, 0x3A, 0x76), RGB(0x86, 0x1C, 0x4A), RGB(0x1E, 0xAE, 0x9C) },
    { "cherry", "Cherry", RGB(0xF4, 0x8C, 0x93), RGB(0xC7, 0x30, 0x3E), RGB(0x84, 0x18, 0x23), RGB(0x27, 0xA2, 0xDB) },
    { "sunset", "Sunset", RGB(0xFF, 0xB1, 0x6E), RGB(0xC2, 0x58, 0x0A), RGB(0x80, 0x37, 0x04), RGB(0x4A, 0xB0, 0xF2) },
    { "lime",   "Lime",   RGB(0x8C, 0xD9, 0x8E), RGB(0x2D, 0x87, 0x37), RGB(0x1A, 0x58, 0x22), RGB(0xFF, 0x7E, 0x4F) },
    { "silver", "Silver", RGB(0xAE, 0xBC, 0xC6), RGB(0x5A, 0x6B, 0x78), RGB(0x34, 0x42, 0x4D), RGB(0xFF, 0x7E, 0x4F) },
};

#define ACCENT_COUNT ((int)(sizeof k_accents / sizeof k_accents[0]))

static const uint32_t k_white = RGB(0xFF, 0xFF, 0xFF);
static const uint32_t k_black = RGB(0x00, 0x00, 0x00);

static uint32_t with_alpha(uint32_t color, uint8_t alpha)
{
    return (color & 0x00FFFFFFu) | ((uint32_t)alpha << 24);
}

uint32_t theme_mix(uint32_t a, uint32_t b, float t)
{
    if (t <= 0.0f)
        return a;
    if (t >= 1.0f)
        return b;
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        float ca = (float)((a >> shift) & 0xFF);
        float cb = (float)((b >> shift) & 0xFF);
        out |= ((uint32_t)(ca + (cb - ca) * t + 0.5f) & 0xFF) << shift;
    }
    return out;
}

static float channel_luminance(uint32_t c)
{
    float v = (float)(c & 0xFF) / 255.0f;
    return v <= 0.03928f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
}

static float luminance(uint32_t color)
{
    return 0.2126f * channel_luminance(color) +
           0.7152f * channel_luminance(color >> 8) +
           0.0722f * channel_luminance(color >> 16);
}

float theme_contrast(uint32_t a, uint32_t b)
{
    float la = luminance(a);
    float lb = luminance(b);
    float hi = la > lb ? la : lb;
    float lo = la > lb ? lb : la;
    return (hi + 0.05f) / (lo + 0.05f);
}

static void apply_light(ThemeColors *c, const AccentPreset *p)
{
    c->bg_top_high     = theme_mix(k_white, p->light, 0.27f);
    c->bg_top_low      = theme_mix(k_white, p->light, 0.05f);
    c->bg_bottom       = theme_mix(k_white, p->light, 0.07f);
    c->list_bg         = theme_mix(k_white, p->light, 0.02f);
    c->decor_soft      = with_alpha(k_white, 0x8C);
    c->decor_tint      = with_alpha(p->light, 0x38);

    c->panel_top       = k_white;
    c->panel_bottom    = theme_mix(k_white, p->base, 0.07f);
    c->panel_edge      = theme_mix(k_white, p->base, 0.38f);
    c->shadow          = with_alpha(theme_mix(p->dark, k_black, 0.3f), 0x2E);
    c->gloss_top       = with_alpha(k_white, 0xB0);
    c->gloss_bottom    = with_alpha(k_white, 0x14);
    c->scrim           = UI_RGBA(0x0B, 0x24, 0x33, 0x99);

    c->header_top      = theme_mix(p->light, p->base, 0.4f);
    c->header_bottom   = theme_mix(p->base, p->dark, 0.35f);
    c->primary_ink     = p->dark;
    c->icon            = p->base;

    c->focus_soft      = theme_mix(k_white, p->focus, 0.14f);

    c->text            = RGB(0x14, 0x2A, 0x38);
    c->text_muted      = RGB(0x4A, 0x66, 0x77);
    c->text_shadow     = with_alpha(theme_mix(p->dark, k_black, 0.3f), 0x80);
    c->divider         = theme_mix(k_white, p->base, 0.13f);
    c->chip_bg         = theme_mix(k_white, p->light, 0.18f);
    c->pressed_row     = theme_mix(k_white, p->light, 0.24f);
    c->scroll_track    = theme_mix(k_white, p->base, 0.12f);
    c->scroll_thumb    = theme_mix(k_white, p->base, 0.58f);
    c->key_bg          = RGB(0x2B, 0x45, 0x55);
    c->disabled_top    = RGB(0xF1, 0xF4, 0xF6);
    c->disabled_bottom = RGB(0xE2, 0xE8, 0xEC);
    c->disabled_edge   = RGB(0xC9, 0xD3, 0xDA);
    c->disabled_icon   = RGB(0xA4, 0xB2, 0xBC);
    c->art_idle_top    = theme_mix(k_white, p->base, 0.10f);
    c->art_idle_bottom = theme_mix(k_white, p->base, 0.22f);
    c->art_idle_icon   = with_alpha(k_white, 0xD0);

    c->warning_text    = RGB(0x8A, 0x55, 0x00);
    c->warning_soft    = RGB(0xFF, 0xF4, 0xDC);
    c->error_text      = RGB(0x93, 0x23, 0x23);
    c->error_soft      = RGB(0xFD, 0xE6, 0xE6);
    c->info_soft       = theme_mix(k_white, p->light, 0.16f);
}

static void apply_dark(ThemeColors *c, const AccentPreset *p)
{
    const uint32_t night = RGB(0x0F, 0x17, 0x1D);
    const uint32_t list = RGB(0x13, 0x1D, 0x24);
    const uint32_t panel_hi = RGB(0x22, 0x31, 0x3B);
    const uint32_t panel_lo = RGB(0x1A, 0x26, 0x2E);

    c->bg_top_high     = theme_mix(night, p->base, 0.28f);
    c->bg_top_low      = theme_mix(night, p->base, 0.05f);
    c->bg_bottom       = theme_mix(night, p->base, 0.04f);
    c->list_bg         = theme_mix(list, p->base, 0.04f);
    c->decor_soft      = with_alpha(k_white, 0x10);
    c->decor_tint      = with_alpha(p->light, 0x22);

    c->panel_top       = theme_mix(panel_hi, p->base, 0.08f);
    c->panel_bottom    = theme_mix(panel_lo, p->base, 0.06f);
    c->panel_edge      = theme_mix(panel_hi, p->base, 0.45f);
    c->shadow          = UI_RGBA(0x00, 0x00, 0x00, 0x66);
    c->gloss_top       = with_alpha(k_white, 0x50);
    c->gloss_bottom    = with_alpha(k_white, 0x08);
    c->scrim           = UI_RGBA(0x00, 0x00, 0x00, 0xB0);

    c->header_top      = p->base;
    c->header_bottom   = theme_mix(p->base, p->dark, 0.6f);
    c->primary_ink     = theme_mix(p->light, k_white, 0.35f);
    c->icon            = theme_mix(p->light, k_white, 0.10f);

    c->focus_soft      = theme_mix(c->list_bg, p->focus, 0.22f);

    c->text            = RGB(0xE6, 0xEF, 0xF4);
    c->text_muted      = RGB(0xA2, 0xB6, 0xC2);
    c->text_shadow     = UI_RGBA(0x00, 0x00, 0x00, 0x80);
    c->divider         = theme_mix(c->list_bg, k_white, 0.08f);
    c->chip_bg         = theme_mix(c->panel_top, p->base, 0.35f);
    c->pressed_row     = theme_mix(c->list_bg, p->base, 0.30f);
    c->scroll_track    = theme_mix(c->list_bg, k_white, 0.08f);
    c->scroll_thumb    = theme_mix(p->base, k_white, 0.15f);
    c->key_bg          = RGB(0x4A, 0x62, 0x72);
    c->disabled_top    = RGB(0x25, 0x31, 0x3A);
    c->disabled_bottom = RGB(0x1E, 0x28, 0x30);
    c->disabled_edge   = RGB(0x33, 0x41, 0x4B);
    c->disabled_icon   = RGB(0x5B, 0x6C, 0x78);
    c->art_idle_top    = theme_mix(c->panel_top, p->base, 0.15f);
    c->art_idle_bottom = theme_mix(c->panel_bottom, p->base, 0.05f);
    c->art_idle_icon   = with_alpha(k_white, 0x50);

    c->warning_text    = RGB(0xF2, 0xC0, 0x63);
    c->warning_soft    = RGB(0x3A, 0x2F, 0x17);
    c->error_text      = RGB(0xF5, 0x9A, 0x9A);
    c->error_soft      = RGB(0x3D, 0x1F, 0x22);
    c->info_soft       = theme_mix(c->panel_top, p->base, 0.25f);
}

void theme_apply(ThemeMode mode, int accent)
{
    if (accent < 0 || accent >= ACCENT_COUNT)
        accent = theme_accent_default();
    const AccentPreset *p = &k_accents[accent];
    ThemeColors c;
    memset(&c, 0, sizeof c);

    /* Accent fills are the same in both modes. */
    c.primary_light   = p->light;
    c.primary         = p->base;
    c.primary_dark    = p->dark;
    c.primary_pressed = theme_mix(p->base, p->dark, 0.45f);
    c.focus           = p->focus;
    c.text_on_primary = k_white;

    if (mode == THEME_DARK)
        apply_dark(&c, p);
    else
        apply_light(&c, p);

    g_colors = c;
}

int theme_accent_count(void)
{
    return ACCENT_COUNT;
}

int theme_accent_default(void)
{
    return 0;
}

const char *theme_accent_key(int accent)
{
    return (accent >= 0 && accent < ACCENT_COUNT) ? k_accents[accent].key : k_accents[0].key;
}

const char *theme_accent_name(int accent)
{
    return (accent >= 0 && accent < ACCENT_COUNT) ? k_accents[accent].name : k_accents[0].name;
}

uint32_t theme_accent_swatch(int accent)
{
    return (accent >= 0 && accent < ACCENT_COUNT) ? k_accents[accent].base : k_accents[0].base;
}

int theme_accent_find(const char *key)
{
    if (!key)
        return -1;
    for (int i = 0; i < ACCENT_COUNT; i++) {
        if (strcmp(k_accents[i].key, key) == 0)
            return i;
    }
    return -1;
}

bool theme_web_json(ThemeMode mode, char *out, size_t size)
{
    static const struct {
        const char *name;
        size_t      offset;
    } roles[] = {
        { "--bg-top", offsetof(ThemeColors, bg_top_high) },  { "--bg-low", offsetof(ThemeColors, bg_bottom) },
        { "--panel", offsetof(ThemeColors, panel_top) },      { "--panel-low", offsetof(ThemeColors, panel_bottom) },
        { "--edge", offsetof(ThemeColors, panel_edge) },      { "--text", offsetof(ThemeColors, text) },
        { "--muted", offsetof(ThemeColors, text_muted) },     { "--primary", offsetof(ThemeColors, primary) },
        { "--primary-light", offsetof(ThemeColors, primary_light) },
        { "--primary-dark", offsetof(ThemeColors, primary_dark) },
        { "--ink", offsetof(ThemeColors, primary_ink) },      { "--focus", offsetof(ThemeColors, focus) },
        { "--focus-soft", offsetof(ThemeColors, focus_soft) }, { "--row", offsetof(ThemeColors, list_bg) },
        { "--divider", offsetof(ThemeColors, divider) },      { "--chip", offsetof(ThemeColors, chip_bg) },
        { "--error", offsetof(ThemeColors, error_text) },     { "--error-soft", offsetof(ThemeColors, error_soft) },
    };
    size_t used = (size_t)snprintf(out, size, "{\"dark\":%s,\"colors\":{", mode == THEME_DARK ? "true" : "false");
    for (size_t i = 0; i < sizeof roles / sizeof roles[0] && used < size; i++) {
        uint32_t c = *(const uint32_t *)((const char *)&g_colors + roles[i].offset);
        used += (size_t)snprintf(out + used, size - used, "%s\"%s\":\"#%02x%02x%02x\"", i ? "," : "", roles[i].name,
                                 (unsigned)(c & 0xFF), (unsigned)((c >> 8) & 0xFF), (unsigned)((c >> 16) & 0xFF));
    }
    if (used < size)
        used += (size_t)snprintf(out + used, size - used, "}}");
    return used < size;
}
