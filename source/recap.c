#include "recap.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "lang.h"
#include "textutil.h"
#include "theme.h"
#include "worker.h"

enum { HIT_NONE, HIT_NEXT, HIT_BACK, HIT_CLOSE, HIT_YEAR, HIT_PLAYLIST };

#define NEXT_RECT     ((UiRect){ 206.0f, 202.0f, 104.0f, 30.0f })
#define BACK_RECT     ((UiRect){ 10.0f, 202.0f, 104.0f, 30.0f })
#define CLOSE_RECT    ((UiRect){ 214.0f, 4.0f, 100.0f, 24.0f })
#define ACTION_RECT   ((UiRect){ 50.0f, 146.0f, 220.0f, 34.0f })
#define GROW_FRAMES   50

static float ease_out(float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

/* ---- What it shows ----------------------------------------------------------------------------- */

static bool page_shown(const Recap *r, int page)
{
    switch (page) {
    case RECAP_HELLO:   return true;
    case RECAP_SONGS:   return r->data.song_count > 0;
    case RECAP_ARTISTS: return r->data.artist_count > 0;
    case RECAP_ALBUMS:  return r->data.album_count > 0;
    case RECAP_MONTHS:  return r->data.best_month > 0;
    default:            return r->data.plays > 0;
    }
}

static int page_after(const Recap *r, int dir)
{
    int page = r->page + dir;
    while (page >= 0 && page < RECAP_PAGES && !page_shown(r, page))
        page += dir;
    return page >= 0 && page < RECAP_PAGES ? page : -1;
}

static const Year *shown_year(const App *app)
{
    return app->recap.last_year ? &app->recap.other : &app->year;
}

static void collect(App *app)
{
    Recap *r = &app->recap;
    const Year *y = shown_year(app);
    year_recap(y, &app->library, year_start(y->year), year_start(y->year + 1), &r->data);
    r->generation = app->library.generation;
    if (!page_shown(r, r->page))
        r->page = RECAP_HELLO;
}

static bool has_other(const App *app)
{
    return app->recap.other.count > 0;
}

static void go_to(App *app, int page, int dir)
{
    Recap *r = &app->recap;
    r->page = page;
    r->dir = dir;
    r->turn = app->settings.animations ? 0.0f : 1.0f;
    r->frames = app->settings.animations ? 0 : GROW_FRAMES;
    app->dirty = true;
}

static void show_year(App *app, bool last)
{
    app->recap.last_year = last;
    app->recap.saved = false;
    collect(app);
    go_to(app, RECAP_HELLO, last ? -1 : 1);
}

static void load_job(void *arg)
{
    App *app = arg;
    char file[96];
    app_year_file(file, sizeof file, app->recap.load_year);
    if (!year_load(&app->recap.other, file, app->recap.load_year))
        year_init(&app->recap.other, app->recap.load_year); /* unreadable: as if there was none */
}

void recap_open(App *app)
{
    Recap *r = &app->recap;
    app_count_listening(app);
    if (app->stats_saving)
        files_wait(); /* the year may be changing on the other thread */
    app_cancel_touch(app);
    r->open = true;
    r->pressed = HIT_NONE;
    r->load_year = app->year.year - 1;
    if (r->other.year != r->load_year)
        r->loading = false; /* asked for in recap_update */
    show_year(app, false);
}

void recap_close(App *app)
{
    app->recap.open = false;
    app->recap.pressed = HIT_NONE;
}

void recap_update(App *app)
{
    Recap *r = &app->recap;
    if (r->loading) {
        if (files_busy())
            return;
        r->loading = false;
        int year, month;
        year_date((long long)time(NULL), &year, &month);
        /* In January, the year to look back on is the one that just ended. */
        if (r->open && has_other(app) && !r->last_year && r->page == RECAP_HELLO && month == 1)
            show_year(app, true);
        app->dirty = true;
        return;
    }
    if (!r->open)
        return;
    if (r->other.year != r->load_year && !files_busy()) {
        r->loading = files_start(load_job, app);
        return;
    }
    if (r->generation != app->library.generation && !app->stats_saving)
        collect(app); /* the songs were listed again: their places changed */
}

void recap_animate(App *app)
{
    Recap *r = &app->recap;
    float to = r->open ? 1.0f : 0.0f;
    if (!app->settings.animations) {
        r->anim = to;
        r->turn = 1.0f;
        r->frames = GROW_FRAMES;
        return;
    }
    r->anim = fabsf(to - r->anim) < 0.004f ? to : r->anim + (to - r->anim) * 0.2f;
    r->turn = r->turn > 0.996f ? 1.0f : r->turn + (1.0f - r->turn) * 0.16f;
    if (r->frames < GROW_FRAMES)
        r->frames++;
}

static int cover_track(const App *app, RecapPage page, int i)
{
    const YearRecap *d = &app->recap.data;
    const Library *lib = &app->library;
    if (page == RECAP_SONGS)
        return i < d->song_count ? d->top_songs[i].item : -1;
    if (page == RECAP_ARTISTS)
        return i < d->artist_count ? lib->artists[d->top_artists[i].item].tracks[0] : -1;
    return i < d->album_count ? lib->albums[d->top_albums[i].item].tracks[0] : -1;
}

int recap_cover_tracks(const App *app, int *out, int max)
{
    int n = 0;
    if (app->recap.generation != app->library.generation)
        return 0;
    for (int page = RECAP_SONGS; page <= RECAP_ALBUMS; page++)
        for (int i = 0; i < RECAP_TOP && n < max; i++)
            if (cover_track(app, (RecapPage)page, i) >= 0)
                out[n++] = cover_track(app, (RecapPage)page, i);
    return n;
}

unsigned recap_signature(const App *app)
{
    const Recap *r = &app->recap;
    return (unsigned)(r->open * 2 + r->last_year) * 31u + (unsigned)(r->page * 8 + r->pressed) + (unsigned)r->saved * 997u +
           (unsigned)r->other.count * 7919u;
}

/* ---- Buttons and touch -------------------------------------------------------------------------- */

static void turn(App *app, int dir)
{
    int page = page_after(&app->recap, dir);
    if (page >= 0)
        go_to(app, page, dir);
    else if (dir > 0)
        recap_close(app);
}

static bool action_shown(const App *app, int *hit)
{
    const Recap *r = &app->recap;
    if (r->page == RECAP_HELLO && has_other(app))
        *hit = HIT_YEAR;
    else if (r->page == RECAP_END && !r->saved && r->data.song_count > 0)
        *hit = HIT_PLAYLIST;
    else
        return false;
    return true;
}

static void act(App *app, int hit)
{
    switch (hit) {
    case HIT_NEXT:     turn(app, 1); break;
    case HIT_BACK:     turn(app, -1); break;
    case HIT_CLOSE:    recap_close(app); break;
    case HIT_YEAR:     show_year(app, !app->recap.last_year); break;
    case HIT_PLAYLIST: app->recap.saved = app_save_year_playlist(app, shown_year(app)); break;
    default:           break;
    }
}

void recap_keys(App *app, const AppInput *in)
{
    int hit;
    if (in->down & (KEY_START | KEY_SELECT))
        recap_close(app);
    else if (in->down & (KEY_A | KEY_RIGHT))
        turn(app, 1);
    else if ((in->down & KEY_B) && page_after(&app->recap, -1) < 0)
        recap_close(app);
    else if (in->down & (KEY_B | KEY_LEFT))
        turn(app, -1);
    else if ((in->down & KEY_Y) && action_shown(app, &hit))
        act(app, hit);
    if (in->down & KEY_X)
        app_toggle_play(app);
    if (in->down & KEY_L)
        app_skip(app, -1);
    if (in->down & KEY_R)
        app_skip(app, 1);
}

static int hit_at(const App *app, float x, float y)
{
    int hit;
    if (ui_rect_contains(NEXT_RECT, x, y))
        return HIT_NEXT;
    if (page_after(&app->recap, -1) >= 0 && ui_rect_contains(BACK_RECT, x, y))
        return HIT_BACK;
    if (ui_rect_contains(CLOSE_RECT, x, y))
        return HIT_CLOSE;
    if (action_shown(app, &hit) && ui_rect_contains(ACTION_RECT, x, y))
        return hit;
    return HIT_NONE;
}

void recap_touch(App *app, bool started, bool ended, float x, float y)
{
    if (started) {
        app->recap.pressed = hit_at(app, x, y);
    } else if (ended) {
        int pressed = app->recap.pressed;
        app->recap.pressed = HIT_NONE;
        if (pressed != HIT_NONE && hit_at(app, x, y) == pressed)
            act(app, pressed);
    }
}

/* ---- Drawing -------------------------------------------------------------------------------------- */

/* The largest size up to `scale` at which the text fits. */
static float fit(const char *text, float scale, float smallest, float max_w)
{
    float w = ui_text_width(text, scale);
    if (w > max_w)
        scale *= max_w / w;
    return scale < smallest ? smallest : scale;
}

static float grown(const Recap *r, int delay)
{
    return ease_out((float)(r->frames - delay) / (float)(GROW_FRAMES - delay));
}

static void format_time(char *out, size_t size, long long seconds)
{
    int minutes = (int)(seconds / 60);
    if (minutes >= 60)
        snprintf(out, size, T("%d h %02d min"), minutes / 60, minutes % 60);
    else
        snprintf(out, size, T("%d min"), minutes);
}

static const char *month_name(int month)
{
    static const char *const names[13] = { "", "January", "February", "March", "April", "May", "June", "July", "August",
                                           "September", "October", "November", "December" };
    return T(names[month]);
}

static void draw_button(const App *app, UiRect r, int hit, const char *label, const char *key, bool primary)
{
    float dy = ui_button(r, primary ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, app->recap.pressed == hit, true);
    float bw = ui_key_badge_width(key);
    float scale = fit(label, TEXT_SMALL, 0.34f, r.w - bw - 18.0f);
    float x = r.x + (r.w - bw - 6.0f - ui_text_width(label, scale)) * 0.5f;
    ui_key_badge(key, x, r.y + r.h * 0.5f + dy);
    ui_text_vcenter(label, x + bw + 6.0f, r.y + dy, r.h, scale, primary ? COL_TEXT_ON_PRIMARY : COL_TEXT, UI_ALIGN_LEFT, 0.0f);
}

static void draw_cover(const App *app, int track, float x, float y, float size)
{
    int slot = track >= 0 ? app_track_cover(app, track) : -1;
    ui_round_rect(x + 1.0f, y + 2.0f, size, size, 3.0f, COL_SHADOW);
    if (slot >= 0) {
        ui_home_cover_draw(slot, x, y, size);
        return;
    }
    ui_round_rect_vgrad(x, y, size, size, 3.0f, COL_PRIMARY_LIGHT, COL_PRIMARY);
    ui_icon_note(x + size * 0.5f, y + size * 0.5f, size * 0.5f, COL_WHITE);
}

static const RecapTop *tops(const App *app, int *count)
{
    const YearRecap *d = &app->recap.data;
    switch (app->recap.page) {
    case RECAP_SONGS:   *count = d->song_count; return d->top_songs;
    case RECAP_ARTISTS: *count = d->artist_count; return d->top_artists;
    default:            *count = d->album_count; return d->top_albums;
    }
}

static const char *top_name(const App *app, int item, const char **detail)
{
    const Library *lib = &app->library;
    *detail = "";
    if (app->recap.page == RECAP_SONGS) {
        *detail = lib->tracks[item].artist;
        return lib->tracks[item].title;
    }
    if (app->recap.page == RECAP_ARTISTS)
        return lib->artists[item].name;
    if (lib->albums[item].detail)
        *detail = lib->albums[item].detail;
    return lib->albums[item].name;
}

static void bottom_top_list(const App *app)
{
    int count;
    const RecapTop *top = tops(app, &count);
    for (int i = 0; i < count; i++) {
        float t = grown(&app->recap, i * 5), y = 34.0f + (float)i * 33.0f;
        const char *detail, *name = top_name(app, top[i].item, &detail);
        char text[32];
        ui_push(24.0f * (1.0f - t), 0.0f, t);
        ui_round_rect(10.0f, y, 300.0f, 30.0f, 8.0f, i == 0 ? COL_FOCUS_SOFT : COL_LIST_BG);
        snprintf(text, sizeof text, "%d", i + 1);
        ui_text_vcenter(text, 24.0f, y, 30.0f, TEXT_BODY, COL_PRIMARY_INK, UI_ALIGN_CENTER, 0.0f);
        draw_cover(app, cover_track(app, (RecapPage)app->recap.page, i), 38.0f, y + 3.0f, 24.0f);
        if (detail[0]) {
            ui_text_vcenter(name, 70.0f, y + 1.0f, 16.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 150.0f);
            ui_text_vcenter(detail, 70.0f, y + 15.0f, 13.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_LEFT, 150.0f);
        } else {
            ui_text_vcenter(name, 70.0f, y, 30.0f, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 150.0f);
        }
        float bar = 72.0f * (float)top[i].plays / (float)(top[0].plays > 0 ? top[0].plays : 1) * t;
        ui_round_rect(230.0f, y + 20.0f, 72.0f, 5.0f, 2.5f, COL_PANEL_EDGE);
        ui_round_rect(230.0f, y + 20.0f, bar < 5.0f ? 5.0f : bar, 5.0f, 2.5f, COL_PRIMARY);
        snprintf(text, sizeof text, TN("%d play", "%d plays", top[i].plays), top[i].plays);
        ui_text_vcenter(text, 302.0f, y + 3.0f, 15.0f, TEXT_TINY, COL_TEXT, UI_ALIGN_RIGHT, 78.0f);
        ui_pop();
    }
}

static void bottom_months(const App *app)
{
    const YearRecap *d = &app->recap.data;
    const float base = 176.0f, high = 112.0f;
    ui_panel(10.0f, 34.0f, 300.0f, 160.0f, 12.0f);
    float most = (float)d->month_seconds[d->best_month];
    for (int m = 1; m <= 12; m++) {
        float t = grown(&app->recap, m * 2), x = 22.0f + (float)(m - 1) * 23.2f;
        float h = high * (float)d->month_seconds[m] / (most > 0.0f ? most : 1.0f) * t;
        ui_round_rect(x, base - high, 17.0f, high, 4.0f, COL_LIST_BG);
        if (d->month_seconds[m] > 0)
            ui_round_rect(x, base - (h < 4.0f ? 4.0f : h), 17.0f, h < 4.0f ? 4.0f : h, 4.0f,
                          m == d->best_month ? COL_PRIMARY : COL_PRIMARY_LIGHT);
        char number[4];
        snprintf(number, sizeof number, "%d", m);
        ui_text(number, x + 8.5f, base + 2.0f, TEXT_TINY, m == d->best_month ? COL_PRIMARY_INK : COL_TEXT_MUTED,
                UI_ALIGN_CENTER, 0.0f);
    }
    ui_text(T("Hours listened, by month"), 160.0f, 41.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_CENTER, 280.0f);
}

static void bottom_tiles(const App *app)
{
    const YearRecap *d = &app->recap.data;
    const int values[3] = { d->plays, d->songs, d->new_songs };
    const char *const captions[3] = { TN("play", "plays", d->plays), TN("different song", "different songs", d->songs),
                                      TN("song added", "songs added", d->new_songs) };
    for (int i = 0; i < 3; i++) {
        float t = grown(&app->recap, i * 6), y = 38.0f + (float)i * 52.0f;
        char number[16];
        ui_push(0.0f, 14.0f * (1.0f - t), t);
        ui_panel(30.0f, y, 260.0f, 46.0f, 12.0f);
        snprintf(number, sizeof number, "%d", (int)((float)values[i] * t + 0.5f));
        ui_text_vcenter(number, 120.0f, y, 46.0f, 0.8f, COL_PRIMARY_INK, UI_ALIGN_RIGHT, 84.0f);
        ui_text_vcenter(captions[i], 132.0f, y, 46.0f, TEXT_BODY, COL_TEXT, UI_ALIGN_LEFT, 150.0f);
        ui_pop();
    }
}

static void bottom_hello(const App *app)
{
    const YearRecap *d = &app->recap.data;
    const char *text = T("Press A to look back on what you listened to.");
    if (d->plays == 0)
        text = T("Nothing here yet. A song counts as played once it has played half way.");
    ui_panel(20.0f, 40.0f, 280.0f, 94.0f, 12.0f);
    int lines = ui_text_wrapped(text, 160.0f, 50.0f, TEXT_BODY, COL_TEXT, 256.0f, 2, UI_ALIGN_CENTER);
    if (d->month_seconds[0] > 0)
        ui_text_wrapped(T("Months are counted since version 1.2.0: what you heard before is in the totals only."), 160.0f,
                        56.0f + 18.0f * (float)lines, TEXT_TINY, COL_TEXT_MUTED, 256.0f, 3, UI_ALIGN_CENTER);
}

void recap_draw_bottom(const App *app)
{
    const Recap *r = &app->recap;
    char text[96];
    int hit;
    ui_push(0.0f, 0.0f, ease_out(r->anim));
    ui_rect(0.0f, 0.0f, BOTTOM_W, SCREEN_H, COL_BG_BOTTOM);
    ui_ellipse(-60.0f, 150.0f, 440.0f, 140.0f, COL_DECOR_SOFT);
    static const char *const titles[RECAP_PAGES] = { "Your year in music", "Time well spent", "Top songs", "Top artists",
                                                     "Top albums", "Month by month", "That was your year" };
    snprintf(text, sizeof text, "%d \xC2\xB7 %s", r->data.year, T(titles[r->page]));
    ui_text_vcenter(text, 12.0f, 4.0f, 24.0f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 200.0f);
    if (r->pressed == HIT_CLOSE)
        ui_round_rect(CLOSE_RECT.x, CLOSE_RECT.y, CLOSE_RECT.w, CLOSE_RECT.h, 8.0f, COL_PRESSED_ROW);
    float cw = ui_text_width(T("Close"), TEXT_SMALL), bw = ui_key_badge_width("START");
    ui_key_badge("START", 308.0f - cw - bw - 4.0f, 16.0f);
    ui_text_vcenter(T("Close"), 308.0f, 4.0f, 24.0f, TEXT_SMALL, COL_PRIMARY_INK, UI_ALIGN_RIGHT, 0.0f);

    float t = ease_out(r->turn);
    ui_push((1.0f - t) * 36.0f * (float)r->dir, 0.0f, t);
    if (r->generation == app->library.generation) {
        switch (r->page) {
        case RECAP_HELLO:  bottom_hello(app); break;
        case RECAP_TIME:   bottom_tiles(app); break;
        case RECAP_MONTHS: bottom_months(app); break;
        case RECAP_END:
            ui_panel(20.0f, 48.0f, 280.0f, 80.0f, 12.0f);
            ui_text_wrapped(r->saved ? T("It's in your playlists. Enjoy it again!")
                                     : T("Keep the songs you played most as a playlist?"),
                            160.0f, 68.0f, TEXT_BODY, COL_TEXT, 250.0f, 2, UI_ALIGN_CENTER);
            break;
        default:           bottom_top_list(app); break;
        }
    }
    if (action_shown(app, &hit)) {
        if (hit == HIT_YEAR)
            snprintf(text, sizeof text, T("See %d"), r->last_year ? r->data.year + 1 : r->data.year - 1);
        else
            snprintf(text, sizeof text, "%s", T("Save as a playlist"));
        draw_button(app, ACTION_RECT, hit, text, "Y", false);
    }
    ui_pop();

    int shown = 0, here = 0;
    for (int i = 0; i < RECAP_PAGES; i++) {
        if (i == r->page)
            here = shown;
        shown += page_shown(r, i);
    }
    for (int i = 0; i < shown; i++)
        ui_circle(160.0f + 9.0f * ((float)i - (float)(shown - 1) * 0.5f), 217.0f, i == here ? 3.5f : 2.5f,
                  i == here ? COL_PRIMARY : (i < here ? COL_PRIMARY_LIGHT : COL_DIVIDER));
    if (page_after(r, -1) >= 0)
        draw_button(app, BACK_RECT, HIT_BACK, T("Back"), "B", false);
    draw_button(app, NEXT_RECT, HIT_NEXT, page_after(r, 1) >= 0 ? T("Next") : T("Done"), "A", true);
    ui_pop();
}

/* A big line in the middle of the upper screen, with smaller ones above and below it. */
static void hero(const char *above, const char *big, const char *below, float y)
{
    ui_depth(-1.0f);
    ui_text(above, 200.0f, y, TEXT_BODY, COL_TEXT_MUTED, UI_ALIGN_CENTER, 360.0f);
    ui_pop();
    float scale = fit(big, 1.5f, 0.7f, 370.0f);
    ui_depth(-3.5f);
    ui_text_vcenter(big, 200.0f, y + 20.0f, 52.0f, scale, COL_PRIMARY_INK, UI_ALIGN_CENTER, 380.0f);
    ui_pop();
    ui_depth(-1.0f);
    ui_text_wrapped(below, 200.0f, y + 78.0f, TEXT_BODY, COL_TEXT, 350.0f, 2, UI_ALIGN_CENTER);
    ui_pop();
}

static void top_first(const App *app)
{
    static const char *const above[3] = { "Your song of the year", "Your artist of the year", "Your album of the year" };
    int count;
    const RecapTop *top = tops(app, &count);
    const char *detail, *name = top_name(app, top[0].item, &detail);
    char plays[48], time_text[32], line[96];
    float t = grown(&app->recap, 0);
    ui_depth(-1.0f);
    ui_text(T(above[app->recap.page - RECAP_SONGS]), 200.0f, 20.0f, TEXT_BODY, COL_TEXT_MUTED, UI_ALIGN_CENTER, 360.0f);
    ui_pop();
    ui_depth(3.0f);
    ui_sprite(UI_SPRITE_GLOW, 200.0f, 94.0f, 210.0f, 210.0f, 0.0f, ui_with_alpha(COL_PRIMARY_LIGHT, 0xB0), 1.0f);
    ui_pop();
    ui_depth(-4.0f);
    float size = 96.0f * (0.8f + 0.2f * t);
    draw_cover(app, cover_track(app, (RecapPage)app->recap.page, 0), 200.0f - size * 0.5f, 94.0f - size * 0.5f, size);
    ui_pop();
    ui_depth(-2.0f);
    ui_text(name, 200.0f, 148.0f, fit(name, 0.85f, 0.55f, 370.0f), COL_TEXT, UI_ALIGN_CENTER, 380.0f);
    if (detail[0])
        ui_text(detail, 200.0f, 174.0f, TEXT_BODY, COL_TEXT_MUTED, UI_ALIGN_CENTER, 360.0f);
    snprintf(plays, sizeof plays, TN("%d play", "%d plays", top[0].plays), top[0].plays);
    format_time(time_text, sizeof time_text, top[0].seconds);
    snprintf(line, sizeof line, "%s \xC2\xB7 %s", plays, time_text);
    ui_text(line, 200.0f, 200.0f, TEXT_BODY, COL_PRIMARY_INK, UI_ALIGN_CENTER, 360.0f);
    ui_pop();
}

void recap_draw_top(const App *app)
{
    const Recap *r = &app->recap;
    const YearRecap *d = &r->data;
    ui_push(0.0f, 0.0f, ease_out(r->anim));
    ui_rect_vgrad(0.0f, 0.0f, TOP_W, SCREEN_H, COL_BG_TOP_HIGH, COL_BG_TOP_LOW);
    bool moving = app->settings.animations;
    float drift = moving ? sinf((float)app->frame * 0.006f) * 14.0f : 0.0f;
    ui_depth(5.0f);
    ui_ellipse(-80.0f + drift, 176.0f, 560.0f, 150.0f, COL_DECOR_SOFT);
    ui_pop();
    /* Confetti in the accent's colours, at different distances, beside the text. */
    for (int i = 0; i < 22; i++) {
        float layer = (float)(i % 3), t = moving ? (float)(app->frame % 100000u) * (0.35f + 0.18f * layer) : 0.0f;
        float y = fmodf(t + (float)i * 37.0f, SCREEN_H + 24.0f) - 12.0f;
        float x = (float)(i * 71 % 80 + (i % 2 ? 300 : 20)) + sinf(t * 0.03f + (float)i) * 9.0f;
        ui_depth(4.0f - 3.0f * layer);
        ui_sparkle(x, y, 3.0f + layer * 1.6f, ui_with_alpha(i % 2 ? COL_PRIMARY : COL_PRIMARY_LIGHT, 0x70));
        ui_pop();
    }

    float t = ease_out(r->turn);
    char big[48], line[128];
    ui_push((1.0f - t) * 30.0f * (float)r->dir, 0.0f, t);
    if (r->generation == app->library.generation) {
        switch (r->page) {
        case RECAP_HELLO:
            snprintf(big, sizeof big, "%d", d->year);
            hero(T("Your year in music"), big, d->plays ? T("The songs that kept you company.") : "", 66.0f);
            break;
        case RECAP_TIME: {
            format_time(big, sizeof big, (long long)((float)d->seconds * grown(r, 0)));
            int days = (int)(d->seconds / 86400);
            if (days > 0)
                snprintf(line, sizeof line, TN("That's %d whole day of music.", "That's %d whole days of music.", days), days);
            else
                snprintf(line, sizeof line, "%s", T("of music, wherever you were."));
            hero(T("You listened for"), big, line, 60.0f);
            break;
        }
        case RECAP_MONTHS: {
            char time_text[32];
            format_time(time_text, sizeof time_text, d->month_seconds[d->best_month]);
            snprintf(line, sizeof line, T("%s of music in one month."), time_text);
            hero(T("Your busiest month"), month_name(d->best_month), line, 60.0f);
            break;
        }
        case RECAP_END:
            snprintf(big, sizeof big, "%d", d->year);
            hero(T("That was your year"), big, T("Here's to the next songs!"), 60.0f);
            break;
        default:
            top_first(app);
            break;
        }
    }
    ui_pop();
    ui_pop();
}
