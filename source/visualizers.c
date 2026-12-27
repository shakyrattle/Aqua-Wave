#include "visualizers.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "blocks.h"
#include "textutil.h"
#include "theme.h"

#define TAU 6.2831853f

/* ==== Helpers ============================================================================== */

static float clampf01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static uint32_t alpha_f(uint32_t color, float alpha)
{
    return ui_with_alpha(color, (uint8_t)(clampf01(alpha) * 255.0f));
}

static uint32_t rgb(int r, int g, int b)
{
    return UI_RGBA((uint8_t)r, (uint8_t)g, (uint8_t)b, 0xFF);
}

#define VIS_BLACK UI_RGBA(0x06, 0x0B, 0x14, 0xFF)

static bool vis_dark(const App *app)
{
    return app->settings.theme == THEME_DARK;
}

bool vis_is_light(const App *app)
{
    /* Retro Media Player's title bar is blue in both looks, Simple is always black: light text. */
    int vis = app_visualizer(app);
    if (vis == VIS_CUSTOM && app->vistheme && vistheme_light(app->vistheme) >= 0)
        return vistheme_light(app->vistheme) == 1;
    return vis != VIS_MEDIA && vis != VIS_SIMPLE && !vis_dark(app);
}

/* A colour from hue (0..1, wrapping), saturation and value. */
static uint32_t hsv(float h, float s, float v)
{
    h -= floorf(h);
    float r = clampf01(fabsf(h * 6.0f - 3.0f) - 1.0f);
    float g = clampf01(2.0f - fabsf(h * 6.0f - 2.0f));
    float b = clampf01(2.0f - fabsf(h * 6.0f - 4.0f));
    float k = v * 255.0f;
    return UI_RGBA((uint8_t)(k * (1.0f - s + s * r)), (uint8_t)(k * (1.0f - s + s * g)),
                   (uint8_t)(k * (1.0f - s + s * b)), 0xFF);
}

/* An outline of a circle (or part of one) from short lines. */
static void arc(float cx, float cy, float rx, float ry, float a0, float a1, int segments, float thick, uint32_t color)
{
    float px = cx + cosf(a0) * rx, py = cy + sinf(a0) * ry;
    for (int i = 1; i <= segments; i++) {
        float a = a0 + (a1 - a0) * (float)i / (float)segments;
        float x = cx + cosf(a) * rx, y = cy + sinf(a) * ry;
        ui_line(px, py, x, y, thick, color);
        px = x;
        py = y;
    }
}

/* The outline of a rounded rectangle. */
static void round_outline(float x, float y, float w, float h, float r, float thick, uint32_t color)
{
    ui_line(x + r, y, x + w - r, y, thick, color);
    ui_line(x + r, y + h, x + w - r, y + h, thick, color);
    ui_line(x, y + r, x, y + h - r, thick, color);
    ui_line(x + w, y + r, x + w, y + h - r, thick, color);
    arc(x + r, y + r, r, r, 3.1416f, 4.7124f, 4, thick, color);
    arc(x + w - r, y + r, r, r, 4.7124f, 6.2832f, 4, thick, color);
    arc(x + w - r, y + h - r, r, r, 0.0f, 1.5708f, 4, thick, color);
    arc(x + r, y + h - r, r, r, 1.5708f, 3.1416f, 4, thick, color);
}

/* A soft round light of radius r (a sprite). */
static void glow(float cx, float cy, float rx, float ry, uint32_t color, float alpha)
{
    ui_sprite(UI_SPRITE_GLOW, cx, cy, rx * 2.0f, ry * 2.0f, 0.0f, alpha_f(color, alpha), 1.0f);
}

static void flare(float cx, float cy, float r, uint32_t color, float alpha)
{
    ui_sprite(UI_SPRITE_FLARE, cx, cy, r * 2.0f, r * 2.0f, 0.0f, alpha_f(color, alpha), 1.0f);
}

static float progress_fraction(const App *app)
{
    uint32_t duration = app_duration_ms(app);
    if (duration == 0)
        return 0.0f;
    return clampf01((float)app_position_ms(app) / (float)duration);
}

static void format_time(char *out, size_t size, uint32_t ms)
{
    uint32_t seconds = ms / 1000u;
    snprintf(out, size, "%u:%02u", (unsigned)(seconds / 60u), (unsigned)(seconds % 60u));
}

static void copy_upper(char *out, size_t size, const char *s)
{
    snprintf(out, size, "%s", s);
    text_upper(out);
}

static const char *artist_of(const PlayerTrack *t)
{
    return t->artist[0] ? t->artist : "Unknown Artist";
}

/* Light text gets a soft dark shadow; dark text (light themes) a light one. */
static uint32_t shadow_for(uint32_t color)
{
    unsigned luma = (color & 0xFFu) * 3u + ((color >> 8) & 0xFFu) * 6u + ((color >> 16) & 0xFFu);
    uint32_t shade = luma > 1280u ? UI_RGBA(0, 0, 0, 0x70) : UI_RGBA(0xFF, 0xFF, 0xFF, 0x80);
    uint8_t a = (uint8_t)(color >> 24);
    return ui_with_alpha(shade, (uint8_t)(((shade >> 24) * a) / 255u));
}

static void shadow_text(const char *s, float x, float y, float scale, uint32_t color, UiAlign align, float max_w)
{
    ui_text(s, x + 1.0f, y + 1.5f, scale, shadow_for(color), align, max_w);
    ui_text(s, x, y, scale, color, align, max_w);
}

/*
 * Titles shrink to fit rather than being cut short: from max_scale down to
 * min_scale, then onto a second line if allowed (only then shortened).
 */
typedef struct {
    float scale;
    int   lines;
    float height;
} TextFit;

#define TEXT_FLOOR 0.34f  /* smaller than this is hard to read: only then is text shortened with "..." */

static TextFit fit_text(const char *s, float max_scale, float min_scale, float max_w, int max_lines)
{
    TextFit f = { max_scale, 1, 0.0f };
    float w = ui_text_width(s, 1.0f);
    if (w > 0.0f && w * max_scale > max_w) {
        f.scale = max_w * 0.98f / w;
        if (f.scale < min_scale) {
            if (max_lines > 1) {
                /* Two lines at the smallest size; smaller still if even that isn't enough (words don't break evenly). */
                f.lines = 2;
                f.scale = min_scale;
                if (w * f.scale > max_w * 1.75f)
                    f.scale = max_w * 1.75f / w;
            }
            if (f.scale < TEXT_FLOOR)
                f.scale = TEXT_FLOOR;
        }
    }
    f.height = ui_line_height(f.scale) * (float)f.lines;
    return f;
}

static void draw_fit(const char *s, const TextFit *f, float x, float y, float max_w, UiAlign align, uint32_t color)
{
    if (f->lines > 1) {
        ui_text_wrapped(s, x + 1.0f, y + 1.5f, f->scale, shadow_for(color), max_w, f->lines, align);
        ui_text_wrapped(s, x, y, f->scale, color, max_w, f->lines, align);
    } else {
        shadow_text(s, x, y, f->scale, color, align, max_w);
    }
}

/* Draws a fitted line and returns how far down it reached. */
static float fitted(const char *s, float x, float y, float max_scale, float min_scale, float max_w, int max_lines,
                    UiAlign align, uint32_t color)
{
    TextFit f = fit_text(s, max_scale, min_scale, max_w, max_lines);
    draw_fit(s, &f, x, y, max_w, align, color);
    return y + f.height;
}

/* How lit a word is at time t: 0 not yet, 1 sung, in between while it is being sung. */
static float word_light(const LyricWord *w, uint32_t t)
{
    if (t >= w->end)
        return 1.0f;
    if (t < w->begin)
        return 0.0f;
    return (float)(t - w->begin) / (float)(w->end - w->begin);
}

/* True when the song has timed lyrics to show over a visualizer. */
static bool has_synced_lyrics(const App *app)
{
    return app_has_lyrics(app) && app->lyrics.kind != LYRICS_STATIC;
}

#define LYRIC_PIECES 96

/*
 * The lyric line being sung, its words lighting up in time. It wraps between
 * words to max_w, and gets smaller (down to min_scale) until it fits in max_h,
 * so a long line never runs off the screen. Laid out from x (left) or around x
 * (centred), from y down.
 */
static float vis_lyric(const App *app, float x, float y, float max_w, float max_h, bool centred, float scale,
                       float min_scale, float alpha, uint32_t ink, bool draw)
{
    if (!has_synced_lyrics(app))
        return 0.0f;
    const Lyrics *l = &app->lyrics;
    uint32_t t = app_lyrics_time(app);
    int active = lyrics_line_at(l, t);
    if (active < 0)
        return 0.0f;
    const LyricLine *line = &l->lines[active];
    /* After a line, during a long break, nothing is shown. */
    bool break_after = active + 1 < l->line_count && app->lyric_box[active + 1].gap_before;
    if (break_after && t >= line->end + 500u)
        return 0.0f;
    float fade_in = clampf01((float)(t - line->begin) / 200.0f);

    int count = line->count < LYRIC_PIECES ? line->count : LYRIC_PIECES;
    static float x_of[LYRIC_PIECES];
    static int row_of[LYRIC_PIECES];
    float row_w[16];
    int rows = 1;
    for (int attempt = 0; attempt < 12; attempt++) {
        float space = ui_text_width(" ", scale);
        bool too_wide = false;
        rows = 1;
        row_w[0] = 0.0f;
        for (int i = 0; i < count; i++) {
            const LyricWord *w = &l->words[line->first + i];
            /* A word is its pieces up to the next space: it moves to a new row as a whole. */
            if (w->space_before || i == 0) {
                float word_w = 0.0f;
                for (int j = i; j < count; j++) {
                    const LyricWord *p = &l->words[line->first + j];
                    if (j > i && p->space_before)
                        break;
                    word_w += ui_text_width(p->text, scale);
                }
                float gap = row_w[rows - 1] > 0.0f ? space : 0.0f;
                if (row_w[rows - 1] > 0.0f && row_w[rows - 1] + gap + word_w > max_w && rows < 16) {
                    row_w[rows++] = 0.0f;
                    gap = 0.0f;
                }
                if (word_w > max_w)
                    too_wide = true;
                row_w[rows - 1] += gap;
            }
            x_of[i] = row_w[rows - 1];
            row_of[i] = rows - 1;
            row_w[rows - 1] += ui_text_width(w->text, scale);
        }
        float height = ui_line_height(scale) * 1.05f * (float)rows;
        if ((!too_wide && height <= max_h) || scale <= min_scale)
            break;
        scale *= 0.9f;
        if (scale < min_scale)
            scale = min_scale;
    }
    float row_h = ui_line_height(scale) * 1.05f;
    if (!draw)
        return row_h * (float)rows;
    for (int i = 0; i < count; i++) {
        const LyricWord *w = &l->words[line->first + i];
        float light = l->kind == LYRICS_WORDS ? word_light(w, t) : 1.0f;
        float start = centred ? x - row_w[row_of[i]] * 0.5f : x;
        float a = (0.45f + 0.55f * light) * fade_in * alpha;
        shadow_text(w->text, start + x_of[i], y + (float)row_of[i] * row_h - 1.5f * light, scale, alpha_f(ink, a),
                    UI_ALIGN_LEFT, 0.0f);
    }
    return row_h * (float)rows;
}

static void draw_vis_lyric(const App *app, float x, float y, float max_w, float max_h, bool centred, float scale,
                           float min_scale, float alpha, uint32_t ink)
{
    ui_depth(-2.5f);
    vis_lyric(app, x, y, max_w, max_h, centred, scale, min_scale, alpha, ink, true);
    ui_pop();
}

/* How tall the lyric line being sung would be drawn (0 when none is showing). */
static float vis_lyric_height(const App *app, float max_w, float max_h, float scale, float min_scale)
{
    return vis_lyric(app, 0.0f, 0.0f, max_w, max_h, false, scale, min_scale, 1.0f, 0, false);
}

/* Interpolated band `pos` (0..1 across the spectrum). */
static float band_at(const Spectrum *sp, float pos)
{
    float f = clampf01(pos) * (float)(SPECTRUM_BANDS - 1);
    int k = (int)f;
    float t = f - (float)k;
    float next = k + 1 < SPECTRUM_BANDS ? sp->bands[k + 1] : sp->bands[k];
    return sp->bands[k] * (1.0f - t) + next * t;
}

/* ==== Nostalgic =========================================================================== */

/*
 * After the media players of the early 2000s: rainbow shapes of the music each
 * zooming out of the middle and fading, so they leave a tunnel of trails; a
 * burst of rays on the beat. Black in the dark theme, white in the light one.
 */
static void draw_nostalgic(const App *app, float alpha)
{
    const Spectrum *sp = &app->spectrum;
    bool dark = vis_dark(app);
    const float cx = 200.0f, cy = 116.0f;
    float value = dark ? 1.0f : 0.78f;
    if (dark)
        ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0, 0, 0));
    else
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0xFB, 0xFC, 0xFE), rgb(0xE4, 0xE9, 0xF1));
    const VisTrail *newest = &app->trail[app->trail_head];
    glow(cx, cy, 190.0f + app->vis_bass * 40.0f, 150.0f + app->vis_bass * 30.0f, hsv(newest->hue, 0.7f, value),
         (dark ? 0.22f : 0.2f) * alpha);

    for (int age = VIS_TRAIL - 1; age >= 0; age--) {
        const VisTrail *t = &app->trail[(app->trail_head - age + VIS_TRAIL) % VIS_TRAIL];
        float k = (float)age / (float)VIS_TRAIL;
        float scale = 1.0f + (float)age * 0.24f;
        float fade = (1.0f - k) * (1.0f - k) * alpha;
        float thick = 3.4f - k * 2.0f;
        ui_depth(4.0f - 7.0f * k); /* they grow as they get older: flying towards you */
        for (int copy = 0; copy < 2; copy++) {
            /* The second copy turns the other way, smaller, in the opposite colour: a kaleidoscope. */
            float turn = copy ? -t->angle * 1.3f : t->angle + (float)age * 0.05f;
            float size = copy ? 0.55f : 1.0f;
            uint32_t color = hsv(t->hue + (copy ? 0.5f : 0.0f) + (float)age * 0.012f, 0.85f, value);
            float px = 0.0f, py = 0.0f;
            for (int j = 0; j <= VIS_TRAIL_POINTS; j++) {
                int p = j % VIS_TRAIL_POINTS;
                float angle = turn + (float)p * (TAU / (float)VIS_TRAIL_POINTS);
                float r = t->radius[p] * scale * size;
                float x = cx + cosf(angle) * r * 1.4f, y = cy + sinf(angle) * r;
                if (j > 0) {
                    if (age == 0)
                        ui_line(px, py, x, y, thick * 3.0f, alpha_f(color, 0.22f * fade));
                    ui_line(px, py, x, y, thick, alpha_f(color, (copy ? 0.6f : 0.9f) * fade));
                }
                px = x;
                py = y;
            }
        }
        ui_pop();
    }

    /* On the beat: rays out of the middle. */
    if (sp->beat > 0.05f) {
        for (int i = 0; i < 16; i++) {
            float angle = newest->angle * 2.0f + (float)i * (TAU / 16.0f);
            float len = 40.0f + sp->beat * 150.0f;
            ui_line(cx, cy, cx + cosf(angle) * len * 1.4f, cy + sinf(angle) * len, 1.6f,
                    alpha_f(hsv(newest->hue + (float)i / 16.0f, 0.6f, value), sp->beat * 0.5f * alpha));
        }
    }
    ui_circle(cx, cy, 4.0f + app->vis_bass * 8.0f,
              alpha_f(dark ? COL_WHITE : hsv(newest->hue, 0.7f, 0.6f), 0.7f * alpha));

    const PlayerTrack *track = player_current(&app->player);
    if (track) {
        uint32_t ink = dark ? alpha_f(COL_WHITE, 0.75f * alpha) : alpha_f(rgb(0x22, 0x2A, 0x38), 0.8f * alpha);
        fitted(track->title, cx, 212.0f, 0.55f, 0.4f, 370.0f, 1, UI_ALIGN_CENTER, ink);
    }
}

/* ==== Flow ================================================================================ */

/*
 * The cover over a large, heavily blurred copy of itself that slowly turns and
 * drifts in three layers (or the cover's colours, when there is no picture),
 * the song beside it. The blur is darkened in the dark theme and washed pale in
 * the light one. Everything moves slowly: the music only makes it breathe.
 */
static void draw_flow(const App *app, float alpha)
{
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    uint32_t c0 = app_vis_color(app, 0), c1 = app_vis_color(app, 1), c2 = app_vis_color(app, 2);
    float pulse = 1.0f + app->vis_bass * 0.05f;
    ui_depth(5.0f);
    if (app->blur_shown) {
        /*
         * The first layer is big enough to cover every corner however it turns
         * (it is drawn opaque), so nothing goes underneath: with Smooth edges on,
         * every full-screen layer costs.
         */
        ui_blur_draw(200.0f + 46.0f * sinf(t * 0.11f), 120.0f + 30.0f * cosf(t * 0.13f), 700.0f * pulse,
                     t * 0.045f, alpha);
        ui_blur_draw(200.0f + 110.0f * cosf(t * 0.07f + 1.0f), 120.0f + 50.0f * sinf(t * 0.09f + 2.0f),
                     600.0f * pulse, -t * 0.06f + 1.7f, 0.55f * alpha);
        ui_blur_draw(200.0f + 90.0f * sinf(t * 0.05f + 4.0f), 120.0f + 60.0f * cosf(t * 0.08f + 1.0f), 620.0f,
                     t * 0.08f + 3.1f, 0.4f * alpha);
    } else {
        /* No picture: the colours wander as big soft lights. */
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, theme_mix(c0, VIS_BLACK, 0.35f), theme_mix(c1, VIS_BLACK, 0.55f));
        glow(200.0f + 150.0f * sinf(t * 0.13f), 120.0f + 60.0f * cosf(t * 0.17f), 230.0f * pulse, 200.0f, c2,
             0.8f * alpha);
        glow(200.0f + 170.0f * cosf(t * 0.09f + 2.0f), 120.0f + 70.0f * sinf(t * 0.11f), 250.0f, 210.0f, c0,
             0.8f * alpha);
        glow(200.0f + 120.0f * sinf(t * 0.07f + 4.0f), 120.0f + 80.0f * sinf(t * 0.15f + 1.0f), 210.0f, 190.0f, c1,
             0.7f * alpha);
    }
    ui_pop();
    ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, dark ? alpha_f(VIS_BLACK, 0.34f) : alpha_f(COL_WHITE, 0.46f));
    for (int i = 0; i < 24; i++) {
        const VisParticle *p = &app->particles[i];
        ui_circle(p->x + ui_eye() * (5.0f - 7.0f * p->size), p->y, 1.0f + p->size * 2.0f,
                  alpha_f(COL_WHITE, (0.12f + 0.3f * p->size) * alpha));
    }

    /* The cover itself, sharp, on a soft shadow; it breathes a little with the bass. */
    float size = 150.0f * (1.0f + app->vis_bass * 0.025f);
    const float ccx = 99.0f, ccy = 111.0f;
    float x = ccx - size * 0.5f, y = ccy - size * 0.5f;
    ui_depth(-3.0f);
    glow(ccx + 2.0f, ccy + 8.0f, size * 0.62f, size * 0.62f, rgb(0, 0, 0), (dark ? 0.55f : 0.3f) * alpha);
    if (app->cover_shown) {
        ui_cover_draw(x, y, size);
    } else {
        ui_round_rect_vgrad(x, y, size, size, 12.0f, alpha_f(theme_mix(c0, COL_WHITE, 0.3f), alpha),
                            alpha_f(c1, alpha));
        ui_icon_note(ccx, ccy, 64.0f, alpha_f(COL_WHITE, 0.6f * alpha));
    }
    ui_pop();

    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    uint32_t ink = dark ? COL_WHITE : rgb(0x0A, 0x1A, 0x2E);
    const float tx = 192.0f, tw = 190.0f;
    TextFit title = fit_text(track->title, 0.8f, 0.5f, tw, 2);
    TextFit artist = fit_text(artist_of(track), 0.55f, 0.42f, tw, 2);
    TextFit album = fit_text(track->album, 0.45f, 0.38f, tw, 1);
    float block = title.height + 2.0f + artist.height + (track->album[0] ? album.height : 0.0f);
    bool lyrics = has_synced_lyrics(app);
    /* Without lyrics the song's details sit level with the middle of the cover. */
    float ty = lyrics ? 34.0f : ccy - block * 0.5f;
    draw_fit(track->title, &title, tx, ty, tw, UI_ALIGN_LEFT, alpha_f(ink, alpha));
    ty += title.height + 2.0f;
    draw_fit(artist_of(track), &artist, tx, ty, tw, UI_ALIGN_LEFT, alpha_f(ink, 0.82f * alpha));
    ty += artist.height;
    if (track->album[0]) {
        draw_fit(track->album, &album, tx, ty, tw, UI_ALIGN_LEFT, alpha_f(ink, 0.62f * alpha));
        ty += album.height;
    }
    if (lyrics) {
        float ly = ty + 10.0f;
        draw_vis_lyric(app, tx, ly, tw, 202.0f - ly, false, 0.6f, 0.4f, alpha, ink);
    }
    /* A slim bar under everything. */
    float fraction = progress_fraction(app);
    ui_round_rect(24.0f, 212.0f, 352.0f, 4.0f, 2.0f, alpha_f(ink, 0.2f * alpha));
    ui_round_rect(24.0f, 212.0f, 4.0f + 348.0f * fraction, 4.0f, 2.0f, alpha_f(ink, 0.8f * alpha));
}

/* ==== Aero ================================================================================ */

/*
 * A ribbon of light across the screen: a soft band brightest along its middle,
 * fading to nothing at its edges, with a thin bright line through it.
 */
static void ribbon(float t, float y0, float amp, float k, float speed, float phase, float thick, uint32_t color,
                   float band, float core, float alpha)
{
    const int n = 36;
    const float step = (TOP_W + 40.0f) / (float)n;
    uint32_t edge = alpha_f(color, 0.0f), mid = alpha_f(color, band * alpha), line = alpha_f(color, core * alpha);
    float px = 0.0f, py = 0.0f, pth = 0.0f;
    for (int i = 0; i <= n; i++) {
        float x = -20.0f + (float)i * step;
        float y = y0 + amp * sinf(x * k + t * speed + phase) + amp * 0.35f * sinf(x * k * 2.3f - t * speed * 0.7f + phase * 1.7f);
        float th = thick * (0.45f + 0.55f * (0.5f + 0.5f * sinf(x * 0.009f + t * 0.3f + phase)));
        if (i > 0) {
            ui_quad_grad(px, py - pth, edge, x, y - th, edge, x, y, mid, px, py, mid);
            ui_quad_grad(px, py, mid, x, y, mid, x, y + th, edge, px, py + pth, edge);
            ui_line(px, py, x, y, 1.2f, line);
        }
        px = x;
        py = y;
        pth = th;
    }
}

/*
 * Aero: in the spirit of the glassy wallpapers of the late 2000s and the
 * bubbles that went with them. A deep sky with a bright glow, ribbons
 * of light flowing across (wider with the bass), soft lights out of focus, soap
 * bubbles rising and wobbling (some pop on the beat into droplets and a
 * twinkle), and a glass panel for the song. Bright blue in the light theme,
 * night blue and teal in the dark one.
 */
static void draw_aero(const App *app, float alpha)
{
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    uint32_t c0 = app_vis_color(app, 0);
    uint32_t top = dark ? rgb(0x01, 0x08, 0x1C) : rgb(0x0B, 0x6A, 0xCC);
    uint32_t mid = dark ? rgb(0x04, 0x2A, 0x50) : rgb(0x3E, 0xAE, 0xEC);
    uint32_t low = dark ? rgb(0x08, 0x58, 0x72) : rgb(0xCF, 0xF1, 0xFF);
    top = theme_mix(top, c0, 0.1f);
    mid = theme_mix(mid, c0, 0.12f);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, 140.0f, top, mid);
    ui_rect_vgrad(0.0f, 140.0f, TOP_W, 100.0f, mid, low);

    if (dark) {
        for (int i = 54; i < VIS_PARTICLES; i++) {
            const VisParticle *p = &app->particles[i];
            float twinkle = 0.25f + 0.5f * (0.5f + 0.5f * sinf(p->phase * 2.5f));
            ui_circle(p->x + ui_eye() * 6.0f, p->y * 0.55f, 0.6f + p->size * 0.8f, alpha_f(COL_WHITE, twinkle * alpha));
        }
    }
    /* The light: a big glow at the top left, a softer one low on the right. */
    glow(80.0f, 0.0f, 300.0f, 210.0f, dark ? rgb(0x4C, 0xC8, 0xFF) : COL_WHITE, (dark ? 0.3f : 0.6f) * alpha);
    glow(340.0f, 220.0f, 200.0f, 140.0f, dark ? rgb(0x38, 0xFF, 0xB0) : COL_WHITE, (dark ? 0.22f : 0.35f) * alpha);

    /* Ribbons of light. */
    float b = app->vis_bass, level = app->vis_level;
    uint32_t r1 = dark ? rgb(0x66, 0xE6, 0xFF) : COL_WHITE;
    uint32_t r2 = dark ? rgb(0x70, 0xFF, 0xB8) : rgb(0xDF, 0xFA, 0xFF);
    ribbon(t, 128.0f, 26.0f + b * 14.0f, 0.011f, 0.32f, 0.0f, 34.0f, r1, 0.22f + level * 0.12f, 0.6f, alpha);
    ribbon(t, 146.0f, 32.0f + b * 10.0f, 0.008f, -0.24f, 2.1f, 24.0f, r2, 0.18f + level * 0.1f, 0.45f, alpha);
    ribbon(t, 104.0f, 18.0f + b * 8.0f, 0.014f, 0.4f, 4.0f, 14.0f, r1, 0.14f, 0.35f, alpha);

    /* Soft lights out of focus. */
    for (int i = 42; i < 54; i++) {
        const VisParticle *p = &app->particles[i];
        float r = 12.0f + p->size * 30.0f;
        uint32_t c = i % 3 == 0 ? (dark ? rgb(0x70, 0xFF, 0xC0) : rgb(0xE8, 0xFF, 0xF4)) : COL_WHITE;
        glow(p->x + ui_eye() * 4.0f, p->y, r, r, c, (0.18f + 0.22f * (0.5f + 0.5f * sinf(p->phase))) * alpha);
    }

    /* Bubbles: each wobbles a little as it rises. */
    for (int i = 0; i < 18; i++) {
        const VisParticle *p = &app->particles[i];
        float d = (16.0f + p->size * 42.0f) * (1.0f + b * 0.1f);
        float wob = 0.05f * sinf(p->phase * 2.0f);
        ui_depth(3.0f - 7.0f * p->size); /* the big ones are near */
        if (!dark)
            glow(p->x + 2.0f, p->y + 3.0f, d * 0.55f, d * 0.55f, rgb(0x00, 0x30, 0x70), 0.1f * alpha);
        ui_sprite(UI_SPRITE_BUBBLE, p->x, p->y, d * (1.0f + wob), d * (1.0f - wob), wob * 0.6f,
                  alpha_f(COL_WHITE, (dark ? 0.85f : 1.0f) * alpha), 0.0f);
        ui_pop();
    }
    /* Pops: a ring that widens and fades, droplets flying out. */
    for (int i = 18; i < 30; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->life <= 0.0f)
            continue;
        float k = 1.0f - p->life;
        float r = p->size * (1.0f + k * 0.7f);
        arc(p->x, p->y, r, r, 0.0f, TAU, 18, 1.2f, alpha_f(COL_WHITE, p->life * 0.8f * alpha));
        for (int d = 0; d < 6; d++) {
            float a = p->phase + (float)d * (TAU / 6.0f);
            ui_circle(p->x + cosf(a) * r * (1.0f + k * 0.6f), p->y + sinf(a) * r * (1.0f + k * 0.6f), 1.6f,
                      alpha_f(COL_WHITE, p->life * alpha));
        }
        flare(p->x, p->y, 8.0f + 14.0f * p->life, COL_WHITE, p->life * alpha);
    }
    for (int i = 30; i < 42; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->life > 0.0f)
            flare(p->x, p->y, 6.0f + 16.0f * p->life, COL_WHITE, p->life * alpha);
    }

    /* The lyric line, over the sky. */
    draw_vis_lyric(app, 200.0f, 74.0f, 360.0f, 70.0f, true, 0.62f, 0.44f, alpha, COL_WHITE);

    /* A glass panel for the song. */
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    const float px = 12.0f, py = 170.0f, pw = 376.0f, ph = 60.0f, r = 12.0f;
    ui_round_rect(px, py + 3.0f, pw, ph, r, alpha_f(rgb(0x00, 0x18, 0x30), 0.2f * alpha));
    ui_round_rect_vgrad(px, py, pw, ph, r, alpha_f(COL_WHITE, (dark ? 0.2f : 0.42f) * alpha),
                        alpha_f(COL_WHITE, (dark ? 0.08f : 0.24f) * alpha));
    ui_round_rect_vgrad(px + 2.0f, py + 2.0f, pw - 4.0f, ph * 0.46f, r - 2.0f,
                        alpha_f(COL_WHITE, (dark ? 0.2f : 0.45f) * alpha), alpha_f(COL_WHITE, 0.04f * alpha));
    round_outline(px, py, pw, ph, r, 1.0f, alpha_f(COL_WHITE, (dark ? 0.45f : 0.75f) * alpha));
    float x = px + 12.0f;
    if (app->cover_shown) {
        ui_round_rect(px + 6.0f, py + 6.0f, 48.0f, 48.0f, 4.0f, alpha_f(COL_WHITE, 0.85f * alpha));
        ui_cover_draw(px + 7.0f, py + 7.0f, 46.0f);
        x = px + 64.0f;
    }
    uint32_t ink = dark ? COL_WHITE : rgb(0x05, 0x2B, 0x4A);
    float w = px + pw - x - 12.0f;
    TextFit title = fit_text(track->title, 0.72f, 0.46f, w, 2);
    TextFit artist = fit_text(artist_of(track), 0.5f, 0.4f, w, 1);
    float ty = py + ph * 0.5f - (title.height + artist.height) * 0.5f;
    draw_fit(track->title, &title, x, ty, w, UI_ALIGN_LEFT, alpha_f(ink, alpha));
    draw_fit(artist_of(track), &artist, x, ty + title.height, w, UI_ALIGN_LEFT, alpha_f(ink, 0.8f * alpha));
}

/* ==== Spectrum ============================================================================ */

/*
 * In the style of the electronic music channels' visualizers: flat bars that
 * rise and settle smoothly, dust drifting at three depths (the nearest out of
 * focus) pushed along by the bass, smoke rolling at the bottom, and the cover
 * with the title in large capitals and the artist under it. Near black in the
 * dark theme, near white in the light one.
 */
static void draw_spectrum(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    uint32_t c0 = app_vis_color(app, 0);
    if (dark)
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0x0B, 0x0C, 0x10), rgb(0x03, 0x03, 0x05));
    else
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0xF7, 0xF8, 0xFA), rgb(0xE2, 0xE5, 0xEA));
    uint32_t speck = dark ? COL_WHITE : rgb(0x60, 0x66, 0x70);

    /* Smoke: wispy puffs rolling and turning slowly, thicker low down. */
    uint32_t smoke = dark ? rgb(0xB4, 0xBA, 0xC4) : rgb(0x7C, 0x84, 0x90);
    for (int i = 64; i < 76; i++) {
        const VisParticle *p = &app->particles[i];
        float w = 220.0f + p->size * 220.0f, h = 110.0f + p->size * 90.0f;
        float y = (i % 3 == 0 ? 140.0f : 190.0f) + p->size * 50.0f + sinf(p->phase * 0.3f) * 8.0f;
        float a = ((i % 3 == 0 ? 0.12f : 0.2f) + app->vis_bass * 0.08f) * (dark ? 1.0f : 0.6f);
        ui_smoke_draw(p->x + ui_eye() * 4.0f, y, w, h, p->phase * 0.05f + (float)i, alpha_f(smoke, a * alpha));
    }
    /* Dust: far specks, nearer ones, and big blurred ones close to the eye. */
    for (int i = 0; i < 64; i++) {
        const VisParticle *p = &app->particles[i];
        ui_depth(p->size < 0.55f ? 5.0f : (p->size < 0.88f ? 2.5f : -4.0f));
        if (p->size < 0.55f) {
            ui_circle(p->x, p->y, 0.7f + p->size, alpha_f(speck, 0.35f * alpha));
        } else if (p->size < 0.88f) {
            ui_circle(p->x, p->y, 1.4f + p->size * 1.2f, alpha_f(speck, 0.6f * alpha));
        } else {
            float r = 5.0f + (p->size - 0.88f) * 50.0f;
            glow(p->x, p->y, r, r, speck, 0.35f * alpha);
        }
        ui_pop();
    }

    /* The bars: smoothed over time in app.c (vis_bars), each lifted a little by its neighbours. */
    float bars[VIS_BARS];
    for (int b = 0; b < VIS_BARS; b++) {
        float v = app->vis_bars[b];
        for (int d = 1; d <= 3; d++) {
            float fall = 1.0f / powf(1.7f, (float)d);
            if (b - d >= 0 && app->vis_bars[b - d] * fall > v)
                v = app->vis_bars[b - d] * fall;
            if (b + d < VIS_BARS && app->vis_bars[b + d] * fall > v)
                v = app->vis_bars[b + d] * fall;
        }
        bars[b] = v;
    }
    const float left = 28.0f, width = 344.0f, base = 150.0f;
    float step = width / (float)VIS_BARS;
    uint32_t bar = dark ? theme_mix(c0, COL_WHITE, 0.12f) : theme_mix(c0, rgb(0x10, 0x14, 0x1C), 0.3f);
    for (int b = 0; b < VIS_BARS; b++) {
        float h = 3.0f + bars[b] * bars[b] * 84.0f;
        ui_rect(left + (float)b * step + 1.5f, base - h, step - 3.0f, h, alpha_f(bar, alpha));
    }

    draw_vis_lyric(app, 200.0f, 28.0f, 360.0f, 36.0f, true, 0.55f, 0.4f, alpha, dark ? COL_WHITE : rgb(0x10, 0x12, 0x18));

    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    uint32_t ink = dark ? COL_WHITE : rgb(0x10, 0x12, 0x18);
    const float cover = 60.0f, cy = 162.0f;
    float x = left;
    if (app->cover_shown) {
        ui_depth(-1.5f);
        ui_cover_draw(left, cy, cover);
        ui_pop();
        x += cover + 10.0f;
    }
    char title[PLAYER_TITLE_MAX], artist[160];
    copy_upper(title, sizeof title, track->title);
    copy_upper(artist, sizeof artist, artist_of(track));
    float w = left + width - x;
    TextFit tf = fit_text(title, 0.95f, 0.5f, w, 2);
    TextFit af = fit_text(artist, 0.5f, 0.38f, w, 1);
    /* Title and artist close together, level with the middle of the cover. */
    float gap = tf.lines > 1 ? 1.0f : -2.0f;
    float block = tf.height + gap + af.height;
    float ty = cy + cover * 0.5f - block * 0.5f;
    draw_fit(title, &tf, x, ty, w, UI_ALIGN_LEFT, alpha_f(ink, alpha));
    draw_fit(artist, &af, x, ty + tf.height + gap, w, UI_ALIGN_LEFT, alpha_f(ink, 0.75f * alpha));
}

/* ==== Aurora ============================================================================== */

/* Title and artist, from (x, bottom) upward, fitted to max_w. */
static void draw_title_block(const App *app, float x, float bottom, float max_w, float alpha, uint32_t ink)
{
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    TextFit title = fit_text(track->title, 0.95f, 0.55f, max_w, 2);
    TextFit artist = fit_text(artist_of(track), 0.6f, 0.42f, max_w, 1);
    ui_depth(-1.5f);
    draw_fit(artist_of(track), &artist, x, bottom - artist.height, max_w, UI_ALIGN_LEFT, alpha_f(ink, 0.85f * alpha));
    draw_fit(track->title, &title, x, bottom - artist.height - title.height + 2.0f, max_w, UI_ALIGN_LEFT,
             alpha_f(ink, alpha));
    ui_pop();
}

/*
 * Curtains of light across the sky, rising and falling with the music, with a
 * glassy line along each. A pale sky in the light theme, night in the dark.
 */
static void draw_aurora(const App *app, float alpha)
{
    const Spectrum *sp = &app->spectrum;
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    uint32_t colors[3] = { app_vis_color(app, 0), app_vis_color(app, 1), app_vis_color(app, 2) };
    if (app->palette_count == 0 || !app->cover_shown) {
        colors[0] = rgb(0x3C, 0xF0, 0xA8);
        colors[1] = rgb(0x40, 0xB8, 0xFF);
        colors[2] = rgb(0xB0, 0x6C, 0xFF);
    }
    if (dark) {
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0x02, 0x06, 0x12), rgb(0x08, 0x1E, 0x38));
        for (int i = 0; i < 48; i++) {
            const VisParticle *p = &app->particles[i];
            float twinkle = 0.25f + 0.55f * (0.5f + 0.5f * sinf(p->phase * 2.0f));
            ui_circle(p->x + ui_eye() * 6.0f, p->y * 0.75f, 0.6f + p->size * 0.9f, alpha_f(COL_WHITE, twinkle * alpha));
        }
    } else {
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0xF4, 0xFA, 0xFF), rgb(0xBC, 0xDD, 0xF6));
    }

    const int columns = 64;
    const float cw = TOP_W / (float)columns;
    for (int k = 0; k < 3; k++) {
        uint32_t color = dark ? colors[k] : theme_mix(colors[k], rgb(0x10, 0x30, 0x70), 0.2f);
        float strength = dark ? 0.42f : 0.34f;
        float px = 0.0f, py = 0.0f;
        for (int i = 0; i <= columns; i++) {
            float x = (float)i * cw;
            /* In 3D the waves are moved, not the curtain, which would leave the screen's edge bare. */
            float wx = x - ui_eye() * (5.0f - 2.0f * (float)k);
            float base = 96.0f + (float)k * 22.0f + 22.0f * sinf(wx * 0.012f + t * 0.5f + (float)k * 2.1f) +
                         10.0f * sinf(wx * 0.033f - t * 0.8f + (float)k);
            /* The bands, read smoothly across the columns (each ribbon from a different part). */
            float pos = (float)i * (float)(SPECTRUM_BANDS - 1) / (float)columns;
            int b0 = (int)pos;
            float f = pos - (float)b0;
            float v = sp->bands[(b0 + k * 7) % SPECTRUM_BANDS] * (1.0f - f) +
                      sp->bands[(b0 + 1 + k * 7) % SPECTRUM_BANDS] * f;
            float h = 34.0f + v * 70.0f + 14.0f * sinf(wx * 0.05f + t * 1.3f + (float)k);
            if (i < columns) {
                ui_rect_vgrad(x, base - h, cw, h, alpha_f(color, 0.0f),
                              alpha_f(color, strength * (0.6f + 0.4f * v) * alpha));
                ui_rect_vgrad(x, base, cw, h * 0.3f, alpha_f(color, strength * 0.7f * alpha), alpha_f(color, 0.0f));
            }
            /* A thin bright line along the bottom edge of the curtain. */
            if (i > 0)
                ui_line(px, py, x, base, 1.2f, alpha_f(dark ? COL_WHITE : color, (dark ? 0.35f : 0.5f) * alpha));
            px = x;
            py = base;
        }
    }
    for (int i = 48; i < VIS_PARTICLES; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->life > 0.0f)
            flare(p->x, p->y, 5.0f + 12.0f * p->life, COL_WHITE, p->life * alpha);
    }
    /* A glass reflection band at the bottom. */
    ui_rect_vgrad(0.0f, 170.0f, TOP_W, 70.0f, alpha_f(dark ? VIS_BLACK : COL_WHITE, 0.0f),
                  alpha_f(dark ? VIS_BLACK : COL_WHITE, 0.7f * alpha));
    uint32_t ink = dark ? COL_WHITE : rgb(0x0A, 0x24, 0x44);
    draw_vis_lyric(app, 200.0f, 30.0f, 360.0f, 52.0f, true, 0.6f, 0.42f, alpha, ink);
    draw_title_block(app, 20.0f, 230.0f, 360.0f, alpha, ink);
}

/* ==== Y2K disc ============================================================================ */

/*
 * A shiny disc spinning half out of its clear case (the cover inside), over a
 * grid running to the horizon. Silver in the light theme, neon on deep blue in
 * the dark one.
 */
static void draw_disc(const App *app, float alpha)
{
    const Spectrum *sp = &app->spectrum;
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    uint32_t c0 = app_vis_color(app, 0), c1 = app_vis_color(app, 1);
    uint32_t top = dark ? rgb(0x04, 0x06, 0x18) : rgb(0xF6, 0xF8, 0xFC);
    uint32_t horizon = dark ? rgb(0x1A, 0x10, 0x48) : rgb(0xC6, 0xD2, 0xE4);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, 150.0f, top, horizon);
    ui_rect_vgrad(0.0f, 150.0f, TOP_W, 90.0f, dark ? rgb(0x0A, 0x06, 0x22) : rgb(0xDC, 0xE4, 0xEE),
                  dark ? rgb(0x02, 0x02, 0x0A) : rgb(0x9E, 0xAE, 0xC4));
    if (dark) {
        for (int i = 0; i < 48; i++) {
            const VisParticle *p = &app->particles[i];
            float twinkle = 0.3f + 0.5f * (0.5f + 0.5f * sinf(p->phase * 2.5f));
            ui_circle(p->x + ui_eye() * 6.0f, p->y * 0.6f, 0.6f + p->size * 0.8f, alpha_f(COL_WHITE, twinkle * alpha));
        }
    }

    /* The grid floor: lines to a vanishing point, and rows rushing in with the music. */
    const float vx = 200.0f, hy = 150.0f;
    uint32_t grid = dark ? rgb(0x30, 0xE8, 0xFF) : rgb(0x70, 0x86, 0xA8);
    ui_rect(0.0f, hy, TOP_W, 1.5f, alpha_f(dark ? rgb(0xFF, 0x4C, 0xD8) : COL_WHITE, 0.8f * alpha));
    for (int i = -8; i <= 8; i++)
        ui_line(vx + (float)i * 6.0f + ui_eye() * 6.0f, hy, vx + (float)i * 70.0f, 240.0f, 1.0f, alpha_f(grid, 0.45f * alpha));
    float travel = app->vis_travel - floorf(app->vis_travel);
    for (int i = 0; i < 7; i++) {
        float z = ((float)i + travel) / 7.0f;
        float y = hy + 90.0f * z * z;
        ui_line(0.0f, y, TOP_W, y, 1.0f, alpha_f(grid, (0.15f + 0.45f * z) * alpha));
    }

    /* The disc: silver, a rainbow sheen that shifts as it spins, rings, and a label in the cover's colours. */
    const float cx = 236.0f, cy = 96.0f, r = 80.0f * (1.0f + app->vis_bass * 0.02f);
    float spin = t * 1.2f + app->vis_travel * 2.0f;
    ui_depth(-0.5f);
    glow(cx + 3.0f, cy + 8.0f, r * 1.1f, r * 1.1f, rgb(0, 0, 0), 0.3f * alpha);
    ui_circle(cx, cy, r, alpha_f(dark ? rgb(0x9C, 0xA8, 0xC0) : rgb(0xD8, 0xDE, 0xE8), alpha));
    const int sectors = 36;
    for (int i = 0; i < sectors; i++) {
        float a0 = (float)i * TAU / (float)sectors, a1 = (float)(i + 1) * TAU / (float)sectors;
        float hue = (float)i / (float)sectors * 2.0f + spin * 0.05f;
        float shine = 0.18f + 0.22f * fabsf(sinf(a0 * 2.0f + spin * 0.3f));
        ui_triangle(cx, cy, cx + cosf(a0) * r, cy + sinf(a0) * r, cx + cosf(a1) * r, cy + sinf(a1) * r,
                    alpha_f(hsv(hue, 0.55f, 1.0f), shine * alpha));
    }
    /* Light catching the surface: two bright wedges that stay put while it turns. */
    for (int w = 0; w < 2; w++) {
        float a = 0.6f + (float)w * 3.1416f;
        ui_triangle(cx, cy, cx + cosf(a - 0.22f) * r, cy + sinf(a - 0.22f) * r, cx + cosf(a + 0.22f) * r,
                    cy + sinf(a + 0.22f) * r, alpha_f(COL_WHITE, 0.35f * alpha));
    }
    for (int ring = 0; ring < 3; ring++)
        arc(cx, cy, r * (0.5f + (float)ring * 0.17f), r * (0.5f + (float)ring * 0.17f), 0.0f, TAU, 28, 0.8f,
            alpha_f(COL_WHITE, 0.25f * alpha));
    arc(cx, cy, r, r, 0.0f, TAU, 32, 1.2f, alpha_f(COL_WHITE, 0.7f * alpha));
    ui_circle(cx, cy, r * 0.36f, alpha_f(c0, alpha));
    ui_circle(cx + 2.0f, cy + 2.0f, r * 0.30f, alpha_f(c1, 0.6f * alpha));
    for (int m = 0; m < 3; m++) {
        float a = spin + (float)m * 2.094f;
        ui_line(cx + cosf(a) * r * 0.16f, cy + sinf(a) * r * 0.16f, cx + cosf(a) * r * 0.33f,
                cy + sinf(a) * r * 0.33f, 2.0f, alpha_f(COL_WHITE, 0.7f * alpha));
    }
    ui_ellipse(cx - r * 0.3f, cy - r * 0.34f, r * 0.4f, r * 0.18f, alpha_f(COL_WHITE, 0.45f * alpha));
    ui_circle(cx, cy, r * 0.13f, alpha_f(rgb(0xE8, 0xF0, 0xFF), 0.8f * alpha));
    ui_circle(cx, cy, r * 0.07f, dark ? alpha_f(horizon, alpha) : alpha_f(top, alpha));

    /* The clear case in front, holding the cover. */
    const float bx = 40.0f, by = 26.0f, bs = 132.0f;
    ui_pop();
    ui_depth(-3.0f);
    ui_round_rect(bx + 3.0f, by + 6.0f, bs + 10.0f, bs + 6.0f, 6.0f, alpha_f(rgb(0, 0, 0), 0.25f * alpha));
    ui_round_rect(bx, by, bs + 10.0f, bs + 6.0f, 6.0f, alpha_f(dark ? rgb(0x30, 0x40, 0x70) : COL_WHITE, 0.55f * alpha));
    if (app->cover_shown) {
        ui_cover_draw(bx + 8.0f, by + 3.0f, bs);
    } else {
        ui_round_rect_vgrad(bx + 8.0f, by + 3.0f, bs, bs, 8.0f, alpha_f(c0, alpha), alpha_f(c1, alpha));
        ui_icon_note(bx + 8.0f + bs * 0.5f, by + 3.0f + bs * 0.5f, 54.0f, alpha_f(COL_WHITE, 0.7f * alpha));
    }
    ui_rect(bx + 2.0f, by + 2.0f, 5.0f, bs + 2.0f, alpha_f(COL_WHITE, 0.35f * alpha)); /* the hinge */
    ui_triangle(bx, by, bx + bs * 0.9f, by, bx, by + bs * 0.75f, alpha_f(COL_WHITE, 0.14f * alpha));
    ui_line(bx, by, bx + bs + 10.0f, by, 1.2f, alpha_f(COL_WHITE, 0.8f * alpha));

    ui_pop();

    /* A few glints around the rim on the beat. */
    for (int i = 72; i < VIS_PARTICLES; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->life <= 0.0f)
            continue;
        float a = p->x * 0.0157f;
        flare(cx + cosf(a) * r * 0.92f - ui_eye(), cy + sinf(a) * r * 0.92f, 5.0f + 9.0f * p->life, COL_WHITE, p->life * alpha);
    }
    (void)sp;
    uint32_t ink = dark ? COL_WHITE : rgb(0x14, 0x22, 0x3C);
    const PlayerTrack *track = player_current(&app->player);
    if (has_synced_lyrics(app)) {
        draw_vis_lyric(app, 200.0f, 184.0f, 370.0f, 50.0f, true, 0.58f, 0.42f, alpha, ink);
    } else if (track) {
        float y = fitted(track->title, 200.0f, 180.0f, 0.75f, 0.48f, 370.0f, 1, UI_ALIGN_CENTER, alpha_f(ink, alpha));
        fitted(artist_of(track), 200.0f, y, 0.5f, 0.4f, 370.0f, 1, UI_ALIGN_CENTER, alpha_f(ink, 0.8f * alpha));
    }
}

/* ==== Channels ================================================================================= */

#define TILE_COLS 4
#define TILE_ROWS 2
#define TILE_W    86.0f
#define TILE_H    52.0f
#define TILE_GAP  8.0f

/* What one tile shows: a little picture of the music, different from tile to tile. */
static void draw_tile_content(const App *app, int i, float x, float y, float w, float h, bool dark, float alpha)
{
    const Spectrum *sp = &app->spectrum;
    uint32_t c = app_vis_color(app, i % 3);
    c = dark ? theme_mix(c, COL_WHITE, 0.15f) : theme_mix(c, rgb(0x20, 0x30, 0x40), 0.1f);
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    switch (i % 4) {
    case 1: { /* bars */
        const int n = 7;
        float bw = w / (float)n;
        for (int k = 0; k < n; k++) {
            float v = band_at(sp, ((float)((i * 5 + k * 3) % 40) + 2.0f) / 44.0f);
            float bh = 3.0f + v * v * (h - 6.0f);
            ui_round_rect(x + (float)k * bw + 1.5f, y + h - bh - 2.0f, bw - 3.0f, bh, 1.5f, alpha_f(c, alpha));
        }
        break;
    }
    case 2: { /* a wave */
        float px = x + 2.0f, py = cy;
        for (int k = 1; k <= 24; k++) {
            float nx = x + 2.0f + (w - 4.0f) * (float)k / 24.0f;
            float ny = cy + sp->wave[(k * 2 + i * 7) % 64] * h * 0.42f;
            ui_line(px, py, nx, ny, 2.0f, alpha_f(c, alpha));
            px = nx;
            py = ny;
        }
        break;
    }
    case 3: { /* rings */
        float v = band_at(sp, (float)(i * 9 % 40) / 40.0f);
        for (int k = 0; k < 3; k++) {
            float r = (5.0f + (float)k * 6.0f) * (0.7f + 0.5f * v);
            arc(cx, cy, r, r, 0.0f, TAU, 16, 1.6f, alpha_f(c, (0.9f - 0.25f * (float)k) * alpha));
        }
        ui_circle(cx, cy, 2.5f + v * 3.0f, alpha_f(c, alpha));
        break;
    }
    default: { /* a level, filling from the bottom */
        float v = band_at(sp, (float)(i * 11 % 40) / 40.0f);
        float fh = (h - 4.0f) * (0.15f + 0.85f * v);
        ui_round_rect_vgrad(x + 2.0f, y + h - 2.0f - fh, w - 4.0f, fh, 4.0f, alpha_f(theme_mix(c, COL_WHITE, 0.4f), alpha),
                            alpha_f(c, alpha));
        ui_icon_note(cx, cy, 16.0f, alpha_f(dark ? COL_WHITE : rgb(0x5A, 0x64, 0x72), 0.7f * alpha));
        break;
    }
    }
}

/*
 * Channels: in the spirit of a console menu of the late 2000s. A soft striped
 * background, a grid of rounded tiles (the cover in the first, little moving
 * pictures of the music in the others), a blue outline that moves on to
 * another tile on each beat, and a curved bar along the bottom with round
 * buttons and the song. White and grey in the light theme, charcoal in the dark.
 */
static void draw_wii(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    const uint32_t blue = rgb(0x34, 0xBE, 0xED);
    uint32_t bg_top = dark ? rgb(0x26, 0x2A, 0x31) : rgb(0xF2, 0xF4, 0xF6);
    uint32_t bg_low = dark ? rgb(0x15, 0x18, 0x1D) : rgb(0xDF, 0xE3, 0xE8);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, bg_top, bg_low);
    uint32_t stripe = dark ? rgb(0x31, 0x36, 0x3E) : rgb(0xD5, 0xDA, 0xE0);
    for (float y = 2.0f; y < 176.0f; y += 4.0f)
        ui_rect(0.0f, y, TOP_W, 1.0f, alpha_f(stripe, 0.5f * alpha));

    const float x0 = (TOP_W - (TILE_COLS * TILE_W + (TILE_COLS - 1) * TILE_GAP)) * 0.5f, y0 = 28.0f;
    uint32_t edge = dark ? rgb(0x46, 0x4E, 0x5A) : rgb(0xB9, 0xC0, 0xCA);
    for (int i = 0; i < TILE_COLS * TILE_ROWS; i++) {
        float x = x0 + (float)(i % TILE_COLS) * (TILE_W + TILE_GAP);
        float y = y0 + (float)(i / TILE_COLS) * (TILE_H + TILE_GAP);
        bool lit = i == app->vis_tile;
        ui_depth(lit ? -2.5f * app->vis_tile_glow : 1.0f);
        if (lit) {
            float g = app->vis_tile_glow;
            glow(x + TILE_W * 0.5f, y + TILE_H * 0.5f, TILE_W * 0.8f, TILE_H * 0.9f, blue, (0.25f + 0.35f * g) * alpha);
            ui_round_rect(x - 3.0f, y - 3.0f, TILE_W + 6.0f, TILE_H + 6.0f, 13.0f, alpha_f(blue, alpha));
        } else {
            ui_round_rect(x + 1.0f, y + 2.5f, TILE_W, TILE_H, 10.0f, alpha_f(rgb(0, 0, 0), 0.08f * alpha));
            ui_round_rect(x - 1.0f, y - 1.0f, TILE_W + 2.0f, TILE_H + 2.0f, 11.0f, alpha_f(edge, alpha));
        }
        ui_round_rect_vgrad(x, y, TILE_W, TILE_H, 10.0f,
                            alpha_f(dark ? rgb(0x3A, 0x40, 0x4A) : COL_WHITE, alpha),
                            alpha_f(dark ? rgb(0x29, 0x2E, 0x36) : rgb(0xEA, 0xED, 0xF1), alpha));
        if (i == 0 && app->cover_shown) {
            ui_cover_draw(x + (TILE_W - 44.0f) * 0.5f, y + 4.0f, 44.0f);
        } else if (i == 0) {
            ui_icon_note(x + TILE_W * 0.5f, y + TILE_H * 0.5f, 24.0f, alpha_f(blue, alpha));
        } else {
            draw_tile_content(app, i, x + 6.0f, y + 6.0f, TILE_W - 12.0f, TILE_H - 12.0f, dark, alpha);
        }
        ui_round_rect_vgrad(x + 2.0f, y + 2.0f, TILE_W - 4.0f, TILE_H * 0.42f, 8.0f,
                            alpha_f(COL_WHITE, (dark ? 0.12f : 0.55f) * alpha), alpha_f(COL_WHITE, 0.0f));
        ui_pop();
    }

    const PlayerTrack *track = player_current(&app->player);
    uint32_t ink = dark ? rgb(0xD0, 0xD6, 0xDE) : rgb(0x84, 0x8E, 0x9A);
    if (track)
        fitted(track->title, 200.0f, 146.0f, 0.82f, 0.5f, 350.0f, 1, UI_ALIGN_CENTER, alpha_f(ink, alpha));

    /* The bar along the bottom, rising in a gentle curve in the middle and around the buttons. */
    uint32_t face = dark ? rgb(0x34, 0x3A, 0x43) : rgb(0xF6, 0xF7, 0xF9);
    uint32_t face_low = dark ? rgb(0x1C, 0x20, 0x26) : rgb(0xD6, 0xDB, 0xE2);
    uint32_t line = dark ? rgb(0x55, 0x5E, 0x6B) : rgb(0xA4, 0xAE, 0xBB);
    const float bar_y = 186.0f;
    ui_ellipse(30.0f, bar_y - 12.0f, 340.0f, 40.0f, alpha_f(line, alpha));
    ui_circle(44.0f, 206.0f, 32.0f, alpha_f(line, alpha));
    ui_circle(356.0f, 206.0f, 32.0f, alpha_f(line, alpha));
    ui_rect(0.0f, bar_y - 1.0f, TOP_W, 2.0f, alpha_f(line, alpha));
    ui_ellipse(31.0f, bar_y - 11.0f, 338.0f, 40.0f, alpha_f(face, alpha));
    ui_circle(44.0f, 206.0f, 31.0f, alpha_f(face, alpha));
    ui_circle(356.0f, 206.0f, 31.0f, alpha_f(face, alpha));
    ui_rect_vgrad(0.0f, bar_y, TOP_W, SCREEN_H - bar_y, face, face_low);

    /* Round buttons: what's playing on the left, how far along on the right. */
    for (int k = 0; k < 2; k++) {
        float bx = k ? 356.0f : 44.0f, by = 206.0f;
        ui_circle(bx, by + 1.5f, 24.0f, alpha_f(rgb(0, 0, 0), 0.12f * alpha));
        ui_circle(bx, by, 24.0f, alpha_f(line, alpha));
        ui_circle(bx, by, 22.5f, alpha_f(dark ? rgb(0x46, 0x4D, 0x58) : COL_WHITE, alpha));
        ui_ellipse(bx - 15.0f, by - 20.0f, 30.0f, 16.0f, alpha_f(COL_WHITE, (dark ? 0.12f : 0.7f) * alpha));
    }
    if (app->player.status == PLAYBACK_PLAYING)
        ui_icon_pause(44.0f, 206.0f, 16.0f, alpha_f(blue, alpha));
    else
        ui_icon_play(46.0f, 206.0f, 16.0f, alpha_f(blue, alpha));
    float fraction = progress_fraction(app);
    arc(356.0f, 206.0f, 18.0f, 18.0f, 0.0f, TAU, 24, 2.0f, alpha_f(line, 0.6f * alpha));
    if (fraction > 0.0f)
        arc(356.0f, 206.0f, 18.0f, 18.0f, -1.5708f, -1.5708f + TAU * fraction, 2 + (int)(fraction * 24.0f), 3.0f,
            alpha_f(blue, alpha));
    char elapsed[16];
    format_time(elapsed, sizeof elapsed, app_position_ms(app));
    ui_text_vcenter(elapsed, 356.0f, 196.0f, 20.0f, TEXT_TINY, alpha_f(dark ? COL_WHITE : rgb(0x5A, 0x64, 0x72), alpha),
                    UI_ALIGN_CENTER, 0.0f);

    if (track) {
        uint32_t text = dark ? rgb(0xE6, 0xEA, 0xEF) : rgb(0x5A, 0x64, 0x72);
        fitted(artist_of(track), 200.0f, 182.0f, 0.5f, 0.4f, 230.0f, 1, UI_ALIGN_CENTER, alpha_f(text, alpha));
        draw_vis_lyric(app, 200.0f, 204.0f, 236.0f, 34.0f, true, 0.5f, 0.38f, alpha, text);
    }
}

/* ==== Vaporwave =========================================================================== */

/* A palm tree's silhouette standing at (x, ground), leaning by `lean`, its fronds swaying. */
static void palm(float x, float ground, float height, float lean, float sway, uint32_t color)
{
    float tx = x, ty = ground;
    for (int k = 1; k <= 10; k++) {
        float f = (float)k / 10.0f;
        float nx = x + lean * f * f * height, ny = ground - f * height;
        ui_line(tx, ty, nx, ny, 5.0f - f * 2.0f, color);
        tx = nx;
        ty = ny;
    }
    for (int leaf = 0; leaf < 7; leaf++) {
        float a = -3.0f + (float)leaf * 0.5f + sway * (0.4f + 0.1f * (float)leaf);
        float len = height * (0.42f + 0.08f * (float)(leaf % 3));
        float px = tx, py = ty;
        for (int s = 1; s <= 6; s++) {
            float f = (float)s / 6.0f;
            float droop = f * f * len * 0.45f;
            float nx = tx + cosf(a) * len * f, ny = ty + sinf(a) * len * f + droop;
            ui_line(px, py, nx, ny, 4.0f * (1.0f - f) + 1.0f, color);
            px = nx;
            py = ny;
        }
    }
}

/*
 * Vaporwave: a striped sun setting behind wireframe mountains, palm trees, and
 * a neon grid floor that runs toward you with the music and ripples with it.
 * The title in chrome with colour fringes. A night sky in magenta and indigo in
 * the dark theme; pastel lilac, pink and peach in the light one.
 */
static void draw_vapor(const App *app, float alpha)
{
    const Spectrum *sp = &app->spectrum;
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    const float hy = 150.0f;
    uint32_t sky0 = dark ? rgb(0x12, 0x03, 0x2A) : rgb(0xB4, 0xA6, 0xF4);
    uint32_t sky1 = dark ? rgb(0x5A, 0x0E, 0x6E) : rgb(0xF4, 0xAC, 0xD8);
    uint32_t sky2 = dark ? rgb(0xE0, 0x38, 0x78) : rgb(0xFF, 0xD6, 0xB4);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, 90.0f, sky0, sky1);
    ui_rect_vgrad(0.0f, 90.0f, TOP_W, hy - 90.0f, sky1, sky2);
    if (dark) {
        for (int i = 0; i < 48; i++) {
            const VisParticle *p = &app->particles[i];
            float twinkle = 0.25f + 0.55f * (0.5f + 0.5f * sinf(p->phase * 2.0f));
            ui_circle(p->x + ui_eye() * 6.0f, p->y * 0.42f, 0.6f + p->size * 0.8f, alpha_f(COL_WHITE, twinkle * alpha));
        }
    }

    /* The sun, cut by stripes that drift down, swelling a little with the bass. */
    const float scx = 200.0f + ui_eye() * 6.0f, scy = 122.0f;
    float r = 62.0f * (1.0f + app->vis_bass * 0.05f);
    uint32_t sun_top = dark ? rgb(0xFF, 0xE4, 0x5C) : rgb(0xFF, 0xF2, 0x9A);
    uint32_t sun_low = dark ? rgb(0xFF, 0x2E, 0x8E) : rgb(0xFF, 0x82, 0xB8);
    glow(scx, scy, r * 2.0f, r * 1.6f, sun_low, (dark ? 0.45f : 0.4f) * alpha);
    float drift = (app->vis_travel - floorf(app->vis_travel)) * 9.0f;
    for (float y = scy - r; y < hy; y += 2.0f) {
        float dy = y + 1.0f - scy;
        if (dy * dy >= r * r)
            continue;
        if (dy > -r * 0.15f) {
            /* Gaps grow wider toward the bottom. */
            float k = (dy + r * 0.15f) / (r * 1.15f);
            float phase = fmodf(dy - drift + 90.0f, 9.0f);
            if (phase < 1.0f + k * 5.0f)
                continue;
        }
        float half = sqrtf(r * r - dy * dy);
        float f = (y - (scy - r)) / (2.0f * r);
        ui_rect(scx - half, y, half * 2.0f, 2.0f, alpha_f(theme_mix(sun_top, sun_low, clampf01(f)), alpha));
    }

    /* Mountains: dark shapes with neon edges. */
    static const float left_peaks[][2] = { { -10, 150 }, { 30, 112 }, { 62, 130 }, { 96, 98 }, { 128, 126 }, { 150, 150 } };
    static const float right_peaks[][2] = { { 250, 150 }, { 276, 120 }, { 304, 134 }, { 336, 96 }, { 372, 124 }, { 410, 150 } };
    uint32_t rock = dark ? rgb(0x26, 0x06, 0x46) : rgb(0xA4, 0x8A, 0xE0);
    uint32_t neon = dark ? rgb(0x40, 0xF0, 0xFF) : rgb(0xFF, 0xFF, 0xFF);
    ui_depth(4.0f);
    for (int side = 0; side < 2; side++) {
        const float(*pk)[2] = side ? right_peaks : left_peaks;
        for (int i = 0; i + 1 < 6; i++) {
            ui_triangle(pk[i][0], pk[i][1], pk[i + 1][0], pk[i + 1][1], pk[i][0], hy, alpha_f(rock, alpha));
            ui_triangle(pk[i + 1][0], pk[i + 1][1], pk[i + 1][0], hy, pk[i][0], hy, alpha_f(rock, alpha));
            ui_line(pk[i][0], pk[i][1], pk[i + 1][0], pk[i + 1][1], 1.2f, alpha_f(neon, 0.75f * alpha));
            if (i > 0)
                ui_line(pk[i][0], pk[i][1], pk[i][0] + (pk[i][0] < 200.0f ? 12.0f : -12.0f), hy, 0.8f,
                        alpha_f(neon, 0.35f * alpha));
        }
    }
    ui_pop();

    /* The floor and its grid, rippling with the music. */
    ui_rect_vgrad(0.0f, hy, TOP_W, SCREEN_H - hy, dark ? rgb(0x1E, 0x03, 0x36) : rgb(0xEA, 0xDC, 0xFF),
                  dark ? rgb(0x05, 0x00, 0x10) : rgb(0xCC, 0xB6, 0xF6));
    uint32_t grid = dark ? rgb(0xFF, 0x3C, 0xC8) : rgb(0xD8, 0x3C, 0xB0);
    for (int i = -10; i <= 10; i++)
        ui_line(200.0f + (float)i * 8.0f + ui_eye() * 6.0f, hy, 200.0f + (float)i * 64.0f, 240.0f, 1.0f, alpha_f(grid, 0.55f * alpha));
    float travel = app->vis_travel - floorf(app->vis_travel);
    for (int i = 0; i < 8; i++) {
        float z = ((float)i + travel) / 8.0f;
        float y = hy + 92.0f * z * z;
        float px = 0.0f, py = y;
        for (int s = 1; s <= 16; s++) {
            float x = (float)s * 25.0f;
            float v = band_at(sp, fabsf((float)s - 8.0f) / 8.0f);
            float ny = y - v * 7.0f * z;
            ui_line(px, py, x, ny, 1.0f + z, alpha_f(grid, (0.25f + 0.65f * z) * alpha));
            px = x;
            py = ny;
        }
    }
    ui_rect(0.0f, hy - 1.0f, TOP_W, 2.0f, alpha_f(dark ? rgb(0xFF, 0x9C, 0xE8) : COL_WHITE, 0.9f * alpha));

    float sway = sinf(t * 0.8f) * 0.08f + app->vis_bass * 0.12f;
    uint32_t tree = dark ? rgb(0x08, 0x00, 0x16) : rgb(0x6C, 0x40, 0x9C);
    ui_depth(1.0f);
    palm(34.0f, 172.0f, 92.0f, 0.25f, sway, alpha_f(tree, alpha));
    palm(372.0f, 176.0f, 80.0f, -0.3f, -sway, alpha_f(tree, alpha));
    ui_pop();

    /* The title in chrome, with cyan and pink fringes. */
    const PlayerTrack *track = player_current(&app->player);
    uint32_t ink = dark ? COL_WHITE : rgb(0x3A, 0x14, 0x56);
    if (track) {
        TextFit tf = fit_text(track->title, 0.9f, 0.5f, 340.0f, 1);
        ui_depth(-2.0f);
        ui_text(track->title, 198.5f, 24.0f, tf.scale, alpha_f(rgb(0x30, 0xF0, 0xFF), 0.7f * alpha), UI_ALIGN_CENTER,
                340.0f);
        ui_text(track->title, 201.5f, 24.0f, tf.scale, alpha_f(rgb(0xFF, 0x40, 0xC0), 0.7f * alpha), UI_ALIGN_CENTER,
                340.0f);
        ui_text(track->title, 200.0f, 24.0f, tf.scale, alpha_f(ink, alpha), UI_ALIGN_CENTER, 340.0f);
        fitted(artist_of(track), 200.0f, 24.0f + tf.height, 0.5f, 0.4f, 300.0f, 1, UI_ALIGN_CENTER,
               alpha_f(ink, 0.85f * alpha));
        ui_pop();
    }
    draw_vis_lyric(app, 200.0f, 192.0f, 300.0f, 44.0f, true, 0.56f, 0.4f, alpha, dark ? COL_WHITE : rgb(0x3A, 0x14, 0x56));
}

/* ==== Shared by the newer styles ========================================================== */

/* A ring between radius r0 and r1 (an ellipse when ry_scale isn't 1). */
static void ring(float cx, float cy, float r0, float r1, float ry_scale, int segments, uint32_t color)
{
    float pa = 0.0f;
    for (int i = 1; i <= segments; i++) {
        float a = (float)i * TAU / (float)segments;
        float c0 = cosf(pa), s0 = sinf(pa), c1 = cosf(a), s1 = sinf(a);
        ui_quad_grad(cx + c0 * r0, cy + s0 * r0 * ry_scale, color, cx + c1 * r0, cy + s1 * r0 * ry_scale, color,
                     cx + c1 * r1, cy + s1 * r1 * ry_scale, color, cx + c0 * r1, cy + s0 * r1 * ry_scale, color);
        pa = a;
    }
}

static void quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t color)
{
    ui_quad_grad(x0, y0, color, x1, y1, color, x2, y2, color, x3, y3, color);
}

/* Text with an outline all round (the look of home-made videos and old skins). */
static void outlined(const char *s, float x, float y, float scale, uint32_t fill, uint32_t edge, UiAlign align,
                     float max_w, int lines, float thick)
{
    static const float k_dirs[8][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 }, { -0.7f, -0.7f }, { 0.7f, -0.7f },
                                        { -0.7f, 0.7f }, { 0.7f, 0.7f } };
    for (int d = 0; d < 8; d++) {
        float ox = k_dirs[d][0] * thick, oy = k_dirs[d][1] * thick;
        if (lines > 1)
            ui_text_wrapped(s, x + ox, y + oy, scale, edge, max_w, lines, align);
        else
            ui_text(s, x + ox, y + oy, scale, edge, align, max_w);
    }
    if (lines > 1)
        ui_text_wrapped(s, x, y, scale, fill, max_w, lines, align);
    else
        ui_text(s, x, y, scale, fill, align, max_w);
}

static bool lyric_line_text(const App *app, int line, char *out, size_t size);

/* The lyric line being sung, as one string; false between lines (and in long breaks). */
static bool current_lyric_line(const App *app, char *out, size_t size, uint32_t *begin_ms, int *index)
{
    if (!has_synced_lyrics(app) || size == 0)
        return false;
    const Lyrics *l = &app->lyrics;
    uint32_t t = app_lyrics_time(app);
    int line = lyrics_line_at(l, t);
    if (line < 0)
        return false;
    if (line + 1 < l->line_count && app->lyric_box[line + 1].gap_before && t >= l->lines[line].end + 500u)
        return false;
    *begin_ms = l->lines[line].begin;
    *index = line;
    return lyric_line_text(app, line, out, size);
}

/* Lyric line `line` as one string; false when it is empty. */
static bool lyric_line_text(const App *app, int line, char *out, size_t size)
{
    const Lyrics *l = &app->lyrics;
    const LyricLine *ln = &l->lines[line];
    size_t n = 0;
    out[0] = '\0';
    for (int w = 0; w < ln->count && n + 2 < size; w++) {
        const LyricWord *word = &l->words[ln->first + w];
        if (word->space_before && n > 0)
            out[n++] = ' ';
        int wrote = snprintf(out + n, size - n, "%s", word->text);
        n = wrote < 0 ? n : (n + (size_t)wrote >= size ? size - 1 : n + (size_t)wrote);
    }
    out[n] = '\0';
    return n > 0;
}

/* The song's title and artist centred on cx, from y down, fitted; returns how far down it reached. */
static float centred_song(const App *app, float cx, float y, float max_w, float title_scale, uint32_t ink,
                          float alpha)
{
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return y;
    y = fitted(track->title, cx, y, title_scale, title_scale * 0.66f, max_w, 1, UI_ALIGN_CENTER, alpha_f(ink, alpha));
    return fitted(artist_of(track), cx, y, title_scale * 0.68f, 0.38f, max_w, 1, UI_ALIGN_CENTER,
                  alpha_f(ink, 0.8f * alpha));
}

/* The same, centred up and down in a box from y to y + h. */
static void centred_song_in(const App *app, float cx, float y, float h, float max_w, float title_scale, uint32_t ink,
                            float alpha)
{
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    TextFit a = fit_text(track->title, title_scale, title_scale * 0.66f, max_w, 1);
    TextFit b = fit_text(artist_of(track), title_scale * 0.68f, 0.38f, max_w, 1);
    float top = y + (h - a.height - b.height) * 0.5f;
    draw_fit(track->title, &a, cx, top, max_w, UI_ALIGN_CENTER, alpha_f(ink, alpha));
    draw_fit(artist_of(track), &b, cx, top + a.height, max_w, UI_ALIGN_CENTER, alpha_f(ink, 0.8f * alpha));
}

/* ==== Handheld ============================================================================ */

/* A point of the turning case, seen in perspective from in front. */
static void case_point(float x, float y, float z, float ca, float sa, float cx, float cy, float *sx, float *sy)
{
    const float focal = 430.0f;
    float rx = x * ca + z * sa, rz = -x * sa + z * ca;
    float k = focal / (focal + rz);
    *sx = cx + rx * k;
    *sy = cy + y * k;
}

/* How bright the case's sheen is at u (0..1 across the cover) when the band is centred on c. */
static float sheen_at(float u, float c)
{
    float d = fabsf(u - c) / 0.16f;
    return d >= 1.0f ? 0.0f : 0.34f * (1.0f - d) * (1.0f - d);
}

/*
 * A clear disc case turning about its upright axis: the cover behind the front,
 * the back insert in the cover's colours when it has turned round, and its edge
 * in between.
 */
static void draw_turning_case(const App *app, float cx, float cy, float angle, float scale, bool dark, float alpha)
{
    const float hw = 60.0f * scale, hh = 54.0f * scale, hd = 6.0f * scale;
    float ca = cosf(angle), sa = sinf(angle);
    uint32_t c0 = app_vis_color(app, 0), c1 = app_vis_color(app, 1);
    float px[4], py[4];

    /* Its shadow on the ground. */
    float shadow_w = (fabsf(ca) * hw + fabsf(sa) * hd) * 2.2f;
    glow(cx, cy + hh + 18.0f * scale, shadow_w * 0.6f, 9.0f * scale, rgb(0, 0, 0), (dark ? 0.5f : 0.22f) * alpha);

    /* The edge facing us (x = +hw when the case turns one way, -hw the other). */
    float side = sa > 0.0f ? hw : -hw;
    case_point(side, -hh, -hd, ca, sa, cx, cy, &px[0], &py[0]);
    case_point(side, -hh, hd, ca, sa, cx, cy, &px[1], &py[1]);
    case_point(side, hh, hd, ca, sa, cx, cy, &px[2], &py[2]);
    case_point(side, hh, -hd, ca, sa, cx, cy, &px[3], &py[3]);
    uint32_t edge = dark ? rgb(0x7C, 0x88, 0xA0) : rgb(0xC8, 0xD0, 0xDC);
    quad(px[0], py[0], px[1], py[1], px[2], py[2], px[3], py[3], alpha_f(edge, 0.9f * alpha));
    ui_line(px[0], py[0], px[3], py[3], 1.0f, alpha_f(COL_WHITE, 0.6f * alpha));

    bool front = ca > 0.0f;
    float z = front ? -hd : hd;
    case_point(-hw, -hh, z, ca, sa, cx, cy, &px[0], &py[0]);
    case_point(hw, -hh, z, ca, sa, cx, cy, &px[1], &py[1]);
    case_point(hw, hh, z, ca, sa, cx, cy, &px[2], &py[2]);
    case_point(-hw, hh, z, ca, sa, cx, cy, &px[3], &py[3]);
    if (front) {
        /* The cover in slices, each its own height: perspective. The hinge strip on the left. */
        const int slices = 22;
        const float x0 = -hw + 11.0f * scale, x1 = hw - 3.0f * scale, top = -hh + 3.0f * scale, bottom = hh - 3.0f * scale;
        float sheen_top = -0.2f + 1.7f * clampf01(0.5f + sa * 0.9f); /* where the band crosses the top (0..1 across) */
        quad(px[0], py[0], px[1], py[1], px[2], py[2], px[3], py[3], alpha_f(dark ? rgb(0x20, 0x26, 0x34) : COL_WHITE, 0.85f * alpha));
        for (int i = 0; i < slices; i++) {
            float u0 = (float)i / (float)slices, u1 = (float)(i + 1) / (float)slices;
            float ax, ay, bx, by, ex, ey, fx, fy;
            case_point(x0 + (x1 - x0) * u0, top, z, ca, sa, cx, cy, &ax, &ay);
            case_point(x0 + (x1 - x0) * u0, bottom, z, ca, sa, cx, cy, &bx, &by);
            case_point(x0 + (x1 - x0) * u1, top, z, ca, sa, cx, cy, &ex, &ey);
            case_point(x0 + (x1 - x0) * u1, bottom, z, ca, sa, cx, cy, &fx, &fy);
            float sy0 = (ay + ey) * 0.5f, sy1 = (by + fy) * 0.5f;
            float w = ex - ax + 0.6f; /* a hair wider, so no seams show */
            if (app->cover_shown) {
                ui_cover_draw_slice(u0, u1, ax, sy0, w, sy1 - sy0, alpha_f(COL_WHITE, alpha));
            } else {
                uint32_t c = theme_mix(c0, c1, u0);
                ui_rect_vgrad(ax, sy0, w, sy1 - sy0, alpha_f(theme_mix(c, COL_WHITE, 0.3f), alpha), alpha_f(c, alpha));
            }
            /*
             * The clear front catching the light: a soft leaning band that slides across as the
             * case turns, worked out at each slice's corners so it fades in and out at the cover's
             * edges instead of stopping short.
             */
            float s00 = sheen_at(u0, sheen_top), s10 = sheen_at(u1, sheen_top);
            float s01 = sheen_at(u0, sheen_top - 0.3f), s11 = sheen_at(u1, sheen_top - 0.3f);
            if (s00 + s10 + s01 + s11 > 0.0f)
                ui_quad_grad(ax, sy0, alpha_f(COL_WHITE, s00 * alpha), ax + w, sy0, alpha_f(COL_WHITE, s10 * alpha),
                             ax + w, sy1, alpha_f(COL_WHITE, s11 * alpha), ax, sy1, alpha_f(COL_WHITE, s01 * alpha));
        }
        if (!app->cover_shown)
            ui_icon_note((px[0] + px[1]) * 0.5f, (py[0] + py[3]) * 0.5f, 40.0f * scale * fabsf(ca),
                         alpha_f(COL_WHITE, 0.7f * alpha));
        /* The hinge, and the clear front catching the light (a sheen that slides as it turns). */
        float hx0, hy0, hx1, hy1;
        case_point(-hw + 8.0f * scale, -hh, z, ca, sa, cx, cy, &hx0, &hy0);
        case_point(-hw + 8.0f * scale, hh, z, ca, sa, cx, cy, &hx1, &hy1);
        quad(px[0], py[0], hx0, hy0, hx1, hy1, px[3], py[3], alpha_f(COL_WHITE, 0.45f * alpha));
    } else {
        /* The back: an insert in the cover's colours, with the song's details as little lines. */
        uint32_t back = dark ? theme_mix(c1, VIS_BLACK, 0.35f) : theme_mix(c1, COL_WHITE, 0.25f);
        quad(px[0], py[0], px[1], py[1], px[2], py[2], px[3], py[3], alpha_f(back, alpha));
        for (int l = 0; l < 6; l++) {
            float y = -hh + (22.0f + (float)l * 12.0f) * scale;
            float lx0, ly0, lx1, ly1;
            case_point(-hw + 14.0f * scale, y, z, ca, sa, cx, cy, &lx0, &ly0);
            case_point(-hw + (14.0f + (l == 0 ? 70.0f : 40.0f + (float)((l * 37) % 50))) * scale, y, z, ca, sa, cx, cy,
                       &lx1, &ly1);
            ui_line(lx0, ly0, lx1, ly1, l == 0 ? 3.0f : 2.0f, alpha_f(COL_WHITE, (l == 0 ? 0.8f : 0.5f) * alpha));
        }
    }
    for (int i = 0; i < 4; i++)
        ui_line(px[i], py[i], px[(i + 1) % 4], py[(i + 1) % 4], 1.2f, alpha_f(COL_WHITE, 0.8f * alpha));
}

/*
 * Handheld: after the handheld's home menu: a soft field of rounded squares that
 * light up in slow waves and float upward, coloured from the cover, around a
 * clear disc case turning slowly in 3D with the cover inside. Pale in the light
 * theme, deep in the dark one.
 */
static void draw_3ds(const App *app, float alpha)
{
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    uint32_t c0 = app_vis_color(app, 0), c1 = app_vis_color(app, 1), c2 = app_vis_color(app, 2);
    uint32_t top = dark ? theme_mix(c0, VIS_BLACK, 0.72f) : theme_mix(c0, COL_WHITE, 0.82f);
    uint32_t low = dark ? theme_mix(c1, VIS_BLACK, 0.85f) : theme_mix(c1, COL_WHITE, 0.62f);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, top, low);

    /*
     * The field of squares drifts down and to the right. Each square keeps its place in the
     * field (its wave and its band are worked out from where it is in the field, not on screen),
     * so the field loops without a jump. Squares light up in slow waves, and the music lights
     * each column from the bottom like a quiet equalizer.
     */
    const Spectrum *sp = &app->spectrum;
    uint32_t tile = dark ? theme_mix(c0, COL_WHITE, 0.25f) : COL_WHITE;
    const float cell = 40.0f;
    float ox = fmodf(t * 4.0f, cell * 64.0f), oy = fmodf(t * 2.0f, cell * 64.0f);
    int first_col = (int)floorf(ox / cell), first_row = (int)floorf(oy / cell);
    float dx = ox - (float)first_col * cell, dy = oy - (float)first_row * cell;
    for (int row = -1; row < 7; row++) {
        for (int col = -1; col < 11; col++) {
            int wc = col - first_col, wr = row - first_row;
            float x = (float)col * cell + dx, y = (float)row * cell + dy;
            float wave = sinf((float)wc * 0.55f + (float)wr * 0.8f - t * 0.9f) * 0.5f + 0.5f;
            wave = wave * wave * wave;
            float band = band_at(sp, clampf01((x + 20.0f) / 440.0f) * 0.85f + 0.05f);
            float lit = clampf01(band * 7.0f - (SCREEN_H - y) / cell + 1.0f) * 0.7f;
            float a = fmaxf(wave - 0.25f, 0.0f) * (1.0f + app->vis_bass * 0.6f) + lit;
            if (a < 0.02f)
                continue;
            a *= dark ? 0.16f : 0.5f;
            ui_round_rect(x + 3.0f, y + 3.0f, cell - 6.0f, cell - 6.0f, 7.0f, alpha_f(tile, a * alpha));
        }
    }
    /* Squares floating up, the nearer ones larger and clearer. */
    for (int i = 0; i < 40; i++) {
        const VisParticle *p = &app->particles[i];
        float s = 5.0f + p->size * 20.0f;
        ui_depth(5.0f - 6.0f * p->size);
        float a = (0.18f + 0.3f * p->size) * (0.6f + 0.4f * sinf(p->phase));
        uint32_t c = i % 3 == 0 ? c2 : (i % 3 == 1 ? c1 : tile);
        if (!dark)
            c = theme_mix(c, COL_WHITE, 0.45f);
        ui_round_rect(p->x - s * 0.5f, p->y - s * 0.5f, s, s, s * 0.22f, alpha_f(c, a * alpha));
        if (p->size > 0.7f)
            round_outline(p->x - s * 0.5f, p->y - s * 0.5f, s, s, s * 0.22f, 1.0f, alpha_f(COL_WHITE, a * alpha));
        ui_pop();
    }

    /* A light behind the case, and the case turning slowly (a touch faster when loud). */
    const float cx = 200.0f, cy = 104.0f;
    float beat = sp->beat;
    glow(cx, cy, 150.0f + beat * 18.0f, 110.0f + beat * 12.0f, dark ? theme_mix(c0, COL_WHITE, 0.3f) : COL_WHITE,
         (dark ? 0.35f + 0.25f * beat : 0.7f + 0.2f * beat) * alpha);
    /* In 3D each eye sees the case from its own side: it is really solid. */
    float angle = t * 0.22f + app->vis_travel * 0.5f + ui_eye() * 0.05f;
    ui_depth(-1.5f);
    draw_turning_case(app, cx, cy - beat * 3.0f, angle, 1.0f + app->vis_bass * 0.06f + beat * 0.025f, dark, alpha);
    ui_pop();

    /* The song on a soft bar along the bottom; the lyric line over the case. */
    uint32_t ink = dark ? COL_WHITE : rgb(0x1C, 0x24, 0x30);
    ui_round_rect(40.0f, 186.0f, 320.0f, 46.0f, 23.0f, alpha_f(dark ? VIS_BLACK : COL_WHITE, (dark ? 0.4f : 0.6f) * alpha));
    round_outline(40.0f, 186.0f, 320.0f, 46.0f, 23.0f, 1.0f, alpha_f(COL_WHITE, (dark ? 0.25f : 0.9f) * alpha));
    centred_song_in(app, 200.0f, 186.0f, 46.0f, 290.0f, 0.62f, ink, alpha);
    draw_vis_lyric(app, 200.0f, 26.0f, 370.0f, 34.0f, true, 0.52f, 0.4f, alpha, ink);
}

/* ==== Vinyl =============================================================================== */

#define VINYL_X 130.0f
#define VINYL_Y 122.0f
#define VINYL_R 100.0f

/*
 * Vinyl: a record player seen from above, on a wooden plinth. The record turns
 * at 33 1/3 while the song plays (and stops with it), the cover is its label,
 * light slides over the grooves, the platter's strobe dots turn with it, and
 * the tone arm moves in toward the label as the song goes on. Honey-coloured
 * wood in the light theme; dark walnut under a warm lamp in the dark one.
 */
static void draw_vinyl(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    uint32_t c0 = app_vis_color(app, 0), c1 = app_vis_color(app, 1);
    uint32_t wood0 = dark ? rgb(0x2E, 0x1A, 0x10) : rgb(0xD9, 0xA8, 0x6C);
    uint32_t wood1 = dark ? rgb(0x18, 0x0D, 0x08) : rgb(0xB8, 0x82, 0x4C);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, wood0, wood1);
    /* Grain: long, slightly wavy lines. */
    uint32_t grain = dark ? rgb(0x0A, 0x05, 0x02) : rgb(0x8E, 0x5C, 0x2E);
    for (int g = 0; g < 16; g++) {
        float y0 = 6.0f + (float)g * 15.0f + (float)((g * 7) % 5);
        float px = 0.0f, py = y0;
        for (int s = 1; s <= 8; s++) {
            float x = (float)s * 50.0f;
            float y = y0 + 3.0f * sinf((float)s * 0.9f + (float)g * 1.7f);
            ui_line(px, py, x, y, g % 3 == 0 ? 1.5f : 0.8f, alpha_f(grain, (dark ? 0.5f : 0.22f) * alpha));
            px = x;
            py = y;
        }
    }
    if (dark)
        glow(150.0f, 60.0f, 260.0f, 200.0f, rgb(0xFF, 0xB8, 0x60), 0.22f * alpha); /* the lamp */

    /* The platter: a metal rim with strobe dots that turn with the record. */
    uint32_t steel = dark ? rgb(0x70, 0x74, 0x7C) : rgb(0xC4, 0xC8, 0xD0);
    float turn = (float)app_position_ms(app) / 1000.0f * (TAU * 33.333f / 60.0f);
    glow(VINYL_X + 4.0f, VINYL_Y + 8.0f, VINYL_R * 1.2f, VINYL_R * 1.2f, rgb(0, 0, 0), (dark ? 0.6f : 0.35f) * alpha);
    ui_circle(VINYL_X, VINYL_Y, VINYL_R + 7.0f, alpha_f(steel, alpha));
    for (int d = 0; d < 36; d++) {
        float a = turn + (float)d * (TAU / 36.0f);
        ui_rect(VINYL_X + cosf(a) * (VINYL_R + 4.0f) - 1.0f, VINYL_Y + sinf(a) * (VINYL_R + 4.0f) - 1.0f, 2.0f, 2.0f,
                alpha_f(dark ? rgb(0x30, 0x32, 0x38) : rgb(0x70, 0x74, 0x7C), alpha));
    }

    /* The record, the cover as its label (the black ring hides its corners), and the grooves. */
    uint32_t vinyl = rgb(0x0C, 0x0C, 0x0E);
    ui_circle(VINYL_X, VINYL_Y, VINYL_R, alpha_f(vinyl, alpha));
    const float label = 34.0f;
    if (app->cover_shown) {
        ui_cover_draw_rotated(VINYL_X, VINYL_Y, label * 2.05f, turn, alpha_f(COL_WHITE, alpha), 0.0f);
    } else {
        ui_circle(VINYL_X, VINYL_Y, label, alpha_f(c0, alpha));
        ui_circle(VINYL_X, VINYL_Y, label * 0.62f, alpha_f(c1, alpha));
        for (int m = 0; m < 2; m++) {
            float a = turn + (float)m * 3.1416f;
            ui_line(VINYL_X + cosf(a) * label * 0.7f, VINYL_Y + sinf(a) * label * 0.7f, VINYL_X + cosf(a) * label * 0.92f,
                    VINYL_Y + sinf(a) * label * 0.92f, 2.0f, alpha_f(COL_WHITE, 0.7f * alpha));
        }
    }
    ring(VINYL_X, VINYL_Y, label, label * 1.48f, 1.0f, 32, alpha_f(vinyl, alpha));
    for (int g = 0; g < 9; g++) {
        float r = label + 6.0f + (float)g * 6.6f;
        arc(VINYL_X, VINYL_Y, r, r, 0.0f, TAU, 40, 0.8f, alpha_f(rgb(0x36, 0x36, 0x3C), (g % 4 == 3 ? 0.9f : 0.5f) * alpha));
    }
    /* Light on the grooves: two soft wedges that stay put while the record turns. */
    for (int w = 0; w < 2; w++) {
        float a = -0.9f + (float)w * 3.1416f;
        ui_triangle_grad(VINYL_X + cosf(a) * label * 1.1f, VINYL_Y + sinf(a) * label * 1.1f, alpha_f(COL_WHITE, 0.0f),
                         VINYL_X + cosf(a - 0.35f) * VINYL_R, VINYL_Y + sinf(a - 0.35f) * VINYL_R,
                         alpha_f(COL_WHITE, (dark ? 0.16f : 0.22f) * alpha), VINYL_X + cosf(a + 0.35f) * VINYL_R,
                         VINYL_Y + sinf(a + 0.35f) * VINYL_R, alpha_f(COL_WHITE, (dark ? 0.16f : 0.22f) * alpha));
    }
    arc(VINYL_X, VINYL_Y, VINYL_R - 1.0f, VINYL_R - 1.0f, 0.0f, TAU, 48, 1.2f, alpha_f(rgb(0x50, 0x50, 0x58), alpha));
    ui_circle(VINYL_X, VINYL_Y, 3.5f, alpha_f(steel, alpha));
    ui_circle(VINYL_X - 1.0f, VINYL_Y - 1.0f, 1.5f, alpha_f(COL_WHITE, 0.8f * alpha));

    /* Motes of dust drifting in the light. */
    for (int i = 0; i < 18; i++) {
        const VisParticle *p = &app->particles[i];
        ui_circle(p->x - ui_eye() * (1.0f + 4.0f * p->size), p->y, 0.8f + p->size * 1.4f,
                  alpha_f(dark ? rgb(0xFF, 0xD8, 0xA0) : COL_WHITE, (0.1f + 0.3f * p->size) * alpha));
    }

    /*
     * The tone arm: from its pivot at the top right to the needle, which sits on
     * the outer groove at the start of the song and nears the label at the end.
     */
    const float pivot_x = 318.0f, pivot_y = 52.0f, arm = 186.0f;
    float groove = VINYL_R - 6.0f - (VINYL_R - label * 1.6f) * progress_fraction(app);
    float dx = VINYL_X - pivot_x, dy = VINYL_Y - pivot_y, d = sqrtf(dx * dx + dy * dy);
    float along = (arm * arm - groove * groove + d * d) / (2.0f * d);
    float across = sqrtf(fmaxf(arm * arm - along * along, 0.0f));
    /* Of the two places the arm can reach that groove, the one on the right of the record. */
    float nx = pivot_x + (dx * along - dy * across) / d, ny = pivot_y + (dy * along + dx * across) / d;
    float ox = pivot_x + (dx * along + dy * across) / d, oy = pivot_y + (dy * along - dx * across) / d;
    if (ox > nx) {
        nx = ox;
        ny = oy;
    }
    float ax = (nx - pivot_x) / arm, ay = (ny - pivot_y) / arm;
    uint32_t arm_col = dark ? rgb(0xB0, 0xB4, 0xBC) : rgb(0xE8, 0xEA, 0xEE);
    ui_line(pivot_x + 3.0f, pivot_y + 5.0f, nx + 3.0f, ny + 5.0f, 5.0f, alpha_f(rgb(0, 0, 0), 0.3f * alpha));
    ui_depth(-2.5f); /* the arm is over the record, its shadow on it */
    ui_circle(pivot_x, pivot_y, 20.0f, alpha_f(dark ? rgb(0x3A, 0x3C, 0x42) : rgb(0x9A, 0x9E, 0xA8), alpha));
    ui_circle(pivot_x, pivot_y, 13.0f, alpha_f(steel, alpha));
    ui_line(pivot_x - ax * 26.0f, pivot_y - ay * 26.0f, pivot_x, pivot_y, 9.0f, alpha_f(rgb(0x40, 0x42, 0x48), alpha));
    ui_line(pivot_x, pivot_y, nx - ax * 14.0f, ny - ay * 14.0f, 3.5f, alpha_f(arm_col, alpha));
    ui_line(pivot_x, pivot_y, nx - ax * 14.0f, ny - ay * 14.0f, 1.0f, alpha_f(COL_WHITE, 0.8f * alpha));
    /* The headshell, square to the arm. */
    float hx = -ay * 6.0f, hy = ax * 6.0f;
    quad(nx - ax * 18.0f - hx, ny - ay * 18.0f - hy, nx - ax * 18.0f + hx, ny - ay * 18.0f + hy, nx + hx * 0.7f,
         ny + hy * 0.7f, nx - hx * 0.7f, ny - hy * 0.7f, alpha_f(rgb(0x2A, 0x2C, 0x30), alpha));
    ui_circle(pivot_x, pivot_y, 4.0f, alpha_f(rgb(0x30, 0x32, 0x38), alpha));
    ui_pop();

    /* The song, at the right; 33 1/3 lit while it turns. */
    const PlayerTrack *track = player_current(&app->player);
    uint32_t ink = dark ? rgb(0xF6, 0xE6, 0xD0) : rgb(0x3A, 0x22, 0x10);
    const float tx = 252.0f, tw = 140.0f;
    float y = 104.0f;
    if (track) {
        TextFit title = fit_text(track->title, 0.62f, 0.44f, tw, 2);
        draw_fit(track->title, &title, tx, y, tw, UI_ALIGN_LEFT, alpha_f(ink, alpha));
        y += title.height;
        y = fitted(artist_of(track), tx, y, 0.48f, 0.38f, tw, 1, UI_ALIGN_LEFT, alpha_f(ink, 0.8f * alpha));
    }
    draw_vis_lyric(app, tx, y + 6.0f, tw, 206.0f - y, false, 0.46f, 0.36f, alpha, ink);
    bool turning = app->player.status == PLAYBACK_PLAYING;
    for (int k = 0; k < 2; k++) {
        float bx = tx + (float)k * 50.0f;
        bool on = k == 0;
        ui_round_rect(bx, 214.0f, 44.0f, 18.0f, 4.0f, alpha_f(dark ? rgb(0x1E, 0x1E, 0x22) : rgb(0xEC, 0xE4, 0xD8), alpha));
        ui_text_vcenter(k ? "45" : "33", bx + 22.0f, 214.0f, 18.0f, TEXT_TINY,
                        alpha_f(on && turning ? rgb(0xFF, 0x8A, 0x30) : (dark ? rgb(0x90, 0x88, 0x80) : rgb(0x80, 0x70, 0x60)),
                                alpha),
                        UI_ALIGN_CENTER, 0.0f);
    }
    ui_circle(tx + 112.0f, 223.0f, 5.0f, alpha_f(turning ? rgb(0xFF, 0x50, 0x30) : rgb(0x50, 0x20, 0x18), alpha));
    if (turning)
        glow(tx + 112.0f, 223.0f, 12.0f, 12.0f, rgb(0xFF, 0x50, 0x30), 0.5f * alpha);
}

/* ==== Lyric Video ========================================================================= */

#define SLIDE_MS 8000u
#define MOVIE_LINES 4

/*
 * Splits s into at most MOVIE_LINES rows no wider than max_w at this scale, between words.
 * Returns the number of rows, or 0 when it doesn't fit (too many rows, or a word too wide).
 */
static int movie_wrap(const char *s, float scale, float max_w, char rows[MOVIE_LINES][160])
{
    int count = 0;
    const char *p = s;
    while (*p) {
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        if (count == MOVIE_LINES)
            return 0;
        char *row = rows[count];
        size_t n = 0;
        row[0] = '\0';
        while (*p) {
            const char *end = p;
            while (*end && *end != ' ')
                end++;
            size_t word = (size_t)(end - p);
            char trial[160];
            if (n + word + 2 >= sizeof trial)
                break;
            memcpy(trial, row, n);
            size_t m = n;
            if (m > 0)
                trial[m++] = ' ';
            memcpy(trial + m, p, word);
            trial[m + word] = '\0';
            if (ui_text_width(trial, scale) > max_w) {
                if (n == 0)
                    return 0; /* a single word wider than the screen at this size */
                break;
            }
            memcpy(row, trial, m + word + 1);
            n = m + word;
            p = end;
            while (*p == ' ')
                p++;
        }
        if (n == 0)
            return 0;
        count++;
    }
    return count;
}

/* The biggest size (up to max_scale) at which s fits in max_w by max_h; its rows in rows. */
static float movie_fit(const char *s, float max_scale, float max_w, float max_h, char rows[MOVIE_LINES][160],
                       int *count)
{
    float scale = max_scale;
    for (;;) {
        int n = movie_wrap(s, scale, max_w, rows);
        if (n > 0 && ui_line_height(scale) * 0.92f * (float)n <= max_h) {
            *count = n;
            return scale;
        }
        if (scale <= 0.42f) {
            /* Even the smallest size doesn't fit: let the text be cut short on one row. */
            size_t n = strlen(s) < 159 ? strlen(s) : 159;
            while (n > 0 && ((unsigned char)s[n] & 0xC0u) == 0x80u)
                n--; /* not in the middle of a character */
            memcpy(rows[0], s, n);
            rows[0][n] = '\0';
            *count = 1;
            return scale;
        }
        scale *= 0.93f;
    }
}

/* How much of the slideshow shows: all of it without timed lyrics, none while a line is sung, fading in breaks. */
static float movie_cover_amount(const App *app, bool singing)
{
    if (!has_synced_lyrics(app))
        return 1.0f;
    if (singing)
        return 0.0f;
    const Lyrics *l = &app->lyrics;
    int t = (int)app_lyrics_time(app);
    int line = lyrics_line_at(l, t);
    float since = line < 0 ? 1e6f : (float)(t - (int)(l->lines[line].end + 500u));
    int next = line < 0 ? 0 : line + 1;
    float until = next < l->line_count ? (float)((int)l->lines[next].begin - t) : 1e6f;
    return clampf01(since / 500.0f) * clampf01((until - 150.0f) / 500.0f);
}

/* Huge, faint copies of the words sliding across behind everything, wrapping round. */
static void movie_ghost(const char *s, float y, float scale, float speed, float t, uint32_t color)
{
    float w = ui_text_width(s, scale);
    if (w <= 0.0f)
        return;
    float span = w + 80.0f;
    float x = fmodf(t * speed, span);
    if (x > 0.0f)
        x -= span;
    for (; x < TOP_W; x += span)
        ui_text(s, x, y, scale, color, UI_ALIGN_LEFT, 0.0f);
}

/*
 * After the lyric videos people made at home in the late 2000s: a plain
 * background in the cover's colour, the lyric line huge and centred in outlined
 * letters that change colour every line and pop in (with an echo), and giant
 * faint copies of the words sliding behind. When nothing is sung (no timed
 * lyrics, or a break between lines) the cover comes in as a slideshow: a slow
 * zoom and pan, and a different cheesy transition each time (a fade, a spin, a
 * slide, a flash). Without timed lyrics, a title card goes with it. Deep in the
 * dark theme, pale in the light one.
 */
static void draw_movie(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    float t = (float)app->frame / 60.0f;
    uint32_t c0 = app_vis_color(app, 0), c1 = app_vis_color(app, 1);
    uint32_t back = dark ? theme_mix(c0, VIS_BLACK, 0.55f) : theme_mix(c0, COL_WHITE, 0.4f);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, theme_mix(back, dark ? VIS_BLACK : COL_WHITE, 0.12f),
                  theme_mix(back, VIS_BLACK, dark ? 0.25f : 0.08f));

    const PlayerTrack *track = player_current(&app->player);
    char text[400];
    uint32_t begin = 0;
    int line = 0;
    bool singing = has_synced_lyrics(app) && current_lyric_line(app, text, sizeof text, &begin, &line);
    bool title_card = !has_synced_lyrics(app) && track;

    /* The ghosts: the line being sung, or the title. */
    const char *ghost = singing ? text : (track ? track->title : "");
    uint32_t ghost_ink = alpha_f(dark ? COL_WHITE : VIS_BLACK, (dark ? 0.09f : 0.06f) * alpha);
    /* (Their place is given for each eye here: moved as a whole they would leave the edge bare.) */
    movie_ghost(ghost, 6.0f, 2.6f, -22.0f, t - ui_eye() * 6.0f / 22.0f, ghost_ink);
    movie_ghost(ghost, 128.0f, 3.2f, 14.0f, t + 7.0f + ui_eye() * 5.0f / 14.0f, ghost_ink);

    /* The picture: where it sits changes from slide to slide; it zooms and pans slowly. */
    float shown = movie_cover_amount(app, singing);
    if (shown > 0.0f) {
        uint32_t pos = app_position_ms(app);
        unsigned slide = pos / SLIDE_MS;
        float local = (float)(pos % SLIDE_MS) / (float)SLIDE_MS;
        static const float k_spots[4][2] = { { 200, 92 }, { 132, 96 }, { 268, 96 }, { 200, 96 } };
        const float *spot = k_spots[slide % 4];
        float in = clampf01(local / 0.12f); /* the transition takes the first part of the slide */
        float ease = 1.0f - (1.0f - in) * (1.0f - in);
        float size = (title_card ? 116.0f : 150.0f) * (1.0f + 0.12f * local) * (0.85f + 0.15f * shown);
        float x = spot[0] + 10.0f * (local - 0.5f) * (slide % 2 ? 1.0f : -1.0f);
        float y = spot[1] + (title_card ? 6.0f : 26.0f);
        float angle = 0.0f, a = alpha * shown;
        switch (slide % 4) {
        case 0: a *= ease; break;                                                  /* fade */
        case 1: angle = (1.0f - ease) * -TAU; size *= 0.2f + 0.8f * ease; break;   /* spin in */
        case 2: x += (1.0f - ease) * 300.0f; break;                                /* slide in from the right */
        default: break;                                                            /* flash (below) */
        }
        ui_depth(1.5f);
        glow(x + 4.0f, y + 6.0f, size * 0.7f, size * 0.7f, rgb(0, 0, 0), (dark ? 0.6f : 0.3f) * a);
        if (app->cover_shown) {
            ui_cover_draw_rotated(x, y, size, angle, alpha_f(COL_WHITE, a), 0.0f);
        } else {
            ui_round_rect_vgrad(x - size * 0.5f, y - size * 0.5f, size, size, 6.0f, alpha_f(c0, a), alpha_f(c1, a));
            ui_icon_note(x, y, size * 0.4f, alpha_f(COL_WHITE, 0.7f * a));
        }
        /* A frame round the picture: the "border" effect. */
        round_outline(x - size * 0.5f - 3.0f, y - size * 0.5f - 3.0f, size + 6.0f, size + 6.0f, 2.0f, 3.0f,
                      alpha_f(dark ? COL_WHITE : rgb(0x20, 0x20, 0x20), 0.85f * a));
        ui_pop();
        if (slide % 4 == 3 && in < 1.0f)
            ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, alpha_f(COL_WHITE, (1.0f - in) * shown * alpha));
    }

    for (int i = 48; i < VIS_PARTICLES; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->life > 0.0f)
            ui_sparkle(p->x, p->y, 4.0f + 7.0f * p->life,
                       alpha_f(dark ? rgb(0xFF, 0xF4, 0x90) : rgb(0xFF, 0xFF, 0xFF), p->life * alpha));
    }

    /* Each line in the next colour, as the videos did. */
    static const uint32_t k_fills[5] = { UI_RGBA(0xFF, 0xF0, 0x40, 0xFF), UI_RGBA(0xFF, 0xFF, 0xFF, 0xFF),
                                         UI_RGBA(0x40, 0xF0, 0xFF, 0xFF), UI_RGBA(0xF0, 0x80, 0xFF, 0xFF),
                                         UI_RGBA(0x80, 0xFF, 0x60, 0xFF) };
    static const uint32_t k_fills_light[5] = { UI_RGBA(0x70, 0x30, 0xD0, 0xFF), UI_RGBA(0xE0, 0x30, 0x60, 0xFF),
                                               UI_RGBA(0x10, 0x90, 0x40, 0xFF), UI_RGBA(0xC0, 0x20, 0x90, 0xFF),
                                               UI_RGBA(0x00, 0x70, 0xD0, 0xFF) };
    uint32_t edge = dark ? rgb(0, 0, 0) : COL_WHITE;
    static char rows[MOVIE_LINES][160];
    if (singing) {
        /* The line as big as it will go, centred in the screen below the status bar. */
        const float area_y = 24.0f, area_h = 210.0f, max_w = 384.0f;
        uint32_t now = app_lyrics_time(app);
        float pop = clampf01((float)(now - begin) / 220.0f);
        int count = 0;
        float scale = movie_fit(text, 1.6f, max_w, area_h, rows, &count);
        float row_h = ui_line_height(scale) * 0.92f;
        uint32_t fill = dark ? k_fills[line % 5] : k_fills_light[line % 5];
        float grow = 1.0f + 0.18f * (1.0f - pop) * (1.0f - pop);
        float echo = clampf01((float)(now - begin) / 480.0f);
        for (int r = 0; r < count; r++) {
            float cy = area_y + area_h * 0.5f + ((float)r - (float)(count - 1) * 0.5f) * row_h;
            float s = scale * grow;
            ui_depth(-3.0f);
            /* The echo: a copy that swells and fades as the line comes in. */
            if (echo < 1.0f) {
                float es = scale * (1.0f + 0.35f * echo);
                ui_text(rows[r], 200.0f, cy - ui_line_height(es) * 0.5f, es,
                        alpha_f(fill, 0.35f * (1.0f - echo) * alpha), UI_ALIGN_CENTER, 0.0f);
            }
            outlined(rows[r], 200.0f, cy - ui_line_height(s) * 0.5f, s, alpha_f(fill, pop * alpha),
                     alpha_f(edge, pop * alpha), UI_ALIGN_CENTER, 396.0f, 1, 1.4f + scale);
            ui_pop();
        }
    } else if (title_card) {
        /* The title card. */
        char card[PLAYER_TITLE_MAX + 8];
        snprintf(card, sizeof card, "~ %s ~", track->title);
        TextFit f = fit_text(card, 0.9f, 0.5f, 380.0f, 2);
        uint32_t fill = dark ? rgb(0xFF, 0xF0, 0x40) : rgb(0x20, 0x50, 0xE0);
        float ty = 172.0f - (f.lines > 1 ? f.height * 0.3f : 0.0f);
        outlined(card, 200.0f, ty, f.scale, alpha_f(fill, alpha), alpha_f(edge, alpha), UI_ALIGN_CENTER, 380.0f, f.lines,
                 1.8f);
        char by[200];
        snprintf(by, sizeof by, "by %s", artist_of(track));
        TextFit bf = fit_text(by, 0.56f, 0.4f, 360.0f, 1);
        outlined(by, 200.0f, ty + f.height + 2.0f, bf.scale, alpha_f(dark ? COL_WHITE : rgb(0xC0, 0x20, 0x80), alpha),
                 alpha_f(edge, alpha), UI_ALIGN_CENTER, 360.0f, 1, 1.4f);
    }
}

/* ==== Retro Media Player ================================================================== */

/* A round, glossy button with a shadow. */
static void glossy_button(float cx, float cy, float r, uint32_t top, uint32_t bottom, float alpha)
{
    ui_circle(cx, cy + 1.5f, r + 1.0f, alpha_f(rgb(0, 0, 0), 0.3f * alpha));
    ui_circle(cx, cy, r + 1.0f, alpha_f(theme_mix(bottom, VIS_BLACK, 0.4f), alpha));
    ui_circle(cx, cy, r, alpha_f(bottom, alpha));
    ui_circle(cx, cy - r * 0.12f, r * 0.82f, alpha_f(theme_mix(top, bottom, 0.3f), alpha));
    ui_ellipse(cx - r * 0.6f, cy - r * 0.9f, r * 1.2f, r * 0.8f, alpha_f(COL_WHITE, 0.5f * alpha));
}

/*
 * After the desktop media players of the early 2000s: a rounded blue window
 * with a task pane down the left, the music as bars and a wave in the big black
 * pane, the song's details over it, and a silver control bar with a big round
 * play button and a seek bar. Glossy blue and silver in the light theme; the
 * smoked black skin with blue glow in the dark one.
 */
static void draw_media(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    const Spectrum *sp = &app->spectrum;
    uint32_t frame_top = dark ? rgb(0x2C, 0x30, 0x3A) : rgb(0x2A, 0x6A, 0xE0);
    uint32_t frame_low = dark ? rgb(0x0E, 0x10, 0x14) : rgb(0x0C, 0x40, 0xB0);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, 30.0f, frame_top, frame_low);
    ui_rect_vgrad(0.0f, 30.0f, TOP_W, 156.0f, dark ? rgb(0x16, 0x18, 0x1E) : rgb(0x7C, 0xA6, 0xE8),
                  dark ? rgb(0x0A, 0x0B, 0x0E) : rgb(0x4A, 0x7C, 0xD4));
    ui_rect(0.0f, 28.0f, TOP_W, 1.0f, alpha_f(COL_WHITE, (dark ? 0.15f : 0.5f) * alpha));

    /* The task pane: tabs, the first lit. */
    static const char *const k_tabs[5] = { "Now Playing", "Library", "Radio", "Burn", "Skins" };
    for (int i = 0; i < 5; i++) {
        float ty = 36.0f + (float)i * 29.0f;
        bool lit = i == 0;
        if (lit) {
            ui_round_rect_vgrad(6.0f, ty, 86.0f, 24.0f, 5.0f, alpha_f(dark ? rgb(0x3C, 0x8C, 0xFF) : rgb(0xFF, 0xFF, 0xFF), alpha),
                                alpha_f(dark ? rgb(0x10, 0x40, 0xA0) : rgb(0xC8, 0xDC, 0xF8), alpha));
        } else {
            ui_round_rect(6.0f, ty, 86.0f, 24.0f, 5.0f, alpha_f(COL_WHITE, (dark ? 0.05f : 0.18f) * alpha));
        }
        ui_text_vcenter(k_tabs[i], 49.0f, ty, 24.0f, TEXT_TINY,
                        alpha_f(lit ? (dark ? COL_WHITE : rgb(0x0A, 0x2A, 0x70)) : rgb(0xFF, 0xFF, 0xFF),
                                (lit ? 1.0f : 0.85f) * alpha),
                        UI_ALIGN_CENTER, 82.0f);
    }

    /* The picture pane. */
    const float vx = 98.0f, vy = 34.0f, vw = 296.0f, vh = 148.0f;
    ui_round_rect(vx - 1.0f, vy - 1.0f, vw + 2.0f, vh + 2.0f, 4.0f, alpha_f(dark ? rgb(0x40, 0x48, 0x58) : rgb(0x20, 0x40, 0x90), alpha));
    ui_rect_vgrad(vx, vy, vw, vh, alpha_f(rgb(0, 0, 0), alpha), alpha_f(dark ? rgb(0x04, 0x08, 0x18) : rgb(0x02, 0x0A, 0x24), alpha));
    const float base = vy + vh - 26.0f;
    float bw = (vw - 16.0f) / (float)VIS_BARS;
    for (int b = 0; b < VIS_BARS; b++) {
        float v = app->vis_bars[b];
        float h = 2.0f + v * v * 90.0f;
        float bx = vx + 8.0f + (float)b * bw;
        ui_rect_vgrad(bx + 1.0f, base - h, bw - 2.0f, h, alpha_f(rgb(0x9C, 0xF0, 0xFF), alpha), alpha_f(rgb(0x10, 0x50, 0xE0), alpha));
        ui_rect_vgrad(bx + 1.0f, base + 1.0f, bw - 2.0f, h * 0.35f, alpha_f(rgb(0x10, 0x50, 0xE0), 0.35f * alpha),
                      alpha_f(rgb(0x10, 0x50, 0xE0), 0.0f));
    }
    /* The wave, drawn over the bars. */
    float px = vx + 6.0f, py = vy + 64.0f;
    for (int k = 1; k < 64; k++) {
        float x = vx + 6.0f + (vw - 12.0f) * (float)k / 63.0f;
        float y = vy + 64.0f + sp->wave[k] * 26.0f;
        ui_line(px, py, x, y, 1.4f, alpha_f(rgb(0x60, 0xFF, 0xC0), 0.7f * alpha));
        px = x;
        py = y;
    }
    const PlayerTrack *track = player_current(&app->player);
    if (track) {
        float y = fitted(track->title, vx + 8.0f, vy + 4.0f, 0.5f, 0.4f, vw - 16.0f, 1, UI_ALIGN_LEFT, alpha_f(COL_WHITE, alpha));
        fitted(artist_of(track), vx + 8.0f, y, 0.42f, 0.36f, vw - 16.0f, 1, UI_ALIGN_LEFT,
               alpha_f(rgb(0xA0, 0xC0, 0xE8), alpha));
    }
    draw_vis_lyric(app, vx + vw * 0.5f, vy + vh - 24.0f, vw - 16.0f, 22.0f, true, 0.44f, 0.36f, alpha, COL_WHITE);

    /* The control bar: seek bar, buttons, time. */
    ui_rect_vgrad(0.0f, 186.0f, TOP_W, SCREEN_H - 186.0f, dark ? rgb(0x30, 0x34, 0x3C) : rgb(0xF4, 0xF6, 0xFA),
                  dark ? rgb(0x08, 0x09, 0x0C) : rgb(0xB6, 0xC4, 0xDA));
    ui_rect(0.0f, 186.0f, TOP_W, 1.0f, alpha_f(COL_WHITE, (dark ? 0.2f : 0.9f) * alpha));
    float fraction = progress_fraction(app);
    ui_round_rect(12.0f, 192.0f, 376.0f, 5.0f, 2.5f, alpha_f(dark ? rgb(0x02, 0x02, 0x04) : rgb(0x7A, 0x8A, 0xA4), alpha));
    ui_round_rect(12.0f, 192.0f, 4.0f + 372.0f * fraction, 5.0f, 2.5f, alpha_f(rgb(0x30, 0x9C, 0xFF), alpha));
    ui_circle(14.0f + 372.0f * fraction, 194.5f, 5.0f, alpha_f(dark ? rgb(0xC8, 0xD0, 0xDC) : COL_WHITE, alpha));
    uint32_t icon = dark ? COL_WHITE : rgb(0x1A, 0x30, 0x60);
    bool playing = app->player.status == PLAYBACK_PLAYING;
    glossy_button(200.0f, 218.0f, 17.0f, dark ? rgb(0x60, 0xB0, 0xFF) : rgb(0x90, 0xE0, 0x70),
                  dark ? rgb(0x10, 0x40, 0xA0) : rgb(0x20, 0x8A, 0x20), alpha);
    if (playing)
        ui_icon_pause(200.0f, 218.0f, 14.0f, alpha_f(COL_WHITE, alpha));
    else
        ui_icon_play(202.0f, 218.0f, 14.0f, alpha_f(COL_WHITE, alpha));
    uint32_t small_top = dark ? rgb(0x70, 0x78, 0x88) : COL_WHITE, small_low = dark ? rgb(0x20, 0x24, 0x2C) : rgb(0xA8, 0xB8, 0xD0);
    glossy_button(164.0f, 220.0f, 10.0f, small_top, small_low, alpha);
    ui_icon_prev(164.0f, 220.0f, 9.0f, alpha_f(icon, alpha));
    glossy_button(236.0f, 220.0f, 10.0f, small_top, small_low, alpha);
    ui_icon_next(236.0f, 220.0f, 9.0f, alpha_f(icon, alpha));
    glossy_button(134.0f, 220.0f, 9.0f, small_top, small_low, alpha);
    ui_rect(130.5f, 216.5f, 7.0f, 7.0f, alpha_f(icon, alpha)); /* stop */
    /* Volume, on the right. */
    for (int k = 0; k < 10; k++) {
        float h = 3.0f + (float)k * 1.2f;
        ui_rect(300.0f + (float)k * 7.0f, 226.0f - h, 5.0f, h,
                alpha_f(k < 7 ? rgb(0x30, 0x9C, 0xFF) : (dark ? rgb(0x40, 0x44, 0x4C) : rgb(0x90, 0xA0, 0xB8)), alpha));
    }
    char time[24];
    format_time(time, sizeof time, app_position_ms(app));
    ui_text_vcenter(time, 14.0f, 206.0f, 26.0f, TEXT_SMALL, alpha_f(icon, alpha), UI_ALIGN_LEFT, 0.0f);
    if (track)
        ui_text_vcenter(format_label(track->format), 70.0f, 206.0f, 26.0f, TEXT_TINY, alpha_f(icon, 0.6f * alpha),
                        UI_ALIGN_LEFT, 0.0f);
}

/* ==== 3DSamp ============================================================================== */

/* A raised, square-edged button in the style of the old desktop skins. */
static void bevel(float x, float y, float w, float h, uint32_t face, bool dark, float alpha)
{
    ui_rect(x, y, w, h, alpha_f(face, alpha));
    ui_rect(x, y, w, 1.0f, alpha_f(COL_WHITE, (dark ? 0.35f : 0.9f) * alpha));
    ui_rect(x, y, 1.0f, h, alpha_f(COL_WHITE, (dark ? 0.35f : 0.9f) * alpha));
    ui_rect(x, y + h - 1.0f, w, 1.0f, alpha_f(rgb(0, 0, 0), 0.55f * alpha));
    ui_rect(x + w - 1.0f, y, 1.0f, h, alpha_f(rgb(0, 0, 0), 0.55f * alpha));
}

/* A track as the old players listed it: "Artist - Title". */
static void amp_entry(char *out, size_t size, const PlayerTrack *t)
{
    if (t->artist[0])
        snprintf(out, size, "%s - %s", t->artist, t->title);
    else
        snprintf(out, size, "%s", t->title);
}

/*
 * 3DSamp: after the skinnable desktop players of the late 1990s. The main
 * window (a black display with the time in green digits, a spectrum analyser
 * with falling peaks, the song scrolling by, sliders, a seek bar and the
 * buttons), and the playlist under it with what's next. The classic charcoal
 * skin in the dark theme; a silver skin with a green LCD in the light one.
 */
static void draw_amp(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    float t = (float)app->frame / 60.0f;
    uint32_t body = dark ? rgb(0x2A, 0x2A, 0x3C) : rgb(0xC8, 0xCC, 0xD4);
    uint32_t body_low = dark ? rgb(0x1A, 0x1A, 0x28) : rgb(0xA6, 0xAC, 0xB8);
    uint32_t lcd = dark ? rgb(0x00, 0x00, 0x00) : rgb(0x9C, 0xB0, 0x80);
    uint32_t lit = dark ? rgb(0x00, 0xF0, 0x40) : rgb(0x1C, 0x2C, 0x14);
    uint32_t dim = dark ? rgb(0x00, 0x60, 0x20) : rgb(0x74, 0x88, 0x5C);
    uint32_t bg_top = dark ? rgb(0x10, 0x10, 0x18) : rgb(0xE6, 0xE8, 0xEC);
    uint32_t bg_low = dark ? rgb(0x06, 0x06, 0x0A) : rgb(0xCC, 0xD0, 0xD8);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, bg_top, bg_low);

    /* Main window. */
    const float wx = 14.0f, wy = 26.0f, ww = 372.0f, wh = 118.0f;
    ui_rect_vgrad(wx, wy, ww, wh, alpha_f(body, alpha), alpha_f(body_low, alpha));
    ui_rect(wx, wy, ww, 1.0f, alpha_f(COL_WHITE, (dark ? 0.25f : 0.8f) * alpha));

    /* The song scrolling by in its box (drawn first: the window around it hides what runs out). */
    const float mx = 164.0f, my = 42.0f, mw = 212.0f, mh = 16.0f;
    ui_rect(mx, my, mw, mh, alpha_f(lcd, alpha));
    /* The lyric line when the song has timed lyrics (scrolling once to show its end), else the song, round and round. */
    const PlayerTrack *track = player_current(&app->player);
    char line[440];
    uint32_t begin = 0;
    int index = 0;
    if (current_lyric_line(app, line, sizeof line, &begin, &index)) {
        float w = ui_text_width(line, TEXT_TINY);
        float over = w - (mw - 8.0f);
        float offset = over > 0.0f ? fminf(fmaxf((float)(app_lyrics_time(app) - begin) * 0.04f - 30.0f, 0.0f), over) : 0.0f;
        ui_text_vcenter(line, mx + 4.0f - offset, my, mh, TEXT_TINY, alpha_f(lit, alpha), UI_ALIGN_LEFT, 0.0f);
    } else if (track) {
        char entry[400], dur[16];
        amp_entry(entry, sizeof entry, track);
        format_time(dur, sizeof dur, app_duration_ms(app));
        snprintf(line, sizeof line, "%s (%s)  ***  ", entry, dur);
        float w = ui_text_width(line, TEXT_TINY);
        bool scroll = w > mw - 8.0f;
        float offset = scroll ? fmodf(t * 28.0f, w) : 0.0f;
        for (int copy = 0; copy < (scroll ? 2 : 1); copy++)
            ui_text_vcenter(line, mx + 4.0f - offset + (float)copy * w, my, mh, TEXT_TINY, alpha_f(lit, alpha),
                            UI_ALIGN_LEFT, 0.0f);
    }
    /* Hide what scrolled out of the box: the window body beside it, the background beyond the window. */
    ui_rect(wx, my, mx - wx, mh, alpha_f(body, alpha));
    ui_rect(mx + mw, my, wx + ww - mx - mw, mh, alpha_f(body, alpha));
    uint32_t back0 = theme_mix(bg_top, bg_low, my / SCREEN_H), back1 = theme_mix(bg_top, bg_low, (my + mh) / SCREEN_H);
    ui_rect_vgrad(0.0f, my, wx, mh, alpha_f(back0, alpha), alpha_f(back1, alpha));
    ui_rect_vgrad(wx + ww, my, TOP_W - wx - ww, mh, alpha_f(back0, alpha), alpha_f(back1, alpha));
    ui_rect(mx, my, mw, 1.0f, alpha_f(rgb(0, 0, 0), 0.5f * alpha));

    /* Title bar: ridged lines and the name. */
    uint32_t ridge = dark ? rgb(0xC8, 0xB4, 0x60) : rgb(0x70, 0x74, 0x80);
    for (int k = 0; k < 4; k++)
        ui_rect(wx + 6.0f, wy + 4.0f + (float)k * 2.0f, ww - 12.0f, 1.0f, alpha_f(ridge, 0.5f * alpha));
    ui_rect(150.0f, wy + 2.0f, 100.0f, 10.0f, alpha_f(body, alpha));
    ui_text_vcenter("3DSAMP", 200.0f, wy + 1.0f, 11.0f, 0.34f, alpha_f(dark ? rgb(0xE8, 0xD8, 0x90) : rgb(0x30, 0x34, 0x40), alpha),
                    UI_ALIGN_CENTER, 0.0f);

    /* The display: state, time, analyser. */
    const float dx = 24.0f, dy = 40.0f, dw = 132.0f, dh = 62.0f;
    ui_rect(dx, dy, dw, dh, alpha_f(lcd, alpha));
    ui_rect(dx, dy, dw, 1.0f, alpha_f(rgb(0, 0, 0), 0.6f * alpha));
    ui_rect(dx, dy + dh - 1.0f, dw, 1.0f, alpha_f(COL_WHITE, (dark ? 0.2f : 0.6f) * alpha));
    bool playing = app->player.status == PLAYBACK_PLAYING;
    if (playing)
        ui_icon_play(dx + 10.0f, dy + 11.0f, 8.0f, alpha_f(lit, alpha));
    else
        ui_icon_pause(dx + 10.0f, dy + 11.0f, 8.0f, alpha_f(lit, alpha));
    char time[16];
    format_time(time, sizeof time, app_position_ms(app));
    ui_text(time, dx + dw - 8.0f, dy + 1.0f, 0.75f, alpha_f(lit, alpha), UI_ALIGN_RIGHT, 0.0f);
    const int bars = 19;
    const float ax = dx + 6.0f, abase = dy + dh - 4.0f, ah = 30.0f;
    float abw = (dw - 12.0f) / (float)bars;
    for (int b = 0; b < bars; b++) {
        int src = b * VIS_BARS / bars;
        float v = app->vis_bars[src];
        float h = v * v * ah;
        float bx = ax + (float)b * abw;
        /* Green at the bottom, yellow, then red at the top: drawn as three bands of the bar. */
        float g = fminf(h, ah * 0.5f), yl = fminf(fmaxf(h - ah * 0.5f, 0.0f), ah * 0.3f), r = fmaxf(h - ah * 0.8f, 0.0f);
        if (dark) {
            ui_rect(bx, abase - g, abw - 1.0f, g, alpha_f(rgb(0x18, 0xD0, 0x30), alpha));
            ui_rect(bx, abase - g - yl, abw - 1.0f, yl, alpha_f(rgb(0xE8, 0xD8, 0x20), alpha));
            ui_rect(bx, abase - g - yl - r, abw - 1.0f, r, alpha_f(rgb(0xF0, 0x30, 0x20), alpha));
        } else {
            ui_rect(bx, abase - h, abw - 1.0f, h, alpha_f(lit, 0.85f * alpha));
        }
        float peak = app->particles[src].life;
        ui_rect(bx, abase - peak * peak * ah - 1.5f, abw - 1.0f, 1.5f, alpha_f(dark ? rgb(0xC0, 0xC0, 0xC0) : lit, alpha));
    }

    /* Format and channels, then volume and balance sliders. */
    float fx = mx;
    const char *label = track ? format_label(track->format) : "";
    ui_rect(fx, 62.0f, 34.0f, 12.0f, alpha_f(lcd, alpha));
    ui_text_vcenter(label, fx + 17.0f, 62.0f, 12.0f, 0.32f, alpha_f(lit, alpha), UI_ALIGN_CENTER, 0.0f);
    char total[24], length[16];
    format_time(length, sizeof length, app_duration_ms(app));
    snprintf(total, sizeof total, "of %s", length);
    ui_text_vcenter(total, fx + 40.0f, 62.0f, 12.0f, 0.32f, alpha_f(dark ? rgb(0xB0, 0xB0, 0xC8) : rgb(0x40, 0x44, 0x50), alpha),
                    UI_ALIGN_LEFT, 0.0f);
    ui_text_vcenter("stereo", mx + mw - 4.0f, 62.0f, 12.0f, 0.32f, alpha_f(lit, alpha), UI_ALIGN_RIGHT, 0.0f);
    ui_text_vcenter("mono", mx + mw - 44.0f, 62.0f, 12.0f, 0.32f, alpha_f(dim, alpha), UI_ALIGN_RIGHT, 0.0f);
    for (int s = 0; s < 2; s++) {
        float sx = mx + (s ? 120.0f : 0.0f), sw = s ? 92.0f : 112.0f, knob = s ? 0.5f : 0.75f;
        ui_rect(sx, 82.0f, sw, 5.0f, alpha_f(dark ? rgb(0x10, 0x10, 0x18) : rgb(0x8A, 0x90, 0x9C), alpha));
        ui_rect(sx, 82.0f, sw * knob, 5.0f, alpha_f(s ? dim : rgb(0x30, 0xB0, 0x30), alpha));
        bevel(sx + sw * knob - 6.0f, 79.0f, 12.0f, 11.0f, dark ? rgb(0x9A, 0x9A, 0xA8) : rgb(0xE4, 0xE6, 0xEA), dark, alpha);
    }

    /* Seek bar. */
    float fraction = progress_fraction(app);
    ui_rect(24.0f, 106.0f, 352.0f, 8.0f, alpha_f(dark ? rgb(0x10, 0x10, 0x18) : rgb(0x8A, 0x90, 0x9C), alpha));
    bevel(24.0f + 328.0f * fraction, 105.0f, 24.0f, 10.0f, dark ? rgb(0xB8, 0xA8, 0x60) : rgb(0xE4, 0xE6, 0xEA), dark, alpha);

    /* Buttons: back, play, pause, stop, next, eject; then shuffle and repeat, lit when on. */
    uint32_t face = dark ? rgb(0x4A, 0x4A, 0x5E) : rgb(0xDA, 0xDC, 0xE2);
    uint32_t glyph = dark ? rgb(0xD8, 0xD8, 0xE8) : rgb(0x30, 0x34, 0x40);
    for (int k = 0; k < 6; k++) {
        float bx = 24.0f + (float)k * 26.0f, by = 120.0f;
        bevel(bx, by, 24.0f, 18.0f, face, dark, alpha);
        float cx = bx + 12.0f, cy = by + 9.0f;
        switch (k) {
        case 0: ui_icon_prev(cx, cy, 9.0f, alpha_f(glyph, alpha)); break;
        case 1: ui_icon_play(cx + 1.0f, cy, 9.0f, alpha_f(playing ? rgb(0x30, 0xD0, 0x40) : glyph, alpha)); break;
        case 2: ui_icon_pause(cx, cy, 9.0f, alpha_f(!playing ? rgb(0xE0, 0xC0, 0x30) : glyph, alpha)); break;
        case 3: ui_rect(cx - 4.0f, cy - 4.0f, 8.0f, 8.0f, alpha_f(glyph, alpha)); break;
        case 4: ui_icon_next(cx, cy, 9.0f, alpha_f(glyph, alpha)); break;
        default:
            ui_triangle(cx - 5.0f, cy + 1.0f, cx + 5.0f, cy + 1.0f, cx, cy - 5.0f, alpha_f(glyph, alpha));
            ui_rect(cx - 5.0f, cy + 3.0f, 10.0f, 2.0f, alpha_f(glyph, alpha));
            break;
        }
    }
    static const char *const k_toggles[2] = { "SHUFFLE", "REPEAT" };
    bool toggled[2] = { app->settings.shuffle, app->settings.repeat != 0 };
    for (int k = 0; k < 2; k++) {
        float bx = 200.0f + (float)k * 62.0f;
        bevel(bx, 122.0f, 58.0f, 14.0f, face, dark, alpha);
        ui_rect(bx + 4.0f, 127.0f, 4.0f, 4.0f, alpha_f(toggled[k] ? rgb(0x30, 0xF0, 0x40) : rgb(0x30, 0x40, 0x30), alpha));
        ui_text_vcenter(k_toggles[k], bx + 33.0f, 122.0f, 14.0f, 0.3f, alpha_f(glyph, alpha), UI_ALIGN_CENTER, 0.0f);
    }

    /* The playlist window: now playing, then what's next. */
    const float px = 14.0f, py = 150.0f, pw = 372.0f, ph = 84.0f;
    ui_rect_vgrad(px, py, pw, ph, alpha_f(body, alpha), alpha_f(body_low, alpha));
    for (int k = 0; k < 3; k++)
        ui_rect(px + 6.0f, py + 3.0f + (float)k * 2.0f, pw - 12.0f, 1.0f, alpha_f(ridge, 0.5f * alpha));
    ui_rect(px + 6.0f, py + 12.0f, pw - 12.0f, ph - 18.0f, alpha_f(lcd, alpha));
    char entry[400], row[420];
    for (int k = 0; k < 4; k++) {
        const PlayerTrack *t2 = k == 0 ? track : player_upcoming(&app->player, k - 1);
        if (!t2)
            break;
        float ry = py + 14.0f + (float)k * 16.0f;
        if (k == 0)
            ui_rect(px + 7.0f, ry, pw - 14.0f, 15.0f, alpha_f(dark ? rgb(0x00, 0x00, 0xC0) : rgb(0x5C, 0x70, 0x48), alpha));
        amp_entry(entry, sizeof entry, t2);
        snprintf(row, sizeof row, "%d. %s", k + 1, entry);
        ui_text_vcenter(row, px + 12.0f, ry, 15.0f, TEXT_TINY,
                        alpha_f(k == 0 ? (dark ? COL_WHITE : rgb(0xE8, 0xF0, 0xD8)) : lit, alpha), UI_ALIGN_LEFT, pw - 24.0f);
    }
}

/* ==== Galaxy ============================================================================== */

#define HOLE_X 200.0f
#define HOLE_Y 104.0f
#define HOLE_UNIT 90.0f   /* pixels to one unit of the black hole sprite (drawn 4 x 2 units) */
#define HOLE_FLAT 0.1f    /* how flat its disc looks (as in the sprite) */

/* A star's colour from its temperature: blue-white, white, yellow-white or orange. */
static uint32_t star_colour(float k)
{
    if (k < 0.25f)
        return rgb(0xB8, 0xCC, 0xFF);
    if (k < 0.6f)
        return rgb(0xF4, 0xF6, 0xFF);
    if (k < 0.85f)
        return rgb(0xFF, 0xF0, 0xD0);
    return rgb(0xFF, 0xC8, 0x90);
}

/*
 * Galaxy: a black hole as simulations picture it, seen from just above its
 * disc of glowing gas in blues and purples: the gas crosses in front of the black shadow and, bent
 * by gravity, rises over it; the side turning toward us is brighter. Hot spots
 * go round in the disc (the inner ones faster) and drift in. Behind, the band
 * of the Milky Way with dark dust lanes, and stars of different colours. The
 * glow round the hole breathes with the bass. Deep space in the dark theme; a
 * pale dawn sky in the light one (the hole stays dark).
 */
static void draw_galaxy(const App *app, float alpha)
{
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    if (dark)
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0x03, 0x03, 0x14), rgb(0x12, 0x07, 0x2C));
    else
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, rgb(0xE4, 0xE6, 0xFF), rgb(0xCC, 0xBE, 0xF4));

    /* Nebulae: big soft clouds of blue, purple and a little pink, slowly turning. */
    static const uint32_t k_neb[3] = { UI_RGBA(0x3C, 0x6A, 0xFF, 0xFF), UI_RGBA(0x9C, 0x50, 0xF0, 0xFF),
                                       UI_RGBA(0xE0, 0x70, 0xD0, 0xFF) };
    for (int k = 0; k < 3; k++) {
        float nx = 200.0f + 140.0f * cosf(t * 0.02f + (float)k * 2.1f), ny = 120.0f + 60.0f * sinf(t * 0.025f + (float)k * 2.1f);
        ui_smoke_draw(nx + ui_eye() * 6.0f, ny, 320.0f, 210.0f, t * 0.01f + (float)k, alpha_f(k_neb[k], (dark ? 0.2f : 0.28f) * alpha));
    }

    /* The Milky Way: a band of soft light across the sky, with darker lanes of dust along it. */
    for (int k = 0; k < 7; k++) {
        float f = (float)k / 6.0f;
        float bx = -30.0f + f * 460.0f, by = 214.0f - f * 190.0f;
        uint32_t c = k % 2 ? rgb(0xB8, 0xB0, 0xFF) : rgb(0xA8, 0xD0, 0xFF);
        ui_smoke_draw(bx, by, 190.0f, 110.0f, -0.39f + t * 0.004f + (float)k, alpha_f(dark ? c : COL_WHITE,
                                                                                   (dark ? 0.16f : 0.5f) * alpha));
    }
    for (int k = 0; k < 5; k++) {
        float f = ((float)k + 0.5f) / 5.0f;
        ui_smoke_draw(-30.0f + f * 460.0f, 220.0f - f * 190.0f, 150.0f, 34.0f, -0.39f + (float)k * 0.2f,
                      alpha_f(dark ? rgb(0x03, 0x02, 0x10) : rgb(0xA4, 0x94, 0xD8), (dark ? 0.5f : 0.25f) * alpha));
    }
    /* Stars: most tiny points, some with a halo, a few bright with rays; a slow, faint twinkle. */
    for (int i = 0; i < 56; i++) {
        const VisParticle *p = &app->particles[i];
        float tw = 0.75f + 0.25f * sinf(p->phase * 1.3f);
        float k = (float)((i * 37) % 100) / 100.0f;
        uint32_t c = dark ? star_colour(k) : rgb(0x5A, 0x46, 0xB0);
        float s = p->size;
        ui_depth(6.0f - 4.0f * s); /* the bright ones are nearer */
        if (s > 0.8f)
            ui_sprite(UI_SPRITE_GLOW, p->x, p->y, 10.0f * s, 10.0f * s, 0.0f, alpha_f(c, 0.35f * tw * alpha), 1.0f);
        ui_circle(p->x, p->y, 0.45f + s * s * 0.9f, alpha_f(c, (0.35f + 0.65f * s) * tw * alpha));
        if (s > 0.94f && dark)
            ui_sprite(UI_SPRITE_FLARE, p->x, p->y, 16.0f, 16.0f, 0.0f, alpha_f(c, 0.7f * tw * alpha), 1.0f);
        ui_pop();
    }
    for (int i = 56; i < 64; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->life > 0.0f)
            ui_sprite(UI_SPRITE_FLARE, p->x, p->y, 8.0f + 12.0f * p->life, 8.0f + 12.0f * p->life, 0.0f,
                      alpha_f(dark ? COL_WHITE : rgb(0x70, 0x60, 0xD0), p->life * alpha), 1.0f);
    }

    /* The glow of the gas lighting space round it, breathing with the bass. */
    float pulse = app->vis_bass;
    ui_sprite(UI_SPRITE_GLOW, HOLE_X, HOLE_Y, 420.0f + pulse * 40.0f, 150.0f + pulse * 20.0f, 0.0f,
              alpha_f(rgb(0x8C, 0x5C, 0xFF), (dark ? 0.3f + 0.25f * pulse : 0.35f + 0.2f * pulse) * alpha), 1.0f);

    /* Hot spots on the far side of the disc go behind the hole; the near ones pass in front of it. */
    const float w = 4.0f * HOLE_UNIT, h = 2.0f * HOLE_UNIT;
    ui_depth(-1.0f);
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1)
            ui_sprite(UI_SPRITE_HOLE, HOLE_X, HOLE_Y, w, h, 0.0f, alpha_f(COL_WHITE, alpha), 0.0f);
        for (int i = 64; i < VIS_PARTICLES; i++) {
            const VisParticle *p = &app->particles[i];
            float ca = cosf(p->x), sa = sinf(p->x);
            if ((sa >= 0.0f) != (pass == 1))
                continue;
            float x = HOLE_X + ca * p->y * HOLE_UNIT, y = HOLE_Y + sa * p->y * HOLE_UNIT * HOLE_FLAT;
            float heat = clampf01((1.9f - p->y) / 1.3f);
            float bright = clampf01((0.5f + 0.5f * heat) * (1.0f - 0.5f * ca)) * (0.6f + 0.4f * sinf(p->phase * 2.0f));
            float s = 3.0f + 5.0f * p->size;
            uint32_t c = theme_mix(rgb(0xA0, 0x70, 0xFF), rgb(0xEC, 0xF0, 0xFF), heat);
            /* The near side of the disc is in front of the hole in 3D too. */
            ui_sprite(UI_SPRITE_GLOW, x - ui_eye() * 1.5f * sa, y, s * 2.4f, s * 0.9f, 0.0f, alpha_f(c, bright * alpha), 1.0f);
        }
    }
    ui_pop();

    uint32_t ink = dark ? COL_WHITE : rgb(0x26, 0x10, 0x5A);
    draw_vis_lyric(app, 200.0f, 26.0f, 370.0f, 34.0f, true, 0.54f, 0.4f, alpha, ink);
    centred_song(app, 200.0f, 188.0f, 360.0f, 0.72f, ink, alpha);
}

/* ==== Simple ============================================================================== */

/*
 * Simple: nothing but the cover, the title and the artist, white on pure
 * black, and nothing moves. The same in both themes.
 */
static void draw_simple(const App *app, float alpha)
{
    ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, alpha_f(rgb(0, 0, 0), alpha));
    const float size = 160.0f, x = 24.0f, y = 52.0f, ccy = y + size * 0.5f;
    ui_depth(-1.5f);
    if (app->cover_shown) {
        ui_cover_draw(x, y, size);
    } else {
        ui_round_rect(x, y, size, size, 10.0f, alpha_f(rgb(0x26, 0x26, 0x26), alpha));
        ui_icon_note(x + size * 0.5f, ccy, 64.0f, alpha_f(rgb(0x80, 0x80, 0x80), alpha));
    }
    ui_pop();
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    const float tx = 204.0f, tw = 178.0f;
    TextFit title = fit_text(track->title, 0.85f, 0.5f, tw, 2);
    TextFit artist = fit_text(artist_of(track), 0.56f, 0.42f, tw, 2);
    float ty = ccy - (title.height + 4.0f + artist.height) * 0.5f;
    ui_text_wrapped(track->title, tx, ty, title.scale, alpha_f(COL_WHITE, alpha), tw, title.lines, UI_ALIGN_LEFT);
    ui_text_wrapped(artist_of(track), tx, ty + title.height + 4.0f, artist.scale, alpha_f(rgb(0xB4, 0xB4, 0xB4), alpha),
                    tw, artist.lines, UI_ALIGN_LEFT);
}

/* ==== 8-bit ============================================================================== */

/*
 * A 5 x 7 pixel font, as 8-bit games drew text: capitals, digits and common
 * signs (a byte a row, the leftmost pixel in bit 4). Letters show as capitals,
 * accented ones without their accent. \x01 is a note, \x02 the "more" arrow,
 * \x03 play and \x04 pause.
 */
typedef struct {
    char    c;
    uint8_t rows[7];
} PixelGlyph;

static const PixelGlyph k_glyphs[] = {
    { ' ', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { '!', { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 } },
    { '"', { 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { '#', { 0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A } },
    { '%', { 0x19, 0x1A, 0x02, 0x04, 0x08, 0x0B, 0x13 } },
    { '&', { 0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D } },
    { '\'', { 0x04, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { '(', { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 } },
    { ')', { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 } },
    { '*', { 0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00 } },
    { '+', { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 } },
    { ',', { 0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08 } },
    { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
    { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } },
    { '/', { 0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10 } },
    { ':', { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 } },
    { ';', { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x04, 0x08 } },
    { '=', { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 } },
    { '?', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 } },
    { '@', { 0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0F } },
    { '[', { 0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E } },
    { ']', { 0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E } },
    { '_', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F } },
    { '~', { 0x00, 0x00, 0x08, 0x15, 0x02, 0x00, 0x00 } },
    { '<', { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 } },
    { '>', { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 } },
    { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } },
    { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } },
    { '3', { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } },
    { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } },
    { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } },
    { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
    { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
    { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } },
    { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
    { 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } },
    { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
    { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
    { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } },
    { 'N', { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 } },
    { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
    { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } },
    { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
    { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } },
    { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
    { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } },
    { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
    { 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } },
    { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
    { '\x01', { 0x06, 0x05, 0x04, 0x04, 0x1C, 0x1C, 0x00 } },
    { '\x02', { 0x1F, 0x0E, 0x04, 0x00, 0x00, 0x00, 0x00 } },
    { '\x03', { 0x10, 0x18, 0x1C, 0x1E, 0x1C, 0x18, 0x10 } },
    { '\x04', { 0x1B, 0x1B, 0x1B, 0x1B, 0x1B, 0x1B, 0x00 } },

};

#define PIXEL_ROW_MAX 96 /* characters in one row of pixel text */

/* Latin-1 letters (U+00C0..U+00FF) and Latin Extended-A (U+0100..U+017F) without their accents. */
static const char k_unaccented[] = "AAAAAAACEEEEIIIIDNOOOOOXOUUUUYPSAAAAAAACEEEEIIIIDNOOOOO/OUUUUYPY";
static const char k_unaccented_ext[] = "AAAAAACCCCCCCCDDDDEEEEEEEEEEGGGGGGGGHHHHIIIIIIIIIIIIJJKKKLLLLLLLLLLNNNNNNNNNOOOOOOOORRRRRRSSSSSSSSTTTTTTUUUUUUUUUUUUWWYYYZZZZZZS";

/* Cyrillic and Greek letters that look like Latin capitals (lyrics files sometimes mix them in). */
static const struct { uint16_t cp; char c; } k_lookalikes[] = {
    { 0x0410, 'A' }, { 0x0412, 'B' }, { 0x0415, 'E' }, { 0x0401, 'E' }, { 0x041A, 'K' }, { 0x041C, 'M' },
    { 0x041D, 'H' }, { 0x041E, 'O' }, { 0x0420, 'P' }, { 0x0421, 'C' }, { 0x0422, 'T' }, { 0x0423, 'Y' },
    { 0x0425, 'X' }, { 0x0405, 'S' }, { 0x0406, 'I' }, { 0x0408, 'J' }, { 0x0430, 'A' }, { 0x0435, 'E' },
    { 0x0451, 'E' }, { 0x043A, 'K' }, { 0x043E, 'O' }, { 0x0440, 'P' }, { 0x0441, 'C' }, { 0x0443, 'Y' },
    { 0x0445, 'X' }, { 0x0455, 'S' }, { 0x0456, 'I' }, { 0x0458, 'J' }, { 0x0391, 'A' }, { 0x0392, 'B' },
    { 0x0395, 'E' }, { 0x0396, 'Z' }, { 0x0397, 'H' }, { 0x0399, 'I' }, { 0x039A, 'K' }, { 0x039C, 'M' },
    { 0x039D, 'N' }, { 0x039F, 'O' }, { 0x03A1, 'P' }, { 0x03A4, 'T' }, { 0x03A5, 'Y' }, { 0x03A7, 'X' },
    { 0x03BF, 'O' }, { 0x03B9, 'I' }, { 0x03BA, 'K' }, { 0x03BD, 'V' },
};

/* Decodes one UTF-8 character (invalid bytes count as one character each); moves *s on. */
static uint32_t next_codepoint(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = p[0];
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (c >= 0x80 && extra == 0) {
        (*s)++;
        return 0xFFFD;
    }
    c &= extra == 3 ? 0x07 : extra == 2 ? 0x0F : extra == 1 ? 0x1F : 0x7F;
    int i = 1;
    for (; i <= extra && (p[i] & 0xC0) == 0x80; i++)
        c = (c << 6) | (p[i] & 0x3F);
    *s += i;
    return i == extra + 1 ? c : 0xFFFD;
}

/*
 * The next character of s as pixel-font characters, written to out (up to 3:
 * an ellipsis becomes "..."); moves *s on. Returns how many, 0 for a character
 * that is left out without harm (zero-width marks), or -1 when the font has
 * nothing for it.
 */
static int pixel_chars(const char **s, char out[3])
{
    uint32_t c = next_codepoint(s);
    char one = 0;
    if (c < 0x80)
        one = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    else if (c >= 0xC0 && c <= 0xFF)
        one = k_unaccented[c - 0xC0];
    else if (c >= 0x100 && c <= 0x17F)
        one = k_unaccented_ext[c - 0x100];
    else if (c == 0xA0 || c == 0x2002 || c == 0x2003 || c == 0x2009 || c == 0x202F || c == 0x3000)
        one = ' ';
    else if (c == 0x2018 || c == 0x2019 || c == 0x201A || c == 0x201B || c == 0x2032 || c == 0xB4 || c == 0x60)
        one = '\'';
    else if (c == 0x201C || c == 0x201D || c == 0x201E || c == 0x2033 || c == 0xAB || c == 0xBB)
        one = '"';
    else if ((c >= 0x2010 && c <= 0x2015) || c == 0x2212)
        one = '-';
    else if (c == 0xA1)
        one = '!';
    else if (c == 0xBF)
        one = '?';
    else if (c == 0xB7 || c == 0x2022)
        one = '.';
    else if (c == 0x2026) {
        out[0] = out[1] = out[2] = '.';
        return 3;
    } else if ((c >= 0x200B && c <= 0x200F) || c == 0xFEFF || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xAD)
        return 0;
    else
        for (size_t i = 0; i < sizeof k_lookalikes / sizeof k_lookalikes[0]; i++)
            if (k_lookalikes[i].cp == c)
                one = k_lookalikes[i].c;
    if (!one)
        return -1;
    out[0] = one;
    return 1;
}

static const PixelGlyph *glyph_for(char c)
{
    for (size_t i = 0; i < sizeof k_glyphs / sizeof k_glyphs[0]; i++)
        if (k_glyphs[i].c == c)
            return &k_glyphs[i];
    return NULL;
}

/*
 * True when s can be drawn in the pixel font: every character has a glyph, or
 * the few that don't (an emoji, a symbol) are a small part of a line that is
 * otherwise Latin, and are left out.
 */
static bool pixel_ok(const char *s)
{
    int shown = 0, missing = 0;
    while (*s) {
        char out[3];
        int n = pixel_chars(&s, out);
        if (n < 0) {
            missing++;
            continue;
        }
        for (int i = 0; i < n; i++)
            if (out[i] != ' ') {
                if (glyph_for(out[i]))
                    shown++;
                else
                    missing++;
            }
    }
    return missing == 0 || (shown >= 4 && missing * 6 <= shown);
}

/* Copies s into out as pixel-font characters (capitals, no accents), leaving out what the font can't show. */
static void pixel_plain(const char *s, char *out, size_t size)
{
    size_t n = 0;
    while (*s && n + 1 < size) {
        char ch[3];
        int k = pixel_chars(&s, ch);
        for (int i = 0; i < k && n + 1 < size; i++)
            if (glyph_for(ch[i]) && !(ch[i] == ' ' && (n == 0 || out[n - 1] == ' ')))
                out[n++] = ch[i]; /* one space where a left-out character was between two */
    }
    out[n] = '\0';
}

/* Each character is 6 pixels across (5 and a gap) and 9 down with the line gap. */
/* Draws the first `count` characters of plain text (already converted) from x, y, `px` screen pixels to a pixel. */
static void pixel_draw(const char *plain, int count, float x, float y, float px, uint32_t color)
{
    for (int i = 0; plain[i] && i < count; i++, x += 6.0f * px) {
        const PixelGlyph *g = glyph_for(plain[i]);
        if (!g)
            continue;
        for (int row = 0; row < 7; row++) {
            /* Runs of lit pixels as single rectangles. */
            int bits = g->rows[row];
            for (int col = 0; col < 5;) {
                if (!(bits & (0x10 >> col))) {
                    col++;
                    continue;
                }
                int start = col;
                while (col < 5 && (bits & (0x10 >> col)))
                    col++;
                ui_rect(x + (float)start * px, y + (float)row * px, (float)(col - start) * px, px, color);
            }
        }
    }
}

/* Splits plain text into rows of at most max_w, between words; returns the rows, or 0 if it takes more than max_rows. */
static int pixel_wrap(const char *plain, float px, float max_w, char rows[][PIXEL_ROW_MAX], int max_rows)
{
    int per_row = (int)((max_w + px) / (6.0f * px));
    if (per_row < 1)
        return 0;
    if (per_row >= PIXEL_ROW_MAX)
        per_row = PIXEL_ROW_MAX - 1;
    int count = 0;
    const char *p = plain;
    while (*p) {
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        if (count == max_rows)
            return 0;
        int len = (int)strlen(p);
        int take = len <= per_row ? len : per_row;
        if (take < len) {
            int cut = take;
            while (cut > 0 && p[cut] != ' ')
                cut--;
            if (cut > 0)
                take = cut; /* break between words when it can */
        }
        memcpy(rows[count], p, (size_t)take);
        rows[count][take] = '\0';
        count++;
        p += take;
    }
    return count;
}

/*
 * Pixel text fitted into max_w by max_h: two screen pixels to a pixel if it
 * fits, else smaller. Returns the pixel size and fills rows (at most 4). Text
 * the font can't show is left to the caller (pixel_ok).
 */
static float pixel_fit(const char *plain, float max_w, float max_h, char rows[][PIXEL_ROW_MAX], int *count)
{
    static const float k_sizes[3] = { 2.0f, 1.5f, 1.0f };
    for (int k = 0; k < 3; k++) {
        /* Rows are 9 pixels apart but the last needs only the 7 of its letters. */
        int rows_allowed = (int)((max_h + 2.0f * k_sizes[k]) / (9.0f * k_sizes[k]));
        if (rows_allowed > 4)
            rows_allowed = 4;
        if (rows_allowed < 1)
            continue;
        int n = pixel_wrap(plain, k_sizes[k], max_w, rows, rows_allowed);
        if (n > 0) {
            *count = n;
            return k_sizes[k];
        }
    }
    /* Still too long: as many rows as fit at the smallest size, the last one ending in "...". */
    int per_row = (int)((max_w + 1.0f) / 6.0f);
    if (per_row >= PIXEL_ROW_MAX)
        per_row = PIXEL_ROW_MAX - 1;
    int rows_n = (int)((max_h + 2.0f) / 9.0f), at = 0, len = (int)strlen(plain);
    if (rows_n > 4)
        rows_n = 4;
    if (rows_n < 1)
        rows_n = 1;
    for (int r = 0; r < rows_n; r++) {
        int take = len - at < per_row ? len - at : per_row;
        memcpy(rows[r], plain + at, (size_t)take);
        rows[r][take] = '\0';
        at += take;
    }
    if (at < len && per_row >= 3)
        memcpy(rows[rows_n - 1] + per_row - 3, "...", 4);
    *count = rows_n;
    return 1.0f;
}

/* A window of an 8-bit game: a filled box with a white border, its corners cut. */
static void pixel_window(float x, float y, float w, float h, uint32_t fill, float alpha)
{
    const float p = 2.0f;
    ui_rect(x + p, y, w - 2.0f * p, h, alpha_f(fill, alpha));
    ui_rect(x, y + p, w, h - 2.0f * p, alpha_f(fill, alpha));
    uint32_t edge = alpha_f(rgb(0xFC, 0xFC, 0xFC), alpha);
    ui_rect(x + 3.0f * p, y + p, w - 6.0f * p, p, edge);
    ui_rect(x + 3.0f * p, y + h - 2.0f * p, w - 6.0f * p, p, edge);
    ui_rect(x + p, y + 3.0f * p, p, h - 6.0f * p, edge);
    ui_rect(x + w - 2.0f * p, y + 3.0f * p, p, h - 6.0f * p, edge);
    ui_rect(x + 2.0f * p, y + 2.0f * p, p, p, edge);
    ui_rect(x + w - 3.0f * p, y + 2.0f * p, p, p, edge);
    ui_rect(x + 2.0f * p, y + h - 3.0f * p, p, p, edge);
    ui_rect(x + w - 3.0f * p, y + h - 3.0f * p, p, p, edge);
}

/*
 * Text in a window: in the pixel font when it can be, else in the system font
 * at a similar size, fitted into max_w by max_h. `reveal` is how many bytes of
 * s are shown so far (typed out); the rest is laid out but not drawn, so the
 * words don't jump as they come in.
 */
/* How tall pixel_or_font would draw s, without drawing it. */
static float pixel_or_font_height(const char *s, float max_w, float max_h)
{
    static char plain[400];
    static char rows[4][PIXEL_ROW_MAX];
    if (!pixel_ok(s)) {
        int lines = max_h >= 40.0f ? 3 : max_h >= 26.0f ? 2 : 1;
        TextFit f = fit_text(s, 0.56f, 0.4f, max_w, lines);
        while (f.lines > 1 && f.height > max_h && lines > 1)
            f = fit_text(s, 0.56f, 0.4f, max_w, --lines);
        return f.height;
    }
    pixel_plain(s, plain, sizeof plain);
    int count = 0;
    float px = pixel_fit(plain, max_w, max_h, rows, &count);
    return (float)(count - 1) * 9.0f * px + 7.0f * px;
}

static float pixel_or_font(const char *s, float x, float y, float max_w, float max_h, uint32_t color, int reveal)
{
    static char plain[400];
    static char rows[4][PIXEL_ROW_MAX];
    int total = (int)strlen(s);
    if (reveal > total)
        reveal = total;
    if (!pixel_ok(s)) {
        int lines = max_h >= 40.0f ? 3 : max_h >= 26.0f ? 2 : 1;
        TextFit f = fit_text(s, 0.56f, 0.4f, max_w, lines);
        while (f.lines > 1 && f.height > max_h && lines > 1)
            f = fit_text(s, 0.56f, 0.4f, max_w, --lines);
        static char part[400];
        int cut = reveal;
        while (cut > 0 && cut < total && ((unsigned char)s[cut] & 0xC0) == 0x80)
            cut--; /* not inside a character */
        const char *shown = s;
        if (cut < total) {
            memcpy(part, s, (size_t)cut);
            part[cut] = '\0';
            shown = part;
        }
        if (f.lines > 1)
            ui_text_wrapped(shown, x, y, f.scale, color, max_w, f.lines, UI_ALIGN_LEFT);
        else
            ui_text(shown, x, y, f.scale, color, UI_ALIGN_LEFT, max_w);
        return f.height;
    }
    pixel_plain(s, plain, sizeof plain);
    /* The share of the line typed so far, in pixel characters. */
    int left = reveal >= total ? 9999 : (int)((float)reveal * (float)strlen(plain) / (float)(total ? total : 1));
    int count = 0;
    float px = pixel_fit(plain, max_w, max_h, rows, &count);
    for (int r = 0; r < count; r++) {
        int n = (int)strlen(rows[r]);
        pixel_draw(rows[r], left < n ? left : n, x, y + (float)r * 9.0f * px, px, color);
        left -= n;
        /* The space a row break swallowed. */
        if (r + 1 < count && left > 0)
            left -= 1;
        if (left <= 0)
            break;
    }
    return (float)(count - 1) * 9.0f * px + 7.0f * px;
}

/* How many characters of the lyric line being sung are shown, typed out as it is sung. */
static int typed_out(const App *app, const char *line_text, uint32_t begin)
{
    const Lyrics *l = &app->lyrics;
    uint32_t t = app_lyrics_time(app);
    int total = (int)strlen(line_text);
    if (l->kind == LYRICS_WORDS) {
        int line = lyrics_line_at(l, t);
        if (line < 0)
            return total;
        const LyricLine *ln = &l->lines[line];
        int shown = 0;
        for (int w = 0; w < ln->count; w++) {
            const LyricWord *word = &l->words[ln->first + w];
            int len = (int)strlen(word->text) + (word->space_before && w > 0 ? 1 : 0);
            float lit = word_light(word, t);
            if (lit <= 0.0f)
                break;
            shown += lit >= 1.0f ? len : (int)((float)len * lit + 0.999f);
        }
        return shown < total ? shown : total;
    }
    int shown = (int)((t - begin) / 28u); /* about 35 letters a second */
    return shown < total ? shown : total;
}

/*
 * 8-bit: a music player as an 8-bit home console game would have drawn it.
 * A window with the cover in big blocks of the console's colours, the song in
 * a pixel font, the time and a bar of blocks; under it the music as columns of
 * blocks (green, yellow, red) with falling peaks; and a text box at the bottom
 * where the lyric line is typed out as it is sung, a blinking arrow at its end.
 * Night with twinkling stars in the dark theme; a blue sky with blocky clouds
 * in the light one (the windows stay dark, as in the games).
 */
static void draw_pixel(const App *app, float alpha)
{
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    const float P = 2.0f;
    uint32_t white = rgb(0xFC, 0xFC, 0xFC);
    if (dark) {
        ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, alpha_f(rgb(0, 0, 0), alpha));
        for (int i = 16; i < 56; i++) {
            const VisParticle *p = &app->particles[i];
            float x = floorf(p->x / P) * P, y = floorf(p->y / P) * P;
            bool on = sinf(p->phase * 1.7f) > -0.6f;
            if (!on)
                continue;
            uint32_t c = alpha_f(p->size > 0.6f ? white : rgb(0x7C, 0x7C, 0x7C), alpha);
            ui_rect(x, y, P, P, c);
            if (p->size > 0.9f) {
                ui_rect(x - P, y, P, P, c);
                ui_rect(x + P, y, P, P, c);
                ui_rect(x, y - P, P, P, c);
                ui_rect(x, y + P, P, P, c);
            }
        }
    } else {
        ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, alpha_f(rgb(0x5C, 0x94, 0xFC), alpha));
        /* Blocky clouds drifting along. */
        for (int i = 16; i < 22; i++) {
            const VisParticle *p = &app->particles[i];
            float x = floorf(p->x / (2.0f * P)) * 2.0f * P, y = floorf((20.0f + p->y * 0.6f) / P) * P;
            float w = 28.0f + p->size * 32.0f;
            uint32_t cloud = alpha_f(white, alpha), shade = alpha_f(rgb(0xA4, 0xE4, 0xFC), alpha);
            ui_rect(x, y + 4.0f * P, w, 4.0f * P, cloud);
            ui_rect(x + 3.0f * P, y + 2.0f * P, w - 6.0f * P, 2.0f * P, cloud);
            ui_rect(x + w * 0.3f, y, w * 0.3f, 2.0f * P, cloud);
            ui_rect(x + P, y + 7.0f * P, w - 2.0f * P, P, shade);
        }
    }

    uint32_t window = dark ? rgb(0, 0, 0) : rgb(0x00, 0x00, 0xA8);
    const PlayerTrack *track = player_current(&app->player);

    /* The main window: the cover in blocks, and the song. */
    pixel_window(10.0f, 26.0f, 380.0f, 112.0f, window, alpha);
    const float cs = 96.0f, cx = 22.0f, cy = 34.0f;
    ui_rect(cx - P, cy - P, cs + 2.0f * P, cs + 2.0f * P, alpha_f(white, alpha));
    if (app->cover_shown) {
        ui_cover_draw_pixel(cx, cy, cs);
    } else {
        ui_rect(cx, cy, cs, cs, alpha_f(rgb(0x68, 0x44, 0xFC), alpha));
        pixel_draw("\x01", 1, cx + cs * 0.5f - 15.0f, cy + cs * 0.5f - 21.0f, 6.0f, alpha_f(white, alpha));
    }
    const float tx = 132.0f, tw = 244.0f;
    bool playing = app_is_playing(app);
    pixel_draw(playing ? "\x03" : "\x04", 1, tx, 36.0f, 1.0f, alpha_f(rgb(0xF8, 0xB8, 0x00), alpha));
    pixel_draw(playing ? "NOW PLAYING" : "PAUSED", 99, tx + 10.0f, 36.0f, 1.0f, alpha_f(rgb(0xF8, 0xB8, 0x00), alpha));
    if (track) {
        float h = pixel_or_font(track->title, tx, 50.0f, tw, 32.0f, alpha_f(white, alpha), 9999);
        pixel_or_font(artist_of(track), tx, 58.0f + h, tw, 14.0f, alpha_f(rgb(0x3C, 0xBC, 0xFC), alpha), 9999);
    }
    /* The time, and the song's progress as blocks. */
    char now[12], total[12], time[32];
    format_time(now, sizeof now, app_position_ms(app));
    format_time(total, sizeof total, app_duration_ms(app));
    snprintf(time, sizeof time, "%s/%s", now, total);
    pixel_draw(time, 99, tx, 106.0f, 1.0f, alpha_f(white, alpha));
    const int blocks = 20;
    float fraction = progress_fraction(app);
    for (int b = 0; b < blocks; b++) {
        float bx = tx + (float)b * 12.0f;
        bool lit = ((float)b + 0.5f) / (float)blocks <= fraction;
        ui_rect(bx, 118.0f, 10.0f, 8.0f, alpha_f(lit ? rgb(0x00, 0xB8, 0x00) : rgb(0x3C, 0x3C, 0x3C), alpha));
        if (lit)
            ui_rect(bx, 118.0f, 10.0f, P, alpha_f(rgb(0xB8, 0xF8, 0x18), alpha));
    }

    /* The music in columns of blocks, with a white peak block falling slowly. */
    const float base = 176.0f, bh = 4.0f, gap = 2.0f;
    for (int i = 0; i < 16; i++) {
        float bar = (app->vis_bars[i * 2] + app->vis_bars[i * 2 + 1]) * 0.5f;
        int n = (int)(clampf01(bar * 1.2f) * 6.0f + 0.5f);
        float x = 12.0f + (float)i * 24.0f;
        for (int k = 0; k < n; k++) {
            uint32_t c = k < 3 ? rgb(0x00, 0xB8, 0x00) : (k < 5 ? rgb(0xF8, 0xB8, 0x00) : rgb(0xD8, 0x28, 0x00));
            ui_rect(x, base - (float)(k + 1) * (bh + gap), 22.0f, bh, alpha_f(c, alpha));
        }
        int peak = (int)(clampf01(app->particles[i].life * 1.2f) * 6.0f + 0.5f);
        if (peak > n && peak > 0)
            ui_rect(x, base - (float)peak * (bh + gap), 22.0f, P, alpha_f(white, alpha));
    }

    /* The text box: the lyric line typed out as it is sung, or the album. */
    pixel_window(10.0f, 180.0f, 380.0f, 58.0f, window, alpha);
    char line_text[400];
    uint32_t begin = 0;
    int line = 0;
    if (current_lyric_line(app, line_text, sizeof line_text, &begin, &line)) {
        int shown = typed_out(app, line_text, begin);
        /* Kept clear of the arrow in the corner. */
        pixel_or_font(line_text, 22.0f, 190.0f, 340.0f, 44.0f, alpha_f(white, alpha), shown);
        if (shown >= (int)strlen(line_text) && fmodf(t, 1.0f) < 0.6f)
            pixel_draw("\x02", 1, 368.0f, 224.0f, 1.0f, alpha_f(white, alpha));
    } else if (track) {
        const char *what = track->album[0] ? track->album : artist_of(track);
        pixel_draw("\x01", 1, 22.0f, 192.0f, 2.0f, alpha_f(rgb(0xF8, 0xB8, 0x00), alpha));
        pixel_or_font(what, 42.0f, 192.0f, 330.0f, 40.0f, alpha_f(rgb(0x3C, 0xBC, 0xFC), alpha), 9999);
    }
}

/* ==== Cute Cat ============================================================================ */

/* A small pseudo-random number (0..1) for a place in the pattern. */
static float cell_hash(int x, int y, int salt)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)salt * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

/* The top of one of the gentle waves at x. */
static float cat_wave(float x, float base, float amp, float length, float t)
{
    return base + amp * sinf(x * TAU / length + t) + amp * 0.4f * sinf(x * TAU / (length * 0.47f) - t * 1.3f + 1.0f);
}

static void cat_wave_fill(float base, float amp, float length, float t, uint32_t color)
{
    const float step = 10.0f;
    for (float x = 0.0f; x < TOP_W; x += step) {
        float y0 = cat_wave(x, base, amp, length, t), y1 = cat_wave(x + step, base, amp, length, t);
        quad(x, y0, x + step, y1, x + step, SCREEN_H, x, SCREEN_H, color);
    }
}

/* Text without a shadow (the cat's soft colours don't want one). */
static void plain_fit(const char *s, const TextFit *f, float x, float y, float max_w, uint32_t color)
{
    if (f->lines > 1)
        ui_text_wrapped(s, x, y, f->scale, color, max_w, f->lines, UI_ALIGN_LEFT);
    else
        ui_text(s, x, y, f->scale, color, UI_ALIGN_LEFT, max_w);
}

/*
 * Cute Cat: a cosy, pastel scene. A pattern of paw prints, little fish, balls
 * of yarn, sparkles and hearts (sprites) drifting slowly, faster when the music
 * is loud, bobbing with the bass; the cover in a rounded frame; the title and
 * artist beside it (level with the cover's middle, or higher with the lyric
 * line under them, as in Flow); gentle waves along the bottom, and a calico
 * cat peeking over them with its paws on the edge (the motifs and the cat are
 * pictures from assets/, after the concept art). Cream and peach in the
 * light theme; plum and lavender with golden sparkles in the dark one.
 */
static void draw_cat(const App *app, float alpha)
{
    float t = (float)app->frame / 60.0f;
    bool dark = vis_dark(app);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, alpha_f(dark ? rgb(0x2C, 0x25, 0x36) : rgb(0xFD, 0xF3, 0xEB), alpha),
                  alpha_f(dark ? rgb(0x25, 0x1F, 0x2E) : rgb(0xFB, 0xEA, 0xDF), alpha));
    uint32_t blob = dark ? rgb(0x3A, 0x31, 0x48) : rgb(0xF9, 0xE0, 0xD2);
    ui_circle(-10.0f, -20.0f, 80.0f, alpha_f(blob, 0.8f * alpha));
    ui_circle(410.0f, 18.0f, 62.0f, alpha_f(blob, 0.8f * alpha));

    /* Where the song's text goes (worked out first so the pattern fades behind it). */
    const PlayerTrack *track = player_current(&app->player);
    const float ccy = 106.0f, tx = 176.0f, tw = 206.0f;
    TextFit title = { 0 }, artist = { 0 };
    bool lyrics = has_synced_lyrics(app);
    float ty = 30.0f, clear_y0 = 0.0f, clear_y1 = 0.0f;
    if (track) {
        title = fit_text(track->title, 0.95f, 0.55f, tw, 2);
        artist = fit_text(artist_of(track), 0.62f, 0.42f, tw, 2);
        float block = title.height + 2.0f + artist.height;
        ty = lyrics ? 30.0f : ccy - block * 0.5f;
        clear_y0 = ty - 10.0f;
        clear_y1 = lyrics ? 160.0f : ty + block + 10.0f;
    }

    /* The pattern: each motif keeps its place in the pattern as it drifts, so it loops without a jump. */
    const float cw = 64.0f, ch = 52.0f;
    float ox = fmodf(app->vis_travel * 26.0f, cw * 64.0f), oy = fmodf(app->vis_travel * 11.0f, ch * 64.0f);
    int first_col = (int)floorf(ox / cw), first_row = (int)floorf(oy / ch);
    float dx = ox - (float)first_col * cw, dy = oy - (float)first_row * ch;
    uint32_t motif = dark ? rgb(0x5E, 0x4F, 0x84) : rgb(0xF5, 0xC8, 0xB2);
    uint32_t gold = dark ? rgb(0xE8, 0xB4, 0x84) : rgb(0xF4, 0xC0, 0x92);
    uint32_t pink = dark ? rgb(0xD8, 0x78, 0x8C) : rgb(0xF7, 0xA8, 0x9E);
    float bob = 1.0f + app->vis_bass * 0.14f;
    ui_depth(4.0f);
    for (int row = -1; row < 7; row++) {
        for (int col = -1; col < 8; col++) {
            int wc = col + first_col, wr = row + first_row; /* the motif's own place in the pattern */
            float x = (float)col * cw - dx + (float)(wr & 1) * cw * 0.5f + (cell_hash(wc, wr, 1) - 0.5f) * 20.0f;
            float y = (float)row * ch - dy + (cell_hash(wc, wr, 2) - 0.5f) * 16.0f;
            float kind = cell_hash(wc, wr, 3);
            float turn = (cell_hash(wc, wr, 4) - 0.5f) * 0.9f + 0.08f * sinf(t * 0.7f + (float)(wc * 3 + wr));
            /* Faint behind the text, so it stays easy to read. */
            float a_m = x > tx - 14.0f && y > clear_y0 && y < clear_y1 ? 0.3f * alpha : alpha;
            if (kind < 0.4f)
                ui_sprite(UI_SPRITE_PAW, x, y, 26.0f * bob, 26.0f * bob, turn, alpha_f(motif, (dark ? 0.75f : 0.6f) * a_m), 1.0f);
            else if (kind < 0.6f)
                ui_sprite(UI_SPRITE_FISH, x, y, 36.0f, 36.0f, turn * 0.5f, alpha_f(motif, (dark ? 0.7f : 0.55f) * a_m), 1.0f);
            else if (kind < 0.77f)
                ui_sprite(UI_SPRITE_YARN, x, y, 48.0f, 48.0f, turn * 0.3f, alpha_f(motif, (dark ? 0.7f : 0.55f) * a_m), 1.0f);
            else if (kind < 0.92f)
                ui_sprite(UI_SPRITE_SPARK, x, y, 16.0f * bob, 16.0f * bob, 0.0f, alpha_f(gold, (dark ? 0.9f : 0.75f) * a_m), 1.0f);
            else
                ui_sprite(UI_SPRITE_HEART, x, y, 18.0f * bob, 18.0f * bob, turn * 0.4f, alpha_f(pink, (dark ? 0.55f : 0.5f) * a_m), 1.0f);
        }
    }
    ui_pop();
    /* Sparkles that pop up on beats. */
    for (int i = 0; i < 10; i++) {
        const VisParticle *p = &app->particles[i];
        bool behind_text = p->x > tx - 14.0f && p->y > clear_y0 && p->y < clear_y1;
        if (p->life > 0.0f && !behind_text)
            ui_sprite(UI_SPRITE_SPARK, p->x, p->y, 8.0f + 12.0f * p->life, 8.0f + 12.0f * p->life, 0.0f,
                      alpha_f(gold, p->life * alpha), 1.0f);
    }

    /* The waves along the bottom, a soft round shape behind the cat, and the cat peeking over the front wave. */
    float wt = t * 0.35f;
    cat_wave_fill(198.0f, 6.0f, 300.0f, wt, alpha_f(dark ? rgb(0x38, 0x2F, 0x47) : rgb(0xFA, 0xDF, 0xCF), alpha));
    const float cat_x = 326.0f, cat_w = 122.0f; /* the picture is square, the cat in its lower middle half */
    ui_circle(cat_x + 6.0f, 236.0f, 66.0f, alpha_f(dark ? rgb(0x3F, 0x35, 0x52) : rgb(0xF8, 0xD8, 0xC8), 0.9f * alpha));
    cat_wave_fill(216.0f, 5.0f, 240.0f, -wt * 0.8f, alpha_f(dark ? rgb(0x45, 0x3A, 0x5A) : rgb(0xF7, 0xD0, 0xBE), alpha));
    float lift = app->vis_bass * 3.0f + app->spectrum.beat * 2.0f;
    float bottom = 238.0f + 1.5f * sinf(t * 1.2f) - lift;
    ui_sprite(UI_SPRITE_CAT, cat_x - ui_eye() * 2.0f, bottom - cat_w * 0.25f, cat_w, cat_w, 0.0f, alpha_f(COL_WHITE, alpha), 0.0f);

    /* The cover in its rounded frame, on a soft shadow; it breathes a little with the bass. */
    float size = 132.0f * (1.0f + app->vis_bass * 0.02f);
    const float ccx = 92.0f;
    float x = ccx - size * 0.5f, y = ccy - size * 0.5f;
    ui_depth(-2.0f);
    glow(ccx + 2.0f, ccy + 6.0f, size * 0.62f, size * 0.62f, dark ? rgb(0, 0, 0) : rgb(0xD0, 0x90, 0x70),
         (dark ? 0.5f : 0.3f) * alpha);
    ui_round_rect(x - 4.0f, y - 4.0f, size + 8.0f, size + 8.0f, 18.0f,
                  alpha_f(dark ? rgb(0x4A, 0x40, 0x5E) : rgb(0xFF, 0xF8, 0xF2), alpha));
    if (app->cover_shown) {
        ui_cover_draw(x, y, size);
    } else {
        ui_round_rect_vgrad(x, y, size, size, 14.0f, alpha_f(dark ? rgb(0x7A, 0x68, 0xA8) : rgb(0xF7, 0xC0, 0xB4), alpha),
                            alpha_f(dark ? rgb(0x5A, 0x4C, 0x80) : rgb(0xF9, 0xDC, 0xCC), alpha));
        ui_sprite(UI_SPRITE_PAW, ccx, ccy, 64.0f, 64.0f, 0.0f, alpha_f(COL_WHITE, 0.8f * alpha), 1.0f);
    }
    ui_pop();

    if (!track)
        return;
    uint32_t ink = dark ? rgb(0xF6, 0xEA, 0xDF) : rgb(0x6B, 0x45, 0x35);
    uint32_t soft = dark ? rgb(0xBC, 0xAC, 0xDA) : rgb(0xA8, 0x84, 0x74);
    plain_fit(track->title, &title, tx, ty, tw, alpha_f(ink, alpha));
    ty += title.height + 2.0f;
    plain_fit(artist_of(track), &artist, tx, ty, tw, alpha_f(soft, alpha));
    ty += artist.height;
    if (lyrics) {
        float ly = ty + 10.0f;
        /* Kept clear of the cat's ears. */
        draw_vis_lyric(app, tx, ly, tw, 150.0f - ly, false, 0.6f, 0.4f, alpha, ink);
    }
}

/* ==== Terminal ============================================================================ */

/*
 * Terminal: the song as a text terminal would show it, in Bitstream Vera Sans
 * Mono and the accent colour (not the cover's). A prompt, a box with the
 * title, artist and album, a bar of # for the time, the music as columns of
 * characters, and the lyric line typed out with a blinking block cursor.
 * Light: dark text on paper white; dark: a glowing accent on black with faint
 * scan lines. No cover.
 */
#define TERM_SCALE 0.6f
#define TERM_X     12.0f
#define TERM_Y     26.0f

static float term_char_w(void)
{
    return 13.0f * TERM_SCALE; /* the font's advance, at 16 points */
}

/* Text at a column and row of the terminal's grid. */
static void term_text(const char *s, int col, int row, uint32_t color, float max_w)
{
    float lh = ui_line_height(TERM_SCALE);
    ui_text(s, TERM_X + (float)col * term_char_w(), TERM_Y + (float)row * lh, TERM_SCALE, color, UI_ALIGN_LEFT, max_w);
}

/* A row of the same character, from a fixed buffer (so the text stays the same from frame to frame). */
static const char *term_run(char c, int count)
{
    static char runs[4][80];
    static const char k_chars[4] = { '-', '#', '=', ' ' };
    int which = c == '-' ? 0 : c == '#' ? 1 : c == '=' ? 2 : 3;
    if (count > 79)
        count = 79;
    memset(runs[which], k_chars[which], (size_t)count);
    runs[which][count] = '\0';
    return runs[which];
}

static void draw_terminal(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    uint32_t bg = dark ? rgb(0x07, 0x09, 0x0C) : rgb(0xF6, 0xF4, 0xEE);
    uint32_t ink = dark ? theme_mix(COL_PRIMARY_LIGHT, COL_WHITE, 0.12f) : COL_PRIMARY_INK;
    uint32_t dim = theme_mix(ink, bg, 0.5f), faint = theme_mix(ink, bg, 0.8f);
    ink = alpha_f(ink, alpha);
    dim = alpha_f(dim, alpha);
    faint = alpha_f(faint, alpha);
    ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, alpha_f(bg, alpha));
    if (dark) /* a soft glow of the accent behind the text, and scan lines */
        glow(200.0f, 130.0f, 260.0f, 150.0f, COL_PRIMARY, 0.10f * alpha);

    ui_set_font(UI_FONT_MONO);
    const float cw = term_char_w();
    const int cols = (int)((TOP_W - 2.0f * TERM_X) / cw); /* 49 */
    const PlayerTrack *track = player_current(&app->player);
    bool playing = app_is_playing(app);

    term_text("aqua@3ds:~$", 0, 0, dim, 0.0f);
    term_text(playing ? "nowplaying --follow" : "nowplaying --paused", 12, 0, ink, 0.0f);

    /* The song in a box. */
    term_text("+", 0, 1, dim, 0.0f);
    term_text(term_run('-', cols - 2), 1, 1, dim, 0.0f);
    term_text("+", cols - 1, 1, dim, 0.0f);
    static const char *const k_labels[3] = { "title", "artist", "album" };
    for (int i = 0; i < 3; i++) {
        const char *value = !track ? "-" : i == 0 ? track->title : i == 1 ? artist_of(track)
                          : (track->album[0] ? track->album : "-");
        term_text("|", 0, 2 + i, dim, 0.0f);
        term_text(k_labels[i], 2, 2 + i, dim, 0.0f);
        term_text(":", 9, 2 + i, dim, 0.0f);
        term_text(value, 11, 2 + i, i == 0 ? ink : theme_mix(ink, bg, 0.2f), (float)(cols - 13) * cw);
        term_text("|", cols - 1, 2 + i, dim, 0.0f);
    }
    term_text("+", 0, 5, dim, 0.0f);
    term_text(term_run('-', cols - 2), 1, 5, dim, 0.0f);
    term_text("+", cols - 1, 5, dim, 0.0f);

    /* The time: [####-----] 1:32/3:40 */
    char now[16], total[16], times[40];
    format_time(now, sizeof now, app_position_ms(app));
    format_time(total, sizeof total, app_duration_ms(app));
    if (app_duration_ms(app) > 0)
        snprintf(times, sizeof times, "%s/%s", now, total);
    else
        snprintf(times, sizeof times, "%s", now);
    int bar = cols - 3 - (int)strlen(times) - 1;
    int done = (int)(progress_fraction(app) * (float)bar + 0.5f);
    term_text("[", 0, 6, dim, 0.0f);
    if (done > 0)
        term_text(term_run('#', done), 1, 6, ink, 0.0f);
    if (bar - done > 0)
        term_text(term_run('-', bar - done), 1 + done, 6, faint, 0.0f);
    term_text("]", bar + 1, 6, dim, 0.0f);
    term_text(times, bar + 3, 6, ink, 0.0f);

    /* The music: a column of characters for each band, filled from the bottom (# full, = most, - some, . a little). */
    const int rows = 4, first_row = 7;
    const float lh = ui_line_height(TERM_SCALE);
    for (int c = 0; c < cols; c++) {
        float v = band_at(&app->spectrum, (float)c / (float)(cols - 1));
        float h = clampf01(v * 1.15f) * (float)rows;
        for (int r = 0; r < rows; r++) {
            float f = h - (float)r;
            const char *ch = f >= 1.0f ? "#" : f >= 0.66f ? "=" : f >= 0.33f ? "-" : f > 0.04f ? "." : NULL;
            if (ch)
                ui_text(ch, TERM_X + (float)c * cw, TERM_Y + (float)(first_row + rows - 1 - r) * lh, TERM_SCALE,
                        r >= 2 ? ink : theme_mix(ink, bg, 0.25f), UI_ALIGN_LEFT, 0.0f);
            else if (r == 0)
                ui_text("_", TERM_X + (float)c * cw, TERM_Y + (float)(first_row + rows - 1) * lh, TERM_SCALE, faint,
                        UI_ALIGN_LEFT, 0.0f);
        }
    }

    /* The lyric line, typed out, after a prompt; or the prompt waiting. */
    char line_text[400];
    uint32_t begin = 0;
    int line = 0, cursor_col = 12, cursor_row = 12;
    if (current_lyric_line(app, line_text, sizeof line_text, &begin, &line)) {
        int shown = typed_out(app, line_text, begin);
        if (line > 0) { /* the line before, faded, as if scrolled up */
            char before[400];
            const Lyrics *l = &app->lyrics;
            const LyricLine *ln = &l->lines[line - 1];
            size_t n = 0;
            before[0] = '\0';
            for (int w = 0; w < ln->count && n + 2 < sizeof before; w++) {
                const LyricWord *word = &l->words[ln->first + w];
                int wrote = snprintf(before + n, sizeof before - n, "%s%s", word->space_before && n > 0 ? " " : "",
                                     word->text);
                if (wrote > 0)
                    n = n + (size_t)wrote >= sizeof before ? sizeof before - 1 : n + (size_t)wrote;
            }
            term_text("  ", 0, 11, faint, 0.0f);
            term_text(before, 2, 11, faint, (float)(cols - 2) * cw);
        }
        term_text(">", 0, 12, dim, 0.0f);
        /* Up to two rows, cut on a character boundary at what has been typed so far. */
        char typed[400];
        snprintf(typed, sizeof typed, "%s", line_text);
        int count = 0;
        char *p = typed;
        while (*p && count < shown) {
            unsigned char c = (unsigned char)*p;
            p += c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
            count++;
        }
        *p = '\0';
        float max_w = (float)(cols - 3) * cw;
        int lines = ui_text_wrapped(typed, TERM_X + 2.0f * cw, TERM_Y + 12.0f * lh, TERM_SCALE, ink, max_w, 2,
                                    UI_ALIGN_LEFT);
        /* The cursor after the last row's text. */
        cursor_row = 12 + (lines > 1 ? 1 : 0);
        const char *last = typed;
        if (lines > 1) {
            /* Where the second row starts: the first row is what fits, on a space. */
            const char *q = typed, *cut = typed;
            while (*q) {
                const char *word_end = q;
                while (*word_end && *word_end != ' ')
                    word_end++;
                char probe[400];
                snprintf(probe, sizeof probe, "%.*s", (int)(word_end - typed), typed);
                if (ui_text_width(probe, TERM_SCALE) > max_w)
                    break;
                cut = *word_end ? word_end + 1 : word_end;
                q = cut;
                if (!*word_end)
                    break;
            }
            last = cut;
        }
        cursor_col = 2 + (int)(ui_text_width(last, TERM_SCALE) / cw + 0.5f);
        if (cursor_col > cols - 1)
            cursor_col = cols - 1;
    } else {
        term_text("aqua@3ds:~$", 0, 12, dim, 0.0f);
    }
    /* The block cursor, blinking (on while the music is loud enough to hear). */
    if ((app->frame / 30u) % 2u == 0u || !app_animations(app))
        ui_rect(TERM_X + (float)cursor_col * cw, TERM_Y + (float)cursor_row * lh + 2.0f, cw - 1.0f, lh - 3.0f,
                alpha_f(theme_mix(ink, bg, 0.15f), alpha));
    ui_set_font(UI_FONT_SYSTEM);

    if (dark)
        for (float y = 0.0f; y < SCREEN_H; y += 3.0f)
            ui_rect(0.0f, y, TOP_W, 1.0f, UI_RGBA(0, 0, 0, (uint8_t)(40.0f * alpha)));
}

/* ==== Blocks ============================================================================== */

/*
 * Blocks: a falling-blocks game playing itself (blocks.c) to the music, in the
 * well in the middle, with the seven pieces in their usual colours. Pieces fall
 * faster when it is loud and drop on beats once they are in place; full rows
 * flash and go. Beside the well, the next piece and the rows cleared; on the
 * other side the cover, the song and the lyric line. Light: a pale room around
 * a white well; dark: a night-blue one around a black well.
 */
#define BLOCK_CELL 10.0f
#define BLOCK_WELL_X 150.0f
#define BLOCK_WELL_Y 31.0f

static uint32_t block_colour(int kind)
{
    static const uint32_t k_colours[BLOCK_KINDS] = {
        0,
        UI_RGBA(0x00, 0xF0, 0xF0, 0xFF), /* I: cyan */
        UI_RGBA(0xF0, 0xF0, 0x00, 0xFF), /* O: yellow */
        UI_RGBA(0xA0, 0x00, 0xF0, 0xFF), /* T: purple */
        UI_RGBA(0x00, 0xF0, 0x00, 0xFF), /* S: green */
        UI_RGBA(0xF0, 0x00, 0x00, 0xFF), /* Z: red */
        UI_RGBA(0x00, 0x00, 0xF0, 0xFF), /* J: blue */
        UI_RGBA(0xF0, 0xA0, 0x00, 0xFF), /* L: orange */
    };
    return kind > 0 && kind < BLOCK_KINDS ? k_colours[kind] : COL_WHITE;
}

/* One block: its colour with a lit top and left edge and a shaded bottom and right one. */
static void draw_block(float x, float y, float s, uint32_t colour, float alpha)
{
    float e = s * 0.15f;
    ui_rect(x, y, s, s, alpha_f(theme_mix(colour, rgb(0, 0, 0), 0.45f), alpha));
    ui_rect(x, y, s - e, s - e, alpha_f(theme_mix(colour, COL_WHITE, 0.55f), alpha));
    ui_rect(x + e, y + e, s - 2.0f * e, s - 2.0f * e, alpha_f(colour, alpha));
}

static void draw_piece_at(int kind, int rot, float x, float y, float s, float alpha)
{
    for (int cy = 0; cy < 4; cy++)
        for (int cx = 0; cx < 4; cx++)
            if (blocks_shape(kind, rot, cx, cy))
                draw_block(x + (float)cx * s, y + (float)cy * s, s, block_colour(kind), alpha);
}

/* A piece centred on (cx, cy), whatever its shape. */
static void draw_piece_centred(int kind, float cx, float cy, float s, float alpha)
{
    int x0 = 4, x1 = -1, y0 = 4, y1 = -1;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            if (blocks_shape(kind, 0, x, y)) {
                x0 = x < x0 ? x : x0;
                x1 = x > x1 ? x : x1;
                y0 = y < y0 ? y : y0;
                y1 = y > y1 ? y : y1;
            }
    if (x1 < 0)
        return;
    draw_piece_at(kind, 0, cx - ((float)(x0 + x1 + 1) * 0.5f) * s, cy - ((float)(y0 + y1 + 1) * 0.5f) * s, s, alpha);
}

static void draw_blocks(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    const BlocksGame *g = &app->blocks;
    const Spectrum *sp = &app->spectrum;
    uint32_t room_top = dark ? rgb(0x10, 0x12, 0x2A) : rgb(0xE4, 0xEA, 0xF6);
    uint32_t room_bottom = dark ? rgb(0x06, 0x07, 0x14) : rgb(0xC8, 0xD2, 0xE8);
    uint32_t well = dark ? rgb(0x02, 0x03, 0x08) : rgb(0xFB, 0xFC, 0xFF);
    uint32_t edge = dark ? rgb(0x5A, 0x62, 0x9A) : rgb(0x7C, 0x88, 0xB0);
    uint32_t ink = dark ? COL_WHITE : rgb(0x1C, 0x24, 0x44);
    uint32_t muted = dark ? rgb(0x9A, 0xA2, 0xC8) : rgb(0x5A, 0x64, 0x88);
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, alpha_f(room_top, alpha), alpha_f(room_bottom, alpha));

    /* The well, bumped down a little when a piece lands. */
    float bump = g->landed < 8 ? 1.5f * (1.0f - (float)g->landed / 8.0f) : 0.0f;
    float wx = BLOCK_WELL_X, wy = BLOCK_WELL_Y + floorf(bump), ww = BLOCK_CELL * BLOCKS_W,
          wh = BLOCK_CELL * (BLOCKS_H - BLOCKS_HIDDEN);
    uint32_t rim = theme_mix(edge, COL_WHITE, clampf01(sp->beat) * 0.5f);
    ui_rect(wx - 4.0f, wy - 4.0f, ww + 8.0f, wh + 8.0f, alpha_f(rim, alpha));
    ui_rect(wx - 2.0f, wy - 2.0f, ww + 4.0f, wh + 4.0f, alpha_f(theme_mix(edge, rgb(0, 0, 0), 0.4f), alpha));
    ui_rect(wx, wy, ww, wh, alpha_f(well, alpha));
    /* Its grid, brighter with the bass. */
    uint32_t grid = alpha_f(theme_mix(well, edge, 0.18f + 0.22f * clampf01(app->vis_bass)), alpha);
    for (int x = 1; x < BLOCKS_W; x++)
        ui_rect(wx + (float)x * BLOCK_CELL, wy, 1.0f, wh, grid);
    for (int y = 1; y < BLOCKS_H - BLOCKS_HIDDEN; y++)
        ui_rect(wx, wy + (float)y * BLOCK_CELL, ww, 1.0f, grid);

    /* The stack (greyed from the bottom up as a lost game ends). */
    int grey_from = BLOCKS_H;
    if (g->over_timer > 0)
        grey_from = BLOCKS_H - (int)((float)(BLOCKS_OVER_FRAMES - g->over_timer) / (BLOCKS_OVER_FRAMES * 0.6f) * BLOCKS_H);
    bool emptying = g->over_timer > 0 && g->over_timer < BLOCKS_OVER_FRAMES * 0.4f;
    for (int y = BLOCKS_HIDDEN; y < BLOCKS_H; y++) {
        bool flashing = false;
        for (int i = 0; i < g->clear_count; i++)
            flashing |= g->clear_timer > 0 && g->clearing[i] == y;
        float by = wy + (float)(y - BLOCKS_HIDDEN) * BLOCK_CELL;
        if (emptying)
            continue;
        if (flashing) {
            /* Full rows flash white, then shrink away to the middle. */
            float k = (float)g->clear_timer / (float)BLOCKS_CLEAR_FRAMES;
            float shrink = k < 0.5f ? (1.0f - k * 2.0f) : 0.0f;
            bool on = (g->clear_timer / 4) % 2 == 0;
            for (int x = 0; x < BLOCKS_W; x++)
                draw_block(wx + (float)x * BLOCK_CELL, by, BLOCK_CELL,
                           on ? COL_WHITE : block_colour(g->cells[y][x]), alpha);
            if (shrink > 0.0f)
                ui_rect(wx + ww * 0.5f * (1.0f - shrink), by, ww * shrink, BLOCK_CELL, alpha_f(well, alpha));
            continue;
        }
        for (int x = 0; x < BLOCKS_W; x++) {
            if (y >= grey_from)
                draw_block(wx + (float)x * BLOCK_CELL, by, BLOCK_CELL, rgb(0x8A, 0x8E, 0x9C), alpha);
            else if (g->cells[y][x])
                draw_block(wx + (float)x * BLOCK_CELL, by, BLOCK_CELL, block_colour(g->cells[y][x]), alpha);
        }
    }
    /* The falling piece, and where it will land (outlined). */
    if (g->falling) {
        int land = blocks_landing_y(g);
        uint32_t colour = block_colour(g->piece);
        for (int cy = 0; cy < 4; cy++)
            for (int cx = 0; cx < 4; cx++) {
                if (!blocks_shape(g->piece, g->rot, cx, cy))
                    continue;
                int gx = g->x + cx, gy = land + cy;
                if (gy >= BLOCKS_HIDDEN && land > g->y) {
                    float bx = wx + (float)gx * BLOCK_CELL, by = wy + (float)(gy - BLOCKS_HIDDEN) * BLOCK_CELL;
                    round_outline(bx + 1.0f, by + 1.0f, BLOCK_CELL - 2.0f, BLOCK_CELL - 2.0f, 1.0f, 1.0f,
                                  alpha_f(colour, 0.55f * alpha));
                }
                gy = g->y + cy;
                if (gy >= BLOCKS_HIDDEN)
                    draw_block(wx + (float)gx * BLOCK_CELL, wy + (float)(gy - BLOCKS_HIDDEN) * BLOCK_CELL, BLOCK_CELL,
                               colour, alpha);
            }
    }

    /* Left: the next piece and the rows cleared. */
    ui_text("NEXT", 72.0f, 32.0f, TEXT_SMALL, alpha_f(muted, alpha), UI_ALIGN_CENTER, 0.0f);
    ui_round_rect(32.0f, 52.0f, 80.0f, 56.0f, 6.0f, alpha_f(theme_mix(edge, rgb(0, 0, 0), 0.2f), alpha));
    ui_round_rect(34.0f, 54.0f, 76.0f, 52.0f, 5.0f, alpha_f(well, alpha));
    if (g->over_timer <= 0)
        draw_piece_centred(g->next, 72.0f, 80.0f, BLOCK_CELL, alpha);
    char lines[16];
    snprintf(lines, sizeof lines, "%d", g->lines);
    ui_text("LINES", 72.0f, 124.0f, TEXT_SMALL, alpha_f(muted, alpha), UI_ALIGN_CENTER, 0.0f);
    ui_text(lines, 72.0f, 142.0f, 0.9f, alpha_f(ink, alpha), UI_ALIGN_CENTER, 0.0f);
    snprintf(lines, sizeof lines, "%d", g->lines / 10 + 1);
    ui_text("LEVEL", 72.0f, 178.0f, TEXT_SMALL, alpha_f(muted, alpha), UI_ALIGN_CENTER, 0.0f);
    ui_text(lines, 72.0f, 196.0f, 0.9f, alpha_f(ink, alpha), UI_ALIGN_CENTER, 0.0f);

    /* Right: the cover, the song, the lyric line. */
    const float rx = 268.0f, rw = 120.0f, cs = 64.0f;
    ui_rect(rx + (rw - cs) * 0.5f - 2.0f, 30.0f, cs + 4.0f, cs + 4.0f, alpha_f(edge, alpha));
    if (app->cover_shown)
        ui_cover_draw(rx + (rw - cs) * 0.5f, 32.0f, cs);
    else
        draw_piece_centred(BLOCK_T, rx + rw * 0.5f, 32.0f + cs * 0.5f, 12.0f, alpha);
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    float y = fitted(track->title, rx + rw * 0.5f, 104.0f, 0.62f, 0.45f, rw, 2, UI_ALIGN_CENTER, alpha_f(ink, alpha));
    y = fitted(artist_of(track), rx + rw * 0.5f, y + 2.0f, 0.5f, 0.4f, rw, 1, UI_ALIGN_CENTER, alpha_f(muted, alpha));
    char line_text[400];
    uint32_t begin = 0;
    int line = 0;
    if (current_lyric_line(app, line_text, sizeof line_text, &begin, &line)) {
        /* As many rows as fit above the time bar; smaller when it is long. */
        float ly = fmaxf(y + 10.0f, 150.0f);
        TextFit f = fit_text(line_text, 0.46f, 0.4f, rw, 2);
        int rows = (int)((224.0f - ly) / ui_line_height(f.scale));
        if (rows > 1)
            ui_text_wrapped(line_text, rx + rw * 0.5f, ly, f.scale, alpha_f(ink, alpha), rw, rows, UI_ALIGN_CENTER);
    }
    /* The time along the bottom. */
    ui_rect(rx, 230.0f, rw, 3.0f, alpha_f(theme_mix(edge, well, 0.5f), alpha));
    ui_rect(rx, 230.0f, rw * progress_fraction(app), 3.0f, alpha_f(block_colour(BLOCK_I), alpha));
}

/* ==== Rainy Window ======================================================================== */

/*
 * Rainy Window: a window seen from a room on a rainy day (Light) or night
 * (Dark), all from pictures made beforehand by tools/make_rain_sheet.py from
 * CC0 photos and textures: the view outside out of focus (its lights turned
 * into bokeh), rain falling outside, the tiny drops and mist that stay on the
 * glass, drops that land, run down and leave trails (each drop's picture shows
 * the view where it sits upside down, as a drop does), and the window itself:
 * the wall, the reveals, a painted frame and an oak sill with the cover as a
 * photo on it. The whole scene drifts very slowly, like a camera held by hand,
 * with the view outside moving further (it is far away).
 */
/* Parts of the pictures (see the tool). */
#define RAIN_SKY_CX   200.0f /* the view's centre and size on the screen */
#define RAIN_SKY_CY   108.0f
#define RAIN_SKY_W    440.0f
#define RAIN_SKY_H    236.0f
#define RAIN_PHOTO_X  404    /* rain.png: a photo's frame, 104 x 124, its picture at (10, 10), 84 x 84 */
#define RAIN_STREAK_X 404    /* rain_glass.png: falling rain, 8 x 64 at (404, 0) and 8 x 48 at (412, 0) */
#define RAIN_TRAIL_X  424    /* rain_glass.png: wet trails, 16 x 96 at (424, 0) and (440, 0) */
#define RAIN_CAMERA_ZOOM 1.06f

/* A scene of 400 x 240 placed at (ox, oy), k times its size (the screen, or a preview in the picker). */
typedef struct {
    float ox, oy, k;
} RainView;

static void rain_put(const RainView *v, UiSprite sheet, int sx, int sy, int sw, int sh, float cx, float cy, float w,
                     float h, uint32_t tint)
{
    ui_sprite_part(sheet, sx, sy, sw, sh, v->ox + cx * v->k, v->oy + cy * v->k, w * v->k, h * v->k, 0.0f, false, tint,
                   0.0f);
}

/* A drop of radius r: the cell of its place, round or running. */
static void rain_drop(const RainView *v, bool dark, float x, float y, float r, bool running, float alpha)
{
    if (alpha <= 0.02f || r <= 0.2f)
        return;
    int col = (int)((x - RAIN_GLASS_L) / ((RAIN_GLASS_R - RAIN_GLASS_L) / 16.0f));
    int row = (int)((y - RAIN_GLASS_T) / ((RAIN_GLASS_B - RAIN_GLASS_T) / 4.0f));
    col = col < 0 ? 0 : col > 15 ? 15 : col;
    row = row < 0 ? 0 : row > 3 ? 3 : row;
    float size = r * 2.5f; /* the drop fills 0.8 of its cell */
    rain_put(v, UI_SPRITE_RAIN_DROPS, col * 32, (dark ? 256 : 0) + (row + (running ? 4 : 0)) * 32, 32, 32, x, y,
             size, size, alpha_f(COL_WHITE, alpha));
}

/* A drop's wet trail, from its top down to where the drop is. */
static void rain_trail(const RainView *v, bool dark, float x, float top, float bottom, float r, float wet, int which)
{
    float len = bottom - top;
    if (wet <= 0.02f || len < 3.0f)
        return;
    uint32_t tint = dark ? rgb(0xB0, 0xC0, 0xE8) : COL_WHITE;
    rain_put(v, UI_SPRITE_RAIN_GLASS, RAIN_TRAIL_X + (which & 1) * 16, 0, 16, 96, x, top + len * 0.5f,
             fmaxf(3.0f, r * 1.3f), len, alpha_f(tint, (dark ? 0.55f : 0.7f) * wet * clampf01(len / 20.0f)));
}

/* Everything inside the window frame: the view (moved by parallax), rain outside, and what is on the glass. */
static void rain_scene(const App *app, const RainView *v, float par_x, float par_y, bool thumb)
{
    bool dark = vis_dark(app);
    float t = app_animations(app) ? (float)app->frame / 60.0f : 0.0f;
    /* The view. On the screen all of it, moving smoothly behind the frame (which hides its edges); in the picker
     * only the part behind the glass, so nothing sticks out of the preview. */
    float gw = RAIN_GLASS_R - RAIN_GLASS_L, gh = RAIN_GLASS_B - RAIN_GLASS_T;
    if (!thumb)
        rain_put(v, UI_SPRITE_RAIN_SKY, 0, dark ? 256 : 0, 512, 256, RAIN_SKY_CX + par_x, RAIN_SKY_CY + par_y,
                 RAIN_SKY_W, RAIN_SKY_H, COL_WHITE);
    float u0 = (RAIN_GLASS_L - par_x - (RAIN_SKY_CX - RAIN_SKY_W * 0.5f)) / RAIN_SKY_W * 512.0f;
    float v0 = (RAIN_GLASS_T - par_y - (RAIN_SKY_CY - RAIN_SKY_H * 0.5f)) / RAIN_SKY_H * 256.0f;
    if (thumb)
        rain_put(v, UI_SPRITE_RAIN_SKY, (int)(u0 + 0.5f), (dark ? 256 : 0) + (int)(v0 + 0.5f),
                 (int)(gw / RAIN_SKY_W * 512.0f + 0.5f), (int)(gh / RAIN_SKY_H * 256.0f + 0.5f),
                 (RAIN_GLASS_L + RAIN_GLASS_R) * 0.5f, (RAIN_GLASS_T + RAIN_GLASS_B) * 0.5f, gw, gh, COL_WHITE);
    /* Rain falling outside, slanting with the wind. */
    uint32_t rain = alpha_f(dark ? rgb(0xC8, 0xD0, 0xF0) : COL_WHITE, dark ? 0.30f : 0.38f);
    int count = thumb ? 12 : 12 + (int)(clampf01(app->vis_level * 1.4f) * 28.0f);
    float wind = thumb ? 0.12f : app_rain_wind(app);
    for (int i = 0; i < count && i < 40; i++) {
        VisParticle fake;
        const VisParticle *p = &app->particles[i];
        if (thumb) { /* in the picker the particles belong to whatever is showing: made from the number */
            fake.size = cell_hash(i, 1, 77);
            fake.x = 40.0f + cell_hash(i, 2, 77) * 330.0f;
            fake.y = fmodf(cell_hash(i, 3, 77) * 300.0f + t * 260.0f, 300.0f) - 50.0f;
            p = &fake;
        }
        bool long_one = p->size > 0.5f;
        float len = (long_one ? 44.0f : 30.0f) * (0.7f + p->size * 0.5f);
        float x = p->x + par_x * 0.6f, y = p->y;
        if (y - len * 0.5f < RAIN_GLASS_T || y + len * 0.5f > RAIN_GLASS_B || x < RAIN_GLASS_L + 4.0f ||
            x > RAIN_GLASS_R - 4.0f)
            continue; /* only behind the glass */
        ui_sprite_part(UI_SPRITE_RAIN_GLASS, RAIN_STREAK_X + (long_one ? 0 : 8), 0, 8, long_one ? 64 : 48,
                       v->ox + x * v->k, v->oy + y * v->k, (2.0f + p->size * 1.5f) * v->k, len * v->k, -atanf(wind),
                       false, rain, 0.0f);
    }
    /* The tiny drops and mist that stay on the glass. */
    rain_put(v, UI_SPRITE_RAIN_GLASS, (int)RAIN_GLASS_L, (dark ? 256 : 0) + (int)RAIN_GLASS_T, (int)gw, (int)gh,
             (RAIN_GLASS_L + RAIN_GLASS_R) * 0.5f, (RAIN_GLASS_T + RAIN_GLASS_B) * 0.5f, gw, gh, COL_WHITE);
    /* Trails, then the drops. */
    if (thumb) { /* a still set of drops, one running down over and over */
        for (int i = 0; i < 16; i++) {
            float x = RAIN_GLASS_L + 8.0f + cell_hash(i, 4, 77) * (gw - 16.0f);
            float y = RAIN_GLASS_T + 8.0f + cell_hash(i, 5, 77) * (gh - 24.0f);
            float r = 2.0f + cell_hash(i, 6, 77) * cell_hash(i, 7, 77) * 5.0f;
            if (x + r > RAIN_BAR_L - 1.0f && x - r < RAIN_BAR_R + 1.0f)
                continue;
            rain_drop(v, dark, x, y, r, false, 1.0f);
        }
        float run = RAIN_GLASS_T + 10.0f + fmodf(t * 22.0f, gh - 22.0f);
        rain_trail(v, dark, 280.0f, RAIN_GLASS_T + 10.0f, run, 5.0f, 1.0f, 0);
        rain_drop(v, dark, 280.0f, run, 5.0f, true, 1.0f);
        return;
    }
    for (int i = 0; i < RAIN_DROPS; i++) {
        const RainDrop *d = &app->rain[i];
        if (d->state != RAIN_FREE)
            rain_trail(v, dark, d->x, d->trail_top, d->trail_bottom, d->r, d->trail, i);
    }
    for (int i = 0; i < RAIN_DROPS; i++) {
        const RainDrop *d = &app->rain[i];
        if (d->state == RAIN_FREE)
            continue;
        /* Spreading out as it lands, shrinking as it goes. */
        float s = clampf01(d->shown);
        float grow = s * s * (3.0f - 2.0f * s);
        float r = d->r * (d->state == RAIN_SIT ? 0.55f + 0.45f * grow : 0.35f + 0.65f * grow);
        rain_drop(v, dark, d->x, d->y, r, d->state == RAIN_RUN, d->state == RAIN_SIT ? 0.3f + 0.7f * grow : grow);
    }
}

/* The window: the wall, frame and sill (with the glass left clear) over the scene. */
static void rain_window(const App *app, const RainView *v)
{
    rain_put(v, UI_SPRITE_RAIN, 0, vis_dark(app) ? 256 : 0, 400, 240, 200.0f, 120.0f, 400.0f, 240.0f, COL_WHITE);
}

/* A lyric line on the glass, centred around y 100, with a soft shadow. */
static void rain_lyric(const char *text, float a, float dy, uint32_t ink, bool dark, float alpha)
{
    if (a <= 0.01f)
        return;
    TextFit f = fit_text(text, 0.74f, 0.5f, 320.0f, 2);
    float ly = 100.0f - f.height * 0.5f + dy;
    ui_text_wrapped(text, 201.0f, ly + 1.0f, f.scale,
                    alpha_f(dark ? UI_RGBA(0, 0, 0, 0xB0) : UI_RGBA(0xFF, 0xFF, 0xFF, 0xB0), alpha * a), 320.0f,
                    f.lines, UI_ALIGN_CENTER);
    ui_text_wrapped(text, 200.0f, ly, f.scale, alpha_f(ink, alpha * a), 320.0f, f.lines, UI_ALIGN_CENTER);
}

/*
 * The lyric line on the glass, centred around y 100 + dy. When a line starts, the one before fades out rising a
 * little, then the new one fades in rising into place; at a break it fades away.
 */
static void glass_lyrics(const App *app, float dy, uint32_t ink, bool dark, float alpha)
{
    if (!has_synced_lyrics(app))
        return;
    const Lyrics *l = &app->lyrics;
    uint32_t now = app_lyrics_time(app);
    int line = lyrics_line_at(l, now);
    if (line < 0)
        return;
    bool anim = app_animations(app);
    float age = (float)(now - l->lines[line].begin);
    float gone = anim ? clampf01(age / 260.0f) : 1.0f;
    float in = anim ? clampf01((age - 200.0f) / 450.0f) : 1.0f;
    in = in * in * (3.0f - 2.0f * in);
    float out = 1.0f;
    if (line + 1 < l->line_count && app->lyric_box[line + 1].gap_before && now > l->lines[line].end)
        out = anim ? 1.0f - clampf01((float)(now - l->lines[line].end) / 500.0f) : 0.0f;
    static char text[400];
    if (gone < 1.0f && line > 0 && !app->lyric_box[line].gap_before && lyric_line_text(app, line - 1, text, sizeof text))
        rain_lyric(text, 1.0f - gone, dy - 6.0f * gone, ink, dark, alpha);
    if (out > 0.0f && lyric_line_text(app, line, text, sizeof text))
        rain_lyric(text, in * out, dy + 8.0f * (1.0f - in) - 4.0f * (1.0f - out), ink, dark, alpha);
}

static void draw_rain(const App *app, float alpha)
{
    bool dark = vis_dark(app);
    /* The camera drifts slowly, a few pixels, like a camera held by hand; the scene is drawn a little bigger so its
     * edges never show. The view outside moves further the other way: it is far away. */
    float t = app_animations(app) ? (float)app->frame / 60.0f : 0.0f;
    float cam_x = sinf(t * 0.23f) * 4.0f + sinf(t * 0.091f + 1.3f) * 2.5f;
    float cam_y = sinf(t * 0.19f + 0.7f) * 2.2f + sinf(t * 0.067f) * 1.4f;
    ui_view_begin(200.0f - 200.0f * RAIN_CAMERA_ZOOM + cam_x, 120.0f - 120.0f * RAIN_CAMERA_ZOOM + cam_y,
                  RAIN_CAMERA_ZOOM);
    RainView v = { 0.0f, 0.0f, 1.0f };
    /* In 3D the view outside is far away, the rain before it, the drops on the glass and the photo in the room. */
    rain_scene(app, &v, -cam_x * 1.8f + ui_eye() * 6.0f, -cam_y * 1.8f, false);
    rain_window(app, &v);

    /* The cover as a photo standing on the sill, leaning a little; dimmer at night. */
    uint32_t paper = dark ? rgb(0x7A, 0x84, 0xA4) : COL_WHITE;
    const float pw = 56.0f, ph = pw * 124.0f / 104.0f, angle = -0.06f;
    float pcx = 346.0f - ui_eye() * 2.5f, pcy = 214.0f - ph * 0.5f;
    ui_sprite_part(UI_SPRITE_RAIN, RAIN_PHOTO_X, 0, 104, 124, pcx, pcy, pw, ph, angle, false, alpha_f(paper, alpha),
                   0.0f);
    float k = pw / 104.0f, pic = 84.0f * k;
    float ox = (2.0f + 10.0f + 42.0f - 52.0f) * k, oy = (2.0f + 10.0f + 42.0f - 62.0f) * k;
    float ccx = pcx + ox * cosf(angle) - oy * sinf(angle), ccy = pcy + ox * sinf(angle) + oy * cosf(angle);
    if (app->cover_shown)
        ui_cover_draw_rotated(ccx, ccy, pic, angle, alpha_f(paper, alpha), 0.0f);

    /* The song on the glass, low on the left pane, and the lyric line across both. */
    const PlayerTrack *track = player_current(&app->player);
    if (track) {
        uint32_t ink = dark ? COL_WHITE : rgb(0x1E, 0x26, 0x38);
        uint32_t soft = dark ? rgb(0xC4, 0xCC, 0xE4) : rgb(0x3A, 0x44, 0x5C);
        TextFit title = fit_text(track->title, 0.6f, 0.45f, 150.0f, 2);
        TextFit artist = fit_text(artist_of(track), 0.46f, 0.4f, 150.0f, 1);
        float ty = 172.0f - title.height - 2.0f - artist.height;
        for (int i = 0; i < 2; i++) { /* a soft shadow so it reads over the view */
            float o = i == 0 ? 1.0f : 0.0f;
            uint32_t c = i == 0 ? (dark ? UI_RGBA(0, 0, 0, 0xA0) : UI_RGBA(0xFF, 0xFF, 0xFF, 0xA0)) : ink;
            ui_text_wrapped(track->title, 40.0f + o, ty + o, title.scale, alpha_f(c, alpha), 150.0f, title.lines,
                            UI_ALIGN_LEFT);
            ui_text_wrapped(artist_of(track), 40.0f + o, ty + title.height + 2.0f + o, artist.scale,
                            alpha_f(i == 0 ? c : soft, alpha), 150.0f, artist.lines, UI_ALIGN_LEFT);
        }
        ui_depth(-1.5f);
        glass_lyrics(app, 0.0f, ink, dark, alpha);
        ui_pop();
    }
    ui_view_end();
}

/* ==== Okay Hey ============================================================================ */

/*
 * Black and white, like a hand-made lyric video: grungy concrete, faint lyric
 * lines drifting behind, the music's waveform scrolling through the middle,
 * one big word at a time in a brush marker, popping in over a fresh brush
 * stroke, ink splatters on the beats and, on strong ones, a frame or two
 * flashed inverted. Letterbox bars above and below, the song in the lower one.
 */
#define OKAY_TOP 22.0f
#define OKAY_BOTTOM 206.0f
#define OKAY_FONT 0.5f  /* Permanent Marker is built at 64 points (sharp when big): half scale is the size of 32 */

static float okay_noise(unsigned n)
{
    n = (n ^ 61u) ^ (n >> 16);
    n *= 9u;
    n ^= n >> 4;
    n *= 0x27D4EB2Du;
    n ^= n >> 15;
    return (float)(n & 0xFFFFu) / 65535.0f;
}

/* A faint line of lyrics drifting sideways at y, repeated so it fills the width. */
static void okay_drift(const char *s, float y, float scale, float speed, float t, uint32_t color)
{
    float w = ui_text_width(s, scale) + 36.0f;
    if (w < 60.0f)
        return;
    float x = fmodf(t * speed, w);
    if (x > 0.0f)
        x -= w;
    for (; x < 400.0f; x += w)
        ui_text(s, x, y, scale, color, UI_ALIGN_LEFT, 0.0f);
}

static void draw_okay(const App *app, float alpha)
{
    bool anim = app_animations(app);
    bool dark = vis_dark(app);
    float t = anim ? (float)app->frame / 60.0f : 0.0f;
    unsigned tick = anim ? app->frame / 3u : 0u;  /* the grain and jitter move on threes, like film */
    bool inverted = anim && app->okay_flash > 0.5f;
    uint32_t paper = dark ? rgb(0x0B, 0x0B, 0x0B) : rgb(0xF1, 0xEF, 0xEA);
    uint32_t ink = dark ? rgb(0xF6, 0xF6, 0xF6) : rgb(0x10, 0x10, 0x10);
    if (inverted) {
        uint32_t s = paper;
        paper = ink;
        ink = s;
    }
    float level = app->vis_level;
    float shake = anim ? app->okay_shake : 0.0f;
    float sx = (okay_noise(tick * 2u + 1u) - 0.5f) * 6.0f * shake;
    float sy = (okay_noise(tick * 2u + 2u) - 0.5f) * 5.0f * shake;

    ui_rect(0.0f, 0.0f, 400.0f, 240.0f, alpha_f(paper, alpha));
    /* The concrete, a little bigger than the screen so its jitter never shows an edge. */
    float jx = (okay_noise(tick + 11u) - 0.5f) * 3.0f + sx, jy = (okay_noise(tick + 23u) - 0.5f) * 3.0f + sy;
    ui_sprite_part(UI_SPRITE_OKAY, 0, 0, 400, 240, 200.0f + jx, 120.0f + jy, 412.0f, 248.0f, 0.0f, false,
                   alpha_f(ink, alpha * (0.2f + 0.08f * level + 0.04f * okay_noise(tick + 5u))), 1.0f);
    ui_sprite_part(UI_SPRITE_OKAY, 128, 384, 128, 128, 200.0f + (okay_noise(tick + 7u) - 0.5f) * 40.0f, 120.0f,
                   420.0f, 260.0f, 0.0f, okay_noise(tick + 9u) > 0.5f, alpha_f(ink, alpha * 0.07f), 1.0f);

    /* Lines of lyrics (or the song) drifting behind, faint. */
    ui_set_font(UI_FONT_MARKER);
    {
        static char rows[4][200];
        int count = 0;
        if (has_synced_lyrics(app)) {
            const Lyrics *l = &app->lyrics;
            int line = lyrics_line_at(l, app_lyrics_time(app));
            if (line < 0)
                line = 0;
            for (int i = -1; i <= 2 && count < 4; i++)
                if (line + i >= 0 && line + i < l->line_count &&
                    lyric_line_text(app, line + i, rows[count], sizeof rows[count]))
                    count++;
        }
        const PlayerTrack *track = player_current(&app->player);
        if (count == 0 && track) {
            snprintf(rows[0], sizeof rows[0], "%s", track->title);
            snprintf(rows[1], sizeof rows[1], "%s", artist_of(track));
            count = 2;
        }
        static const float ys[4] = { 30.0f, 68.0f, 140.0f, 176.0f };
        for (int r = 0; r < 4 && count > 0; r++) {
            char up[200];
            copy_upper(up, sizeof up, rows[r % count]);
            okay_drift(up, ys[r] + sy * 0.5f, (0.5f + 0.08f * (float)(r & 1)) * OKAY_FONT, (r & 1) ? -14.0f : 10.0f + 4.0f * r,
                       t, alpha_f(ink, alpha * 0.08f));
        }
    }

    /* The waveform scrolling right to left, newest at the right edge: mirrored bars around the middle. */
    for (int i = 0; i < OKAY_WAVE; i++) {
        float v = app->okay_wave[(app->okay_head + 1 + i) % OKAY_WAVE];
        float hh = 1.0f + v * v * 84.0f;
        float x = 2.5f + (float)i * 4.0f;
        float a = (0.05f + 0.3f * v) * (0.4f + 0.6f * (float)i / (float)OKAY_WAVE);  /* older bars fade to the left */
        ui_rect(x, 116.0f - hh + sy, 1.5f, hh * 2.0f, alpha_f(ink, alpha * a));
    }
    ui_rect(0.0f, 115.5f + sy, 400.0f, 1.0f, alpha_f(ink, alpha * 0.35f));

    /* Ink splatters thrown on the beats, fading. */
    for (int i = 0; i < 8; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->life <= 0.0f)
            continue;
        int k = (int)p->vx & 3;
        float size = 70.0f * p->size * (1.0f + 0.15f * (1.0f - p->life));
        ui_sprite_part(UI_SPRITE_OKAY, 400 + (k & 1) * 56, (k >> 1) * 56, 56, 56, p->x + sx - ui_eye() * 1.5f, p->y + sy, size, size,
                       p->phase, false, alpha_f(ink, alpha * 0.55f * p->life), 1.0f);
    }

    /* The word: a brush stroke sweeps in behind it, then it pops in. */
    char word[64], up[64];
    int key;
    if (app_okay_word(app, word, sizeof word, &key)) {
        copy_upper(up, sizeof up, word);
        float age = anim ? (float)(app->frame - app->okay_word_frame) : 60.0f;
        float w1 = ui_text_width(up, 1.0f);
        float scale = w1 > 0.0f ? fminf(2.3f * OKAY_FONT, 330.0f / w1) : 2.3f * OKAY_FONT;
        float pop = 1.0f + 0.28f * expf(-age / 4.0f);
        float s = scale * pop;
        float lh = ui_line_height(s);
        float cx = 200.0f + sx * 1.6f, cy = 112.0f + sy * 1.6f;
        bool stroke = (key & 1) == 0;  /* every other word sits on a stroke, written in the paper's colour */
        /* Each word (with its stroke) leans its own way, a few degrees. */
        float tilt = (okay_noise((unsigned)key * 7u + 3u) - 0.5f) * 0.2f;
        ui_depth(-4.0f);
        ui_turn_begin(cx, cy, tilt);
        uint32_t word_ink = ink;
        if (stroke) {
            int st = app->okay_stroke & 3;
            float grow = anim ? clampf01(age / 7.0f) : 1.0f;
            grow = 1.0f - (1.0f - grow) * (1.0f - grow);
            float sw = fminf(400.0f, ui_text_width(up, scale) * 1.3f + 40.0f), shh = ui_line_height(scale) * 1.45f;
            int part = (int)(256.0f * grow);
            if (part > 4) {
                float dw = sw * grow;
                ui_sprite_part(UI_SPRITE_OKAY, (st & 1) * 256, 256 + (st >> 1) * 64, part, 64, 200.0f - sw * 0.5f +
                               dw * 0.5f + sx, cy + sy, dw, shh, 0.0f, false, alpha_f(ink, alpha * 0.96f), 1.0f);
            }
            word_ink = paper;
        } else {
            /* A smeared echo trailing the word as it lands. */
            float echo = anim ? expf(-age / 6.0f) : 0.0f;
            if (echo > 0.03f)
                ui_text(up, cx - 14.0f * echo, cy - ui_line_height(s * 1.15f) * 0.5f, s * 1.15f, alpha_f(ink, alpha *
                        0.3f * echo), UI_ALIGN_CENTER, 0.0f);
        }
        float wa = anim ? clampf01(age / 2.0f) : 1.0f;
        ui_text(up, cx, cy - lh * 0.5f, s, alpha_f(word_ink, alpha * wa), UI_ALIGN_CENTER, 0.0f);
        ui_turn_end();
        ui_pop();
    }

    /* Letterbox bars: black, with the song along the bottom and where it's at. */
    uint32_t bar = UI_RGBA(0, 0, 0, 0xFF), bar_ink = rgb(0xF0, 0xF0, 0xF0);
    ui_rect(0.0f, 0.0f, 400.0f, OKAY_TOP, alpha_f(bar, alpha));
    ui_rect(0.0f, OKAY_BOTTOM, 400.0f, 240.0f - OKAY_BOTTOM, alpha_f(bar, alpha));
    const PlayerTrack *track = player_current(&app->player);
    if (track) {
        char both[200], line[200];
        snprintf(both, sizeof both, "%s  /  %s", track->title, artist_of(track));
        copy_upper(line, sizeof line, both);
        float scale = fmaxf(TEXT_FLOOR * OKAY_FONT, fminf(0.5f * OKAY_FONT, 372.0f / fmaxf(1.0f, ui_text_width(line, 1.0f))));
        ui_text(line, 14.0f, 223.0f - ui_line_height(scale) * 0.5f, scale, alpha_f(bar_ink, alpha * 0.9f),
                UI_ALIGN_LEFT, 372.0f);
        uint32_t dur = app_duration_ms(app);
        if (dur > 0) {
            float k = clampf01((float)app_position_ms(app) / (float)dur);
            ui_rect(0.0f, OKAY_BOTTOM, 400.0f * k, 1.5f, alpha_f(bar_ink, alpha * 0.7f));
        }
    }
    ui_set_font(UI_FONT_SYSTEM);
}

/* ==== Themes from the SD card ============================================================= */

/* What formulas in a theme can know about the music and the song (see vistheme.h). */
void vis_music(const App *app, VtMusic *m)
{
    const Spectrum *sp = &app->spectrum;
    const PlayerTrack *track = player_current(&app->player);
    char line[8];
    uint32_t begin = 0;
    int index = 0;
    bool anim = app_animations(app);
    memset(m, 0, sizeof *m);
    m->t = anim ? (float)app->frame / 60.0f : 0.0f;
    m->level = app->vis_level;
    m->bass = app->vis_bass;
    m->beat = anim ? sp->beat : 0.0f;
    m->on_beat = sp->since_beat == 0 && sp->beat > 0.9f;
    m->playing = app_is_playing(app);
    m->anim = anim;
    m->dark = vis_dark(app);
    m->cover = app->cover_shown;
    m->lyrics = has_synced_lyrics(app);
    m->line = current_lyric_line(app, line, sizeof line, &begin, &index);
    m->line_time = m->line ? (anim ? (float)(app_lyrics_time(app) - begin) / 1000.0f : 1000.0f) : 0.0f;
    m->seconds = track ? (float)app_position_ms(app) / 1000.0f : 0.0f;
    m->length = track ? (float)app_duration_ms(app) / 1000.0f : 0.0f;
    m->upcoming = player_upcoming_count(&app->player);
    m->bands = sp->bands;
    m->band_count = SPECTRUM_BANDS;
    m->wave = sp->wave;
    m->wave_count = (int)(sizeof sp->wave / sizeof sp->wave[0]);
}

static uint32_t theme_color(const App *app, const VtColors *list, float pick, float alpha)
{
    const VtColor *c = vistheme_color(list, vis_dark(app), pick);
    uint32_t color = UI_RGBA(c->r, c->g, c->b, 0xFF);
    switch ((VtColorKind)c->kind) {
    case VC_ACCENT:       color = COL_PRIMARY; break;
    case VC_ACCENT_LIGHT: color = COL_PRIMARY_LIGHT; break;
    case VC_COVER1:
    case VC_COVER2:
    case VC_COVER3:       color = app_vis_color(app, c->kind - VC_COVER1); break;
    default:              break;
    }
    return alpha_f(color, alpha * (float)c->a / 255.0f);
}

/* A theme gives text sizes as the height of a line, in pixels. */
static float line_scale(float size)
{
    float line = ui_line_height(1.0f);
    return line > 0.0f && size > 0.0f ? size / line : 0.5f;
}

static float theme_fit(bool pixel, const char *s, float size, float min, float w, int lines, TextFit *f)
{
    if (pixel)
        return pixel_or_font_height(s, w, size);
    float scale = line_scale(size);
    *f = fit_text(s, scale, min > 0.0f ? line_scale(min) : scale * 0.7f, w, lines);
    return f->height;
}

/* Text in a box from x, w wide. `reveal`: how many bytes show so far (typed out). */
static void theme_say(const VtLayer *l, const char *s, const TextFit *f, float x, float y, float w, float size,
                      uint32_t color, int reveal)
{
    if (l->font == VT_FONT_PIXEL) {
        pixel_or_font(s, x, y, w, size, color, reveal);
        return;
    }
    static char part[400];
    int total = (int)strlen(s);
    if (reveal < total && total < (int)sizeof part) {
        while (reveal > 0 && ((unsigned char)s[reveal] & 0xC0) == 0x80)
            reveal--; /* not inside a character */
        memcpy(part, s, (size_t)(reveal > 0 ? reveal : 0));
        part[reveal > 0 ? reveal : 0] = '\0';
        s = part;
    }
    UiAlign align = l->align == VT_ALIGN_CENTER ? UI_ALIGN_CENTER : (l->align == VT_ALIGN_RIGHT ? UI_ALIGN_RIGHT : UI_ALIGN_LEFT);
    float at = align == UI_ALIGN_CENTER ? x + w * 0.5f : (align == UI_ALIGN_RIGHT ? x + w : x);
    if (l->shadow)
        draw_fit(s, f, at, y, w, align, color);
    else if (f->lines > 1)
        ui_text_wrapped(s, at, y, f->scale, color, w, f->lines, align);
    else
        ui_text(s, at, y, f->scale, color, align, w);
}

/* Title, artist and (if the song has timed lyrics) the line being sung, one under the other, centred down the box. */
static void draw_theme_song(const App *app, VtLayer *l, const float *v, float alpha)
{
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    bool pixel = l->font == VT_FONT_PIXEL, lyrics = l->lyric && has_synced_lyrics(app);
    float x = v[VP_X], w = v[VP_W], gap = v[VP_GAP];
    int lines = (int)v[VP_LINES] < 2 ? 1 : 2;
    float title_size = v[VP_SIZE], artist_size = v[VP_ARTIST_SIZE] > 0.0f ? v[VP_ARTIST_SIZE] : title_size * 0.75f;
    float lyric_size = v[VP_LYRIC_SIZE] > 0.0f ? v[VP_LYRIC_SIZE] : title_size * 0.75f;
    TextFit title = { 0 }, artist = { 0 };
    float th = theme_fit(pixel, track->title, title_size, v[VP_MIN], w, lines, &title);
    float ah = theme_fit(pixel, artist_of(track), artist_size, v[VP_ARTIST_MIN], w, 1, &artist);
    float head = th + (pixel ? 4.0f : 2.0f) + ah;

    char words[400];
    uint32_t begin = 0;
    int index = 0;
    bool sung = lyrics && current_lyric_line(app, words, sizeof words, &begin, &index);
    float scale = line_scale(lyric_size), least = v[VP_LYRIC_MIN] > 0.0f ? line_scale(v[VP_LYRIC_MIN]) : scale * 0.7f;
    float room = lyrics ? (pixel ? lyric_size : lyric_size * 1.05f * fmaxf(1.0f, v[VP_LYRIC_LINES])) : 0.0f;
    float lh = !sung ? 0.0f : (pixel ? pixel_or_font_height(words, w, lyric_size) : vis_lyric_height(app, w, room, scale, least));
    l->height = head + (lyrics ? gap + fmaxf(room, lh) : 0.0f);

    /* The block slides gently when the lyric line comes or goes. */
    float target = lh > 0.0f ? gap + lh : 0.0f;
    l->slide = app_animations(app) ? l->slide + (target - l->slide) * 0.15f : target;
    if (fabsf(l->slide - target) < 0.2f)
        l->slide = target;
    float y = v[VP_H] > 0.0f ? v[VP_Y] + (v[VP_H] - head - l->slide) * 0.5f : v[VP_Y];
    if (pixel)
        y = floorf(y);
    theme_say(l, track->title, &title, x, y, w, title_size, theme_color(app, &l->color, v[VP_PICK], alpha), 9999);
    theme_say(l, artist_of(track), &artist, x, y + head - ah, w, artist_size, theme_color(app, &l->color2, v[VP_PICK], alpha), 9999);
    if (!sung)
        return;
    uint32_t ink = theme_color(app, &l->color3, v[VP_PICK], alpha);
    float ly = y + head + gap;
    if (pixel)
        pixel_or_font(words, x, ly, w, lyric_size, ink, l->typed ? typed_out(app, words, begin) : 9999);
    else
        draw_vis_lyric(app, l->align == VT_ALIGN_CENTER ? x + w * 0.5f : x, ly, w, fmaxf(room, lh),
                       l->align == VT_ALIGN_CENTER, scale, least, 1.0f, ink);
}

static void draw_theme_text(const App *app, VtLayer *l, const float *v, float alpha)
{
    const PlayerTrack *track = player_current(&app->player), *next = NULL;
    char text[400];
    uint32_t begin = 0;
    int index = 0, reveal = 9999;
    const char *s = "";
    if (l->say == VT_SAY_NEXT_TITLE || l->say == VT_SAY_NEXT_ARTIST) {
        int which = (int)v[VP_WHICH];
        next = which >= 0 && which < player_upcoming_count(&app->player) ? player_upcoming(&app->player, which) : NULL;
        if (!next)
            return;
    }
    switch ((VtSay)l->say) {
    case VT_SAY_TITLE:       s = track ? track->title : ""; break;
    case VT_SAY_ARTIST:      s = track ? artist_of(track) : ""; break;
    case VT_SAY_ALBUM:       s = track ? track->album : ""; break;
    case VT_SAY_NEXT_TITLE:  s = next->title; break;
    case VT_SAY_NEXT_ARTIST: s = artist_of(next); break;
    case VT_SAY_LYRIC:
        if (!current_lyric_line(app, text, sizeof text, &begin, &index))
            return;
        s = text;
        if (l->typed)
            reveal = typed_out(app, text, begin);
        break;
    case VT_SAY_TIME:
        format_time(text, sizeof text, app_position_ms(app));
        s = text;
        break;
    case VT_SAY_LENGTH:
        format_time(text, sizeof text, app_duration_ms(app));
        s = text;
        break;
    default:                 s = l->words; break;
    }
    if (!s[0])
        return;
    TextFit f = { 0 };
    float h = theme_fit(l->font == VT_FONT_PIXEL, s, v[VP_SIZE], v[VP_MIN], v[VP_W], (int)v[VP_LINES] < 2 ? 1 : 2, &f);
    float y = v[VP_H] > 0.0f ? v[VP_Y] + (v[VP_H] - h) * 0.5f : v[VP_Y];
    l->height = h;
    theme_say(l, s, &f, v[VP_X], l->font == VT_FONT_PIXEL ? floorf(y) : y, v[VP_W], v[VP_SIZE],
              theme_color(app, &l->color, v[VP_PICK], alpha), reveal);
}

static void draw_theme_picture(const App *app, const VisTheme *t, const VtLayer *l, const float *v)
{
    static const UiSprite k_builtin[VT_BUILTIN_COUNT] = { UI_SPRITE_GLOW, UI_SPRITE_FLARE, UI_SPRITE_SMOKE, UI_SPRITE_BUBBLE,
                                                          UI_SPRITE_HEART, UI_SPRITE_SPARK };
    uint32_t color = theme_color(app, &l->color, v[VP_PICK], v[VP_ALPHA]);
    if (l->picture < 0) {
        int which = -1 - l->picture;
        float w = l->has & (1u << VP_W) ? v[VP_W] : 32.0f, h = l->has & (1u << VP_H) ? v[VP_H] : w;
        float tint = l->has & (1u << VP_TINT) ? clampf01(v[VP_TINT]) : (which == VT_BUILTIN_BUBBLE ? 0.0f : 1.0f);
        if (w > 0.0f && h > 0.0f)
            ui_sprite(k_builtin[which], v[VP_X], v[VP_Y], w, h, v[VP_ANGLE], color, tint);
        return;
    }
    const VtPicture *p = vistheme_picture(t, l->picture);
    int sx = 0, sy = 0, sw = p->w, sh = p->h;
    if (l->has & (1u << VP_PART_X)) {
        sx = (int)v[VP_PART_X];
        sy = (int)v[VP_PART_Y];
        sw = (int)v[VP_PART_W];
        sh = (int)v[VP_PART_H];
    }
    if (sx < 0 || sy < 0 || sw <= 0 || sh <= 0 || sw > p->w || sh > p->h || sx > p->w - sw || sy > p->h - sh)
        return;
    /* With only a width or a height, the picture keeps its shape. */
    bool has_w = l->has & (1u << VP_W), has_h = l->has & (1u << VP_H);
    float w = has_w ? v[VP_W] : (has_h ? v[VP_H] * (float)sw / (float)sh : (float)sw);
    float h = has_h ? v[VP_H] : w * (float)sh / (float)sw;
    if (w > 0.0f && h > 0.0f)
        ui_sprite_part((UiSprite)(UI_SPRITE_THEME + l->picture), sx, sy, sw, sh, v[VP_X], v[VP_Y], w, h, v[VP_ANGLE],
                       v[VP_FLIP] != 0.0f, color, clampf01(v[VP_TINT]));
}

static void draw_theme_layer(const App *app, const VisTheme *t, VtLayer *l, float *v)
{
    static const UiFont k_font[6] = { UI_FONT_SYSTEM, UI_FONT_CUTE, UI_FONT_MONO, UI_FONT_MARKER, UI_FONT_SANS, UI_FONT_SYSTEM };
    float alpha = clampf01(v[VP_ALPHA]);
    if (alpha <= 0.0f)
        return;
    if (!(l->has & (1u << VP_W)))
        v[VP_W] = l->type == VT_LINE ? 1.0f : 400.0f - v[VP_X];
    if (!(l->has & (1u << VP_H)) && (l->type == VT_GRADIENT || l->type == VT_BOX))
        v[VP_H] = 240.0f - v[VP_Y];
    if (l->type != VT_LINE && l->type != VT_PICTURE && (v[VP_W] <= 0.0f || v[VP_H] < 0.0f))
        return;
    float x = v[VP_X], y = v[VP_Y], w = v[VP_W], h = v[VP_H];
    uint32_t color = theme_color(app, &l->color, v[VP_PICK], alpha), color2 = theme_color(app, &l->color2, v[VP_PICK], alpha);
    bool turned = l->type != VT_PICTURE && l->type != VT_LINE && l->type != VT_CIRCLE && v[VP_ANGLE] != 0.0f;
    if (turned)
        ui_turn_begin(x + w * 0.5f, y + (l->type == VT_COVER ? w : h) * 0.5f, v[VP_ANGLE]);
    ui_set_font(k_font[l->font % 6]);
    switch ((VtLayerType)l->type) {
    case VT_GRADIENT:
        ui_rect_vgrad(x, y, w, h, color, color2);
        break;
    case VT_BOX:
        if (l->sharp)
            pixel_window(x, y, w, h, theme_color(app, &l->color, v[VP_PICK], 1.0f), alpha);
        else if (v[VP_RADIUS] > 0.0f)
            ui_round_rect_vgrad(x, y, w, h, fminf(v[VP_RADIUS], fminf(w, h) * 0.5f), color, color2);
        else
            ui_rect_vgrad(x, y, w, h, color, color2);
        break;
    case VT_CIRCLE:
        if (v[VP_RADIUS] > 0.0f)
            ui_circle(x, y, v[VP_RADIUS], color);
        break;
    case VT_LINE:
        if (w > 0.0f)
            ui_line(x, y, v[VP_X2], v[VP_Y2], w, color);
        break;
    case VT_PICTURE:
        draw_theme_picture(app, t, l, v);
        break;
    case VT_COVER:
        if (!app->cover_shown) {
            ui_round_rect_vgrad(x, y, w, w, w * 0.08f, color, color2);
            ui_icon_note(x + w * 0.5f, y + w * 0.5f, w * 0.45f, alpha_f(COL_WHITE, alpha * 0.8f));
        } else {
            ui_push(0.0f, 0.0f, alpha);
            if (l->sharp)
                ui_cover_draw_pixel(x, y, w);
            else
                ui_cover_draw(x, y, w);
            ui_pop();
        }
        break;
    case VT_TEXT:
        draw_theme_text(app, l, v, alpha);
        break;
    case VT_LYRIC: {
        float scale = line_scale(v[VP_SIZE]), least = v[VP_MIN] > 0.0f ? line_scale(v[VP_MIN]) : scale * 0.7f;
        float room = h > 0.0f ? h : v[VP_SIZE] * 1.05f * fmaxf(1.0f, v[VP_LINES]);
        float tall = vis_lyric_height(app, w, room, scale, least);
        l->height = tall;
        bool centred = l->align == VT_ALIGN_CENTER;
        if (tall > 0.0f)
            draw_vis_lyric(app, centred ? x + w * 0.5f : x, h > 0.0f ? y + (h - tall) * 0.5f : y, w, room, centred, scale,
                           least, 1.0f, color);
        break;
    }
    case VT_SONG:
        draw_theme_song(app, l, v, alpha);
        break;
    }
    ui_set_font(UI_FONT_SYSTEM);
    if (turned)
        ui_turn_end();
}

static void draw_theme(const App *app)
{
    VisTheme *t = app->vistheme;
    if (!t)
        return;
    /* All its pictures at once, so none has to be read from the SD card in the middle of a song. */
    for (int i = 0; i < vistheme_picture_count(t); i++)
        ui_sprite_prepare((UiSprite)(UI_SPRITE_THEME + i));
    VtMusic music;
    vis_music(app, &music);
    vistheme_frame(t, &music);
    for (int i = 0; i < vistheme_layer_count(t); i++) {
        float v[VP_COUNT];
        VtLayer *l;
        vistheme_begin(t, i);
        while ((l = vistheme_next(t, v)) != NULL) {
            ui_depth(fmaxf(-5.0f, fminf(v[VP_DEPTH], 6.0f))); /* where it lies in 3D; the screen itself if not given */
            draw_theme_layer(app, t, l, v);
            ui_pop();
        }
    }
}

void vis_draw(const App *app, int vis)
{
    switch (vis) {
    case VIS_NOSTALGIC: draw_nostalgic(app, 1.0f); break;
    case VIS_FLOW:      draw_flow(app, 1.0f); break;
    case VIS_BUBBLES:   draw_aero(app, 1.0f); break;
    case VIS_AURORA:    draw_aurora(app, 1.0f); break;
    case VIS_DISC:      draw_disc(app, 1.0f); break;
    case VIS_WII:       draw_wii(app, 1.0f); break;
    case VIS_VAPOR:     draw_vapor(app, 1.0f); break;
    case VIS_3DS:       draw_3ds(app, 1.0f); break;
    case VIS_VINYL:     draw_vinyl(app, 1.0f); break;
    case VIS_MOVIE:     draw_movie(app, 1.0f); break;
    case VIS_MEDIA:     draw_media(app, 1.0f); break;
    case VIS_AMP:       draw_amp(app, 1.0f); break;
    case VIS_GALAXY:    draw_galaxy(app, 1.0f); break;
    case VIS_SIMPLE:    draw_simple(app, 1.0f); break;
    case VIS_PIXEL:     draw_pixel(app, 1.0f); break;
    case VIS_CAT:       ui_set_font(UI_FONT_CUTE); draw_cat(app, 1.0f); ui_set_font(UI_FONT_SYSTEM); break;
    case VIS_TERMINAL:  draw_terminal(app, 1.0f); break;
    case VIS_BLOCKS:    draw_blocks(app, 1.0f); break;
    case VIS_RAIN:      draw_rain(app, 1.0f); break;
    case VIS_OKAY:      draw_okay(app, 1.0f); break;
    case VIS_CUSTOM:    draw_theme(app); break;
    default:            draw_spectrum(app, 1.0f); break;
    }
}

/* ==== Previews for the picker ============================================================= */

/* A grey bar standing for a line of text. */
static void text_bar(float x, float y, float w, float h, uint32_t color)
{
    ui_round_rect(x, y, w, h, h * 0.5f, color);
}

/* A line cut to the columns from left to right, so floors don't spill out of a preview. */
static void clipped_line(float x0, float y0, float x1, float y1, float left, float right, float thick, uint32_t color)
{
    if (x0 > x1) {
        float tx = x0, ty = y0;
        x0 = x1;
        y0 = y1;
        x1 = tx;
        y1 = ty;
    }
    if (x1 < left || x0 > right)
        return;
    if (x0 < left) {
        y0 += (y1 - y0) * (left - x0) / (x1 - x0);
        x0 = left;
    }
    if (x1 > right) {
        y1 -= (y1 - y0) * (x1 - right) / (x1 - x0);
        x1 = right;
    }
    ui_line(x0, y0, x1, y1, thick, color);
}

/* A soft light kept inside a preview (a sprite can't be cut, so it shrinks to fit). */
static void thumb_glow(float cx, float cy, float rx, float ry, uint32_t color, float alpha, float x, float y, float w,
                       float h)
{
    rx = fminf(rx, fminf(cx - x, x + w - cx));
    ry = fminf(ry, fminf(cy - y, y + h - cy));
    if (rx > 1.0f && ry > 1.0f)
        glow(cx, cy, rx, ry, color, alpha);
}

void vis_draw_thumb(const App *app, int vis, float x, float y, float w, float h)
{
    bool dark = vis_dark(app);
    float t = app_animations(app) ? (float)app->frame / 60.0f : 0.0f;
    uint32_t c0 = app_vis_color(app, 0), c1 = app_vis_color(app, 1), c2 = app_vis_color(app, 2);
    uint32_t ink = dark ? COL_WHITE : rgb(0x14, 0x22, 0x3C);
#define X(u) (x + (u) * w)
#define Y(v) (y + (v) * h)
    if (vis >= VIS_CUSTOM) {
        /* A theme: its own picture, or a plain one in the cover's colours. */
        int theme = vis - VIS_CUSTOM;
        ui_rect_vgrad(x, y, w, h, alpha_f(c0, dark ? 0.5f : 0.35f), alpha_f(c1, dark ? 0.3f : 0.6f));
        if (theme < app->theme_count && app->themes[theme].preview) {
            ui_sprite((UiSprite)(UI_SPRITE_PREVIEW + theme), X(0.5f), Y(0.5f), w, h, 0.0f, COL_WHITE, 0.0f);
        } else {
            for (int i = 0; i < 9; i++) {
                float bar = h * (0.12f + 0.16f * (0.5f + 0.5f * sinf(t * 2.2f + (float)i * 0.9f)));
                ui_round_rect(X(0.14f + 0.082f * (float)i), Y(0.42f) - bar, w * 0.055f, bar * 2.0f, 2.0f, alpha_f(ink, 0.55f));
            }
        }
        return;
    }
    switch (vis) {
    case VIS_CLASSIC:
    case VIS_LYRICS: {
        ui_rect_vgrad(x, y, w, h, COL_BG_TOP_HIGH, COL_BG_TOP_LOW);
        for (int i = 0; i < 14; i++) { /* the soft hill along the bottom, kept inside */
            float u = ((float)i + 0.5f) / 14.0f;
            float top = 0.78f + 0.12f * (2.0f * u - 1.0f) * (2.0f * u - 1.0f);
            ui_rect(x + w * (float)i / 14.0f, Y(top), w / 14.0f + 0.5f, h * (1.0f - top), COL_DECOR_SOFT);
        }
        if (vis == VIS_CLASSIC) {
            ui_round_rect(X(0.08f), Y(0.16f), w * 0.84f, h * 0.68f, 6.0f, COL_PANEL_TOP);
            float s = h * 0.5f;
            if (app->cover_shown)
                ui_cover_draw(X(0.13f), Y(0.25f), s);
            else
                ui_round_rect_vgrad(X(0.13f), Y(0.25f), s, s, 4.0f, COL_PRIMARY_LIGHT, COL_PRIMARY);
            text_bar(X(0.5f), Y(0.32f), w * 0.34f, 5.0f, COL_TEXT);
            text_bar(X(0.5f), Y(0.46f), w * 0.24f, 4.0f, COL_TEXT_MUTED);
            text_bar(X(0.5f), Y(0.64f), w * 0.36f, 3.0f, COL_PRIMARY);
        } else {
            text_bar(X(0.1f), Y(0.22f), w * 0.5f, 4.0f, ui_with_alpha(COL_TEXT, 0x60));
            text_bar(X(0.1f), Y(0.4f), w * 0.72f, 7.0f, COL_TEXT);
            text_bar(X(0.1f), Y(0.4f), w * 0.4f, 7.0f, COL_PRIMARY);
            text_bar(X(0.1f), Y(0.6f), w * 0.62f, 5.0f, ui_with_alpha(COL_TEXT, 0x60));
            text_bar(X(0.1f), Y(0.76f), w * 0.4f, 5.0f, ui_with_alpha(COL_TEXT, 0x60));
        }
        break;
    }
    case VIS_NOSTALGIC: {
        ui_rect(x, y, w, h, dark ? rgb(0, 0, 0) : rgb(0xF6, 0xF8, 0xFB));
        float cx = X(0.5f), cy = Y(0.5f);
        for (int k = 5; k >= 0; k--) {
            float r = 6.0f + (float)k * 6.0f;
            float a0 = t * 0.6f + (float)k * 0.4f;
            uint32_t c = hsv((float)k * 0.12f + t * 0.05f, 0.85f, dark ? 1.0f : 0.78f);
            float px = 0.0f, py = 0.0f;
            for (int j = 0; j <= 12; j++) {
                float a = a0 + (float)j * (TAU / 12.0f);
                float rr = r * (1.0f + 0.25f * sinf(a * 3.0f));
                float nx = cx + cosf(a) * rr * 1.4f, ny = cy + sinf(a) * rr;
                if (nx < x || nx > x + w || ny < y || ny > y + h) {
                    nx = nx < x ? x : (nx > x + w ? x + w : nx);
                    ny = ny < y ? y : (ny > y + h ? y + h : ny);
                }
                if (j > 0)
                    ui_line(px, py, nx, ny, 1.4f, alpha_f(c, 1.0f - (float)k * 0.13f));
                px = nx;
                py = ny;
            }
        }
        break;
    }
    case VIS_FLOW: {
        ui_rect_vgrad(x, y, w, h, theme_mix(c0, dark ? VIS_BLACK : COL_WHITE, dark ? 0.4f : 0.5f),
                      theme_mix(c1, dark ? VIS_BLACK : COL_WHITE, dark ? 0.55f : 0.6f));
        thumb_glow(X(0.7f + 0.1f * sinf(t * 0.4f)), Y(0.4f), w * 0.4f, h * 0.45f, c2, 0.6f, x, y, w, h);
        float s = h * 0.62f;
        if (app->cover_shown)
            ui_cover_draw(X(0.07f), Y(0.19f), s);
        else
            ui_round_rect_vgrad(X(0.07f), Y(0.19f), s, s, 4.0f, theme_mix(c0, COL_WHITE, 0.3f), c1);
        text_bar(X(0.55f), Y(0.3f), w * 0.36f, 6.0f, ink);
        text_bar(X(0.55f), Y(0.46f), w * 0.26f, 4.0f, alpha_f(ink, 0.7f));
        text_bar(X(0.55f), Y(0.62f), w * 0.32f, 4.0f, alpha_f(ink, 0.5f));
        break;
    }
    case VIS_BUBBLES: {
        ui_rect_vgrad(x, y, w, h, dark ? rgb(0x01, 0x10, 0x2C) : rgb(0x0B, 0x6A, 0xCC),
                      dark ? rgb(0x08, 0x58, 0x72) : rgb(0xBF, 0xEC, 0xFF));
        thumb_glow(X(0.25f), Y(0.3f), w * 0.5f, h * 0.6f, dark ? rgb(0x4C, 0xC8, 0xFF) : COL_WHITE, 0.6f, x, y, w, h);
        float px = x, py = Y(0.55f);
        for (int i = 1; i <= 12; i++) {
            float nx = x + w * (float)i / 12.0f, ny = Y(0.55f) + sinf((float)i * 0.6f + t) * h * 0.1f;
            ui_quad_grad(px, py - 6.0f, alpha_f(COL_WHITE, 0.0f), nx, ny - 6.0f, alpha_f(COL_WHITE, 0.0f), nx, ny,
                         alpha_f(COL_WHITE, 0.35f), px, py, alpha_f(COL_WHITE, 0.35f));
            ui_quad_grad(px, py, alpha_f(COL_WHITE, 0.35f), nx, ny, alpha_f(COL_WHITE, 0.35f), nx, ny + 6.0f,
                         alpha_f(COL_WHITE, 0.0f), px, py + 6.0f, alpha_f(COL_WHITE, 0.0f));
            px = nx;
            py = ny;
        }
        static const float bubbles[4][3] = { { 0.22f, 0.45f, 22 }, { 0.62f, 0.3f, 16 }, { 0.8f, 0.6f, 26 }, { 0.42f, 0.7f, 12 } };
        for (int i = 0; i < 4; i++) {
            float by = Y(bubbles[i][1]) - fmodf(t * 6.0f + (float)i * 9.0f, 10.0f);
            ui_sprite(UI_SPRITE_BUBBLE, X(bubbles[i][0]), by, bubbles[i][2], bubbles[i][2], 0.0f, COL_WHITE, 0.0f);
        }
        ui_round_rect(X(0.05f), Y(0.78f), w * 0.9f, h * 0.17f, 4.0f, alpha_f(COL_WHITE, dark ? 0.2f : 0.45f));
        break;
    }
    case VIS_SPECTRUM: {
        ui_rect(x, y, w, h, dark ? rgb(0x08, 0x09, 0x0C) : rgb(0xF2, 0xF3, 0xF6));
        uint32_t bar = dark ? theme_mix(c0, COL_WHITE, 0.12f) : theme_mix(c0, rgb(0x10, 0x14, 0x1C), 0.3f);
        const int n = 16;
        float bw = (w - 12.0f) / (float)n;
        for (int b = 0; b < n; b++) {
            float v = 0.3f + 0.3f * sinf((float)b * 0.7f + t * 2.0f) + 0.25f * sinf((float)b * 0.23f - t);
            float bh = 4.0f + clampf01(v) * h * 0.42f;
            ui_rect(x + 6.0f + (float)b * bw + 1.0f, Y(0.6f) - bh, bw - 2.0f, bh, bar);
        }
        float s = h * 0.24f;
        if (app->cover_shown)
            ui_cover_draw(x + 6.0f, Y(0.68f), s);
        else
            ui_rect(x + 6.0f, Y(0.68f), s, s, bar);
        text_bar(x + 10.0f + s, Y(0.7f), w * 0.44f, 6.0f, ink);
        text_bar(x + 10.0f + s, Y(0.82f), w * 0.26f, 4.0f, alpha_f(ink, 0.6f));
        break;
    }
    case VIS_AURORA: {
        ui_rect_vgrad(x, y, w, h, dark ? rgb(0x02, 0x06, 0x12) : rgb(0xF4, 0xFA, 0xFF),
                      dark ? rgb(0x08, 0x1E, 0x38) : rgb(0xBC, 0xDD, 0xF6));
        uint32_t cols[3] = { rgb(0x3C, 0xF0, 0xA8), rgb(0x40, 0xB8, 0xFF), rgb(0xB0, 0x6C, 0xFF) };
        for (int k = 0; k < 3; k++) {
            const int n = 14;
            float cw = w / (float)n;
            for (int i = 0; i < n; i++) {
                float base = Y(0.45f + 0.1f * (float)k) + sinf((float)i * 0.5f + t + (float)k * 2.0f) * h * 0.08f;
                float ch = h * 0.3f;
                ui_rect_vgrad(x + (float)i * cw, base - ch, cw + 0.5f, ch, alpha_f(cols[k], 0.0f),
                              alpha_f(cols[k], dark ? 0.5f : 0.4f));
            }
        }
        break;
    }
    case VIS_DISC: {
        ui_rect_vgrad(x, y, w, Y(0.6f) - y, dark ? rgb(0x04, 0x06, 0x18) : rgb(0xF6, 0xF8, 0xFC),
                      dark ? rgb(0x1A, 0x10, 0x48) : rgb(0xC6, 0xD2, 0xE4));
        ui_rect(x, Y(0.6f), w, h * 0.4f, dark ? rgb(0x06, 0x04, 0x16) : rgb(0xC4, 0xCE, 0xDC));
        uint32_t grid = dark ? rgb(0x30, 0xE8, 0xFF) : rgb(0x70, 0x86, 0xA8);
        for (int i = -3; i <= 3; i++)
            clipped_line(X(0.5f) + (float)i * 3.0f, Y(0.6f), X(0.5f) + (float)i * 26.0f, y + h, x, x + w, 1.0f,
                         alpha_f(grid, 0.5f));
        float r = h * 0.3f;
        ui_circle(X(0.6f), Y(0.4f), r, dark ? rgb(0x9C, 0xA8, 0xC0) : rgb(0xD8, 0xDE, 0xE8));
        for (int i = 0; i < 12; i++) {
            float a0 = (float)i * TAU / 12.0f + t, a1 = a0 + TAU / 12.0f;
            ui_triangle(X(0.6f), Y(0.4f), X(0.6f) + cosf(a0) * r, Y(0.4f) + sinf(a0) * r, X(0.6f) + cosf(a1) * r,
                        Y(0.4f) + sinf(a1) * r, alpha_f(hsv((float)i / 12.0f, 0.5f, 1.0f), 0.35f));
        }
        ui_circle(X(0.6f), Y(0.4f), r * 0.3f, c0);
        float s = h * 0.5f;
        if (app->cover_shown)
            ui_cover_draw(X(0.12f), Y(0.15f), s);
        else
            ui_rect_vgrad(X(0.12f), Y(0.15f), s, s, c0, c1);
        break;
    }
    case VIS_WII: {
        ui_rect_vgrad(x, y, w, h, dark ? rgb(0x26, 0x2A, 0x31) : rgb(0xF2, 0xF4, 0xF6),
                      dark ? rgb(0x15, 0x18, 0x1D) : rgb(0xDF, 0xE3, 0xE8));
        float tw = (w - 20.0f) / 4.0f, th = h * 0.24f;
        for (int i = 0; i < 8; i++) {
            float tx = x + 4.0f + (float)(i % 4) * (tw + 4.0f), ty = y + 6.0f + (float)(i / 4) * (th + 4.0f);
            if (i == (int)(t * 1.5f) % 8)
                ui_round_rect(tx - 1.5f, ty - 1.5f, tw + 3.0f, th + 3.0f, 4.0f, rgb(0x34, 0xBE, 0xED));
            ui_round_rect(tx, ty, tw, th, 3.0f, dark ? rgb(0x3A, 0x40, 0x4A) : COL_WHITE);
        }
        uint32_t face = dark ? rgb(0x34, 0x3A, 0x43) : rgb(0xF6, 0xF7, 0xF9);
        ui_ellipse(X(0.1f), Y(0.7f), w * 0.8f, h * 0.2f, face);
        ui_rect(x, Y(0.78f), w, h * 0.22f, face);
        ui_circle(X(0.12f), Y(0.86f), h * 0.11f, dark ? rgb(0x46, 0x4D, 0x58) : COL_WHITE);
        ui_circle(X(0.88f), Y(0.86f), h * 0.11f, dark ? rgb(0x46, 0x4D, 0x58) : COL_WHITE);
        text_bar(X(0.32f), Y(0.6f), w * 0.36f, 5.0f, dark ? rgb(0xD0, 0xD6, 0xDE) : rgb(0x84, 0x8E, 0x9A));
        break;
    }
    case VIS_VAPOR: {
        float hy = Y(0.62f);
        ui_rect_vgrad(x, y, w, hy - y, dark ? rgb(0x12, 0x03, 0x2A) : rgb(0xB4, 0xA6, 0xF4),
                      dark ? rgb(0xE0, 0x38, 0x78) : rgb(0xFF, 0xD6, 0xB4));
        float r = h * 0.27f, cx = X(0.5f), cy = hy - r * 0.35f;
        for (float yy = cy - r; yy < hy; yy += 2.0f) {
            float dy = yy + 1.0f - cy;
            if (dy * dy >= r * r || (dy > 0.0f && fmodf(dy, 5.0f) < 1.5f))
                continue;
            float half = sqrtf(r * r - dy * dy);
            ui_rect(cx - half, yy, half * 2.0f, 2.0f,
                    theme_mix(dark ? rgb(0xFF, 0xE4, 0x5C) : rgb(0xFF, 0xF2, 0x9A),
                              dark ? rgb(0xFF, 0x2E, 0x8E) : rgb(0xFF, 0x82, 0xB8), clampf01((yy - cy + r) / (2.0f * r))));
        }
        ui_rect(x, hy, w, y + h - hy, dark ? rgb(0x1E, 0x03, 0x36) : rgb(0xEA, 0xDC, 0xFF));
        uint32_t grid = dark ? rgb(0xFF, 0x3C, 0xC8) : rgb(0xD8, 0x3C, 0xB0);
        for (int i = -4; i <= 4; i++)
            clipped_line(cx + (float)i * 4.0f, hy, cx + (float)i * 22.0f, y + h, x, x + w, 1.0f, alpha_f(grid, 0.6f));
        for (int i = 1; i <= 3; i++) {
            float z = ((float)i + fmodf(t, 1.0f)) / 4.0f;
            float gy = hy + (y + h - hy) * z * z;
            ui_line(x, gy, x + w, gy, 1.0f, alpha_f(grid, 0.6f));
        }
        break;
    }
    case VIS_3DS: {
        ui_rect_vgrad(x, y, w, h, dark ? theme_mix(c0, VIS_BLACK, 0.72f) : theme_mix(c0, COL_WHITE, 0.82f),
                      dark ? theme_mix(c1, VIS_BLACK, 0.85f) : theme_mix(c1, COL_WHITE, 0.62f));
        uint32_t tile = dark ? theme_mix(c0, COL_WHITE, 0.25f) : COL_WHITE;
        for (int i = 0; i < 18; i++) {
            float wave = 0.5f + 0.5f * sinf((float)(i % 6) * 0.9f + (float)(i / 6) * 1.1f - t);
            ui_round_rect(x + 4.0f + (float)(i % 6) * 22.0f, y + 4.0f + (float)(i / 6) * 26.0f, 18.0f, 18.0f, 4.0f,
                          alpha_f(tile, wave * (dark ? 0.2f : 0.6f)));
        }
        float a = t * 0.8f, ca = cosf(a);
        float cw = 44.0f * fabsf(ca), ch = 40.0f;
        ui_rect(X(0.5f) - cw * 0.5f - 2.0f, Y(0.42f) - ch * 0.5f - 2.0f, cw + 4.0f, ch + 4.0f, COL_WHITE);
        if (ca > 0.0f && app->cover_shown)
            ui_cover_draw_slice(0.0f, 1.0f, X(0.5f) - cw * 0.5f, Y(0.42f) - ch * 0.5f, cw, ch, COL_WHITE);
        else
            ui_rect_vgrad(X(0.5f) - cw * 0.5f, Y(0.42f) - ch * 0.5f, cw, ch, c0, c1);
        ui_round_rect(X(0.15f), Y(0.8f), w * 0.7f, h * 0.14f, h * 0.07f, alpha_f(dark ? VIS_BLACK : COL_WHITE, 0.6f));
        text_bar(X(0.3f), Y(0.84f), w * 0.4f, 4.0f, ink);
        break;
    }
    case VIS_VINYL: {
        ui_rect_vgrad(x, y, w, h, dark ? rgb(0x2E, 0x1A, 0x10) : rgb(0xD9, 0xA8, 0x6C),
                      dark ? rgb(0x18, 0x0D, 0x08) : rgb(0xB8, 0x82, 0x4C));
        float r = h * 0.44f, cx = X(0.34f), cy = Y(0.5f);
        ui_circle(cx, cy, r + 3.0f, dark ? rgb(0x70, 0x74, 0x7C) : rgb(0xC4, 0xC8, 0xD0));
        ui_circle(cx, cy, r, rgb(0x0C, 0x0C, 0x0E));
        if (app->cover_shown)
            ui_cover_draw_rotated(cx, cy, r * 0.72f, t * 3.49f, COL_WHITE, 0.0f);
        else
            ui_circle(cx, cy, r * 0.34f, c0);
        ring(cx, cy, r * 0.34f, r * 0.52f, 1.0f, 16, rgb(0x0C, 0x0C, 0x0E));
        for (int g = 0; g < 3; g++)
            arc(cx, cy, r * (0.6f + 0.12f * (float)g), r * (0.6f + 0.12f * (float)g), 0.0f, TAU, 20, 0.7f,
                rgb(0x40, 0x40, 0x48));
        ui_line(X(0.85f), Y(0.16f), cx + r * 0.7f, cy + r * 0.3f, 2.5f, dark ? rgb(0xB0, 0xB4, 0xBC) : rgb(0xE8, 0xEA, 0xEE));
        ui_circle(X(0.85f), Y(0.16f), 6.0f, dark ? rgb(0x70, 0x74, 0x7C) : rgb(0x9A, 0x9E, 0xA8));
        uint32_t wood_ink = dark ? rgb(0xF6, 0xE6, 0xD0) : rgb(0x3A, 0x22, 0x10);
        text_bar(X(0.68f), Y(0.5f), w * 0.26f, 5.0f, wood_ink);
        text_bar(X(0.68f), Y(0.62f), w * 0.18f, 4.0f, alpha_f(wood_ink, 0.7f));
        break;
    }
    case VIS_MOVIE: {
        uint32_t back = dark ? theme_mix(c0, VIS_BLACK, 0.55f) : theme_mix(c0, COL_WHITE, 0.4f);
        ui_rect(x, y, w, h, back);
        /* A faint giant word sliding to and fro behind (kept inside the frame), and the lyric in front. */
        static const char *const k_ghost = "la la la";
        float gw = ui_text_width(k_ghost, 0.8f), room = fmaxf(w - 12.0f - gw, 0.0f);
        ui_text(k_ghost, x + 4.0f + room * (0.5f + 0.5f * sinf(t * 0.5f)), Y(0.12f), 0.8f,
                alpha_f(dark ? COL_WHITE : VIS_BLACK, dark ? 0.1f : 0.07f), UI_ALIGN_LEFT, 0.0f);
        static const char *const k_words[2] = { "Sing it", "loud!" };
        uint32_t fill = dark ? rgb(0xFF, 0xF0, 0x40) : rgb(0x70, 0x30, 0xD0);
        for (int r = 0; r < 2; r++)
            outlined(k_words[r], X(0.5f), Y(0.04f) + (float)r * 22.0f, 0.8f, fill, dark ? rgb(0, 0, 0) : COL_WHITE,
                     UI_ALIGN_CENTER, w - 8.0f, 1, 1.4f);
        ui_sparkle(X(0.12f), Y(0.2f), 5.0f, dark ? rgb(0xFF, 0xF4, 0x90) : COL_WHITE);
        ui_sparkle(X(0.88f), Y(0.6f), 4.0f, dark ? rgb(0xFF, 0xF4, 0x90) : COL_WHITE);
        break;
    }
    case VIS_MEDIA: {
        ui_rect_vgrad(x, y, w, h * 0.14f, dark ? rgb(0x2C, 0x30, 0x3A) : rgb(0x2A, 0x6A, 0xE0),
                      dark ? rgb(0x0E, 0x10, 0x14) : rgb(0x0C, 0x40, 0xB0));
        ui_rect_vgrad(x, Y(0.14f), w, h * 0.62f, dark ? rgb(0x16, 0x18, 0x1E) : rgb(0x7C, 0xA6, 0xE8),
                      dark ? rgb(0x0A, 0x0B, 0x0E) : rgb(0x4A, 0x7C, 0xD4));
        for (int i = 0; i < 4; i++)
            ui_round_rect(x + 3.0f, Y(0.18f) + (float)i * 11.0f, w * 0.22f, 8.0f, 2.0f,
                          alpha_f(COL_WHITE, i == 0 ? 0.9f : (dark ? 0.08f : 0.25f)));
        float vx = X(0.27f), vw = w * 0.7f;
        ui_rect(vx, Y(0.17f), vw, h * 0.56f, rgb(0, 0, 0));
        for (int b = 0; b < 14; b++) {
            float v = 0.3f + 0.3f * sinf((float)b * 0.8f + t * 2.0f) + 0.2f * sinf((float)b * 0.3f - t);
            float bh = 2.0f + clampf01(v) * h * 0.4f;
            ui_rect_vgrad(vx + 3.0f + (float)b * (vw - 6.0f) / 14.0f, Y(0.7f) - bh, (vw - 6.0f) / 14.0f - 1.0f, bh,
                          rgb(0x9C, 0xF0, 0xFF), rgb(0x10, 0x50, 0xE0));
        }
        ui_rect_vgrad(x, Y(0.76f), w, h * 0.24f, dark ? rgb(0x30, 0x34, 0x3C) : rgb(0xF4, 0xF6, 0xFA),
                      dark ? rgb(0x08, 0x09, 0x0C) : rgb(0xB6, 0xC4, 0xDA));
        glossy_button(X(0.5f), Y(0.88f), 7.0f, dark ? rgb(0x60, 0xB0, 0xFF) : rgb(0x90, 0xE0, 0x70),
                      dark ? rgb(0x10, 0x40, 0xA0) : rgb(0x20, 0x8A, 0x20), 1.0f);
        break;
    }
    case VIS_AMP: {
        uint32_t body = dark ? rgb(0x2A, 0x2A, 0x3C) : rgb(0xC8, 0xCC, 0xD4);
        uint32_t lcd = dark ? rgb(0, 0, 0) : rgb(0x9C, 0xB0, 0x80);
        uint32_t lit = dark ? rgb(0x00, 0xF0, 0x40) : rgb(0x1C, 0x2C, 0x14);
        ui_rect(x, y, w, h, dark ? rgb(0x10, 0x10, 0x18) : rgb(0xE6, 0xE8, 0xEC));
        ui_rect(X(0.04f), Y(0.06f), w * 0.92f, h * 0.5f, body);
        ui_rect(X(0.08f), Y(0.14f), w * 0.34f, h * 0.32f, lcd);
        for (int b = 0; b < 8; b++) {
            float v = 0.35f + 0.3f * sinf((float)b * 0.9f + t * 2.5f);
            float bh = clampf01(v) * h * 0.2f;
            ui_rect(X(0.1f) + (float)b * 5.5f, Y(0.43f) - bh, 4.5f, bh, dark ? rgb(0x18, 0xD0, 0x30) : lit);
        }
        ui_rect(X(0.46f), Y(0.14f), w * 0.46f, 9.0f, lcd);
        text_bar(X(0.48f), Y(0.14f) + 3.0f, w * 0.3f, 3.0f, lit);
        for (int k = 0; k < 5; k++) {
            float bx = X(0.46f) + (float)k * 12.0f;
            bevel(bx, Y(0.34f), 10.0f, 8.0f, dark ? rgb(0x4A, 0x4A, 0x5E) : rgb(0xDA, 0xDC, 0xE2), dark, 1.0f);
        }
        ui_rect(X(0.04f), Y(0.6f), w * 0.92f, h * 0.36f, body);
        ui_rect(X(0.07f), Y(0.66f), w * 0.86f, h * 0.26f, lcd);
        ui_rect(X(0.07f), Y(0.66f), w * 0.86f, 7.0f, dark ? rgb(0, 0, 0xC0) : rgb(0x5C, 0x70, 0x48));
        text_bar(X(0.1f), Y(0.78f) + 1.0f, w * 0.5f, 3.0f, lit);
        break;
    }
    case VIS_GALAXY: {
        ui_rect_vgrad(x, y, w, h, dark ? rgb(0x03, 0x03, 0x14) : rgb(0xE4, 0xE6, 0xFF),
                      dark ? rgb(0x12, 0x07, 0x2C) : rgb(0xCC, 0xBE, 0xF4));
        for (int i = 0; i < 30; i++) {
            float px = x + 3.0f + (float)((i * 53) % 97) / 97.0f * (w - 6.0f);
            float py = y + 3.0f + (float)((i * 29) % 61) / 61.0f * (h - 6.0f);
            ui_circle(px, py, i % 7 == 0 ? 1.0f : 0.6f,
                      alpha_f(dark ? star_colour((float)((i * 37) % 100) / 100.0f) : rgb(0x56, 0x4A, 0x9C), 0.8f));
        }
        float cx = X(0.5f), cy = Y(0.48f);
        thumb_glow(cx, cy, 60.0f, 22.0f, rgb(0x8C, 0x5C, 0xFF), dark ? 0.4f : 0.45f, x, y, w, h);
        ui_sprite(UI_SPRITE_HOLE, cx, cy, w - 8.0f, (w - 8.0f) * 0.5f, 0.0f, COL_WHITE, 0.0f);
        break;
    }
    case VIS_SIMPLE: {
        ui_rect(x, y, w, h, rgb(0, 0, 0));
        float s = h * 0.62f, sx = X(0.08f), sy = y + (h - s) * 0.5f;
        if (app->cover_shown)
            ui_cover_draw(sx, sy, s);
        else
            ui_round_rect(sx, sy, s, s, 4.0f, rgb(0x30, 0x30, 0x30));
        text_bar(X(0.54f), Y(0.4f), w * 0.36f, 5.0f, COL_WHITE);
        text_bar(X(0.54f), Y(0.4f) + 10.0f, w * 0.24f, 4.0f, rgb(0x90, 0x90, 0x90));
        break;
    }
    case VIS_PIXEL: {
        ui_rect(x, y, w, h, dark ? rgb(0, 0, 0) : rgb(0x5C, 0x94, 0xFC));
        if (dark)
            for (int i = 0; i < 12; i++)
                ui_rect(x + 4.0f + (float)((i * 53) % 125), y + 3.0f + (float)((i * 29) % 70), 2.0f, 2.0f,
                        rgb(0xFC, 0xFC, 0xFC));
        uint32_t window = dark ? rgb(0, 0, 0) : rgb(0x00, 0x00, 0xA8);
        pixel_window(x + 4.0f, y + 4.0f, w - 8.0f, h * 0.5f, window, 1.0f);
        float cs = h * 0.5f - 16.0f;
        if (app->cover_shown)
            ui_cover_draw_pixel(x + 12.0f, y + 12.0f, cs);
        else
            ui_rect(x + 12.0f, y + 12.0f, cs, cs, rgb(0x68, 0x44, 0xFC));
        pixel_draw("PLAY", 4, x + 20.0f + cs, y + 14.0f, 2.0f, rgb(0xFC, 0xFC, 0xFC));
        for (int b = 0; b < 6; b++)
            ui_rect(x + 20.0f + cs + (float)b * 8.0f, y + 32.0f, 6.0f, 4.0f, b < 4 ? rgb(0x00, 0xB8, 0x00) : rgb(0x3C, 0x3C, 0x3C));
        for (int i = 0; i < 10; i++) {
            int n = 1 + (int)((0.5f + 0.5f * sinf(t * 3.0f + (float)i * 1.3f)) * 4.0f);
            for (int k = 0; k < n; k++)
                ui_rect(x + 8.0f + (float)i * 12.0f, y + h - 6.0f - (float)(k + 1) * 6.0f, 10.0f, 4.0f,
                        k < 2 ? rgb(0x00, 0xB8, 0x00) : (k < 3 ? rgb(0xF8, 0xB8, 0x00) : rgb(0xD8, 0x28, 0x00)));
        }
        break;
    }
    case VIS_CAT: {
        ui_rect(x, y, w, h, dark ? rgb(0x2C, 0x25, 0x36) : rgb(0xFD, 0xF3, 0xEB));
        uint32_t motif = dark ? rgb(0x5E, 0x4F, 0x84) : rgb(0xF5, 0xC8, 0xB2);
        static const float k_spots[5][2] = { { 0.5f, 0.15f }, { 0.92f, 0.2f }, { 0.62f, 0.7f }, { 0.08f, 0.85f }, { 0.78f, 0.5f } };
        for (int i = 0; i < 5; i++)
            ui_sprite(i % 2 ? UI_SPRITE_FISH : UI_SPRITE_PAW, X(k_spots[i][0]), Y(k_spots[i][1]), 16.0f, 16.0f,
                      0.3f * (float)i, alpha_f(motif, 0.7f), 1.0f);
        float s = h * 0.5f, sx = X(0.06f), sy = Y(0.14f);
        ui_round_rect(sx - 2.0f, sy - 2.0f, s + 4.0f, s + 4.0f, 7.0f, dark ? rgb(0x4A, 0x40, 0x5E) : rgb(0xFF, 0xF8, 0xF2));
        if (app->cover_shown)
            ui_cover_draw(sx, sy, s);
        else
            ui_round_rect(sx, sy, s, s, 6.0f, rgb(0xF7, 0xC0, 0xB4));
        text_bar(X(0.5f), Y(0.3f), w * 0.34f, 6.0f, dark ? rgb(0xF6, 0xEA, 0xDF) : rgb(0x6B, 0x45, 0x35));
        text_bar(X(0.5f), Y(0.3f) + 11.0f, w * 0.22f, 4.0f, dark ? rgb(0xBC, 0xAC, 0xDA) : rgb(0xA8, 0x84, 0x74));
        for (float wx = x; wx < x + w - 0.5f; wx += 4.0f) {
            float y0 = Y(0.84f) + 2.0f * sinf((wx - x) * 0.06f + t * 0.35f);
            float y1 = Y(0.84f) + 2.0f * sinf((wx + 4.0f - x) * 0.06f + t * 0.35f);
            quad(wx, y0, wx + 4.0f, y1, wx + 4.0f, y + h, wx, y + h, dark ? rgb(0x45, 0x3A, 0x5A) : rgb(0xF7, 0xD0, 0xBE));
        }
        ui_sprite(UI_SPRITE_CAT, X(0.82f), Y(0.7f), 46.0f, 46.0f, 0.0f, COL_WHITE, 0.0f);
        break;
    }
    case VIS_TERMINAL: {
        uint32_t bg = dark ? rgb(0x07, 0x09, 0x0C) : rgb(0xF6, 0xF4, 0xEE);
        uint32_t tink = dark ? theme_mix(COL_PRIMARY_LIGHT, COL_WHITE, 0.12f) : COL_PRIMARY_INK;
        uint32_t tdim = theme_mix(tink, bg, 0.5f);
        ui_rect(x, y, w, h, bg);
        /* Rows of "text" on a grid of characters, a box, a bar of #, columns of characters and the cursor. */
        const float c = 4.0f, l = 7.0f, x0 = x + 6.0f, y0 = y + 6.0f;
        text_bar(x0, y0, c * 6.0f, 3.0f, tdim);
        text_bar(x0 + c * 7.0f, y0, c * 9.0f, 3.0f, tink);
        ui_rect(x0, y0 + l, w - 12.0f, 1.0f, tdim);
        ui_rect(x0, y0 + l * 3.4f, w - 12.0f, 1.0f, tdim);
        ui_rect(x0, y0 + l, 1.0f, l * 2.4f, tdim);
        ui_rect(x + w - 7.0f, y0 + l, 1.0f, l * 2.4f, tdim);
        text_bar(x0 + c, y0 + l * 1.5f, c * 13.0f, 3.0f, tink);
        text_bar(x0 + c, y0 + l * 2.5f, c * 9.0f, 3.0f, tdim);
        float fill = 0.35f + 0.25f * sinf(t * 0.6f);
        ui_rect(x0, y0 + l * 4.0f, (w - 12.0f) * fill, 3.0f, tink);
        ui_rect(x0 + (w - 12.0f) * fill, y0 + l * 4.0f + 1.0f, (w - 12.0f) * (1.0f - fill), 1.0f, tdim);
        for (int i = 0; i < 24; i++) {
            float v = 0.3f + 0.7f * fabsf(sinf((float)i * 0.7f + t * 2.0f) * cosf((float)i * 0.23f));
            int n = 1 + (int)(v * 4.0f);
            for (int k = 0; k < n; k++)
                ui_rect(x0 + (float)i * c * 1.3f, y0 + l * 8.4f - (float)k * 4.0f, c * 0.9f, 3.0f, k >= 2 ? tink : tdim);
        }
        text_bar(x0, y0 + l * 9.4f, c * 15.0f, 3.0f, tink);
        if ((int)(t * 2.0f) % 2 == 0)
            ui_rect(x0 + c * 16.0f, y0 + l * 9.4f - 2.0f, c, 6.0f, tink);
        break;
    }
    case VIS_BLOCKS: {
        ui_rect_vgrad(x, y, w, h, dark ? rgb(0x10, 0x12, 0x2A) : rgb(0xE4, 0xEA, 0xF6),
                      dark ? rgb(0x06, 0x07, 0x14) : rgb(0xC8, 0xD2, 0xE8));
        const float s = 4.4f, ww = s * 10.0f, wh = s * 16.0f, wx = X(0.5f) - ww * 0.5f, wy = y + h - wh - 4.0f;
        ui_rect(wx - 2.0f, wy - 2.0f, ww + 4.0f, wh + 4.0f, dark ? rgb(0x5A, 0x62, 0x9A) : rgb(0x7C, 0x88, 0xB0));
        ui_rect(wx, wy, ww, wh, dark ? rgb(0x02, 0x03, 0x08) : rgb(0xFB, 0xFC, 0xFF));
        /* A stack with a gap, and an I falling into it. */
        static const char *const k_stack[4] = { "ZZ...TTT.O", "LZZ.SSTJJO", "LLLSS.JJJ.", "IIIIOO.SSJ" };
        for (int r = 0; r < 4; r++)
            for (int cx = 0; cx < 10; cx++) {
                const char *kinds = ".IOTSZJL", *k = strchr(kinds, k_stack[r][cx]);
                if (k && *k != '.')
                    draw_block(wx + (float)cx * s, wy + wh - (float)(4 - r) * s, s, block_colour((int)(k - kinds)), 1.0f);
            }
        float fall = fmodf(t * 3.0f, 12.0f);
        draw_piece_at(BLOCK_T, 2, wx + 4.0f * s, wy + floorf(fall) * s - s, s, 1.0f);
        draw_piece_centred(BLOCK_S, X(0.17f), Y(0.4f), s, 1.0f);
        if (app->cover_shown)
            ui_cover_draw(X(0.72f), Y(0.18f), h * 0.36f);
        else
            draw_piece_centred(BLOCK_L, X(0.83f), Y(0.36f), s, 1.0f);
        text_bar(X(0.71f), Y(0.68f), w * 0.22f, 4.0f, dark ? COL_WHITE : rgb(0x1C, 0x24, 0x44));
        text_bar(X(0.74f), Y(0.8f), w * 0.16f, 3.0f, dark ? rgb(0x9A, 0xA2, 0xC8) : rgb(0x5A, 0x64, 0x88));
        break;
    }
    case VIS_OKAY: {
        uint32_t paper = dark ? rgb(0x0B, 0x0B, 0x0B) : rgb(0xF1, 0xEF, 0xEA);
        uint32_t ink = dark ? rgb(0xF6, 0xF6, 0xF6) : rgb(0x10, 0x10, 0x10);
        ui_rect(x, y, w, h, paper);
        ui_sprite_part(UI_SPRITE_OKAY, 0, 0, 400, 240, X(0.5f), Y(0.5f), w, h, 0.0f, false, alpha_f(ink, 0.25f), 1.0f);
        for (int i = 0; i < 34; i++) {
            float v = 0.25f + 0.35f * fabsf(sinf((float)i * 0.7f + t * 2.0f)) * (0.5f + 0.5f * sinf((float)i * 0.23f));
            float hh = v * h * 0.3f;
            ui_rect(x + 2.0f + (float)i * (w - 4.0f) / 34.0f, Y(0.48f) - hh, 1.5f, hh * 2.0f, alpha_f(ink, 0.3f));
        }
        ui_sprite_part(UI_SPRITE_OKAY, 0, 256, 256, 64, X(0.5f), Y(0.48f), w * 0.72f, h * 0.3f, 0.0f, false, ink, 1.0f);
        ui_set_font(UI_FONT_MARKER);
        float s = h * 0.2f / ui_line_height(1.0f);
        ui_text("OKAY!", X(0.5f), Y(0.48f) - ui_line_height(s) * 0.5f, s, paper, UI_ALIGN_CENTER, 0.0f);
        ui_set_font(UI_FONT_SYSTEM);
        ui_sprite_part(UI_SPRITE_OKAY, 400, 0, 56, 56, X(0.82f), Y(0.26f), h * 0.3f, h * 0.3f, 0.4f, false,
                       alpha_f(ink, 0.6f), 1.0f);
        ui_rect(x, y, w, h * 0.1f, UI_RGBA(0, 0, 0, 0xFF));
        ui_rect(x, Y(0.86f), w, h * 0.14f, UI_RGBA(0, 0, 0, 0xFF));
        text_bar(X(0.05f), Y(0.91f), w * 0.4f, 3.0f, rgb(0xE0, 0xE0, 0xE0));
        break;
    }
    case VIS_RAIN: {
        RainView v = { x, y, w / 400.0f };
        rain_scene(app, &v, 0.0f, 0.0f, true);
        rain_window(app, &v);
        text_bar(X(0.10f), Y(0.56f), w * 0.26f, 4.0f, dark ? COL_WHITE : rgb(0x1E, 0x26, 0x38));
        text_bar(X(0.10f), Y(0.64f), w * 0.17f, 3.0f, dark ? rgb(0xC4, 0xCC, 0xE4) : rgb(0x3A, 0x44, 0x5C));
        break;
    }
    default:
        ui_rect(x, y, w, h, VIS_BLACK);
        break;
    }
#undef X
#undef Y
}
