#include "panels.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "app.h"
#include "sound.h"
#include "textutil.h"
#include "theme.h"
#include "ui.h"
#include "worker.h"
#include "lang.h"

#define PANEL      ((UiRect){ 6.0f, 5.0f, 308.0f, 230.0f })
#define CLOSE_RECT ((UiRect){ 276.0f, 9.0f, 32.0f, 26.0f })
#define LEFT       18.0f
#define WIDE       284.0f /* from LEFT to the right margin */
#define CONTROL_X  82.0f
#define CONTROL_W  220.0f
#define SLIDER_W   168.0f

#define LIST_TOP   110.0f
#define LIST_ROW   24.0f
#define LIST_VIEW  96.0f

enum { FX_ROW_SPEED, FX_ROW_FILTERS, FX_ROW_FILTERS2, FX_ROW_REVERB, FX_ROW_ECHO, FX_ROW_BUTTONS, FX_ROWS };
enum { EQ_ROW_PRESETS, EQ_ROW_BANDS, EQ_ROW_BUTTONS = EQ_ROW_BANDS + EQ_BANDS, EQ_ROWS };

static const char *const k_filters[6] = { "Blurry", "Karaoke", "Old radio", "Underwater", "8-bit", "Around you" };
static const char *const k_reverbs[REVERB_COUNT] = { "Off", "Room", "Hall", "Church" };
static const char *const k_echoes[ECHO_COUNT] = { "Off", "Short", "Long" };
static const char *const k_eq_names[EQ_COUNT] = { "Off", "Bass", "Vocal", "Small", "My own" };
static const char *const k_tabs[STATS_TAB_COUNT] = { "Songs", "Artists", "Albums" };

/* ---- Controls: where they are ------------------------------------------------------------------ */

static bool has_controls(PanelKind kind)
{
    return kind == PANEL_EFFECTS || kind == PANEL_EQUALIZER;
}

static int row_count(PanelKind kind)
{
    return kind == PANEL_EFFECTS ? FX_ROWS : (kind == PANEL_EQUALIZER ? EQ_ROWS : (kind == PANEL_STATS ? 2 : (kind == PANEL_UPDATE ? 1 : 0)));
}

static int col_count(PanelKind kind, int row)
{
    if (kind == PANEL_STATS)
        return row == 0 ? STATS_TAB_COUNT : 2; /* the tabs, then Your year and Full list */
    if (kind == PANEL_UPDATE)
        return 1;
    if (kind == PANEL_EQUALIZER)
        return row == EQ_ROW_PRESETS ? EQ_COUNT : (row == EQ_ROW_BUTTONS ? 2 : 1);
    switch (row) {
    case FX_ROW_FILTERS:
    case FX_ROW_FILTERS2: return 3;
    case FX_ROW_REVERB:   return REVERB_COUNT;
    case FX_ROW_ECHO:     return ECHO_COUNT;
    case FX_ROW_BUTTONS:  return 2;
    default:              return 1;
    }
}

static bool is_slider(PanelKind kind, int row)
{
    return (kind == PANEL_EFFECTS && row == FX_ROW_SPEED) ||
           (kind == PANEL_EQUALIZER && row >= EQ_ROW_BANDS && row < EQ_ROW_BUTTONS);
}

/* One of several choices, the chosen one filled: Left and Right change it. */
static bool is_choice(PanelKind kind, int row)
{
    return (kind == PANEL_EFFECTS && (row == FX_ROW_REVERB || row == FX_ROW_ECHO)) ||
           (kind == PANEL_EQUALIZER && row == EQ_ROW_PRESETS) || (kind == PANEL_STATS && row == 0);
}

static UiRect across(float x, float w, float y, float h, int col, int count, float gap)
{
    float each = (w - gap * (float)(count - 1)) / (float)count;
    return (UiRect){ x + (float)col * (each + gap), y, each, h };
}

static UiRect control_rect(PanelKind kind, int row, int col)
{
    int cols = col_count(kind, row);
    if (kind == PANEL_STATS)
        return row == 0 ? across(LEFT, WIDE, 80.0f, 25.0f, col, cols, 0.0f)
                        : across(LEFT, WIDE, 208.0f, 23.0f, col, cols, 8.0f);
    if (kind == PANEL_UPDATE)
        return (UiRect){ 80.0f, 192.0f, 160.0f, 32.0f };
    if (kind == PANEL_EQUALIZER) {
        if (row == EQ_ROW_PRESETS)
            return across(LEFT, WIDE, 42.0f, 26.0f, col, cols, 0.0f);
        if (row == EQ_ROW_BUTTONS)
            return across(LEFT, WIDE, 201.0f, 27.0f, col, cols, 8.0f);
        return (UiRect){ CONTROL_X, 73.0f + (float)(row - EQ_ROW_BANDS) * 25.0f, SLIDER_W, 23.0f };
    }
    switch (row) {
    case FX_ROW_SPEED:    return (UiRect){ CONTROL_X, 41.0f, SLIDER_W, 24.0f };
    case FX_ROW_FILTERS:  return across(LEFT, WIDE, 71.0f, 28.0f, col, cols, 6.0f);
    case FX_ROW_FILTERS2: return across(LEFT, WIDE, 104.0f, 28.0f, col, cols, 6.0f);
    case FX_ROW_REVERB:   return across(CONTROL_X, CONTROL_W, 138.0f, 26.0f, col, cols, 0.0f);
    case FX_ROW_ECHO:     return across(CONTROL_X, CONTROL_W, 169.0f, 26.0f, col, cols, 0.0f);
    default:              return across(LEFT, WIDE, 201.0f, 27.0f, col, cols, 8.0f);
    }
}

/* ---- Controls: what they do -------------------------------------------------------------------- */

static bool *filter_flag(Effects *fx, int i)
{
    switch (i) {
    case 0:  return &fx->blurry;
    case 1:  return &fx->karaoke;
    case 2:  return &fx->radio;
    case 3:  return &fx->underwater;
    case 4:  return &fx->bits;
    default: return &fx->around;
    }
}

static int slider_value(const App *app, PanelKind kind, int row, int *lo, int *hi)
{
    if (kind == PANEL_EFFECTS) {
        *lo = SPEED_MIN;
        *hi = SPEED_MAX;
        return app->effects.speed;
    }
    *lo = -EQ_LEVEL_MAX;
    *hi = EQ_LEVEL_MAX;
    return app->settings.eq_levels[row - EQ_ROW_BANDS];
}

/* The speed's normal 100% sits in the middle, though it goes from 50 to 200. */
static float slider_place(PanelKind kind, int value)
{
    if (kind == PANEL_EFFECTS)
        return value <= 100 ? (float)(value - SPEED_MIN) / 100.0f : 0.5f + (float)(value - 100) / 200.0f;
    return (float)(value + EQ_LEVEL_MAX) / (2.0f * EQ_LEVEL_MAX);
}

static int slider_at(PanelKind kind, float place)
{
    place = place < 0.0f ? 0.0f : (place > 1.0f ? 1.0f : place);
    if (kind == PANEL_EFFECTS) {
        float v = place <= 0.5f ? SPEED_MIN + place * 100.0f : 100.0f + (place - 0.5f) * 200.0f;
        return (int)(v / SPEED_STEP + 0.5f) * SPEED_STEP;
    }
    return (int)floorf(place * 2.0f * EQ_LEVEL_MAX + 0.5f) - EQ_LEVEL_MAX;
}

static void set_slider(App *app, int row, int value)
{
    int lo, hi;
    PanelKind kind = app->panel.open;
    int before = slider_value(app, kind, row, &lo, &hi);
    value = value < lo ? lo : (value > hi ? hi : value);
    if (kind == PANEL_EFFECTS) {
        if (value == before)
            return;
        app->effects.speed = value;
        app_effects_changed(app);
    } else {
        if (value == before && app->settings.equalizer == EQ_CUSTOM)
            return;
        app->settings.eq_levels[row - EQ_ROW_BANDS] = (int8_t)value;
        app->settings.equalizer = EQ_CUSTOM; /* moving a band chooses it */
        app_equalizer_changed(app);
    }
}

static int chosen(const App *app, PanelKind kind, int row)
{
    if (kind == PANEL_STATS)
        return app->panel.tab;
    if (kind == PANEL_EQUALIZER)
        return app->settings.equalizer;
    return row == FX_ROW_REVERB ? app->effects.reverb : app->effects.echo;
}

static void show_tab(App *app, StatsTab tab)
{
    app->panel.tab = tab;
    listview_reset(&app->panel.list, app->panel.top_count[tab], 0);
}

static void choose(App *app, int row, int col)
{
    PanelKind kind = app->panel.open;
    if (col < 0 || col >= col_count(kind, row) || col == chosen(app, kind, row))
        return;
    if (kind == PANEL_STATS) {
        show_tab(app, (StatsTab)col);
    } else if (kind == PANEL_EQUALIZER) {
        app->settings.equalizer = col;
        app_equalizer_changed(app);
    } else {
        *(row == FX_ROW_REVERB ? &app->effects.reverb : &app->effects.echo) = col;
        app_effects_changed(app);
    }
}

/* Update's one button, or NULL. */
static const char *update_action(const UpdaterStatus *u)
{
    switch (u->state) {
    case UPDATER_FOUND:     return u->missing || (u->same && u->offer.release) ? "Look again" :
                                   (u->same ? "Install it again" : "Install");
    case UPDATER_NOT_FOUND:
    case UPDATER_FAILED:
    case UPDATER_NO_WIFI:   return "Look again";
    case UPDATER_NO_HTTPS:  return "Look for a computer";
    default:                return NULL;
    }
}

static void press_update(App *app)
{
    const UpdaterStatus *u = &app->panel.update;
    if (!update_action(u))
        return;
    if (u->state == UPDATER_FOUND && !u->missing && !(u->same && u->offer.release))
        updater_install();
    else
        updater_look(u->state == UPDATER_NO_HTTPS ? UPDATER_COMPUTER : u->source);
    updater_status(&app->panel.update);
}

/* A, or a tap. */
static void press(App *app, int row, int col, bool tapped)
{
    Panels *p = &app->panel;
    if (p->open == PANEL_UPDATE) {
        press_update(app);
    } else if (p->open == PANEL_STATS && row == 1) {
        if (col == 1) {
            app_open_most_played(app);
        } else {
            panel_close(app);
            recap_open(app);
        }
    } else if (is_choice(p->open, row)) {
        choose(app, row, tapped ? col : (chosen(app, p->open, row) + 1) % col_count(p->open, row));
    } else if (is_slider(p->open, row)) {
        if (!tapped)
            set_slider(app, row, p->open == PANEL_EFFECTS ? 100 : 0);
    } else if (p->open == PANEL_EFFECTS && row != FX_ROW_BUTTONS) {
        int which = (row - FX_ROW_FILTERS) * 3 + col;
        bool *on = filter_flag(&app->effects, which);
        *on = !*on;
        if (*on && which == 0)
            app->effects.karaoke = false; /* two ways of taking the middle away: one at a time */
        if (*on && which == 1)
            app->effects.blurry = false;
        app_effects_changed(app);
    } else if (col == 1) {
        panel_open(app, p->open == PANEL_EFFECTS ? PANEL_EQUALIZER : PANEL_EFFECTS);
    } else if (p->open == PANEL_EFFECTS) {
        effects_defaults(&app->effects);
        app_effects_changed(app);
    } else {
        memset(app->settings.eq_levels, 0, sizeof app->settings.eq_levels);
        app->settings.equalizer = EQ_CUSTOM;
        app_equalizer_changed(app);
    }
}

/* ---- Opening and closing ------------------------------------------------------------------------ */

static void collect_stats(App *app)
{
    Panels *p = &app->panel;
    const Library *lib = &app->library;
    stats_totals(&app->stats, &p->totals);
    p->library_generation = lib->generation;
    int songs[PANEL_TOP_MAX];
    int n = stats_auto_list(&app->stats, lib, AUTO_MOST_PLAYED, songs, PANEL_TOP_MAX);
    for (int i = 0; i < n; i++) {
        const SongStat *s = stats_find(&app->stats, lib->tracks[songs[i]].path);
        p->top[STATS_TAB_SONGS][i] = (StatsTop){ songs[i], s ? s->plays : 0, s ? s->listened : 0 };
    }
    p->top_count[STATS_TAB_SONGS] = n;
    p->top_count[STATS_TAB_ARTISTS] = stats_top_groups(&app->stats, lib->artists, lib->artist_count, lib->tracks,
                                                       p->top[STATS_TAB_ARTISTS], PANEL_TOP_MAX);
    p->top_count[STATS_TAB_ALBUMS] = stats_top_groups(&app->stats, lib->albums, lib->album_count, lib->tracks,
                                                      p->top[STATS_TAB_ALBUMS], PANEL_TOP_MAX);
}

void panel_open(App *app, PanelKind kind)
{
    Panels *p = &app->panel;
    p->open = p->shown = kind;
    p->row = kind == PANEL_EQUALIZER ? EQ_ROW_PRESETS : 0;
    p->col = 0;
    p->touching = p->in_list = p->on_close = false;
    p->touch_row = -1;
    app_cancel_touch(app);
    audio_set_quick(has_controls(kind)); /* changes are heard sooner */
    if (kind == PANEL_UPDATE) {
        app->update_quiet = false; /* the window tells the rest */
        updater_look(UPDATER_GITHUB);
        updater_status(&p->update);
    }
    if (kind == PANEL_STATS) {
        app_count_listening(app);
        collect_stats(app);
        listview_init(&p->list, LIST_ROW, LIST_VIEW);
        p->list.animate = app->settings.animations;
        show_tab(app, STATS_TAB_SONGS);
    }
}

void panel_open_details(App *app, const char *path)
{
    Panels *p = &app->panel;
    app_count_listening(app);
    text_copy(p->path, sizeof p->path, path);
    p->facts_wanted = true;
    p->facts_ready = false;
    panel_open(app, PANEL_DETAILS);
}

void panel_close(App *app)
{
    if (app->panel.open == PANEL_UPDATE) {
        if (app->panel.update.state == UPDATER_DONE)
            return; /* the app is closing */
        updater_stop();
    }
    app->panel.open = PANEL_NONE;
    audio_set_quick(false);
    app_cancel_touch(app);
}

/* Opens the song's file only to ask what it is: the sound isn't decoded. */
static void facts_job(void *arg)
{
    FileFacts *f = arg;
    struct stat st;
    f->size = stat(f->path, &st) == 0 ? (long long)st.st_size : -1;
    DecoderError error;
    Decoder *d = decoder_open(f->path, f->format, &error);
    f->ok = d != NULL;
    if (d) {
        f->info = decoder_info(d);
        decoder_close(d);
    }
}

void panel_update(App *app)
{
    Panels *p = &app->panel;
    if (p->open == PANEL_UPDATE) {
        updater_status(&p->update);
        if (p->update.state == UPDATER_DONE && ++p->restart_frames > 60) { /* long enough to be read */
            p->restart = true;
            app->quit = true;
        }
    }
    if (p->facts_busy && !files_busy()) {
        p->facts_busy = false;
        p->facts_ready = strcmp(p->facts.path, p->path) == 0;
        app->dirty = true;
    }
    if (p->open == PANEL_DETAILS && p->facts_wanted && !p->facts_busy && !files_busy()) {
        int track = library_find(&app->library, p->path);
        text_copy(p->facts.path, sizeof p->facts.path, p->path);
        p->facts.format = track >= 0 ? app->library.tracks[track].format : format_from_filename(p->path);
        p->facts_busy = files_start(facts_job, &p->facts);
        p->facts_wanted = !p->facts_busy;
    }
    if (p->open == PANEL_STATS && p->library_generation != app->library.generation) {
        collect_stats(app); /* the songs were listed again: their numbers changed */
        listview_set_count(&p->list, p->top_count[p->tab]);
    }
}

void panel_animate(App *app)
{
    Panels *p = &app->panel;
    float to = p->open != PANEL_NONE ? 1.0f : 0.0f;
    if (!app->settings.animations || fabsf(to - p->anim) < 0.01f)
        p->anim = to;
    else
        p->anim += (to - p->anim) * 0.3f;
    if (p->open == PANEL_STATS)
        listview_update(&p->list);
}

/* ---- Buttons and touch -------------------------------------------------------------------------- */

void panel_keys(App *app, const AppInput *in)
{
    Panels *p = &app->panel;
    if (p->open == PANEL_STATS && (in->down & KEY_SELECT)) {
        press(app, 1, 0, true);
        return;
    }
    if (in->down & (KEY_B | KEY_START | KEY_SELECT)) {
        panel_close(app);
        return;
    }
    if (in->down & KEY_X)
        app_toggle_play(app);
    if (in->down & KEY_L)
        app_skip(app, -1);
    if (in->down & KEY_R)
        app_skip(app, 1);

    int up = app_repeat_key(in, KEY_UP, &p->hold_up);
    int down = app_repeat_key(in, KEY_DOWN, &p->hold_down);
    int left = app_repeat_key(in, KEY_LEFT, &p->hold_left);
    int right = app_repeat_key(in, KEY_RIGHT, &p->hold_right);
    int dy = (down ? 1 : 0) - (up ? 1 : 0), dx = (right ? 1 : 0) - (left ? 1 : 0);

    if (p->open == PANEL_DETAILS) {
        if (in->down & KEY_A)
            panel_close(app);
        return;
    }
    if (p->open == PANEL_UPDATE) {
        if (in->down & KEY_A) {
            press_update(app);
        } else if ((in->down & KEY_Y) && p->update.state != UPDATER_GETTING && p->update.state != UPDATER_DONE) {
            updater_look(p->update.source == UPDATER_GITHUB ? UPDATER_COMPUTER : UPDATER_GITHUB); /* for development */
            updater_status(&p->update);
        }
        return;
    }
    if (p->open == PANEL_STATS) {
        if (dy && !p->in_list)
            listview_move(&p->list, dy, up == 1 || down == 1);
        if ((left == 1 || right == 1) && dx)
            show_tab(app, (StatsTab)((p->tab + dx + STATS_TAB_COUNT) % STATS_TAB_COUNT));
        if ((in->down & KEY_A) && p->list.selected >= 0 && p->list.selected < p->top_count[p->tab])
            app_play_top(app, p->tab, p->top[p->tab][p->list.selected].group);
        if (in->down & KEY_Y)
            app_open_most_played(app);
        return;
    }
    if (dy && p->touch_row < 0) {
        int rows = row_count(p->open), row = p->row + dy;
        if ((row < 0 || row >= rows) && (up == 1 || down == 1))
            row = row < 0 ? rows - 1 : 0;
        if (row >= 0 && row < rows) {
            /* Keep roughly the same place across. */
            int from = col_count(p->open, p->row), to = col_count(p->open, row);
            p->col = to <= 1 ? 0 : (from <= 1 ? 0 : p->col * to / from);
            p->row = row;
        }
    } else if (dx && p->touch_row < 0) {
        int lo, hi;
        if (is_slider(p->open, p->row))
            set_slider(app, p->row, slider_value(app, p->open, p->row, &lo, &hi) +
                                        dx * (p->open == PANEL_EFFECTS ? SPEED_STEP : 1));
        else if (is_choice(p->open, p->row))
            choose(app, p->row, chosen(app, p->open, p->row) + dx);
        else if (p->col + dx >= 0 && p->col + dx < col_count(p->open, p->row))
            p->col += dx;
    }
    if (in->down & KEY_A)
        press(app, p->row, p->col, false);
}

static bool control_at(PanelKind kind, float x, float y, int *row, int *col)
{
    for (int r = 0; r < row_count(kind); r++) {
        for (int c = 0; c < col_count(kind, r); c++) {
            UiRect rect = control_rect(kind, r, c);
            if (is_slider(kind, r)) { /* easy to catch near its ends */
                rect.x -= 10.0f;
                rect.w += 20.0f;
            }
            if (ui_rect_contains(rect, x, y)) {
                *row = r;
                *col = c;
                return true;
            }
        }
    }
    return false;
}

static void slide_to(App *app, int row, float x)
{
    UiRect r = control_rect(app->panel.open, row, 0);
    set_slider(app, row, slider_at(app->panel.open, (x - r.x) / r.w));
}

void panel_touch(App *app, bool touching, bool started, bool ended, float x, float y)
{
    Panels *p = &app->panel;
    if (started) {
        p->touching = true;
        p->touch_row = -1;
        p->on_close = p->in_list = false;
        p->touch_over = true;
        if (!ui_rect_contains(PANEL, x, y)) {
            panel_close(app);
        } else if (ui_rect_contains(CLOSE_RECT, x, y)) {
            p->on_close = true;
        } else if (control_at(p->open, x, y, &p->touch_row, &p->touch_col)) {
            if (has_controls(p->open)) {
                p->row = p->touch_row;
                p->col = p->touch_col;
            }
            if (is_slider(p->open, p->touch_row))
                slide_to(app, p->touch_row, x);
        } else if (p->open == PANEL_STATS && y >= LIST_TOP && y < LIST_TOP + LIST_VIEW) {
            p->in_list = true;
            listview_touch_down(&p->list, y - LIST_TOP);
        }
        return;
    }
    if (!p->touching)
        return; /* it began before the window opened */
    if (touching) {
        if (p->on_close)
            p->touch_over = ui_rect_contains(CLOSE_RECT, x, y);
        else if (p->in_list)
            listview_touch_move(&p->list, y - LIST_TOP);
        else if (p->touch_row >= 0 && is_slider(p->open, p->touch_row))
            slide_to(app, p->touch_row, x);
        else if (p->touch_row >= 0)
            p->touch_over = ui_rect_contains(control_rect(p->open, p->touch_row, p->touch_col), x, y);
        return;
    }
    if (ended) {
        int row = p->touch_row;
        p->touching = false;
        p->touch_row = -1;
        if (p->on_close) {
            p->on_close = false;
            if (p->touch_over)
                panel_close(app);
        } else if (p->in_list) {
            p->in_list = false;
            int tapped = listview_touch_up(&p->list);
            if (tapped >= 0 && tapped < p->top_count[p->tab])
                app_play_top(app, p->tab, p->top[p->tab][tapped].group);
        } else if (row >= 0 && p->touch_over) {
            press(app, row, p->touch_col, true);
        }
    }
}

/* ---- Drawing ------------------------------------------------------------------------------------- */

static void draw_focus(UiRect r)
{
    float radius = r.h * 0.32f;
    ui_round_rect(r.x - 3.0f, r.y - 3.0f, r.w + 6.0f, r.h + 6.0f, radius + 3.0f, COL_FOCUS);
    ui_round_rect(r.x - 1.0f, r.y - 1.0f, r.w + 2.0f, r.h + 2.0f, radius + 1.0f, COL_PANEL_BOTTOM);
}

static void draw_choices(const App *app, PanelKind kind, int row, const char *const *labels)
{
    int n = col_count(kind, row), on = chosen(app, kind, row);
    UiRect a = control_rect(kind, row, 0), b = control_rect(kind, row, n - 1);
    float w = b.x + b.w - a.x;
    if (has_controls(kind) && app->panel.row == row)
        draw_focus((UiRect){ a.x, a.y, w, a.h });
    ui_round_rect(a.x, a.y, w, a.h, a.h * 0.5f, COL_PANEL_EDGE);
    ui_round_rect(a.x + 1.0f, a.y + 1.0f, w - 2.0f, a.h - 2.0f, a.h * 0.5f - 1.0f, COL_LIST_BG);
    for (int i = 0; i < n; i++) {
        UiRect s = control_rect(kind, row, i);
        if (i == on) {
            ui_round_rect_vgrad(s.x + 2.0f, s.y + 2.0f, s.w - 4.0f, s.h - 4.0f, (s.h - 4.0f) * 0.5f,
                                COL_PRIMARY_LIGHT, COL_PRIMARY);
            ui_gloss(s.x + 2.0f, s.y + 2.0f, s.w - 4.0f, s.h - 4.0f, (s.h - 4.0f) * 0.5f);
        }
        float scale = ui_text_width(labels[i], TEXT_SMALL) > s.w - 6.0f ? TEXT_TINY : TEXT_SMALL;
        ui_text_vcenter(labels[i], s.x + s.w * 0.5f, s.y, s.h, scale, i == on ? COL_TEXT_ON_PRIMARY : COL_TEXT_MUTED,
                        UI_ALIGN_CENTER, s.w - 4.0f);
    }
}

static void draw_slider(const App *app, PanelKind kind, int row, const char *label, const char *value)
{
    UiRect r = control_rect(kind, row, 0);
    int lo, hi;
    float place = slider_place(kind, slider_value(app, kind, row, &lo, &hi));
    bool active = kind == PANEL_EFFECTS || app->settings.equalizer == EQ_CUSTOM;
    float cy = r.y + r.h * 0.5f, middle = r.x + r.w * 0.5f, x = r.x + r.w * place;
    if (app->panel.row == row)
        draw_focus((UiRect){ r.x - 9.0f, r.y, r.w + 18.0f, r.h });
    ui_text_vcenter(label, LEFT + 2.0f, r.y, r.h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, CONTROL_X - LEFT - 14.0f);
    ui_round_rect(r.x, cy - 3.0f, r.w, 6.0f, 3.0f, COL_PANEL_EDGE);
    ui_rect(middle - 1.0f, cy - 6.0f, 2.0f, 12.0f, COL_PANEL_EDGE);
    float from = place < 0.5f ? x : middle, to = place < 0.5f ? middle : x;
    if (active && to - from > 1.0f)
        ui_rect(from, cy - 3.0f, to - from, 6.0f, COL_PRIMARY);
    ui_circle(x, cy + 1.5f, 8.0f, COL_SHADOW);
    ui_circle(x, cy, 8.0f, COL_PANEL_EDGE);
    ui_circle(x, cy, 6.5f, COL_PANEL_TOP);
    ui_circle(x, cy, 3.4f, active ? COL_PRIMARY : COL_DISABLED_ICON);
    ui_text_vcenter(value, LEFT + WIDE, r.y, r.h, TEXT_SMALL, active ? COL_TEXT : COL_TEXT_MUTED, UI_ALIGN_RIGHT, 0.0f);
}

static void draw_button(const App *app, PanelKind kind, int row, int col, const char *label, bool on)
{
    const Panels *p = &app->panel;
    UiRect r = control_rect(kind, row, col);
    if (p->row == row && p->col == col)
        draw_focus(r);
    bool pressed = p->touch_row == row && p->touch_col == col && p->touch_over;
    float dy = ui_button(r, on ? UI_BUTTON_PRIMARY : UI_BUTTON_SECONDARY, pressed, true);
    uint32_t ink = on ? COL_TEXT_ON_PRIMARY : COL_TEXT;
    float w = ui_text_width(label, TEXT_SMALL);
    if (on) { /* a check mark, not just the colour */
        ui_icon_check(r.x + (r.w - w) * 0.5f - 6.0f, r.y + r.h * 0.5f + dy, 8.0f, ink);
        ui_text_vcenter(label, r.x + r.w * 0.5f + 6.0f, r.y + dy, r.h, TEXT_SMALL, ink, UI_ALIGN_CENTER, r.w - 18.0f);
    } else {
        ui_text_vcenter(label, r.x + r.w * 0.5f, r.y + dy, r.h, TEXT_SMALL, ink, UI_ALIGN_CENTER, r.w - 6.0f);
    }
}

static void draw_effects(const App *app)
{
    char value[16];
    snprintf(value, sizeof value, "%d%%", app->effects.speed);
    draw_slider(app, PANEL_EFFECTS, FX_ROW_SPEED, "Speed", value);
    Effects fx = app->effects;
    for (int i = 0; i < 6; i++)
        draw_button(app, PANEL_EFFECTS, FX_ROW_FILTERS + i / 3, i % 3, k_filters[i], *filter_flag(&fx, i));
    UiRect r = control_rect(PANEL_EFFECTS, FX_ROW_REVERB, 0);
    ui_text_vcenter("Reverb", LEFT + 2.0f, r.y, r.h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
    draw_choices(app, PANEL_EFFECTS, FX_ROW_REVERB, k_reverbs);
    r = control_rect(PANEL_EFFECTS, FX_ROW_ECHO, 0);
    ui_text_vcenter("Echo", LEFT + 2.0f, r.y, r.h, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, 0.0f);
    draw_choices(app, PANEL_EFFECTS, FX_ROW_ECHO, k_echoes);
    draw_button(app, PANEL_EFFECTS, FX_ROW_BUTTONS, 0, "All off", false);
    draw_button(app, PANEL_EFFECTS, FX_ROW_BUTTONS, 1, "Equalizer...", false);
}

static void draw_equalizer(const App *app)
{
    draw_choices(app, PANEL_EQUALIZER, EQ_ROW_PRESETS, k_eq_names);
    for (int i = 0; i < EQ_BANDS; i++) {
        char value[16];
        snprintf(value, sizeof value, "%+d dB", app->settings.eq_levels[i]);
        draw_slider(app, PANEL_EQUALIZER, EQ_ROW_BANDS + i, k_eq_band_names[i],
                    app->settings.eq_levels[i] ? value : "0 dB");
    }
    draw_button(app, PANEL_EQUALIZER, EQ_ROW_BUTTONS, 0, "All bands to 0", false);
    draw_button(app, PANEL_EQUALIZER, EQ_ROW_BUTTONS, 1, "Effects...", false);
}

static void format_listened(char *out, size_t size, long long seconds)
{
    if (seconds < 60)
        snprintf(out, size, "%d s", (int)seconds);
    else if (seconds < 3600)
        snprintf(out, size, T("%d min"), (int)(seconds / 60));
    else
        snprintf(out, size, T("%d h %d min"), (int)(seconds / 3600), (int)(seconds / 60 % 60));
}

static void format_date(char *out, size_t size, long long when)
{
    static const char *const months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    time_t t = (time_t)when;
    struct tm *tm = when > 0 ? localtime(&t) : NULL;
    if (tm && lang_current() == LANG_JAPANESE)
        snprintf(out, size, "%d年%d月%d日", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
    else if (tm && tm->tm_mon >= 0 && tm->tm_mon < 12)
        snprintf(out, size, "%d %s %d", tm->tm_mday, T(months[tm->tm_mon]), tm->tm_year + 1900);
    else
        snprintf(out, size, T("Unknown"));
}

static void draw_stats(const App *app)
{
    const Panels *p = &app->panel;
    const Library *lib = &app->library;
    char values[3][32];
    format_listened(values[0], sizeof values[0], p->totals.listened);
    snprintf(values[1], sizeof values[1], "%d", p->totals.plays);
    snprintf(values[2], sizeof values[2], "%d", p->totals.songs);
    char since[96];
    snprintf(since, sizeof since, "%s", T("Listening time"));
    if (app->stats.since > 0) {
        char date[48];
        format_date(date, sizeof date, app->stats.since);
        snprintf(since, sizeof since, T("Since %s"), date);
    }
    const char *captions[3] = { since, p->totals.plays == 1 ? "Play" : "Plays",
                                p->totals.songs == 1 ? "Different song" : "Different songs" };
    for (int i = 0; i < 3; i++) {
        /* The first is wider: its caption has a whole date. */
        const float first = 116.0f, other = (WIDE - first - 12.0f) * 0.5f;
        UiRect r = { i == 0 ? LEFT : LEFT + first + 6.0f + (float)(i - 1) * (other + 6.0f), 38.0f,
                     i == 0 ? first : other, 36.0f };
        ui_round_rect(r.x, r.y, r.w, r.h, 8.0f, COL_LIST_BG);
        ui_text_vcenter(values[i], r.x + r.w * 0.5f, r.y + 2.0f, 19.0f, TEXT_BODY, COL_PRIMARY_INK, UI_ALIGN_CENTER,
                        r.w - 6.0f);
        float width = ui_text_width(captions[i], TEXT_TINY), room = r.w - 4.0f;
        ui_text_vcenter(captions[i], r.x + r.w * 0.5f, r.y + 20.0f, 13.0f,
                        width > room ? TEXT_TINY * fmaxf(room / width, 0.8f) : TEXT_TINY, COL_TEXT_MUTED,
                        UI_ALIGN_CENTER, room);
    }
    draw_choices(app, PANEL_STATS, 0, k_tabs);
    /* The playlist as a list, where each song has its options and several can be chosen. */
    draw_button(app, PANEL_STATS, 1, 0, "Your year (SELECT)", false);
    draw_button(app, PANEL_STATS, 1, 1, "Full list (Y)", false);

    int count = p->top_count[p->tab];
    if (count == 0) {
        ui_text_wrapped("Nothing here yet. A song counts as played once it has played half way.", BOTTOM_W * 0.5f,
                        138.0f, TEXT_SMALL, COL_TEXT_MUTED, 240.0f, 3, UI_ALIGN_CENTER);
        return;
    }
    if (p->library_generation != lib->generation)
        return; /* about to be collected again */
    int most = p->top[p->tab][0].plays;
    for (int i = 0; i < count; i++) {
        float y = LIST_TOP + (float)i * LIST_ROW - p->list.scroll;
        /* Rows fade out at the edges: nothing is clipped. */
        float fade = fminf((y - LIST_TOP) / (LIST_ROW * 0.6f) + 1.0f,
                           (LIST_TOP + LIST_VIEW - y - LIST_ROW) / (LIST_ROW * 0.6f) + 1.0f);
        if (fade <= 0.02f)
            continue;
        const StatsTop *t = &p->top[p->tab][i];
        const char *name, *detail;
        if (p->tab == STATS_TAB_SONGS) {
            name = lib->tracks[t->group].title;
            detail = lib->tracks[t->group].artist;
        } else {
            const LibraryGroup *g = p->tab == STATS_TAB_ARTISTS ? &lib->artists[t->group] : &lib->albums[t->group];
            name = g->name;
            detail = p->tab == STATS_TAB_ALBUMS && g->detail ? g->detail : "";
        }
        ui_push(0.0f, 0.0f, fade > 1.0f ? 1.0f : fade);
        bool selected = i == p->list.selected;
        if (selected || i == p->list.pressed_row)
            ui_round_rect(LEFT, y + 1.0f, WIDE - 8.0f, LIST_ROW - 2.0f, 6.0f,
                          i == p->list.pressed_row ? COL_PRESSED_ROW : COL_FOCUS_SOFT);
        char rank[12], plays[16];
        snprintf(rank, sizeof rank, "%d", i + 1);
        snprintf(plays, sizeof plays, "%d", t->plays);
        ui_text_vcenter(rank, LEFT + 20.0f, y, LIST_ROW, TEXT_SMALL, COL_PRIMARY_INK, UI_ALIGN_RIGHT, 0.0f);
        float name_w = ui_text_width(name, TEXT_SMALL), room = 172.0f;
        if (name_w > room)
            name_w = room;
        ui_text_vcenter(name, LEFT + 28.0f, y, LIST_ROW, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, room);
        if (detail[0] && room - name_w > 34.0f)
            ui_text_vcenter(detail, LEFT + 34.0f + name_w, y + 1.0f, LIST_ROW, TEXT_TINY, COL_TEXT_MUTED,
                            UI_ALIGN_LEFT, room - name_w - 6.0f);
        /* How it compares with the first, as a bar, and the number. */
        float bar = 44.0f * (float)t->plays / (float)(most > 0 ? most : 1);
        ui_round_rect(LEFT + 204.0f, y + LIST_ROW * 0.5f - 3.0f, 44.0f, 6.0f, 3.0f, COL_PANEL_EDGE);
        ui_round_rect(LEFT + 204.0f, y + LIST_ROW * 0.5f - 3.0f, bar < 6.0f ? 6.0f : bar, 6.0f, 3.0f, COL_PRIMARY);
        ui_text_vcenter(plays, LEFT + WIDE - 12.0f, y, LIST_ROW, TEXT_SMALL, COL_TEXT, UI_ALIGN_RIGHT, 0.0f);
        ui_pop();
    }
    float most_scroll = listview_max_scroll(&p->list);
    if (most_scroll > 0.0f) {
        float h = LIST_VIEW * LIST_VIEW / ((float)count * LIST_ROW);
        h = h < 12.0f ? 12.0f : h;
        ui_round_rect(LEFT + WIDE - 4.0f, LIST_TOP, 4.0f, LIST_VIEW, 2.0f, COL_SCROLL_TRACK);
        ui_round_rect(LEFT + WIDE - 4.0f, LIST_TOP + (LIST_VIEW - h) * fminf(1.0f, p->list.scroll / most_scroll), 4.0f, h,
                      2.0f, COL_PRIMARY);
    }
}

static void draw_fact(int *row, const char *label, const char *value)
{
    float y = 44.0f + (float)*row * 18.5f;
    if (*row % 2 == 0)
        ui_round_rect(LEFT - 4.0f, y, WIDE + 8.0f, 18.5f, 5.0f, COL_LIST_BG);
    ui_text_vcenter(label, LEFT + 2.0f, y, 18.5f, TEXT_SMALL, COL_TEXT_MUTED, UI_ALIGN_LEFT, 0.0f);
    ui_text_vcenter(value, LEFT + 78.0f, y, 18.5f, TEXT_SMALL, COL_TEXT, UI_ALIGN_LEFT, WIDE - 80.0f);
    (*row)++;
}

static void draw_details(const App *app)
{
    const Panels *p = &app->panel;
    int track = library_find(&app->library, p->path);
    if (track < 0) {
        ui_text_wrapped("This song isn't in the Music folder any more.", BOTTOM_W * 0.5f, 100.0f, TEXT_SMALL,
                        COL_TEXT_MUTED, 240.0f, 3, UI_ALIGN_CENTER);
        return;
    }
    const LibraryTrack *t = &app->library.tracks[track];
    const FileFacts *f = &p->facts;
    const char *waiting = p->facts_ready ? "Unknown" : "...";
    char value[256], extra[48];
    int row = 0;
    draw_fact(&row, "Artist", t->artist[0] ? t->artist : "Unknown Artist");
    text_copy(value, sizeof value - 24, T(t->album[0] ? t->album : "Unknown"));
    if (t->track > 0)
        snprintf(value + strlen(value), 24, T(" (track %d)"), t->track);
    draw_fact(&row, "Album", value);

    bool known = p->facts_ready && f->ok && f->info.sample_rate > 0;
    double seconds = known ? (double)f->info.total_frames / (double)f->info.sample_rate : 0.0;
    if (seconds >= 1.0) {
        int s = (int)(seconds + 0.5);
        if (s >= 3600)
            snprintf(value, sizeof value, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
        else
            snprintf(value, sizeof value, "%d:%02d", s / 60, s % 60);
    } else {
        snprintf(value, sizeof value, "%s", waiting);
    }
    draw_fact(&row, "Length", value);

    if (known)
        snprintf(value, sizeof value, "%s, %.1f kHz, %s", format_label(t->format), (double)f->info.sample_rate / 1000.0,
                 f->info.channels == 1 ? "mono" : "stereo");
    else
        snprintf(value, sizeof value, "%s", format_label(t->format));
    draw_fact(&row, "Format", value);

    if (seconds >= 1.0 && f->size > 0)
        snprintf(value, sizeof value, T("About %d kbps"), (int)((double)f->size * 8.0 / seconds / 1000.0 + 0.5));
    else
        snprintf(value, sizeof value, "%s", waiting);
    draw_fact(&row, "Bitrate", value);

    if (p->facts_ready && f->size >= 0)
        snprintf(value, sizeof value, "%.1f MB", (double)f->size / 1048576.0);
    else
        snprintf(value, sizeof value, "%s", waiting);
    draw_fact(&row, "Size", value);

    const SongStat *s = stats_find(&app->stats, t->path);
    if (s && s->plays > 0) {
        format_date(extra, sizeof extra, s->last_played);
        snprintf(value, sizeof value, TN("%d time, last on %s", "%d times, last on %s", s->plays), s->plays, extra);
    } else {
        snprintf(value, sizeof value, T("Not yet"));
    }
    draw_fact(&row, "Played", value);
    if (s && s->listened > 0)
        format_listened(value, sizeof value, s->listened);
    else
        snprintf(value, sizeof value, T("Nothing yet"));
    draw_fact(&row, "Listened", value);
    format_date(value, sizeof value, t->added);
    draw_fact(&row, "Added", value);
    const char *file = strrchr(t->path, '/');
    draw_fact(&row, "File", file ? file + 1 : t->path);
}

static void draw_update(const App *app)
{
    const UpdaterStatus *u = &app->panel.update;
    const float cx = BOTTOM_W * 0.5f;
    const bool github = u->source == UPDATER_GITHUB;
    char title[192] = "", body[256] = "";
    switch (u->state) {
    case UPDATER_LOOKING:
        snprintf(title, sizeof title, T(github ? "Looking for a new version..." : "Looking for the computer..."));
        if (!github)
            snprintf(body, sizeof body, T("On the computer, run \"make update\" in the project's folder. Both must be on the "
                     "same Wi-Fi network."));
        break;
    case UPDATER_NOT_FOUND:
        snprintf(title, sizeof title, T(github ? "No new version found" : "No computer found"));
        snprintf(body, sizeof body, "%s", T(github ? u->error :
                 "Is \"make update\" running, and on the same Wi-Fi network? If the computer asks, allow Python to accept "
                 "connections."));
        break;
    case UPDATER_NO_WIFI:
        snprintf(title, sizeof title, T("No Wi-Fi"));
        snprintf(body, sizeof body, T("Connect the 3DS to a network in the System Settings, then look again."));
        break;
    case UPDATER_NO_HTTPS:
        snprintf(title, sizeof title, T("Can't reach GitHub"));
        snprintf(body, sizeof body, T("This copy of Aqua Wave was built without HTTPS, so it only updates from a computer."));
        break;
    case UPDATER_FOUND:
        if (github && u->same) {
            snprintf(title, sizeof title, T("You have the newest version"));
            snprintf(body, sizeof body, T("The newest on GitHub is %s."), u->offer.version);
        } else if (u->missing) {
            snprintf(title, sizeof title, T("Nothing for this version"));
            snprintf(body, sizeof body, T("%s has a new build, but not as a %s file."), T(github ? "GitHub" : u->offer.computer),
                     updater_is_title() ? ".cia" : ".3dsx");
        } else {
            const double mb = (double)u->offer.size[updater_is_title() ? UPDATE_CIA : UPDATE_3DSX] / 1048576.0;
            if (github)
                snprintf(title, sizeof title, T("Version %s is ready"), u->offer.version);
            else
                snprintf(title, sizeof title, T(u->same ? "You have the newest build" : "A new build is ready"));
            if (github)
                snprintf(body, sizeof body, T("%.1f MB to download. Your songs, playlists and settings stay as they are. "
                         "Aqua Wave starts again by itself afterwards."), mb);
            else
                snprintf(body, sizeof body, T("From %s, made on %s (%.1f MB).%s"), u->offer.computer, u->offer.build, mb,
                         T(u->same ? "" : " Aqua Wave starts again by itself afterwards."));
        }
        break;
    case UPDATER_GETTING:
        snprintf(title, sizeof title, T("Installing... %d%%"), (int)(u->progress * 100.0f));
        snprintf(body, sizeof body, T("Keep the 3DS on. B stops it, and nothing changes."));
        break;
    case UPDATER_DONE:
        snprintf(title, sizeof title, T("Installed!"));
        snprintf(body, sizeof body, T("Starting again... If the Homebrew Launcher opens instead, start Aqua Wave from there."));
        break;
    case UPDATER_FAILED:
        snprintf(title, sizeof title, T("That didn't work"));
        snprintf(body, sizeof body, T("%s Nothing was changed."), T(u->error));
        break;
    default:
        break;
    }
    if (u->state == UPDATER_LOOKING)
        ui_spinner(cx, 60.0f, 10.0f, COL_ICON, app->frame);
    else if (u->state == UPDATER_NOT_FOUND || u->state == UPDATER_FAILED || u->state == UPDATER_NO_WIFI ||
             u->state == UPDATER_NO_HTTPS)
        ui_icon_warning(cx, 60.0f, 20.0f);
    else if (u->state == UPDATER_DONE || (u->state == UPDATER_FOUND && u->same))
        ui_icon_check(cx, 60.0f, 20.0f, COL_ICON);
    else
        ui_icon_arrow(cx, 60.0f, 20.0f, false, COL_ICON);
    ui_text(title, cx, 80.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_CENTER, WIDE);
    if (u->state == UPDATER_GETTING) {
        const float w = 220.0f, x = cx - w * 0.5f;
        ui_round_rect(x, 106.0f, w, 10.0f, 5.0f, COL_PANEL_EDGE);
        ui_round_rect_vgrad(x, 106.0f, 10.0f + (w - 10.0f) * u->progress, 10.0f, 5.0f, COL_PRIMARY_LIGHT, COL_PRIMARY);
    }
    ui_text_wrapped(body, cx, u->state == UPDATER_GETTING ? 126.0f : 104.0f, TEXT_SMALL, COL_TEXT_MUTED, 270.0f, 4,
                    UI_ALIGN_CENTER);
    char mine[128];
    snprintf(mine, sizeof mine, T("This is version %s, made on %s"), app_version, app_build_id);
    ui_text(mine, cx, 172.0f, TEXT_TINY, COL_TEXT_MUTED, UI_ALIGN_CENTER, WIDE);
    const char *action = update_action(u);
    if (action)
        draw_button(app, PANEL_UPDATE, 0, 0, action, false);
}

void panel_draw(const App *app)
{
    const Panels *p = &app->panel;
    if (p->anim <= 0.001f || p->shown == PANEL_NONE)
        return;
    float e = 1.0f - (1.0f - p->anim) * (1.0f - p->anim);
    const UiRect panel = PANEL;

    ui_push(0.0f, 0.0f, e);
    ui_rect(0.0f, 0.0f, BOTTOM_W, SCREEN_H, COL_SCRIM);
    ui_pop();

    ui_push(0.0f, 16.0f * (1.0f - e), e);
    ui_panel(panel.x, panel.y, panel.w, panel.h, 14.0f);
    const char *title = p->shown == PANEL_EFFECTS ? "Effects"
                      : p->shown == PANEL_EQUALIZER ? "Equalizer"
                      : p->shown == PANEL_UPDATE ? "Update"
                      : p->shown == PANEL_STATS ? "Most played" : "Song details";
    if (p->shown == PANEL_DETAILS) {
        int track = library_find(&app->library, p->path);
        if (track >= 0)
            title = app->library.tracks[track].title;
    }
    ui_text(title, LEFT, 12.0f, TEXT_HEADING, COL_TEXT, UI_ALIGN_LEFT, 250.0f);
    UiRect c = CLOSE_RECT;
    float dy = ui_button(c, UI_BUTTON_SECONDARY, p->on_close && p->touch_over, true);
    float cx = c.x + c.w * 0.5f, cy = c.y + c.h * 0.5f + dy;
    ui_line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 2.0f, COL_TEXT_MUTED);
    ui_line(cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f, 2.0f, COL_TEXT_MUTED);

    switch (p->shown) {
    case PANEL_EFFECTS:   draw_effects(app); break;
    case PANEL_EQUALIZER: draw_equalizer(app); break;
    case PANEL_STATS:     draw_stats(app); break;
    case PANEL_DETAILS:   draw_details(app); break;
    case PANEL_UPDATE:    draw_update(app); break;
    default:              break;
    }
    ui_pop();
}

unsigned panel_signature(const App *app)
{
    const Panels *p = &app->panel;
    const int values[] = {
        p->open, p->row, p->col, p->touch_row, p->touch_col, p->touch_over, p->on_close, p->tab, p->list.selected,
        (int)p->list.scroll, p->list.pressed_row, p->facts_ready, app->effects.speed, app->effects.reverb,
        app->effects.echo, app->effects.blurry, app->effects.karaoke, app->effects.radio, app->effects.underwater,
        app->effects.bits, app->effects.around, app->settings.eq_levels[0], app->settings.eq_levels[1],
        app->settings.eq_levels[2], app->settings.eq_levels[3], app->settings.eq_levels[4], (int)p->update.state, (int)(p->update.progress * 100.0f),
    };
    unsigned h = 2166136261u;
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++)
        h = (h ^ (unsigned)values[i]) * 16777619u;
    return h;
}
