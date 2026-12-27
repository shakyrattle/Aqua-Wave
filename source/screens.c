#include "screens.h"

#include "splash.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "changelog.h"
#include "textutil.h"
#include "theme.h"
#include "visualizers.h"
#include "welcome.h"
#include "lang.h"

#ifdef __3DS__
#include "changelog_md.h" /* CHANGELOG.md, built in */
#else
extern const unsigned char changelog_md[];
extern const size_t changelog_md_size;
#endif

#define PI 3.14159265f

static float clamp01(float t)
{
    return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

/* Fast start, gentle stop. */
static float ease_out(float t)
{
    t = 1.0f - clamp01(t);
    return 1.0f - t * t * t;
}

typedef struct {
    const char *keys[2];
    const char *label;
} Hint;

/* ==== Upper screen: now playing ==================================================== */

static void draw_top_background(const App *app)
{
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, COL_BG_TOP_HIGH, COL_BG_TOP_LOW);
    /* A soft horizon sweep behind the button hints, drifting slowly when motion is on. */
    float drift = app_animations(app) ? sinf((float)app->frame * 0.006f) * 14.0f : 0.0f;
    ui_depth(5.0f);
    ui_ellipse(-80.0f + drift, 192.0f, 560.0f, 150.0f, COL_DECOR_SOFT);
    ui_pop();
    ui_depth(3.0f);
    ui_ellipse(-40.0f - drift * 1.6f, 208.0f, 300.0f, 110.0f, COL_DECOR_TINT);
    ui_pop();
}

static void draw_status_bar_on(const App *app, bool over_picture);

static void draw_status_bar(const App *app)
{
    draw_status_bar_on(app, false);
}

/* over_picture: light text, for the full-screen visualizers. */
static void draw_status_bar_on(const App *app, bool over_picture)
{
    uint32_t ink = over_picture ? UI_RGBA(0xFF, 0xFF, 0xFF, 0xE0) : COL_TEXT;
    uint32_t muted = over_picture ? UI_RGBA(0xFF, 0xFF, 0xFF, 0xB0) : COL_TEXT_MUTED;
    ui_icon_note(14.0f, 12.0f, 11.0f, over_picture ? ink : COL_ICON);
    if (app->show_perf) {
        /* L+R+SELECT: how long the last frame took (60 fps needs both under about 16 ms). */
        char perf[64];
        snprintf(perf, sizeof perf, "CPU %.1f ms  GPU %.1f ms%s", (double)app->perf_cpu_ms, (double)app->perf_gpu_ms,
                 app->settings.smooth ? "  smooth" : "");
        ui_text_vcenter(perf, 24.0f, 1.0f, 22.0f, TEXT_SMALL, COL_PRIMARY_INK, UI_ALIGN_LEFT, 230.0f);
    } else {
        ui_text_vcenter("Aqua Wave", 24.0f, 1.0f, 22.0f, TEXT_SMALL, muted, UI_ALIGN_LEFT, 200.0f);
    }

    float right = TOP_W - 10.0f;
    if (app->battery_known) {
        /* The exact charge when the system reports it, otherwise its 0-5 level. */
        int percent = app->battery_percent >= 0 ? app->battery_percent : app->battery_level * 20;
        ui_icon_battery(right - 24.0f, 6.0f, percent, app->charging);
        right -= 30.0f;
        if (app->battery_percent >= 0) {
            char text[16];
            snprintf(text, sizeof text, "%d%%", app->battery_percent);
            ui_text_vcenter(text, right, 1.0f, 22.0f, TEXT_SMALL, ink, UI_ALIGN_RIGHT, 0.0f);
            right -= ui_text_width(text, TEXT_SMALL) + 10.0f;
        }
    }

    /* The 3DS clock holds local time; read it as-is. */
    time_t now = time(NULL);
    struct tm *tm = gmtime(&now);
    if (tm) {
        char clock[24];
        settings_format_clock(&app->settings, tm->tm_hour, tm->tm_min, clock, sizeof clock);
        ui_text_vcenter(clock, right, 1.0f, 22.0f, TEXT_SMALL, ink, UI_ALIGN_RIGHT, 0.0f);
    }
}

typedef enum {
    CHIP_PLAYING,
    CHIP_PAUSED,
    CHIP_LOADING,
    CHIP_FAILED,
    CHIP_NO_SOUND
} ChipKind;

/* What the listener should be told about playback right now. */
static ChipKind playback_chip(const App *app)
{
    if (!app->audio_ok)
        return CHIP_NO_SOUND;
    if (app->player.status == PLAYBACK_PAUSED)
        return CHIP_PAUSED;
    bool current = app->audio.request == app->audio_request;
    if (!current || app->audio.state == AUDIO_LOADING)
        return CHIP_LOADING;
    if (app->audio.state == AUDIO_FAILED)
        return CHIP_FAILED;
    return CHIP_PLAYING;
}

/* Status pill: an icon and a word, so the state never depends on colour alone. */
static float draw_status_chip(const App *app, float x, float y)
{
    static const char *const labels[] = { "Playing", "Paused", "Loading", "Can't play", "No sound" };
    ChipKind kind = playback_chip(app);
    const float h = 18.0f;
    float w = ui_text_width(labels[kind], TEXT_SMALL) + 30.0f;
    float cx = x + 11.0f;
    float cy = y + h * 0.5f;

    ui_round_rect(x, y, w, h, h * 0.5f, kind == CHIP_PLAYING ? COL_FOCUS_SOFT : COL_CHIP_BG);
    switch (kind) {
    case CHIP_PLAYING: ui_icon_levels(cx, cy, 10.0f, COL_FOCUS, app->frame, app_animations(app)); break;
    case CHIP_PAUSED:  ui_icon_pause(cx, cy, 9.0f, COL_PRIMARY_INK); break;
    case CHIP_LOADING: ui_spinner(cx, cy, 4.5f, COL_PRIMARY_INK, app->frame); break;
    default:           ui_icon_error(cx, cy, 11.0f); break;
    }
    ui_text_vcenter(labels[kind], x + 20.0f, y, h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
    return w;
}

static void format_time(char *out, size_t size, uint32_t ms);

/* Shuffle, repeat and sleep timer states, shown beside the status chip while they apply. */
static void draw_mode_indicators(const App *app, float x, float y)
{
    const float h = 18.0f;
    const float cy = y + h * 0.5f;
    if (app->settings.shuffle) {
        ui_round_rect(x, y, 26.0f, h, h * 0.5f, COL_CHIP_BG);
        ui_icon_shuffle(x + 13.0f, cy, 12.0f, COL_PRIMARY_INK);
        x += 30.0f;
    }
    if (app->settings.repeat != REPEAT_OFF) {
        ui_round_rect(x, y, 26.0f, h, h * 0.5f, COL_CHIP_BG);
        ui_icon_repeat(x + 13.0f, cy, 13.0f, app->settings.repeat == REPEAT_ONE, COL_PRIMARY_INK);
        x += 30.0f;
    }
    uint32_t left = app_sleep_remaining_ms(app);
    if (left > 0) {
        char text[16];
        format_time(text, sizeof text, left + 999u);
        float w = ui_text_width(text, TEXT_SMALL) + 28.0f;
        ui_round_rect(x, y, w, h, h * 0.5f, COL_CHIP_BG);
        ui_icon_moon(x + 11.0f, cy, 11.0f, COL_PRIMARY_INK, COL_CHIP_BG);
        ui_text_vcenter(text, x + 20.0f, y, h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
    }
}

static void draw_artwork(const App *app, float x, float y, float size, bool active, float bounce)
{
    const float r = 10.0f;
    if (active && app->cover_shown) {
        /* The cover, in a glass frame, fading in over the note. */
        float e = ease_out(app->anim.cover);
        if (e < 1.0f) {
            ui_round_rect_vgrad(x, y, size, size, r, COL_PRIMARY_LIGHT, COL_PRIMARY);
            ui_icon_note(x + size * 0.5f, y + size * 0.5f + 2.0f, size * 0.46f, COL_TEXT_ON_PRIMARY);
        }
        /* The picture's corners are rounded in its pixels (cover_round_corners), to match the container. */
        ui_push(0.0f, 0.0f, e);
        ui_round_rect(x, y + 2.0f, size, size, r, COL_SHADOW);
        ui_round_rect(x - 1.5f, y - 1.5f, size + 3.0f, size + 3.0f, r + 1.5f, COL_PANEL_EDGE);
        ui_round_rect(x, y, size, size, r, COL_PANEL_TOP);
        ui_cover_draw(x, y, size);
        ui_pop();
        return;
    }
    float note = size * 0.46f * (1.0f + bounce);
    if (active) {
        ui_round_rect(x, y + 2.0f, size, size, r, COL_SHADOW);
        ui_round_rect_vgrad(x, y, size, size, r, COL_PRIMARY_LIGHT, COL_PRIMARY);
        ui_gloss(x, y, size, size, r);
        ui_icon_note(x + size * 0.5f, y + size * 0.5f + 2.0f, note, COL_TEXT_ON_PRIMARY);
    } else {
        ui_round_rect_vgrad(x, y, size, size, r, COL_ART_IDLE_TOP, COL_ART_IDLE_BOTTOM);
        ui_icon_note(x + size * 0.5f, y + size * 0.5f + 2.0f, note, COL_ART_IDLE_ICON);
    }
}

static void format_time(char *out, size_t size, uint32_t ms)
{
    uint32_t seconds = ms / 1000u;
    if (seconds >= 3600u)
        snprintf(out, size, "%u:%02u:%02u", (unsigned)(seconds / 3600u), (unsigned)(seconds / 60u % 60u),
                 (unsigned)(seconds % 60u));
    else
        snprintf(out, size, "%u:%02u", (unsigned)(seconds / 60u), (unsigned)(seconds % 60u));
}

static float progress_fraction(const App *app)
{
    uint32_t duration = app_duration_ms(app);
    if (duration == 0)
        return 0.0f;
    return clamp01((float)app_position_ms(app) / (float)duration);
}

/* Progress bar with elapsed and total time; a message replaces the middle when there's a problem. */
static void draw_progress(const App *app, float x, float y, float w)
{
    ChipKind kind = playback_chip(app);
    uint32_t duration = app_duration_ms(app);
    float fraction = progress_fraction(app);

    ui_round_rect(x, y, w, 6.0f, 3.0f, COL_SCROLL_TRACK);
    if (duration > 0 && fraction > 0.0f)
        ui_round_rect_vgrad(x, y, 6.0f + (w - 6.0f) * fraction, 6.0f, 3.0f, COL_PRIMARY_LIGHT, COL_PRIMARY);

    char elapsed[16];
    char total[16];
    format_time(elapsed, sizeof elapsed, app_position_ms(app));
    if (duration > 0)
        format_time(total, sizeof total, duration);
    else
        snprintf(total, sizeof total, "--:--");
    ui_text(elapsed, x, y + 9.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, 0.0f);
    ui_text(total, x + w, y + 9.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_RIGHT, 0.0f);

    const char *message = NULL;
    if (kind == CHIP_NO_SOUND)
        message = "No sound: this 3DS needs its DSP firmware";
    else if (kind == CHIP_FAILED)
        message = "This song couldn't be played";
    if (message)
        ui_text(message, x + w * 0.5f, y + 9.0f, TEXT_TINY, COL_ERROR_TEXT, UI_ALIGN_CENTER, w - 90.0f);
}

/* One line of detail under the title: an icon and muted text. */
static void detail_line(float x, float y, float w, const char *text)
{
    ui_text_vcenter(text, x + 18.0f, y, 16.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, w - 18.0f);
}

static void draw_now_playing(const App *app)
{
    const float x = 12.0f, y = 26.0f, w = 376.0f, h = 178.0f, r = 12.0f;
    const Player *p = &app->player;
    const PlayerTrack *track = player_current(p);

    /* Track change: a warm glow, the note bounces and the details slide in. */
    float change = 1.0f; /* 0 at the moment of change, 1 when settled */
    if (app_animations(app) && app->track_flash > 0)
        change = 1.0f - (float)app->track_flash / TRACK_FLASH_FRAMES;
    if (change < 1.0f) {
        uint8_t alpha = (uint8_t)(0x90 * (1.0f - change));
        ui_round_rect(x - 3.0f, y - 3.0f, w + 6.0f, h + 6.0f, r + 3.0f, ui_with_alpha(COL_FOCUS, alpha));
    }
    ui_panel(x, y, w, h, r);
    ui_depth(-3.0f); /* in 3D the cover floats over the card */
    draw_artwork(app, 26.0f, 40.0f, 112.0f, track != NULL, change < 1.0f ? sinf(PI * change) * 0.14f : 0.0f);
    ui_pop();

    const float tx = 152.0f;
    const float tw = 222.0f;

    if (!track) {
        ui_text_wrapped("Nothing playing yet", tx, 50.0f, TEXT_TITLE, COL_TEXT, tw, 2, UI_ALIGN_LEFT);
        ui_text_wrapped("Choose a song on the lower screen: press A or tap it.", tx, 78.0f, TEXT_SMALL,
                        COL_TEXT_MUTED, tw, 3, UI_ALIGN_LEFT);
        return;
    }

    float e = ease_out(change);
    ui_push(22.0f * (1.0f - e), 0.0f, 0.2f + 0.8f * e);

    float chip = draw_status_chip(app, tx, 40.0f);
    draw_mode_indicators(app, tx + chip + 6.0f, 40.0f);
    ui_depth(-1.5f);
    ui_text_wrapped(track->title, tx, 63.0f, TEXT_TITLE, COL_TEXT, tw, 2, UI_ALIGN_LEFT);
    ui_pop();

    /* Fixed rows below the title so the layout does not jump between tracks. */
    float line_y = 63.0f + 2.0f * ui_line_height(TEXT_TITLE) + 5.0f;
    ui_icon_person(tx + 7.0f, line_y + 8.0f, 11.0f, COL_ICON);
    detail_line(tx, line_y, tw, track->artist[0] ? track->artist : "Unknown Artist");

    line_y += 18.0f;
    if (track->album[0]) {
        ui_icon_disc(tx + 7.0f, line_y + 8.0f, 11.0f, COL_ICON, COL_PANEL_TOP);
        detail_line(tx, line_y, tw, track->album);
    } else {
        ui_icon_folder(tx + 7.0f, line_y + 8.0f, 11.0f);
        detail_line(tx, line_y, tw, T(p->context_title));
    }

    line_y += 21.0f;
    float chip_w = ui_chip(format_label(track->format), tx, line_y + 8.0f, COL_CHIP_BG, COL_PRIMARY_INK);
    /* Whether the song has lyrics: shown next to the format, so it's known before switching. */
    if (app_has_lyrics(app))
        chip_w += 5.0f + ui_chip("Lyrics", tx + chip_w + 5.0f, line_y + 8.0f, COL_FOCUS_SOFT, COL_PRIMARY_INK);
    else if (app->settings.visualizer == VIS_LYRICS)
        chip_w += 5.0f + ui_chip("No lyrics", tx + chip_w + 5.0f, line_y + 8.0f, COL_CHIP_BG, COL_TEXT_MUTED);
    char position[96];
    snprintf(position, sizeof position, T("%d of %d"), p->index + 1, p->count);
    ui_text_vcenter(position, tx + chip_w + 8.0f, line_y, 16.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT,
                    tw - chip_w - 8.0f);
    ui_pop();

    draw_progress(app, 26.0f, 170.0f, 348.0f);
}

static float hint_width(const Hint *hint)
{
    float w = 0.0f;
    for (int k = 0; k < 2 && hint->keys[k]; k++)
        w += ui_key_badge_width(hint->keys[k]) + 3.0f;
    return w + 2.0f + ui_text_width(hint->label, TEXT_TINY);
}

/* Hints follow what the buttons do on the lower screen right now. */
static void draw_top_hints(const App *app)
{
    static const Hint browse_hints[] = {
        { { "X", NULL }, "Play/Pause" },
        { { "Y", NULL }, "Now Playing" },
        { { "A", NULL }, "Hold: Options" },
        { { "SELECT", NULL }, "Settings" },
    };
    static const Hint reorder_hints[] = {
        { { "D-Pad", NULL }, "Move the song" },
        { { "A", NULL }, "Done" },
        { { "B", NULL }, "Cancel" },
        { { "X", NULL }, "Play/Pause" },
    };
    static const Hint select_hints[] = {
        { { "A", NULL }, "Choose" },
        { { "Y", NULL }, "All or none" },
        { { "START", NULL }, "Options" },
        { { "B", NULL }, "Cancel" },
    };
    static const Hint transfer_hints[] = {
        { { "B", NULL }, "Stop transfer" },
        { { "X", NULL }, "Play/Pause" },
        { { "L", "R" }, "Skip" },
    };
    static const Hint share_hints[] = {
        { { "B", NULL }, "Back or Stop" },
        { { "X", NULL }, "Play/Pause" },
        { { "L", "R" }, "Skip" },
    };
    static const Hint panel_hints[] = {
        { { "D-Pad", NULL }, "Choose and change" },
        { { "A", NULL }, "Select" },
        { { "B", NULL }, "Close" },
        { { "X", NULL }, "Play/Pause" },
    };
    static const Hint menu_hints[] = {
        { { "D-Pad", NULL }, "Choose" },
        { { "A", NULL }, "Select" },
        { { "B", NULL }, "Close" },
        { { "X", NULL }, "Play/Pause" },
    };
    static const Hint now_hints[] = {
        { { "D-Pad", NULL }, "Move" },
        { { "A", NULL }, "Select" },
        { { "X", NULL }, "Play/Pause" },
        { { "B", NULL }, "Library" },
    };
    static const Hint sleep_hints[] = {
        { { "D-Pad", NULL }, "Change time" },
        { { "A", NULL }, "Start" },
        { { "X", NULL }, "Turn off" },
        { { "B", NULL }, "Close" },
    };
    static const Hint queue_hints[] = {
        { { "A", NULL }, "Play  Hold: Options" },
        { { "B", NULL }, "Back" },
        { { "X", NULL }, "Play/Pause" },
        { { "L", "R" }, "Skip" },
    };
    static const Hint queue_move_hints[] = {
        { { "D-Pad", NULL }, "Move the song" },
        { { "A", NULL }, "Done" },
        { { "B", NULL }, "Done" },
        { { "X", NULL }, "Play/Pause" },
    };
    static const Hint settings_hints[] = {
        { { "D-Pad", NULL }, "Choose and change" },
        { { "A", NULL }, "Select" },
        { { "B", NULL }, "Back" },
        { { "X", NULL }, "Play/Pause" },
    };
    const Hint *hints = browse_hints;
    if (app->transfer_open && !app->help_open)
        hints = transfer_hints;
    else if (app->share_open && !app->help_open)
        hints = share_hints;
    else if (app->panel.open && !app->help_open)
        hints = panel_hints;
    else if (app->menu_open && !app->help_open)
        hints = menu_hints;
    else if (app->reorder_active && !app->help_open)
        hints = reorder_hints;
    else if (app->select_active && !app->help_open)
        hints = select_hints;
    else if (app->sleep_open && !app->help_open)
        hints = sleep_hints;
    else if (app->settings_open && !app->help_open)
        hints = settings_hints;
    else if (app->queue_open && !app->help_open)
        hints = app->queue_moving ? queue_move_hints : queue_hints;
    else if (app->now_open && !app->help_open)
        hints = now_hints;
    const int count = hints == transfer_hints || hints == share_hints ? 3 : 4;
    const float gap = 14.0f;
    const float cy = 223.0f;

    float total = gap * (float)(count - 1);
    for (int i = 0; i < count; i++)
        total += hint_width(&hints[i]);

    float x = (TOP_W - total) * 0.5f;
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < 2 && hints[i].keys[k]; k++)
            x += ui_key_badge(hints[i].keys[k], x, cy) + 3.0f;
        x += 2.0f;
        ui_text_vcenter(hints[i].label, x, cy - 8.0f, 16.0f, TEXT_TINY, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
        x += ui_text_width(hints[i].label, TEXT_TINY) + gap;
    }
}

/* ---- Lyrics ------------------------------------------------------------------------------- */

#define LYRIC_X 24.0f

/* Fades text out toward the top and bottom of the lyrics area (there is no clipping). */
static float edge_fade(float y, float h)
{
    const float band = 18.0f;
    float top = (y + h * 0.3f - LYRIC_AREA_TOP) / band;
    float bottom = (LYRIC_AREA_BOTTOM - (y + h * 0.5f)) / band;
    float f = top < bottom ? top : bottom;
    return f <= 0.0f ? 0.0f : (f >= 1.0f ? 1.0f : f);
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

static void draw_lyric_words(const App *app, int first, int count, float scale, float x0, float top, int state,
                             uint32_t t, uint32_t line_begin, float max_alpha)
{
    const Lyrics *l = &app->lyrics;
    const float dim = 0.38f;
    float h = ui_line_height(scale);
    for (int i = first; i < first + count; i++) {
        const LyricWord *w = &l->words[i];
        float y = top + app->lyric_pos[i].y;
        float fade = edge_fade(y, h);
        if (fade <= 0.0f)
            continue;
        float light = 0.0f;
        float lift = 0.0f;
        if (state == 0) {
            /* The line being sung. */
            if (l->kind == LYRICS_WORDS) {
                light = word_light(w, t);
                lift = -1.5f * light;
            } else {
                float in = (float)(t - line_begin) / 250.0f; /* the whole line lights up */
                light = in >= 1.0f ? 1.0f : in;
            }
        }
        float alpha = (dim + (1.0f - dim) * light) * fade * max_alpha;
        ui_text(w->text, x0 + app->lyric_pos[i].x, y + lift, scale, ui_with_alpha(COL_TEXT, (uint8_t)(alpha * 255.0f)),
                UI_ALIGN_LEFT, 0.0f);
    }
}

/* The three dots of an instrumental break: they fill up as the break goes on, and breathe. */
static void draw_lyric_dots(const App *app, float x, float y, bool right, float progress, float fade)
{
    float breathe = app_animations(app) ? 1.0f + 0.12f * sinf((float)app->frame * 0.08f) : 1.0f;
    float start = right ? x + LYRIC_WIDTH - 40.0f : x + 4.0f;
    for (int k = 0; k < 3; k++) {
        float fill = progress * 3.0f - (float)k;
        fill = fill < 0.0f ? 0.0f : (fill > 1.0f ? 1.0f : fill);
        float alpha = (0.3f + 0.7f * fill) * fade;
        ui_circle(start + (float)k * 14.0f, y, 4.2f * breathe, ui_with_alpha(COL_TEXT, (uint8_t)(alpha * 255.0f)));
    }
}

static void draw_lyrics_header(const App *app)
{
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    const float x = 22.0f, y = 32.0f, size = 38.0f;
    if (app->cover_shown) {
        ui_round_rect(x - 1.0f, y - 1.0f, size + 2.0f, size + 2.0f, 5.0f, COL_PANEL_EDGE);
        ui_cover_draw(x, y, size);
    } else {
        ui_round_rect_vgrad(x, y, size, size, 6.0f, COL_PRIMARY_LIGHT, COL_PRIMARY);
        ui_icon_note(x + size * 0.5f, y + size * 0.5f + 1.0f, 18.0f, COL_TEXT_ON_PRIMARY);
    }
    char times[40], elapsed[16], total[16];
    format_time(elapsed, sizeof elapsed, app_position_ms(app));
    uint32_t duration = app_duration_ms(app);
    if (duration)
        format_time(total, sizeof total, duration);
    else
        snprintf(total, sizeof total, "--:--");
    snprintf(times, sizeof times, "%s / %s", elapsed, total);
    float times_w = ui_text_width(times, TEXT_SMALL);
    ui_text(times, 378.0f, y + 2.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_RIGHT, 0.0f);
    float tw = 378.0f - times_w - 10.0f - (x + size + 10.0f);
    ui_text(track->title, x + size + 10.0f, y, TEXT_BODY, COL_TEXT, UI_ALIGN_LEFT, tw);
    ui_text(track->artist[0] ? track->artist : "Unknown Artist", x + size + 10.0f, y + 20.0f, TEXT_SMALL,
            COL_TEXT_MUTED, UI_ALIGN_LEFT, tw + times_w);
    /* A thin progress line under the header. */
    float fraction = progress_fraction(app);
    ui_round_rect(22.0f, 75.0f, 356.0f, 3.0f, 1.5f, COL_SCROLL_TRACK);
    if (fraction > 0.0f)
        ui_round_rect(22.0f, 75.0f, 3.0f + 353.0f * fraction, 3.0f, 1.5f, COL_PRIMARY);
}

static void draw_lyrics(const App *app)
{
    const Lyrics *l = &app->lyrics;
    ui_panel(12.0f, 26.0f, 376.0f, 178.0f, 12.0f);
    draw_lyrics_header(app);

    uint32_t t = app_lyrics_time(app);
    int active = lyrics_line_at(l, t);
    float origin = LYRIC_AREA_TOP - app->anim.lyrics_scroll;
    bool timed = l->kind != LYRICS_STATIC;

    for (int i = 0; i < l->line_count; i++) {
        const LyricLine *line = &l->lines[i];
        const LyricBox *box = &app->lyric_box[i];
        float top = origin + box->top;
        if (top + box->height < LYRIC_AREA_TOP - 30.0f)
            continue;
        if (top - LYRIC_DOTS_H > LYRIC_AREA_BOTTOM)
            break;

        /* An instrumental break before this line: the dots, while it lasts. */
        if (box->gap_before) {
            uint32_t gap_start = i > 0 ? l->lines[i - 1].end : 0;
            if (t >= gap_start && t < line->begin) {
                float progress = (float)(t - gap_start) / (float)(line->begin - gap_start);
                float dot_y = top - LYRIC_DOTS_H * 0.5f;
                draw_lyric_dots(app, LYRIC_X, dot_y, line->right, progress, edge_fade(dot_y - 6.0f, 12.0f));
            }
        }

        /* 0 being sung, 1 sung, 2 still to come; untimed lyrics are all simply shown. */
        /*
         * The current line stays lit after its last word until the next line starts (as in other
         * players), except during a long instrumental break, where it dims once the dots appear.
         */
        bool break_after = i + 1 < l->line_count && app->lyric_box[i + 1].gap_before;
        bool still_lit = i == active && !(break_after && t >= line->end + 500u);
        int state = 2;
        if (!timed)
            state = 3;
        else if (still_lit || (t >= line->begin && t < line->end))
            state = 0;
        else if (t >= line->end)
            state = 1;
        float max_alpha = state == 3 ? 0.85f : 1.0f; /* untimed lyrics: all lines evenly readable */
        ui_depth(state == 0 ? -2.5f : 0.0f); /* in 3D the line being sung comes forward */
        draw_lyric_words(app, line->first, line->count, LYRIC_SCALE, LYRIC_X, top, state == 3 ? 0 : state, t,
                         line->begin, max_alpha);
        if (line->bg_count > 0)
            draw_lyric_words(app, line->bg_first, line->bg_count, LYRIC_BG_SCALE, LYRIC_X, top, state == 3 ? 0 : state,
                             t, line->begin, 0.85f);
        ui_pop();
    }

    /* Who wrote it, after the last line. */
    if (l->songwriters[0]) {
        float y = origin + app->lyrics_height + 6.0f;
        float fade = edge_fade(y, 14.0f);
        if (fade > 0.0f) {
            char credit[400];
            snprintf(credit, sizeof credit, T("Written by %s"), l->songwriters);
            ui_text(credit, LYRIC_X, y, TEXT_SMALL, ui_with_alpha(COL_TEXT_MUTED, (uint8_t)(fade * 255.0f)),
                    UI_ALIGN_LEFT, LYRIC_WIDTH);
        }
    }
}

/* ---- Visualizers (Now Playing > Visualizer) ------------------------------------------------ */

/* L+R+SELECT: how long the slowest things took since the app started. */
static void draw_perf(const App *app)
{
    static const char *const names[PERF_COUNT] = { "First picture", "Songs listed", "Song starts", "Picker fills",
                                                   "Other times" };
    const float x = 8.0f, y = 28.0f, w = 270.0f, row = 14.0f;
    ui_round_rect(x, y, w, row * (float)(PERF_COUNT + 1) + 10.0f, 8.0f, UI_RGBA(0x06, 0x0B, 0x14, 0xD0));
    const uint32_t ink = UI_RGBA(0xFF, 0xFF, 0xFF, 0xF0), dim = UI_RGBA(0xB8, 0xD0, 0xE8, 0xFF);
    static const char *const heads[4] = { "last", "average", "worst", "slowest frame" };
    static const float right[4] = { 118.0f, 160.0f, 196.0f, 262.0f };
    for (int i = 0; i < 4; i++)
        ui_text_vcenter(heads[i], x + right[i], y + 4.0f, row, TEXT_TINY, dim, UI_ALIGN_RIGHT, 0.0f);
    for (int k = 0; k < PERF_COUNT; k++) {
        const PerfMoment *m = &app->perf[k];
        float ry = y + 4.0f + row * (float)(k + 1);
        ui_text_vcenter(names[k], x + 8.0f, ry, row, TEXT_TINY, ink, UI_ALIGN_LEFT, 0.0f);
        const unsigned long values[4] = { m->last, m->count ? m->total / (unsigned)m->count : 0, m->worst, m->frame };
        for (int i = 0; i < 4; i++) {
            if (i < 3 ? !m->count : !m->frame)
                continue;
            char text[48];
            snprintf(text, sizeof text, i == 3 ? "%lu ms" : "%lu", values[i]);
            ui_text_vcenter(text, x + right[i], ry, row, TEXT_TINY, ink, UI_ALIGN_RIGHT, 0.0f);
        }
    }
}

/*
 * A visualizer's pictures and font are made the first time it shows. That takes the 3DS a tenth of a second or more, so
 * it is done in the background: until all is there the visualizer is drawn unseen (which asks for what it needs), and
 * then it fades in. Whatever it needs only later is made on the spot.
 */
static int  s_vis_ready = -1; /* the look (visualizer and light or dark) that has everything */
static bool s_vis_preparing;

bool screen_vis_preparing(void)
{
    return s_vis_preparing;
}

static int vis_look(const App *app, int vis, bool light)
{
    return vis * 2 + (light ? 1 : 0) + (vis == VIS_CUSTOM ? app->theme_generation * 256 : 0);
}

static bool prepare_vis(const App *app, int vis, bool light)
{
    if (vis == VIS_CUSTOM && !app->vistheme) {
        s_vis_ready = -1; /* the theme is still being read */
        s_vis_preparing = true;
        return false;
    }
    int look = vis_look(app, vis, light);
    if (look != s_vis_ready) {
        unsigned before = ui_put_off_count();
        ui_push(0.0f, 0.0f, 0.0f);
        vis_draw(app, vis);
        ui_pop();
        if (ui_put_off_count() == before)
            s_vis_ready = look;
    }
    s_vis_preparing = look != s_vis_ready;
    return !s_vis_preparing;
}

static void draw_top_screen(const App *app)
{
    int vis = app_visualizer(app);
    float shown = ease_out(app->anim.visual); /* fades in after switching visualizer */

    /* The full-screen visualizers take the whole upper screen (the lower one has the controls). */
    if (vis >= VIS_NOSTALGIC && player_current(&app->player)) {
        bool light = vis_is_light(app);
        /* Each visualizer covers the whole screen: a backing only shows while one fades in. */
        if (shown < 0.999f || s_vis_ready != vis_look(app, vis, light))
            ui_rect(0.0f, 0.0f, TOP_W, SCREEN_H, light ? COL_BG_TOP_HIGH : UI_RGBA(0x06, 0x0B, 0x14, 0xFF));
        if (prepare_vis(app, vis, light)) {
            ui_push(0.0f, 0.0f, shown);
            ui_sprites_eager(true);
            vis_draw(app, vis);
            ui_sprites_eager(false);
            ui_pop();
        }
        /* A soft band behind the clock and battery: dark text on light pictures, light on dark ones. */
        uint32_t band = light ? UI_RGBA(0xFF, 0xFF, 0xFF, 0xFF) : UI_RGBA(0x06, 0x0B, 0x14, 0xFF);
        ui_rect_vgrad(0.0f, 0.0f, TOP_W, 26.0f, ui_with_alpha(band, light ? 0x80 : 0x73), ui_with_alpha(band, 0));
        draw_status_bar_on(app, !light);
        return;
    }

    s_vis_preparing = false;
    draw_top_background(app);
    draw_status_bar(app);
    ui_push(0.0f, 0.0f, 0.3f + 0.7f * shown);
    /* The song card and the lyrics cross-fade when lyrics are switched on or off. */
    float lyrics = ease_out(app->anim.lyrics);
    if (lyrics < 0.999f) {
        ui_push(0.0f, -8.0f * lyrics, 1.0f - lyrics);
        draw_now_playing(app);
        ui_pop();
    }
    if (lyrics > 0.001f && app->lyric_box) {
        ui_push(0.0f, 8.0f * (1.0f - lyrics), lyrics);
        draw_lyrics(app);
        ui_pop();
    }
    ui_pop();
    draw_top_hints(app);
}

/* ==== Lower screen: library and controls =========================================== */

/* "12 songs", "37 artists"... for the header; "" when there is nothing to count. */
static void header_count(const App *app, char *out, size_t size)
{
    out[0] = '\0';
    if (app_list_mode(app) != LIST_ENTRIES)
        return;
    int n = app_list_count(app);
    switch (app_view(app)) {
    case VIEW_SONGS:
    case VIEW_ARTIST_SONGS:
    case VIEW_ALBUM_SONGS:
    case VIEW_PLAYLIST_SONGS:
    case VIEW_AUTO:
        snprintf(out, size, TN("%d song", "%d songs", n), n);
        break;
    case VIEW_PLAYLISTS:
        if (n > 1)
            snprintf(out, size, TN("%d playlist", "%d playlists", n - 1), n - 1);
        break;
    case VIEW_ARTISTS:
        snprintf(out, size, TN("%d artist", "%d artists", n), n);
        break;
    case VIEW_ALBUMS:
        snprintf(out, size, TN("%d album", "%d albums", n), n);
        break;
    case VIEW_FOLDERS:
        if (app->visible_songs > 0)
            snprintf(out, size, TN("%d song", "%d songs", app->visible_songs), app->visible_songs);
        else if (app->visible_folders > 0)
            snprintf(out, size, TN("%d folder", "%d folders", app->visible_folders), app->visible_folders);
        break;
    default:
        break;
    }
}

static void draw_header(const App *app)
{
    ui_rect_vgrad(0.0f, 0.0f, BOTTOM_W, HEADER_H, COL_HEADER_TOP, COL_HEADER_BOTTOM);
    ui_rect_vgrad(0.0f, 0.0f, BOTTOM_W, HEADER_H * 0.5f, ui_with_alpha(COL_WHITE, 0x50),
                  ui_with_alpha(COL_WHITE, 0x10));
    ui_rect(0.0f, HEADER_H - 1.0f, BOTTOM_W, 1.0f, COL_PRIMARY_DARK);

    /* Left: Back button, or the app's note mark at the top level. */
    float left = 30.0f;
    UiRect back;
    if (app_button_rect(app, BTN_BACK, &back)) {
        float dy = ui_button(back, UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_BACK), true);
        ui_icon_chevron(back.x + 12.0f, back.y + back.h * 0.5f + dy, 9.0f, true, COL_PRIMARY_INK);
        ui_text_vcenter("Back", back.x + 21.0f, back.y + dy, back.h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
        left = back.x + back.w + 6.0f;
    } else {
        ui_icon_note(16.0f, HEADER_H * 0.5f, 12.0f, COL_TEXT_ON_PRIMARY);
    }

    /* Right: Settings (gear) button. */
    float right = BOTTOM_W - 6.0f;
    UiRect gear;
    if (app_button_rect(app, BTN_SETTINGS, &gear)) {
        bool pressed = app_button_pressed(app, BTN_SETTINGS);
        float dy = ui_button(gear, UI_BUTTON_SECONDARY, pressed, true);
        ui_icon_gear(gear.x + gear.w * 0.5f, gear.y + gear.h * 0.5f + dy, 16.0f, COL_PRIMARY_INK,
                     pressed ? COL_CHIP_BG : COL_PANEL_TOP);
        right = gear.x - 6.0f;
    }
    UiRect find;
    if (app_button_rect(app, BTN_SEARCH, &find)) {
        bool pressed = app_button_pressed(app, BTN_SEARCH);
        float dy = ui_button(find, UI_BUTTON_SECONDARY, pressed, true);
        ui_icon_search(find.x + find.w * 0.5f, find.y + find.h * 0.5f + dy, 17.0f, COL_PRIMARY_INK,
                       pressed ? COL_CHIP_BG : COL_PANEL_TOP);
        right = find.x - 6.0f;
    }

    /* Beside it: loading spinner or how many things the list holds. */
    if (!app->settings_open && !app->now_open && !app->queue_open) {
        char count[64] = "";
        header_count(app, count, sizeof count);
        if (app_list_busy(app)) {
            ui_spinner(right - 9.0f, HEADER_H * 0.5f, 7.0f, COL_TEXT_ON_PRIMARY, app->frame);
            right -= 24.0f;
        } else if (count[0]) {
            float count_w = ui_text_width(count, TEXT_TINY);
            if (count_w > 56.0f)
                count_w = 56.0f;
            ui_text_vcenter(count, right, 0.0f, HEADER_H, TEXT_TINY, COL_TEXT_ON_PRIMARY, UI_ALIGN_RIGHT, 56.0f);
            right -= count_w + 8.0f;
        }
    }

    /* Title: centred on the screen when there is room; fades in when it changes. */
    const char *title = app_header_title(app);
    float max_w = right - left;
    float title_w = ui_text_width(title, TEXT_HEADING);
    if (title_w > max_w)
        title_w = max_w;
    float cx = BOTTOM_W * 0.5f;
    if (cx - title_w * 0.5f < left)
        cx = left + title_w * 0.5f;
    if (cx + title_w * 0.5f > right)
        cx = right - title_w * 0.5f;

    float e = ease_out((float)app->anim.title_frame / 10.0f);
    ui_push(0.0f, 6.0f * (1.0f - e), e);
    ui_text_vcenter(title, cx + 1.0f, 1.0f, HEADER_H, TEXT_HEADING, COL_TEXT_SHADOW, UI_ALIGN_CENTER, max_w);
    ui_text_vcenter(title, cx, 0.0f, HEADER_H, TEXT_HEADING, COL_TEXT_ON_PRIMARY, UI_ALIGN_CENTER, max_w);
    ui_pop();
}

/* Rows arrive one after another when a list changes. Returns false once settled. */
static bool row_entrance(const App *app, int visible_index, float *dx, float *dy, float *alpha)
{
    float p = ((float)app->anim.list_frame - (float)visible_index * 1.5f) / 9.0f;
    if (p >= 1.0f)
        return false;
    float e = ease_out(p);
    *dx = (float)app->anim.list_dir * 40.0f * (1.0f - e);
    *dy = app->anim.list_dir == 0 ? 8.0f * (1.0f - e) : 0.0f;
    *alpha = e;
    return true;
}

static bool list_entering(const App *app)
{
    return app->anim.list_frame < 24;
}

/* The selected row's highlight: an outline plus a tinted fill, so focus is a shape, not just a colour. */
static void draw_highlight(float y, float row_h, bool pressed)
{
    const float left = 4.0f;
    const float right = LIST_RIGHT;
    ui_round_rect(left, y + 1.0f, right - left, row_h - 2.0f, 8.0f, COL_FOCUS);
    ui_round_rect(left + 2.0f, y + 3.0f, right - left - 4.0f, row_h - 6.0f, 6.0f,
                  pressed ? COL_PRESSED_ROW : COL_FOCUS_SOFT);
}

static void draw_row(const App *app, int index, float y)
{
    ListRow row;
    app_list_row(app, index, &row);
    const float row_h = app->list.row_height;
    if (row.moving) {
        /* Lifted off the list: a shadow and a solid accent edge. */
        ui_round_rect(6.0f, y + 3.0f, LIST_RIGHT - 4.0f, row_h - 1.0f, 8.0f, COL_SHADOW);
        ui_round_rect(4.0f, y, LIST_RIGHT - 4.0f, row_h, 8.0f, COL_PRIMARY);
        ui_round_rect(6.0f, y + 2.0f, LIST_RIGHT - 8.0f, row_h - 4.0f, 6.0f, COL_PANEL_TOP);
    }
    const ListView *lv = &app->list;
    const float left = 4.0f;
    const float right = LIST_RIGHT;
    const float cy = y + row_h * 0.5f;
    bool selected = index == lv->selected;
    bool pressed = index == lv->pressed_row;
    uint32_t background = selected ? (pressed ? COL_PRESSED_ROW : COL_FOCUS_SOFT) : COL_LIST_BG;

    if (pressed && !selected) {
        background = COL_PRESSED_ROW;
        ui_round_rect(left, y + 1.0f, right - left, row_h - 2.0f, 8.0f, background);
    } else if (!selected && index + 1 != lv->selected) {
        ui_rect(32.0f, y + row_h - 1.0f, right - 36.0f, 1.0f, COL_DIVIDER);
    }

    /* Albums show their covers, larger in Spaced rows. */
    float text_x = 32.0f;
    int cover = row.icon == ROW_ICON_ALBUM ? app_row_cover(app, index) : -1;
    if (row.icon == ROW_ICON_ALBUM && row_h > 32.0f && app_view(app) == VIEW_ALBUMS)
        text_x = 46.0f;
    if (cover >= 0) {
        float size = text_x > 32.0f ? row_h - 6.0f : row_h - 5.0f;
        if (size > 23.0f && text_x <= 32.0f)
            size = 23.0f;
        ui_home_cover_draw(cover, (text_x + 4.0f - size) * 0.5f + 1.0f, cy - size * 0.5f, size);
    } else if (row.checkable) {
        ui_circle(19.0f, cy, 9.0f, row.checked ? COL_PRIMARY : COL_TEXT_MUTED);
        if (row.checked)
            ui_icon_check(19.0f, cy + 0.5f, 9.0f, COL_TEXT_ON_PRIMARY);
        else
            ui_circle(19.0f, cy, 7.5f, background);
    } else switch (row.icon) {
    case ROW_ICON_FOLDER:
        ui_icon_folder(19.0f, cy, 13.0f);
        break;
    case ROW_ICON_UNSUPPORTED:
        ui_icon_warning(19.0f, cy, 13.0f);
        break;
    case ROW_ICON_ARTIST:
        ui_icon_person(19.0f, cy, 14.0f, COL_ICON);
        break;
    case ROW_ICON_ALBUM:
        ui_icon_disc(text_x > 32.0f ? 25.0f : 19.0f, cy, text_x > 32.0f ? 20.0f : 14.0f, COL_ICON, background);
        break;
    case ROW_ICON_PLAYLIST:
        ui_icon_list(19.0f, cy, 13.0f, COL_ICON);
        break;
    case ROW_ICON_SEARCH:
        ui_icon_search(19.0f, cy, 15.0f, COL_PRIMARY_INK, background);
        break;
    case ROW_ICON_RECENT:
        ui_icon_clock(19.0f, cy, 14.0f, COL_ICON, background);
        break;
    case ROW_ICON_MOST:
        ui_icon_rising(19.0f, cy, 13.0f, COL_ICON);
        break;
    case ROW_ICON_FAVORITE:
        ui_icon_heart(19.0f, cy, 14.0f, COL_HEART);
        break;
    case ROW_ICON_NEW:
        ui_circle(19.0f, cy, 9.0f, COL_PRIMARY);
        ui_icon_plus(19.0f, cy, 9.0f, COL_TEXT_ON_PRIMARY);
        break;
    case ROW_ICON_SONG:
        if (row.now_playing && app->player.status == PLAYBACK_PAUSED)
            ui_icon_pause(19.0f, cy, 11.0f, COL_FOCUS);
        else if (row.now_playing)
            ui_icon_levels(19.0f, cy, 13.0f, COL_FOCUS, app->frame, app_is_playing(app) && app_animations(app));
        else
            ui_icon_note(19.0f, cy, 13.0f, COL_ICON);
        break;
    }

    /* Right edge: chevron, "Not supported" or a format chip. */
    float end = right - 8.0f;
    if (row.moving) {
        /* Picked up: a grip, and arrows saying it can go up or down. */
        for (int i = -1; i <= 1; i++)
            ui_round_rect(right - 24.0f, cy + (float)i * 4.5f - 1.0f, 14.0f, 2.0f, 1.0f, COL_PRIMARY_INK);
        ui_icon_arrow(right - 36.0f, cy - 5.0f, 7.0f, true, COL_PRIMARY_INK);
        ui_icon_arrow(right - 36.0f, cy + 5.0f, 7.0f, false, COL_PRIMARY_INK);
        end = right - 46.0f;
    } else if (row.chevron) {
        ui_icon_chevron(right - 12.0f, cy, 8.0f, false, COL_TEXT_MUTED);
        end = right - 22.0f;
    } else if (row.unsupported || row.missing) {
        const char *tag = row.missing ? "Not found" : "Not supported";
        ui_text_vcenter(tag, end, y, row_h, TEXT_TINY, COL_WARNING_TEXT, UI_ALIGN_RIGHT, 0.0f);
        end -= ui_text_width(tag, TEXT_TINY) + 6.0f;
    } else if (row.chip) {
        float chip_w = ui_chip_width(row.chip);
        ui_chip(row.chip, end - chip_w, cy, COL_CHIP_BG, COL_PRIMARY_INK);
        end -= chip_w + 6.0f;
    }

    /* Secondary detail (artist, album, count) in muted text before that. */
    if (row.detail[0]) {
        float detail_w = ui_text_width(row.detail, TEXT_SMALL);
        float max_detail = (end - text_x) * 0.42f;
        if (detail_w > max_detail)
            detail_w = max_detail;
        ui_text_vcenter(row.detail, end, y, row_h, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_RIGHT, max_detail);
        end -= detail_w + 8.0f;
    }

    uint32_t ink = (row.unsupported || row.missing) ? COL_TEXT_MUTED
                 : (row.now_playing || row.icon == ROW_ICON_NEW || (row.icon == ROW_ICON_SEARCH && app_view(app) == VIEW_SEARCH) ? COL_PRIMARY_INK : COL_TEXT);
    ui_text_vcenter(row.title, text_x, y, row_h, TEXT_BODY, ink, UI_ALIGN_LEFT, end - text_x);
}

/* A list's scroll bar, for a list starting at list_y. */
static void draw_scrollbar_at(const ListView *lv, float list_y)
{
    float max = listview_max_scroll(lv);
    if (max <= 0.0f)
        return;

    const float x = 309.0f, w = 5.0f;
    const float track_y = list_y + 4.0f, track_h = lv->view_height - 8.0f;
    float content = (float)lv->count * lv->row_height;
    float thumb_h = track_h * lv->view_height / content;
    if (thumb_h < 18.0f)
        thumb_h = 18.0f;
    float thumb_y = track_y + (track_h - thumb_h) * (lv->scroll / max);

    ui_round_rect(x, track_y, w, track_h, w * 0.5f, COL_SCROLL_TRACK);
    ui_round_rect(x, thumb_y, w, thumb_h, w * 0.5f, COL_SCROLL_THUMB);
}

static void draw_scrollbar(const ListView *lv)
{
    draw_scrollbar_at(lv, LIST_Y);
}

/* While the scroll bar is held: a wider, highlighted thumb and the letter beside it. */
static void draw_scrub(const App *app)
{
    const ListView *lv = &app->list;
    float max = listview_max_scroll(lv);
    if (max <= 0.0f)
        return;
    float content = (float)lv->count * lv->row_height;
    float thumb_h = LIST_SCROLL_TRACK_H * lv->view_height / content;
    if (thumb_h < 18.0f)
        thumb_h = 18.0f;
    float thumb_y = LIST_SCROLL_TRACK_Y + (LIST_SCROLL_TRACK_H - thumb_h) * (lv->scroll / max);
    ui_round_rect(305.0f, thumb_y, 10.0f, thumb_h, 5.0f, COL_FOCUS);

    if (!app->scrub_initial[0])
        return;
    const float size = 44.0f;
    float cy = thumb_y + thumb_h * 0.5f;
    float by = cy - size * 0.5f;
    if (by < LIST_Y + 4.0f)
        by = LIST_Y + 4.0f;
    if (by + size > LIST_Y + LIST_H - 4.0f)
        by = LIST_Y + LIST_H - 4.0f - size;
    float bx = 250.0f;
    ui_round_rect(bx + 1.0f, by + 2.0f, size, size, 12.0f, COL_SHADOW);
    ui_round_rect_vgrad(bx, by, size, size, 12.0f, COL_PRIMARY_LIGHT, COL_PRIMARY);
    ui_gloss(bx, by, size, size, 12.0f);
    ui_text_vcenter(app->scrub_initial, bx + size * 0.5f, by, size, TEXT_TITLE * 1.3f, COL_TEXT_ON_PRIMARY,
                    UI_ALIGN_CENTER, size - 6.0f);
}

static void draw_list(const App *app)
{
    const ListView *lv = &app->list;
    ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, COL_LIST_BG);

    int first = (int)(lv->scroll / lv->row_height);
    if (first < 0)
        first = 0;
    int count = app_list_count(app);
    bool entering = list_entering(app);
    bool pressed_selected = lv->pressed_row >= 0 && lv->pressed_row == lv->selected;

    /* Once settled, the highlight glides between rows on its own. */
    if (!entering && lv->selected >= 0 && lv->selected < count)
        draw_highlight(LIST_Y + app->anim.highlight - lv->scroll, lv->row_height, pressed_selected);

    for (int i = first; i < lv->count && i < count; i++) {
        float y = LIST_Y + (float)i * lv->row_height - lv->scroll;
        if (y >= LIST_Y + LIST_H)
            break;
        float dx = 0.0f, dy = 0.0f, alpha = 1.0f;
        bool moving = entering && row_entrance(app, i - first, &dx, &dy, &alpha);
        if (moving)
            ui_push(dx, dy, alpha);
        if (entering && i == lv->selected)
            draw_highlight(y, lv->row_height, pressed_selected);
        draw_row(app, i, y);
        if (moving)
            ui_pop();
    }
    draw_scrollbar(lv);
    if (app->scrub_list)
        draw_scrub(app);

    /* A folder being opened replaces this list; a library rescan only shows the header spinner. */
    if (app_view(app) == VIEW_FOLDERS && app_list_busy(app)) {
        ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, ui_with_alpha(COL_LIST_BG, 0xB8));
        ui_spinner(BOTTOM_W * 0.5f, LIST_Y + LIST_H * 0.5f - 10.0f, 11.0f, COL_ICON, app->frame);
        ui_text("Opening folder...", BOTTOM_W * 0.5f, LIST_Y + LIST_H * 0.5f + 8.0f, TEXT_SMALL,
                COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
    }
}

/* ---- Home: cards ------------------------------------------------------------------------------ */

static void draw_focus_ring(UiRect r, float radius);

typedef struct {
    uint32_t top, bottom, edge;
} CardTint;

/* The automatic playlists' cards: aqua, sunset and pink glass. */
static const CardTint k_card_tints[3] = {
    { UI_RGBA(0x72, 0xD9, 0xF6, 0xFF), UI_RGBA(0x1B, 0x86, 0xD2, 0xFF), UI_RGBA(0x15, 0x6E, 0xAE, 0xFF) },
    { UI_RGBA(0xFF, 0xC8, 0x6E, 0xFF), UI_RGBA(0xEE, 0x72, 0x35, 0xFF), UI_RGBA(0xC4, 0x57, 0x20, 0xFF) },
    { UI_RGBA(0xFF, 0xA2, 0xC6, 0xFF), UI_RGBA(0xE2, 0x4C, 0x84, 0xFF), UI_RGBA(0xBB, 0x35, 0x66, 0xFF) },
};

/* A scale at which the text fits `max_w` (never larger than `scale`). */
static float fit_scale(const char *text, float scale, float max_w)
{
    float w = ui_text_width(text, scale);
    return w > max_w && w > 0.0f ? scale * max_w / w : scale;
}

static void draw_home_icon(RowIcon icon, float cx, float cy, float s, uint32_t ink, uint32_t background)
{
    switch (icon) {
    case ROW_ICON_RECENT:   ui_icon_clock(cx, cy, s, ink, background); break;
    case ROW_ICON_MOST:     ui_icon_rising(cx, cy, s * 0.9f, ink); break;
    case ROW_ICON_FAVORITE: ui_icon_heart(cx, cy + s * 0.04f, s, ink); break;
    case ROW_ICON_SONG:     ui_icon_note(cx, cy, s, ink); break;
    case ROW_ICON_ARTIST:   ui_icon_person(cx, cy, s, ink); break;
    case ROW_ICON_ALBUM:    ui_icon_disc(cx, cy, s, ink, background); break;
    case ROW_ICON_PLAYLIST: ui_icon_list(cx, cy, s * 0.92f, ink); break;
    case ROW_ICON_FOLDER:   ui_icon_folder(cx, cy, s * 0.92f); break;
    default:                break;
    }
}

/* An automatic playlist: a glossy coloured card with its icon, name and size. */
static void draw_home_big(const App *app, int card, UiRect r, bool pressed)
{
    ListRow row;
    app_list_row(app, card, &row);
    const CardTint *t = &k_card_tints[card - HOME_RECENT];
    float y = r.y + (pressed ? 1.0f : 0.0f);
    ui_round_rect(r.x, r.y + 2.0f, r.w, r.h, 12.0f, COL_SHADOW);
    ui_round_rect(r.x, y, r.w, r.h, 12.0f, t->edge);
    ui_round_rect_vgrad(r.x + 1.0f, y + 1.0f, r.w - 2.0f, r.h - 2.0f, 11.0f, t->top, t->bottom);
    ui_gloss(r.x + 1.0f, y + 1.0f, r.w - 2.0f, r.h - 2.0f, 11.0f);

    /* The icon on a white bubble. */
    float ix = r.x + 23.0f, iy = y + 23.0f;
    ui_circle(ix, iy + 1.0f, 15.0f, ui_with_alpha(t->edge, 0x60));
    ui_circle(ix, iy, 15.0f, COL_WHITE);
    draw_home_icon(row.icon, ix, iy, 17.0f, t->bottom, COL_WHITE);

    /* Up to three covers of its first songs, fanned out on the right. */
    for (int i = HOME_COVERS - 1; i >= 0; i--) {
        if (!app_home_cover_ready(app, card - HOME_RECENT, i))
            continue;
        float size = 34.0f - (float)i * 4.0f;
        float cx = r.x + r.w - 22.0f - (float)i * 9.0f, cy = y + 24.0f - (float)i * 1.0f;
        ui_round_rect(cx - size * 0.5f - 1.0f, cy - size * 0.5f + 1.0f, size + 2.0f, size + 2.0f, 5.0f,
                      ui_with_alpha(t->edge, 0x80));
        ui_home_cover_draw((card - HOME_RECENT) * HOME_COVERS + i, cx - size * 0.5f, cy - size * 0.5f, size);
    }

    float max_w = r.w - 14.0f;
    float scale = fit_scale(row.title, TEXT_BODY, max_w);
    ui_text_vcenter(row.title, r.x + 8.0f, y + r.h - 40.0f + 1.0f, 18.0f, scale, ui_with_alpha(t->edge, 0xC0),
                    UI_ALIGN_LEFT, 0.0f);
    ui_text_vcenter(row.title, r.x + 7.0f, y + r.h - 40.0f, 18.0f, scale, COL_WHITE, UI_ALIGN_LEFT, 0.0f);
    char line[64] = "";
    if (row.detail[0] >= '0' && row.detail[0] <= '9') {
        int n = atoi(row.detail);
        if (n == 0)
            snprintf(line, sizeof line, T("Nothing yet"));
        else
            snprintf(line, sizeof line, card == HOME_MOST_PLAYED ? TN("%d song + stats", "%d songs + stats", n)
                                                                 : TN("%d song", "%d songs", n), n);
    }
    ui_text_vcenter(line, r.x + 7.0f, y + r.h - 22.0f, 14.0f, fit_scale(line, TEXT_TINY, max_w), ui_with_alpha(COL_WHITE, 0xE8),
                    UI_ALIGN_LEFT, max_w);
    if (pressed)
        ui_round_rect(r.x, y, r.w, r.h, 12.0f, ui_with_alpha(COL_INK_DARK, 0x30));
}

/* A part of the library: a glass tile with its icon, name and count. */
static void draw_home_small(const App *app, int card, UiRect r, bool selected, bool pressed)
{
    ListRow row;
    app_list_row(app, card, &row);
    float y = r.y + (pressed ? 1.0f : 0.0f);
    ui_round_rect(r.x, r.y + 2.0f, r.w, r.h, 10.0f, COL_SHADOW);
    ui_round_rect(r.x, y, r.w, r.h, 10.0f, COL_PANEL_EDGE);
    uint32_t fill = pressed ? COL_PRESSED_ROW : (selected ? COL_FOCUS_SOFT : COL_PANEL_TOP);
    ui_round_rect_vgrad(r.x + 1.0f, y + 1.0f, r.w - 2.0f, r.h - 2.0f, 9.0f, fill,
                        pressed || selected ? fill : COL_PANEL_BOTTOM);
    ui_gloss(r.x + 1.0f, y + 1.0f, r.w - 2.0f, r.h - 2.0f, 9.0f);

    float cx = r.x + r.w * 0.5f;
    draw_home_icon(row.icon, cx, y + 19.0f, 18.0f, COL_ICON, fill);
    ui_text_vcenter(row.title, cx, y + 31.0f, 15.0f, fit_scale(row.title, TEXT_SMALL, r.w - 6.0f), COL_TEXT,
                    UI_ALIGN_CENTER, 0.0f);
    if (row.detail[0])
        ui_text_vcenter(row.detail, cx, y + 45.0f, 12.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_CENTER, r.w - 6.0f);
}

static void draw_home(const App *app)
{
    ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, COL_BG_BOTTOM);
    int selected = app->list.selected;
    /* The focus ring glides from card to card, like the list highlight. */
    const AppAnim *a = &app->anim;
    if (a->home_w > 0.0f)
        draw_focus_ring((UiRect){ a->home_x, a->home_y, a->home_w, a->home_h }, a->home_r);
    for (int card = 0; card < HOME_COUNT; card++) {
        UiRect r = app_home_card_rect(card);
        float dx = 0.0f, dy = 0.0f, alpha = 1.0f;
        bool moving = list_entering(app) && row_entrance(app, card, &dx, &dy, &alpha);
        if (moving)
            ui_push(dx, dy, alpha);
        bool pressed = app->home_pressed == card;
        if (card <= HOME_FAVORITES)
            draw_home_big(app, card, r, pressed);
        else
            draw_home_small(app, card, r, card == selected, pressed);
        if (moving)
            ui_pop();
    }
}

static void draw_state_card(const App *app, ListMode mode)
{
    const Browser *b = &app->browser;
    const Library *lib = &app->library;
    bool folders = app_view(app) == VIEW_FOLDERS;
    const float x = 14.0f, y = 38.0f, w = 292.0f, h = 152.0f;
    const float cx = BOTTOM_W * 0.5f;
    const float icon_cy = y + 22.0f;
    const char *title = "";
    const char *body = "";
    const char *action = NULL;
    char body_buf[400];

    ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, COL_BG_BOTTOM);
    if (mode == LIST_BLANK)
        return;

    float dx = 0.0f, dy = 0.0f, alpha = 1.0f;
    bool moving = row_entrance(app, 0, &dx, &dy, &alpha);
    if (moving)
        ui_push(dx, dy, alpha);
    ui_panel(x, y, w, h, 12.0f);

    switch (mode) {
    case LIST_LOADING:
        ui_spinner(cx, icon_cy + 2.0f, 11.0f, COL_ICON, app->frame);
        title = "Loading your music";
        if (folders || !lib->scanning) {
            body = "Reading folders on the SD card...";
        } else if (lib->walking) {
            snprintf(body_buf, sizeof body_buf, T("Looking for songs... %d found so far."), library_scan_found(lib));
            body = body_buf;
        } else {
            snprintf(body_buf, sizeof body_buf, T("Reading song details: %d to go. This is only slow the first time."),
                     library_scan_tags_left(lib));
            body = body_buf;
        }
        break;

    case LIST_MISSING:
        ui_icon_folder(cx, icon_cy, 22.0f);
        title = "No Music folder yet";
        body = "Create a folder named \"Music\" at the top level of the SD card, copy your songs into it, "
               "then check again.";
        action = "Check again";
        break;

    case LIST_ERROR:
        ui_icon_error(cx, icon_cy, 22.0f);
        title = "Can't read the SD card";
        snprintf(body_buf, sizeof body_buf,
                 T("Make sure the SD card is inserted properly, then try again. (Error %d)"),
                 folders ? b->error_code : lib->error_code);
        body = body_buf;
        action = "Try again";
        break;

    case LIST_EMPTY: {
        if (app_view(app) == VIEW_AUTO) {
            static const char *const titles[AUTO_COUNT] = { "No songs yet", "Nothing played yet",
                                                            "No favorites yet" };
            static const char *const bodies[AUTO_COUNT] = {
                "Songs you add to the Music folder show here, newest first.",
                "Songs you listen to (at least half way) show here, the ones you play most first.",
                "Tap the heart on Now Playing, or hold A on a song and choose \"Add to Favorites\".",
            };
            int k = app->nav[app->nav_depth - 1].group;
            if (k < 0 || k >= AUTO_COUNT)
                k = 0;
            if (k == AUTO_FAVORITES)
                ui_icon_heart(cx, icon_cy, 22.0f, COL_HEART);
            else if (k == AUTO_MOST_PLAYED)
                ui_icon_rising(cx, icon_cy, 20.0f, COL_ICON);
            else
                ui_icon_clock(cx, icon_cy, 22.0f, COL_ICON, COL_PANEL_TOP);
            title = titles[k];
            body = bodies[k];
            action = "Go back";
            break;
        }
        if (app_view(app) == VIEW_PLAYLIST_SONGS) {
            ui_icon_list(cx, icon_cy, 22.0f, COL_ICON);
            title = "This playlist is empty";
            body = "To add music, hold A (or touch and hold) on a song, artist or album, "
                   "then choose \"Add to a playlist\".";
            action = "Go back";
            break;
        }
        if (!folders) {
            ui_icon_note(cx, icon_cy, 22.0f, COL_ICON);
            title = "No songs found";
            snprintf(body_buf, sizeof body_buf,
                     T("Add %s files to the Music folder on the SD card, then check again."), format_list(true));
            body = body_buf;
            action = "Check again";
            break;
        }
        bool root = browser_at_root(b);
        ui_icon_note(cx, icon_cy, 22.0f, COL_ICON);
        title = root ? "Your Music folder is empty" : "This folder is empty";
        action = root ? "Check again" : "Go back";
        int hidden = b->hidden_count;
        if (hidden > 0) {
            snprintf(body_buf, sizeof body_buf,
                     TN("Add %s files. %d other file here is hidden because it's not music.",
                        "Add %s files. %d other files here are hidden because they're not music.", hidden),
                     format_list(true), hidden);
            body = body_buf;
        } else {
            snprintf(body_buf, sizeof body_buf, T("Add %s files to see them here."), format_list(true));
            body = body_buf;
        }
        break;
    }

    default:
        break;
    }

    ui_text(title, cx, y + 40.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, w - 24.0f);
    ui_text_wrapped(body, cx, y + 62.0f, TEXT_SMALL, COL_TEXT_MUTED, w - 32.0f, 3, UI_ALIGN_CENTER);

    UiRect r;
    if (action && app_button_rect(app, BTN_STATE_ACTION, &r)) {
        float bdy = ui_button(r, UI_BUTTON_PRIMARY, app_button_pressed(app, BTN_STATE_ACTION), true);
        float badge_w = ui_key_badge_width("A");
        float total = badge_w + 5.0f + ui_text_width(action, TEXT_SMALL);
        float bx = r.x + (r.w - total) * 0.5f;
        ui_key_badge("A", bx, r.y + r.h * 0.5f + bdy);
        ui_text_vcenter(action, bx + badge_w + 5.0f, r.y + bdy, r.h, TEXT_SMALL, COL_TEXT_ON_PRIMARY,
                        UI_ALIGN_LEFT, 0.0f);
    }
    if (moving)
        ui_pop();
}

/* ---- Now Playing screen ---------------------------------------------------------------------- */

static void draw_timebar(const App *app)
{
    bool seekable = app_can_seek(app);
    float fraction = progress_fraction(app);
    float knob_x = NOW_BAR_X + NOW_BAR_W * fraction;
    float bar_cy = NOW_BAR_Y + 4.0f;

    ui_round_rect(NOW_BAR_X, NOW_BAR_Y, NOW_BAR_W, 8.0f, 4.0f, COL_SCROLL_TRACK);
    if (fraction > 0.0f)
        ui_round_rect_vgrad(NOW_BAR_X, NOW_BAR_Y, 8.0f + (NOW_BAR_W - 8.0f) * fraction, 8.0f, 4.0f,
                            COL_PRIMARY_LIGHT, COL_PRIMARY);

    if (seekable) {
        float r = app->scrubbing ? 11.0f : 9.0f;
        ui_circle(knob_x, bar_cy + 1.5f, r, COL_SHADOW);
        ui_circle(knob_x, bar_cy, r, COL_PANEL_EDGE);
        ui_circle(knob_x, bar_cy, r - 1.5f, COL_PANEL_TOP);
        ui_circle(knob_x, bar_cy, r * 0.42f, app->scrubbing ? COL_FOCUS : COL_PRIMARY);
    }

    char elapsed[16];
    char total[16];
    format_time(elapsed, sizeof elapsed, app_position_ms(app));
    uint32_t duration = app_duration_ms(app);
    if (duration > 0)
        format_time(total, sizeof total, duration);
    else
        snprintf(total, sizeof total, "--:--");
    ui_text(elapsed, NOW_BAR_X - 4.0f, NOW_BAR_Y + 13.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 0.0f);
    ui_text(total, NOW_BAR_X + NOW_BAR_W + 4.0f, NOW_BAR_Y + 13.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_RIGHT, 0.0f);

    /* While dragging, a bubble above the knob shows where the song will continue. */
    if (app->scrubbing && seekable) {
        float bw = ui_text_width(elapsed, TEXT_SMALL) + 14.0f;
        float bx = knob_x - bw * 0.5f;
        if (bx < 4.0f)
            bx = 4.0f;
        if (bx + bw > BOTTOM_W - 4.0f)
            bx = BOTTOM_W - 4.0f - bw;
        ui_round_rect(bx, NOW_BAR_Y - 24.0f, bw, 18.0f, 9.0f, COL_FOCUS);
        ui_text_vcenter(elapsed, bx + bw * 0.5f, NOW_BAR_Y - 24.0f, 18.0f, TEXT_SMALL, COL_WHITE, UI_ALIGN_CENTER, 0.0f);
    }
}

/* The D-Pad focus: a ring in the highlight colour around the focused control. */
static void draw_focus_ring(UiRect r, float radius)
{
    ui_round_rect(r.x - 3.0f, r.y - 3.0f, r.w + 6.0f, r.h + 6.0f, radius + 3.0f, COL_FOCUS);
    ui_round_rect(r.x - 1.0f, r.y - 1.0f, r.w + 2.0f, r.h + 2.0f, radius + 1.0f, COL_BG_BOTTOM);
}

/* A round toggle (shuffle, repeat): filled when on, with a dot under the icon, plain when off. */
static void draw_toggle(const App *app, ButtonId id, bool on, NowFocus focus, float *cx, float *cy, uint32_t *ink)
{
    (void)focus;
    UiRect r;
    if (!app_button_rect(app, id, &r))
        return;
    bool enabled = app_button_enabled(app, id);
    float dy = ui_button(r, on ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, app_button_pressed(app, id), enabled);
    *cx = r.x + r.w * 0.5f;
    *cy = r.y + r.h * 0.5f + dy - (on ? 3.0f : 0.0f);
    *ink = !enabled ? COL_DISABLED_ICON : (on ? COL_TEXT_ON_PRIMARY : COL_TEXT_MUTED);
    if (on && enabled)
        ui_circle(*cx, r.y + r.h - 7.0f + dy, 2.0f, COL_TEXT_ON_PRIMARY);
}

static void now_control(const App *app, ButtonId id, NowFocus focus, UiButtonStyle style, float *cx, float *cy,
                        uint32_t *ink)
{
    (void)focus;
    UiRect r;
    if (!app_button_rect(app, id, &r))
        return;
    bool enabled = app_button_enabled(app, id);
    float dy = ui_button(r, style, app_button_pressed(app, id), enabled);
    *cx = r.x + r.w * 0.5f;
    *cy = r.y + r.h * 0.5f + dy;
    *ink = !enabled ? COL_DISABLED_ICON : (style == UI_BUTTON_PRIMARY ? COL_TEXT_ON_PRIMARY : COL_PRIMARY_INK);
}

static void draw_sleep_button(const App *app)
{
    UiRect r;
    if (!app_button_rect(app, BTN_SLEEP, &r))
        return;
    uint32_t left = app_sleep_remaining_ms(app);
    bool running = left > 0;
    float dy = ui_button(r, running ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_SLEEP),
                         app_button_enabled(app, BTN_SLEEP));
    uint32_t ink = running ? COL_TEXT_ON_PRIMARY : COL_PRIMARY_INK;
    char label[96];
    snprintf(label, sizeof label, "%s", T("Sleep"));
    if (running)
        format_time(label, sizeof label, left + 999u); /* round up: never show 0:00 while running */
    float scale = running ? TEXT_SMALL : fit_scale(label, TEXT_SMALL, r.w - 24.0f);
    float w = 16.0f + ui_text_width(label, scale);
    float x = r.x + (r.w - w) * 0.5f;
    if (running && w > r.w - 6.0f) { /* hours: the time alone */
        ui_text_vcenter(label, r.x + r.w * 0.5f, r.y + dy, r.h, TEXT_SMALL, COL_TEXT_ON_PRIMARY, UI_ALIGN_CENTER, 0.0f);
        return;
    }
    ui_icon_moon(x + 6.0f, r.y + r.h * 0.5f + dy, 12.0f, ink, running ? COL_PRIMARY : COL_PANEL_TOP);
    ui_text_vcenter(label, x + 16.0f, r.y + dy, r.h, scale, running ? COL_TEXT_ON_PRIMARY : COL_TEXT,
                    UI_ALIGN_LEFT, 0.0f);
}

/* Effects: filled while one is on, so it is clear why the music sounds different. */
static void draw_effects_button(const App *app)
{
    UiRect r;
    if (!app_button_rect(app, BTN_EFFECTS, &r))
        return;
    bool on = effects_any(&app->effects), enabled = app_button_enabled(app, BTN_EFFECTS);
    float dy = ui_button(r, on ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_EFFECTS), enabled);
    uint32_t ink = !enabled ? COL_DISABLED_ICON : (on ? COL_TEXT_ON_PRIMARY : COL_PRIMARY_INK);
    const char *label = "Effects";
    float scale = fit_scale(label, TEXT_SMALL, r.w - 20.0f);
    float w = 14.0f + ui_text_width(label, scale);
    float x = r.x + (r.w - w) * 0.5f;
    ui_sparkle(x + 5.0f, r.y + r.h * 0.5f + dy, 6.0f, ink);
    ui_text_vcenter(label, x + 14.0f, r.y + dy, r.h, scale,
                    !enabled ? COL_TEXT_MUTED : (on ? COL_TEXT_ON_PRIMARY : COL_TEXT), UI_ALIGN_LEFT, r.w - 14.0f);
}

/* The heart: filled when the playing song is a favourite. */
static void draw_favorite_button(const App *app)
{
    UiRect r;
    if (!app_button_rect(app, BTN_NP_FAVORITE, &r))
        return;
    bool enabled = app_button_enabled(app, BTN_NP_FAVORITE);
    bool pressed = app_button_pressed(app, BTN_NP_FAVORITE);
    const PlayerTrack *t = player_current(&app->player);
    bool on = enabled && t && app_is_favorite(app, t->path);
    float dy = ui_button(r, UI_BUTTON_SECONDARY, pressed, enabled);
    float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f + dy;
    if (on)
        ui_icon_heart(cx, cy, 17.0f, COL_HEART);
    else
        ui_icon_heart_outline(cx, cy, 17.0f, 2.0f, enabled ? COL_PRIMARY_INK : COL_DISABLED_ICON);
}

static void draw_add_button(const App *app)
{
    UiRect r;
    if (!app_button_rect(app, BTN_NP_ADD, &r))
        return;
    bool enabled = app_button_enabled(app, BTN_NP_ADD);
    float dy = ui_button(r, UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_NP_ADD), enabled);
    const char *label = "Add";
    float w = 16.0f + ui_text_width(label, TEXT_SMALL);
    float x = r.x + (r.w - w) * 0.5f;
    ui_icon_plus(x + 5.0f, r.y + r.h * 0.5f + dy, 9.0f, enabled ? COL_PRIMARY_INK : COL_DISABLED_ICON);
    ui_text_vcenter(label, x + 16.0f, r.y + dy, r.h, TEXT_SMALL, enabled ? COL_TEXT : COL_TEXT_MUTED,
                    UI_ALIGN_LEFT, r.w - 20.0f);
}

/* Visualizer: its name, opening the picker. */
static void draw_lyrics_button(const App *app)
{
    UiRect r;
    if (!app_button_rect(app, BTN_LYRICS, &r))
        return;
    bool enabled = app_button_enabled(app, BTN_LYRICS);
    bool on = false;
    float dy = ui_button(r, UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_LYRICS), enabled);
    const char *label = app_visualizer_name(app, app_chosen_visualizer(app));
    float scale = fit_scale(label, TEXT_SMALL, r.w - 24.0f);
    float w = 18.0f + ui_text_width(label, scale);
    if (w > r.w - 8.0f)
        w = r.w - 8.0f;
    float x = r.x + (r.w - w) * 0.5f;
    uint32_t ink = !enabled ? COL_DISABLED_ICON : COL_PRIMARY_INK;
    /* Three little bars, like a level meter. */
    float cx = x + 6.0f, cy = r.y + r.h * 0.5f + dy;
    static const float heights[3] = { 6.0f, 11.0f, 8.0f };
    for (int k = 0; k < 3; k++)
        ui_round_rect(cx - 6.0f + (float)k * 4.5f, cy + 5.0f - heights[k], 3.0f, heights[k], 1.0f, ink);
    ui_text_vcenter(label, x + 18.0f, r.y + dy, r.h, scale,
                    !enabled ? COL_TEXT_MUTED : (on ? COL_TEXT_ON_PRIMARY : COL_TEXT), UI_ALIGN_LEFT, r.w - 22.0f);
}

static void draw_now_screen(const App *app)
{
    const Player *p = &app->player;
    const PlayerTrack *track = player_current(p);
    ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, COL_BG_BOTTOM);

    /* The D-Pad focus: one ring that glides from control to control. */
    const AppAnim *a = &app->anim;
    if (a->focus_w > 0.0f)
        draw_focus_ring((UiRect){ a->focus_x, a->focus_y, a->focus_w, a->focus_h }, a->focus_r);

    /* Top row: favourite, add to a playlist, the visualizer, the effects and the sleep timer. */
    draw_favorite_button(app);
    draw_add_button(app);
    draw_lyrics_button(app);
    draw_effects_button(app);
    draw_sleep_button(app);

    /* Between the times under the timebar: the format and the place in the queue. */
    if (track) {
        char position[96];
        snprintf(position, sizeof position, T("%d of %d"), p->index + 1, p->count);
        const char *format = format_label(track->format);
        float chip_w = ui_chip_width(format);
        float total = chip_w + 6.0f + ui_text_width(position, TEXT_SMALL);
        float x = BOTTOM_W * 0.5f - total * 0.5f;
        ui_chip(format, x, NOW_BAR_Y + 21.0f, COL_CHIP_BG, COL_PRIMARY_INK);
        ui_text_vcenter(position, x + chip_w + 6.0f, NOW_BAR_Y + 13.0f, 16.0f, TEXT_SMALL, COL_TEXT_MUTED,
                        UI_ALIGN_LEFT, 0.0f);
    }

    draw_timebar(app);

    /* The music controls, with shuffle and repeat on either side. */
    float cx = 0.0f, cy = 0.0f;
    uint32_t ink = 0;
    draw_toggle(app, BTN_SHUFFLE, app->settings.shuffle, NOW_FOCUS_SHUFFLE, &cx, &cy, &ink);
    ui_icon_shuffle(cx, cy, 20.0f, ink);
    now_control(app, BTN_NP_PREV, NOW_FOCUS_PREV, UI_BUTTON_SECONDARY, &cx, &cy, &ink);
    ui_icon_prev(cx, cy, 17.0f, ink);
    now_control(app, BTN_NP_PLAY, NOW_FOCUS_PLAY, UI_BUTTON_PRIMARY, &cx, &cy, &ink);
    if (app->player.status == PLAYBACK_PLAYING)
        ui_icon_pause(cx, cy, 22.0f, ink);
    else
        ui_icon_play(cx + 2.0f, cy, 22.0f, ink);
    now_control(app, BTN_NP_NEXT, NOW_FOCUS_NEXT, UI_BUTTON_SECONDARY, &cx, &cy, &ink);
    ui_icon_next(cx, cy, 17.0f, ink);
    draw_toggle(app, BTN_REPEAT, app->settings.repeat != REPEAT_OFF, NOW_FOCUS_REPEAT, &cx, &cy, &ink);
    ui_icon_repeat(cx, cy, 22.0f, app->settings.repeat == REPEAT_ONE, ink);

    /* Under the toggles, a word for their state (not just a colour). */
    static const char *const repeat_words[3] = { "Off", "All", "One" };
    UiRect r;
    if (app_button_rect(app, BTN_SHUFFLE, &r))
        ui_text(app->settings.shuffle ? "On" : "Off", r.x + r.w * 0.5f, r.y + r.h + 3.0f, TEXT_TINY,
                COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
    if (app_button_rect(app, BTN_REPEAT, &r))
        ui_text(repeat_words[app->settings.repeat], r.x + r.w * 0.5f, r.y + r.h + 3.0f, TEXT_TINY,
                COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
}

/* ---- Sleep timer window --------------------------------------------------------------------- */

static void draw_sleep_window(const App *app)
{
    float e = ease_out(app->anim.sleep);
    UiRect panel = SLEEP_PANEL;
    const float cx = panel.x + panel.w * 0.5f;

    ui_push(0.0f, 0.0f, e);
    ui_rect(0.0f, 0.0f, BOTTOM_W, SCREEN_H, COL_SCRIM);
    ui_pop();

    ui_push(0.0f, 16.0f * (1.0f - e), e);
    ui_panel(panel.x, panel.y, panel.w, panel.h, 14.0f);
    ui_icon_moon(cx - 52.0f, panel.y + 18.0f, 14.0f, COL_ICON, COL_PANEL_TOP);
    ui_text("Sleep timer", cx + 8.0f, panel.y + 9.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 0.0f);

    /* Stepper: - [ 30 minutes ] + */
    float cxb = 0.0f, cyb = 0.0f;
    uint32_t ink = 0;
    UiRect r;
    if (app_button_rect(app, BTN_SLEEP_MINUS, &r)) {
        bool enabled = app_button_enabled(app, BTN_SLEEP_MINUS);
        float dy = ui_button(r, UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_SLEEP_MINUS), enabled);
        cxb = r.x + r.w * 0.5f;
        cyb = r.y + r.h * 0.5f + dy;
        ink = enabled ? COL_PRIMARY_INK : COL_DISABLED_ICON;
        ui_rect(cxb - 8.0f, cyb - 1.5f, 16.0f, 3.0f, ink);
    }
    if (app_button_rect(app, BTN_SLEEP_PLUS, &r)) {
        bool enabled = app_button_enabled(app, BTN_SLEEP_PLUS);
        float dy = ui_button(r, UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_SLEEP_PLUS), enabled);
        cxb = r.x + r.w * 0.5f;
        cyb = r.y + r.h * 0.5f + dy;
        ink = enabled ? COL_PRIMARY_INK : COL_DISABLED_ICON;
        ui_rect(cxb - 8.0f, cyb - 1.5f, 16.0f, 3.0f, ink);
        ui_rect(cxb - 1.5f, cyb - 8.0f, 3.0f, 16.0f, ink);
    }
    char value[64];
    snprintf(value, sizeof value, T("%d min"), app->sleep_minutes);
    ui_text_vcenter(value, cx, 74.0f, 28.0f, TEXT_TITLE, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    uint32_t left = app_sleep_remaining_ms(app);
    char status[96];
    if (left > 0) {
        char time[16];
        format_time(time, sizeof time, left + 999u);
        snprintf(status, sizeof status, T("Running: %s left"), time);
    } else {
        snprintf(status, sizeof status, T("Music fades out, then stops"));
    }
    ui_text(status, cx, 102.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_CENTER, 150.0f);

    /* Quick choices; the current length is filled in. */
    for (int i = 0; i < 4; i++) {
        ButtonId id = (ButtonId)(BTN_SLEEP_PRESET + i);
        if (!app_button_rect(app, id, &r))
            continue;
        bool chosen = app->sleep_minutes == k_sleep_presets[i];
        float dy = ui_button(r, chosen ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, app_button_pressed(app, id), true);
        char label[16];
        snprintf(label, sizeof label, T("%d min"), k_sleep_presets[i]);
        ui_text_vcenter(label, r.x + r.w * 0.5f, r.y + dy, r.h, TEXT_SMALL,
                        chosen ? COL_TEXT_ON_PRIMARY : COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    }

    /* Cancel / Turn off, and Start. */
    if (app_button_rect(app, BTN_SLEEP_OFF, &r)) {
        float dy = ui_button(r, UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_SLEEP_OFF), true);
        const char *label = left > 0 ? "Turn off" : "Cancel";
        const char *key = left > 0 ? "X" : "B";
        float bw = ui_key_badge_width(key);
        float total = bw + 5.0f + ui_text_width(label, TEXT_SMALL);
        float bx = r.x + (r.w - total) * 0.5f;
        ui_key_badge(key, bx, r.y + r.h * 0.5f + dy);
        ui_text_vcenter(label, bx + bw + 5.0f, r.y + dy, r.h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
    }
    if (app_button_rect(app, BTN_SLEEP_START, &r)) {
        float dy = ui_button(r, UI_BUTTON_PRIMARY, app_button_pressed(app, BTN_SLEEP_START), true);
        const char *label = left > 0 ? "Restart" : "Start";
        float bw = ui_key_badge_width("A");
        float total = bw + 5.0f + ui_text_width(label, TEXT_SMALL);
        float bx = r.x + (r.w - total) * 0.5f;
        ui_key_badge("A", bx, r.y + r.h * 0.5f + dy);
        ui_text_vcenter(label, bx + bw + 5.0f, r.y + dy, r.h, TEXT_SMALL, COL_TEXT_ON_PRIMARY, UI_ALIGN_LEFT, 0.0f);
    }
    ui_pop();
}

/* ---- Options menu ------------------------------------------------------------------------------ */

static void draw_menu_icon(MenuIcon icon, float cx, float cy, uint32_t ink, uint32_t background)
{
    switch (icon) {
    case MENU_ICON_PLAY:     ui_icon_play(cx + 1.0f, cy, 11.0f, ink); break;
    case MENU_ICON_NEXT:     ui_icon_queue(cx, cy, 13.0f, true, ink); break;
    case MENU_ICON_QUEUE:    ui_icon_queue(cx, cy, 13.0f, false, ink); break;
    case MENU_ICON_ADD:      ui_icon_plus(cx, cy, 11.0f, ink); break;
    case MENU_ICON_UP:       ui_icon_arrow(cx, cy, 12.0f, true, ink); break;
    case MENU_ICON_DOWN:     ui_icon_arrow(cx, cy, 12.0f, false, ink); break;
    case MENU_ICON_REMOVE:   ui_icon_minus(cx, cy, 11.0f, ink); break;
    case MENU_ICON_RENAME:   ui_icon_pencil(cx, cy, 13.0f, ink); break;
    case MENU_ICON_EXPORT:   ui_icon_export(cx, cy, 13.0f, ink); break;
    case MENU_ICON_DELETE:   ui_icon_trash(cx, cy, 13.0f, ink, background); break;
    case MENU_ICON_COPY:     ui_icon_copy(cx, cy, 13.0f, ink, background); break;
    case MENU_ICON_PLAYLIST: ui_icon_list(cx, cy, 12.0f, ink); break;
    case MENU_ICON_SAVE:     ui_icon_check(cx, cy, 12.0f, ink); break;
    case MENU_ICON_LYRICS:
        ui_round_rect(cx - 6.5f, cy - 6.0f, 13.0f, 10.0f, 3.0f, ink);
        ui_rect(cx - 3.0f, cy + 3.0f, 3.0f, 3.0f, ink);
        ui_rect(cx - 4.0f, cy - 3.5f, 8.0f, 1.5f, background);
        ui_rect(cx - 4.0f, cy - 0.5f, 5.5f, 1.5f, background);
        break;
    case MENU_ICON_MOVE:
        ui_icon_arrow(cx, cy - 4.5f, 8.0f, true, ink);
        ui_icon_arrow(cx, cy + 4.5f, 8.0f, false, ink);
        break;
    case MENU_ICON_SORT:
        ui_icon_arrow(cx - 4.0f, cy, 12.0f, false, ink);
        for (int i = 0; i < 3; i++)
            ui_rect(cx + 1.0f, cy - 5.0f + (float)i * 4.5f, 3.0f + (float)i * 2.0f, 2.0f, ink);
        break;
    case MENU_ICON_SELECT:
        ui_circle(cx, cy, 6.5f, ink);
        ui_icon_check(cx, cy + 0.5f, 8.0f, background);
        break;
    case MENU_ICON_INFO:
        ui_circle(cx, cy, 6.5f, ink);
        ui_rect(cx - 1.0f, cy - 1.0f, 2.0f, 4.5f, background);
        ui_rect(cx - 1.0f, cy - 4.0f, 2.0f, 2.0f, background);
        break;
    case MENU_ICON_HEART:     ui_icon_heart_outline(cx, cy, 14.0f, 1.8f, ink); break; /* Add to Favorites */
    case MENU_ICON_HEART_OFF: ui_icon_heart(cx, cy, 14.0f, COL_HEART); break;        /* it is one: Remove */
    case MENU_ICON_NONE:
    default:                 break;
    }
}

static void draw_menu(const App *app)
{
    float e = ease_out(app->anim.menu);
    UiRect panel = app_menu_panel(app);
    const ListView *lv = &app->menu_list;
    const float list_y = app_menu_list_y(app);
    const float left = panel.x + 8.0f;
    const float right = panel.x + panel.w - 8.0f;

    ui_push(0.0f, 0.0f, e);
    ui_rect(0.0f, 0.0f, BOTTOM_W, SCREEN_H, COL_SCRIM);
    ui_pop();

    ui_push(0.0f, 16.0f * (1.0f - e), e);
    ui_panel(panel.x, panel.y, panel.w, panel.h, 14.0f);
    ui_text_vcenter(app->menu_title, panel.x + 14.0f, panel.y + 4.0f, 34.0f, TEXT_HEADING, COL_TEXT,
                    UI_ALIGN_LEFT, panel.w - 60.0f);
    ui_rect(panel.x + 10.0f, list_y - 4.0f, panel.w - 20.0f, 1.0f, COL_DIVIDER);

    UiRect r;
    if (app_button_rect(app, BTN_MENU_CLOSE, &r)) {
        float dy = ui_button(r, UI_BUTTON_SECONDARY, app_button_pressed(app, BTN_MENU_CLOSE), true);
        float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f + dy;
        ui_line(cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f, 2.2f, COL_TEXT_MUTED);
        ui_line(cx - 5.0f, cy + 5.0f, cx + 5.0f, cy - 5.0f, 2.2f, COL_TEXT_MUTED);
    }

    /* The highlight glides between rows, like the library list. */
    int count = app_menu_count(app);
    float view_h = lv->view_height;
    float hy = list_y + app->anim.menu_highlight - lv->scroll;
    if (lv->selected >= 0 && hy > list_y - MENU_ROW_H && hy < list_y + view_h) {
        bool pressed = lv->pressed_row == lv->selected;
        ui_round_rect(left, hy + 1.0f, right - left, MENU_ROW_H - 2.0f, 8.0f, COL_FOCUS);
        ui_round_rect(left + 2.0f, hy + 3.0f, right - left - 4.0f, MENU_ROW_H - 6.0f, 6.0f,
                      pressed ? COL_PRESSED_ROW : COL_FOCUS_SOFT);
    }

    for (int i = 0; i < count; i++) {
        float y = list_y + (float)(i * MENU_ROW_H) - lv->scroll;
        /* Rows partly scrolled out of the window fade instead of spilling over its edge. */
        float top_cut = list_y - y;
        float bottom_cut = (y + MENU_ROW_H) - (list_y + view_h);
        float cut = top_cut > bottom_cut ? top_cut : bottom_cut;
        if (cut >= MENU_ROW_H * 0.6f)
            continue;
        float alpha = cut > 0.0f ? 1.0f - cut / (MENU_ROW_H * 0.6f) : 1.0f;
        if (alpha < 1.0f)
            ui_push(0.0f, 0.0f, alpha);

        MenuRow row;
        app_menu_row(app, i, &row);
        bool selected = i == lv->selected;
        uint32_t background = selected ? COL_FOCUS_SOFT : COL_PANEL_TOP;
        if (i == lv->pressed_row && !selected)
            ui_round_rect(left, y + 1.0f, right - left, MENU_ROW_H - 2.0f, 8.0f, COL_PRESSED_ROW);
        uint32_t ink = row.danger ? COL_ERROR_TEXT : COL_PRIMARY_INK;
        float cy = y + MENU_ROW_H * 0.5f;
        draw_menu_icon(row.icon, left + 16.0f, cy, ink, background);
        float end = right - 10.0f;
        if (row.field) {
            /* Editor field: its name, then the value (or "Not set"). */
            ui_text_vcenter(row.label, left + 12.0f, y, MENU_ROW_H, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 84.0f);
            bool empty = row.detail[0] == '\0';
            ui_text_vcenter(empty ? "Not set" : row.detail, left + 100.0f, y, MENU_ROW_H, TEXT_BODY,
                            empty ? COL_TEXT_MUTED : COL_TEXT, UI_ALIGN_LEFT, end - left - 116.0f);
            ui_icon_pencil(end - 4.0f, cy, 10.0f, COL_TEXT_MUTED);
        } else {
            if (row.detail[0]) {
                ui_text_vcenter(row.detail, end, y, MENU_ROW_H, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_RIGHT, 0.0f);
                end -= ui_text_width(row.detail, TEXT_SMALL) + 8.0f;
            }
            float text_x = row.icon == MENU_ICON_NONE ? left + 12.0f : left + 32.0f;
            ui_text_vcenter(row.label, text_x, y, MENU_ROW_H, TEXT_BODY, row.danger ? COL_ERROR_TEXT : COL_TEXT,
                            UI_ALIGN_LEFT, end - text_x);
        }
        if (alpha < 1.0f)
            ui_pop();
    }

    /* A slim scrollbar when there are more rows than fit. */
    float max = listview_max_scroll(lv);
    if (max > 0.0f) {
        float track_h = view_h - 4.0f;
        float thumb_h = track_h * view_h / ((float)count * MENU_ROW_H);
        float thumb_y = list_y + 2.0f + (track_h - thumb_h) * (lv->scroll / max);
        ui_round_rect(right + 2.0f, list_y + 2.0f, 4.0f, track_h, 2.0f, COL_SCROLL_TRACK);
        ui_round_rect(right + 2.0f, thumb_y, 4.0f, thumb_h, 2.0f, COL_SCROLL_THUMB);
    }
    ui_pop();
}

/* ---- Control bar -------------------------------------------------------------------------- */

static void draw_transport_button(const App *app, ButtonId id)
{
    UiRect r;
    if (!app_button_rect(app, id, &r))
        return;

    bool enabled = app_button_enabled(app, id);
    UiButtonStyle style = id == BTN_PLAY ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY;
    float dy = ui_button(r, style, app_button_pressed(app, id), enabled);
    float cx = r.x + r.w * 0.5f;
    float cy = r.y + r.h * 0.5f + dy;
    uint32_t ink = !enabled ? COL_DISABLED_ICON : (style == UI_BUTTON_PRIMARY ? COL_TEXT_ON_PRIMARY : COL_PRIMARY_INK);
    uint32_t label_ink = enabled ? COL_TEXT : COL_DISABLED_ICON;

    switch (id) {
    case BTN_PREV:
        ui_icon_prev(cx, cy, 13.0f, ink);
        break;
    case BTN_NEXT:
        ui_icon_next(cx, cy, 13.0f, ink);
        break;
    case BTN_PLAY:
        /* The button shows what it will do. */
        if (app->player.status == PLAYBACK_PLAYING)
            ui_icon_pause(cx, cy, 15.0f, ink);
        else
            ui_icon_play(cx + 1.0f, cy, 15.0f, ink);
        break;
    case BTN_NOW:
        /* "Now" opens the Now Playing screen; there it becomes "Library" to go back. */
        if (app->now_open) {
            ui_icon_list(r.x + 15.0f, cy, 12.0f, ink);
            ui_text_vcenter("Library", r.x + 24.0f, r.y + dy, r.h, TEXT_SMALL, label_ink, UI_ALIGN_LEFT, r.w - 26.0f);
        } else {
            ui_icon_note(r.x + 17.0f, cy, 13.0f, ink);
            ui_text_vcenter("Now", r.x + 28.0f, r.y + dy, r.h, TEXT_SMALL, label_ink, UI_ALIGN_LEFT, r.w - 30.0f);
        }
        break;
    case BTN_SELECT_CANCEL:
    case BTN_SELECT_ALL:
    case BTN_SELECT_MENU:
    case BTN_REORDER_CANCEL:
    case BTN_REORDER_DONE: {
        const char *key = "B";
        const char *label = "Cancel";
        char options[64];
        if (id == BTN_REORDER_DONE) {
            key = "A";
            label = "Done";
        } else if (id == BTN_SELECT_ALL) {
            key = "Y";
            label = "All";
        } else if (id == BTN_SELECT_MENU) {
            key = "START";
            snprintf(options, sizeof options, T("Options (%d)"), app->select_count);
            label = options;
        }
        float bw = ui_key_badge_width(key);
        float total = bw + 6.0f + ui_text_width(label, TEXT_SMALL);
        float bx = r.x + (r.w - total) * 0.5f;
        ui_key_badge(key, bx, cy);
        ui_text_vcenter(label, bx + bw + 6.0f, r.y + dy, r.h, TEXT_SMALL, label_ink, UI_ALIGN_LEFT, 0.0f);
        break;
    }
    case BTN_QUEUE: {
        /* Up Next: lit while it shows, with how many songs wait in it. */
        if (app->queue_open) {
            ui_round_rect(r.x + 2.0f, r.y + 2.0f + dy, r.w - 4.0f, r.h - 4.0f, 7.0f, COL_FOCUS_SOFT);
        }
        ui_icon_queue(r.x + 15.0f, cy, 13.0f, true, ink);
        ui_text_vcenter("Queue", r.x + 27.0f, r.y + dy, r.h, TEXT_SMALL, label_ink, UI_ALIGN_LEFT, r.w - 29.0f);
        if (r.w > 120.0f) {
            /* The wide button on Now Playing: what plays next. */
            const PlayerTrack *next = player_peek_next(&app->player);
            float tx = r.x + 30.0f + ui_text_width("Queue", TEXT_SMALL) + 8.0f;
            ui_rect(tx - 4.0f, r.y + 8.0f + dy, 1.0f, r.h - 16.0f, COL_DIVIDER);
            float max_w = r.x + r.w - 26.0f - tx;
            if (next) {
                float lw = ui_text_width("Next:", TEXT_TINY);
                ui_text_vcenter("Next:", tx + 2.0f, r.y + dy, r.h, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, 0.0f);
                ui_text_vcenter(next->title, tx + lw + 6.0f, r.y + dy, r.h, TEXT_SMALL, label_ink, UI_ALIGN_LEFT,
                                max_w - lw - 4.0f);
            } else {
                ui_text_vcenter("Nothing next", tx + 2.0f, r.y + dy, r.h, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT,
                                max_w);
            }
        }
        int queued = player_queued_count(&app->player);
        if (queued > 0) {
            char count[8];
            snprintf(count, sizeof count, "%d", queued > 99 ? 99 : queued);
            float w = ui_text_width(count, TEXT_TINY) + 8.0f;
            if (w < 14.0f)
                w = 14.0f;
            float bx = r.x + r.w - w + 2.0f, by = r.y - 5.0f + dy;
            ui_round_rect(bx, by, w, 14.0f, 7.0f, COL_PRIMARY);
            ui_text_vcenter(count, bx + w * 0.5f, by, 14.0f, TEXT_TINY, COL_TEXT_ON_PRIMARY, UI_ALIGN_CENTER, 0.0f);
        }
        break;
    }
    default:
        break;
    }
}

static void draw_transport(const App *app)
{
    ui_rect_vgrad(0.0f, TRANSPORT_Y, BOTTOM_W, TRANSPORT_H, COL_PANEL_TOP, COL_PANEL_BOTTOM);
    ui_rect(0.0f, TRANSPORT_Y, BOTTOM_W, 1.0f, COL_PANEL_EDGE);

    /* In Now Playing the music controls live on that screen, so the bar only leads elsewhere. */
    draw_transport_button(app, BTN_NOW);
    draw_transport_button(app, BTN_PREV);
    draw_transport_button(app, BTN_PLAY);
    draw_transport_button(app, BTN_NEXT);
    draw_transport_button(app, BTN_REORDER_CANCEL);
    draw_transport_button(app, BTN_REORDER_DONE);
    draw_transport_button(app, BTN_SELECT_CANCEL);
    draw_transport_button(app, BTN_SELECT_ALL);
    draw_transport_button(app, BTN_SELECT_MENU);
    draw_transport_button(app, BTN_QUEUE);
}

/* ---- Messages ------------------------------------------------------------------------------ */

static void draw_toast(const App *app)
{
    const Toast *t = &app->toast;
    if (t->frames <= 0 || !t->text[0])
        return;

    const UiRect place = app_toast_rect(app);
    const float x = place.x, w = place.w, h = place.h;
    const float base_y = place.y;

    /* Slides in, and fades out at the end. */
    float appear = 1.0f;
    float vanish = 1.0f;
    if (app_animations(app)) {
        appear = ease_out((float)(t->total - t->frames) / 10.0f);
        vanish = clamp01((float)t->frames / 12.0f);
    }
    bool from_top = base_y < LIST_Y + 20.0f;
    ui_push(0.0f, (from_top ? -14.0f : 14.0f) * (1.0f - appear), appear * vanish);

    uint32_t edge = t->kind == TOAST_ERROR ? COL_ERROR : (t->kind == TOAST_WARNING ? COL_WARNING : COL_PRIMARY);
    uint32_t fill = t->kind == TOAST_ERROR ? COL_ERROR_SOFT : (t->kind == TOAST_WARNING ? COL_WARNING_SOFT : COL_INFO_SOFT);
    const float y = base_y;

    ui_round_rect(x, y + 2.0f, w, h, 10.0f, COL_SHADOW);
    ui_round_rect(x, y, w, h, 10.0f, edge);
    ui_round_rect(x + 1.5f, y + 1.5f, w - 3.0f, h - 3.0f, 8.5f, fill);

    float icon_x = x + 17.0f;
    float icon_y = y + h * 0.5f;
    if (t->kind == TOAST_ERROR)
        ui_icon_error(icon_x, icon_y, 16.0f);
    else if (t->kind == TOAST_WARNING)
        ui_icon_warning(icon_x, icon_y, 16.0f);
    else
        ui_icon_info(icon_x, icon_y, 16.0f);

    const float text_x = x + 32.0f;
    UiRect button;
    bool undo = app_undo_shown(app) && app_button_rect(app, BTN_UNDO, &button);
    const float text_w = undo ? button.x - 6.0f - text_x : w - 40.0f;
    if (undo) {
        float dy = ui_button(button, UI_BUTTON_PRIMARY, app_button_pressed(app, BTN_UNDO), true);
        ui_text_vcenter("Undo", button.x + button.w * 0.5f, button.y + dy, 17.0f, TEXT_SMALL, COL_TEXT_ON_PRIMARY,
                        UI_ALIGN_CENTER, 0.0f);
        ui_text_vcenter("SELECT", button.x + button.w * 0.5f, button.y + 15.0f + dy, 13.0f, TEXT_TINY * 0.85f,
                        COL_TEXT_ON_PRIMARY, UI_ALIGN_CENTER, 0.0f);
    }
    float line_h = ui_line_height(TEXT_SMALL), text_scale = TEXT_SMALL;
    /* Longer in some languages: a little smaller rather than cut short. */
    float room = text_w * 1.75f, wide = ui_text_width(t->text, TEXT_SMALL);
    if (lang_current() != LANG_ENGLISH && wide > room) {
        text_scale *= fmaxf(room / wide, 0.72f);
        line_h = ui_line_height(text_scale);
    }
    if (wide <= text_w)
        ui_text_vcenter(t->text, text_x, y, h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, text_w);
    else
        ui_text_wrapped(t->text, text_x, y + (h - 2.0f * line_h) * 0.5f, text_scale, COL_TEXT, text_w, 2,
                        UI_ALIGN_LEFT);
    ui_pop();
}

static void draw_help(const App *app)
{
    const bool title = updater_is_title();
    const Hint rows[] = {
        { { "D-Pad", NULL }, "Up/Down: move   Left/Right: page" },
        { { "A", NULL }, "Open or play; hold for options" },
        { { "B", NULL }, "Back one level" },
        { { "X", NULL }, "Play or pause" },
        { { "L", "R" }, "Previous or next song" },
        { { "Y", NULL }, "Now Playing, or back to the library" },
        { { "ZL", "ZR" }, "Jump back or forward (seek step)" },
        { { "SELECT", NULL }, "Open or close Settings" },
        { { title ? "HOME" : "START", NULL }, title ? "Go to the HOME Menu" : "Exit the app" },
    };
    const int count = (int)(sizeof rows / sizeof rows[0]);
    const float x = 10.0f, y = 6.0f, w = 300.0f, h = 228.0f;
    float e = ease_out(app->anim.help);

    ui_push(0.0f, 0.0f, e);
    ui_rect(0.0f, 0.0f, BOTTOM_W, SCREEN_H, COL_SCRIM);
    ui_pop();

    ui_push(0.0f, 18.0f * (1.0f - e), e);
    ui_panel(x, y, w, h, 12.0f);
    ui_text("Controls", BOTTOM_W * 0.5f, y + 7.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 0.0f);

    float row_y = y + 36.0f;
    for (int i = 0; i < count; i++, row_y += 16.0f) {
        float bx = x + 14.0f;
        for (int k = 0; k < 2 && rows[i].keys[k]; k++)
            bx += ui_key_badge(rows[i].keys[k], bx, row_y) + 3.0f;
        ui_text_vcenter(rows[i].label, x + 78.0f, row_y - 8.0f, 16.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT,
                        w - 88.0f);
    }

    ui_text_wrapped("Queue (lower bar): Up Next. Touch: tap, swipe, or hold a row for options.",
                    x + 14.0f, row_y - 4.0f, TEXT_SMALL, COL_TEXT_MUTED, w - 28.0f, 2, UI_ALIGN_LEFT);
    ui_text("Press B or tap anywhere to close", BOTTOM_W * 0.5f, y + h - 20.0f, TEXT_TINY, COL_PRIMARY_INK,
            UI_ALIGN_CENTER, 0.0f);
    ui_pop();
}

/* ---- Credits ------------------------------------------------------------------------------- */

typedef enum { CREDIT_HEADING, CREDIT_NAME, CREDIT_DETAIL, CREDIT_GAP, CREDIT_POINT, CREDIT_LINE } CreditKind;

typedef struct {
    CreditKind  kind;
    const char *text;
} CreditLine;

/* Everything the app is made with (each line fits the window on one line). */
static const CreditLine k_credits[] = {
    { CREDIT_HEADING, "Aqua Wave" },
    { CREDIT_NAME, "Shaky Rattle Team" },
    { CREDIT_DETAIL, "Developer" },
    { CREDIT_GAP, NULL },
    { CREDIT_HEADING, "Built with" },
    { CREDIT_NAME, "devkitPro" },
    { CREDIT_DETAIL, "devkitARM, libctru, citro2d and citro3d" },
    { CREDIT_NAME, "dr_mp3 and dr_flac" },
    { CREDIT_DETAIL, "MP3 and FLAC decoding, by David Reid" },
    { CREDIT_NAME, "stb_vorbis and stb_image" },
    { CREDIT_DETAIL, "Ogg Vorbis and pictures, by Sean Barrett" },
#ifdef HAVE_OPUS
    { CREDIT_NAME, "libopus" },
    { CREDIT_DETAIL, "Opus decoding, by Xiph.Org and others (BSD)" },
#endif
#ifdef HAVE_AAC
    { CREDIT_NAME, "Fraunhofer FDK AAC" },
    { CREDIT_DETAIL, "AAC (M4A) decoding, by Fraunhofer IIS" },
#endif
#ifdef HAVE_CURL
    { CREDIT_NAME, "curl, Mbed TLS and zlib" },
    { CREDIT_DETAIL, "Online lyrics over a secure connection" },
    { CREDIT_NAME, "Mozilla's CA certificates" },
    { CREDIT_DETAIL, "As published by the curl project (MPL 2.0)" },
#endif
    { CREDIT_GAP, NULL },
    { CREDIT_HEADING, "Fonts" },
    { CREDIT_NAME, "Cherry Bomb One" },
    { CREDIT_DETAIL, "The Cherry Bomb Project Authors (SIL OFL 1.1)" },
    { CREDIT_NAME, "Bitstream Vera Sans Mono" },
    { CREDIT_DETAIL, "Bitstream, Inc. (Bitstream Vera license)" },
    { CREDIT_NAME, "Permanent Marker" },
    { CREDIT_DETAIL, "Font Diner (Apache License 2.0)" },
    { CREDIT_NAME, "Droid Sans" },
    { CREDIT_DETAIL, "Google (Apache License 2.0)" },
    { CREDIT_GAP, NULL },
    { CREDIT_HEADING, "Online services" },
    { CREDIT_NAME, "LRCLIB" },
    { CREDIT_DETAIL, "Synced lyrics (lrclib.net)" },
    { CREDIT_NAME, "iTunes Search and MusicBrainz" },
    { CREDIT_DETAIL, "Cover art search on the computer page" },
    { CREDIT_NAME, "Cover Art Archive" },
    { CREDIT_DETAIL, "Cover pictures for MusicBrainz results" },
    { CREDIT_GAP, NULL },
    { CREDIT_HEADING, "Art and ideas" },
    { CREDIT_NAME, "Blocks" },
    { CREDIT_DETAIL, "After Tetris by Alexey Pajitnov" },
    { CREDIT_NAME, "Rainy Window" },
    { CREDIT_DETAIL, "Photos and textures from Poly Haven (CC0)" },
    { CREDIT_NAME, "Okay Hey" },
    { CREDIT_DETAIL, "Textures from Poly Haven (CC0)" },
    { CREDIT_GAP, NULL },
    { CREDIT_DETAIL, "Aqua Wave is unofficial homebrew, not" },
    { CREDIT_DETAIL, "affiliated with Nintendo or The Tetris" },
    { CREDIT_DETAIL, "Company." },
};
#define CREDIT_COUNT ((int)(sizeof k_credits / sizeof k_credits[0]))

static float credit_height(CreditKind kind)
{
    switch (kind) {
    case CREDIT_HEADING: return 22.0f;
    case CREDIT_NAME:
    case CREDIT_POINT:
    case CREDIT_LINE:    return 16.0f;
    case CREDIT_DETAIL:  return 15.0f;
    default:             return 10.0f;
    }
}

/* What's new: the same window with the changelog's lines. */
static Changelog s_changes;

static float measure_change(const char *text)
{
    return ui_text_measure(text, TEXT_SMALL);
}

void screen_read_changes(void)
{
    if (!s_changes.count)
        changelog_read(&s_changes, (const char *)changelog_md, changelog_md_size, measure_change,
                       CREDITS_PANEL.w - 36.0f - 20.0f);
}

static int window_lines(const App *app)
{
    return app->credits_changes ? s_changes.count : CREDIT_COUNT;
}

static CreditLine window_line(const App *app, int i)
{
    static const CreditKind kinds[] = { [CHANGE_VERSION] = CREDIT_HEADING, [CHANGE_TEXT] = CREDIT_LINE,
                                        [CHANGE_ITEM] = CREDIT_POINT, [CHANGE_MORE] = CREDIT_LINE,
                                        [CHANGE_GAP] = CREDIT_GAP };
    if (!app->credits_changes)
        return k_credits[i];
    const ChangeLine *l = &s_changes.lines[i];
    return (CreditLine){ kinds[l->kind], l->kind == CHANGE_GAP ? NULL : l->text };
}

float screen_credits_height(const App *app)
{
    float h = 0.0f;
    for (int i = 0; i < window_lines(app); i++)
        h += credit_height(window_line(app, i).kind);
    return h;
}

/* A window over the lower screen with the credits scrolling in it (lines fade at its edges, as nothing is clipped). */
static void draw_credits(const App *app)
{
    const UiRect panel = CREDITS_PANEL;
    float e = ease_out(app->anim.credits);

    ui_push(0.0f, 0.0f, e);
    ui_rect(0.0f, 0.0f, BOTTOM_W, SCREEN_H, COL_SCRIM);
    ui_pop();

    ui_push(0.0f, 18.0f * (1.0f - e), e);
    ui_panel(panel.x, panel.y, panel.w, panel.h, 12.0f);
    ui_text(app->credits_changes ? "What's new" : "Credits", BOTTOM_W * 0.5f, panel.y + 7.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    ui_rect(panel.x + 14.0f, CREDITS_VIEW_TOP - 6.0f, panel.w - 28.0f, 1.0f, COL_DIVIDER);

    const float top = CREDITS_VIEW_TOP, bottom = CREDITS_VIEW_TOP + CREDITS_VIEW_H, fade = 14.0f;
    const float x = panel.x + 18.0f, w = panel.w - 36.0f;
    float y = top - app->credits_scroll;
    for (int i = 0; i < window_lines(app); i++) {
        const CreditLine line = window_line(app, i), *c = &line;
        float h = credit_height(c->kind);
        if (c->text && y + h > top - fade && y < bottom) {
            /* Gone by the time a line reaches the title or the note at the bottom. */
            float a = fminf(1.0f, fminf((y - top) / (fade * 0.5f) + 1.0f, (bottom - y - h) / fade + 1.0f));
            if (a > 0.02f) {
                ui_push(0.0f, 0.0f, a);
                if (c->kind == CREDIT_HEADING)
                    ui_text(c->text, x, y + 3.0f, TEXT_BODY, COL_PRIMARY_INK, UI_ALIGN_LEFT, w);
                else if (c->kind == CREDIT_POINT || c->kind == CREDIT_LINE) {
                    if (c->kind == CREDIT_POINT)
                        ui_circle(x + 5.0f, y + 8.0f, 2.0f, COL_PRIMARY);
                    ui_text(c->text, x + 14.0f, y, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, w - 14.0f);
                } else if (c->kind == CREDIT_NAME)
                    ui_text(c->text, x + 8.0f, y, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, w - 8.0f);
                else
                    ui_text(c->text, x + 8.0f, y, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, w - 8.0f);
                ui_pop();
            }
        }
        y += h;
    }

    /* A scroll bar when the list is longer than the window. */
    float total = screen_credits_height(app);
    if (total > CREDITS_VIEW_H) {
        float track_x = panel.x + panel.w - 10.0f;
        float thumb_h = CREDITS_VIEW_H * CREDITS_VIEW_H / total;
        float thumb_y = top + (CREDITS_VIEW_H - thumb_h) * app->credits_scroll / (total - CREDITS_VIEW_H);
        ui_round_rect(track_x, top, 4.0f, CREDITS_VIEW_H, 2.0f, COL_DIVIDER);
        ui_round_rect(track_x, thumb_y, 4.0f, thumb_h, 2.0f, COL_PRIMARY);
    }
    ui_text("Up/Down or drag to scroll. B or tap outside to close", BOTTOM_W * 0.5f, panel.y + panel.h - 18.0f,
            TEXT_TINY, COL_PRIMARY_INK, UI_ALIGN_CENTER, panel.w - 20.0f);
    ui_pop();
}

/* ---- Up Next ------------------------------------------------------------------------------- */

/* Three short bars: where the stylus picks a song up. */
static void draw_grip(float cx, float cy, uint32_t color)
{
    for (int i = -1; i <= 1; i++)
        ui_round_rect(cx - 7.0f, cy + (float)i * 4.5f - 1.0f, 14.0f, 2.0f, 1.0f, color);
}

static void draw_queue_row(const App *app, int row, float y)
{
    const ListView *lv = &app->queue_list;
    const Player *p = &app->player;
    const PlayerTrack *t = row == 0 ? player_current(p) : player_upcoming(p, row - 1);
    if (!t)
        return;
    const float left = 4.0f, right = LIST_RIGHT;
    const float cy = y + QUEUE_ROW_H * 0.5f;
    bool selected = row == lv->selected;
    bool moving = selected && app->queue_moving;
    bool queued = row >= 1 && row <= player_queued_count(p);
    uint32_t background = selected ? COL_FOCUS_SOFT : COL_LIST_BG;

    if (moving) {
        /* Lifted off the list: a shadow and a solid accent edge. */
        ui_round_rect(left + 2.0f, y + 3.0f, right - left, QUEUE_ROW_H - 1.0f, 8.0f, COL_SHADOW);
        ui_round_rect(left, y, right - left, QUEUE_ROW_H, 8.0f, COL_PRIMARY);
        ui_round_rect(left + 2.0f, y + 2.0f, right - left - 4.0f, QUEUE_ROW_H - 4.0f, 6.0f, COL_PANEL_TOP);
        background = COL_PANEL_TOP;
    } else if (row == lv->pressed_row && !selected) {
        ui_round_rect(left, y + 1.0f, right - left, QUEUE_ROW_H - 2.0f, 8.0f, COL_PRESSED_ROW);
        background = COL_PRESSED_ROW;
    } else if (!selected && row + 1 != lv->selected) {
        ui_rect(32.0f, y + QUEUE_ROW_H - 1.0f, right - 36.0f, 1.0f, COL_DIVIDER);
    }

    /* Left: what plays now, songs the listener queued (an accent mark), and the rest. */
    if (row == 0) {
        if (p->status == PLAYBACK_PAUSED)
            ui_icon_pause(19.0f, cy, 11.0f, COL_FOCUS);
        else
            ui_icon_levels(19.0f, cy, 13.0f, COL_FOCUS, app->frame, app_is_playing(app) && app_animations(app));
    } else if (queued) {
        ui_round_rect(8.0f, y + 6.0f, 3.0f, QUEUE_ROW_H - 12.0f, 1.5f, COL_PRIMARY);
        ui_icon_queue(21.0f, cy, 12.0f, true, COL_PRIMARY_INK);
    } else {
        ui_icon_note(19.0f, cy, 12.0f, COL_ICON);
    }

    float text_right = right - 10.0f;
    if (row >= 1 && lv->count > 2) {
        draw_grip(right - 18.0f, cy, moving ? COL_PRIMARY_INK : COL_TEXT_MUTED);
        text_right = QUEUE_GRIP_X - 4.0f;
    }
    if (moving) {
        ui_icon_arrow(right - 38.0f, cy - 6.0f, 7.0f, true, COL_PRIMARY_INK);
        ui_icon_arrow(right - 38.0f, cy + 6.0f, 7.0f, false, COL_PRIMARY_INK);
        text_right = right - 48.0f;
    }

    float tx = 34.0f;
    float max_w = text_right - tx;
    ui_text(t->title, tx, y + 3.0f, TEXT_BODY, row == 0 ? COL_PRIMARY_INK : COL_TEXT, UI_ALIGN_LEFT, max_w);
    char detail[PLAYER_TITLE_MAX + 24];
    const char *artist = t->artist[0] ? t->artist : "Unknown artist";
    if (row == 0)
        snprintf(detail, sizeof detail, T("Now playing - %s"), artist);
    else if (queued)
        snprintf(detail, sizeof detail, T("Queued - %s"), artist);
    else
        snprintf(detail, sizeof detail, "%s", artist);
    ui_text(detail, tx, y + 19.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, max_w);
    (void)background;
}

static void draw_queue(const App *app)
{
    const ListView *lv = &app->queue_list;
    ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, COL_LIST_BG);

    if (lv->count == 0) {
        const float cx = BOTTOM_W * 0.5f;
        ui_panel(14.0f, 42.0f, 292.0f, 140.0f, 12.0f);
        ui_icon_queue(cx, 70.0f, 24.0f, true, COL_ICON);
        ui_text("Nothing is playing", cx, 90.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 280.0f);
        ui_text_wrapped("Hold A on a song, album or playlist (or touch and hold it), then choose Play next or "
                        "Add to the queue.",
                        30.0f, 116.0f, TEXT_SMALL, COL_TEXT_MUTED, 260.0f, 3, UI_ALIGN_CENTER);
        return;
    }

    int first = (int)(lv->scroll / lv->row_height);
    if (first < 0)
        first = 0;
    if (lv->selected >= 0) {
        float hy = LIST_Y + app->anim.queue_highlight - lv->scroll;
        if (!app->queue_moving) {
            ui_round_rect(4.0f, hy + 1.0f, LIST_RIGHT - 4.0f, QUEUE_ROW_H - 2.0f, 8.0f, COL_FOCUS);
            ui_round_rect(6.0f, hy + 3.0f, LIST_RIGHT - 8.0f, QUEUE_ROW_H - 6.0f, 6.0f,
                          lv->pressed_row == lv->selected ? COL_PRESSED_ROW : COL_FOCUS_SOFT);
        }
    }
    for (int i = first; i < lv->count; i++) {
        float y = app_queue_row_y(app, i);
        if (y >= LIST_Y + LIST_H)
            break;
        if (app->queue_moving && i == lv->selected)
            continue; /* drawn last, above its neighbours */
        draw_queue_row(app, i, y);
    }
    if (app->queue_moving && lv->selected >= 0)
        draw_queue_row(app, lv->selected, LIST_Y + app->anim.queue_highlight - lv->scroll);
    draw_scrollbar(lv);
}

/* ---- Settings -------------------------------------------------------------------------------- */

static UiRect setting_frame(float row_y)
{
    return (UiRect){ 6.0f, row_y + 3.0f, 298.0f, 34.0f }; /* clear of the scroll bar */
}

static void draw_setting_frame(float row_y)
{
    UiRect r = setting_frame(row_y);
    ui_round_rect(r.x, r.y + 2.0f, r.w, r.h, 10.0f, COL_SHADOW);
    ui_round_rect(r.x, r.y, r.w, r.h, 10.0f, COL_PANEL_EDGE);
    ui_round_rect_vgrad(r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, r.h - 2.0f, 9.0f, COL_PANEL_TOP, COL_PANEL_BOTTOM);
}

/* The focus ring glides between rows like the list highlight. */
static void draw_setting_focus(float row_y)
{
    UiRect r = setting_frame(row_y);
    ui_round_rect(r.x, r.y, r.w, r.h, 10.0f, COL_FOCUS);
    ui_round_rect_vgrad(r.x + 2.0f, r.y + 2.0f, r.w - 4.0f, r.h - 4.0f, 8.0f, COL_PANEL_TOP, COL_PANEL_BOTTOM);
}

/* A switch of two or more choices: the chosen one is a filled pill, the others plain text. -1: none chosen. */
static void draw_segmented_n(float row_y, const char *const *labels, int count, int chosen)
{
    UiRect a = app_settings_segment_rect(row_y, 0, count);
    UiRect b = app_settings_segment_rect(row_y, count - 1, count);
    float w = b.x + b.w - a.x;
    ui_round_rect(a.x, a.y, w, a.h, a.h * 0.5f, COL_PANEL_EDGE);
    ui_round_rect(a.x + 1.0f, a.y + 1.0f, w - 2.0f, a.h - 2.0f, a.h * 0.5f - 1.0f, COL_LIST_BG);
    for (int i = 0; i < count; i++) {
        UiRect s = app_settings_segment_rect(row_y, i, count);
        if (i == chosen) {
            ui_round_rect_vgrad(s.x + 2.0f, s.y + 2.0f, s.w - 4.0f, s.h - 4.0f, (s.h - 4.0f) * 0.5f,
                                COL_PRIMARY_LIGHT, COL_PRIMARY);
            ui_gloss(s.x + 2.0f, s.y + 2.0f, s.w - 4.0f, s.h - 4.0f, (s.h - 4.0f) * 0.5f);
        }
        ui_text_vcenter(labels[i], s.x + s.w * 0.5f, s.y, s.h, TEXT_SMALL,
                        i == chosen ? COL_TEXT_ON_PRIMARY : COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
    }
}

static void draw_segmented(float row_y, const char *first, const char *second, int chosen)
{
    const char *labels[2] = { first, second };
    draw_segmented_n(row_y, labels, 2, chosen);
}

static float s_setting_label_w; /* the label just drawn: its value gets the rest of the row */

static void draw_setting_label(float row_y, const char *label)
{
    label = T(label);
    float scale = fit_scale(label, TEXT_BODY, 120.0f);
    ui_text_vcenter(label, 18.0f, row_y + 3.0f, 34.0f, scale, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
    s_setting_label_w = ui_text_width(label, scale);
}

static void draw_setting_value(float row_y, const char *text, bool spinner, unsigned frame)
{
    const float right = 304.0f;
    if (spinner)
        ui_spinner(right - 14.0f, row_y + 20.0f, 5.0f, COL_ICON, frame);
    else
        ui_icon_chevron(right - 14.0f, row_y + 20.0f, 8.0f, false, COL_TEXT_MUTED);
    float room = right - 26.0f - 18.0f - s_setting_label_w - 8.0f;
    ui_text_vcenter(text, right - 26.0f, row_y + 3.0f, 34.0f, fit_scale(T(text), TEXT_SMALL, room), COL_TEXT_MUTED,
                    UI_ALIGN_RIGHT, room);
}

/* A category on the first Settings page: a coloured glossy tile with a white sign, its name, and a summary. */
static void draw_setting_category(const App *app, int setting, float row_y)
{
    static const uint32_t tiles[5][2] = {
        { UI_RGBA(0xB4, 0x8C, 0xF2, 0xFF), UI_RGBA(0x7A, 0x52, 0xD6, 0xFF) }, /* Appearance: violet */
        { UI_RGBA(0x6C, 0xD4, 0xF6, 0xFF), UI_RGBA(0x1E, 0x8A, 0xD4, 0xFF) }, /* Music: aqua */
        { UI_RGBA(0x7C, 0xDE, 0x8E, 0xFF), UI_RGBA(0x2C, 0xA8, 0x55, 0xFF) }, /* Connections: green */
        { UI_RGBA(0xFF, 0xCC, 0x66, 0xFF), UI_RGBA(0xF0, 0x8A, 0x24, 0xFF) }, /* Battery saving: amber */
        { UI_RGBA(0xA6, 0xB8, 0xCC, 0xFF), UI_RGBA(0x5E, 0x74, 0x8E, 0xFF) }, /* Help & about: slate */
    };
    static const char *const titles[5] = { "Appearance", "Music", "Connections", "Battery saving", "Help & about" };
    int i = setting - SETTING_CAT_LOOK;
    if (setting == SETTING_BATTERY)
        i = 3;
    else if (setting == SETTING_CAT_ABOUT)
        i = 4;
    const Settings *st = &app->settings;
    const Library *lib = &app->library;

    /* The tile. */
    const float tx = 16.0f, ty = row_y + 8.0f, ts = 24.0f;
    float cx = tx + ts * 0.5f, cy = ty + ts * 0.5f;
    ui_round_rect(tx, ty + 1.0f, ts, ts, 7.0f, COL_SHADOW);
    ui_round_rect_vgrad(tx, ty, ts, ts, 7.0f, tiles[i][0], tiles[i][1]);
    ui_gloss(tx, ty, ts, ts, 7.0f);
    switch (i) {
    case 0: ui_icon_moon(cx, cy, 14.0f, COL_WHITE, tiles[i][1]); break;
    case 1: ui_icon_note(cx, cy, 14.0f, COL_WHITE); break;
    case 2: ui_icon_export(cx, cy, 14.0f, COL_WHITE); break;
    case 3: /* a battery */
        ui_round_rect(cx - 8.0f, cy - 5.0f, 15.0f, 10.0f, 2.5f, COL_WHITE);
        ui_round_rect(cx - 6.5f, cy - 3.5f, 12.0f, 7.0f, 1.5f, tiles[i][1]);
        ui_round_rect(cx - 5.5f, cy - 2.5f, 6.0f, 5.0f, 1.0f, COL_WHITE);
        ui_rect(cx + 7.0f, cy - 2.0f, 2.0f, 4.0f, COL_WHITE);
        break;
    default: /* a question mark */
        ui_text_vcenter("?", cx, ty, ts, TEXT_BODY, COL_WHITE, UI_ALIGN_CENTER, 0.0f);
        break;
    }

    const char *title = titles[i];
    ui_text_vcenter(title, 50.0f, row_y + 3.0f, 34.0f, TEXT_BODY, COL_TEXT, UI_ALIGN_LEFT, 0.0f);

    char summary[128];
    switch (i) {
    case 0:
        snprintf(summary, sizeof summary, "%s, %s", T(st->theme == THEME_DARK ? "Dark" : "Light"),
                 T(theme_accent_name(st->accent)));
        break;
    case 1:
        if (lib->scanning)
            snprintf(summary, sizeof summary, T("Scanning..."));
        else
            snprintf(summary, sizeof summary, TN("%d song, lyrics", "%d songs, lyrics", lib->count), lib->count);
        break;
    case 2:
        snprintf(summary, sizeof summary, "%s", T(st->offline ? "Offline mode is on" : "Computer, another 3DS"));
        break;
    case 3: {
        SaverState saver = settings_saver_state(st);
        snprintf(summary, sizeof summary, "%s", T(saver == SAVER_ALL ? "On" : (saver == SAVER_SOME ? "Some on" : "Off")));
        break;
    }
    default:
        snprintf(summary, sizeof summary, T("Buttons, tour, credits"));
        break;
    }
    const float right = 304.0f;
    ui_icon_chevron(right - 14.0f, row_y + 20.0f, 8.0f, false, COL_TEXT_MUTED);
    float room = right - 26.0f - (50.0f + ui_text_width(title, TEXT_BODY) + 10.0f);
    ui_text_vcenter(summary, right - 26.0f, row_y + 3.0f, 34.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_RIGHT, room);
}

/* A battery saving option: its name, and On/Off. */
static void draw_battery_row(float row_y, const char *label, bool on)
{
    draw_setting_label(row_y, label);
    draw_segmented(row_y, "On", "Off", on ? 0 : 1);
}

static void draw_setting_content(const App *app, int setting, float row_y)
{
    const Library *lib = &app->library;
    const Settings *st = &app->settings;
    switch (setting) {
    case SETTING_CAT_LOOK:
    case SETTING_CAT_MUSIC:
    case SETTING_CAT_CONNECT:
    case SETTING_BATTERY:
    case SETTING_CAT_ABOUT:
        draw_setting_category(app, setting, row_y);
        break;

    case SETTING_THEME:
        draw_setting_label(row_y, "Theme");
        draw_segmented(row_y, "Light", "Dark", st->theme == THEME_DARK ? 1 : 0);
        break;

    case SETTING_ACCENT: {
        draw_setting_label(row_y, "Accent");
        int chosen = st->accent;
        for (int i = 0; i < theme_accent_count(); i++) {
            UiRect s = app_settings_swatch_rect(row_y, i);
            float cx = s.x + s.w * 0.5f;
            float cy = s.y + s.h * 0.5f;
            const float r = 9.0f;
            /* The chosen colour gets a ring and a check mark, not just a colour. */
            if (i == chosen) {
                ui_circle(cx, cy, 12.5f, COL_TEXT);
                ui_circle(cx, cy, 11.0f, COL_PANEL_TOP);
            } else {
                ui_circle(cx, cy + 1.5f, r, COL_SHADOW);
            }
            ui_circle(cx, cy, r, theme_accent_swatch(i));
            ui_ellipse(cx - r * 0.55f, cy - r * 0.85f, r * 1.1f, r * 0.6f, ui_with_alpha(COL_WHITE, 0x70));
            if (i == chosen)
                ui_icon_check(cx, cy + 1.0f, 9.0f, COL_WHITE);
        }
        break;
    }

    case SETTING_SEEK: {
        static const char *const labels[SEEK_STEP_COUNT] = { "5 s", "10 s", "15 s", "30 s" };
        draw_setting_label(row_y, "Seek step");
        draw_segmented_n(row_y, labels, SEEK_STEP_COUNT, settings_seek_index(st));
        break;
    }

    case SETTING_EVEN_VOLUME:
        draw_battery_row(row_y, "Even volume", st->even_volume);
        break;

    case SETTING_EQUALIZER: {
        static const char *const labels[EQ_COUNT] = { "Off", "Bass", "Vocal", "Small speakers", "My own" };
        draw_setting_label(row_y, "Equalizer");
        draw_setting_value(row_y, labels[st->equalizer], false, app->frame);
        break;
    }

    case SETTING_CLOCK:
        draw_setting_label(row_y, "Clock");
        draw_segmented(row_y, "24-hour", "12-hour", st->clock_12h ? 1 : 0);
        break;

    case SETTING_LANGUAGE: {
        char value[64];
        if (st->language == LANG_AUTO)
            snprintf(value, sizeof value, T("Automatic (%s)"), lang_name(lang_current()));
        else
            snprintf(value, sizeof value, "%s", lang_name(st->language));
        draw_setting_label(row_y, "Language");
        draw_setting_value(row_y, value, false, app->frame);
        break;
    }

    case SETTING_LIST_STYLE:
        draw_setting_label(row_y, "List rows");
        draw_segmented(row_y, "Compact", "Spaced", st->list_spaced ? 1 : 0);
        break;

    case SETTING_LIBRARY: {
        draw_setting_label(row_y, "Music library");
        char status[128];
        if (lib->scanning)
            snprintf(status, sizeof status, T("Scanning... %d found"), library_scan_found(lib));
        else if (lib->state == LIBRARY_READY)
            snprintf(status, sizeof status, TN("%d song - Scan again", "%d songs - Scan again", lib->count), lib->count);
        else
            snprintf(status, sizeof status, T("Scan again"));
        draw_setting_value(row_y, status, lib->scanning, app->frame);
        break;
    }

    case SETTING_LYRICS: {
        draw_setting_label(row_y, "Lyrics");
        char status[192];
        const typeof(app->lyrics_batch) *b = &app->lyrics_batch;
        if (b->running)
            snprintf(status, sizeof status, T("%d of %d checked, %d found"), b->checked, b->count,
                     b->words + b->lines + b->plain);
        else
            snprintf(status, sizeof status, T(st->offline ? "Offline mode is on" : "Download missing lyrics"));
        draw_setting_value(row_y, status, b->running, app->frame);
        break;
    }

    case SETTING_RECEIVE:
        draw_setting_label(row_y, "Another 3DS");
        draw_setting_value(row_y, st->offline ? "Offline mode is on" : "Receive songs from a 3DS", false, app->frame);
        break;

    case SETTING_TRANSFER:
        draw_setting_label(row_y, "Computer");
        draw_setting_value(row_y, st->offline ? "Offline mode is on" : "Transfer songs from a browser", false,
                           app->frame);
        break;

    case SETTING_HELP:
        draw_setting_label(row_y, "Help");
        draw_setting_value(row_y, "What each button does", false, app->frame);
        break;

    case SETTING_WELCOME:
        draw_setting_label(row_y, "Welcome");
        draw_setting_value(row_y, "Take the first-launch tour again", false, app->frame);
        break;

    case SETTING_UPDATE:
        draw_setting_label(row_y, "Update");
        draw_setting_value(row_y, st->offline ? "Offline mode is on" : app->update_version[0] ? "A new version is out!" :
                           "Look for a new version", false, app->frame);
        break;

    case SETTING_UPDATES:
        draw_battery_row(row_y, "Check daily", st->updates);
        break;

    case SETTING_CHANGES:
        draw_setting_label(row_y, "What's new");
        draw_setting_value(row_y, "The changes in each version", false, app->frame);
        break;

    case SETTING_CREDITS:
        draw_setting_label(row_y, "Credits");
        draw_setting_value(row_y, "Who and what made Aqua Wave", false, app->frame);
        break;

    case SETTING_SAVER: {
        draw_setting_label(row_y, "Save battery");
        SaverState saver = settings_saver_state(st);
        draw_segmented(row_y, "All on", "All off", saver == SAVER_ALL ? 0 : (saver == SAVER_OFF ? 1 : -1));
        break;
    }
    case SETTING_ANIMATIONS: draw_battery_row(row_y, "Animations", st->animations); break;
    case SETTING_SMOOTH:     draw_battery_row(row_y, "Smooth edges", st->smooth); break;
    case SETTING_OFFLINE:    draw_battery_row(row_y, "Offline mode", st->offline); break;
    case SETTING_DIM:        draw_battery_row(row_y, "Dim screens", st->dim); break;
    case SETTING_SCREEN_OFF: draw_battery_row(row_y, "Idle screen off", st->screen_off); break;
    case SETTING_HALF_RATE:  draw_battery_row(row_y, "30 frames/sec", st->half_rate); break;

    default:
        break;
    }
}

static void draw_settings(const App *app)
{
    const ListView *lv = &app->settings_list;
    ui_rect(0.0f, LIST_Y, BOTTOM_W, SETTINGS_LIST_H, COL_BG_BOTTOM);

    /* Changing page: the new one slides in from the side it lies on. */
    float page = ease_out(app->anim.settings_page);
    ui_push(32.0f * (float)app->anim.settings_page_dir * (1.0f - page), 0.0f, page);
    int rows = app_settings_rows(app);
    for (int row = 0; row < rows; row++)
        draw_setting_frame(app_settings_row_y(app, row));
    draw_setting_focus(LIST_Y + app->anim.settings_highlight - lv->scroll);
    for (int row = 0; row < rows; row++)
        draw_setting_content(app, app_setting_at(app, row), app_settings_row_y(app, row));
    ui_pop();
    draw_scrollbar(lv);
}

/* ---- Visualizer picker ------------------------------------------------------------------------- */

static void draw_vis_picker(const App *app)
{
    const AppAnim *a = &app->anim;
    ui_rect(0.0f, LIST_Y, BOTTOM_W, SCREEN_H - LIST_Y, COL_BG_BOTTOM);
    /* The focus glides from preview to preview. */
    UiRect first = app_vis_tile_rect(app, 0);
    draw_focus_ring((UiRect){ VIS_GRID_X + a->vis_highlight, first.y + a->vis_highlight_y, VIS_TILE_W, VIS_TILE_H },
                    8.0f);
    for (int i = 0; i < app_vis_count(app); i++) {
        UiRect r = app_vis_tile_rect(app, i);
        if (r.y > SCREEN_H || r.y + r.h < VIS_LIST_Y)
            continue;
        int vis = app_vis_at(app, i);
        /* Only the tile under the finger (the list's pressed row is a whole row of three). */
        bool pressed = app->touch_in_vis && app->vis_list.pressed_row == i / VIS_COLS && app->vis_touch_x >= r.x &&
                       app->vis_touch_x < r.x + r.w;
        ui_panel(r.x, r.y, r.w, r.h, 7.0f);
        const float tx = r.x + (r.w - VIS_THUMB_W) * 0.5f, ty = r.y + (r.h - VIS_THUMB_H) * 0.5f;
        /* The preview, laid out at its own size and drawn smaller. */
        ui_view_begin(tx, ty, VIS_THUMB_SCALE);
        vis_draw_thumb(app, vis, 0.0f, 0.0f, VIS_THUMB_DESIGN_W, VIS_THUMB_DESIGN_H);
        ui_view_end();
        /* The name on a glass strip along the bottom of the preview. */
        const float strip = 15.0f;
        bool chosen = app_vis_chosen(app, vis);
        ui_rect(tx, ty + VIS_THUMB_H - strip, VIS_THUMB_W, strip, ui_with_alpha(COL_LIST_BG, 0xE6));
        ui_rect(tx, ty + VIS_THUMB_H - strip, VIS_THUMB_W, 1.0f, COL_PANEL_EDGE);
        ui_text_vcenter(app_visualizer_name(app, vis), tx + VIS_THUMB_W * 0.5f, ty + VIS_THUMB_H - strip, strip,
                        TEXT_TINY, chosen ? COL_PRIMARY_INK : COL_TEXT, UI_ALIGN_CENTER, VIS_THUMB_W - 6.0f);
        /* A thin frame, so light previews keep their edge. */
        ui_rect(tx, ty, VIS_THUMB_W, 1.0f, COL_PANEL_EDGE);
        ui_rect(tx, ty + VIS_THUMB_H - 1.0f, VIS_THUMB_W, 1.0f, COL_PANEL_EDGE);
        ui_rect(tx, ty, 1.0f, VIS_THUMB_H, COL_PANEL_EDGE);
        ui_rect(tx + VIS_THUMB_W - 1.0f, ty, 1.0f, VIS_THUMB_H, COL_PANEL_EDGE);
        if (pressed) /* see-through, so the preview still shows */
            ui_round_rect(r.x, r.y, r.w, r.h, 7.0f, ui_with_alpha(COL_PRESSED_ROW, 0x80));
        if (chosen) {
            /* What shows now: a check in the corner. */
            float cx = tx + VIS_THUMB_W - 8.0f, cy = ty + 8.0f;
            ui_circle(cx, cy + 1.0f, 6.5f, COL_SHADOW);
            ui_circle(cx, cy, 6.5f, COL_PRIMARY);
            ui_icon_check(cx, cy, 7.0f, COL_TEXT_ON_PRIMARY);
        }
        if (vis == VIS_LYRICS && !app_has_lyrics(app))
            ui_chip("No lyrics", tx + 3.0f, ty + 9.0f, COL_CHIP_BG, COL_TEXT_MUTED);
    }
    draw_scrollbar_at(&app->vis_list, VIS_LIST_Y);

    /*
     * The bar on top (previews scroll under it): styles change with the theme,
     * and a switch to see the other look straight away (Y does the same).
     */
    ui_rect(0.0f, LIST_Y, BOTTOM_W, VIS_BAR_H, COL_BG_BOTTOM);
    ui_rect_vgrad(0.0f, VIS_LIST_Y, BOTTOM_W, 4.0f, COL_SHADOW, ui_with_alpha(COL_SHADOW, 0));
    ui_rect(10.0f, VIS_LIST_Y - 1.0f, BOTTOM_W - 20.0f, 1.0f, COL_PANEL_EDGE);
    ui_text_wrapped("Styles change with the theme: try both looks.", 8.0f, LIST_Y + 1.0f, TEXT_TINY, COL_TEXT_MUTED,
                    168.0f, 2, UI_ALIGN_LEFT);
    bool dark = app->settings.theme == THEME_DARK;
    UiRect light_r = app_vis_theme_rect(0), dark_r = app_vis_theme_rect(1);
    float bw = ui_key_badge_width("Y");
    ui_key_badge("Y", light_r.x - bw - 6.0f, light_r.y + light_r.h * 0.5f);
    float w = dark_r.x + dark_r.w - light_r.x;
    ui_round_rect(light_r.x, light_r.y, w, light_r.h, light_r.h * 0.5f, COL_PANEL_EDGE);
    ui_round_rect(light_r.x + 1.0f, light_r.y + 1.0f, w - 2.0f, light_r.h - 2.0f, light_r.h * 0.5f - 1.0f, COL_LIST_BG);
    for (int mode = 0; mode < 2; mode++) {
        UiRect sr = app_vis_theme_rect(mode);
        bool on = (mode == 1) == dark;
        if (on) {
            ui_round_rect_vgrad(sr.x + 2.0f, sr.y + 2.0f, sr.w - 4.0f, sr.h - 4.0f, (sr.h - 4.0f) * 0.5f,
                                COL_PRIMARY_LIGHT, COL_PRIMARY);
            ui_gloss(sr.x + 2.0f, sr.y + 2.0f, sr.w - 4.0f, sr.h - 4.0f, (sr.h - 4.0f) * 0.5f);
        }
        ui_text_vcenter(mode ? "Dark" : "Light", sr.x + sr.w * 0.5f, sr.y, sr.h, TEXT_SMALL,
                        on ? COL_TEXT_ON_PRIMARY : COL_TEXT_MUTED, UI_ALIGN_CENTER, 0.0f);
    }
}

/* ---- Computer transfer -------------------------------------------------------------------------- */

static void draw_transfer_button(const App *app, const char *label, const char *key, bool primary)
{
    UiRect r;
    if (!app_button_rect(app, BTN_TRANSFER_ACTION, &r))
        return;
    float dy = ui_button(r, primary ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY,
                         app_button_pressed(app, BTN_TRANSFER_ACTION), true);
    float bw = ui_key_badge_width(key);
    float total = bw + 6.0f + ui_text_width(label, TEXT_SMALL);
    float bx = r.x + (r.w - total) * 0.5f;
    ui_key_badge(key, bx, r.y + r.h * 0.5f + dy);
    ui_text_vcenter(label, bx + bw + 6.0f, r.y + dy, r.h, TEXT_SMALL, primary ? COL_TEXT_ON_PRIMARY : COL_TEXT,
                    UI_ALIGN_LEFT, 0.0f);
}

static void draw_transfer(const App *app)
{
    const TransferStatus *t = &app->transfer_status;
    const float cx = BOTTOM_W * 0.5f;
    ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, COL_BG_BOTTOM);
    ui_panel(8.0f, 36.0f, 304.0f, 158.0f, 12.0f);

    if (t->state == TRANSFER_NO_WIFI || t->state == TRANSFER_FAILED || t->state == TRANSFER_STOPPED) {
        bool wifi = t->state == TRANSFER_NO_WIFI;
        ui_icon_warning(cx, 60.0f, 22.0f);
        ui_text(wifi ? "The 3DS isn't on Wi-Fi" : "The transfer couldn't start", cx, 76.0f, TEXT_HEADING, COL_TEXT,
                UI_ALIGN_CENTER, 290.0f);
        ui_text_wrapped(wifi ? "Turn on wireless and connect to your network in System Settings > Internet "
                               "Settings, then try again."
                             : "Networking didn't start on the 3DS. Check that wireless is on, then try again.",
                        cx, 98.0f, TEXT_SMALL, COL_TEXT_MUTED, 280.0f, 3, UI_ALIGN_CENTER);
        draw_transfer_button(app, "Try again", "A", true);
        return;
    }

    ui_text("On a computer on the same Wi-Fi, open:", cx, 42.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_CENTER, 290.0f);
    ui_text(t->address, cx, 58.0f, TEXT_TITLE, COL_PRIMARY_INK, UI_ALIGN_CENTER, 296.0f);

    /* The code, one digit per box, so it is easy to copy. */
    const float box = 26.0f, gap = 6.0f, by = 88.0f;
    float label_w = ui_text_width("Code", TEXT_SMALL) + 10.0f;
    float total = label_w + 4.0f * box + 3.0f * gap;
    float x = cx - total * 0.5f;
    ui_text_vcenter("Code", x, by, box, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 0.0f);
    x += label_w;
    for (int i = 0; i < 4 && t->pin[i]; i++, x += box + gap) {
        ui_round_rect(x, by, box, box + 2.0f, 6.0f, COL_FOCUS);
        ui_round_rect(x + 2.0f, by + 2.0f, box - 4.0f, box - 2.0f, 5.0f, COL_PANEL_TOP);
        char digit[2] = { t->pin[i], 0 };
        ui_text_vcenter(digit, x + box * 0.5f, by + 1.0f, box, TEXT_TITLE, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    }

    /* What is happening: an upload with its progress, or whether a browser is connected. */
    float sy = 124.0f;
    if (t->upload_name[0]) {
        char line[600];
        snprintf(line, sizeof line, T("Receiving %s"), t->upload_name);
        ui_text(line, 24.0f, sy, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 272.0f);
        float fraction = t->upload_total > 0 ? (float)t->upload_done / (float)t->upload_total : 0.0f;
        if (fraction > 1.0f)
            fraction = 1.0f;
        ui_round_rect(24.0f, sy + 17.0f, 272.0f, 7.0f, 3.5f, COL_SCROLL_TRACK);
        ui_round_rect_vgrad(24.0f, sy + 17.0f, 7.0f + 265.0f * fraction, 7.0f, 3.5f, COL_PRIMARY_LIGHT, COL_PRIMARY);
    } else {
        bool connected = t->browser_connected;
        ui_circle(28.0f, sy + 8.0f, 4.5f, connected ? COL_SUCCESS : COL_TEXT_MUTED);
        char line[440];
        if (t->files_received > 0)
            snprintf(line, sizeof line, TN("%s %d file received.", "%s %d files received.", t->files_received),
                     T(connected ? "Connected." : "Waiting."), t->files_received);
        else
            snprintf(line, sizeof line, "%s", T(connected ? "A browser is connected." : "Waiting for a browser..."));
        ui_text(line, 38.0f, sy, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 258.0f);
        if (t->last_event[0] && t->changes > 0)
            ui_text(t->last_event, 38.0f, sy + 15.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, 258.0f);
    }
    draw_transfer_button(app, "Stop", "B", false);
}

/* ---- Local share --------------------------------------------------------------------------------- */

static void format_bytes(char *out, size_t size, uint64_t bytes)
{
    if (bytes >= 1024u * 1024u * 1024u)
        snprintf(out, size, "%.1f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= 1024u * 1024u)
        snprintf(out, size, "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    else
        snprintf(out, size, "%u KB", (unsigned)((bytes + 1023u) / 1024u));
}

/* "12 files, 40.2 MB" */
static void format_files(char *out, size_t size, int files, uint64_t bytes)
{
    char amount[24];
    format_bytes(amount, sizeof amount, bytes);
    snprintf(out, size, TN("%d file, %s", "%d files, %s", files), files, amount);
}

static void draw_share_button(const App *app, ButtonId id, const char *label, const char *key, bool primary)
{
    UiRect r;
    if (!app_button_rect(app, id, &r))
        return;
    float dy = ui_button(r, primary ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, app_button_pressed(app, id), true);
    float bw = ui_key_badge_width(key);
    float total = bw + 6.0f + ui_text_width(label, TEXT_SMALL);
    float bx = r.x + (r.w - total) * 0.5f;
    ui_key_badge(key, bx, r.y + r.h * 0.5f + dy);
    ui_text_vcenter(label, bx + bw + 6.0f, r.y + dy, r.h, TEXT_SMALL, primary ? COL_TEXT_ON_PRIMARY : COL_TEXT,
                    UI_ALIGN_LEFT, 0.0f);
}

/* The four digits that tell consoles apart, one per box (as on the computer transfer screen). */
static void draw_share_code(unsigned code, float cx, float y)
{
    char digits[8];
    snprintf(digits, sizeof digits, "%04u", code % 10000u);
    const float box = 24.0f, gap = 5.0f;
    float label_w = ui_text_width("Code", TEXT_SMALL) + 10.0f;
    float x = cx - (label_w + 4.0f * box + 3.0f * gap) * 0.5f;
    ui_text_vcenter("Code", x, y, box, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 0.0f);
    x += label_w;
    for (int i = 0; i < 4; i++, x += box + gap) {
        ui_round_rect(x, y, box, box + 2.0f, 6.0f, COL_FOCUS);
        ui_round_rect(x + 2.0f, y + 2.0f, box - 4.0f, box - 2.0f, 5.0f, COL_PANEL_TOP);
        char digit[2] = { digits[i], 0 };
        ui_text_vcenter(digit, x + box * 0.5f, y + 1.0f, box, TEXT_TITLE, COL_TEXT, UI_ALIGN_CENTER, 0.0f);
    }
}

/* Three dots taking turns, while waiting. */
static void draw_share_dots(const App *app, float cx, float cy)
{
    for (int i = 0; i < 3; i++) {
        float t = app->settings.animations ? (float)((app->frame / 10u + 3u - (unsigned)i) % 3u) : 1.0f;
        ui_circle(cx + (float)(i - 1) * 12.0f, cy, 3.5f, t == 0.0f ? COL_PRIMARY : COL_SCROLL_TRACK);
    }
}

static const char *share_kind_word(ShareKind kind)
{
    switch (kind) {
    case SHARE_KIND_FOLDER:   return "Folder";
    case SHARE_KIND_PLAYLIST: return "Playlist";
    default:                  return "Songs";
    }
}

static void draw_share_scanning(const App *app)
{
    const LinkStatus *l = &app->share_status;
    const float cx = BOTTOM_W * 0.5f;
    int count = l->found_count < SHARE_ROWS_SHOWN ? l->found_count : SHARE_ROWS_SHOWN;
    if (count == 0) {
        ui_text("Looking for a 3DS that is sending", cx, 48.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 290.0f);
        draw_share_dots(app, cx, 76.0f);
        ui_text_wrapped(l->medium == LINK_MEDIUM_WIFI
                            ? "On the other 3DS, hold A on a song, album, artist, playlist or folder, choose "
                              "\"Send to a 3DS...\" and Wi-Fi. Both must be on the same Wi-Fi network."
                            : "On the other 3DS, hold A on a song, album, artist, playlist or folder, choose "
                              "\"Send to a 3DS...\" and Local wireless. Keep the two consoles close together.",
                        cx, 92.0f, TEXT_SMALL, COL_TEXT_MUTED, 280.0f, 4, UI_ALIGN_CENTER);
        draw_share_button(app, BTN_SHARE_ACTION, "Cancel", "B", false);
        return;
    }
    ui_text("Choose the 3DS sending to you:", 18.0f, 44.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 284.0f);
    for (int i = 0; i < count; i++) {
        const LinkFound *f = &l->found[i];
        UiRect r = app_share_row_rect(i);
        bool on = i == app->share_pick;
        ui_round_rect(r.x, r.y, r.w, r.h, 7.0f, on ? COL_FOCUS : COL_PANEL_EDGE);
        ui_round_rect(r.x + 2.0f, r.y + 2.0f, r.w - 4.0f, r.h - 4.0f, 5.0f, on ? COL_FOCUS_SOFT : COL_LIST_BG);
        char line[320], detail[96], files[48];
        snprintf(line, sizeof line, "%s: %s", f->name, f->title);
        ui_text(line, r.x + 10.0f, r.y + 3.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, r.w - 20.0f);
        format_files(files, sizeof files, f->files, f->total);
        snprintf(detail, sizeof detail, T("%s \xC2\xB7 %s \xC2\xB7 code %04u"), share_kind_word(f->kind), files,
                 f->code % 10000u);
        ui_text(detail, r.x + 10.0f, r.y + 16.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, r.w - 20.0f);
    }
    draw_share_button(app, BTN_SHARE_ACTION, "Connect", "A", true);
}

/* Local wireless or Wi-Fi: two cards, the highlighted one outlined. */
static void draw_share_choose(const App *app)
{
    static const char *const titles[2] = { "Local wireless", "Wi-Fi" };
    static const char *const details[2] = {
        "Anywhere, no router needed. Keep the two consoles close.",
        "Both on the same Wi-Fi network, as at home. Can be faster.",
    };
    ui_text(app->share_status.sending ? "How should it go to the other 3DS?" : "How is the other 3DS sending?", 18.0f,
            42.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 284.0f);
    for (int i = 0; i < 2; i++) {
        UiRect r = app_share_choice_rect(i);
        bool on = i == app->share_choice;
        ui_round_rect(r.x, r.y, r.w, r.h, 8.0f, on ? COL_FOCUS : COL_PANEL_EDGE);
        ui_round_rect(r.x + 2.0f, r.y + 2.0f, r.w - 4.0f, r.h - 4.0f, 6.0f, on ? COL_FOCUS_SOFT : COL_LIST_BG);
        ui_text(titles[i], r.x + 12.0f, r.y + 4.0f, TEXT_BODY, COL_TEXT, UI_ALIGN_LEFT, r.w - 24.0f);
        ui_text(details[i], r.x + 12.0f, r.y + 23.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, r.w - 24.0f);
    }
    ui_text("Choose the same on both consoles.", BOTTOM_W * 0.5f, 146.0f, TEXT_TINY, COL_TEXT_MUTED,
            UI_ALIGN_CENTER, 284.0f);
    draw_share_button(app, BTN_SHARE_ACTION, "Cancel", "B", false);
}

static void draw_share(const App *app)
{
    const LinkStatus *l = &app->share_status;
    const ShareProgress *p = &l->progress;
    const float cx = BOTTOM_W * 0.5f;
    ShareView v = app_share_view(app);
    ui_rect(0.0f, LIST_Y, BOTTOM_W, LIST_H, COL_BG_BOTTOM);
    ui_panel(8.0f, 36.0f, 304.0f, 158.0f, 12.0f);
    const char *peer = l->peer[0] ? l->peer : "The other 3DS";
    char line[640], files[64];

    switch (v) {
    case SHARE_VIEW_CHOOSE:
        draw_share_choose(app);
        return;

    case SHARE_VIEW_SCANNING:
        draw_share_scanning(app);
        return;

    case SHARE_VIEW_PREPARING:
        ui_text("Getting the files ready", cx, 56.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 290.0f);
        draw_share_dots(app, cx, 84.0f);
        ui_text_wrapped("Lyrics files and cover pictures go with the songs.", cx, 100.0f, TEXT_SMALL,
                        COL_TEXT_MUTED, 280.0f, 2, UI_ALIGN_CENTER);
        draw_share_button(app, BTN_SHARE_ACTION, "Cancel", "B", false);
        return;

    case SHARE_VIEW_HOSTING:
        ui_text(l->title, cx, 42.0f, TEXT_HEADING, COL_PRIMARY_INK, UI_ALIGN_CENTER, 290.0f);
        format_files(files, sizeof files, l->files, l->total);
        snprintf(line, sizeof line, "%s \xC2\xB7 %s%s", share_kind_word(l->kind), files,
                 T(l->too_many ? " (the first 4000)" : ""));
        ui_text(line, cx, 62.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_CENTER, 290.0f);
        draw_share_code(l->code, cx, 80.0f);
        ui_text_wrapped(l->medium == LINK_MEDIUM_WIFI
                            ? "On the other 3DS (on the same Wi-Fi), open Settings > Connections > Another 3DS, choose Wi-Fi, "
                              "then this code."
                            : "On the other 3DS, open Settings > Connections > Another 3DS, choose Local wireless, then this code.",
                        cx, 116.0f, TEXT_SMALL, COL_TEXT, 280.0f, 3, UI_ALIGN_CENTER);
        draw_share_button(app, BTN_SHARE_ACTION, "Stop", "B", false);
        return;

    case SHARE_VIEW_CONNECTING:
    case SHARE_VIEW_WAITING:
        if (v == SHARE_VIEW_CONNECTING)
            snprintf(line, sizeof line, T("Connecting to %s"), peer);
        else if (l->sending)
            snprintf(line, sizeof line, T("%s is looking at it"), peer);
        else
            snprintf(line, sizeof line, T("Getting the list from %s"), peer);
        ui_text(line, cx, 50.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 290.0f);
        ui_text(l->title, cx, 72.0f, TEXT_SMALL, COL_PRIMARY_INK, UI_ALIGN_CENTER, 290.0f);
        draw_share_dots(app, cx, 100.0f);
        if (l->sending && v == SHARE_VIEW_WAITING)
            ui_text("Waiting for them to choose Receive.", cx, 116.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_CENTER,
                    290.0f);
        draw_share_button(app, BTN_SHARE_ACTION, v == SHARE_VIEW_CONNECTING ? "Cancel" : "Stop", "B", false);
        return;

    case SHARE_VIEW_OFFER: {
        snprintf(line, sizeof line, T("%s wants to send you:"), peer);
        ui_text(line, cx, 42.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_CENTER, 290.0f);
        ui_text(l->title, cx, 58.0f, TEXT_HEADING, COL_PRIMARY_INK, UI_ALIGN_CENTER, 290.0f);
        format_files(files, sizeof files, p->files, p->total);
        snprintf(line, sizeof line, "%s \xC2\xB7 %s", share_kind_word(l->kind), files);
        ui_text(line, cx, 80.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_CENTER, 290.0f);
        const char *error = app_share_error(app);
        if (error[0])
            ui_text_wrapped(error, cx, 102.0f, TEXT_SMALL, COL_ERROR_TEXT, 280.0f, 3, UI_ALIGN_CENTER);
        else
            ui_text_wrapped("They go into your Music folder. Songs you already have are left out.", cx, 102.0f,
                            TEXT_SMALL, COL_TEXT_MUTED, 280.0f, 3, UI_ALIGN_CENTER);
        draw_share_button(app, BTN_SHARE_ALT, "No thanks", "B", false);
        draw_share_button(app, BTN_SHARE_ACTION, "Receive", "A", true);
        return;
    }

    case SHARE_VIEW_MOVING: {
        snprintf(line, sizeof line, T(l->sending ? "Sending to %s" : "Receiving from %s"), peer);
        ui_text(line, cx, 42.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_CENTER, 290.0f);
        ui_text(l->title, cx, 58.0f, TEXT_HEADING, COL_PRIMARY_INK, UI_ALIGN_CENTER, 290.0f);
        if (p->current[0]) {
            const char *name = strrchr(p->current, '/');
            snprintf(line, sizeof line, T("%d of %d: %s"), p->files_done + 1 > p->files ? p->files : p->files_done + 1,
                     p->files, name ? name + 1 : p->current);
            ui_text(line, 24.0f, 82.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 272.0f);
        }
        float fraction = p->total > 0 ? (float)((double)p->done / (double)p->total) : 1.0f;
        if (fraction > 1.0f)
            fraction = 1.0f;
        ui_round_rect(24.0f, 102.0f, 272.0f, 8.0f, 4.0f, COL_SCROLL_TRACK);
        ui_round_rect_vgrad(24.0f, 102.0f, 8.0f + 264.0f * fraction, 8.0f, 4.0f, COL_PRIMARY_LIGHT, COL_PRIMARY);
        char done[24], total[24];
        format_bytes(done, sizeof done, p->done);
        format_bytes(total, sizeof total, p->total);
        int n = snprintf(line, sizeof line, T("%s of %s"), done, total);
        if (app->share_speed > 1.0f && n > 0 && (size_t)n < sizeof line) {
            char speed[24];
            format_bytes(speed, sizeof speed, (uint64_t)app->share_speed);
            float left = (float)(p->total > p->done ? p->total - p->done : 0) / app->share_speed;
            if (left >= 90.0f)
                snprintf(line + n, sizeof line - (size_t)n, T(" \xC2\xB7 %s/s \xC2\xB7 about %d min left"), speed,
                         (int)(left / 60.0f + 0.5f));
            else
                snprintf(line + n, sizeof line - (size_t)n, T(" \xC2\xB7 %s/s \xC2\xB7 under a minute left"), speed);
        }
        ui_text(line, cx, 116.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_CENTER, 290.0f);
        ui_text("You can keep listening while it goes.", cx, 136.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_CENTER,
                290.0f);
        draw_share_button(app, BTN_SHARE_ACTION, "Stop", "B", false);
        return;
    }

    case SHARE_VIEW_DONE: {
        ui_icon_check(cx, 56.0f, 18.0f, COL_SUCCESS);
        snprintf(line, sizeof line, T(l->sending ? "Sent to %s" : "Received from %s"), peer);
        ui_text(line, cx, 70.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 290.0f);
        int fresh = p->files_done - p->files_skipped;
        if (l->sending)
            snprintf(line, sizeof line, TN("%s: %d file.", "%s: %d files.", p->files), l->title, p->files);
        else if (p->files_skipped > 0)
            snprintf(line, sizeof line, T("New files in your Music folder: %d. Already there: %d."), fresh,
                     p->files_skipped);
        else
            snprintf(line, sizeof line, TN("%d new file in your Music folder.", "%d new files in your Music folder.", fresh), fresh);
        int lines = ui_text_wrapped(line, cx, 92.0f, TEXT_SMALL, COL_TEXT_MUTED, 280.0f, 2, UI_ALIGN_CENTER);
        if (!l->sending && app->share_playlist[0]) {
            snprintf(line, sizeof line, T("The playlist \"%s\" is in your playlists."), app->share_playlist);
            ui_text_wrapped(line, cx, 92.0f + 14.0f * (float)(lines > 0 ? lines : 1), TEXT_SMALL, COL_TEXT_MUTED,
                            280.0f, 2, UI_ALIGN_CENTER);
        }
        draw_share_button(app, BTN_SHARE_ACTION, "Done", "A", true);
        return;
    }

    default: {
        const char *title = "Local share stopped", *detail = "";
        bool kept = !l->sending && p->files_done > p->files_skipped;
        switch (v) {
        case SHARE_VIEW_DECLINED:
            snprintf(line, sizeof line, T(l->sending ? "%s said no thanks" : "You said no thanks"), peer);
            title = line;
            break;
        case SHARE_VIEW_STOPPED:
            title = "Stopped on the other 3DS";
            detail = kept ? "The files that had fully arrived were kept." : "";
            break;
        case SHARE_VIEW_CANCELLED:
            title = "Stopped";
            detail = kept ? "The files that had fully arrived were kept." : "";
            break;
        default:
            title = "Local share didn't work";
            detail = T(app_share_error(app));
            break;
        }
        if (v == SHARE_VIEW_FAILED)
            ui_icon_warning(cx, 58.0f, 22.0f);
        ui_text(title, cx, 74.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, 290.0f);
        if (detail[0])
            ui_text_wrapped(detail, cx, 96.0f, TEXT_SMALL, COL_TEXT_MUTED, 280.0f, 4, UI_ALIGN_CENTER);
        draw_share_button(app, BTN_SHARE_ACTION, "Done", "A", true);
        return;
    }
    }
}

/* ---- Lower screen composition ---------------------------------------------------------------- */

static void draw_bottom_screen(const App *app)
{
    const AppAnim *a = &app->anim;
    float settings = ease_out(a->settings);
    float now = ease_out(a->now);

    /* The library stays underneath, so closing a screen reveals it where it was. */
    if (settings < 1.0f && now < 1.0f) {
        ListMode mode = app_list_mode(app);
        if (app_view(app) == VIEW_HOME)
            draw_home(app);
        else if (mode == LIST_ENTRIES)
            draw_list(app);
        else
            draw_state_card(app, mode);
    }
    if (a->now > 0.001f && settings < 1.0f) {
        ui_push(0.0f, 36.0f * (1.0f - now), now);
        draw_now_screen(app);
        ui_pop();
    }
    if (a->queue > 0.001f && settings < 1.0f) {
        float q = ease_out(a->queue);
        ui_push(0.0f, 28.0f * (1.0f - q), q);
        draw_queue(app);
        ui_pop();
    }
    /* Settings and the visualizer picker cover the whole screen below the header, music bar included. */
    float vis = ease_out(a->vis);
    if (settings < 1.0f && vis < 1.0f)
        draw_transport(app);
    if (a->vis > 0.001f && settings < 1.0f) {
        ui_push(0.0f, 28.0f * (1.0f - vis), vis);
        draw_vis_picker(app);
        ui_pop();
    }
    if (a->settings > 0.001f) {
        ui_push(48.0f * (1.0f - settings), 0.0f, settings);
        draw_settings(app);
        ui_pop();
    }
    if (a->transfer > 0.001f) {
        float e = ease_out(a->transfer);
        ui_push(0.0f, 30.0f * (1.0f - e), e);
        draw_transfer(app);
        ui_pop();
    }
    if (a->share > 0.001f) {
        float e = ease_out(a->share);
        ui_push(0.0f, 30.0f * (1.0f - e), e);
        draw_share(app);
        ui_pop();
    }

    draw_header(app);
    draw_toast(app);

    if (a->sleep > 0.001f)
        draw_sleep_window(app);
    if (a->menu > 0.001f)
        draw_menu(app);
    panel_draw(app);
    if (app->recap.anim > 0.001f) {
        recap_draw_bottom(app);
        draw_toast(app);
    }
    if (a->help > 0.001f)
        draw_help(app);
    if (a->credits > 0.001f)
        draw_credits(app);
}

/* While starting up, the app underneath is drawn as soon as the songs are there, so its pictures get made. */
static bool splash_covers(const App *app)
{
    return app->anim.splash > 0.999f && app->library.state == LIBRARY_IDLE;
}

/* The first-launch welcome covers both screens; it fades out over the app when finished. The splash covers both too. */
void screen_draw_top(const App *app)
{
    if (!splash_covers(app)) {
        if (app->anim.welcome < 0.999f)
            draw_top_screen(app);
        if (app->recap.anim > 0.001f)
            recap_draw_top(app);
        if (app->show_perf)
            draw_perf(app);
        if (app->anim.welcome > 0.001f)
            welcome_draw_top(app);
    }
    if (app->anim.splash > 0.001f)
        splash_draw_top(app);
}

void screen_draw_bottom(const App *app)
{
    if (!splash_covers(app)) {
        if (app->anim.welcome < 0.999f)
            draw_bottom_screen(app);
        if (app->anim.welcome > 0.001f)
            welcome_draw_bottom(app);
    }
    if (app->anim.splash > 0.001f)
        splash_draw_bottom(app);
}
