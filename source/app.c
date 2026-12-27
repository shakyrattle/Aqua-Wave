#include "app.h"

#ifdef __3DS__
#include "lang_de_txt.h"
#include "lang_es_txt.h"
#include "lang_fr_txt.h"
#include "lang_it_txt.h"
#include "lang_ja_txt.h"
#endif
#include "lang.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "keyboard.h"
#include "lrclib.h"
#include "screens.h"
#include "net.h"
#include "tagwrite.h"
#include "lang.h"
#include "welcome.h"
#include "worker.h"
#include "textutil.h"
#include "theme.h"
#include "visualizers.h"

/* Work done per frame while reading folders, so drawing stays smooth. */
#define FOLDER_ENTRIES_PER_FRAME  24
#define LIBRARY_ENTRIES_PER_STEP  48
#define LIBRARY_TAGS_PER_STEP     3
#define LIBRARY_SCAN_MS           10

/* Held-button repeat, in frames. */
#define REPEAT_DELAY          18
#define REPEAT_INTERVAL       5
#define REPEAT_FAST_AFTER     80
#define REPEAT_FAST_INTERVAL  2

/* Pressing "previous" this far into a song restarts it instead. */
#define RESTART_THRESHOLD_MS  3000

/* With animations off, redraw at least this often (for the clock and progress). */
#define IDLE_REDRAW_FRAMES    15

/* Touch targets on the lower screen. */
static const UiRect k_button_rects[BTN_COUNT] = {
    [BTN_BACK]         = {   4.0f,   3.0f,  60.0f, 24.0f },
    [BTN_SETTINGS]     = { 284.0f,   3.0f,  32.0f, 24.0f },
    [BTN_SEARCH]       = { 248.0f,   3.0f,  32.0f, 24.0f },
    [BTN_NOW]          = {   6.0f, 203.0f,  68.0f, 32.0f },
    [BTN_PREV]         = {  90.0f, 203.0f,  42.0f, 32.0f },
    [BTN_PLAY]         = { 136.0f, 202.0f,  48.0f, 34.0f },
    [BTN_NEXT]         = { 188.0f, 203.0f,  42.0f, 32.0f },
    [BTN_QUEUE]        = { 246.0f, 203.0f,  68.0f, 32.0f },
    [BTN_STATE_ACTION] = {  96.0f, 150.0f, 128.0f, 28.0f },
    [BTN_NP_FAVORITE]  = {   8.0f,  36.0f,  32.0f, 28.0f },
    [BTN_NP_ADD]       = {  44.0f,  36.0f,  52.0f, 28.0f },
    [BTN_LYRICS]       = { 100.0f,  36.0f,  80.0f, 28.0f },
    [BTN_EFFECTS]      = { 184.0f,  36.0f,  62.0f, 28.0f },
    [BTN_SLEEP]        = { 250.0f,  36.0f,  62.0f, 28.0f },
    [BTN_SHUFFLE]      = {  24.0f, 132.0f,  40.0f, 40.0f },
    [BTN_NP_PREV]      = {  74.0f, 128.0f,  48.0f, 48.0f },
    [BTN_NP_PLAY]      = { 132.0f, 124.0f,  56.0f, 56.0f },
    [BTN_NP_NEXT]      = { 198.0f, 128.0f,  48.0f, 48.0f },
    [BTN_REPEAT]       = { 256.0f, 132.0f,  40.0f, 40.0f },
    [BTN_REORDER_CANCEL] = {  6.0f, 203.0f,  92.0f, 32.0f },
    [BTN_REORDER_DONE]   = { 104.0f, 203.0f, 134.0f, 32.0f },
    [BTN_SELECT_CANCEL]  = {  6.0f, 203.0f,  92.0f, 32.0f },
    [BTN_SELECT_ALL]     = { 104.0f, 203.0f,  62.0f, 32.0f },
    [BTN_SELECT_MENU]    = { 172.0f, 203.0f, 142.0f, 32.0f },
    [BTN_TRANSFER_ACTION] = { 100.0f, 160.0f, 120.0f, 28.0f },
    [BTN_SLEEP_MINUS]  = {  32.0f,  74.0f,  48.0f, 40.0f },
    [BTN_SLEEP_PLUS]   = { 240.0f,  74.0f,  48.0f, 40.0f },
    [BTN_SLEEP_PRESET + 0] = {  32.0f, 124.0f, 58.0f, 26.0f },
    [BTN_SLEEP_PRESET + 1] = {  98.0f, 124.0f, 58.0f, 26.0f },
    [BTN_SLEEP_PRESET + 2] = { 164.0f, 124.0f, 58.0f, 26.0f },
    [BTN_SLEEP_PRESET + 3] = { 230.0f, 124.0f, 58.0f, 26.0f },
    [BTN_SLEEP_OFF]    = {  32.0f, 160.0f, 120.0f, 30.0f },
    [BTN_SLEEP_START]  = { 168.0f, 160.0f, 120.0f, 30.0f },
};

const int k_sleep_presets[4] = { 15, 30, 60, 90 };

#define SLEEP_FADE_MS 10000

#define UNDO_FRAMES 360 /* how long Undo is offered: 6 seconds */

static void show_toast(App *app, ToastKind kind, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
static void close_settings(App *app);
static void activate_row(App *app, int index);
static void close_menu(App *app);
static void new_playlist(App *app, bool for_menu_songs);
static void open_row_menu(App *app, int row);
static int  menu_library_song(const App *app);
static void menu_add(App *app, MenuAction action, int arg);
static void find_lyrics(App *app);
static void delete_lyrics(App *app);
static void start_lyrics_batch(App *app);
static bool offline_blocks(App *app);
static float lyrics_manual_limit(const App *app);
static void open_queue(App *app);
static void close_queue(App *app);
static void end_select(App *app);
static int  queue_rows(const App *app);
static void queue_play_row(App *app, int row);
static void queue_remove_row(App *app, int row);
static void queue_menu_songs(App *app, PlayerQueueMode mode);
static void open_now(App *app);
static void toggle_play(App *app);
static void skip(App *app, int direction);
static void play_current(App *app);
static void start_queue_at(App *app, int index);
static void open_settings(App *app);
static void close_visualizer_picker(App *app);
static void send_menu_items(App *app);
static void play_auto(App *app, int k, int start);
static void refresh_auto(App *app);
static int home_cover_tracks(const App *app, int k, int *out);

/* Lyrics online: find them when the song has none, find again or delete when the app downloaded them. */
static bool menu_is_many(const App *app);

static void add_lyrics_actions(App *app)
{
    int track = menu_is_many(app) ? -1 : menu_library_song(app);
    if (track < 0)
        return;
    char path[LIBRARY_PATH_MAX + 8];
    const char *song = app->library.tracks[track].path;
    if (lrclib_downloaded(LYRICS_INDEX_FILE, song, path, sizeof path)) {
        menu_add(app, MENU_ACT_FIND_LYRICS, 1);
        menu_add(app, MENU_ACT_DELETE_LYRICS, 0);
    } else if (!lyrics_file_for(song, NULL, 0)) {
        menu_add(app, MENU_ACT_FIND_LYRICS, 0);
    }
}

static const LibraryGroup *row_group(const App *app, int row, bool *artist);
static int home_auto(const App *app, int card);

/* The menu is for many songs (an artist, an album, an automatic playlist), not one. */
static bool menu_is_many(const App *app)
{
    if (app->menu_from_select)
        return true;
    return !app->menu_from_queue && !app->menu_from_now &&
           (row_group(app, app->menu_row, NULL) != NULL || home_auto(app, app->menu_row) >= 0);
}

/* Songs of the library (one at a time): Add to Favorites, or Remove from Favorites. */
static void add_favorite_action(App *app)
{
    int track = menu_is_many(app) ? -1 : menu_library_song(app);
    if (track >= 0)
        menu_add(app, MENU_ACT_FAVORITE, stats_is_favorite(&app->stats, app->library.tracks[track].path) ? 0 : 1);
    if (track >= 0)
        menu_add(app, MENU_ACT_DETAILS, 0);
}

static bool row_has_menu(const App *app, int row);
static void open_now_picker(App *app);
static void run_menu_row(App *app, int index);
static void cancel_touch(App *app);
static int  repeat_key(const AppInput *in, u32 mask, int *hold);
static void start_reorder(App *app);
static void menu_add(App *app, MenuAction action, int arg);
static void show_menu(App *app, const char *title);
static void sort_playlist(App *app, int index, PlaylistSort by);

static void show_toast(App *app, ToastKind kind, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(app->toast.text, sizeof app->toast.text, T(fmt), args);
    va_end(args);
    app->toast.kind = kind;
    app->toast.frames = app->toast.total = TOAST_FRAMES;
    app->toast.undo = false;
}

/* The message just shown also offers to put back what app->undo holds, and stays a little longer. */
static void offer_undo(App *app)
{
    app->toast.undo = app->undo.kind != UNDO_NONE;
    if (app->toast.undo)
        app->toast.frames = app->toast.total = UNDO_FRAMES;
}

static void drop_undo(App *app)
{
    Undo *u = &app->undo;
    for (int i = 0; u->paths && i < u->count; i++)
        free(u->paths[i]);
    free(u->paths);
    free(u->places);
    if (u->queue)
        player_free_removed(u->queue, u->count);
    memset(u, 0, sizeof *u);
    app->toast.undo = false;
}

/* Copies text, never leaving half of a UTF-8 character at the end. */
static void copy_text(char *dst, size_t size, const char *src)
{
    if (text_copy(dst, size, src))
        return;
    size_t len = strlen(dst);
    while (len > 0 && ((unsigned char)dst[len - 1] & 0xC0) == 0x80)
        len--;
    if (len > 0 && ((unsigned char)dst[len - 1] & 0xC0) == 0xC0)
        len--;
    dst[len] = '\0';
}

bool app_animations(const App *app)
{
    return app->settings.animations;
}

/* ---- Timing (L+R+SELECT) ------------------------------------------------------------------ */

static void perf_note(App *app, PerfKind kind, uint64_t ms)
{
    PerfMoment *m = &app->perf[kind];
    uint32_t v = ms > 600000u ? 600000u : (uint32_t)ms;
    m->count++;
    m->last = v;
    m->total += v;
    if (v > m->worst)
        m->worst = v;
}

/* For the next `ms`, slow frames count for `kind`. */
static void perf_watch(App *app, PerfKind kind, uint32_t ms)
{
    app->perf_kind = kind;
    app->perf_kind_until = osGetTime() + ms;
}

/* The time since the last frame, kept when it is the longest of its kind. */
static void perf_frame(App *app, uint64_t last_ms, uint64_t now_ms)
{
    if (app->perf_kind != PERF_OTHER && last_ms > app->perf_kind_until)
        app->perf_kind = PERF_OTHER;
    if (last_ms && now_ms > last_ms && !app->perf_skip) {
        PerfMoment *m = &app->perf[app->perf_kind];
        uint32_t ms = (uint32_t)(now_ms - last_ms);
        if (ms >= 40u)
            m->slow++;
        if (ms > m->frame) {
            m->frame = ms;
            m->frame_update = app->perf_update;
            m->frame_wait = app->perf_wait;
            m->frame_draw = app->perf_draw;
            m->frame_top = app->perf_top;
            m->visualizer = app->perf_visualizer;
            m->part = app->perf_part;
            m->part_ms = app->perf_part_ms;
        }
    }
    app->perf_skip = false;
}

/* The part of app_update that just ended was `name`: the longest of each update is kept. */
static void perf_part(App *app, const char *name)
{
    uint64_t now = osGetTime();
    uint32_t ms = (uint32_t)(now - app->perf_part_since);
    app->perf_part_since = now;
    if (ms > app->perf_part_ms) {
        app->perf_part_ms = ms;
        app->perf_part = name;
    }
}

/* One line per thing measured, newest run only; written when the app closes if the display was used. */
static void perf_save(const App *app)
{
    static const char *const names[PERF_COUNT] = { "First picture", "Songs listed", "Song starts",
                                                   "Visualizer picker fills", "Other times" };
    FILE *f = fopen(TIMING_FILE, "w");
    if (!f)
        return;
    fprintf(f, "Aqua Wave timing, in milliseconds (%d songs)\n", app->library.count);
    for (int k = 0; k < PERF_COUNT; k++) {
        const PerfMoment *m = &app->perf[k];
        fprintf(f, "%s: ", names[k]);
        if (m->count)
            fprintf(f, "last %lu, average %lu, worst %lu (%d times), ", (unsigned long)m->last,
                    (unsigned long)(m->total / (uint32_t)m->count), (unsigned long)m->worst, m->count);
        fprintf(f, "slowest frame %lu (app %lu, mostly %s %lu, waiting %lu, drawing %lu of which %lu the upper screen with %s), %lu frames of 40 or more\n",
                (unsigned long)m->frame, (unsigned long)m->frame_update, m->part ? m->part : "nothing",
                (unsigned long)m->part_ms, (unsigned long)m->frame_wait,
                (unsigned long)m->frame_draw, (unsigned long)m->frame_top,
                m->visualizer >= 0 && m->frame ? visualizer_key(m->visualizer) : "no visualizer", (unsigned long)m->slow);
    }
    const AudioWork w = audio_work();
    fprintf(f, "Sound: %lu songs opened when asked for, average %lu, worst %lu; decoding 93 ms of music takes %.1f, worst %.1f\n",
            (unsigned long)w.opened, (unsigned long)(w.opened ? w.opened_us / w.opened / 1000u : 0),
            (unsigned long)(w.open_worst_us / 1000u), w.buffers ? (double)w.buffers_us / w.buffers / 1000.0 : 0.0,
            (double)w.buffer_worst_us / 1000.0);
    fclose(f);
}

/* ---- Folder view rows ------------------------------------------------------------------- */

/* Rebuilds which browser entries are shown: folders without any audio inside are left out. */
static void rebuild_folder_rows(App *app)
{
    const Browser *b = &app->browser;
    if (app->folder_row_capacity < b->count) {
        int *grown = realloc(app->folder_rows, (size_t)b->count * sizeof *grown);
        if (!grown) {
            app->folder_row_count = 0;
            return;
        }
        app->folder_rows = grown;
        app->folder_row_capacity = b->count;
    }
    app->folder_row_count = 0;
    app->visible_folders = 0;
    app->visible_songs = 0;
    for (int i = 0; i < b->count; i++) {
        const BrowserEntry *entry = &b->entries[i];
        if (entry->kind == ENTRY_FOLDER) {
            char path[BROWSER_PATH_MAX];
            if (path_join(path, sizeof path, b->path, entry->name) &&
                !library_folder_has_audio(&app->library, path))
                continue;
            app->visible_folders++;
        } else if (entry->kind == ENTRY_SONG) {
            app->visible_songs++;
        }
        app->folder_rows[app->folder_row_count++] = i;
    }
}

static int folder_row_of_entry(const App *app, int entry)
{
    for (int row = 0; row < app->folder_row_count; row++) {
        if (app->folder_rows[row] == entry)
            return row;
    }
    return -1;
}

static const BrowserEntry *folder_entry(const App *app, int row)
{
    if (row < 0 || row >= app->folder_row_count)
        return NULL;
    return &app->browser.entries[app->folder_rows[row]];
}

/* ---- Navigation and transitions ------------------------------------------------------ */

static NavLevel *top_level(App *app)
{
    return &app->nav[app->nav_depth - 1];
}

static const NavLevel *top_level_const(const App *app)
{
    return &app->nav[app->nav_depth - 1];
}

ViewKind app_view(const App *app)
{
    return top_level_const(app)->kind;
}

static const LibraryGroup *view_group(const App *app)
{
    const NavLevel *level = top_level_const(app);
    const Library *lib = &app->library;
    if (level->kind == VIEW_ARTIST_SONGS && level->group >= 0 && level->group < lib->artist_count)
        return &lib->artists[level->group];
    if (level->kind == VIEW_ALBUM_SONGS && level->group >= 0 && level->group < lib->album_count)
        return &lib->albums[level->group];
    return NULL;
}

/* The playlist a VIEW_PLAYLIST_SONGS level shows, or NULL. */
static const Playlist *view_playlist(const App *app)
{
    const NavLevel *level = top_level_const(app);
    const PlaylistStore *store = &app->playlists;
    if (level->kind == VIEW_PLAYLIST_SONGS && level->group >= 0 && level->group < store->count)
        return &store->lists[level->group];
    return NULL;
}

/* True when the shown playlist is one of mine (so it can be changed). */
static bool view_playlist_is_mine(const App *app)
{
    const Playlist *pl = view_playlist(app);
    return pl && !pl->sd;
}

/* New list contents slide in row by row (+1 from the right, -1 from the left, 0 rise and fade). */
static void start_list_transition(App *app, int direction)
{
    app->anim.list_frame = 0;
    app->anim.list_dir = direction;
    app->anim.snap_highlight = true;
    app->anim.home_snap = true;
}

/* Rebuilds the list for the current level, restoring its selection and scroll. */
static void refresh_list(App *app)
{
    NavLevel *level = top_level(app);
    end_select(app); /* its rows may be other songs now */
    listview_reset(&app->list, app_list_count(app), level->selected);
    if (level->scroll >= 0.0f) {
        float max = listview_max_scroll(&app->list);
        app->list.scroll = app->list.scroll_target = level->scroll > max ? max : level->scroll;
    }
    app->anim.snap_highlight = true;
}

static void save_level(App *app)
{
    NavLevel *level = top_level(app);
    level->selected = app->list.selected;
    level->scroll = app->list.scroll_target;
}

static NavLevel level_of(ViewKind kind, int group, const char *key, int selected)
{
    NavLevel level;
    memset(&level, 0, sizeof level);
    level.kind = kind;
    level.group = group;
    level.selected = selected;
    level.scroll = -1.0f;
    copy_text(level.key, sizeof level.key, key ? key : "");
    return level;
}

static void push_view(App *app, ViewKind kind, int group, const char *key)
{
    if (app->nav_depth >= NAV_MAX)
        return;
    save_level(app);
    app->nav[app->nav_depth++] = level_of(kind, group, key, 0);

    if (kind == VIEW_FOLDERS) {
        if (app->browser.state == BROWSER_NONE && !app->browser.loading)
            browser_open(&app->browser, MUSIC_ROOT, NULL);
        rebuild_folder_rows(app);
    }
    refresh_list(app);
    start_list_transition(app, 1);
}

static void pop_view(App *app)
{
    if (app->nav_depth <= 1)
        return;
    app->nav_depth--;
    refresh_list(app);
    start_list_transition(app, -1);
}

/* Replaces the whole stack, e.g. to jump to the playing song. */
static void set_nav(App *app, const NavLevel *levels, int count)
{
    memcpy(app->nav, levels, (size_t)count * sizeof *levels);
    app->nav_depth = count;
    if (app_view(app) == VIEW_FOLDERS)
        rebuild_folder_rows(app);
    refresh_list(app);
    start_list_transition(app, 0);
}

/* After a library scan the lists change: find each open artist/album again by name. */
static void on_library_changed(App *app)
{
    const Library *lib = &app->library;
    end_select(app);
    for (int i = 0; i < UI_LIST_COVERS; i++)
        app->list_covers[i] = (ListCover){ .track = -1 }; /* these are numbers in the old library */
    app->library_generation = lib->generation;
    bool truncated = false;

    for (int i = 0; i < app->nav_depth; i++) {
        NavLevel *level = &app->nav[i];
        const LibraryGroup *groups = NULL;
        int count = 0;
        if (level->kind == VIEW_ARTIST_SONGS) {
            groups = lib->artists;
            count = lib->artist_count;
        } else if (level->kind == VIEW_ALBUM_SONGS) {
            groups = lib->albums;
            count = lib->album_count;
        } else {
            continue;
        }
        int found = -1;
        for (int g = 0; g < count && found < 0; g++) {
            if (text_natural_compare_ci(groups[g].name, level->key) == 0)
                found = g;
        }
        if (found < 0) {
            app->nav_depth = i; /* that artist or album is gone: show the list it was in */
            truncated = true;
            break;
        }
        level->group = found;
    }

    refresh_auto(app); /* these point into the library's lists too */

    /* Search again: the results point into the library's lists. */
    if (app->search_query[0] && !search_run(&app->search, lib, app->search_query))
        show_toast(app, TOAST_ERROR, "Not enough memory to search.");

    bool was_empty = app->list.count == 0;
    if (app_view(app) == VIEW_FOLDERS) {
        /* Which folders hold audio may have changed: keep the same entry selected. */
        const BrowserEntry *entry = folder_entry(app, app->list.selected);
        int selected_entry = entry ? (int)(entry - app->browser.entries) : -1;
        float scroll = app->list.scroll_target;
        rebuild_folder_rows(app);
        int row = folder_row_of_entry(app, selected_entry);
        top_level(app)->selected = row >= 0 ? row : 0;
        top_level(app)->scroll = row >= 0 ? scroll : -1.0f;
        refresh_list(app);
    } else {
        if (!truncated)
            save_level(app);
        refresh_list(app);
    }
    if (truncated || (was_empty && app->list.count > 0))
        start_list_transition(app, 0);
}

/* ---- Play counts, favourites and the automatic playlists ----------------------------------- */

#ifdef __3DS__
/* The SD card's own modification time (stat doesn't give it on the 3DS). */
static long long sd_file_time(const char *path)
{
    u64 t = 0;
    return R_SUCCEEDED(archive_getmtime(path, &t)) ? (long long)t : 0;
}
#endif

/* Songs found before dates were kept are dated by their files the first time. */
static void library_set_file_time(Library *lib)
{
#ifdef __3DS__
    lib->file_time = sd_file_time;
#else
    (void)lib;
#endif
}

static const char *const k_auto_titles[AUTO_COUNT] = { "Recently added", "Most played", "Favorites" };
static const char *const k_auto_keys[AUTO_COUNT] = { "recent", "most played", "favorites" };

static int auto_from_key(const char *key)
{
    for (int k = 0; k < AUTO_COUNT; k++)
        if (strcmp(key, k_auto_keys[k]) == 0)
            return k;
    return -1;
}

/* Builds the automatic playlists again when the library or the counts changed. */
static void refresh_auto(App *app)
{
    const Library *lib = &app->library;
    if (app->auto_built && app->auto_library_generation == lib->generation &&
        (app->auto_stats_generation == app->stats.generation || (app->select_active && app_view(app) == VIEW_AUTO)))
        return; /* nothing changed, or its songs are being chosen: keep them where they are */
    app->auto_built = true;
    app->auto_library_generation = lib->generation;
    app->auto_stats_generation = app->stats.generation;
    for (int k = 0; k < AUTO_COUNT; k++) {
        free(app->auto_tracks[k]);
        app->auto_tracks[k] = NULL;
        app->auto_count[k] = 0;
        int max = k == AUTO_FAVORITES ? lib->count : (lib->count < AUTO_LIST_MAX ? lib->count : AUTO_LIST_MAX);
        if (max <= 0)
            continue;
        app->auto_tracks[k] = malloc((size_t)max * sizeof *app->auto_tracks[k]);
        if (app->auto_tracks[k])
            app->auto_count[k] = stats_auto_list(&app->stats, lib, (AutoList)k, app->auto_tracks[k], max);
    }
    /* Finding a song's album looks through the albums, so this is done here rather than on every frame. */
    for (int k = 0; k < AUTO_COUNT; k++)
        app->home_cover_count[k] = home_cover_tracks(app, k, app->home_cover_track[k]);
    if (app_view(app) == VIEW_AUTO)
        listview_set_count(&app->list, app->auto_count[top_level(app)->group]);
}

/* The song on a row of an automatic playlist, or -1. */
static int auto_track(const App *app, int row)
{
    if (app_view(app) != VIEW_AUTO)
        return -1;
    int k = app->nav[app->nav_depth - 1].group;
    if (k < 0 || k >= AUTO_COUNT || row < 0 || row >= app->auto_count[k])
        return -1;
    int track = app->auto_tracks[k][row];
    return track >= 0 && track < app->library.count ? track : -1;
}

/* The automatic playlist a Home card stands for, or -1. */
static int home_auto(const App *app, int card)
{
    if (app_view(app) != VIEW_HOME || card < HOME_RECENT || card > HOME_FAVORITES)
        return -1;
    return card - HOME_RECENT;
}

bool app_is_favorite(const App *app, const char *path)
{
    return path && stats_is_favorite(&app->stats, path);
}

static void stats_changed(App *app)
{
    app->stats_save_frames = 90; /* written a moment later, so several changes go in one write */
}

void app_year_file(char *out, size_t size, int year)
{
    snprintf(out, size, YEARS_DIR "/%d.txt", year);
}

/* Another year began (or the console's date was changed): writes the old one and reads the new one. */
static void change_year_job(void *arg)
{
    App *app = arg;
    char file[96];
    app_year_file(file, sizeof file, app->year.year);
    if (app->year.dirty && !year_save(&app->year, file))
        return; /* tried again */
    app_year_file(file, sizeof file, app->year_next);
    year_load(&app->year, file, app->year_next);
}

/* Which month it is; false while the year is being changed. */
static bool this_year(App *app, int *month)
{
    int year;
    year_date((long long)time(NULL), &year, month);
    if (year == app->year.year)
        return true;
    app->year_next = year;
    if (!files_busy())
        app->stats_saving = files_start(change_year_job, app);
    return false;
}

/* Counts a play once the song has played half way (or four minutes); a song started again counts again. */
static void count_plays(App *app)
{
    const PlayerTrack *t = player_current(&app->player);
    if (!t) {
        app->count_path[0] = '\0';
        return;
    }
    uint32_t pos = app_position_ms(app);
    if (strcmp(app->count_path, t->path) != 0 || (pos < 5000u && pos + 10000u < app->count_last_ms)) {
        copy_text(app->count_path, sizeof app->count_path, t->path);
        app->counted = false;
    }
    app->count_last_ms = pos;
    uint32_t duration = app_duration_ms(app);
    if (app->counted || duration == 0 || app->player.status != PLAYBACK_PLAYING)
        return;
    uint32_t need = duration / 2u;
    if (need > 240000u)
        need = 240000u;
    int month;
    if (pos < need || app->stats_saving || !this_year(app, &month))
        return;
    app->counted = true;
    year_count_play(&app->year, t->path, month);
    if (stats_count_play(&app->stats, t->path, (long long)time(NULL)))
        stats_changed(app);
}

void app_count_listening(App *app)
{
    int month;
    if (app->listen_ms < 1000u || app->stats_saving || !this_year(app, &month))
        return;
    year_add_time(&app->year, app->listen_path, month, app->listen_ms / 1000u);
    if (stats_add_time(&app->stats, app->listen_path, app->listen_ms / 1000u, (long long)time(NULL)) &&
        app->stats_save_frames <= 0)
        stats_changed(app);
    app->listen_ms = 0;
}

/* Times how long each song is heard; added to the play counts when it ends or pauses. */
static void time_listening(App *app)
{
    uint64_t passed = app->now_ms - app->listen_clock;
    app->listen_clock = app->now_ms;
    const PlayerTrack *t = player_current(&app->player);
    if (!t || !app_is_playing(app) || app->audio.state != AUDIO_PLAYING) {
        app_count_listening(app);
        return;
    }
    if (strcmp(app->listen_path, t->path) != 0) {
        app_count_listening(app);
        if (app->listen_ms >= 1000u)
            return; /* the play counts are being saved: a moment later */
        copy_text(app->listen_path, sizeof app->listen_path, t->path);
        app->listen_ms = 0;
    }
    if (passed < 5000u) /* not the time spent in the Home Menu */
        app->listen_ms += (uint32_t)passed;
}

static void stats_job(void *arg)
{
    App *app = arg;
    char file[96];
    stats_save(&app->stats, STATS_FILE);
    app_year_file(file, sizeof file, app->year.year);
    if (app->year.dirty)
        year_save(&app->year, file);
}

static void save_stats_soon(App *app)
{
    if (app->stats_saving) {
        if (files_busy())
            return;
        app->stats_saving = false;
        if (app->stats.dirty || app->year.dirty)
            app->stats_save_frames = 600; /* it couldn't be written: try again later */
        return;
    }
    if ((!app->stats.dirty && !app->year.dirty) || app->stats_save_frames <= 0)
        return;
    app->stats_save_frames -= app->frame_steps > 0 ? app->frame_steps : 1;
    if (app->stats_save_frames > 0)
        return;
    app->stats_saving = files_start(stats_job, app);
    if (!app->stats_saving)
        app->stats_save_frames = 30; /* something else is being read or saved */
}

static void set_favorite(App *app, const char *path, const char *title, bool on)
{
    if (app->stats_saving) {
        files_wait(); /* the list is being written: done in a moment */
        app->stats_saving = false;
    }
    if (!stats_set_favorite(&app->stats, path, on, (long long)time(NULL))) {
        show_toast(app, TOAST_ERROR, "Not enough memory to remember that.");
        return;
    }
    stats_changed(app);
    refresh_auto(app);
    show_toast(app, TOAST_INFO, on ? "Added \"%s\" to Favorites." : "Removed \"%s\" from Favorites.", title);
}

/* Adds or removes several songs at once. */
static void set_favorites(App *app, const char *const *paths, int count, bool on)
{
    if (app->stats_saving) {
        files_wait();
        app->stats_saving = false;
    }
    int done = 0;
    bool ok = true;
    long long now = (long long)time(NULL);
    for (int i = 0; i < count && ok; i++) {
        if (library_find(&app->library, paths[i]) < 0 || stats_is_favorite(&app->stats, paths[i]) == on)
            continue;
        ok = stats_set_favorite(&app->stats, paths[i], on, now);
        done += ok;
    }
    if (done > 0)
        stats_changed(app);
    if (!ok)
        show_toast(app, TOAST_ERROR, "Not enough memory to remember them all.");
    else if (done == 0)
        show_toast(app, TOAST_INFO, "Already in Favorites.");
    else if (on)
        show_toast(app, TOAST_INFO, done == 1 ? "Added %d song to Favorites." : "Added %d songs to Favorites.", done);
    else
        show_toast(app, TOAST_INFO, done == 1 ? "Removed %d song from Favorites." : "Removed %d songs from Favorites.",
                   done);
}

/* ---- Queries ----------------------------------------------------------------------------- */

const char *app_view_title(const App *app)
{
    const LibraryGroup *group = view_group(app);
    switch (app_view(app)) {
    case VIEW_HOME:         return "Music";
    case VIEW_SONGS:        return "Songs";
    case VIEW_ARTISTS:      return "Artists";
    case VIEW_ALBUMS:       return "Albums";
    case VIEW_ARTIST_SONGS:
    case VIEW_ALBUM_SONGS:  return group ? group->name : "";
    case VIEW_PLAYLISTS:    return "Playlists";
    case VIEW_PLAYLIST_SONGS: {
        const Playlist *pl = view_playlist(app);
        return pl ? pl->name : "";
    }
    case VIEW_SEARCH:       return "Search";
    case VIEW_AUTO: {
        int k = app->nav[app->nav_depth - 1].group;
        return k >= 0 && k < AUTO_COUNT ? k_auto_titles[k] : "";
    }
    case VIEW_FOLDERS:
    default:
        return browser_at_root(&app->browser) ? "Folders" : browser_title(&app->browser);
    }
}

const char *app_header_title(const App *app)
{
    if (app->settings_open)
        return app_settings_page_title(app->settings_page);
    if (app->vis_open)
        return "Visualizer";
    if (app->queue_open)
        return app->queue_moving ? "Moving a song" : "Up Next";
    if (app->reorder_active)
        return "Moving a song";
    if (app->select_active)
        return app->select_title;
    if (app->transfer_open)
        return "Computer transfer";
    if (app->share_open)
        return app->share_status.sending ? "Send to a 3DS" : "Receive from a 3DS";
    if (app->sleep_open)
        return "Sleep Timer";
    if (app->now_open)
        return "Now Playing";
    return app_view_title(app);
}

int app_list_count(const App *app)
{
    const Library *lib = &app->library;
    const LibraryGroup *group = view_group(app);
    switch (app_view(app)) {
    case VIEW_HOME:         return HOME_COUNT;
    case VIEW_SONGS:        return lib->songs ? lib->count : 0;
    case VIEW_ARTISTS:      return lib->artist_count;
    case VIEW_ALBUMS:       return lib->album_count;
    case VIEW_ARTIST_SONGS:
    case VIEW_ALBUM_SONGS:  return group ? group->count : 0;
    case VIEW_PLAYLISTS:    return 1 + app->playlists.count;
    case VIEW_PLAYLIST_SONGS: {
        const Playlist *pl = view_playlist(app);
        return pl ? pl->count : 0;
    }
    case VIEW_FOLDERS:      return app->folder_row_count;
    case VIEW_SEARCH:       return 1 + app->search.count;
    case VIEW_AUTO: {
        int k = app->nav[app->nav_depth - 1].group;
        return k >= 0 && k < AUTO_COUNT ? app->auto_count[k] : 0;
    }
    default:                return 0;
    }
}

UiRect app_home_card_rect(int card)
{
    if (card < 0 || card >= HOME_COUNT)
        return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    if (card <= HOME_FAVORITES) {
        const float w = (BOTTOM_W - 16.0f - 2.0f * 6.0f) / 3.0f;
        return (UiRect){ 8.0f + (float)(card - HOME_RECENT) * (w + 6.0f), LIST_Y + 6.0f, w, 88.0f };
    }
    const float w = (BOTTOM_W - 16.0f - 4.0f * 5.0f) / 5.0f;
    return (UiRect){ 8.0f + (float)(card - HOME_SONGS) * (w + 5.0f), LIST_Y + 100.0f, w, 63.0f };
}

float app_row_height(const App *app)
{
    return app->settings.list_spaced ? 38.0f : (float)ROW_H;
}

static void count_text(char *out, size_t size, int count, const char *one, const char *many)
{
    snprintf(out, size, "%d %s", count, TN(one, many, count));
}

static void track_row(const App *app, int track, const char *detail, ListRow *row);
static bool row_is_song(const App *app, int index);

/* Search: row 0 is the query, then what it found. */
static const SearchHit *search_hit(const App *app, int row)
{
    if (app_view(app) != VIEW_SEARCH || row < 1 || row > app->search.count)
        return NULL;
    return &app->search.hits[row - 1];
}

/* The artist or album a row stands for (in Artists, Albums or search results), or NULL. */
static const LibraryGroup *row_group(const App *app, int row, bool *artist)
{
    const Library *lib = &app->library;
    ViewKind view = app_view(app);
    int index = row;
    bool is_artist = view == VIEW_ARTISTS;
    if (view == VIEW_SEARCH) {
        const SearchHit *hit = search_hit(app, row);
        if (!hit || hit->kind == SEARCH_SONG)
            return NULL;
        index = hit->index;
        is_artist = hit->kind == SEARCH_ARTIST;
    } else if (view != VIEW_ARTISTS && view != VIEW_ALBUMS) {
        return NULL;
    }
    if (index < 0 || index >= (is_artist ? lib->artist_count : lib->album_count))
        return NULL;
    if (artist)
        *artist = is_artist;
    return is_artist ? &lib->artists[index] : &lib->albums[index];
}

/* The song a search row stands for, or -1. */
static int search_track(const App *app, int row)
{
    const SearchHit *hit = search_hit(app, row);
    if (!hit || hit->kind != SEARCH_SONG || hit->index < 0 || hit->index >= app->library.count)
        return -1;
    return hit->index;
}

static void search_row(const App *app, int index, ListRow *row)
{
    const Library *lib = &app->library;
    const SearchResults *r = &app->search;
    if (index == 0) {
        row->icon = ROW_ICON_SEARCH;
        copy_text(row->title, sizeof row->title, app->search_query);
        if (r->count == 0)
            copy_text(row->detail, sizeof row->detail, T("Nothing found"));
        else
            snprintf(row->detail, sizeof row->detail, T(r->more ? "%d+ found" : "%d found"), r->count);
        return;
    }
    bool artist = false;
    const LibraryGroup *group = row_group(app, index, &artist);
    if (group) {
        row->icon = artist ? ROW_ICON_ARTIST : ROW_ICON_ALBUM;
        row->chevron = true;
        copy_text(row->title, sizeof row->title, group->name);
        if (artist)
            count_text(row->detail, sizeof row->detail, group->count, "song", "songs");
        else
            copy_text(row->detail, sizeof row->detail, group->detail);
        return;
    }
    int track = search_track(app, index);
    if (track >= 0)
        track_row(app, track, lib->tracks[track].artist[0] ? lib->tracks[track].artist : "Unknown Artist", row);
}

/* A Home card: its name, icon and how many things it holds ("" while unknown). */
static void home_row(const App *app, int index, ListRow *row)
{
    static const char *const titles[HOME_COUNT] = { "Recently added", "Most played", "Favorites", "Songs",
                                                    "Artists", "Albums", "Playlists", "Folders" };
    static const RowIcon icons[HOME_COUNT] = { ROW_ICON_RECENT, ROW_ICON_MOST, ROW_ICON_FAVORITE, ROW_ICON_SONG,
                                               ROW_ICON_ARTIST, ROW_ICON_ALBUM, ROW_ICON_PLAYLIST,
                                               ROW_ICON_FOLDER };
    const Library *lib = &app->library;

    row->icon = icons[index];
    row->chevron = true;
    copy_text(row->title, sizeof row->title, T(titles[index]));
    if (index == HOME_FOLDERS)
        return;
    if (index == HOME_PLAYLISTS) {
        snprintf(row->detail, sizeof row->detail, "%d", app->playlists.count);
        return;
    }
    if (lib->scanning && lib->count == 0) {
        copy_text(row->detail, sizeof row->detail, "...");
        return;
    }
    if (lib->state != LIBRARY_READY)
        return;
    int count = 0;
    switch (index) {
    case HOME_RECENT:
    case HOME_MOST_PLAYED:
    case HOME_FAVORITES: count = app->auto_count[index - HOME_RECENT]; break;
    case HOME_SONGS:     count = lib->count; break;
    case HOME_ARTISTS:   count = lib->artist_count; break;
    default:             count = lib->album_count; break;
    }
    snprintf(row->detail, sizeof row->detail, "%d", count);
}

static void track_row(const App *app, int track, const char *detail, ListRow *row)
{
    const LibraryTrack *t = &app->library.tracks[track];
    row->icon = ROW_ICON_SONG;
    row->now_playing = player_is_current(&app->player, t->path);
    copy_text(row->title, sizeof row->title, t->title);
    copy_text(row->detail, sizeof row->detail, detail ? detail : "");
}

static void playlist_list_row(const App *app, int index, ListRow *row)
{
    if (index == 0) {
        row->icon = ROW_ICON_NEW;
        copy_text(row->title, sizeof row->title, T("New playlist"));
        return;
    }
    const Playlist *pl = &app->playlists.lists[index - 1];
    row->icon = ROW_ICON_PLAYLIST;
    row->chevron = true;
    row->chip = pl->sd ? "SD" : NULL;
    copy_text(row->title, sizeof row->title, pl->name);
    count_text(row->detail, sizeof row->detail, pl->count, "song", "songs");
}

static void playlist_song_row(const App *app, int index, ListRow *row)
{
    const Playlist *pl = view_playlist(app);
    if (!pl)
        return;
    int track = library_find(&app->library, pl->items[index]);
    if (track >= 0) {
        const LibraryTrack *t = &app->library.tracks[track];
        track_row(app, track, t->artist[0] ? t->artist : "Unknown Artist", row);
        return;
    }
    row->icon = ROW_ICON_UNSUPPORTED;
    row->missing = true;
    text_strip_extension(row->title, sizeof row->title, path_basename(pl->items[index]));
    row->now_playing = player_is_current(&app->player, pl->items[index]);
}

static void folder_row(const App *app, int index, ListRow *row)
{
    const Browser *b = &app->browser;
    const BrowserEntry *entry = folder_entry(app, index);
    if (!entry)
        return;
    switch (entry->kind) {
    case ENTRY_FOLDER:
        row->icon = ROW_ICON_FOLDER;
        row->chevron = true;
        copy_text(row->title, sizeof row->title, entry->name);
        return;
    case ENTRY_UNSUPPORTED:
        row->icon = ROW_ICON_UNSUPPORTED;
        row->unsupported = true;
        break;
    case ENTRY_SONG: {
        row->icon = ROW_ICON_SONG;
        row->chip = format_label(entry->format);
        char path[BROWSER_PATH_MAX];
        row->now_playing = path_join(path, sizeof path, b->path, entry->name) &&
                           player_is_current(&app->player, path);
        break;
    }
    }
    text_strip_extension(row->title, sizeof row->title, entry->name);
}

void app_list_row(const App *app, int index, ListRow *row)
{
    memset(row, 0, sizeof *row);
    if (index < 0 || index >= app_list_count(app))
        return;

    const Library *lib = &app->library;
    const LibraryGroup *group = view_group(app);
    switch (app_view(app)) {
    case VIEW_HOME:
        home_row(app, index, row);
        break;
    case VIEW_SONGS: {
        const LibraryTrack *t = &lib->tracks[lib->songs[index]];
        track_row(app, lib->songs[index], t->artist[0] ? t->artist : "Unknown Artist", row);
        break;
    }
    case VIEW_ARTISTS:
        row->icon = ROW_ICON_ARTIST;
        row->chevron = true;
        copy_text(row->title, sizeof row->title, T(lib->artists[index].name));
        count_text(row->detail, sizeof row->detail, lib->artists[index].count, "song", "songs");
        break;
    case VIEW_ARTIST_SONGS: {
        int track = group->tracks[index];
        track_row(app, track, lib->tracks[track].album, row);
        break;
    }
    case VIEW_ALBUMS:
        row->icon = ROW_ICON_ALBUM;
        row->chevron = true;
        copy_text(row->title, sizeof row->title, lib->albums[index].name);
        copy_text(row->detail, sizeof row->detail, T(lib->albums[index].detail));
        break;
    case VIEW_ALBUM_SONGS: {
        /* Mixed albums show who sings each song. */
        int track = group->tracks[index];
        bool mixed = strcmp(group->detail, "Various Artists") == 0;
        track_row(app, track, mixed ? lib->tracks[track].artist : "", row);
        break;
    }
    case VIEW_PLAYLISTS:
        playlist_list_row(app, index, row);
        break;
    case VIEW_PLAYLIST_SONGS:
        playlist_song_row(app, index, row);
        row->moving = app->reorder_active && index == app->list.selected;
        break;
    case VIEW_FOLDERS:
        folder_row(app, index, row);
        break;
    case VIEW_SEARCH:
        search_row(app, index, row);
        break;
    case VIEW_AUTO: {
        int track = auto_track(app, index);
        if (track < 0)
            break;
        const LibraryTrack *t = &lib->tracks[track];
        if (app->nav[app->nav_depth - 1].group == AUTO_MOST_PLAYED) {
            char plays[24];
            int n = stats_plays(&app->stats, t->path);
            snprintf(plays, sizeof plays, TN("%d play", "%d plays", n), n);
            track_row(app, track, plays, row);
        } else {
            track_row(app, track, t->artist[0] ? t->artist : "Unknown Artist", row);
        }
        break;
    }
    }
    if (app->select_active && index < app->select_rows) {
        row->checkable = row_is_song(app, index);
        row->checked = app->select_on[index];
    }
}

static ListMode folder_list_mode(const App *app)
{
    const Browser *b = &app->browser;
    bool slow = b->loading && b->load_steps > LOADING_DELAY_FRAMES;

    switch (b->state) {
    case BROWSER_READY:
        if (app->folder_row_count > 0)
            return LIST_ENTRIES;
        return slow ? LIST_LOADING : LIST_EMPTY;
    case BROWSER_MISSING:
        return slow ? LIST_LOADING : LIST_MISSING;
    case BROWSER_ERROR:
        return slow ? LIST_LOADING : LIST_ERROR;
    case BROWSER_NONE:
    default:
        return slow ? LIST_LOADING : LIST_BLANK;
    }
}

ListMode app_list_mode(const App *app)
{
    ViewKind view = app_view(app);
    if (view == VIEW_HOME || view == VIEW_PLAYLISTS || view == VIEW_SEARCH)
        return LIST_ENTRIES;
    if (view == VIEW_PLAYLIST_SONGS)
        return app_list_count(app) > 0 ? LIST_ENTRIES : LIST_EMPTY;
    if (view == VIEW_FOLDERS)
        return folder_list_mode(app);
    if (app_list_count(app) > 0)
        return LIST_ENTRIES;

    const Library *lib = &app->library;
    if (lib->scanning)
        return LIST_LOADING;
    switch (lib->state) {
    case LIBRARY_MISSING: return LIST_MISSING;
    case LIBRARY_ERROR:   return LIST_ERROR;
    case LIBRARY_READY:   return LIST_EMPTY;
    case LIBRARY_IDLE:
    default:              return LIST_LOADING;
    }
}

bool app_list_busy(const App *app)
{
    if (app_view(app) == VIEW_FOLDERS)
        return app->browser.loading && app->browser.load_steps > LOADING_DELAY_FRAMES;
    return app->library.scanning;
}

static bool now_screen_shown(const App *app)
{
    return app->now_open && !app->settings_open && !app->queue_open && !app->vis_open;
}

static bool is_sleep_button(ButtonId id)
{
    return id >= BTN_SLEEP_MINUS && id <= BTN_SLEEP_START;
}

static bool is_menu_button(ButtonId id)
{
    return id == BTN_MENU_CLOSE;
}

/* Messages sit above the controls, but never on the selected row; in Settings, the lower rows. */
UiRect app_toast_rect(const App *app)
{
    const float h = 40.0f;
    const float bottom = TRANSPORT_Y - h - 6.0f, top = LIST_Y + 6.0f;
    UiRect r = { 10.0f, bottom, 300.0f, h };
    ListMode mode = app_list_mode(app);
    float row_y, row_h;
    if (app->settings_open) {
        row_y = app_settings_row_y(app, app->settings_list.selected);
        float low = SCREEN_H - h - 6.0f;
        r.y = row_y + SETTINGS_ROW_H > low - 2.0f ? top : low;
        return r;
    }
    if (app->queue_open) {
        row_y = app_queue_row_y(app, app->queue_list.selected);
        row_h = QUEUE_ROW_H;
    } else if (app->now_open) {
        r.y = top; /* never over the music controls */
        return r;
    } else if (mode != LIST_ENTRIES || app->list.selected < 0) {
        r.y = mode == LIST_ENTRIES || mode == LIST_BLANK ? bottom : top;
        return r;
    } else {
        row_h = app->list.row_height;
        row_y = LIST_Y + (float)app->list.selected * row_h - app->list.scroll;
    }
    if (row_y + row_h > bottom - 2.0f)
        r.y = top;
    return r;
}

bool app_undo_shown(const App *app)
{
    const Undo *u = &app->undo;
    if (!app->toast.undo || app->toast.frames <= 0 || app->menu_open || app->sleep_open || app->settings_open ||
        app->help_open || app->credits_open || app->recap.open || app->welcome_open || app->transfer_open || app->share_open ||
        app->vis_open || app->reorder_active || app->select_active || app->queue_moving || app->panel.open)
        return false;
    /* Another queue by now: those songs have no place in it. */
    return u->kind == UNDO_PLAYLIST || (u->kind == UNDO_QUEUE && u->queue_id == app->player.queue_id);
}

bool app_button_rect(const App *app, ButtonId id, UiRect *out)
{
    if (id <= BTN_NONE || id >= BTN_COUNT)
        return false;
    if (id == BTN_UNDO) {
        if (!app_undo_shown(app))
            return false;
        UiRect t = app_toast_rect(app);
        *out = (UiRect){ t.x + t.w - 74.0f, t.y + 5.0f, 68.0f, 30.0f };
        return true;
    }
    /* The sleep timer window is modal: only its own buttons work while it shows. */
    if (app->sleep_open != is_sleep_button(id))
        return false;
    /* So is the options menu. */
    if (app->menu_open != is_menu_button(id))
        return false;
    /* Moving a song: only Cancel and Done, so nothing leads away from the playlist. */
    bool reorder_button = id == BTN_REORDER_CANCEL || id == BTN_REORDER_DONE;
    if (reorder_button != app->reorder_active)
        return false;
    /* The same while choosing songs. */
    bool select_button = id == BTN_SELECT_CANCEL || id == BTN_SELECT_ALL || id == BTN_SELECT_MENU;
    if (select_button != app->select_active)
        return false;
    /* The transfer screen has its own button; Settings can't open over it. */
    if (id == BTN_TRANSFER_ACTION && !app->transfer_open)
        return false;
    /* So has local share: its buttons, Back and the music controls only. */
    if ((id == BTN_SHARE_ACTION || id == BTN_SHARE_ALT) && !app->share_open)
        return false;
    if (app->share_open && id != BTN_SHARE_ACTION && id != BTN_SHARE_ALT && id != BTN_BACK && id != BTN_PREV &&
        id != BTN_PLAY && id != BTN_NEXT)
        return false;
    /* The transfer screen is modal: nothing hidden behind it responds, only Back, its button and the music controls. */
    if (app->transfer_open && id != BTN_TRANSFER_ACTION && id != BTN_BACK && id != BTN_PREV && id != BTN_PLAY &&
        id != BTN_NEXT)
        return false;
    /* The visualizer picker covers the lower screen: only Back and Settings in the header. */
    if (app->vis_open && !app->settings_open && id != BTN_BACK && id != BTN_SETTINGS)
        return false;
    switch (id) {
    case BTN_MENU_CLOSE: {
        UiRect panel = app_menu_panel(app);
        *out = (UiRect){ panel.x + panel.w - 38.0f, panel.y + 5.0f, 32.0f, 26.0f };
        return true;
    }
    case BTN_PREV:
    case BTN_PLAY:
    case BTN_NEXT:
        /* Now Playing has its own, larger controls: no duplicates in the bar. Settings cover the bar. */
        if (now_screen_shown(app) || app->settings_open)
            return false;
        break;
    case BTN_NOW:
        if (app->settings_open)
            return false;
        break;
    case BTN_QUEUE:
        if (app->settings_open)
            return false;
        /* On Now Playing it takes the free room, with the next song's title. */
        if (now_screen_shown(app)) {
            *out = (UiRect){ 82.0f, 203.0f, 232.0f, 32.0f };
            return true;
        }
        break;
    case BTN_SHARE_ALT:
        if (app_share_view(app) != SHARE_VIEW_OFFER)
            return false;
        *out = (UiRect){ 40.0f, 160.0f, 114.0f, 28.0f };
        return true;
    case BTN_SHARE_ACTION:
        *out = app_share_view(app) == SHARE_VIEW_OFFER ? (UiRect){ 166.0f, 160.0f, 114.0f, 28.0f }
                                                         : (UiRect){ 100.0f, 160.0f, 120.0f, 28.0f };
        return true;
    case BTN_BACK:
        if (!app->settings_open && !app->now_open && !app->transfer_open && !app->share_open && !app->queue_open &&
            !app->vis_open && app->nav_depth <= 1)
            return false;
        break;
    case BTN_SEARCH:
        /* In the library lists only, while nothing covers them. */
        if (app->settings_open || app->now_open || app->transfer_open || app->share_open || app->queue_open ||
            app->vis_open)
            return false;
        break;
    case BTN_STATE_ACTION: {
        if (app->settings_open || app->now_open || app->transfer_open || app->share_open || app->queue_open)
            return false;
        ListMode mode = app_list_mode(app);
        if (mode != LIST_MISSING && mode != LIST_ERROR && mode != LIST_EMPTY)
            return false;
        break;
    }
    case BTN_SLEEP:
    case BTN_EFFECTS:
    case BTN_NP_ADD:
    case BTN_NP_FAVORITE:
    case BTN_LYRICS:
    case BTN_SHUFFLE:
    case BTN_NP_PREV:
    case BTN_NP_PLAY:
    case BTN_NP_NEXT:
    case BTN_REPEAT:
        if (!now_screen_shown(app))
            return false;
        break;
    default:
        break;
    }
    *out = k_button_rects[id];
    return true;
}

static bool row_song_path(const App *app, int index, char *out, size_t size)
{
    if (app_list_mode(app) != LIST_ENTRIES || index < 0 || index >= app_list_count(app))
        return false;
    const Library *lib = &app->library;
    const LibraryGroup *group = view_group(app);
    switch (app_view(app)) {
    case VIEW_SONGS:
        return text_copy(out, size, lib->tracks[lib->songs[index]].path);
    case VIEW_ARTIST_SONGS:
    case VIEW_ALBUM_SONGS:
        return group && text_copy(out, size, lib->tracks[group->tracks[index]].path);
    case VIEW_PLAYLIST_SONGS: {
        const Playlist *pl = view_playlist(app);
        return pl && library_find(lib, pl->items[index]) >= 0 && text_copy(out, size, pl->items[index]);
    }
    case VIEW_FOLDERS: {
        const BrowserEntry *entry = folder_entry(app, index);
        return entry && entry->kind == ENTRY_SONG && path_join(out, size, app->browser.path, entry->name);
    }
    case VIEW_SEARCH: {
        int track = search_track(app, index);
        return track >= 0 && text_copy(out, size, lib->tracks[track].path);
    }
    case VIEW_AUTO: {
        int track = auto_track(app, index);
        return track >= 0 && text_copy(out, size, lib->tracks[track].path);
    }
    default:
        return false;
    }
}

static bool row_is_song(const App *app, int index)
{
    char path[LIBRARY_PATH_MAX];
    return row_song_path(app, index, path, sizeof path);
}

bool app_button_enabled(const App *app, ButtonId id)
{
    bool has_track = player_current(&app->player) != NULL;
    switch (id) {
    case BTN_PLAY:
    case BTN_NP_PLAY:
        return has_track || (!app->now_open && row_is_song(app, app->list.selected));
    case BTN_PREV:
    case BTN_NEXT:
    case BTN_NP_PREV:
    case BTN_NP_NEXT:
        return has_track;
    case BTN_NOW:
        return has_track || app->now_open;
    case BTN_SLEEP:
    case BTN_EFFECTS:
    case BTN_NP_ADD:
    case BTN_SHUFFLE:
    case BTN_REPEAT:
        return has_track;
    case BTN_LYRICS:
        return has_track;
    case BTN_NP_FAVORITE: {
        const PlayerTrack *t = player_current(&app->player);
        return t && library_find(&app->library, t->path) >= 0; /* only songs in the Music folder's library */
    }
    case BTN_SELECT_MENU:
        return app->select_count > 0;
    case BTN_SLEEP_MINUS:
        return app->sleep_minutes > SLEEP_MIN_MINUTES;
    case BTN_SLEEP_PLUS:
        return app->sleep_minutes < SLEEP_MAX_MINUTES;
    default:
        return true;
    }
}

bool app_button_pressed(const App *app, ButtonId id)
{
    if (id <= BTN_NONE || id >= BTN_COUNT)
        return false;
    if (app->button_flash[id] > 0)
        return true;
    if (id == BTN_SETTINGS && app->settings_open)
        return true; /* shown held down while Settings is open */
    return app->touch_button == id && app->touch_over_button;
}

bool app_keeps_awake(const App *app)
{
    ShareView share = app_share_view(app);
    return app_is_playing(app) || updater_busy() || (app->transfer_open && app->transfer_status.state == TRANSFER_RUNNING) ||
           (app->share_open && share != SHARE_VIEW_DONE && share != SHARE_VIEW_FAILED &&
            share != SHARE_VIEW_DECLINED && share != SHARE_VIEW_STOPPED && share != SHARE_VIEW_CANCELLED);
}

bool app_is_playing(const App *app)
{
    return app->audio_ok && player_current(&app->player) && app->player.status == PLAYBACK_PLAYING;
}

/* ---- Position and seeking ------------------------------------------------------------------ */

static bool audio_current(const App *app)
{
    return app->audio_ok && app->audio_request != 0 && app->audio.request == app->audio_request;
}

uint32_t app_duration_ms(const App *app)
{
    if (!audio_current(app) || (app->audio.state != AUDIO_PLAYING && app->audio.state != AUDIO_ENDED))
        return 0;
    return app->audio.duration_ms;
}

uint32_t app_position_ms(const App *app)
{
    if (app->scrubbing)
        return app->scrub_ms;
    if (app->seek_hold_frames > 0)
        return app->seek_hold_ms;
    if (!audio_current(app) || (app->audio.state != AUDIO_PLAYING && app->audio.state != AUDIO_ENDED))
        return 0;
    return app->audio.position_ms;
}

bool app_can_seek(const App *app)
{
    return audio_current(app) && app->audio.state == AUDIO_PLAYING && app->audio.duration_ms > 0;
}

static uint32_t clamp_position(const App *app, long long ms)
{
    long long end = (long long)app_duration_ms(app) - 250;
    if (ms > end)
        ms = end;
    if (ms < 0)
        ms = 0;
    return (uint32_t)ms;
}

static void seek_to(App *app, long long ms)
{
    if (!app_can_seek(app))
        return;
    uint32_t target = clamp_position(app, ms);
    audio_seek(target);
    app->seek_hold_ms = target;
    app->seek_hold_frames = 20;
}

static uint32_t timebar_position(const App *app, float x)
{
    float fraction = (x - NOW_BAR_X) / NOW_BAR_W;
    if (fraction < 0.0f)
        fraction = 0.0f;
    if (fraction > 1.0f)
        fraction = 1.0f;
    return clamp_position(app, (long long)(fraction * (float)app_duration_ms(app)));
}

/* ---- Playback ------------------------------------------------------------------------------ */

/* Sends the current track to the audio engine. */
static void play_current(App *app)
{
    const PlayerTrack *track = player_current(&app->player);
    if (!track)
        return;
    app->track_flash = TRACK_FLASH_FRAMES;
    app->scrubbing = false;
    app->seek_hold_frames = 0;
    if (!app->audio_ok) {
        if (!app->warned_no_sound) {
            show_toast(app, TOAST_ERROR, "Sound isn't available. The 3DS needs its DSP firmware (see the setup guide).");
            app->warned_no_sound = true;
        }
        return;
    }
    if (app->tag_job.active && strcmp(track->path, app->tag_job.path) == 0) {
        app->tag_job.restart = true; /* its file is being rewritten: it starts once saving is done */
        app->tag_job.position = 0;
        return;
    }
    app->audio_request = audio_play(track->path, track->format, app->player.status == PLAYBACK_PAUSED);
    if (app->start_paused)
        app->perf_song = app->audio_request; /* the last session's song at launch: nobody waits for it */
    else
        perf_watch(app, PERF_SONG, 2000);
    app->next_request = 0; /* the engine forgets the next song when a new one starts */
    app->next_path[0] = '\0';
}

/* Keeps the engine told which song follows, so it can start it without a gap. */
static void update_next(App *app)
{
    if (!app->audio_ok || !audio_current(app) || app->audio.state != AUDIO_PLAYING)
        return;
    const PlayerTrack *next = player_peek_next(&app->player);
    const char *path = next ? next->path : "";
    if (app->tag_job.active && strcmp(path, app->tag_job.path) == 0)
        path = ""; /* its file is being rewritten */
    if (app->transfer_open)
        path = ""; /* the computer may change or delete any file: none is kept open ahead */
    if (app->next_for == app->audio_request && strcmp(path, app->next_path) == 0)
        return;
    app->next_request = audio_set_next(path[0] ? path : NULL, next ? next->format : AUDIO_NONE);
    app->next_for = app->audio_request;
    copy_text(app->next_path, sizeof app->next_path, path);
}

/* Forgets the song opened ahead (update_next chooses again). `wait`: until its file is closed; false if it isn't. */
static bool drop_next(App *app, bool wait)
{
    app->next_request = 0;
    app->next_for = 0;
    app->next_path[0] = '\0';
    if (!app->audio_ok)
        return true;
    if (wait)
        return audio_forget_next();
    audio_set_next(NULL, AUDIO_NONE);
    return true;
}

static void start_queue_at(App *app, int index)
{
    app->failures_in_row = 0;
    if (player_play(&app->player, index)) {
        if (app->start_paused)
            player_set_status(&app->player, PLAYBACK_PAUSED);
        play_current(app);
    }
}

/* Queues library tracks (in the given order) and starts at `start`. */
static void play_library_list(App *app, PlayContext context, const char *key, const char *title,
                              const int *tracks, int count, int start)
{
    Player *p = &app->player;
    player_carry_queue(p);
    player_clear(p);
    player_set_context(p, context, key, title);
    for (int i = 0; i < count; i++) {
        const LibraryTrack *t = &app->library.tracks[tracks[i]];
        if (!player_add_track(p, t->path, t->title, t->artist, t->album, t->format)) {
            player_clear(p);
            show_toast(app, TOAST_ERROR, "Not enough memory to queue these songs.");
            return;
        }
    }
    start_queue_at(app, start);
}

/* Queues every song in the shown folder (in list order) and starts the chosen entry. */
static void play_folder(App *app, int entry_index)
{
    const Browser *b = &app->browser;
    Player *p = &app->player;

    player_carry_queue(p);
    player_clear(p);
    player_set_context(p, PLAY_CONTEXT_FOLDER, b->path, browser_title(b));

    int start = -1;
    for (int i = 0; i < b->count; i++) {
        const BrowserEntry *entry = &b->entries[i];
        char path[BROWSER_PATH_MAX];
        if (entry->kind != ENTRY_SONG || !path_join(path, sizeof path, b->path, entry->name))
            continue;
        if (i == entry_index)
            start = p->count;

        /* Use the library's tags when it knows the file, otherwise the file name. */
        int track = library_find(&app->library, path);
        char name[BROWSER_PATH_MAX];
        text_strip_extension(name, sizeof name, entry->name);
        const LibraryTrack *t = track >= 0 ? &app->library.tracks[track] : NULL;
        if (!player_add_track(p, path, t ? t->title : name, t ? t->artist : "", t ? t->album : "", entry->format)) {
            player_clear(p);
            show_toast(app, TOAST_ERROR, "Not enough memory to queue this folder.");
            return;
        }
    }
    if (start >= 0)
        start_queue_at(app, start);
}

/* Queues a playlist's songs that are on the SD card and starts at item `start`. */
static void play_playlist(App *app, int index, int start)
{
    const Playlist *pl = &app->playlists.lists[index];
    Player *p = &app->player;
    player_carry_queue(p);
    player_clear(p);
    player_set_context(p, PLAY_CONTEXT_PLAYLIST, pl->path, pl->name);

    int first = -1;
    for (int i = 0; i < pl->count; i++) {
        int track = library_find(&app->library, pl->items[i]);
        if (track < 0)
            continue;
        if (i >= start && first < 0)
            first = p->count;
        const LibraryTrack *t = &app->library.tracks[track];
        if (!player_add_track(p, t->path, t->title, t->artist, t->album, t->format)) {
            player_clear(p);
            show_toast(app, TOAST_ERROR, "Not enough memory to queue this playlist.");
            return;
        }
    }
    if (p->count == 0) {
        show_toast(app, TOAST_WARNING, pl->count ? "None of this playlist's songs are on the SD card."
                                                 : "This playlist is empty.");
        return;
    }
    start_queue_at(app, first >= 0 ? first : 0);
}

static void toggle_play(App *app)
{
    app->button_flash[BTN_PLAY] = FLASH_FRAMES;
    app->button_flash[BTN_NP_PLAY] = FLASH_FRAMES;
    Player *p = &app->player;
    if (!player_current(p)) {
        if (!app->now_open && row_is_song(app, app->list.selected))
            activate_row(app, app->list.selected);
        else
            show_toast(app, TOAST_INFO, "Choose a song to play first.");
        return;
    }

    player_toggle_pause(p);
    bool paused = p->status == PLAYBACK_PAUSED;
    AudioState state = app->audio.state;
    bool loaded = audio_current(app) && (state == AUDIO_PLAYING || state == AUDIO_LOADING);
    if (loaded || paused)
        audio_set_paused(paused);
    else
        play_current(app); /* nothing loaded (e.g. after a failure): start the song again */
}

static void skip(App *app, int direction)
{
    app->button_flash[direction > 0 ? BTN_NEXT : BTN_PREV] = FLASH_FRAMES;
    app->button_flash[direction > 0 ? BTN_NP_NEXT : BTN_NP_PREV] = FLASH_FRAMES;
    Player *p = &app->player;
    if (!player_current(p)) {
        show_toast(app, TOAST_INFO, "Nothing is playing yet.");
        return;
    }
    app->failures_in_row = 0;
    if (direction < 0 && audio_current(app) && app->audio.state == AUDIO_PLAYING &&
        app_position_ms(app) > RESTART_THRESHOLD_MS) {
        if (app_can_seek(app))
            seek_to(app, 0); /* back to the start of this song */
        else
            play_current(app);
        return;
    }
    if (direction > 0)
        player_next(p);
    else
        player_prev(p);
    play_current(app);
}

/* Short reasons for skip messages, which also have to fit a song title. */
static const char *skip_reason(DecoderError error)
{
    switch (error) {
    case DECODER_ERR_OPEN:   return "it couldn't be read";
    case DECODER_ERR_CODEC:  return "its encoding isn't supported";
    case DECODER_ERR_MEMORY: return "not enough memory";
    default:                 return "it seems to be damaged";
    }
}

/* Moves on when a song ends, and skips songs that can't be played. */
static void poll_audio(App *app)
{
    if (!app->audio_ok)
        return;
    audio_get_status(&app->audio);
    if (audio_current(app) && app->perf_song != app->audio_request && app->audio.start_ms > 0) {
        app->perf_song = app->audio_request;
        perf_note(app, PERF_SONG, app->audio.start_ms);
    }

    /* Stop showing a seek target once the engine has caught up. */
    if (app->seek_hold_frames > 0) {
        app->seek_hold_frames--;
        long long gap = (long long)app->audio.position_ms - (long long)app->seek_hold_ms;
        if (audio_current(app) && gap > -1500 && gap < 1500)
            app->seek_hold_frames = 0;
    }

    Player *p = &app->player;

    /* The engine went straight on to the next song: the queue follows. */
    if (app->next_request && app->audio.request == app->next_request && app->audio_request != app->next_request) {
        unsigned id = app->next_request;
        char expected[LIBRARY_PATH_MAX];
        copy_text(expected, sizeof expected, app->next_path);
        app->next_request = 0;
        app->next_path[0] = '\0';
        app->failures_in_row = 0;
        if (player_advance(p) && player_current(p) && strcmp(player_current(p)->path, expected) == 0) {
            app->audio_request = id;
            app->perf_song = id; /* it followed by itself: nobody waited for it */
            app->track_flash = TRACK_FLASH_FRAMES;
            app->scrubbing = false;
            app->seek_hold_frames = 0;
        } else if (player_current(p)) {
            play_current(app); /* the queue changed meanwhile */
        }
        return;
    }

    if (app->audio.request != app->audio_request || app->audio_request == app->audio_handled)
        return;

    if (app->audio.state == AUDIO_ENDED) {
        app->audio_handled = app->audio_request;
        app->failures_in_row = 0;
        if (player_advance(p)) /* next song, the same one (repeat one), or the first again (repeat all) */
            play_current(app);
        else
            show_toast(app, TOAST_INFO, "End of the list. Press play to start it again.");
    } else if (app->audio.state == AUDIO_FAILED) {
        app->audio_handled = app->audio_request;
        const PlayerTrack *track = player_current(p);
        if (++app->failures_in_row >= p->count) {
            player_set_status(p, PLAYBACK_PAUSED);
            show_toast(app, TOAST_ERROR, "None of these songs could be played. %s",
                       T(decoder_error_text(app->audio.error)));
            return;
        }
        char title[40];
        copy_text(title, sizeof title - 3, track ? track->title : "");
        if (track && strlen(track->title) > strlen(title))
            strcat(title, "...");
        show_toast(app, TOAST_WARNING, "Skipped \"%s\": %s.", title, T(skip_reason(app->audio.error)));
        player_next(p);
        play_current(app);
    }
}

/* ---- Now Playing screen --------------------------------------------------------------------- */

static void cancel_touch(App *app)
{
    listview_touch_cancel(&app->list);
    listview_touch_cancel(&app->settings_list);
    listview_touch_cancel(&app->menu_list);
    listview_touch_cancel(&app->queue_list);
    listview_touch_cancel(&app->vis_list);
    app->touch_in_vis = false;
    app->touch_in_queue = false;
    app->queue_hold = 0;
    if (app->touch_queue_drag)
        app->queue_moving = false;
    app->touch_queue_drag = false;
    app->touch_in_menu = false;
    app->touch_hold = 0;
    app->touch_in_list = false;
    app->home_pressed = -1;
    app->touch_in_settings = false;
    app->scrub_list = false;
    app->touch_button = BTN_NONE;
    if (app->scrub_by_touch)
        app->scrubbing = false;
}

static void open_now(App *app)
{
    app->queue_open = false;
    app->queue_moving = false;
    app->button_flash[BTN_NOW] = FLASH_FRAMES;
    if (!player_current(&app->player)) {
        show_toast(app, TOAST_INFO, "Nothing is playing yet.");
        return;
    }
    app->now_open = true;
    app->now_focus = NOW_FOCUS_PLAY;
    app->anim.focus_snap = true;
    cancel_touch(app);
}

static void settings_save_job(void *arg)
{
    App *app = arg;
    app->settings_job.ok = settings_save(&app->settings_job.settings, SETTINGS_FILE);
}

/* Settings are written in the background once a screen that changes them closes. */
static void update_settings_save(App *app)
{
    if (app->settings_saving) {
        if (files_busy())
            return;
        app->settings_saving = false;
        if (!app->settings_job.ok) {
            app->settings_dirty = true; /* tried again when a screen closes, and on exit */
            show_toast(app, TOAST_ERROR, "Couldn't save settings to the SD card. They will reset next time.");
        }
    }
    if (!app->settings_save_wanted || files_busy())
        return;
    app->settings_save_wanted = false;
    if (!app->settings_dirty)
        return;
    app->settings_dirty = false;
    app->settings_job.settings = app->settings;
    app->settings_job.ok = false;
    app->settings_saving = true;
    if (!files_start(settings_save_job, app))
        settings_save_job(app); /* no thread: written here */
}

static void close_now(App *app)
{
    app->button_flash[BTN_NOW] = FLASH_FRAMES;
    app->now_open = false;
    app->scrubbing = false;
    cancel_touch(app);
    app->settings_save_wanted = true; /* shuffle and repeat are remembered too */
}

/* ---- Shuffle, repeat and the sleep timer --------------------------------------------------- */

static void toggle_shuffle(App *app)
{
    app->button_flash[BTN_SHUFFLE] = FLASH_FRAMES;
    app->settings.shuffle = !app->settings.shuffle;
    player_set_shuffle(&app->player, app->settings.shuffle);
    app->settings_dirty = true; /* the button's look and label show the new state */
}

static void cycle_repeat(App *app)
{
    app->button_flash[BTN_REPEAT] = FLASH_FRAMES;
    app->settings.repeat = app->settings.repeat == REPEAT_ALL ? REPEAT_ONE
                         : (app->settings.repeat == REPEAT_ONE ? REPEAT_OFF : REPEAT_ALL);
    player_set_repeat(&app->player, (RepeatMode)app->settings.repeat);
    app->settings_dirty = true;
}

uint32_t app_sleep_remaining_ms(const App *app)
{
    if (!app->sleep_end_ms || app->now_ms >= app->sleep_end_ms)
        return 0;
    uint64_t left = app->sleep_end_ms - app->now_ms;
    return left > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)left;
}

static void open_sleep(App *app)
{
    app->sleep_open = true;
    app->scrubbing = false;
    cancel_touch(app);
}

static void close_sleep(App *app)
{
    app->sleep_open = false;
    cancel_touch(app);
}

static void change_sleep_minutes(App *app, int delta)
{
    int minutes = app->sleep_minutes + delta;
    if (minutes < SLEEP_MIN_MINUTES)
        minutes = SLEEP_MIN_MINUTES;
    if (minutes > SLEEP_MAX_MINUTES)
        minutes = SLEEP_MAX_MINUTES;
    app->sleep_minutes = minutes;
}

static void start_sleep_timer(App *app)
{
    app->button_flash[BTN_SLEEP_START] = FLASH_FRAMES;
    app->sleep_end_ms = app->now_ms + (uint64_t)app->sleep_minutes * 60000u;
    if (app->sleep_fading) {
        audio_set_volume(1.0f);
        app->sleep_fading = false;
    }
    close_sleep(app); /* the Sleep timer button now counts down */
}

/* Turns the timer off; when it ran out, playback stops too. */
static void stop_sleep_timer(App *app, bool time_is_up)
{
    app->sleep_end_ms = 0;
    if (time_is_up && player_current(&app->player)) {
        player_set_status(&app->player, PLAYBACK_PAUSED);
        audio_set_paused(true);
        show_toast(app, TOAST_INFO, "Sleep timer: music stopped. Good night!");
    } else if (!time_is_up) {
        show_toast(app, TOAST_INFO, "Sleep timer off.");
    }
    if (app->sleep_fading) {
        audio_set_volume(1.0f);
        app->sleep_fading = false;
    }
}

/* Counts down, fading the music out over the last seconds. */
static void update_sleep_timer(App *app)
{
    if (!app->sleep_end_ms)
        return;
    uint32_t left = app_sleep_remaining_ms(app);
    if (left == 0) {
        stop_sleep_timer(app, true);
        return;
    }
    if (left < SLEEP_FADE_MS && app_is_playing(app)) {
        audio_set_volume((float)left / (float)SLEEP_FADE_MS);
        app->sleep_fading = true;
    }
}

/* Finds a song in the folder view, opening its folder if needed. */
static void show_in_folder(App *app, const char *folder, const char *name)
{
    NavLevel levels[2] = { level_of(VIEW_HOME, 0, NULL, HOME_FOLDERS), level_of(VIEW_FOLDERS, 0, NULL, 0) };
    Browser *b = &app->browser;
    if (!b->loading && b->state == BROWSER_READY && strcmp(b->path, folder) == 0) {
        rebuild_folder_rows(app);
        int row = folder_row_of_entry(app, browser_find(b, name));
        levels[1].selected = row >= 0 ? row : 0;
        set_nav(app, levels, 2);
        if (row < 0)
            show_toast(app, TOAST_WARNING, "The playing song is no longer in this folder.");
        return;
    }
    set_nav(app, levels, 2);
    app->folder_dir = 0;
    if (!browser_open(b, folder, name))
        show_toast(app, TOAST_ERROR, "Couldn't open the playing song's folder.");
}

/* Brings the playing song into view in the list it was started from. */
static void show_in_list(App *app)
{
    const Player *p = &app->player;
    const PlayerTrack *track = player_current(p);
    if (!track) {
        show_toast(app, TOAST_INFO, "Nothing is playing yet.");
        return;
    }
    if (app->settings_open)
        close_settings(app);
    app->now_open = false;
    app->scrubbing = false;

    if (p->context == PLAY_CONTEXT_FOLDER) {
        show_in_folder(app, p->context_key, path_basename(track->path));
        return;
    }

    const Library *lib = &app->library;
    int index = library_find(lib, track->path);
    if (index < 0) {
        show_toast(app, TOAST_WARNING, "The playing song isn't in the library right now.");
        return;
    }

    NavLevel levels[3];
    int row = 0;
    int auto_list = p->context == PLAY_CONTEXT_AUTO ? auto_from_key(p->context_key) : -1;
    if (auto_list >= 0) {
        refresh_auto(app);
        for (int i = 0; i < app->auto_count[auto_list]; i++) {
            if (app->auto_tracks[auto_list][i] == index) {
                levels[0] = level_of(VIEW_HOME, 0, NULL, HOME_RECENT + auto_list);
                levels[1] = level_of(VIEW_AUTO, auto_list, k_auto_keys[auto_list], i);
                set_nav(app, levels, 2);
                return;
            }
        }
    }
    int list = p->context == PLAY_CONTEXT_PLAYLIST ? playlists_find(&app->playlists, p->context_key) : -1;
    if (list >= 0) {
        const Playlist *pl = &app->playlists.lists[list];
        for (int i = 0; i < pl->count; i++) {
            if (strcmp(pl->items[i], track->path) == 0) {
                row = i;
                break;
            }
        }
        levels[0] = level_of(VIEW_HOME, 0, NULL, HOME_PLAYLISTS);
        levels[1] = level_of(VIEW_PLAYLISTS, 0, NULL, list + 1);
        levels[2] = level_of(VIEW_PLAYLIST_SONGS, list, pl->path, row);
        set_nav(app, levels, 3);
        return;
    }
    if (p->context == PLAY_CONTEXT_ARTIST || p->context == PLAY_CONTEXT_ALBUM) {
        bool artist = p->context == PLAY_CONTEXT_ARTIST;
        int group = artist ? library_artist_of(lib, index, &row) : library_album_of(lib, index, &row);
        if (group < 0)
            return;
        const LibraryGroup *g = artist ? &lib->artists[group] : &lib->albums[group];
        levels[0] = level_of(VIEW_HOME, 0, NULL, artist ? HOME_ARTISTS : HOME_ALBUMS);
        levels[1] = level_of(artist ? VIEW_ARTISTS : VIEW_ALBUMS, 0, NULL, group);
        levels[2] = level_of(artist ? VIEW_ARTIST_SONGS : VIEW_ALBUM_SONGS, group, g->name, row);
        set_nav(app, levels, 3);
        return;
    }

    for (int i = 0; i < lib->count; i++) {
        if (lib->songs[i] == index)
            row = i;
    }
    levels[0] = level_of(VIEW_HOME, 0, NULL, HOME_SONGS);
    levels[1] = level_of(VIEW_SONGS, 0, NULL, row);
    set_nav(app, levels, 2);
}

/* The cover is drawn 112 px wide with 10 px corners (screens.c): the same corners at 128 px. */
#define COVER_CORNER_RADIUS (10.0f * (float)COVER_SIZE / 112.0f)

/* ---- Lyrics -------------------------------------------------------------------------------- */

bool app_has_lyrics(const App *app)
{
    return app->lyrics.kind != LYRICS_NONE && player_current(&app->player) != NULL && app->lyric_box != NULL;
}

bool app_lyrics_shown(const App *app)
{
    return app->settings.visualizer == VIS_LYRICS && app_has_lyrics(app);
}

/* Which of the SD card's themes has this folder, or -1. */
static int theme_index(const App *app, const char *folder)
{
    for (int i = 0; i < app->theme_count; i++)
        if (strcmp(app->themes[i].folder, folder) == 0)
            return i;
    return -1;
}

static bool theme_unusable(const App *app)
{
    return app->theme_failed && strcmp(app->theme_folder, app->settings.vis_theme) == 0;
}

int app_visualizer(const App *app)
{
    int v = app->settings.visualizer;
    if (v == VIS_CUSTOM && (theme_index(app, app->settings.vis_theme) < 0 || theme_unusable(app)))
        v = VIS_LYRICS; /* its folder is gone, or something is wrong with it: like a new installation */
    if (v == VIS_LYRICS && !app_has_lyrics(app))
        return VIS_CLASSIC;
    return v;
}

const char *app_visualizer_name(const App *app, int which)
{
    static const char *const names[VIS_COUNT] = { "Classic", "Lyrics", "Nostalgic", "Flow", "Aero bubbles", "Spectrum",
                                                  "Aurora", "Y2K disc", "Channels", "Vaporwave", "Handheld", "Vinyl",
                                                  "Lyric Video", "Retro Media Player", "3DSamp", "Galaxy", "Simple",
                                                  "8-bit", "Cute Cat", "Terminal", "Blocks", "Rainy Window",
                                                  "Okay Hey" };
    if (which >= VIS_CUSTOM && which < VIS_CUSTOM + app->theme_count)
        return app->themes[which - VIS_CUSTOM].name;
    return which >= 0 && which < VIS_COUNT ? names[which] : names[VIS_LYRICS];
}

uint32_t app_vis_color(const App *app, int index)
{
    if (app->palette_count > 0 && app->cover_shown) {
        const uint8_t *c = app->palette[index % app->palette_count];
        return UI_RGBA(c[0], c[1], c[2], 0xFF);
    }
    uint32_t accent[3] = { COL_PRIMARY_LIGHT, COL_PRIMARY, COL_FOCUS };
    return accent[index % 3] | 0xFF000000u;
}

/* ---- Visualizers: analysis and particles -------------------------------------------------- */

static float vis_random(App *app)
{
    uint32_t x = app->vis_seed ? app->vis_seed : 0x2545F491u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    app->vis_seed = x;
    return (float)(x & 0xFFFFFF) / (float)0x1000000;
}

static void reset_rain(App *app);
static void reset_okay(App *app);
static void step_theme(App *app, bool first);
static unsigned hash_text(const char *s);

static void reset_particles(App *app, int visualizer)
{
    app->particles_for = visualizer;
    for (int i = 0; i < VIS_PARTICLES; i++) {
        VisParticle *p = &app->particles[i];
        p->x = vis_random(app) * 400.0f;
        p->y = vis_random(app) * 240.0f;
        p->vx = 0.0f;
        p->vy = 0.0f;
        p->size = vis_random(app);
        p->phase = vis_random(app) * 6.2832f;
        p->life = 0.0f;
    }
    if (visualizer == VIS_CUSTOM && app->vistheme) {
        vistheme_start(app->vistheme, (uint32_t)(vis_random(app) * 4294967000.0f) + 1u);
        app->theme_song = 0xFFFFFFFFu; /* it begins with the song */
    }
    if (visualizer == VIS_BLOCKS)
        blocks_init(&app->blocks, (uint32_t)(vis_random(app) * 4294967000.0f) + 1u);
    if (visualizer == VIS_RAIN)
        reset_rain(app);
    if (visualizer == VIS_OKAY)
        reset_okay(app);
}

/* Aero: on a beat, the biggest bubble high enough up pops; another starts at the bottom. */
static void pop_bubble(App *app)
{
    int best = -1;
    for (int i = 0; i < 18; i++) {
        const VisParticle *p = &app->particles[i];
        if (p->y > 30.0f && p->y < 160.0f && (best < 0 || p->size > app->particles[best].size))
            best = i;
    }
    if (best < 0)
        return;
    for (int i = 18; i < 30; i++) {
        VisParticle *pop = &app->particles[i];
        if (pop->life > 0.0f)
            continue;
        VisParticle *b = &app->particles[best];
        pop->x = b->x;
        pop->y = b->y;
        pop->size = (16.0f + b->size * 42.0f) * 0.5f; /* its radius */
        pop->phase = vis_random(app) * 6.2832f;
        pop->life = 1.0f;
        b->y = 260.0f + vis_random(app) * 40.0f;
        b->x = vis_random(app) * 400.0f;
        b->size = vis_random(app);
        return;
    }
}

/*
 * Rainy Window: drops land on the glass (more when it's loud) and spread out;
 * big ones run down (one on each beat, others now and then), jerkily, taking
 * up the drops in their way, leaving beads and a wet trail behind, until they
 * reach the water along the bottom or have lost too much to keep going. Small
 * ones dry up. Nothing appears or goes at once. Particles 0..39 are the rain
 * falling outside.
 */
float app_rain_wind(const App *app)
{
    float t = app_animations(app) ? (float)app->frame / 60.0f : 0.0f;
    return 0.12f + 0.05f * sinf(t * 0.21f) + 0.02f * sinf(t * 0.53f + 1.0f);
}

static RainDrop *rain_free(App *app)
{
    for (int i = 0; i < RAIN_DROPS; i++)
        if (app->rain[i].state == RAIN_FREE)
            return &app->rain[i];
    return NULL;
}

/* A drop of radius r landing somewhere on the glass (off the bar between the panes). */
static void rain_land(App *app, RainDrop *d, float r, float shown)
{
    memset(d, 0, sizeof *d);
    d->r = r;
    do {
        d->x = RAIN_GLASS_L + r + 2.0f + vis_random(app) * (RAIN_GLASS_R - RAIN_GLASS_L - 2.0f * r - 4.0f);
    } while (d->x + r > RAIN_BAR_L - 1.0f && d->x - r < RAIN_BAR_R + 1.0f);
    d->y = RAIN_GLASS_T + r + 2.0f + vis_random(app) * (RAIN_GLASS_B - RAIN_GLASS_T - 2.0f * r - 14.0f);
    d->shown = shown;
    d->state = RAIN_SIT;
}

static void reset_rain(App *app)
{
    memset(app->rain, 0, sizeof app->rain);
    for (int i = 0; i < 50; i++) {
        float k = vis_random(app);
        rain_land(app, &app->rain[i], 2.2f + k * k * 6.5f, 1.0f);
    }
    for (int i = 0; i < 40; i++) {
        VisParticle *p = &app->particles[i];
        p->x = vis_random(app) * 430.0f;
        p->y = vis_random(app) * 220.0f;
        p->size = vis_random(app);
        p->life = 1.0f;
    }
}

static void update_rain(App *app)
{
    const Spectrum *sp = &app->spectrum;
    bool beat = sp->since_beat == 0 && sp->beat > 0.9f;
    bool started = false;
    /* New drops landing. */
    if (vis_random(app) < 0.04f + app->vis_level * 0.22f) {
        RainDrop *d = rain_free(app);
        if (d) {
            float k = vis_random(app);
            rain_land(app, d, 1.8f + k * k * 6.5f, 0.0f);
        }
    }
    for (int i = 0; i < RAIN_DROPS; i++) {
        RainDrop *d = &app->rain[i];
        if (d->state != RAIN_RUN && d->trail > 0.0f)
            d->trail = fmaxf(0.0f, d->trail - 0.005f); /* the trail dries in about three seconds */
        switch (d->state) {
        case RAIN_SIT:
            d->shown = fminf(1.0f, d->shown + 0.09f);
            if (d->r < 2.0f && vis_random(app) < 0.0012f) {
                d->state = RAIN_DRY;
            } else if (d->r > 5.0f && d->shown >= 1.0f && ((beat && !started) || vis_random(app) < 0.0008f)) {
                d->state = RAIN_RUN;
                d->vy = 0.1f;
                d->trail_top = d->trail_bottom = d->y;
                d->trail = 1.0f;
                d->since_bead = 0.0f;
                started = started || beat;
            }
            break;
        case RAIN_RUN: {
            /* Heavier drops run faster; water runs in fits and starts. */
            float target = 0.35f + (d->r - 3.0f) * 0.22f + app->vis_bass * 0.6f;
            d->vy += (target - d->vy) * 0.08f;
            float step = d->vy * (0.3f + 1.4f * vis_random(app) * vis_random(app) * 2.0f);
            d->y += step;
            d->x += (vis_random(app) - 0.5f) * 0.3f;
            d->trail_bottom = d->y;
            d->since_bead += step;
            /* It leaves beads behind, and loses a little water each time. */
            if (d->since_bead > 7.0f + vis_random(app) * 9.0f) {
                d->since_bead = 0.0f;
                RainDrop *b = rain_free(app);
                if (b) {
                    memset(b, 0, sizeof *b);
                    b->x = d->x + (vis_random(app) - 0.5f) * d->r * 0.5f;
                    b->y = d->y - d->r * 1.3f;
                    b->r = 0.6f + vis_random(app) * 0.9f;
                    b->shown = 0.6f;
                    b->state = RAIN_SIT;
                    d->r = sqrtf(fmaxf(0.0f, d->r * d->r - b->r * b->r * 0.8f));
                }
            }
            /* It takes up the drops in its way. */
            for (int k = 0; k < RAIN_DROPS; k++) {
                RainDrop *q = &app->rain[k];
                if (k == i || (q->state != RAIN_SIT && q->state != RAIN_DRY))
                    continue;
                float dx = q->x - d->x, dy = q->y - d->y, reach = d->r + q->r;
                if (dx * dx + dy * dy < reach * reach && dy > -d->r) {
                    q->state = RAIN_MERGE;
                    q->tx = d->x;
                    q->ty = d->y + 1.0f;
                    d->r = fminf(7.5f, sqrtf(d->r * d->r + q->r * q->r * 0.9f));
                }
            }
            if (d->y + d->r * 0.6f >= RAIN_GLASS_B - 2.0f) { /* into the water at the bottom */
                d->state = RAIN_GONE;
                d->trail_bottom = RAIN_GLASS_B - 2.0f;
            } else if (d->r < 2.6f) { /* too little left to keep going */
                d->state = RAIN_SIT;
            }
            break;
        }
        case RAIN_MERGE:
            d->x += (d->tx - d->x) * 0.35f;
            d->y += (d->ty - d->y) * 0.35f;
            d->shown -= 0.16f;
            if (d->shown <= 0.0f)
                d->state = RAIN_GONE;
            break;
        case RAIN_DRY:
            d->shown -= 0.01f;
            if (d->shown <= 0.0f)
                d->state = RAIN_GONE;
            break;
        case RAIN_GONE:
            d->shown = fmaxf(0.0f, d->shown - 0.1f);
            if (d->shown <= 0.0f && d->trail <= 0.0f)
                d->state = RAIN_FREE;
            break;
        default:
            break;
        }
    }
    float speed = 7.0f + app->vis_level * 5.0f, wind = app_rain_wind(app);
    for (int i = 0; i < 40; i++) {
        VisParticle *p = &app->particles[i];
        float fall = speed * (0.8f + p->size * 0.5f);
        p->y += fall;
        p->x -= fall * wind;
        if (p->y > 250.0f) {
            p->y = -50.0f - vis_random(app) * 80.0f;
            p->x = vis_random(app) * 460.0f;
            p->size = vis_random(app);
        }
    }
}

/*
 * Okay Hey: one big word at a time. With timed words it's the word being sung
 * (its pieces up to the next space); with timed lines, the line's time is
 * shared between its words; without lyrics, the title's and artist's words
 * take turns on the beats. `key` changes whenever the word does.
 */
static bool okay_copy_word(const Lyrics *l, int first, int end, char *out, size_t size)
{
    size_t n = 0;
    for (int i = first; i < end && n + 1 < size; i++) {
        int wrote = snprintf(out + n, size - n, "%s", l->words[i].text);
        if (wrote < 0)
            break;
        n = n + (size_t)wrote >= size ? size - 1 : n + (size_t)wrote;
    }
    out[n] = '\0';
    return n > 0;
}

bool app_okay_word(const App *app, char *out, size_t size, int *key)
{
    if (size == 0)
        return false;
    out[0] = '\0';
    *key = -1;
    const Lyrics *l = &app->lyrics;
    if (app_has_lyrics(app) && l->kind != LYRICS_STATIC) {
        uint32_t t = app_lyrics_time(app);
        int active = lyrics_line_at(l, t);
        if (active < 0)
            return false;
        const LyricLine *line = &l->lines[active];
        if (active + 1 < l->line_count && app->lyric_box[active + 1].gap_before && t >= line->end + 500u)
            return false;
        if (line->count <= 0)
            return false;
        /* The words: where each starts among the pieces. */
        int starts[64];
        int words = 0;
        for (int i = 0; i < line->count && words < 64; i++)
            if (i == 0 || l->words[line->first + i].space_before)
                starts[words++] = i;
        int pick = 0;
        if (l->kind == LYRICS_WORDS) {
            for (int w = 0; w < words; w++)
                if (l->words[line->first + starts[w]].begin <= t)
                    pick = w;
        } else {
            uint32_t len = line->end > line->begin ? line->end - line->begin : 0u;
            if (len == 0 && active + 1 < l->line_count && l->lines[active + 1].begin > line->begin)
                len = l->lines[active + 1].begin - line->begin;
            if (len == 0)
                len = 2000u;
            /* Leave the last word up a little longer than the others. */
            uint32_t each = len / (uint32_t)(words + 1);
            pick = each ? (int)((t - line->begin) / each) : 0;
            if (pick >= words)
                pick = words - 1;
        }
        int end = pick + 1 < words ? starts[pick + 1] : line->count;
        *key = active * 256 + pick;
        return okay_copy_word(l, line->first + starts[pick], line->first + end, out, size);
    }
    return false;  /* without synced lyrics there is no big word: only the background */
}

static void reset_okay(App *app)
{
    memset(app->okay_wave, 0, sizeof app->okay_wave);
    app->okay_head = 0;
    app->okay_key = -2;
    app->okay_word_frame = app->frame;
    app->okay_stroke = 0;
    app->okay_shake = 0.0f;
    app->okay_flash = 0.0f;
    for (int i = 0; i < VIS_PARTICLES; i++)
        app->particles[i].life = 0.0f;
}

/*
 * Each step: the waveform moves along a bar every other step, a new word gets
 * a fresh brush stroke, and a beat shakes things, throws ink splatters
 * (particles 0..7) and, on a strong one, flashes the picture inverted.
 */
static void update_okay(App *app)
{
    const Spectrum *sp = &app->spectrum;
    bool beat = sp->since_beat == 0 && sp->beat > 0.9f;
    if (app_every(app, 2)) {
        float peak = 0.0f;
        for (int i = 0; i < 64; i++)
            peak = fmaxf(peak, fabsf(sp->wave[i]));
        float v = fminf(1.0f, peak * 0.7f + sp->level * 0.5f + sp->bass * 0.2f);
        app->okay_head = (app->okay_head + 1) % OKAY_WAVE;
        app->okay_wave[app->okay_head] = v;
    }
    if (beat) {
        app->okay_shake = 1.0f;
        if (sp->bass > 0.75f && vis_random(app) < 0.35f)
            app->okay_flash = 1.0f;
        int spawn = 1 + (int)(vis_random(app) * 2.0f);
        for (int i = 0; i < 8 && spawn > 0; i++) {
            VisParticle *p = &app->particles[i];
            if (p->life > 0.0f)
                continue;
            p->x = 40.0f + vis_random(app) * 320.0f;
            p->y = 40.0f + vis_random(app) * 150.0f;
            p->size = 0.6f + vis_random(app) * 0.9f;
            p->phase = vis_random(app) * 6.2832f;
            p->vx = (float)(int)(vis_random(app) * 4.0f);  /* which splatter */
            p->life = 1.0f;
            spawn--;
        }
    }
    for (int i = 0; i < 8; i++) {
        VisParticle *p = &app->particles[i];
        if (p->life > 0.0f)
            p->life = fmaxf(0.0f, p->life - 0.012f);
    }
    char word[64];
    int key;
    app_okay_word(app, word, sizeof word, &key);
    if (key != app->okay_key) {
        app->okay_key = key;
        app->okay_word_frame = app->frame;
        app->okay_stroke = (int)(vis_random(app) * 4.0f) & 3;
    }
    app->okay_shake *= 0.86f;
    app->okay_flash = fmaxf(0.0f, app->okay_flash - 0.12f);
}

static void update_particles(App *app, int visualizer)
{
    const Spectrum *sp = &app->spectrum;
    if (visualizer == VIS_BLOCKS) {
        blocks_step(&app->blocks, app->vis_level, sp->since_beat == 0 && sp->beat > 0.9f);
        return;
    }
    if (visualizer == VIS_RAIN) {
        update_rain(app);
        return;
    }
    if (visualizer == VIS_OKAY) {
        update_okay(app);
        return;
    }
    if (visualizer == VIS_BUBBLES && sp->since_beat == 0 && sp->beat > 0.99f && vis_random(app) < 0.6f)
        pop_bubble(app);
    for (int i = 0; i < VIS_PARTICLES; i++) {
        VisParticle *p = &app->particles[i];
        p->phase += 0.03f + 0.02f * p->size;
        switch (visualizer) {
        case VIS_BUBBLES:
            if (i < 18) {
                /* Bubbles rise and sway; a little faster when the music is loud. */
                p->y -= (0.3f + 0.6f * p->size) * (1.0f + app->vis_level * 0.8f);
                p->x += sinf(p->phase) * 0.3f;
                if (p->y < -40.0f) {
                    p->y = 260.0f + vis_random(app) * 40.0f;
                    p->x = vis_random(app) * 400.0f;
                    p->size = vis_random(app);
                }
            } else if (i < 30) {
                p->life -= 0.045f; /* pops fade fast */
            } else if (i < 42) {
                /* Twinkles on the beat. */
                p->life -= 0.025f;
                if (p->life <= 0.0f && sp->beat > 0.9f && vis_random(app) < 0.3f) {
                    p->life = 1.0f;
                    p->x = vis_random(app) * 400.0f;
                    p->y = 20.0f + vis_random(app) * 140.0f;
                }
            } else if (i < 54) {
                /* Soft lights drift across. */
                p->x += 0.1f + 0.15f * p->size;
                p->y += sinf(p->phase * 0.5f) * 0.15f;
                if (p->x > 440.0f)
                    p->x = -40.0f;
            }
            break;
        case VIS_SPECTRUM:
            if (i < 64) {
                /* Specks of dust at three depths, the nearest fastest; the bass pushes them along. */
                float depth = p->size < 0.55f ? 0.35f : (p->size < 0.88f ? 0.8f : 1.6f);
                p->x += depth * (0.35f + app->vis_bass * 2.6f + sp->beat * 1.2f);
                p->y += sinf(p->phase * 0.7f) * 0.12f * depth - 0.05f * depth;
                if (p->x > 410.0f || p->y < -10.0f) {
                    p->x = -8.0f - vis_random(app) * 30.0f;
                    p->y = vis_random(app) * 240.0f;
                }
            } else {
                /* Smoke rolls slowly along the bottom. */
                p->x += sinf(p->phase * 0.15f) * 0.3f + 0.08f;
                if (p->x > 560.0f)
                    p->x = -160.0f;
            }
            break;
        case VIS_3DS:
            if (i < 40) {
                /* Squares float up slowly, the nearer (bigger) ones faster. */
                p->y -= (0.1f + 0.3f * p->size) * (1.0f + app->vis_level * 0.6f);
                p->x += 0.04f + 0.06f * p->size;
                if (p->y < -30.0f || p->x > 430.0f) {
                    p->y = 250.0f + vis_random(app) * 30.0f;
                    p->x = vis_random(app) * 420.0f - 20.0f;
                    p->size = vis_random(app);
                }
            }
            break;
        case VIS_GALAXY:
            if (i >= 64) {
                /*
                 * Hot spots in the black hole's disc: x is their angle, y their distance out (in the
                 * disc's own units, 0.55 to 1.9). Nearer ones go round faster, as orbits do; they drift
                 * slowly inward and new ones appear at the outside.
                 */
                if (p->y < 0.5f || p->y > 2.0f) {
                    p->y = 0.6f + vis_random(app) * 1.3f;
                    p->x = vis_random(app) * 6.2832f;
                }
                float r = p->y;
                p->x -= 0.004f / (r * sqrtf(r)) * (1.0f + app->vis_level * 0.6f);
                p->y -= 0.0004f + 0.0006f * app->vis_level;
                if (p->x < 0.0f)
                    p->x += 6.2832f;
                if (p->y < 0.55f) {
                    p->y = 1.6f + vis_random(app) * 0.3f;
                    p->x = vis_random(app) * 6.2832f;
                    p->size = vis_random(app);
                }
            } else if (i >= 56) {
                /* Now and then on a beat, a star flares. */
                p->life -= 0.015f;
                if (p->life <= 0.0f && sp->beat > 0.9f && vis_random(app) < 0.2f) {
                    p->life = 1.0f;
                    p->x = vis_random(app) * 400.0f;
                    p->y = vis_random(app) * 240.0f;
                }
            }
            break;
        case VIS_PIXEL:
            /* Stars (or clouds) drifting left, the nearer ones faster; i < 16 are the bars' peak blocks. */
            if (i < 16) {
                float bar = (app->vis_bars[i * 2] + app->vis_bars[i * 2 + 1]) * 0.5f;
                p->life -= 0.01f;
                if (bar > p->life)
                    p->life = bar;
            } else {
                p->x -= 0.1f + 0.4f * p->size;
                if (p->x < -40.0f) {
                    p->x = 440.0f;
                    p->y = vis_random(app) * 240.0f;
                }
            }
            break;
        case VIS_CAT:
            /* Sparkles that pop up on beats and fade. */
            if (i < 10) {
                p->life -= 0.02f;
                if (p->life <= 0.0f && sp->beat > 0.9f && vis_random(app) < 0.25f) {
                    p->life = 1.0f;
                    p->x = 20.0f + vis_random(app) * 360.0f;
                    p->y = 30.0f + vis_random(app) * 150.0f;
                }
            }
            break;
        case VIS_AMP:
            /* The analyser's peak marks: pushed up by their bar, then falling slowly. */
            if (i < VIS_BARS) {
                p->life -= 0.008f;
                if (app->vis_bars[i] > p->life)
                    p->life = app->vis_bars[i];
            }
            break;
        case VIS_VINYL:
        case VIS_FLOW:
            /* Motes of light float up. */
            p->y -= (0.15f + 0.35f * p->size) * (1.0f + sp->level);
            p->x += sinf(p->phase) * 0.2f;
            if (p->y < -10.0f) {
                p->y = 250.0f;
                p->x = vis_random(app) * 400.0f;
            }
            break;
        case VIS_AURORA:
        case VIS_DISC:
        case VIS_VAPOR:
        case VIS_MOVIE:
            if (i < 48) {
                /* Stars twinkle in place (p->phase); a few drift. */
                p->x -= 0.02f + 0.05f * p->size;
                if (p->x < -4.0f)
                    p->x = 404.0f;
            } else {
                /* Glints on beats. */
                p->life -= 0.025f;
                if (p->life <= 0.0f && sp->beat > 0.9f && vis_random(app) < 0.3f) {
                    p->life = 1.0f;
                    p->x = vis_random(app) * 400.0f;
                    p->y = 10.0f + vis_random(app) * 150.0f;
                }
            }
            break;
        default:
            break;
        }
    }
}

/* Nostalgic: a new shape of the music every other frame; the old ones zoom out as they fade. */
static void update_trail(App *app, unsigned frame)
{
    const Spectrum *sp = &app->spectrum;
    if (frame % 2)
        return;
    const VisTrail *last = &app->trail[app->trail_head];
    int head = (app->trail_head + 1) % VIS_TRAIL;
    VisTrail *t = &app->trail[head];
    for (int j = 0; j < VIS_TRAIL_POINTS; j++) {
        /* Mirrored halves, three bands to a point: the shape is symmetrical, bass at the sides. */
        int half = j < VIS_TRAIL_POINTS / 2 ? j : VIS_TRAIL_POINTS - 1 - j;
        int b = half * SPECTRUM_BANDS / (VIS_TRAIL_POINTS / 2);
        float v = (sp->bands[b] + sp->bands[b + 1 < SPECTRUM_BANDS ? b + 1 : b] +
                   sp->bands[b + 2 < SPECTRUM_BANDS ? b + 2 : b]) / 3.0f;
        t->radius[j] = 14.0f + v * 52.0f + sp->bass * 12.0f;
    }
    t->angle = last->angle + 0.035f + sp->level * 0.06f + sp->beat * 0.12f;
    t->hue = last->hue + 0.006f + sp->beat * 0.05f;
    if (t->hue >= 1.0f)
        t->hue -= 1.0f;
    app->trail_head = head;
}

/*
 * Values that follow the music more calmly than the raw analysis: the bass and
 * loudness, Spectrum's bars (rising quickly, settling slowly, each blended with
 * its neighbours), how far the grids have run, and which tile is outlined.
 */
static void smooth_music(App *app)
{
    const Spectrum *sp = &app->spectrum;
    app->vis_bass += (sp->bass - app->vis_bass) * (sp->bass > app->vis_bass ? 0.18f : 0.06f);
    app->vis_level += (sp->level - app->vis_level) * (sp->level > app->vis_level ? 0.18f : 0.06f);
    float raw[VIS_BARS];
    for (int b = 0; b < VIS_BARS; b++) {
        /* Skip the lowest band (mostly rumble), then spread the rest across the bars. */
        float pos = 1.0f + (float)b * (float)(SPECTRUM_BANDS - 2) / (float)(VIS_BARS - 1);
        int k = (int)pos;
        float f = pos - (float)k;
        float next = k + 1 < SPECTRUM_BANDS ? sp->bands[k + 1] : sp->bands[k];
        raw[b] = sp->bands[k] * (1.0f - f) + next * f;
    }
    for (int b = 0; b < VIS_BARS; b++) {
        float left = raw[b > 0 ? b - 1 : b], right = raw[b + 1 < VIS_BARS ? b + 1 : b];
        float target = raw[b] * 0.5f + (left + right) * 0.25f;
        float v = app->vis_bars[b];
        app->vis_bars[b] = v + (target - v) * (target > v ? 0.45f : 0.1f);
    }
    app->vis_travel += 0.004f + app->vis_level * 0.012f;
    if (app->vis_travel > 1000.0f)
        app->vis_travel -= 1000.0f;
    app->vis_tile_glow *= 0.93f;
    if (sp->since_beat == 0 && sp->beat > 0.99f) {
        app->vis_tile = (app->vis_tile + 1 + (int)(vis_random(app) * 3.0f)) % 8;
        app->vis_tile_glow = 1.0f;
    }
}

/* Feeds the visualizers: the music heard right now, analysed, and the particles moved. */
static void update_visual(App *app)
{
    int visualizer = app_visualizer(app);
    bool reactive = visualizer >= VIS_NOSTALGIC && visualizer != VIS_SIMPLE; /* Simple stays still */
    if (!reactive) {
        spectrum_decay(&app->spectrum);
        for (int step = 0; step < app->frame_steps || step == 0; step++)
            smooth_music(app);
        return;
    }
    static int16_t samples[SPECTRUM_SIZE];
    int rate = 44100;
    int got = app_is_playing(app) && app->audio_ok ? audio_get_samples(samples, SPECTRUM_SIZE, &rate) : 0;
    if (got > SPECTRUM_SIZE / 4)
        spectrum_update(&app->spectrum, samples, got, rate);
    else
        spectrum_decay(&app->spectrum);
    if (app->particles_for != visualizer)
        reset_particles(app, visualizer);
    /* One step for each 60th of a second gone by, so motion keeps its speed when frames are slow. */
    for (int step = 0; step < app->frame_steps || step == 0; step++) {
        smooth_music(app);
        if (visualizer == VIS_CUSTOM)
            step_theme(app, step == 0);
        else if (app->settings.animations)
            update_particles(app, visualizer);
        if (visualizer == VIS_NOSTALGIC)
            update_trail(app, app->frame - (unsigned)step); /* follows the music, so it moves even with animations off */
    }
}

/*
 * The picker's order, by style, a row each: the song, its lyrics and cover;
 * the music and lyrics up close (record player, lyric videos); light shows
 * (bars, aurora, space); soft scenes (a cat, bubbles, rain on a window); dreamy
 * ones (a vaporwave sunset, shapes zooming out, 2000s glow); games and a
 * terminal; desktop players and consoles of the 2000s; a handheld and Simple.
 * Classic comes first and Simple last, then the SD card's themes by name.
 */
static const int k_vis_order[VIS_COUNT] = {
    VIS_CLASSIC,  VIS_LYRICS,    VIS_FLOW,
    VIS_VINYL,    VIS_MOVIE,     VIS_OKAY,
    VIS_SPECTRUM, VIS_AURORA,    VIS_GALAXY,
    VIS_CAT,      VIS_BUBBLES,   VIS_RAIN,
    VIS_VAPOR,    VIS_NOSTALGIC, VIS_DISC,
    VIS_PIXEL,    VIS_BLOCKS,    VIS_TERMINAL,
    VIS_AMP,      VIS_MEDIA,     VIS_WII,
    VIS_3DS,      VIS_SIMPLE,    /* Simple always last */
};

int app_vis_count(const App *app)
{
    return VIS_COUNT + app->theme_count;
}

int app_vis_at(const App *app, int slot)
{
    if (slot >= VIS_COUNT && slot < app_vis_count(app))
        return VIS_CUSTOM + slot - VIS_COUNT;
    return slot >= 0 && slot < VIS_COUNT ? k_vis_order[slot] : VIS_CLASSIC;
}

/* What is chosen, as app_vis_at gives it. A theme that is no longer there leaves the lyrics. */
int app_chosen_visualizer(const App *app)
{
    if (app->settings.visualizer != VIS_CUSTOM)
        return app->settings.visualizer;
    int i = theme_index(app, app->settings.vis_theme);
    return i >= 0 ? VIS_CUSTOM + i : VIS_LYRICS;
}

bool app_vis_chosen(const App *app, int which)
{
    return which == app_chosen_visualizer(app);
}

static int vis_chosen_slot(const App *app)
{
    int which = app_chosen_visualizer(app);
    for (int i = 0; i < app_vis_count(app); i++)
        if (app_vis_at(app, i) == which)
            return i;
    return 0;
}

/* ---- Themes from the SD card ---- */

static int by_theme_name(const void *a, const void *b)
{
    const ThemeEntry *x = a, *y = b;
    int d = strcasecmp(x->name, y->name);
    return d ? d : strcmp(x->folder, y->folder);
}

/* The folders in THEMES_DIR with a theme in them (at launch). */
static void find_themes(App *app)
{
    static char previews[UI_THEME_PREVIEWS][64];
    app->theme_count = 0;
    DIR *dir = opendir(THEMES_DIR);
    if (!dir)
        return;
    struct dirent *entry;
    char previews_of[UI_THEME_PREVIEWS][VIS_THEME_FOLDER];
    while (app->theme_count < UI_THEME_PREVIEWS && (entry = readdir(dir)) != NULL) {
        ThemeEntry *e = &app->themes[app->theme_count];
        char path[256];
        if (entry->d_name[0] == '.' || strlen(entry->d_name) >= sizeof e->folder)
            continue;
        snprintf(path, sizeof path, THEMES_DIR "/%s", entry->d_name);
        if (!vistheme_peek(path, e->name, sizeof e->name, previews[app->theme_count], sizeof previews[0]))
            continue;
        copy_text(e->folder, sizeof e->folder, entry->d_name);
        if (!e->name[0])
            copy_text(e->name, sizeof e->name, entry->d_name);
        copy_text(previews_of[app->theme_count], sizeof previews_of[0], e->folder);
        app->theme_count++;
    }
    closedir(dir);
    int count = app->theme_count;
    qsort(app->themes, (size_t)count, sizeof app->themes[0], by_theme_name);
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < count; k++) {
            if (strcmp(previews_of[k], app->themes[i].folder) != 0)
                continue;
            char path[256] = "";
            app->themes[i].preview = previews[k][0] != '\0';
            if (app->themes[i].preview)
                snprintf(path, sizeof path, THEMES_DIR "/%.63s/%.63s", app->themes[i].folder, previews[k]);
            ui_picture_file((UiSprite)(UI_SPRITE_PREVIEW + i), path, 128, false);
        }
    }
}

static void theme_load_job(void *arg)
{
    App *app = arg;
    char path[256];
    snprintf(path, sizeof path, THEMES_DIR "/%s", app->theme_load.folder);
    app->theme_load.theme = vistheme_load(path, app->theme_load.error, sizeof app->theme_load.error);
}

static void drop_theme(App *app)
{
    if (app->vistheme)
        for (int i = 0; i < UI_THEME_PICTURES; i++)
            ui_picture_file((UiSprite)(UI_SPRITE_THEME + i), "", 0, false);
    vistheme_free(app->vistheme);
    app->vistheme = NULL;
    app->theme_folder[0] = '\0';
    app->theme_failed = false;
}

static void take_theme(App *app)
{
    app->theme_load.active = false;
    drop_theme(app);
    VisTheme *t = app->theme_load.theme;
    app->theme_load.theme = NULL;
    copy_text(app->theme_folder, sizeof app->theme_folder, app->theme_load.folder);
    app->theme_generation++;
    app->theme_warned = false;
    app->dirty = true;
    if (!t) {
        app->theme_failed = true;
        char text[VT_ERROR_MAX + 40];
        snprintf(text, sizeof text, T("This theme has a problem. %s."), app->theme_load.error);
        show_toast(app, TOAST_ERROR, text);
        return;
    }
    app->vistheme = t;
    app->particles_for = -1; /* start it */
    for (int i = 0; i < vistheme_picture_count(t); i++) {
        const VtPicture *p = vistheme_picture(t, i);
        char path[256];
        snprintf(path, sizeof path, THEMES_DIR "/%s/%s", app->theme_folder, p->file);
        ui_picture_file((UiSprite)(UI_SPRITE_THEME + i), path, vistheme_texture_size(p->w, p->h), p->sharp);
    }
}

/* Reads the chosen theme in the background, and lets the last one go. */
static void update_theme(App *app)
{
    if (app->theme_load.active) {
        if (files_busy())
            return;
        take_theme(app);
    }
    bool wanted = app->settings.visualizer == VIS_CUSTOM && theme_index(app, app->settings.vis_theme) >= 0;
    if (!wanted) {
        if (app->vistheme || app->theme_folder[0])
            drop_theme(app);
        return;
    }
    if (strcmp(app->theme_folder, app->settings.vis_theme) == 0) {
        if (app->vistheme && !app->theme_warned && vistheme_too_heavy(app->vistheme)) {
            app->theme_warned = true;
            show_toast(app, TOAST_INFO, "This theme asks for more than the 3DS can work out: some of it is left out.");
        }
        return;
    }
    if (files_busy())
        return; /* tried again on the next frame */
    drop_theme(app); /* not the last one while this one is read */
    copy_text(app->theme_load.folder, sizeof app->theme_load.folder, app->settings.vis_theme);
    app->theme_load.theme = NULL;
    app->theme_load.active = files_start(theme_load_job, app);
    if (!app->theme_load.active) { /* no thread: read it here */
        theme_load_job(app);
        take_theme(app);
    }
}

/* Which song is playing, as a number (0: none). */
static uint32_t song_number(const App *app)
{
    const PlayerTrack *track = player_current(&app->player);
    return track ? (uint32_t)hash_text(track->path) | 1u : 0u;
}

/* A new song, or the same one starting over (repeat, or back to 0): themes can begin again with it. */
static bool song_started(App *app)
{
    uint32_t song = song_number(app), pos = app_position_ms(app);
    bool started = song != app->theme_song || (pos + 1500u < app->theme_pos && pos < 1000u);
    app->theme_song = song;
    app->theme_pos = pos;
    return started;
}

static void step_theme(App *app, bool first)
{
    if (!app->vistheme)
        return;
    VtMusic music;
    vis_music(app, &music);
    music.on_beat = music.on_beat && first;
    music.new_song = first && song_started(app);
    vistheme_step(app->vistheme, &music);
}

static float vis_highlight_x(int slot)
{
    return (float)(slot % VIS_COLS) * (VIS_TILE_W + VIS_GRID_GAP);
}

static float vis_highlight_y(int slot)
{
    return (float)(slot / VIS_COLS * VIS_ROW_H);
}

UiRect app_vis_tile_rect(const App *app, int index)
{
    int col = index % VIS_COLS, row = index / VIS_COLS;
    return (UiRect){ VIS_GRID_X + (float)col * (VIS_TILE_W + VIS_GRID_GAP),
                     VIS_LIST_Y + (VIS_ROW_H - VIS_TILE_H) * 0.5f + (float)row * VIS_ROW_H - app->vis_list.scroll,
                     VIS_TILE_W, VIS_TILE_H };
}

UiRect app_vis_theme_rect(int mode)
{
    return (UiRect){ 212.0f + (float)mode * 48.0f, LIST_Y + 3.0f, 48.0f, 22.0f };
}

static void select_visualizer_tile(App *app, int index)
{
    if (index < 0)
        index = 0;
    if (index >= app_vis_count(app))
        index = app_vis_count(app) - 1;
    app->vis_selected = index;
    listview_select(&app->vis_list, index / VIS_COLS);
}

static void set_theme(App *app, ThemeMode mode);

/* The picker: every visualizer as a little preview, three to a row, over the lower screen. */
static void open_visualizer_picker(App *app)
{
    app->button_flash[BTN_LYRICS] = FLASH_FRAMES;
    app->vis_open = true;
    app->perf_picker_ms = osGetTime();
    perf_watch(app, PERF_PICKER, 3000);
    app->vis_selected = vis_chosen_slot(app);
    listview_reset(&app->vis_list, (app_vis_count(app) + VIS_COLS - 1) / VIS_COLS, app->vis_selected / VIS_COLS);
    app->anim.vis_highlight = vis_highlight_x(app->vis_selected);
    app->anim.vis_highlight_y = vis_highlight_y(app->vis_selected);
    cancel_touch(app);
}

static void close_visualizer_picker(App *app)
{
    if (!app->vis_open)
        return;
    app->vis_open = false;
    app->perf_picker_ms = 0;
    if (app->touch_in_vis)
        listview_touch_cancel(&app->vis_list);
    app->touch_in_vis = false;
}

/* Shows the visualizer at once on the upper screen; the picker stays open so others can be tried (B or Back closes it). */
static void choose_visualizer(App *app, int visualizer)
{
    int theme = visualizer - VIS_CUSTOM;
    if (visualizer == app_chosen_visualizer(app)) {
        if (theme >= 0 && theme_unusable(app))
            app->theme_folder[0] = '\0'; /* tried again: it says what is wrong */
        return;
    }
    if (theme >= 0) {
        if (theme >= app->theme_count)
            return;
        copy_text(app->settings.vis_theme, sizeof app->settings.vis_theme, app->themes[theme].folder);
        visualizer = VIS_CUSTOM;
    }
    app->settings.visualizer = visualizer;
    app->settings_dirty = true; /* remembered, saved when Now Playing closes */
    app->anim.visual = app->settings.animations ? 0.0f : 1.0f;
    if (visualizer == VIS_LYRICS && !app_has_lyrics(app))
        show_toast(app, TOAST_INFO, "This song has no lyrics: hold A on it in a list to find some online.");
}

/* START leaves for the Homebrew Launcher. On the Home Menu, HOME does that, and START is too easily pressed. */
static void press_start(App *app)
{
    if (updater_is_title())
        show_toast(app, TOAST_INFO, "Press HOME to go to the HOME Menu.");
    else
        app->quit = true;
}

static void handle_vis_keys(App *app, const AppInput *in)
{
    if (in->down & KEY_START) {
        press_start(app);
        return;
    }
    if (in->down & KEY_SELECT) {
        open_settings(app);
        return;
    }
    if (in->down & KEY_B) {
        close_visualizer_picker(app);
        return;
    }
    if (!app->touch_in_vis) {
        int up = repeat_key(in, KEY_UP, &app->hold_up);
        int down = repeat_key(in, KEY_DOWN, &app->hold_down);
        int left = repeat_key(in, KEY_LEFT, &app->hold_left);
        int right = repeat_key(in, KEY_RIGHT, &app->hold_right);
        int sel = app->vis_selected;
        if (up && !down && sel >= VIS_COLS)
            select_visualizer_tile(app, sel - VIS_COLS);
        else if (down && !up && sel + VIS_COLS < app_vis_count(app))
            select_visualizer_tile(app, sel + VIS_COLS);
        else if (down && !up && sel / VIS_COLS < (app_vis_count(app) - 1) / VIS_COLS)
            select_visualizer_tile(app, app_vis_count(app) - 1); /* a short last row: down still gets there */
        else if (left && !right && sel > 0)
            select_visualizer_tile(app, sel - 1);
        else if (right && !left && sel + 1 < app_vis_count(app))
            select_visualizer_tile(app, sel + 1);
    }
    if (in->down & KEY_A)
        choose_visualizer(app, app_vis_at(app, app->vis_selected));
    if (in->down & KEY_Y) /* every style has a light and a dark look: try both */
        set_theme(app, app->settings.theme == THEME_DARK ? THEME_LIGHT : THEME_DARK);
    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
}

uint32_t app_lyrics_time(const App *app)
{
    return app_position_ms(app) + LYRIC_LEAD_MS;
}

static void free_lyrics(App *app)
{
    lyrics_free(&app->lyrics);
    free(app->lyric_pos);
    free(app->lyric_box);
    app->lyric_pos = NULL;
    app->lyric_box = NULL;
    app->lyrics_height = 0.0f;
}

/* Places a run of word pieces in rows of LYRIC_WIDTH; returns the number of rows. */
static int layout_words(App *app, int first, int count, float scale, float row_h, float y0, bool right)
{
    const Lyrics *l = &app->lyrics;
    float space = ui_text_measure(" ", scale);
    float x = 0.0f;
    int row = 0;
    int row_start = first;
    int i = first;
    while (i < first + count) {
        /* A unit: pieces with no space between them wrap together ("o-" + "nly"). */
        int end = i + 1;
        float unit = ui_text_measure(l->words[i].text, scale);
        while (end < first + count && !l->words[end].space_before)
            unit += ui_text_measure(l->words[end++].text, scale);
        float gap = (i > row_start && l->words[i].space_before) ? space : 0.0f;
        if (x > 0.0f && x + gap + unit > LYRIC_WIDTH) {
            /* Next row; a right-hand singer's row is pushed to the right edge. */
            if (right)
                for (int k = row_start; k < i; k++)
                    app->lyric_pos[k].x += LYRIC_WIDTH - x;
            row++;
            row_start = i;
            x = 0.0f;
            gap = 0.0f;
        }
        x += gap;
        for (int k = i; k < end; k++) {
            app->lyric_pos[k].x = x;
            app->lyric_pos[k].y = y0 + (float)row * row_h;
            x += ui_text_measure(l->words[k].text, scale);
        }
        i = end;
    }
    if (right)
        for (int k = row_start; k < first + count; k++)
            app->lyric_pos[k].x += LYRIC_WIDTH - x;
    return count > 0 ? row + 1 : 0;
}

static void layout_lyrics(App *app)
{
    const Lyrics *l = &app->lyrics;
    app->lyric_pos = calloc((size_t)(l->word_count ? l->word_count : 1), sizeof *app->lyric_pos);
    app->lyric_box = calloc((size_t)(l->line_count ? l->line_count : 1), sizeof *app->lyric_box);
    if (!app->lyric_pos || !app->lyric_box) {
        free_lyrics(app);
        return;
    }
    bool timed = l->kind == LYRICS_LINES || l->kind == LYRICS_WORDS;
    float row_h = ui_line_height(LYRIC_SCALE) * 1.02f;
    float bg_row_h = ui_line_height(LYRIC_BG_SCALE) * 1.05f;
    float y = 0.0f;
    for (int i = 0; i < l->line_count; i++) {
        const LyricLine *line = &l->lines[i];
        LyricBox *box = &app->lyric_box[i];
        uint32_t previous_end = i > 0 ? l->lines[i - 1].end : 0;
        box->gap_before = timed && line->begin >= previous_end + LYRIC_GAP_MS;
        if (box->gap_before)
            y += LYRIC_DOTS_H;
        box->top = y;
        int rows = layout_words(app, line->first, line->count, LYRIC_SCALE, row_h, 0.0f, line->right);
        float h = (float)rows * row_h;
        if (line->bg_count > 0) {
            int bg_rows = layout_words(app, line->bg_first, line->bg_count, LYRIC_BG_SCALE, bg_row_h, h, line->right);
            h += (float)bg_rows * bg_row_h;
        }
        if (rows == 0 && line->bg_count == 0)
            h = row_h * 0.5f; /* a blank line between verses */
        box->height = h;
        y += h + LYRIC_LINE_GAP;
    }
    app->lyrics_height = y;
}

/* Looks for the playing song's lyrics when the song changes. */
static void lyrics_load_job(void *arg)
{
    App *app = arg;
    app->lyrics_load.ok = lyrics_load_for(&app->lyrics_load.lyrics, app->lyrics_load.path, NULL, 0);
}

/* Lyrics that were read become the shown ones, laid out. */
static void take_lyrics(App *app)
{
    app->lyrics_load.active = false;
    if (!app->lyrics_load.ok)
        return;
    if (strcmp(app->lyrics_load.path, app->lyrics_song) != 0) {
        lyrics_free(&app->lyrics_load.lyrics); /* the song changed meanwhile */
        return;
    }
    free_lyrics(app);
    app->lyrics = app->lyrics_load.lyrics;
    lyrics_init(&app->lyrics_load.lyrics);
    layout_lyrics(app);
    app->lyrics_manual = false;
    app->anim.lyrics_scroll = app_lyrics_target(app); /* start in place, not scrolling from elsewhere */
}

/* Reads the playing song's lyrics in the background whenever the song changes. */
static void update_lyrics(App *app)
{
    if (app->lyrics_load.active) {
        if (files_busy())
            return;
        take_lyrics(app);
    }
    const PlayerTrack *track = player_current(&app->player);
    const char *want = track ? track->path : "";
    if (strcmp(want, app->lyrics_song) == 0)
        return;
    free_lyrics(app); /* never the last song's */
    app->lyrics_manual = false;
    app->lyrics_song[0] = '\0';
    if (!want[0] || files_busy())
        return; /* a save is being written: tried again on the next frame */
    copy_text(app->lyrics_song, sizeof app->lyrics_song, want);
    copy_text(app->lyrics_load.path, sizeof app->lyrics_load.path, want);
    app->lyrics_load.ok = false;
    app->lyrics_load.active = files_start(lyrics_load_job, app);
    if (!app->lyrics_load.active) { /* no thread: read them here */
        lyrics_load_job(app);
        take_lyrics(app);
    }
}

/* Scrolls the lyrics by hand to `y` (clamped); timed lyrics follow the song again after a while. */
static void scroll_lyrics_to(App *app, float y)
{
    if (!app->lyrics_manual) {
        app->lyrics_manual = true;
        app->lyrics_manual_y = app->anim.lyrics_scroll;
    }
    float max = lyrics_manual_limit(app);
    app->lyrics_manual_y = y < -20.0f ? -20.0f : (y > max ? max : y);
    app->lyrics_manual_ms = app->now_ms;
}

/*
 * Lyrics on the upper screen can be read at your own pace: the C-Stick scrolls
 * them (New 3DS models), and on any model a drag
 * up or down on the Now Playing screen does. Timed lyrics go back to the
 * line being sung LYRIC_MANUAL_MS after the last scroll; plain lyrics stay
 * where they were put until the song changes.
 */
static void update_lyrics_scroll(App *app, const AppInput *in)
{
    if (!app_lyrics_shown(app) || app->menu_open || app->help_open) {
        app->lyrics_manual = app->lyrics_manual && app->lyrics.kind == LYRICS_STATIC;
        return;
    }
    float from = app->lyrics_manual ? app->lyrics_manual_y : app->anim.lyrics_scroll;
    const float page = (LYRIC_AREA_BOTTOM - LYRIC_AREA_TOP) * 0.75f;
    (void)page;
    if (in->held & KEY_CSTICK_UP)
        scroll_lyrics_to(app, from - 5.0f);
    else if (in->held & KEY_CSTICK_DOWN)
        scroll_lyrics_to(app, from + 5.0f);
    if (app->lyrics_manual && app->lyrics.kind != LYRICS_STATIC && !app->touch_lyrics_drag &&
        app->now_ms - app->lyrics_manual_ms > LYRIC_MANUAL_MS)
        app->lyrics_manual = false;
}

/* How far the lyrics can be scrolled by hand: from the first line to the last near the top. */
static float lyrics_manual_limit(const App *app)
{
    float max = app->lyrics_height - (LYRIC_AREA_BOTTOM - LYRIC_AREA_TOP) * 0.5f;
    return max > 0.0f ? max : 0.0f;
}

float app_lyrics_target(const App *app)
{
    const Lyrics *l = &app->lyrics;
    if (!app->lyric_box || l->line_count == 0)
        return 0.0f;
    if (app->lyrics_manual)
        return app->lyrics_manual_y;
    const float area = LYRIC_AREA_BOTTOM - LYRIC_AREA_TOP;
    if (l->kind == LYRICS_STATIC) {
        /* No times: follow the song's progress through the text. */
        uint32_t duration = app_duration_ms(app);
        float progress = duration ? (float)app_position_ms(app) / (float)duration : 0.0f;
        float range = app->lyrics_height - area;
        return range > 0.0f ? progress * range : 0.0f;
    }
    uint32_t t = app_lyrics_time(app);
    int active = lyrics_line_at(l, t);
    int focus = active < 0 ? 0 : active;
    /* During an instrumental break, move on to the dots of the line that follows. */
    if (active >= 0 && t >= l->lines[active].end && active + 1 < l->line_count && app->lyric_box[active + 1].gap_before)
        focus = active + 1;
    const LyricBox *box = &app->lyric_box[focus];
    float top = box->top - (box->gap_before && (active < focus || active < 0) ? LYRIC_DOTS_H : 0.0f);
    return top - LYRIC_ANCHOR;
}

/* ---- Online lyrics --------------------------------------------------------------------------- */

static void lyrics_job_run(void *arg)
{
    App *app = arg;
    bool has = lyrics_file_for(app->lyrics_job.path, NULL, 0);
    if (has && (app->lyrics_job.batch || (app->lyrics_job.replace &&
                                          !lrclib_downloaded(LYRICS_INDEX_FILE, app->lyrics_job.path, NULL, 0)))) {
        app->lyrics_job.result = -1; /* it has lyrics already (the listener's own are never replaced) */
        return;
    }
    if (app->lyrics_job.read_tags) {
        TrackTags tags;
        if (tags_read(app->lyrics_job.path, app->lyrics_job.format, &tags)) {
            if (tags.title[0])
                copy_text(app->lyrics_job.title, sizeof app->lyrics_job.title, tags.title);
            copy_text(app->lyrics_job.artist, sizeof app->lyrics_job.artist, tags.artist);
            copy_text(app->lyrics_job.album, sizeof app->lyrics_job.album, tags.album);
        }
    }
    if (app->lyrics_job.duration_ms == 0) {
        /* The song's length makes the match much better: read it from the file. */
        DecoderError error;
        Decoder *d = decoder_open(app->lyrics_job.path, app->lyrics_job.format, &error);
        if (d) {
            DecoderInfo info = decoder_info(d);
            if (info.sample_rate && info.total_frames)
                app->lyrics_job.duration_ms = (uint32_t)(info.total_frames * 1000u / info.sample_rate);
            decoder_close(d);
        }
    }
    LrclibSong song = { app->lyrics_job.path, app->lyrics_job.artist, app->lyrics_job.title, app->lyrics_job.album,
                        app->lyrics_job.duration_ms };
    LyricsFound found = LYRICS_FOUND_NONE;
    app->lyrics_job.result = (int)lrclib_download(&song, net_fetch, NULL, LYRICS_INDEX_FILE, &found, NULL, 0);
    app->lyrics_job.found = (int)found;
}

/* The worker is free for a lyrics job (covers and saving details come first). */
static bool worker_free_for_lyrics(const App *app)
{
    return !app->lyrics_job.active && !app->tag_job.active && !app->cover_job.active && !worker_busy();
}

/* Starts looking up one song: a library track, or (track < 0) a file the library doesn't know yet. */
static bool start_lyrics_job_for(App *app, const char *path, int track, bool batch, bool replace)
{
    copy_text(app->lyrics_job.path, sizeof app->lyrics_job.path, path);
    app->lyrics_job.read_tags = track < 0;
    if (track >= 0) {
        const LibraryTrack *t = &app->library.tracks[track];
        copy_text(app->lyrics_job.artist, sizeof app->lyrics_job.artist, t->artist);
        copy_text(app->lyrics_job.title, sizeof app->lyrics_job.title, t->title);
        TrackTags tags;
        library_track_tags(&app->library, track, &tags);
        copy_text(app->lyrics_job.album, sizeof app->lyrics_job.album, tags.album); /* the real album, not a folder name */
        app->lyrics_job.format = t->format;
    } else {
        /* Until the tags are read: the file name as the title. */
        copy_text(app->lyrics_job.title, sizeof app->lyrics_job.title, path_basename(path));
        char *dot = strrchr(app->lyrics_job.title, '.');
        if (dot)
            *dot = '\0';
        app->lyrics_job.artist[0] = '\0';
        app->lyrics_job.album[0] = '\0';
        app->lyrics_job.format = format_from_filename(path);
    }
    app->lyrics_job.duration_ms = player_is_current(&app->player, path) ? app_duration_ms(app) : 0;
    app->lyrics_job.batch = batch;
    app->lyrics_job.replace = replace;
    app->lyrics_job.result = LRCLIB_NETWORK;
    app->lyrics_job.found = LYRICS_FOUND_NONE;
    app->lyrics_job.active = worker_start(lyrics_job_run, app);
    return app->lyrics_job.active;
}

static bool start_lyrics_job(App *app, int track, bool batch)
{
    return start_lyrics_job_for(app, app->library.tracks[track].path, track, batch, false);
}

/* Network checks shared by one song and the whole library. */
static bool lyrics_online_ready(App *app)
{
    if (!net_https_available()) {
        show_toast(app, TOAST_WARNING, "This build can't go online yet: it needs devkitPro's curl (see the setup guide).");
        return false;
    }
    if (!net_wifi_connected()) {
        show_toast(app, TOAST_WARNING, "Connect the 3DS to Wi-Fi first (System Settings > Internet Settings).");
        return false;
    }
    if (!net_acquire()) {
        show_toast(app, TOAST_ERROR, "The 3DS's network service didn't start. Try again.");
        return false;
    }
    return true;
}

static void find_lyrics(App *app)
{
    int track = menu_library_song(app);
    close_menu(app);
    if (track < 0 || offline_blocks(app))
        return;
    if (app->lyrics_job.active || app->lyrics_batch.running) {
        show_toast(app, TOAST_INFO, "Lyrics are already being downloaded. Try again in a moment.");
        return;
    }
    if (app->tag_job.active) {
        show_toast(app, TOAST_INFO, "Still saving a song's details. Try again in a moment.");
        return;
    }
    if (!lyrics_online_ready(app))
        return;
    if (app->cover_job.active) {
        worker_wait(); /* a cover being decoded: done in a moment, and loaded again afterwards */
        app->cover_job.active = false;
        app->cover_path[0] = '\0';
    } else if (app->home_cover_job.active) {
        worker_wait(); /* one of Home's covers */
    }
    if (!start_lyrics_job(app, track, false)) {
        net_release();
        show_toast(app, TOAST_ERROR, "Couldn't start the download.");
        return;
    }
    show_toast(app, TOAST_INFO, "Looking for lyrics online (LRCLIB)...");
}

static void delete_lyrics(App *app)
{
    int track = menu_library_song(app);
    close_menu(app);
    if (track < 0)
        return;
    const char *path = app->library.tracks[track].path;
    files_wait(); /* its lyrics may be being read */
    if (lrclib_delete(LYRICS_INDEX_FILE, path)) {
        show_toast(app, TOAST_INFO, "Deleted the downloaded lyrics.");
        if (strcmp(path, app->lyrics_song) == 0)
            app->lyrics_song[0] = '\0'; /* the view forgets them */
    } else {
        show_toast(app, TOAST_ERROR, "Couldn't delete the lyrics file. Is the SD card locked?");
    }
}

static const char *found_words(int found)
{
    switch (found) {
    case LYRICS_FOUND_WORDS: return "word-by-word";
    case LYRICS_FOUND_LINES: return "synced";
    default:                 return "plain (not synced)";
    }
}

/* ---- Lyrics for many songs: every song (Settings), or what the web page picked ---- */

typedef struct LyricsBatch LyricsBatch;

/* Each entry starts with 'R' (look again even if the app downloaded lyrics before) or '-', then the path. */
static void batch_add_path(App *app, const char *path, bool replace)
{
    LyricsBatch *b = &app->lyrics_batch;
    if (b->count < 2000) { /* small lists: no song twice */
        for (int i = b->next; i < b->count; i++) {
            if (strcmp(b->paths[i] + 1, path) == 0) {
                if (replace)
                    b->paths[i][0] = 'R';
                return;
            }
        }
    }
    if (b->count == b->cap) {
        int cap = b->cap ? b->cap * 2 : 64;
        char **grown = realloc(b->paths, (size_t)cap * sizeof *grown);
        if (!grown)
            return;
        b->paths = grown;
        b->cap = cap;
    }
    size_t len = strlen(path);
    char *copy = malloc(len + 2);
    if (!copy)
        return;
    copy[0] = replace ? 'R' : '-';
    memcpy(copy + 1, path, len + 1);
    b->paths[b->count++] = copy;
}

/* Every song in a folder and the folders in it, read from the SD card (new songs may not be in the library yet). */
static void batch_add_folder(App *app, const char *folder, bool replace, int depth)
{
    DIR *dir = depth < 12 ? opendir(folder) : NULL;
    if (!dir)
        return;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.')
            continue;
        char path[LIBRARY_PATH_MAX];
        if (!path_join(path, sizeof path, folder, ent->d_name))
            continue;
        struct stat st;
        bool folder = ent->d_type == DT_DIR || (ent->d_type != DT_REG && stat(path, &st) == 0 && S_ISDIR(st.st_mode));
        if (folder)
            batch_add_folder(app, path, replace, depth + 1);
        else if (format_is_planned(format_from_filename(ent->d_name)))
            batch_add_path(app, path, replace);
    }
    closedir(dir);
}

static void batch_add_library(App *app)
{
    for (int i = 0; i < app->library.count; i++)
        batch_add_path(app, app->library.tracks[app->library.songs[i]].path, false);
    app->lyrics_batch.want_all = false;
}

static void free_lyrics_batch(App *app)
{
    for (int i = 0; i < app->lyrics_batch.count; i++)
        free(app->lyrics_batch.paths[i]);
    free(app->lyrics_batch.paths);
    memset(&app->lyrics_batch, 0, sizeof app->lyrics_batch);
}

/* Checks and starts a batch (the songs are added afterwards). */
static bool begin_lyrics_batch(App *app)
{
    if (app->lyrics_job.active) { /* one song asked for in the app */
        show_toast(app, TOAST_INFO, "Lyrics are already being downloaded. Try again in a moment.");
        return false;
    }
    if (!lyrics_online_ready(app))
        return false;
    free_lyrics_batch(app);
    app->lyrics_batch.running = true;
    return true;
}

static void start_lyrics_batch(App *app)
{
    if (app->lyrics_batch.running) {
        app->lyrics_batch.stop = true;
        show_toast(app, TOAST_INFO, "Stopping after the current song...");
        return;
    }
    if (offline_blocks(app))
        return;
    if (app->library.state != LIBRARY_READY || app->library.count == 0) {
        show_toast(app, TOAST_INFO, "The library has no songs yet.");
        return;
    }
    if (!begin_lyrics_batch(app))
        return;
    batch_add_library(app);
    show_toast(app, TOAST_INFO, "Downloading lyrics for songs that have none. You can keep listening.");
}

/* Lyrics asked for from the computer's web page. */
static void web_lyrics_request(App *app, const WebLyricsRequest *r)
{
    if (r->stop) {
        if (app->lyrics_batch.running) {
            app->lyrics_batch.stop = true;
            show_toast(app, TOAST_INFO, "Stopping the lyrics downloads after the current song...");
        }
        return;
    }
    if (app->settings.offline || !net_https_available())
        return; /* the page was told (web_lyrics_status) */
    if (!app->lyrics_batch.running) {
        if (!begin_lyrics_batch(app))
            return;
        show_toast(app, TOAST_INFO, "Downloading lyrics asked for on the computer. You can keep listening.");
    }
    app->lyrics_batch.stop = false;
    for (int i = 0; i < r->count; i++) {
        struct stat st;
        if (strcmp(r->paths[i], MUSIC_ROOT) == 0)
            app->lyrics_batch.want_all = true;
        else if (stat(r->paths[i], &st) == 0 && S_ISDIR(st.st_mode))
            batch_add_folder(app, r->paths[i], r->replace, 0);
        else
            batch_add_path(app, r->paths[i], r->replace);
    }
    if (r->all)
        app->lyrics_batch.want_all = true;
}

/* What the web page shows about lyrics downloads. */
static void web_lyrics_status(App *app)
{
    WebLyricsStatus st;
    memset(&st, 0, sizeof st);
    if (app->settings.offline)
        copy_text(st.reason, sizeof st.reason, "Offline mode is on in the app's Settings, so the 3DS doesn't go online.");
    else if (!net_https_available())
        copy_text(st.reason, sizeof st.reason, "This copy of the app was built without online access (HTTPS), so it can't download lyrics.");
    else
        st.available = true;
    const LyricsBatch *b = &app->lyrics_batch;
    st.running = b->running;
    st.done = b->checked;
    st.total = b->count;
    st.words = b->words;
    st.lines = b->lines;
    st.plain = b->plain;
    st.not_found = b->not_found;
    if (app->lyrics_job.active)
        copy_text(st.current, sizeof st.current, app->lyrics_job.title);
    copy_text(st.message, sizeof st.message, app->lyrics_message);
    st.finished = app->lyrics_finished;
    transfer_set_lyrics_status(app->transfer, &st);
}

static void finish_lyrics_batch(App *app)
{
    int got = app->lyrics_batch.words + app->lyrics_batch.lines + app->lyrics_batch.plain;
    if (app->lyrics_batch.network_failed)
        snprintf(app->lyrics_message, sizeof app->lyrics_message,
                 T("Lyrics: the service couldn't be reached, stopped. Found %d before that."), got);
    else
        snprintf(app->lyrics_message, sizeof app->lyrics_message,
                 T("Lyrics: found %d of %d songs looked up (%d word-by-word, %d synced, %d plain)."), got,
                 app->lyrics_batch.missing, app->lyrics_batch.words, app->lyrics_batch.lines, app->lyrics_batch.plain);
    show_toast(app, app->lyrics_batch.network_failed ? TOAST_ERROR : TOAST_INFO, "%s", app->lyrics_message);
    app->lyrics_finished++;
    free_lyrics_batch(app);
    net_release();
}

/* Moves lyrics downloads along: reports a finished one, starts the next of the batch. */
static void update_lyrics_jobs(App *app)
{
    if (app->lyrics_job.active) {
        if (worker_busy())
            return;
        app->lyrics_job.active = false;
        int result = app->lyrics_job.result;
        if (result == LRCLIB_SAVED && strcmp(app->lyrics_job.path, app->lyrics_song) == 0)
            app->lyrics_song[0] = '\0'; /* the playing song: show them now */
        if (app->lyrics_batch.running) {
            app->lyrics_batch.checked++;
            if (result != -1)
                app->lyrics_batch.missing++;
            if (result == LRCLIB_SAVED) {
                if (app->lyrics_job.found == LYRICS_FOUND_WORDS)
                    app->lyrics_batch.words++;
                else if (app->lyrics_job.found == LYRICS_FOUND_LINES)
                    app->lyrics_batch.lines++;
                else
                    app->lyrics_batch.plain++;
            } else if (result == LRCLIB_NETWORK) {
                app->lyrics_batch.network_failed = true;
            } else if (result != -1) {
                app->lyrics_batch.not_found++;
            }
        } else {
            char title[48];
            copy_text(title, sizeof title, app->lyrics_job.title);
            switch (result) {
            case LRCLIB_SAVED:
                show_toast(app, TOAST_INFO, "Found %s lyrics for \"%s\".", T(found_words(app->lyrics_job.found)), title);
                break;
            case LRCLIB_NOT_FOUND:
                show_toast(app, TOAST_INFO, "No lyrics found online for \"%s\".", title);
                break;
            case LRCLIB_INSTRUMENTAL:
                show_toast(app, TOAST_INFO, "\"%s\" is listed as instrumental: no lyrics.", title);
                break;
            case LRCLIB_WRITE:
                show_toast(app, TOAST_ERROR, "Couldn't save the lyrics to the SD card.");
                break;
            default:
                show_toast(app, TOAST_ERROR, "Couldn't reach the lyrics service. Check the Wi-Fi connection.");
                break;
            }
            net_release();
        }
    }
    LyricsBatch *b = &app->lyrics_batch;
    if (!b->running)
        return;
    if (b->want_all && app->library.state == LIBRARY_READY)
        batch_add_library(app);
    if (b->stop || b->network_failed || (b->next >= b->count && !b->want_all)) {
        if (!app->lyrics_job.active)
            finish_lyrics_batch(app);
        return;
    }
    if (!worker_free_for_lyrics(app))
        return;
    /* The next song without lyrics (a few quick checks per frame). */
    for (int tries = 0; tries < 8 && b->next < b->count; tries++) {
        bool replace = b->paths[b->next][0] == 'R';
        const char *path = b->paths[b->next++] + 1;
        if (!replace && lyrics_file_for(path, NULL, 0)) {
            b->checked++;
            continue;
        }
        int track = app->library.state == LIBRARY_READY ? library_find(&app->library, path) : -1;
        start_lyrics_job_for(app, path, track, !replace, replace);
        return;
    }
}

/* ---- Cover art ----------------------------------------------------------------------------------- */

static void cover_job(void *arg)
{
    App *app = arg;
    app->cover_job.ok = covercache_load(&app->covercache, app->cover_job.path, app->cover_job.format, app->cover_job.pixels);
    app->cover_job.palette_count = app->cover_job.ok ? cover_palette(app->cover_job.pixels, app->cover_job.palette) : 0;
    if (app->cover_job.ok) {
        cover_blur(app->cover_job.pixels, app->cover_job.blur);
        cover_round_corners(app->cover_job.pixels, COVER_CORNER_RADIUS);
    }
}

/* Loads the playing song's cover in the background whenever the song changes. */
static void update_cover(App *app)
{
    const PlayerTrack *track = player_current(&app->player);
    const char *want = track ? track->path : "";
    if (app->cover_job.active) {
        if (worker_busy())
            return;
        app->cover_job.active = false;
        if (strcmp(app->cover_job.path, want) == 0) {
            app->cover_shown = app->cover_job.ok && ui_cover_upload(app->cover_job.pixels);
            app->blur_shown = app->cover_shown && ui_blur_upload(app->cover_job.blur);
            app->palette_count = app->cover_shown ? app->cover_job.palette_count : 0;
            memcpy(app->palette, app->cover_job.palette, sizeof app->palette);
            copy_text(app->cover_path, sizeof app->cover_path, want);
            app->anim.cover = app->settings.animations ? 0.0f : 1.0f;
        }
        return;
    }
    if (strcmp(want, app->cover_path) == 0)
        return;
    app->cover_shown = false; /* a different song: never show the last one's picture */
    app->blur_shown = false;
    if (!want[0]) {
        app->cover_path[0] = '\0';
        return;
    }
    if (app->tag_job.active || app->lyrics_job.active || app->home_cover_job.active)
        return; /* the worker is busy; try again afterwards */
    copy_text(app->cover_job.path, sizeof app->cover_job.path, want);
    app->cover_job.format = track->format;
    app->cover_job.ok = false;
    app->cover_job.active = worker_start(cover_job, app);
    if (!app->cover_job.active)
        copy_text(app->cover_path, sizeof app->cover_path, want); /* no thread: go without a cover */
}

/* Home's covers: one small picture at a time, while the worker has nothing else to do. */
static void home_cover_job(void *arg)
{
    App *app = arg;
    app->home_cover_job.ok = covercache_load(&app->covercache, app->home_cover_job.path, app->home_cover_job.format,
                                             app->home_cover_job.pixels);
    if (app->home_cover_job.ok)
        cover_round_corners(app->home_cover_job.pixels, (float)COVER_SIZE * 0.14f);
}

/* The songs whose covers a card shows: its first songs, one per album. */
static int home_cover_tracks(const App *app, int k, int *out)
{
    const Library *lib = &app->library;
    int albums[HOME_COVERS];
    int n = 0;
    for (int i = 0; i < app->auto_count[k] && i < 60 && n < HOME_COVERS; i++) {
        int track = app->auto_tracks[k][i];
        int row = 0;
        int album = library_album_of(lib, track, &row);
        bool seen = false;
        for (int j = 0; j < n; j++)
            seen = seen || albums[j] == album;
        if (seen)
            continue;
        albums[n] = album;
        out[n++] = track;
    }
    return n;
}

bool app_home_cover_ready(const App *app, int list, int place)
{
    return list >= 0 && list < AUTO_COUNT && place >= 0 && place < HOME_COVERS && app->home_cover_ok[list][place];
}

/* The song an album's row takes its cover from, or -1. */
static int row_cover_track(const App *app, int row)
{
    bool artist = false;
    const LibraryGroup *g = app_view(app) == VIEW_ALBUMS || app_view(app) == VIEW_SEARCH ? row_group(app, row, &artist)
                                                                                        : NULL;
    return g && !artist && g->count > 0 ? g->tracks[0] : -1;
}

int app_row_cover(const App *app, int row)
{
    return app_track_cover(app, row_cover_track(app, row));
}

int app_track_cover(const App *app, int track)
{
    for (int i = 0; track >= 0 && i < UI_LIST_COVERS; i++)
        if (app->list_covers[i].track == track)
            return app->list_covers[i].ok ? UI_LIST_COVER + i : -1;
    return -1;
}

/* The covers of the album rows in view, one at a time; the ones seen longest ago make room. */
static void update_list_covers(App *app)
{
    int tops[RECAP_TOP * 3];
    bool recap = app->recap.open;
    if (!recap && ((app_view(app) != VIEW_ALBUMS && app_view(app) != VIEW_SEARCH) || app->now_open || app->settings_open ||
                   app->queue_open || app->list.row_height <= 0.0f))
        return;
    int first = recap ? 0 : (int)(app->list.scroll / app->list.row_height);
    int last = recap ? recap_cover_tracks(app, tops, RECAP_TOP * 3) - 1
                     : (int)((app->list.scroll + LIST_H) / app->list.row_height);
    int want = -1;
    for (int row = first < 0 ? 0 : first; row <= last; row++) {
        int track = recap ? tops[row] : row_cover_track(app, row);
        if (track < 0)
            continue;
        bool have = false;
        for (int i = 0; i < UI_LIST_COVERS && !have; i++) {
            if (app->list_covers[i].track == track) {
                app->list_covers[i].used = app->frame;
                have = true;
            }
        }
        if (!have && want < 0)
            want = track;
    }
    if (want < 0 || app->home_cover_job.active || app->cover_job.active || app->tag_job.active ||
        app->lyrics_job.active || worker_busy())
        return;
    int slot = 0;
    for (int i = 0; i < UI_LIST_COVERS; i++) {
        const ListCover *c = &app->list_covers[i];
        if (c->track < 0) {
            slot = i;
            break;
        }
        if (app->frame - c->used > app->frame - app->list_covers[slot].used)
            slot = i;
    }
    const LibraryTrack *t = &app->library.tracks[want];
    app->list_covers[slot] = (ListCover){ .track = -1, .used = app->frame };
    app->home_cover_job.slot = UI_LIST_COVER + slot;
    app->home_cover_job.track = want;
    app->home_cover_job.generation = app->library.generation;
    copy_text(app->home_cover_job.path, sizeof app->home_cover_job.path, t->path);
    app->home_cover_job.format = t->format;
    app->home_cover_job.ok = false;
    app->home_cover_job.active = worker_start(home_cover_job, app);
}

static void update_home_covers(App *app)
{
    const Library *lib = &app->library;
    if (app->home_cover_job.active) {
        if (worker_busy())
            return;
        app->home_cover_job.active = false;
        int slot = app->home_cover_job.slot;
        if (slot >= UI_LIST_COVER) {
            if (app->home_cover_job.generation == lib->generation) {
                ListCover *c = &app->list_covers[slot - UI_LIST_COVER];
                c->track = app->home_cover_job.track;
                c->ok = app->home_cover_job.ok && ui_home_cover_upload(slot, app->home_cover_job.pixels);
                app->list_covers_changes++;
            }
            return;
        }
        int k = slot / HOME_COVERS, i = slot % HOME_COVERS;
        copy_text(app->home_cover_path[k][i], sizeof app->home_cover_path[k][i], app->home_cover_job.path);
        app->home_cover_ok[k][i] = app->home_cover_job.ok && ui_home_cover_upload(slot, app->home_cover_job.pixels);
        return;
    }
    if (app_view(app) != VIEW_HOME || app->now_open || app->cover_job.active || app->tag_job.active || app->lyrics_job.active ||
        worker_busy())
        return;
    for (int k = 0; k < AUTO_COUNT; k++) {
        const int *tracks = app->home_cover_track[k];
        int n = app->home_cover_count[k];
        for (int i = 0; i < HOME_COVERS; i++) {
            const char *want = i < n ? lib->tracks[tracks[i]].path : "";
            if (strcmp(want, app->home_cover_path[k][i]) == 0)
                continue;
            app->home_cover_ok[k][i] = false; /* never another song's picture */
            if (!want[0]) {
                app->home_cover_path[k][i][0] = '\0';
                continue;
            }
            app->home_cover_job.slot = k * HOME_COVERS + i;
            copy_text(app->home_cover_job.path, sizeof app->home_cover_job.path, want);
            app->home_cover_job.format = lib->tracks[tracks[i]].format;
            app->home_cover_job.ok = false;
            app->home_cover_job.active = worker_start(home_cover_job, app);
            if (!app->home_cover_job.active)
                copy_text(app->home_cover_path[k][i], sizeof app->home_cover_path[k][i], want); /* go without */
            return;
        }
    }
}

/* ---- Continuing after a restart --------------------------------------------------------------- */

/* Remembers the playing song, its list and the position, for the next launch. */
#define SESSION_WAIT_FRAMES 90

static void session_job(void *arg)
{
    App *app = arg;
    session_save(&app->session_job, RESUME_FILE);
}

/* Written in the background, or before returning when the app is closing. */
static void save_session(App *app, bool closing)
{
    const Player *p = &app->player;
    const PlayerTrack *track = player_current(p);
    if (!track || files_busy())
        return; /* tried again on the next frame */
    Session *s = &app->session_job;
    session_clear(s);
    s->context = (int)p->context;
    text_copy(s->key, sizeof s->key, p->context_key);
    text_copy(s->title, sizeof s->title, p->context_title);
    text_copy(s->path, sizeof s->path, track->path);
    s->position_ms = app_position_ms(app);
    if (closing || !files_start(session_job, app))
        session_job(app);
    app->session_changes = p->changes;
    app->session_status = p->status;
    app->session_saved_ms = app->now_ms;
}

/* Saves when the song or play/pause changes, and every half minute while playing. */
static void update_session(App *app)
{
    const Player *p = &app->player;
    if (!player_current(p) || app->resume_pending)
        return;
    /* A change is saved a moment later: the SD card is busy opening the song, and skipping through songs saves once. */
    if (p->changes != app->session_seen) {
        app->session_seen = p->changes;
        app->session_wait = SESSION_WAIT_FRAMES;
    }
    if (app->session_wait > 0) {
        app->session_wait -= app->frame_steps > 0 ? app->frame_steps : 1;
        return;
    }
    bool changed = p->changes != app->session_changes || p->status != app->session_status;
    bool due = app_is_playing(app) && app->now_ms - app->session_saved_ms >= 30000u;
    if (changed || due)
        save_session(app, false);
}

static const Library *s_sort_lib;

static int compare_by_file_name(const void *pa, const void *pb)
{
    const char *a = path_basename(s_sort_lib->tracks[*(const int *)pa].path);
    const char *b = path_basename(s_sort_lib->tracks[*(const int *)pb].path);
    return text_natural_compare(a, b);
}

/* A folder's songs from the library, in the folder view's order (by file name). */
static void restore_folder(App *app, const Session *s)
{
    const Library *lib = &app->library;
    int *tracks = malloc((size_t)(lib->count > 0 ? lib->count : 1) * sizeof *tracks);
    if (!tracks)
        return;
    int count = 0;
    size_t len = strlen(s->key);
    for (int i = 0; i < lib->count; i++) {
        const char *path = lib->tracks[i].path;
        if (strncmp(path, s->key, len) == 0 && path[len] == '/' && !strchr(path + len + 1, '/'))
            tracks[count++] = i;
    }
    s_sort_lib = lib;
    qsort(tracks, (size_t)count, sizeof *tracks, compare_by_file_name);
    int start = 0;
    for (int i = 0; i < count; i++) {
        if (strcmp(lib->tracks[tracks[i]].path, s->path) == 0)
            start = i;
    }
    if (count > 0)
        play_library_list(app, PLAY_CONTEXT_FOLDER, s->key, s->title, tracks, count, start);
    free(tracks);
}

/* Index of a track in a list of track indices, or 0. */
static int index_in(const int *tracks, int count, int track)
{
    for (int i = 0; i < count; i++) {
        if (tracks[i] == track)
            return i;
    }
    return 0;
}

/*
 * Puts the last song back, paused at its position, in the list it was playing
 * from. If that list is gone (a deleted playlist, a renamed album), all songs
 * are used instead; if the song itself is gone, nothing happens.
 */
static void restore_session(App *app)
{
    app->resume_pending = false;
    if (player_current(&app->player))
        return; /* something was started meanwhile */
    static Session s;
    if (!session_load(&s, RESUME_FILE))
        return;
    const Library *lib = &app->library;
    int track = library_find(lib, s.path);
    if (track < 0)
        return;

    app->start_paused = true;
    bool done = false;
    int group;
    switch ((PlayContext)s.context) {
    case PLAY_CONTEXT_PLAYLIST: {
        int list = playlists_find(&app->playlists, s.key);
        if (list < 0 && lib->scanning) {
            app->start_paused = false;
            app->resume_pending = true; /* it may be one on the SD card, not found yet */
            return;
        }
        if (list < 0)
            break;
        const Playlist *pl = &app->playlists.lists[list];
        int item = 0;
        for (int i = 0; i < pl->count; i++) {
            if (strcmp(pl->items[i], s.path) == 0) {
                item = i;
                break;
            }
        }
        play_playlist(app, list, item);
        done = true;
        break;
    }
    case PLAY_CONTEXT_ARTIST:
    case PLAY_CONTEXT_ALBUM: {
        /* The artist or album holding the song (albums with the same name in other folders stay apart). */
        bool artist = s.context == PLAY_CONTEXT_ARTIST;
        int row = 0;
        group = artist ? library_artist_of(lib, track, &row) : library_album_of(lib, track, &row);
        const LibraryGroup *g = group < 0 ? NULL : (artist ? &lib->artists[group] : &lib->albums[group]);
        if (g && text_natural_compare_ci(g->name, s.key) == 0) {
            play_library_list(app, artist ? PLAY_CONTEXT_ARTIST : PLAY_CONTEXT_ALBUM, g->name, g->name, g->tracks,
                              g->count, row);
            done = true;
        }
        break;
    }
    case PLAY_CONTEXT_FOLDER:
        restore_folder(app, &s);
        done = player_current(&app->player) != NULL;
        break;
    case PLAY_CONTEXT_AUTO: {
        int k = auto_from_key(s.key);
        if (k < 0)
            break;
        refresh_auto(app);
        for (int i = 0; i < app->auto_count[k] && !done; i++) {
            if (app->auto_tracks[k][i] == track) {
                play_auto(app, k, i);
                done = true;
            }
        }
        break;
    }
    default:
        break;
    }
    if (!done)
        play_library_list(app, PLAY_CONTEXT_SONGS, "", "All songs", lib->songs, lib->count,
                          index_in(lib->songs, lib->count, track));
    app->start_paused = false;

    const PlayerTrack *current = player_current(&app->player);
    if (!current || strcmp(current->path, s.path) != 0)
        return;
    if (s.position_ms > 0 && app->audio_ok) {
        audio_seek(s.position_ms);
        app->seek_hold_ms = s.position_ms;
        app->seek_hold_frames = 120;
    }
    app->session_changes = app->player.changes;
    app->session_status = app->player.status;
    app->session_saved_ms = app->now_ms;
    show_toast(app, TOAST_INFO, "Ready to continue where you left off. Press play.");
}

/* ---- Playlists ------------------------------------------------------------------------------- */

/*
 * After playlists were added, renamed, removed or reloaded: find each open
 * playlist again by its file, and rebuild the shown list. `select` picks a
 * playlist in the Playlists view (-1 keeps the selection).
 */
static void on_playlists_changed(App *app, int select)
{
    app->playlists_generation = app->playlists.generation;
    bool truncated = false;
    for (int i = 0; i < app->nav_depth; i++) {
        NavLevel *level = &app->nav[i];
        if (level->kind != VIEW_PLAYLIST_SONGS)
            continue;
        int found = playlists_find(&app->playlists, level->key);
        if (found < 0) {
            app->nav_depth = i; /* that playlist is gone: show the list it was in */
            truncated = true;
            break;
        }
        level->group = found;
    }
    if (!truncated)
        save_level(app);
    if (select >= 0 && app_view(app) == VIEW_PLAYLISTS) {
        top_level(app)->selected = select + 1;
        top_level(app)->scroll = -1.0f;
    }
    refresh_list(app);
    if (truncated)
        start_list_transition(app, -1);
}

static void reload_playlists(App *app)
{
    const Library *lib = &app->library;
    if (app->menu_open && app->menu_playlist >= 0)
        close_menu(app); /* the menu's playlist may have moved */
    app->reorder_active = false; /* unsaved moves are dropped with the old copy */
    playlists_reload(&app->playlists, lib->playlist_files, lib->playlist_file_count, lib);
    on_playlists_changed(app, -1);
}

/* Asks for a playlist name with the on-screen keyboard. */
static bool ask_name(App *app, const char *initial, char *out, size_t size)
{
    cancel_touch(app);
    app->perf_skip = true;
    return keyboard_input("Playlist name", initial, PLAYLIST_NAME_CHARS, KEYBOARD_NAME, out, size);
}

/* The chosen songs, in the list's order. The paths stay valid until the next call, or until the lists change. */
static int selected_songs(const App *app, const char **out, int max)
{
    static char *built; /* a folder's songs: their paths are put together here */
    const Library *lib = &app->library;
    const LibraryGroup *group = view_group(app);
    const Playlist *pl = view_playlist(app);
    char path[LIBRARY_PATH_MAX];
    size_t used = 0;
    if (app_view(app) == VIEW_FOLDERS) {
        size_t size = 1;
        for (int row = 0; row < app->select_rows; row++)
            if (app->select_on[row] && row_song_path(app, row, path, sizeof path))
                size += strlen(path) + 1;
        free(built);
        built = malloc(size);
        if (!built)
            return 0;
    }
    int n = 0;
    for (int row = 0; row < app->select_rows && n < max; row++) {
        if (!app->select_on[row] || !row_song_path(app, row, path, sizeof path))
            continue;
        switch (app_view(app)) {
        case VIEW_SONGS:          out[n++] = lib->tracks[lib->songs[row]].path; break;
        case VIEW_ARTIST_SONGS:
        case VIEW_ALBUM_SONGS:    out[n++] = lib->tracks[group->tracks[row]].path; break;
        case VIEW_PLAYLIST_SONGS: out[n++] = pl->items[row]; break;
        case VIEW_SEARCH:         out[n++] = lib->tracks[search_track(app, row)].path; break;
        case VIEW_AUTO:           out[n++] = lib->tracks[auto_track(app, row)].path; break;
        case VIEW_FOLDERS:
            memcpy(built + used, path, strlen(path) + 1);
            out[n++] = built + used;
            used += strlen(path) + 1;
            break;
        default:
            break;
        }
    }
    return n;
}

/* The songs the open menu is about: the playing song, a song row, or an artist's or album's songs. */
static int menu_songs(const App *app, const char **out, int max)
{
    const Library *lib = &app->library;
    if (app->menu_from_select)
        return selected_songs(app, out, max);
    if (app->menu_from_queue && app->menu_row > 0) {
        const PlayerTrack *track = player_upcoming(&app->player, app->menu_row - 1);
        if (!track || max < 1)
            return 0;
        out[0] = track->path;
        return 1;
    }
    if (app->menu_from_now) {
        const PlayerTrack *track = player_current(&app->player);
        if (!track || max < 1)
            return 0;
        out[0] = track->path;
        return 1;
    }
    int row = app->menu_row;
    const LibraryGroup *group = row_group(app, row, NULL);
    if (group) {
        int n = 0;
        for (int i = 0; i < group->count && n < max; i++)
            out[n++] = lib->tracks[group->tracks[i]].path;
        return n;
    }
    if (app_view(app) == VIEW_PLAYLIST_SONGS) {
        const Playlist *pl = view_playlist(app);
        if (pl && row >= 0 && row < pl->count && max >= 1) {
            out[0] = pl->items[row];
            return 1;
        }
        return 0;
    }
    if (app_view(app) == VIEW_FOLDERS) {
        /* A folder's song: its path is built from the browser, so keep a copy. */
        static char path[LIBRARY_PATH_MAX];
        const BrowserEntry *entry = folder_entry(app, row);
        if (!entry || entry->kind != ENTRY_SONG || !path_join(path, sizeof path, app->browser.path, entry->name))
            return 0;
        out[0] = path;
        return 1;
    }
    if (app_view(app) == VIEW_SONGS && row >= 0 && row < lib->count && max >= 1) {
        out[0] = lib->tracks[lib->songs[row]].path;
        return 1;
    }
    int auto_list = home_auto(app, row);
    if (auto_list >= 0) {
        int n = 0;
        for (int i = 0; i < app->auto_count[auto_list] && n < max; i++)
            out[n++] = lib->tracks[app->auto_tracks[auto_list][i]].path;
        return n;
    }
    if (auto_track(app, row) >= 0 && max >= 1) {
        out[0] = lib->tracks[auto_track(app, row)].path;
        return 1;
    }
    if (search_track(app, row) >= 0 && max >= 1) {
        out[0] = lib->tracks[search_track(app, row)].path;
        return 1;
    }
    if (group == NULL && (app_view(app) == VIEW_ARTIST_SONGS || app_view(app) == VIEW_ALBUM_SONGS)) {
        const LibraryGroup *g = view_group(app);
        if (g && row >= 0 && row < g->count && max >= 1) {
            out[0] = lib->tracks[g->tracks[row]].path;
            return 1;
        }
    }
    return 0;
}

/* Adds the menu's songs to playlist `index`, leaving out songs already in it. */
static void add_menu_songs_to(App *app, int index, bool created)
{
    static const char *songs[PLAYLIST_MAX_ITEMS];
    int count = menu_songs(app, songs, PLAYLIST_MAX_ITEMS);
    Playlist *pl = &app->playlists.lists[index];
    int added = 0, already = 0;
    bool full = false;
    for (int i = 0; i < count; i++) {
        if (playlist_contains(pl, songs[i])) {
            already++;
        } else if (playlist_add(pl, songs[i])) {
            added++;
        } else {
            full = true;
            break;
        }
    }
    char name[48];
    copy_text(name, sizeof name, pl->name);
    if (added > 0 && !playlists_save(&app->playlists, index, &app->library)) {
        show_toast(app, TOAST_ERROR, "Couldn't save \"%s\" to the SD card.", name);
    } else if (full) {
        show_toast(app, TOAST_WARNING, "\"%s\" is full (%d songs at most).", name, PLAYLIST_MAX_ITEMS);
    } else if (added == 0 && already > 0) {
        show_toast(app, TOAST_INFO, already == 1 ? "Already in \"%s\"." : "These songs are already in \"%s\".", name);
    } else if (created) {
        if (added == 1)
            show_toast(app, TOAST_INFO, "Made \"%s\" with this song.", name);
        else
            show_toast(app, TOAST_INFO, "Made \"%s\" with %d songs.", name, added);
    } else if (already == 0 && added == 1) {
        show_toast(app, TOAST_INFO, "Added to \"%s\".", name);
    } else if (already == 0) {
        show_toast(app, TOAST_INFO, "Added %d songs to \"%s\".", added, name);
    } else {
        show_toast(app, TOAST_INFO, "Added %d songs to \"%s\" (%d already in it).", added, name, already);
    }
    on_playlists_changed(app, -1);
}

/*
 * Makes a new playlist, named on the keyboard. From the picker, the menu's
 * songs go into it; from the Playlists view, it opens.
 */
static void new_playlist(App *app, bool for_menu_songs)
{
    char name[PLAYLIST_NAME_MAX];
    if (!ask_name(app, "", name, sizeof name))
        return;
    int index = playlists_create(&app->playlists, name, &app->library);
    if (index < 0) {
        show_toast(app, TOAST_ERROR, "Couldn't save the playlist to the SD card.");
        return;
    }
    if (for_menu_songs) {
        /* The new one may have moved the shown playlist along: the menu's songs come from there. */
        NavLevel *level = top_level(app);
        if (level->kind == VIEW_PLAYLIST_SONGS)
            level->group = playlists_find(&app->playlists, level->key);
        add_menu_songs_to(app, index, true);
        return;
    }
    on_playlists_changed(app, index);
    push_view(app, VIEW_PLAYLIST_SONGS, index, app->playlists.lists[index].path);
}

static void rename_playlist(App *app, int index)
{
    char name[PLAYLIST_NAME_MAX];
    Playlist *pl = &app->playlists.lists[index];
    char old_path[LIBRARY_PATH_MAX];
    text_copy(old_path, sizeof old_path, pl->path);
    if (!ask_name(app, pl->name, name, sizeof name) || strcmp(name, pl->name) == 0)
        return;
    int renamed = playlists_rename(&app->playlists, index, name, &app->library);
    if (renamed < 0) {
        show_toast(app, TOAST_ERROR, "Couldn't rename the playlist on the SD card.");
        return;
    }
    /* Open views and the queue follow the playlist to its new file. */
    const char *new_path = app->playlists.lists[renamed].path;
    for (int i = 0; i < app->nav_depth; i++) {
        if (app->nav[i].kind == VIEW_PLAYLIST_SONGS && strcmp(app->nav[i].key, old_path) == 0)
            copy_text(app->nav[i].key, sizeof app->nav[i].key, new_path);
    }
    Player *p = &app->player;
    if (p->context == PLAY_CONTEXT_PLAYLIST && strcmp(p->context_key, old_path) == 0)
        player_set_context(p, PLAY_CONTEXT_PLAYLIST, new_path, app->playlists.lists[renamed].name);
    on_playlists_changed(app, renamed);
}

static void delete_playlist(App *app, int index)
{
    char name[48];
    copy_text(name, sizeof name, app->playlists.lists[index].name);
    if (!playlists_delete(&app->playlists, index)) {
        show_toast(app, TOAST_ERROR, "Couldn't delete the playlist from the SD card.");
        return;
    }
    show_toast(app, TOAST_INFO, "Deleted \"%s\".", name);
    int count = app->playlists.count;
    on_playlists_changed(app, index < count ? index : count - 1);
}

static void export_playlist(App *app, int index)
{
    char path[LIBRARY_PATH_MAX];
    if (!playlists_export(&app->playlists, index, &app->library, path, sizeof path)) {
        show_toast(app, TOAST_ERROR, "Couldn't write the playlist to the SD card.");
        return;
    }
    const char *shown = strncmp(path, "sdmc:/", 6) == 0 ? path + 5 : path;
    show_toast(app, TOAST_INFO, "Saved a copy as %s", shown);
}

static void copy_playlist(App *app, int index)
{
    int copy = playlists_copy(&app->playlists, index, &app->library);
    if (copy < 0) {
        show_toast(app, TOAST_ERROR, "Couldn't save the copy to the SD card.");
        return;
    }
    show_toast(app, TOAST_INFO, "Copied to your playlists as \"%s\". You can change it there.",
               app->playlists.lists[copy].name);
    on_playlists_changed(app, copy);
}

/* Removes songs (rows from the first to the last) from the shown playlist, and offers to put them back. */
static void remove_playlist_rows(App *app, const int *rows, int count)
{
    int index = top_level(app)->group;
    Playlist *pl = &app->playlists.lists[index];
    char name[48], title[64] = "";
    copy_text(name, sizeof name, pl->name);
    if (count == 1) {
        ListRow info;
        app_list_row(app, rows[0], &info);
        copy_text(title, sizeof title, info.title);
    }

    drop_undo(app);
    Undo *u = &app->undo;
    u->places = malloc((size_t)count * sizeof *u->places);
    u->paths = calloc((size_t)count, sizeof *u->paths);
    u->count = count;
    bool kept = u->places && u->paths;
    for (int i = 0; i < count && kept; i++) {
        u->places[i] = rows[i];
        u->paths[i] = text_dup(pl->items[rows[i]]);
        kept = u->paths[i] != NULL;
    }
    if (kept) {
        u->kind = UNDO_PLAYLIST;
        copy_text(u->playlist, sizeof u->playlist, pl->path);
    } else {
        drop_undo(app); /* no memory for it: removed all the same */
    }

    int first = rows[0];
    for (int i = count - 1; i >= 0; i--)
        playlist_remove(pl, rows[i]);
    bool saved = playlists_save(&app->playlists, index, &app->library);
    save_level(app);
    top_level(app)->selected = first < pl->count ? first : pl->count - 1;
    app->playlists_generation = app->playlists.generation;
    refresh_list(app);
    if (!saved)
        show_toast(app, TOAST_ERROR, "Couldn't save \"%s\" to the SD card.", name);
    else if (count == 1)
        show_toast(app, TOAST_INFO, "Removed \"%s\".", title);
    else
        show_toast(app, TOAST_INFO, "Removed %d songs from \"%s\".", count, name);
    offer_undo(app);
}

/* Puts back what was last removed, where it was. */
static void press_undo(App *app)
{
    Undo *u = &app->undo;
    app->button_flash[BTN_UNDO] = FLASH_FRAMES;
    if (u->kind == UNDO_QUEUE) {
        int n = player_restore_upcoming(&app->player, u->queue, u->count);
        listview_set_count(&app->queue_list, queue_rows(app));
        if (n < u->count)
            show_toast(app, TOAST_ERROR, "Not enough memory to put them all back.");
        else if (n == 1)
            show_toast(app, TOAST_INFO, "Back in Up Next.");
        else
            show_toast(app, TOAST_INFO, "%d songs are back in Up Next.", n);
    } else if (u->kind == UNDO_PLAYLIST) {
        int index = playlists_find(&app->playlists, u->playlist);
        if (index < 0) {
            show_toast(app, TOAST_WARNING, "That playlist is gone.");
            drop_undo(app);
            return;
        }
        Playlist *pl = &app->playlists.lists[index];
        int n = 0;
        while (n < u->count && playlist_add(pl, u->paths[n])) {
            playlist_move_to(pl, pl->count - 1, u->places[n] < pl->count ? u->places[n] : pl->count - 1);
            n++;
        }
        char name[48];
        copy_text(name, sizeof name, pl->name);
        if (!playlists_save(&app->playlists, index, &app->library))
            show_toast(app, TOAST_ERROR, "Couldn't save \"%s\" to the SD card.", name);
        else if (n < u->count)
            show_toast(app, TOAST_WARNING, "\"%s\" is full: %d of %d songs are back.", name, n, u->count);
        else if (n == 1)
            show_toast(app, TOAST_INFO, "Back in \"%s\".", name);
        else
            show_toast(app, TOAST_INFO, "%d songs are back in \"%s\".", n, name);
        int place = u->places[0];
        on_playlists_changed(app, -1);
        if (app_view(app) == VIEW_PLAYLIST_SONGS && top_level(app)->group == index)
            listview_select(&app->list, place);
    }
    drop_undo(app);
}

/* Changes the order of, or removes, a song in the shown playlist. */
static void edit_playlist_item(App *app, MenuAction action)
{
    int index = top_level(app)->group;
    Playlist *pl = &app->playlists.lists[index];
    int row = app->menu_row;
    if (action == MENU_ACT_REMOVE) {
        remove_playlist_rows(app, &row, 1);
        return;
    } else if (!playlist_move(pl, row, action == MENU_ACT_MOVE_UP ? -1 : 1)) {
        return;
    } else {
        row += action == MENU_ACT_MOVE_UP ? -1 : 1;
    }
    if (!playlists_save(&app->playlists, index, &app->library))
        show_toast(app, TOAST_ERROR, "Couldn't save \"%s\" to the SD card.", pl->name);
    save_level(app);
    top_level(app)->selected = row < pl->count ? row : pl->count - 1;
    app->playlists_generation = app->playlists.generation;
    refresh_list(app);
    app->anim.snap_highlight = false; /* the highlight follows the song */
}

static void sort_playlist(App *app, int index, PlaylistSort by)
{
    static const char *const words[PLAYLIST_SORT_COUNT] = { "title", "artist", "album", "file name" };
    Playlist *pl = &app->playlists.lists[index];
    playlist_sort(pl, &app->library, by);
    if (!playlists_save(&app->playlists, index, &app->library))
        show_toast(app, TOAST_ERROR, "Couldn't save \"%s\" to the SD card.", pl->name);
    else
        show_toast(app, TOAST_INFO, "Sorted by %s. Hold A on a song and choose Move to fine-tune.", T(words[by]));
    on_playlists_changed(app, -1);
}

/* ---- Choosing several songs ------------------------------------------------------------------ */

static void select_title(App *app)
{
    if (app->select_count == 0)
        copy_text(app->select_title, sizeof app->select_title, T("Choose songs"));
    else
        snprintf(app->select_title, sizeof app->select_title, TN("%d song chosen", "%d songs chosen", app->select_count),
                 app->select_count);
}

static void end_select(App *app)
{
    free(app->select_on);
    app->select_on = NULL;
    app->select_active = false;
    app->select_rows = app->select_count = 0;
}

static void toggle_select(App *app, int row)
{
    if (!app->select_active || row < 0 || row >= app->select_rows || !row_is_song(app, row))
        return;
    app->select_on[row] = !app->select_on[row];
    app->select_count += app->select_on[row] ? 1 : -1;
    select_title(app);
}

static void start_select(App *app, int row)
{
    end_select(app);
    int rows = app_list_count(app);
    app->select_on = calloc((size_t)(rows > 0 ? rows : 1), sizeof *app->select_on);
    if (!app->select_on) {
        show_toast(app, TOAST_ERROR, "Not enough memory to choose songs.");
        return;
    }
    app->select_active = true;
    app->select_rows = rows;
    toggle_select(app, row);
    select_title(app);
}

/* Every song, or none when they all are already. */
static void select_all(App *app)
{
    app->button_flash[BTN_SELECT_ALL] = FLASH_FRAMES;
    int songs = 0, was = app->select_count;
    for (int i = 0; i < app->select_rows; i++) {
        app->select_on[i] = row_is_song(app, i);
        songs += app->select_on[i];
    }
    app->select_count = songs;
    if (songs == was) {
        memset(app->select_on, 0, (size_t)app->select_rows * sizeof *app->select_on);
        app->select_count = 0;
    }
    select_title(app);
}

static void cancel_select(App *app)
{
    app->button_flash[BTN_SELECT_CANCEL] = FLASH_FRAMES;
    end_select(app);
}

/* What to do with the chosen songs. */
static void open_select_menu(App *app)
{
    app->button_flash[BTN_SELECT_MENU] = FLASH_FRAMES;
    if (app->select_count == 0) {
        show_toast(app, TOAST_INFO, "Choose some songs first.");
        return;
    }
    app->menu_from_select = true;
    app->menu_from_now = false;
    app->menu_from_queue = false;
    app->menu_pick = false;
    app->menu_playlist = -1;
    app->menu_row = -1;
    app->menu_item_count = 0;
    static const char *songs[PLAYLIST_MAX_ITEMS];
    int count = selected_songs(app, songs, PLAYLIST_MAX_ITEMS), known = 0, favorites = 0;
    for (int i = 0; i < count; i++) {
        known += library_find(&app->library, songs[i]) >= 0;
        favorites += stats_is_favorite(&app->stats, songs[i]);
    }
    menu_add(app, MENU_ACT_PLAY_NEXT, 0);
    menu_add(app, MENU_ACT_ADD_QUEUE, 0);
    menu_add(app, MENU_ACT_ADD, 0);
    if (known > 0)
        menu_add(app, MENU_ACT_FAVORITE, favorites < known ? 1 : 0);
    menu_add(app, MENU_ACT_SEND, 0);
    if (view_playlist_is_mine(app))
        menu_add(app, MENU_ACT_REMOVE, 0);
    show_menu(app, app->select_title);
}

static void remove_selected(App *app)
{
    int *rows = malloc((size_t)(app->select_count > 0 ? app->select_count : 1) * sizeof *rows);
    int n = 0;
    for (int i = 0; rows && i < app->select_rows && n < app->select_count; i++)
        if (app->select_on[i])
            rows[n++] = i;
    if (n > 0)
        remove_playlist_rows(app, rows, n);
    free(rows);
}

static void handle_select_keys(App *app, const AppInput *in)
{
    if (in->down & KEY_B) {
        cancel_select(app);
        return;
    }
    if (in->down & KEY_START) {
        open_select_menu(app);
        return;
    }
    if (!app->touch_in_list) {
        int up = repeat_key(in, KEY_UP, &app->hold_up);
        int down = repeat_key(in, KEY_DOWN, &app->hold_down);
        int left = repeat_key(in, KEY_DLEFT, &app->hold_left);
        int right = repeat_key(in, KEY_DRIGHT, &app->hold_right);
        if (up && !down)
            listview_move(&app->list, -1, up == 1);
        else if (down && !up)
            listview_move(&app->list, 1, down == 1);
        if (left && !right)
            listview_page(&app->list, -1);
        else if (right && !left)
            listview_page(&app->list, 1);
    }
    if (in->down & KEY_A)
        toggle_select(app, app->list.selected);
    if (in->down & KEY_Y)
        select_all(app);
    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
}

/* Picks up the menu's song: the D-Pad or the stylus moves it, A keeps the new place, B puts it back. */
static void start_reorder(App *app)
{
    app->reorder_active = true;
    app->reorder_from = app->menu_row;
    app->touch_reorder = false;
    listview_select(&app->list, app->menu_row);
    app->anim.snap_highlight = true;
}

/* Moves the picked-up song to `to` (clamped), keeping it selected. */
static void reorder_to(App *app, int to)
{
    Playlist *pl = &app->playlists.lists[top_level(app)->group];
    int from = app->list.selected;
    if (to < 0)
        to = 0;
    if (to >= pl->count)
        to = pl->count - 1;
    if (playlist_move_to(pl, from, to))
        listview_select(&app->list, to);
}

static void finish_reorder(App *app, bool keep)
{
    int index = top_level(app)->group;
    Playlist *pl = &app->playlists.lists[index];
    app->button_flash[keep ? BTN_REORDER_DONE : BTN_REORDER_CANCEL] = FLASH_FRAMES;
    if (!keep) {
        reorder_to(app, app->reorder_from);
    } else if (app->list.selected != app->reorder_from) {
        if (!playlists_save(&app->playlists, index, &app->library))
            show_toast(app, TOAST_ERROR, "Couldn't save \"%s\" to the SD card.", pl->name);
        app->playlists_generation = app->playlists.generation;
    }
    app->reorder_active = false;
    app->touch_reorder = false;
}

static void handle_reorder_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_A | KEY_START)) {
        finish_reorder(app, true);
        return;
    }
    if (in->down & KEY_B) {
        finish_reorder(app, false);
        return;
    }
    if (app->touch_reorder)
        return;
    int up = repeat_key(in, KEY_UP, &app->hold_up);
    int down = repeat_key(in, KEY_DOWN, &app->hold_down);
    int left = repeat_key(in, KEY_DLEFT, &app->hold_left);
    int right = repeat_key(in, KEY_DRIGHT, &app->hold_right);
    int page = listview_visible_rows(&app->list) - 1;
    if (page < 1)
        page = 1;
    int at = app->list.selected;
    if (up && !down)
        reorder_to(app, at - 1);
    else if (down && !up)
        reorder_to(app, at + 1);
    else if (left && !right)
        reorder_to(app, at - page);
    else if (right && !left)
        reorder_to(app, at + page);
    if (in->down & KEY_X)
        toggle_play(app);
}

/* ---- Song details editor ------------------------------------------------------------------------ */

static const char *const k_tag_labels[TAG_FIELD_COUNT] = { "Title", "Artist", "Album", "Album artist", "Track" };

static char *tag_text(TrackTags *t, TagField field)
{
    switch (field) {
    case TAG_FIELD_TITLE:        return t->title;
    case TAG_FIELD_ARTIST:       return t->artist;
    case TAG_FIELD_ALBUM:        return t->album;
    case TAG_FIELD_ALBUM_ARTIST: return t->album_artist;
    default:                     return NULL;
    }
}

/* The menu's song, if the library knows it (only those can be edited). */
static int menu_library_song(const App *app)
{
    const char *songs[1];
    if (menu_songs(app, songs, 1) != 1)
        return -1;
    return library_find(&app->library, songs[0]);
}

static void show_tag_editor(App *app, int selected)
{
    app->menu_item_count = 0;
    for (int f = 0; f < TAG_FIELD_COUNT; f++)
        menu_add(app, MENU_ACT_EDIT_FIELD, f);
    menu_add(app, MENU_ACT_SAVE_TAGS, 0);
    menu_add(app, MENU_ACT_CANCEL, 1);
    show_menu(app, T("Edit details"));
    listview_select(&app->menu_list, selected);
}

static void open_tag_editor(App *app)
{
    int track = menu_library_song(app);
    if (track < 0)
        return;
    if (app->tag_job.active) {
        close_menu(app);
        show_toast(app, TOAST_INFO, "Still saving the last change. Try again in a moment.");
        return;
    }
    library_track_tags(&app->library, track, &app->edit_tags);
    copy_text(app->edit_path, sizeof app->edit_path, app->library.tracks[track].path);
    app->edit_changed = false;
    show_tag_editor(app, 0);
}

static void edit_tag_field(App *app, TagField field)
{
    char value[TAG_TEXT_MAX];
    char initial[TAG_TEXT_MAX];
    TrackTags *t = &app->edit_tags;
    if (field == TAG_FIELD_TRACK) {
        if (t->track > 0)
            snprintf(initial, sizeof initial, "%d", t->track);
        else
            initial[0] = '\0';
        cancel_touch(app);
        app->perf_skip = true;
        if (!keyboard_input("Track number", initial, 3, KEYBOARD_NUMBER, value, sizeof value))
            return;
        int number = atoi(value);
        t->track = number > 0 ? number : 0;
    } else {
        char *text = tag_text(t, field);
        copy_text(initial, sizeof initial, text);
        cancel_touch(app);
        app->perf_skip = true;
        if (!keyboard_input(k_tag_labels[field], initial, 80, KEYBOARD_TEXT, value, sizeof value))
            return;
        /* Trim the spaces the keyboard can leave at either end. */
        char *start = value;
        while (*start == ' ')
            start++;
        size_t len = strlen(start);
        while (len > 0 && start[len - 1] == ' ')
            start[--len] = '\0';
        copy_text(text, TAG_TEXT_MAX, start);
    }
    app->edit_changed = true;
}

static void save_tags(App *app);

static void begin_tag_save(App *app)
{
    close_menu(app);
    if (app->edit_changed)
        save_tags(app);
}

/* Runs on the worker thread: only touches the job's own copy of the details. */
static void tag_job(void *arg)
{
    App *app = arg;
    app->tag_job.result = tagwrite_file(app->tag_job.path, app->tag_job.format, &app->tag_job.tags);
}

/*
 * Writes the edited details into the file (MP3, FLAC, WAV) or keeps them in
 * the app (Ogg), then updates the library and the play queue. A song that is
 * playing is closed first, so its file can be replaced, and then reopened
 * where it was.
 */
static void finish_tag_save(App *app);

static void save_tags(App *app)
{
    Library *lib = &app->library;
    int index = library_find(lib, app->edit_path);
    if (index < 0) {
        show_toast(app, TOAST_ERROR, "That song is no longer in the Music folder.");
        return;
    }
    if (app->tag_job.active) {
        show_toast(app, TOAST_INFO, "Still saving the last change. Try again in a moment.");
        return;
    }
    AudioFormat format = lib->tracks[index].format;
    bool writable = tagwrite_supported(format);
    Player *p = &app->player;
    bool current = app->audio_ok && writable && player_is_current(p, app->edit_path);

    copy_text(app->tag_job.path, sizeof app->tag_job.path, app->edit_path);
    app->tag_job.format = format;
    app->tag_job.tags = app->edit_tags;
    app->tag_job.result = TAGWRITE_OK;
    app->tag_job.restart = current;
    app->tag_job.position = app_position_ms(app);
    if (!writable) {
        finish_tag_save(app); /* Ogg: kept in the app, nothing to write */
        return;
    }
    /* Already open, to play next: it has to be closed too. */
    bool ahead = !current && app->next_path[0] && strcmp(app->edit_path, app->next_path) == 0;
    if ((ahead && !drop_next(app, true)) || (current && !audio_release_file())) {
        app->tag_job.result = TAGWRITE_OPEN;
        finish_tag_save(app);
        return;
    }
    /* Writing can take a few seconds when the whole file has to be copied: do it in the background. */
    if (app->cover_job.active) {
        worker_wait(); /* a cover being decoded: it is loaded again afterwards */
        app->cover_job.active = false;
        app->cover_path[0] = '\0';
    } else if (app->home_cover_job.active) {
        worker_wait(); /* one of Home's covers: done in a moment */
    }
    app->tag_job.active = true;
    show_toast(app, TOAST_INFO, "Saving the song's details...");
    if (!worker_start(tag_job, app)) {
        tag_job(app);
        app->tag_job.active = false;
        finish_tag_save(app);
    }
}

/* Called once the file is written: the library, lists and queue catch up. */
static void finish_tag_save(App *app)
{
    Library *lib = &app->library;
    Player *p = &app->player;
    TagWriteResult result = (TagWriteResult)app->tag_job.result;
    bool writable = tagwrite_supported(app->tag_job.format);
    if (app->tag_job.restart && player_is_current(p, app->tag_job.path)) {
        play_current(app);
        uint32_t position = app->tag_job.position;
        if (position > 0) {
            audio_seek(position);
            app->seek_hold_ms = position;
            app->seek_hold_frames = 120;
        }
    }
    if (result != TAGWRITE_OK) {
        show_toast(app, TOAST_ERROR, "Couldn't save: %s", T(tagwrite_error_text(result)));
        return;
    }
    int index = library_find(lib, app->tag_job.path);
    if (index < 0)
        return;
    if (!library_set_tags(lib, index, &app->tag_job.tags, !writable)) {
        show_toast(app, TOAST_ERROR, "Not enough memory to update the library.");
        return;
    }
    const LibraryTrack *t = &lib->tracks[library_find(lib, app->tag_job.path)];
    player_rename_track(p, app->tag_job.path, t->title, t->artist, t->album);
    if (writable)
        show_toast(app, TOAST_INFO, "Saved the song's details.");
    else
        show_toast(app, TOAST_INFO, "Saved in the app. %s files can't be changed yet, so other players won't see it.",
                   format_label(app->tag_job.format));
}

/* ---- Options menu ------------------------------------------------------------------------------ */

static void menu_add(App *app, MenuAction action, int arg)
{
    if (app->menu_item_count < MENU_MAX)
        app->menu_items[app->menu_item_count++] = (MenuItem){ action, arg };
}

static void show_menu(App *app, const char *title)
{
    copy_text(app->menu_title, sizeof app->menu_title, title);
    app->menu_open = true;
    app->a_hold = -1;
    cancel_touch(app);
    int count = app_menu_count(app);
    listview_init(&app->menu_list, MENU_ROW_H, (float)((count < MENU_VISIBLE ? count : MENU_VISIBLE) * MENU_ROW_H));
    app->menu_list.animate = app->settings.animations;
    listview_reset(&app->menu_list, count, 0);
    app->anim.menu_highlight = 0.0f;
}

static void close_menu(App *app)
{
    app->menu_open = false;
    app->menu_pick = false;
    app->touch_in_menu = false;
    cancel_touch(app);
}

/* The playlist picker for "Add to playlist". */
static void open_picker(App *app)
{
    app->menu_pick = true;
    app->menu_item_count = 0;
    show_menu(app, T("Add to playlist"));
}

static bool row_has_menu(const App *app, int row)
{
    if (app_list_mode(app) != LIST_ENTRIES || row < 0 || row >= app_list_count(app))
        return false;
    switch (app_view(app)) {
    case VIEW_SONGS:
    case VIEW_ARTIST_SONGS:
    case VIEW_ALBUM_SONGS:
    case VIEW_ARTISTS:
    case VIEW_ALBUMS:
        return true;
    case VIEW_PLAYLISTS:
    case VIEW_SEARCH:
        return row > 0;
    case VIEW_AUTO:
        return true;
    case VIEW_HOME: {
        int k = home_auto(app, row);
        return k >= 0 && app->auto_count[k] > 0;
    }
    case VIEW_PLAYLIST_SONGS:
        return view_playlist_is_mine(app) || row_is_song(app, row);
    case VIEW_FOLDERS: {
        const BrowserEntry *entry = folder_entry(app, row);
        return row_is_song(app, row) || (entry && entry->kind == ENTRY_FOLDER); /* a folder: Send to a 3DS */
    }
    default:
        return false;
    }
}

/* Opens the options for a list row. */
static void open_row_menu(App *app, int row)
{
    if (!row_has_menu(app, row))
        return;
    listview_select(&app->list, row);
    ListRow info;
    app_list_row(app, row, &info);
    app->menu_row = row;
    app->menu_from_now = false;
    app->menu_from_queue = false;
    app->menu_from_select = false;
    app->menu_pick = false;
    app->menu_playlist = -1;
    app->menu_item_count = 0;

    ViewKind view = app_view(app);
    if ((view == VIEW_SEARCH && row_group(app, row, NULL)) || view == VIEW_HOME)
        view = VIEW_ARTISTS; /* an artist or album found, or an automatic playlist: the options for many songs */
    switch (view) {
    case VIEW_ARTISTS:
    case VIEW_ALBUMS:
        menu_add(app, MENU_ACT_PLAY, 0);
        menu_add(app, MENU_ACT_PLAY_NEXT, 0);
        menu_add(app, MENU_ACT_ADD_QUEUE, 0);
        menu_add(app, MENU_ACT_ADD, 0);
        menu_add(app, MENU_ACT_SEND, 0);
        break;
    case VIEW_PLAYLISTS: {
        int index = row - 1;
        app->menu_playlist = index;
        menu_add(app, MENU_ACT_PLAY, 0);
        menu_add(app, MENU_ACT_PLAY_NEXT, 0);
        menu_add(app, MENU_ACT_ADD_QUEUE, 0);
        if (app->playlists.lists[index].sd) {
            menu_add(app, MENU_ACT_COPY, 0);
        } else {
            if (app->playlists.lists[index].count > 1)
                menu_add(app, MENU_ACT_SORT, 0);
            menu_add(app, MENU_ACT_RENAME, 0);
            menu_add(app, MENU_ACT_EXPORT, 0);
        }
        if (app->playlists.lists[index].count > 0)
            menu_add(app, MENU_ACT_SEND, 0);
        if (!app->playlists.lists[index].sd)
            menu_add(app, MENU_ACT_DELETE, 0);
        break;
    }
    case VIEW_PLAYLIST_SONGS: {
        const Playlist *pl = view_playlist(app);
        if (row_is_song(app, row)) {
            menu_add(app, MENU_ACT_PLAY, 0);
            menu_add(app, MENU_ACT_PLAY_NEXT, 0);
            menu_add(app, MENU_ACT_ADD_QUEUE, 0);
            menu_add(app, MENU_ACT_ADD, 0);
            menu_add(app, MENU_ACT_SELECT, 0);
            menu_add(app, MENU_ACT_EDIT_TAGS, 0);
            menu_add(app, MENU_ACT_SEND, 0);
        }
        if (view_playlist_is_mine(app)) {
            if (pl && pl->count > 1)
                menu_add(app, MENU_ACT_MOVE, 0);
            menu_add(app, MENU_ACT_REMOVE, 0);
        }
        break;
    }
    default: {
        const BrowserEntry *entry = app_view(app) == VIEW_FOLDERS ? folder_entry(app, row) : NULL;
        if (entry && entry->kind == ENTRY_FOLDER) {
            menu_add(app, MENU_ACT_SEND, 0); /* a folder, with everything in it */
            break;
        }
        menu_add(app, MENU_ACT_PLAY, 0);
        menu_add(app, MENU_ACT_PLAY_NEXT, 0);
        menu_add(app, MENU_ACT_ADD_QUEUE, 0);
        menu_add(app, MENU_ACT_ADD, 0);
        menu_add(app, MENU_ACT_SELECT, 0);
        if (menu_library_song(app) >= 0)
            menu_add(app, MENU_ACT_EDIT_TAGS, 0);
        menu_add(app, MENU_ACT_SEND, 0);
        break;
    }
    }
    add_favorite_action(app);
    add_lyrics_actions(app);
    show_menu(app, info.title);
}

/* Now Playing's "Add to playlist" button. */
static void open_now_picker(App *app)
{
    app->button_flash[BTN_NP_ADD] = FLASH_FRAMES;
    if (!player_current(&app->player))
        return;
    app->menu_from_now = true;
    app->menu_from_select = false;
    app->menu_from_queue = false;
    app->menu_playlist = -1;
    open_picker(app);
}

int app_menu_count(const App *app)
{
    if (app->menu_pick)
        return 1 + app->playlists.own_count;
    return app->menu_item_count;
}

UiRect app_menu_panel(const App *app)
{
    int rows = app_menu_count(app);
    if (rows > MENU_VISIBLE)
        rows = MENU_VISIBLE;
    if (rows < 1)
        rows = 1;
    float h = 46.0f + (float)(rows * MENU_ROW_H) + 10.0f;
    return (UiRect){ 16.0f, (240.0f - h) * 0.5f, 288.0f, h };
}

float app_menu_list_y(const App *app)
{
    return app_menu_panel(app).y + 44.0f;
}

void app_menu_row(const App *app, int index, MenuRow *row)
{
    memset(row, 0, sizeof *row);
    row->icon = MENU_ICON_NONE;
    if (app->menu_pick) {
        if (index == 0) {
            copy_text(row->label, sizeof row->label, T("New playlist..."));
            row->icon = MENU_ICON_ADD;
        } else if (index - 1 < app->playlists.own_count) {
            const Playlist *pl = &app->playlists.lists[index - 1];
            copy_text(row->label, sizeof row->label, pl->name);
            count_text(row->detail, sizeof row->detail, pl->count, "song", "songs");
            row->icon = MENU_ICON_PLAYLIST;
        }
        return;
    }
    if (index < 0 || index >= app->menu_item_count)
        return;
    bool group = menu_is_many(app);
    bool many = group || (!app->menu_from_queue && app_view(app) == VIEW_PLAYLISTS);
    const char *label = "";
    switch (app->menu_items[index].action) {
    case MENU_ACT_PLAY_NEXT:      label = many ? "Play all next" : "Play next"; row->icon = MENU_ICON_NEXT; break;
    case MENU_ACT_ADD_QUEUE:      label = many ? "Add all to the queue" : "Add to the queue";
                                  row->icon = MENU_ICON_QUEUE; break;
    case MENU_ACT_QUEUE_PLAY:     label = "Play now"; row->icon = MENU_ICON_PLAY; break;
    case MENU_ACT_QUEUE_MOVE:     label = "Move..."; row->icon = MENU_ICON_MOVE; break;
    case MENU_ACT_QUEUE_REMOVE:   label = "Remove from Up Next"; row->icon = MENU_ICON_REMOVE; break;
    case MENU_ACT_QUEUE_CLEAR:    label = "Clear Up Next"; row->icon = MENU_ICON_DELETE; break;
    case MENU_ACT_SHOW_IN_LIST:   label = "Show in list"; row->icon = MENU_ICON_PLAYLIST; break;
    case MENU_ACT_PLAY:           label = group ? "Play all" : "Play"; row->icon = MENU_ICON_PLAY; break;
    case MENU_ACT_ADD:            label = group ? "Add all to a playlist..." : "Add to a playlist...";
                                  row->icon = MENU_ICON_ADD; break;
    case MENU_ACT_MOVE_UP:        label = "Move up"; row->icon = MENU_ICON_UP; break;
    case MENU_ACT_MOVE_DOWN:      label = "Move down"; row->icon = MENU_ICON_DOWN; break;
    case MENU_ACT_MOVE:           label = "Move..."; row->icon = MENU_ICON_MOVE; break;
    case MENU_ACT_SORT:           label = "Sort..."; row->icon = MENU_ICON_SORT; break;
    case MENU_ACT_SORT_BY: {
        static const char *const sorts[PLAYLIST_SORT_COUNT] = { "Title", "Artist", "Album", "File name" };
        int by = app->menu_items[index].arg;
        label = by >= 0 && by < PLAYLIST_SORT_COUNT ? sorts[by] : "";
        break;
    }
    case MENU_ACT_REMOVE:         label = "Remove from this playlist"; row->icon = MENU_ICON_REMOVE; break;
    case MENU_ACT_RENAME:         label = "Rename..."; row->icon = MENU_ICON_RENAME; break;
    case MENU_ACT_EXPORT:         label = "Export to the Music folder"; row->icon = MENU_ICON_EXPORT; break;
    case MENU_ACT_SELECT:         label = "Select songs..."; row->icon = MENU_ICON_SELECT; break;
    case MENU_ACT_SEND:           label = "Send to a 3DS..."; row->icon = MENU_ICON_EXPORT; break;
    case MENU_ACT_FAVORITE:       label = app->menu_items[index].arg ? "Add to Favorites" : "Remove from Favorites";
                                  row->icon = app->menu_items[index].arg ? MENU_ICON_HEART : MENU_ICON_HEART_OFF; break;
    case MENU_ACT_DELETE:         label = "Delete..."; row->icon = MENU_ICON_DELETE; row->danger = true; break;
    case MENU_ACT_COPY:           label = "Copy to my playlists"; row->icon = MENU_ICON_COPY; break;
    case MENU_ACT_CONFIRM_DELETE: label = "Delete this playlist"; row->icon = MENU_ICON_DELETE; row->danger = true; break;
    case MENU_ACT_CANCEL:         label = app->menu_items[index].arg ? "Cancel" : "Keep it"; break;
    case MENU_ACT_DETAILS:        label = "Song details"; row->icon = MENU_ICON_INFO; break;
    case MENU_ACT_EDIT_TAGS:      label = "Edit details..."; row->icon = MENU_ICON_RENAME; break;
    case MENU_ACT_FIND_LYRICS:    label = app->menu_items[index].arg ? "Find lyrics again" : "Find lyrics online";
                                  row->icon = MENU_ICON_LYRICS; break;
    case MENU_ACT_DELETE_LYRICS:  label = "Delete downloaded lyrics"; row->icon = MENU_ICON_DELETE; row->danger = true; break;
    case MENU_ACT_SAVE_TAGS:      label = "Save changes"; row->icon = MENU_ICON_SAVE; break;
    case MENU_ACT_EDIT_FIELD: {
        int field = app->menu_items[index].arg;
        if (field < 0 || field >= TAG_FIELD_COUNT)
            break;
        row->field = true;
        label = k_tag_labels[field];
        TrackTags *t = (TrackTags *)&app->edit_tags;
        if (field == TAG_FIELD_TRACK) {
            if (t->track > 0)
                snprintf(row->detail, sizeof row->detail, "%d", t->track);
        } else {
            copy_text(row->detail, sizeof row->detail, tag_text(t, (TagField)field));
        }
        break;
    }
    default:                      break;
    }
    copy_text(row->label, sizeof row->label, T(label));
}

/* Remembers songs of Up Next that are about to be removed, for Undo. */
static void keep_queue_undo(App *app, int first, int count)
{
    drop_undo(app);
    app->undo.queue = player_copy_upcoming(&app->player, first, count);
    if (!app->undo.queue)
        return;
    app->undo.kind = UNDO_QUEUE;
    app->undo.count = count;
    app->undo.queue_id = app->player.queue_id;
}

static void run_menu_row(App *app, int index)
{
    if (app->menu_pick) {
        if (index == 0) {
            close_menu(app);
            new_playlist(app, true);
        } else if (index - 1 < app->playlists.own_count) {
            close_menu(app);
            add_menu_songs_to(app, index - 1, false);
        }
        return;
    }
    if (index < 0 || index >= app->menu_item_count)
        return;

    MenuAction action = app->menu_items[index].action;
    int list = app->menu_playlist;
    switch (action) {
    case MENU_ACT_ADD:
        open_picker(app);
        return;
    case MENU_ACT_DETAILS: {
        int track = menu_library_song(app);
        close_menu(app);
        if (track >= 0)
            panel_open_details(app, app->library.tracks[track].path);
        return;
    }
    case MENU_ACT_EDIT_TAGS:
        open_tag_editor(app);
        return;
    case MENU_ACT_FIND_LYRICS:
        find_lyrics(app);
        return;
    case MENU_ACT_DELETE_LYRICS:
        delete_lyrics(app);
        return;
    case MENU_ACT_SEND:
        send_menu_items(app);
        return;
    case MENU_ACT_EDIT_FIELD:
        edit_tag_field(app, (TagField)app->menu_items[index].arg);
        return;
    case MENU_ACT_SAVE_TAGS:
        begin_tag_save(app);
        return;
    case MENU_ACT_SORT: {
        char title[PLAYLIST_NAME_MAX + 16];
        snprintf(title, sizeof title, T("Sort \"%s\" by"), app->playlists.lists[list].name);
        app->menu_item_count = 0;
        for (int by = 0; by < PLAYLIST_SORT_COUNT; by++)
            menu_add(app, MENU_ACT_SORT_BY, by);
        show_menu(app, title);
        return;
    }
    case MENU_ACT_DELETE: {
        char title[PLAYLIST_NAME_MAX + 16];
        snprintf(title, sizeof title, T("Delete \"%s\"?"), app->playlists.lists[list].name);
        app->menu_item_count = 0;
        menu_add(app, MENU_ACT_CONFIRM_DELETE, 0);
        menu_add(app, MENU_ACT_CANCEL, 0);
        show_menu(app, title);
        app->menu_list.selected = 1; /* "Keep it" first, so a double press doesn't delete */
        return;
    }
    default:
        break;
    }

    close_menu(app);
    switch (action) {
    case MENU_ACT_PLAY_NEXT:
    case MENU_ACT_ADD_QUEUE:
        queue_menu_songs(app, action == MENU_ACT_PLAY_NEXT ? PLAYER_PLAY_NEXT : PLAYER_ADD_TO_QUEUE);
        end_select(app);
        return;
    case MENU_ACT_SELECT:         start_select(app, app->menu_row); return;
    case MENU_ACT_QUEUE_PLAY:     queue_play_row(app, app->menu_row); return;
    case MENU_ACT_QUEUE_MOVE:
        if (app->menu_row >= 1 && app->menu_row < app->queue_list.count) {
            listview_select(&app->queue_list, app->menu_row);
            app->queue_moving = true;
        }
        return;
    case MENU_ACT_QUEUE_REMOVE:   queue_remove_row(app, app->menu_row); return;
    case MENU_ACT_SHOW_IN_LIST:
        close_queue(app);
        show_in_list(app);
        return;
    case MENU_ACT_QUEUE_CLEAR:
        keep_queue_undo(app, 0, player_upcoming_count(&app->player));
        player_clear_upcoming(&app->player, false);
        show_toast(app, TOAST_INFO, "Up Next is clear. The playing song carries on.");
        offer_undo(app);
        return;
    case MENU_ACT_PLAY: {
        bool artist = false;
        const LibraryGroup *group =
            app->menu_from_queue || app->menu_from_now ? NULL : row_group(app, app->menu_row, &artist);
        int auto_list = app->menu_from_queue || app->menu_from_now ? -1 : home_auto(app, app->menu_row);
        if (group)
            play_library_list(app, artist ? PLAY_CONTEXT_ARTIST : PLAY_CONTEXT_ALBUM, group->name, group->name,
                              group->tracks, group->count, 0);
        else if (auto_list >= 0)
            play_auto(app, auto_list, 0);
        else if (list >= 0)
            play_playlist(app, list, 0);
        else
            activate_row(app, app->menu_row);
        break;
    }
    case MENU_ACT_MOVE_UP:
    case MENU_ACT_MOVE_DOWN:
    case MENU_ACT_REMOVE:
        if (app->menu_from_select) {
            remove_selected(app);
            break;
        }
        edit_playlist_item(app, action);
        break;
    case MENU_ACT_MOVE:           start_reorder(app); break;
    case MENU_ACT_SORT_BY:        sort_playlist(app, list, (PlaylistSort)app->menu_items[index].arg); break;
    case MENU_ACT_RENAME:         rename_playlist(app, list); break;
    case MENU_ACT_EXPORT:         export_playlist(app, list); break;
    case MENU_ACT_COPY:           copy_playlist(app, list); break;
    case MENU_ACT_CONFIRM_DELETE: delete_playlist(app, list); break;
    case MENU_ACT_FAVORITE: {
        if (app->menu_from_select) {
            static const char *songs[PLAYLIST_MAX_ITEMS];
            int count = selected_songs(app, songs, PLAYLIST_MAX_ITEMS);
            set_favorites(app, songs, count, app->menu_items[index].arg != 0);
            end_select(app);
            refresh_auto(app);
            break;
        }
        int track = menu_library_song(app);
        if (track >= 0)
            set_favorite(app, app->library.tracks[track].path, app->library.tracks[track].title,
                         app->menu_items[index].arg != 0);
        break;
    }
    default:                      break;
    }
}

/* ---- Up Next (the queue) -------------------------------------------------------------------- */

static int queue_rows(const App *app)
{
    return player_current(&app->player) ? 1 + player_upcoming_count(&app->player) : 0;
}

float app_queue_row_y(const App *app, int row)
{
    return LIST_Y + (float)(row * QUEUE_ROW_H) - app->queue_list.scroll;
}

static void open_queue(App *app)
{
    int rows = queue_rows(app);
    app->queue_open = true;
    app->queue_moving = false;
    listview_reset(&app->queue_list, rows, rows > 1 ? 1 : 0);
    app->anim.queue_highlight = (float)(app->queue_list.selected * QUEUE_ROW_H);
    app->button_flash[BTN_QUEUE] = FLASH_FRAMES;
    cancel_touch(app);
}

static void close_queue(App *app)
{
    app->queue_open = false;
    app->queue_moving = false;
    app->button_flash[BTN_BACK] = FLASH_FRAMES;
    cancel_touch(app);
}

/* A on a row: the playing song leads to Now Playing; any other plays now (those before it are skipped). */
static void queue_play_row(App *app, int row)
{
    if (row == 0) {
        close_queue(app);
        open_now(app);
        return;
    }
    if (!player_jump_to_upcoming(&app->player, row - 1))
        return;
    app->failures_in_row = 0;
    play_current(app);
    listview_set_count(&app->queue_list, queue_rows(app));
    listview_select(&app->queue_list, 0);
}

/* Moves the picked-up song to row `to` (never above the playing song). */
static void queue_move_to(App *app, int to)
{
    int from = app->queue_list.selected;
    int last = queue_rows(app) - 1;
    if (to > last)
        to = last;
    if (to < 1)
        to = 1;
    if (from < 1 || to == from)
        return;
    if (player_move_upcoming(&app->player, from - 1, to - 1))
        listview_select(&app->queue_list, to);
}

static void queue_remove_row(App *app, int row)
{
    const PlayerTrack *t = player_upcoming(&app->player, row - 1);
    if (!t)
        return;
    char title[96];
    copy_text(title, sizeof title, t->title);
    keep_queue_undo(app, row - 1, 1);
    if (player_remove_upcoming(&app->player, row - 1)) {
        show_toast(app, TOAST_INFO, "Removed \"%s\".", title);
        offer_undo(app);
    }
    listview_set_count(&app->queue_list, queue_rows(app));
}

static void open_queue_menu(App *app, int row)
{
    if (row < 0 || row >= queue_rows(app))
        return;
    listview_select(&app->queue_list, row);
    const PlayerTrack *t = row == 0 ? player_current(&app->player) : player_upcoming(&app->player, row - 1);
    app->menu_row = row;
    app->menu_from_queue = true;
    app->menu_from_select = false;
    app->menu_from_now = row == 0; /* "Add to a playlist" is about the playing song */
    app->menu_pick = false;
    app->menu_playlist = -1;
    app->menu_item_count = 0;
    if (row > 0) {
        menu_add(app, MENU_ACT_QUEUE_PLAY, 0);
        if (queue_rows(app) > 2)
            menu_add(app, MENU_ACT_QUEUE_MOVE, 0);
        menu_add(app, MENU_ACT_QUEUE_REMOVE, 0);
    }
    else
        menu_add(app, MENU_ACT_SHOW_IN_LIST, 0);
    menu_add(app, MENU_ACT_ADD, 0);
    add_favorite_action(app);
    if (queue_rows(app) > 1)
        menu_add(app, MENU_ACT_QUEUE_CLEAR, 0);
    show_menu(app, t ? t->title : T("Up Next"));
}

/* "Play next" / "Add to the queue" from a list's options. Nothing playing: they start playing. */
static void queue_menu_songs(App *app, PlayerQueueMode mode)
{
    static const char *songs[PLAYLIST_MAX_ITEMS];
    int count = 0;
    if (!app->menu_from_queue && app_view(app) == VIEW_PLAYLISTS && app->menu_playlist >= 0) {
        const Playlist *pl = &app->playlists.lists[app->menu_playlist];
        for (int i = 0; i < pl->count && count < PLAYLIST_MAX_ITEMS; i++)
            songs[count++] = pl->items[i];
    } else {
        count = menu_songs(app, songs, PLAYLIST_MAX_ITEMS);
    }

    Player *p = &app->player;
    bool playing = player_current(p) != NULL;
    if (!playing) {
        player_clear(p);
        player_set_context(p, PLAY_CONTEXT_NONE, "", "Queue");
    }
    int added = 0;
    char first[96] = "";
    for (int k = 0; k < count; k++) {
        /* Play next puts each song right after the playing one: go backwards to keep their order. */
        int i = playing && mode == PLAYER_PLAY_NEXT ? count - 1 - k : k;
        const char *path = songs[i];
        int track = library_find(&app->library, path);
        const LibraryTrack *t = track >= 0 ? &app->library.tracks[track] : NULL;
        if (!t && app_view(app) != VIEW_FOLDERS)
            continue; /* a playlist's song that isn't on the SD card */
        char name[LIBRARY_PATH_MAX];
        text_strip_extension(name, sizeof name, path_basename(path));
        if (!player_enqueue(p, mode, path, t ? t->title : name, t ? t->artist : "", t ? t->album : "",
                            t ? t->format : format_from_filename(path))) {
            show_toast(app, TOAST_ERROR, "Not enough memory to queue more songs.");
            break;
        }
        if (added++ == 0 || (playing && mode == PLAYER_PLAY_NEXT))
            copy_text(first, sizeof first, t ? t->title : name);
    }
    if (added == 0) {
        if (count > 0)
            show_toast(app, TOAST_WARNING, "None of these songs are on the SD card.");
        return;
    }
    if (!playing) {
        start_queue_at(app, 0);
        return;
    }
    if (added == 1)
        show_toast(app, TOAST_INFO, mode == PLAYER_PLAY_NEXT ? "\"%s\" plays next." : "Added \"%s\" to the queue.",
                   first);
    else
        show_toast(app, TOAST_INFO, mode == PLAYER_PLAY_NEXT ? "%d songs play next." : "Added %d songs to the queue.",
                   added);
}

static void handle_queue_keys(App *app, const AppInput *in)
{
    ListView *lv = &app->queue_list;
    int up = repeat_key(in, KEY_UP, &app->hold_up);
    int down = repeat_key(in, KEY_DOWN, &app->hold_down);

    if (app->queue_moving) {
        if (in->down & (KEY_A | KEY_B | KEY_Y))
            app->queue_moving = false;
        else if (up && !down)
            queue_move_to(app, lv->selected - 1);
        else if (down && !up)
            queue_move_to(app, lv->selected + 1);
        if (in->down & KEY_X)
            toggle_play(app);
        return;
    }
    if (in->down & KEY_START) {
        press_start(app);
        return;
    }
    if (in->down & KEY_SELECT) {
        open_settings(app);
        return;
    }
    if (in->down & KEY_B) {
        close_queue(app);
        return;
    }
    if (in->down & KEY_Y) {
        close_queue(app);
        open_now(app);
        return;
    }

    if (!app->touch_in_queue) {
        int left = repeat_key(in, KEY_DLEFT, &app->hold_left);
        int right = repeat_key(in, KEY_DRIGHT, &app->hold_right);
        if (up && !down)
            listview_move(lv, -1, up == 1);
        else if (down && !up)
            listview_move(lv, 1, down == 1);
        if (left && !right)
            listview_page(lv, -1);
        else if (right && !left)
            listview_page(lv, 1);
    }

    /* A plays the song; holding it opens its options. */
    if (in->down & KEY_A) {
        app->a_hold_row = lv->selected;
        app->a_hold = lv->selected >= 0 ? 1 : 0;
    } else if (app->a_hold > 0 && (in->held & KEY_A)) {
        if (++app->a_hold >= MENU_HOLD_FRAMES)
            open_queue_menu(app, app->a_hold_row);
    } else if (app->a_hold > 0) {
        app->a_hold = 0;
        queue_play_row(app, app->a_hold_row);
    }
    if (!(in->held & KEY_A) && app->a_hold < 0)
        app->a_hold = 0;

    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
}

/* ---- List actions --------------------------------------------------------------------------- */

static void activate_folder_entry(App *app, int row)
{
    Browser *b = &app->browser;
    const BrowserEntry *entry = folder_entry(app, row);
    if (!entry)
        return;
    int index = (int)(entry - b->entries);
    switch (entry->kind) {
    case ENTRY_FOLDER:
        app->folder_dir = 1;
        if (!browser_enter(b, index))
            show_toast(app, TOAST_ERROR, "This folder's name is too long to open.");
        break;

    case ENTRY_UNSUPPORTED: {
        char ext[16];
        text_copy(ext, sizeof ext, path_extension(entry->name));
        text_ascii_upper(ext);
        show_toast(app, TOAST_WARNING, "%s files aren't supported. Use %s instead.", ext,
                   format_list(true));
        break;
    }

    case ENTRY_SONG:
        play_folder(app, index);
        break;
    }
}

/* Plays an automatic playlist from song `start`. */
static void play_auto(App *app, int k, int start)
{
    refresh_auto(app);
    play_library_list(app, PLAY_CONTEXT_AUTO, k_auto_keys[k], k_auto_titles[k], app->auto_tracks[k],
                      app->auto_count[k], start);
}

/* Asks for what to look for (the last search to start from) and shows what matches. */
static void open_search(App *app)
{
    char query[SEARCH_QUERY_MAX];
    app->perf_skip = true;
    if (!keyboard_input("Artist, album or song", app->search_query, 40, KEYBOARD_TEXT, query, sizeof query))
        return;
    char folded[SEARCH_QUERY_MAX * 3];
    search_fold(folded, sizeof folded, query);
    if (!folded[0])
        return; /* nothing (or only spaces and signs) typed: stay where you were */
    copy_text(app->search_query, sizeof app->search_query, query);
    if (!search_run(&app->search, &app->library, app->search_query))
        show_toast(app, TOAST_ERROR, "Not enough memory to search.");
    if (app_view(app) == VIEW_SEARCH) {
        top_level(app)->selected = 0;
        top_level(app)->scroll = -1.0f;
        refresh_list(app);
        start_list_transition(app, 0);
    } else {
        push_view(app, VIEW_SEARCH, 0, NULL);
    }
    /* Straight to the first thing found, so A plays or opens it. */
    if (app->search.count > 0)
        listview_select(&app->list, 1);
}

/* A song found: play it within its album, so the album goes on after it. */
static void play_search_song(App *app, int track)
{
    const Library *lib = &app->library;
    int row = 0;
    int album = library_album_of(lib, track, &row);
    if (album >= 0) {
        const LibraryGroup *g = &lib->albums[album];
        play_library_list(app, PLAY_CONTEXT_ALBUM, g->name, g->name, g->tracks, g->count, row);
        return;
    }
    for (int i = 0; lib->songs && i < lib->count; i++) {
        if (lib->songs[i] == track) {
            play_library_list(app, PLAY_CONTEXT_SONGS, "", "All songs", lib->songs, lib->count, i);
            return;
        }
    }
}

static void activate_row(App *app, int index)
{
    if (index < 0 || index >= app_list_count(app))
        return;

    /* Choosing the song that is already playing pauses or resumes it. */
    char path[LIBRARY_PATH_MAX];
    if (row_song_path(app, index, path, sizeof path) && player_is_current(&app->player, path)) {
        toggle_play(app);
        return;
    }

    const Library *lib = &app->library;
    const LibraryGroup *group = view_group(app);
    switch (app_view(app)) {
    case VIEW_HOME: {
        static const ViewKind targets[HOME_COUNT] = { VIEW_AUTO, VIEW_AUTO, VIEW_AUTO, VIEW_SONGS, VIEW_ARTISTS,
                                                      VIEW_ALBUMS, VIEW_PLAYLISTS, VIEW_FOLDERS };
        int k = home_auto(app, index);
        if (index == HOME_MOST_PLAYED) {
            panel_open(app, PANEL_STATS);
        } else if (k >= 0) {
            refresh_auto(app);
            push_view(app, VIEW_AUTO, k, k_auto_keys[k]);
        } else {
            push_view(app, targets[index], 0, NULL);
        }
        break;
    }
    case VIEW_SONGS:
        play_library_list(app, PLAY_CONTEXT_SONGS, "", "All songs", lib->songs, lib->count, index);
        break;
    case VIEW_ARTISTS:
        push_view(app, VIEW_ARTIST_SONGS, index, lib->artists[index].name);
        break;
    case VIEW_ALBUMS:
        push_view(app, VIEW_ALBUM_SONGS, index, lib->albums[index].name);
        break;
    case VIEW_ARTIST_SONGS:
        play_library_list(app, PLAY_CONTEXT_ARTIST, group->name, group->name, group->tracks, group->count, index);
        break;
    case VIEW_ALBUM_SONGS:
        play_library_list(app, PLAY_CONTEXT_ALBUM, group->name, group->name, group->tracks, group->count, index);
        break;
    case VIEW_PLAYLISTS:
        if (index == 0)
            new_playlist(app, false);
        else
            push_view(app, VIEW_PLAYLIST_SONGS, index - 1, app->playlists.lists[index - 1].path);
        break;
    case VIEW_PLAYLIST_SONGS: {
        const Playlist *pl = view_playlist(app);
        if (pl && library_find(lib, pl->items[index]) < 0)
            show_toast(app, TOAST_WARNING, "This song isn't in the Music folder any more.");
        else if (pl)
            play_playlist(app, top_level(app)->group, index);
        break;
    }
    case VIEW_FOLDERS:
        activate_folder_entry(app, index);
        break;
    case VIEW_SEARCH: {
        bool artist = false;
        const LibraryGroup *found = row_group(app, index, &artist);
        if (index == 0)
            open_search(app);
        else if (found)
            push_view(app, artist ? VIEW_ARTIST_SONGS : VIEW_ALBUM_SONGS, (int)(found - (artist ? lib->artists : lib->albums)),
                      found->name);
        else if (search_track(app, index) >= 0)
            play_search_song(app, search_track(app, index));
        break;
    }
    case VIEW_AUTO:
        if (auto_track(app, index) >= 0)
            play_auto(app, top_level(app)->group, index);
        break;
    }
}

/* Home's cards: Left/Right along a row, Up/Down to the nearest card in the other row. */
static void home_move(App *app, int dx, int dy)
{
    int from = app->list.selected >= 0 && app->list.selected < HOME_COUNT ? app->list.selected : 0;
    bool big = from <= HOME_FAVORITES;
    int to = -1;
    if (dx) {
        int next = from + dx;
        if (next >= 0 && next < HOME_COUNT && (next <= HOME_FAVORITES) == big)
            to = next;
    } else if ((dy > 0 && big) || (dy < 0 && !big)) {
        UiRect a = app_home_card_rect(from);
        float best = 1e9f;
        for (int c = big ? HOME_SONGS : HOME_RECENT; c <= (big ? HOME_FOLDERS : HOME_FAVORITES); c++) {
            UiRect b = app_home_card_rect(c);
            float d = fabsf((b.x + b.w * 0.5f) - (a.x + a.w * 0.5f));
            if (d < best) {
                best = d;
                to = c;
            }
        }
    }
    if (to >= 0)
        app->list.selected = to;
}

static int home_card_at(float x, float y)
{
    for (int c = 0; c < HOME_COUNT; c++)
        if (ui_rect_contains(app_home_card_rect(c), x, y))
            return c;
    return -1;
}

static void go_back(App *app)
{
    if (app_view(app) == VIEW_FOLDERS && !browser_at_root(&app->browser)) {
        app->button_flash[BTN_BACK] = FLASH_FRAMES;
        app->folder_dir = -1;
        browser_go_up(&app->browser);
        return;
    }
    if (app->nav_depth > 1) {
        app->button_flash[BTN_BACK] = FLASH_FRAMES;
        pop_view(app);
    }
}

static void run_state_action(App *app)
{
    Browser *b = &app->browser;
    ListMode mode = app_list_mode(app);
    if (mode != LIST_MISSING && mode != LIST_ERROR && mode != LIST_EMPTY)
        return;
    app->button_flash[BTN_STATE_ACTION] = FLASH_FRAMES;

    if (app_view(app) == VIEW_PLAYLIST_SONGS || (app_view(app) == VIEW_AUTO && mode == LIST_EMPTY)) {
        go_back(app);
        return;
    }
    if (app_view(app) != VIEW_FOLDERS) {
        library_scan(&app->library, false);
        return;
    }
    if (mode == LIST_EMPTY && !browser_at_root(b)) {
        go_back(app);
    } else {
        app->folder_dir = 0;
        browser_open(b, mode == LIST_EMPTY ? b->path : b->root, NULL);
    }
}

/* ---- Folder loading results ------------------------------------------------------------------ */

static void on_folder_loaded(App *app)
{
    rebuild_folder_rows(app);
    if (app_view(app) != VIEW_FOLDERS)
        return;
    const Browser *b = &app->browser;
    int row = folder_row_of_entry(app, browser_find(b, b->focus_name));
    end_select(app);
    listview_reset(&app->list, app->folder_row_count, row >= 0 ? row : 0);
    start_list_transition(app, app->folder_dir);
}

static void on_folder_failed(App *app)
{
    const Browser *b = &app->browser;
    if (b->state == BROWSER_MISSING || b->state == BROWSER_ERROR) {
        rebuild_folder_rows(app);
        if (app_view(app) == VIEW_FOLDERS) {
            end_select(app);
            listview_reset(&app->list, 0, 0);
        }
        return;
    }
    if (b->error_code == ENOENT)
        show_toast(app, TOAST_ERROR, "That folder is no longer on the SD card.");
    else
        show_toast(app, TOAST_ERROR, "Couldn't open that folder (error %d).", b->error_code);
}

/* ---- Computer transfer -------------------------------------------------------------------------- */

/* The web page is about to change a file or folder: close the playing (or next) song if it is there. */
static bool under(const char *song, const char *path)
{
    size_t n = strlen(path);
    return song[0] && strncmp(song, path, n) == 0 && (song[n] == '\0' || song[n] == '/');
}

static void release_for_web(const char *path, void *context)
{
    App *app = context;
    files_wait(); /* lyrics may be being read */
    if (!app->audio_ok)
        return;
    if (under(app->next_path, path)) {
        audio_forget_next();
        app->next_path[0] = '\0';
        app->next_request = 0;
        app->next_for = 0;
    }
    const PlayerTrack *track = player_current(&app->player);
    if (track && under(track->path, path) && audio_current(app)) {
        if (!app->web_restart) {
            app->web_restart = true;
            app->web_restart_ms = app_position_ms(app);
        }
        audio_release_file();
    }
}

static void start_transfer(App *app)
{
    app->button_flash[BTN_TRANSFER_ACTION] = FLASH_FRAMES;
    if (!app->transfer)
        app->transfer = transfer_create();
    if (!app->transfer) {
        show_toast(app, TOAST_ERROR, "Not enough memory to start the transfer.");
        return;
    }
    /* The page takes the app's colours: light or dark, and the accent. */
    static char theme_json[2048];
    if (!theme_web_json(app->settings.theme, theme_json, sizeof theme_json))
        theme_json[0] = '\0';
    const TransferPaths paths = { MUSIC_ROOT, TAG_EDITS_FILE, PLAYLIST_DIR, PLAYLIST_EXPORT_DIR,
                                  theme_json[0] ? theme_json : NULL };
    transfer_set_release(app->transfer, release_for_web, app);
    transfer_start(app->transfer, &paths);
    transfer_status(app->transfer, &app->transfer_status);
}

static void open_transfer(App *app)
{
    if (offline_blocks(app))
        return;
    if (app->settings_open)
        close_settings(app);
    app->now_open = false;
    app->transfer_open = true;
    drop_next(app, true); /* the computer may change any file */
    cancel_touch(app);
    start_transfer(app);
}

/* Stops the server; when the Music folder changed, the library and folder view catch up. */
static void close_transfer(App *app)
{
    app->button_flash[BTN_BACK] = FLASH_FRAMES;
    int changes = 0;
    if (app->transfer) {
        transfer_status(app->transfer, &app->transfer_status);
        changes = app->transfer_status.changes;
        /* Songs changed on the page: their cached details are out of date. */
        char *const *edited = NULL;
        int count = transfer_edited(app->transfer, &edited);
        for (int i = 0; i < count; i++)
            library_forget(&app->library, edited[i]);
        library_reload_edits(&app->library);
        transfer_stop(app->transfer);
    }
    app->transfer_open = false;
    cancel_touch(app);
    if (changes > 0) {
        library_scan(&app->library, false);
        Browser *b = &app->browser;
        if (b->state != BROWSER_NONE) {
            app->folder_dir = 0;
            browser_open(b, browser_at_root(b) ? b->root : b->path, NULL);
        }
        show_toast(app, TOAST_INFO, "Updating the library with the changes from your computer...");
        app->cover_path[0] = '\0'; /* a new picture may have arrived */
        app->lyrics_song[0] = '\0'; /* and lyrics files */
    }
}

static void press_transfer_action(App *app)
{
    if (app->transfer_status.state == TRANSFER_RUNNING)
        close_transfer(app);
    else
        start_transfer(app); /* Try again */
}

static void handle_transfer_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_B | KEY_START | KEY_SELECT)) {
        close_transfer(app);
        return;
    }
    if ((in->down & KEY_A) && app->transfer_status.state != TRANSFER_RUNNING)
        start_transfer(app);
    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
}

/* ---- Local share: to and from another 3DS ------------------------------------------------------ */

ShareView app_share_view(const App *app)
{
    const LinkStatus *l = &app->share_status;
    if (!l->medium_chosen && l->phase != LINK_ERROR && l->phase != LINK_OFF)
        return SHARE_VIEW_CHOOSE;
    switch (l->phase) {
    case LINK_PREPARING:  return SHARE_VIEW_PREPARING;
    case LINK_HOSTING:    return SHARE_VIEW_HOSTING;
    case LINK_SCANNING:   return SHARE_VIEW_SCANNING;
    case LINK_CONNECTING: return SHARE_VIEW_CONNECTING;
    case LINK_ERROR:      return SHARE_VIEW_FAILED;
    case LINK_OFF:        return SHARE_VIEW_CANCELLED;
    case LINK_ACTIVE:     break;
    }
    switch (l->progress.state) {
    case SHARE_WAITING:
    case SHARE_OFFERING:  return SHARE_VIEW_WAITING;
    case SHARE_OFFERED:   return SHARE_VIEW_OFFER;
    case SHARE_SENDING:   return SHARE_VIEW_MOVING;
    case SHARE_DONE:      return SHARE_VIEW_DONE;
    case SHARE_DECLINED:  return SHARE_VIEW_DECLINED;
    case SHARE_STOPPED:   return SHARE_VIEW_STOPPED;
    case SHARE_CANCELLED: return SHARE_VIEW_CANCELLED;
    default:              return SHARE_VIEW_FAILED;
    }
}

const char *app_share_error(const App *app)
{
    const LinkStatus *l = &app->share_status;
    if (l->phase == LINK_ERROR)
        return l->error;
    return l->progress.error;
}

UiRect app_share_row_rect(int index)
{
    return (UiRect){ 16.0f, 66.0f + (float)index * 32.0f, 288.0f, 30.0f };
}

UiRect app_share_choice_rect(int index)
{
    return (UiRect){ 16.0f, 58.0f + (float)index * 46.0f, 288.0f, 42.0f };
}

/* Going on with the other 3DS: B stops it (and the screen stays, to say so) rather than closing. */
static bool share_busy(const App *app)
{
    ShareView v = app_share_view(app);
    return v == SHARE_VIEW_WAITING || v == SHARE_VIEW_MOVING || v == SHARE_VIEW_OFFER;
}

static void open_share(App *app)
{
    if (app->settings_open)
        close_settings(app);
    close_visualizer_picker(app);
    app->now_open = false;
    app->share_open = true;
    app->share_pick = 0;
    app->share_done_seen = false;
    app->share_playlist[0] = '\0';
    app->share_speed = 0.0f;
    app->share_choice = app->share_medium;
    cancel_touch(app);
    sharelink_status(&app->share_status);
}

/* Local wireless (0) or Wi-Fi (1), on the choice screen. */
static void choose_share_medium(App *app, int index)
{
    if (app_share_view(app) != SHARE_VIEW_CHOOSE || index < 0 || index > 1)
        return;
    app->share_choice = app->share_medium = index;
    sharelink_use(index ? LINK_MEDIUM_WIFI : LINK_MEDIUM_LOCAL);
    sharelink_status(&app->share_status);
}

static void open_share_receive(App *app)
{
    if (offline_blocks(app))
        return;
    open_share(app);
    if (!sharelink_receive(MUSIC_ROOT)) {
        app->share_open = false;
        show_toast(app, TOAST_ERROR, "Not enough memory to start local wireless.");
        return;
    }
    sharelink_status(&app->share_status);
}

/* The options menu's "Send to a 3DS": the menu's songs, playlist or folder. */
static void send_menu_items(App *app)
{
    if (offline_blocks(app))
        return;
    static const char *songs[PLAYLIST_MAX_ITEMS];
    char folder[LIBRARY_PATH_MAX], chosen[24];
    LinkRequest request = { SHARE_KIND_SONGS, app->menu_title, songs, 0, NULL, MUSIC_ROOT };
    const BrowserEntry *entry = app_view(app) == VIEW_FOLDERS ? folder_entry(app, app->menu_row) : NULL;
    if (app->menu_playlist >= 0 && app->menu_playlist < app->playlists.count) {
        const Playlist *pl = &app->playlists.lists[app->menu_playlist];
        request.kind = SHARE_KIND_PLAYLIST;
        request.title = pl->name;
        for (int i = 0; i < pl->count && i < PLAYLIST_MAX_ITEMS; i++)
            songs[i] = pl->items[i];
        request.song_count = pl->count < PLAYLIST_MAX_ITEMS ? pl->count : PLAYLIST_MAX_ITEMS;
    } else if (entry && entry->kind == ENTRY_FOLDER) {
        if (!path_join(folder, sizeof folder, app->browser.path, entry->name))
            return;
        request.kind = SHARE_KIND_FOLDER;
        request.title = entry->name;
        request.folder = folder;
    } else {
        request.song_count = menu_songs(app, songs, PLAYLIST_MAX_ITEMS);
        if (request.song_count == 0)
            return;
        if (app->menu_from_select) {
            count_text(chosen, sizeof chosen, request.song_count, "song", "songs");
            request.title = chosen;
        }
    }
    close_menu(app);
    open_share(app);
    bool sending = sharelink_send(&request);
    end_select(app);
    if (!sending) {
        app->share_open = false;
        show_toast(app, TOAST_ERROR, "Not enough memory to send these.");
        return;
    }
    sharelink_status(&app->share_status);
}

/* What arrived goes into the library; a playlist is made from its songs. */
static void take_in_received(App *app)
{
    const LinkStatus *l = &app->share_status;
    if (l->sending || app->share_done_seen)
        return;
    bool done = app_share_view(app) == SHARE_VIEW_DONE;
    if (!done && l->progress.files_done <= l->progress.files_skipped)
        return; /* nothing new */
    app->share_done_seen = true;
    const ShareOffer *offer = done ? sharelink_received_offer() : NULL;
    if (offer && offer->kind == SHARE_KIND_PLAYLIST && offer->order_count > 0) {
        int index = playlists_create(&app->playlists, offer->title, &app->library);
        if (index >= 0) {
            Playlist *pl = &app->playlists.lists[index];
            for (int i = 0; i < offer->order_count; i++) {
                const char *path = sharelink_received_path(offer->order[i]);
                if (path)
                    playlist_add(pl, path);
            }
            playlists_save(&app->playlists, index, &app->library);
            copy_text(app->share_playlist, sizeof app->share_playlist, pl->name);
            on_playlists_changed(app, -1);
        }
    }
    library_scan(&app->library, false);
    Browser *b = &app->browser;
    if (b->state != BROWSER_NONE) {
        app->folder_dir = 0;
        browser_open(b, browser_at_root(b) ? b->root : b->path, NULL);
    }
    app->cover_path[0] = '\0';  /* a new picture may have arrived */
    app->lyrics_song[0] = '\0'; /* and lyrics files */
}

static void close_share(App *app)
{
    app->button_flash[BTN_BACK] = FLASH_FRAMES;
    sharelink_status(&app->share_status);
    take_in_received(app);
    sharelink_close();
    bool scanned = app->share_done_seen && !app->share_status.sending;
    app->share_open = false;
    cancel_touch(app);
    if (scanned)
        show_toast(app, TOAST_INFO, "Adding what arrived to the library...");
}

static void update_share(App *app)
{
    sharelink_status(&app->share_status);
    ShareView v = app_share_view(app);
    if (v == SHARE_VIEW_MOVING && app->share_status.moving_ms) {
        uint32_t elapsed = (uint32_t)app->now_ms - app->share_status.moving_ms;
        if (elapsed > 800u)
            app->share_speed = (float)app->share_status.progress.done * 1000.0f / (float)elapsed;
    }
    if (v == SHARE_VIEW_DONE)
        take_in_received(app);
    if (app->share_pick >= app->share_status.found_count)
        app->share_pick = app->share_status.found_count > 0 ? app->share_status.found_count - 1 : 0;
}

static void pick_share_sender(App *app, int index)
{
    if (app_share_view(app) != SHARE_VIEW_SCANNING || index < 0 || index >= app->share_status.found_count ||
        index >= SHARE_ROWS_SHOWN)
        return;
    app->share_pick = index;
    sharelink_pick(index);
}

/* A or the main button. */
static void press_share_action(App *app)
{
    app->button_flash[BTN_SHARE_ACTION] = FLASH_FRAMES;
    switch (app_share_view(app)) {
    case SHARE_VIEW_SCANNING:
        if (app->share_status.found_count > 0)
            pick_share_sender(app, app->share_pick);
        else
            close_share(app);
        break;
    case SHARE_VIEW_OFFER:
        sharelink_accept();
        break;
    case SHARE_VIEW_WAITING:
    case SHARE_VIEW_MOVING:
        sharelink_cancel();
        break;
    default:
        close_share(app);
        break;
    }
}

/* B, Back, or No thanks. */
static void press_share_back(App *app)
{
    ShareView v = app_share_view(app);
    if (v == SHARE_VIEW_OFFER) {
        app->button_flash[BTN_SHARE_ALT] = FLASH_FRAMES;
        sharelink_decline();
    } else if (share_busy(app)) {
        sharelink_cancel();
    } else {
        close_share(app);
    }
}

static void handle_share_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_B | KEY_START | KEY_SELECT)) {
        press_share_back(app);
        return;
    }
    if (app_share_view(app) == SHARE_VIEW_CHOOSE) {
        if (in->down & (KEY_UP | KEY_DOWN))
            app->share_choice = (in->down & KEY_DOWN) ? 1 : 0;
        if (in->down & KEY_A) {
            choose_share_medium(app, app->share_choice);
            return;
        }
    }
    if (app_share_view(app) == SHARE_VIEW_SCANNING) {
        int count = app->share_status.found_count < SHARE_ROWS_SHOWN ? app->share_status.found_count : SHARE_ROWS_SHOWN;
        if ((in->down & KEY_DOWN) && app->share_pick + 1 < count)
            app->share_pick++;
        if ((in->down & KEY_UP) && app->share_pick > 0)
            app->share_pick--;
    }
    if (in->down & KEY_A)
        press_share_action(app);
    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
}

/* ---- Settings ---------------------------------------------------------------------------------- */

static void open_help(App *app)
{
    app->help_open = true;
    cancel_touch(app);
}

static void open_credits(App *app, bool changes)
{
    if (changes)
        screen_read_changes();
    app->credits_open = true;
    app->credits_changes = changes;
    app->credits_scroll = 0.0f;
    cancel_touch(app);
}

static void scroll_credits(App *app, float to)
{
    float most = screen_credits_height(app) - CREDITS_VIEW_H;
    app->credits_scroll = to < 0.0f ? 0.0f : (to > most ? (most > 0.0f ? most : 0.0f) : to);
}

/* What each Settings page shows, in order. */
typedef struct {
    const char *title;
    int         first, count; /* a run of SettingRow values */
} SettingsPageInfo;

static const SettingsPageInfo k_settings_pages[SETTINGS_PAGE_COUNT] = {
    [SETTINGS_PAGE_MAIN]    = { "Settings", SETTING_CAT_LOOK, SETTING_CAT_ABOUT - SETTING_CAT_LOOK + 1 },
    [SETTINGS_PAGE_LOOK]    = { "Appearance", SETTING_THEME, SETTING_LANGUAGE - SETTING_THEME + 1 },
    [SETTINGS_PAGE_MUSIC]   = { "Music", SETTING_LIBRARY, SETTING_SEEK - SETTING_LIBRARY + 1 },
    [SETTINGS_PAGE_CONNECT] = { "Connections", SETTING_TRANSFER, SETTING_RECEIVE - SETTING_TRANSFER + 1 },
    [SETTINGS_PAGE_BATTERY] = { "Battery saving", SETTING_SAVER, SETTING_COUNT - SETTING_SAVER },
    [SETTINGS_PAGE_ABOUT]   = { "Help & about", SETTING_HELP, SETTING_CREDITS - SETTING_HELP + 1 },
};

/* The page each category row opens, and back. */
static int settings_page_of(int category)
{
    switch (category) {
    case SETTING_CAT_LOOK:    return SETTINGS_PAGE_LOOK;
    case SETTING_CAT_MUSIC:   return SETTINGS_PAGE_MUSIC;
    case SETTING_CAT_CONNECT: return SETTINGS_PAGE_CONNECT;
    case SETTING_BATTERY:     return SETTINGS_PAGE_BATTERY;
    case SETTING_CAT_ABOUT:   return SETTINGS_PAGE_ABOUT;
    default:                  return -1;
    }
}

const char *app_settings_page_title(int page)
{
    return page >= 0 && page < SETTINGS_PAGE_COUNT ? k_settings_pages[page].title : "Settings";
}

static void show_settings_page(App *app, int page, int select_row)
{
    int dir = page == SETTINGS_PAGE_MAIN ? -1 : 1;
    app->settings_page = page;
    listview_reset(&app->settings_list, app_settings_rows(app), select_row);
    app->anim.settings_highlight = (float)(select_row * SETTINGS_ROW_H);
    app->anim.settings_page = app->settings.animations ? 0.0f : 1.0f;
    app->anim.settings_page_dir = dir;
    cancel_touch(app);
}

static void open_settings(App *app)
{
    close_visualizer_picker(app);
    app->settings_open = true;
    app->settings_page = SETTINGS_PAGE_MAIN;
    listview_reset(&app->settings_list, app_settings_rows(app), 0);
    app->anim.settings_highlight = 0.0f;
    app->anim.settings_page = 1.0f;
    cancel_touch(app);
}

/* Closing saves any changes, so they survive the next launch. */
static void close_settings(App *app)
{
    app->settings_open = false;
    app->button_flash[BTN_BACK] = FLASH_FRAMES;
    cancel_touch(app);
    app->settings_save_wanted = true;
}

/* Back (B or the header button): from a page to the categories (on the one it came from), else close. */
static void settings_back(App *app)
{
    if (app->settings_page != SETTINGS_PAGE_MAIN) {
        app->button_flash[BTN_BACK] = FLASH_FRAMES;
        int row = 0;
        for (int c = SETTING_CAT_LOOK; c <= SETTING_CAT_ABOUT; c++)
            if (settings_page_of(c) == app->settings_page)
                row = c - SETTING_CAT_LOOK;
        show_settings_page(app, SETTINGS_PAGE_MAIN, row);
    } else {
        close_settings(app);
    }
}

int app_settings_rows(const App *app)
{
    int page = app->settings_page >= 0 && app->settings_page < SETTINGS_PAGE_COUNT ? app->settings_page : 0;
    return k_settings_pages[page].count;
}

int app_setting_at(const App *app, int row)
{
    if (row < 0 || row >= app_settings_rows(app))
        return -1;
    return k_settings_pages[app->settings_page].first + row;
}

/* Makes the lists follow the animation setting. */
static void apply_motion(App *app)
{
    app->list.animate = app->settings.animations;
    app->settings_list.animate = app->settings.animations;
    app->queue_list.animate = app->settings.animations;
}

static void apply_settings(App *app)
{
    theme_apply(app->settings.theme, app->settings.accent);
    apply_motion(app);
    app->settings_dirty = true;
}

static void set_theme(App *app, ThemeMode mode)
{
    if (app->settings.theme == mode)
        return;
    app->settings.theme = mode;
    apply_settings(app);
}

static void set_accent(App *app, int accent)
{
    if (accent < 0 || accent >= theme_accent_count() || accent == app->settings.accent)
        return;
    app->settings.accent = accent;
    apply_settings(app);
}

/* Compact or Spaced rows in the library lists. */
static void set_list_spaced(App *app, bool on)
{
    if (app->settings.list_spaced == on)
        return;
    app->settings.list_spaced = on;
    app->settings_dirty = true;
    app->list.row_height = app_row_height(app);
    listview_select(&app->list, app->list.selected); /* keep the selection in view at the new size */
    app->list.scroll = app->list.scroll_target;
    app->anim.snap_highlight = true;
}

static void set_clock_12h(App *app, bool on)
{
    if (app->settings.clock_12h == on)
        return;
    app->settings.clock_12h = on;
    app->settings_dirty = true;
}

/* The console's language, when the app has it. */
static int console_language(void)
{
    int language = LANG_ENGLISH;
#ifdef __3DS__
    static const uint8_t of[] = {
        [CFG_LANGUAGE_JP] = LANG_JAPANESE, [CFG_LANGUAGE_EN] = LANG_ENGLISH, [CFG_LANGUAGE_FR] = LANG_FRENCH,
        [CFG_LANGUAGE_DE] = LANG_GERMAN,   [CFG_LANGUAGE_IT] = LANG_ITALIAN, [CFG_LANGUAGE_ES] = LANG_SPANISH,
    };
    u8 is = CFG_LANGUAGE_EN;
    if (R_SUCCEEDED(cfguInit())) {
        if (R_SUCCEEDED(CFGU_GetSystemLanguage(&is)) && is < sizeof of && of[is])
            language = of[is];
        cfguExit();
    }
#endif
    return language;
}

static void apply_language(App *app)
{
    static const struct {
        const unsigned char *file;
        const size_t        *size;
    } files[LANG_COUNT] = {
        [LANG_FRENCH] = { lang_fr_txt, &lang_fr_txt_size },   [LANG_SPANISH] = { lang_es_txt, &lang_es_txt_size },
        [LANG_GERMAN] = { lang_de_txt, &lang_de_txt_size },   [LANG_ITALIAN] = { lang_it_txt, &lang_it_txt_size },
        [LANG_JAPANESE] = { lang_ja_txt, &lang_ja_txt_size },
    };
    int language = app->settings.language == LANG_AUTO ? console_language() : app->settings.language;
    if (!lang_use(language, (const char *)files[language].file, files[language].file ? *files[language].size : 0))
        lang_use(LANG_ENGLISH, NULL, 0);
}

static void set_language(App *app, int language)
{
    app->settings.language = (language + LANG_COUNT) % LANG_COUNT;
    app->settings_dirty = true;
    apply_language(app);
}

/* Songs are measured when they are opened, so it starts with the next one. */
static void set_even_volume(App *app, bool on)
{
    if (app->settings.even_volume == on)
        return;
    app->settings.even_volume = on;
    app->settings_dirty = true;
    audio_set_sound(on, app->settings.equalizer, app->settings.eq_levels);
    drop_next(app, false); /* opened ahead without its loudness: again */
    if (on)
        show_toast(app, TOAST_INFO, "From the next song on, for songs with loudness (ReplayGain) tags.");
}

static void set_equalizer(App *app, int preset)
{
    if (preset < 0 || preset >= EQ_COUNT || preset == app->settings.equalizer)
        return;
    app->settings.equalizer = preset;
    app->settings_dirty = true;
    audio_set_sound(app->settings.even_volume, preset, app->settings.eq_levels);
}

void app_equalizer_changed(App *app)
{
    app->settings_dirty = true;
    audio_set_sound(app->settings.even_volume, app->settings.equalizer, app->settings.eq_levels);
}

void app_effects_changed(App *app)
{
    audio_set_effects(&app->effects);
}

static void set_seek_step(App *app, int index)
{
    if (index < 0 || index >= SEEK_STEP_COUNT || k_seek_steps[index] == app->settings.seek_step)
        return;
    app->settings.seek_step = k_seek_steps[index];
    app->settings_dirty = true;
}

static void set_updates(App *app, bool on)
{
    if (app->settings.updates == on)
        return;
    app->settings.updates = on;
    app->settings_dirty = true;
}

/* The on/off value of a battery saving row ("On" is the first segment). */
static bool battery_flag(const App *app, int setting)
{
    const Settings *s = &app->settings;
    switch (setting) {
    case SETTING_SAVER:      return settings_saver_state(s) == SAVER_ALL;
    case SETTING_ANIMATIONS: return s->animations;
    case SETTING_SMOOTH:     return s->smooth;
    case SETTING_OFFLINE:    return s->offline;
    case SETTING_DIM:        return s->dim;
    case SETTING_SCREEN_OFF: return s->screen_off;
    case SETTING_HALF_RATE:  return s->half_rate;
    default:                 return false;
    }
}

static bool is_battery_setting(int setting)
{
    return setting >= SETTING_SAVER && setting < SETTING_COUNT;
}

static void set_battery_flag(App *app, int setting, bool on)
{
    Settings *s = &app->settings;
    if (setting != SETTING_SAVER && battery_flag(app, setting) == on)
        return;
    switch (setting) {
    case SETTING_SAVER:      settings_set_saver(s, on); break;
    case SETTING_ANIMATIONS: s->animations = on; break;
    case SETTING_SMOOTH:     s->smooth = on; break; /* main.c switches the screens' drawing mode */
    case SETTING_OFFLINE:    s->offline = on; break;
    case SETTING_DIM:        s->dim = on; break;    /* main.c sets the backlight */
    case SETTING_SCREEN_OFF: s->screen_off = on; break;
    case SETTING_HALF_RATE:  s->half_rate = on; break;
    default:                 return;
    }
    apply_settings(app);
    if (s->offline && app->update_quiet) {
        app->update_quiet = false;
        updater_stop();
    }
    if (s->offline && app->lyrics_batch.running)
        app->lyrics_batch.stop = true;
    if (setting == SETTING_DIM && on && !app->can_dim)
        show_toast(app, TOAST_INFO, "This console doesn't let apps dim the screens. Use the Home Menu's brightness.");
    if (setting == SETTING_SAVER)
        show_toast(app, TOAST_INFO, on ? "Battery saving on: every option below is on." :
                                         "Battery saving off: back to the usual look and speed.");
}

/* Offline mode: say why something that needs the network won't start. */
static bool offline_blocks(App *app)
{
    if (!app->settings.offline)
        return false;
    show_toast(app, TOAST_INFO, "Offline mode is on (Settings > Battery saving).");
    return true;
}

static void rescan_library(App *app)
{
    covercache_clear_later(&app->covercache); /* covers are looked at again too */
    library_scan(&app->library, true);
    show_toast(app, TOAST_INFO, "Scanning the Music folder for songs and their details...");
}

static void open_welcome(App *app);

/* Left/Right on a setting. */
static void change_setting(App *app, int row, int delta)
{
    int setting = app_setting_at(app, row);
    if (is_battery_setting(setting)) {
        set_battery_flag(app, setting, delta < 0);
        return;
    }
    switch (setting) {
    case SETTING_THEME:
        set_theme(app, delta < 0 ? THEME_LIGHT : THEME_DARK);
        break;
    case SETTING_ACCENT:
        set_accent(app, app->settings.accent + delta);
        break;
    case SETTING_EVEN_VOLUME:
        set_even_volume(app, delta < 0); /* "On" is the first segment */
        break;
    case SETTING_UPDATES:
        set_updates(app, delta < 0);
        break;
    case SETTING_EQUALIZER:
        set_equalizer(app, app->settings.equalizer + delta);
        break;
    case SETTING_SEEK:
        set_seek_step(app, settings_seek_index(&app->settings) + delta);
        break;
    case SETTING_CLOCK:
        set_clock_12h(app, delta > 0);
        break;
    case SETTING_LANGUAGE:
        set_language(app, app->settings.language + delta);
        break;
    case SETTING_LIST_STYLE:
        set_list_spaced(app, delta > 0);
        break;
    default:
        break;
    }
}

/* A on a setting. */
static void activate_setting(App *app, int row)
{
    int setting = app_setting_at(app, row);
    if (is_battery_setting(setting)) {
        set_battery_flag(app, setting, !battery_flag(app, setting));
        return;
    }
    switch (setting) {
    case SETTING_THEME:
        set_theme(app, app->settings.theme == THEME_DARK ? THEME_LIGHT : THEME_DARK);
        break;
    case SETTING_ACCENT:
        set_accent(app, (app->settings.accent + 1) % theme_accent_count());
        break;
    case SETTING_CAT_LOOK:
    case SETTING_CAT_MUSIC:
    case SETTING_CAT_CONNECT:
    case SETTING_BATTERY:
    case SETTING_CAT_ABOUT:
        show_settings_page(app, settings_page_of(setting), 0);
        break;
    case SETTING_EVEN_VOLUME:
        set_even_volume(app, !app->settings.even_volume);
        break;
    case SETTING_EQUALIZER:
        panel_open(app, PANEL_EQUALIZER);
        break;
    case SETTING_SEEK:
        set_seek_step(app, (settings_seek_index(&app->settings) + 1) % SEEK_STEP_COUNT);
        break;
    case SETTING_CLOCK:
        set_clock_12h(app, !app->settings.clock_12h);
        break;
    case SETTING_LANGUAGE:
        set_language(app, app->settings.language + 1);
        break;
    case SETTING_LIST_STYLE:
        set_list_spaced(app, !app->settings.list_spaced);
        break;
    case SETTING_LIBRARY:
        rescan_library(app);
        break;
    case SETTING_TRANSFER:
        open_transfer(app);
        break;
    case SETTING_RECEIVE:
        open_share_receive(app);
        break;
    case SETTING_LYRICS:
        start_lyrics_batch(app);
        break;
    case SETTING_HELP:
        open_help(app);
        break;
    case SETTING_WELCOME:
        open_welcome(app);
        break;
    case SETTING_UPDATE:
        if (!offline_blocks(app))
            panel_open(app, PANEL_UPDATE);
        break;
    case SETTING_UPDATES:
        set_updates(app, !app->settings.updates);
        break;
    case SETTING_CHANGES:
        open_credits(app, true);
        break;
    case SETTING_CREDITS:
        open_credits(app, false);
        break;
    default:
        break;
    }
}

float app_settings_row_y(const App *app, int row)
{
    return LIST_Y + (float)(row * SETTINGS_ROW_H) - app->settings_list.scroll;
}

UiRect app_settings_segment_rect(float row_y, int segment, int count)
{
    const float x = 142.0f, w = 156.0f;
    float sw = w / (float)count;
    return (UiRect){ x + (float)segment * sw, row_y + 6.0f, sw, 28.0f };
}

UiRect app_settings_swatch_rect(float row_y, int accent)
{
    return (UiRect){ 90.0f + (float)accent * 26.0f, row_y + 3.0f, 26.0f, 34.0f };
}

/* A tap on a settings row: act on the control under the point, if any. */
static void tap_setting(App *app, int row, float x, float y)
{
    float row_y = app_settings_row_y(app, row);
    int setting = app_setting_at(app, row);
    if (is_battery_setting(setting) || setting == SETTING_THEME || setting == SETTING_CLOCK ||
        setting == SETTING_LIST_STYLE || setting == SETTING_EVEN_VOLUME || setting == SETTING_UPDATES) {
        for (int i = 0; i < 2; i++) {
            if (!ui_rect_contains(app_settings_segment_rect(row_y, i, 2), x, y))
                continue;
            if (setting == SETTING_THEME)
                set_theme(app, i == 0 ? THEME_LIGHT : THEME_DARK);
            else if (setting == SETTING_CLOCK)
                set_clock_12h(app, i == 1);
            else if (setting == SETTING_LIST_STYLE)
                set_list_spaced(app, i == 1);
            else if (setting == SETTING_EVEN_VOLUME)
                set_even_volume(app, i == 0);
            else if (setting == SETTING_UPDATES)
                set_updates(app, i == 0);
            else
                set_battery_flag(app, setting, i == 0);
        }
        return;
    }
    switch (setting) {
    case SETTING_SEEK:
        for (int i = 0; i < SEEK_STEP_COUNT; i++)
            if (ui_rect_contains(app_settings_segment_rect(row_y, i, SEEK_STEP_COUNT), x, y))
                set_seek_step(app, i);
        break;
    case SETTING_ACCENT:
        for (int i = 0; i < theme_accent_count(); i++) {
            if (ui_rect_contains(app_settings_swatch_rect(row_y, i), x, y))
                set_accent(app, i);
        }
        break;
    case SETTING_CAT_LOOK:
    case SETTING_CAT_MUSIC:
    case SETTING_CAT_CONNECT:
    case SETTING_CAT_ABOUT:
    case SETTING_BATTERY:
    case SETTING_LIBRARY:
    case SETTING_LANGUAGE:
    case SETTING_EQUALIZER:
    case SETTING_LYRICS:
    case SETTING_TRANSFER:
    case SETTING_RECEIVE:
    case SETTING_HELP:
    case SETTING_WELCOME:
    case SETTING_UPDATE:
    case SETTING_CHANGES:
    case SETTING_CREDITS:
        activate_setting(app, row);
        break;
    default:
        break;
    }
}

static void press_button(App *app, ButtonId id)
{
    switch (id) {
    case BTN_SLEEP:   app->now_focus = NOW_FOCUS_SLEEP; break;
    case BTN_EFFECTS: app->now_focus = NOW_FOCUS_EFFECTS; break;
    case BTN_NP_ADD:  app->now_focus = NOW_FOCUS_ADD; break;
    case BTN_NP_FAVORITE: app->now_focus = NOW_FOCUS_FAVORITE; break;
    case BTN_LYRICS:  app->now_focus = NOW_FOCUS_LYRICS; break;
    case BTN_SHUFFLE: app->now_focus = NOW_FOCUS_SHUFFLE; break;
    case BTN_NP_PREV: app->now_focus = NOW_FOCUS_PREV; break;
    case BTN_NP_PLAY: app->now_focus = NOW_FOCUS_PLAY; break;
    case BTN_NP_NEXT: app->now_focus = NOW_FOCUS_NEXT; break;
    case BTN_REPEAT:  app->now_focus = NOW_FOCUS_REPEAT; break;
    default:          break;
    }

    switch (id) {
    case BTN_BACK:
        if (app->share_open)
            press_share_back(app);
        else if (app->transfer_open)
            close_transfer(app);
        else if (app->settings_open)
            settings_back(app);
        else if (app->vis_open)
            close_visualizer_picker(app);
        else if (app->queue_open)
            close_queue(app);
        else if (app->now_open)
            close_now(app);
        else
            go_back(app);
        break;
    case BTN_SETTINGS:
        if (app->settings_open)
            close_settings(app);
        else
            open_settings(app);
        break;
    case BTN_SEARCH:
        open_search(app);
        break;
    case BTN_NOW:
        if (app->queue_open)
            close_queue(app);
        if (app->now_open)
            close_now(app);
        else
            open_now(app);
        break;
    case BTN_PREV:
    case BTN_NP_PREV:      skip(app, -1); break;
    case BTN_PLAY:
    case BTN_NP_PLAY:      toggle_play(app); break;
    case BTN_NEXT:
    case BTN_NP_NEXT:      skip(app, 1); break;
    case BTN_QUEUE:
        if (app->queue_open)
            close_queue(app);
        else
            open_queue(app);
        break;
    case BTN_STATE_ACTION: run_state_action(app); break;
    case BTN_SLEEP:        open_sleep(app); break;
    case BTN_EFFECTS:      panel_open(app, PANEL_EFFECTS); break;
    case BTN_NP_ADD:       open_now_picker(app); break;
    case BTN_NP_FAVORITE: {
        const PlayerTrack *t = player_current(&app->player);
        if (t && library_find(&app->library, t->path) >= 0)
            set_favorite(app, t->path, t->title, !app_is_favorite(app, t->path));
        break;
    }
    case BTN_LYRICS:
        app->button_flash[BTN_LYRICS] = FLASH_FRAMES;
        open_visualizer_picker(app);
        break;
    case BTN_MENU_CLOSE:   close_menu(app); break;
    case BTN_UNDO:           press_undo(app); break;
    case BTN_SELECT_CANCEL:  cancel_select(app); break;
    case BTN_SELECT_ALL:     select_all(app); break;
    case BTN_SELECT_MENU:    open_select_menu(app); break;
    case BTN_REORDER_DONE:   finish_reorder(app, true); break;
    case BTN_TRANSFER_ACTION: press_transfer_action(app); break;
    case BTN_SHARE_ACTION:    press_share_action(app); break;
    case BTN_SHARE_ALT:       press_share_back(app); break;
    case BTN_REORDER_CANCEL: finish_reorder(app, false); break;
    case BTN_SHUFFLE:      toggle_shuffle(app); break;
    case BTN_REPEAT:       cycle_repeat(app); break;
    case BTN_SLEEP_MINUS:  change_sleep_minutes(app, -SLEEP_STEP_MINUTES); break;
    case BTN_SLEEP_PLUS:   change_sleep_minutes(app, SLEEP_STEP_MINUTES); break;
    case BTN_SLEEP_OFF:
        if (app->sleep_end_ms)
            stop_sleep_timer(app, false);
        close_sleep(app);
        break;
    case BTN_SLEEP_START:  start_sleep_timer(app); break;
    default:
        if (id >= BTN_SLEEP_PRESET && id <= BTN_SLEEP_PRESET_LAST)
            app->sleep_minutes = k_sleep_presets[id - BTN_SLEEP_PRESET];
        break;
    }
}

/* ---- Input ------------------------------------------------------------------------------------ */

/* 0 = nothing, 1 = fresh press, 2 = repeat while held. */
static int repeat_key(const AppInput *in, u32 mask, int *hold)
{
    if (in->down & mask) {
        *hold = 0;
        return 1;
    }
    if (!(in->held & mask)) {
        *hold = 0;
        return 0;
    }
    (*hold)++;
    if (*hold < REPEAT_DELAY)
        return 0;
    int interval = *hold >= REPEAT_FAST_AFTER ? REPEAT_FAST_INTERVAL : REPEAT_INTERVAL;
    return ((*hold - REPEAT_DELAY) % interval == 0) ? 2 : 0;
}

int app_repeat_key(const AppInput *in, u32 mask, int *hold)
{
    return repeat_key(in, mask, hold);
}

void app_toggle_play(App *app)
{
    toggle_play(app);
}

void app_skip(App *app, int direction)
{
    skip(app, direction);
}

void app_cancel_touch(App *app)
{
    cancel_touch(app);
}

void app_play_top(App *app, int tab, int index)
{
    const Library *lib = &app->library;
    if (tab == STATS_TAB_SONGS) {
        refresh_auto(app);
        for (int i = 0; i < app->auto_count[AUTO_MOST_PLAYED]; i++)
            if (app->auto_tracks[AUTO_MOST_PLAYED][i] == index) {
                if (player_is_current(&app->player, lib->tracks[index].path))
                    toggle_play(app);
                else
                    play_auto(app, AUTO_MOST_PLAYED, i);
                return;
            }
    } else if (tab == STATS_TAB_ARTISTS && index < lib->artist_count) {
        const LibraryGroup *g = &lib->artists[index];
        play_library_list(app, PLAY_CONTEXT_ARTIST, g->name, g->name, g->tracks, g->count, 0);
    } else if (tab == STATS_TAB_ALBUMS && index < lib->album_count) {
        const LibraryGroup *g = &lib->albums[index];
        play_library_list(app, PLAY_CONTEXT_ALBUM, g->name, g->name, g->tracks, g->count, 0);
    }
}

bool app_save_year_playlist(App *app, const Year *year)
{
    enum { SONGS = 50 };
    int tracks[SONGS];
    int n = year_top_tracks(year, &app->library, tracks, SONGS);
    char name[PLAYLIST_NAME_MAX];
    snprintf(name, sizeof name, T("My %d"), year->year);
    int index = n > 0 ? playlists_create(&app->playlists, name, &app->library) : -1;
    if (index < 0) {
        show_toast(app, TOAST_ERROR, "Couldn't save the playlist to the SD card.");
        return false;
    }
    for (int i = 0; i < n; i++)
        playlist_add(&app->playlists.lists[index], app->library.tracks[tracks[i]].path);
    bool ok = playlists_save(&app->playlists, index, &app->library);
    copy_text(name, sizeof name, app->playlists.lists[index].name);
    if (ok)
        show_toast(app, TOAST_INFO, n == 1 ? "Made \"%s\" with this song." : "Made \"%s\" with %d songs.", name, n);
    else
        show_toast(app, TOAST_ERROR, "Couldn't save \"%s\" to the SD card.", name);
    on_playlists_changed(app, -1);
    return ok;
}

void app_open_most_played(App *app)
{
    panel_close(app);
    if (app_view(app) != VIEW_HOME)
        return;
    refresh_auto(app);
    push_view(app, VIEW_AUTO, AUTO_MOST_PLAYED, k_auto_keys[AUTO_MOST_PLAYED]);
}

static ButtonId button_at(const App *app, float x, float y)
{
    UiRect undo;
    if (app_button_rect(app, BTN_UNDO, &undo) && ui_rect_contains(undo, x, y))
        return BTN_UNDO; /* it lies over the rest */
    for (int id = 0; id < BTN_COUNT; id++) {
        UiRect r;
        if (app_button_rect(app, (ButtonId)id, &r) && ui_rect_contains(r, x, y))
            return (ButtonId)id;
    }
    return BTN_NONE;
}

/* Lists in A-Z order, where dragging the scroll bar lands on the first entry of each letter. */
static bool list_is_alphabetical(const App *app)
{
    switch (app_view(app)) {
    case VIEW_SONGS:
    case VIEW_ARTISTS:
    case VIEW_ALBUMS:
    case VIEW_FOLDERS:
        return true;
    default:
        return false;
    }
}

/* The letter a row files under: A-Z for Latin letters, # for digits and signs, else its first character. */
static void row_initial(const App *app, int row, char *out, size_t size)
{
    ListRow r;
    app_list_row(app, row, &r);
    const unsigned char *t = (const unsigned char *)r.title;
    if (size < 2)
        return;
    if ((*t >= 'a' && *t <= 'z') || (*t >= 'A' && *t <= 'Z')) {
        out[0] = (char)(*t & ~0x20);
        out[1] = '\0';
    } else if (*t >= 0x80) {
        size_t n = 1;
        while (n < size - 1 && (t[n] & 0xC0) == 0x80)
            n++;
        memcpy(out, t, n);
        out[n] = '\0';
    } else {
        out[0] = '#';
        out[1] = '\0';
    }
    /* Folder views list folders first: keep them apart from files with the same letter. */
    if (app_view(app) == VIEW_FOLDERS && r.icon == ROW_ICON_FOLDER && strlen(out) + 1 < size)
        strcat(out, "/");
}

/* The stylus on the scroll bar: jump to that part of the list (to a letter's first entry in A-Z lists). */
static void scrub_list_to(App *app, float y)
{
    ListView *lv = &app->list;
    if (lv->count <= 0)
        return;
    float fraction = (y - LIST_SCROLL_TRACK_Y) / LIST_SCROLL_TRACK_H;
    if (fraction < 0.0f)
        fraction = 0.0f;
    if (fraction > 1.0f)
        fraction = 1.0f;
    int row = (int)(fraction * (float)(lv->count - 1) + 0.5f);
    app->scrub_initial[0] = '\0';
    if (list_is_alphabetical(app)) {
        char letter[8], other[8];
        row_initial(app, row, letter, sizeof letter);
        while (row > 0) {
            row_initial(app, row - 1, other, sizeof other);
            if (strcmp(other, letter) != 0)
                break;
            row--;
        }
        size_t len = strlen(letter);
        if (len > 0 && letter[len - 1] == '/')
            letter[len - 1] = '\0'; /* the folder marker isn't shown */
        copy_text(app->scrub_initial, sizeof app->scrub_initial, letter);
    }
    float max = listview_max_scroll(lv);
    float scroll = (float)row * lv->row_height;
    if (scroll > max)
        scroll = max;
    lv->scroll = lv->scroll_target = scroll;
    lv->velocity = 0.0f;
    lv->selected = row;
    app->anim.snap_highlight = true;
}

static bool in_list_area(float y)
{
    return y >= LIST_Y && y < LIST_Y + LIST_H;
}

/* ---- The first-launch welcome (welcome.c draws it) ------------------------------------------------ */

static void welcome_go(App *app, int step, int dir)
{
    if (step < 0 || step >= WELCOME_COUNT)
        return;
    app->welcome_step = step;
    app->welcome_dir = dir;
    app->anim.welcome_turn = app->settings.animations ? 0.0f : 1.0f;
    switch (step) {
    case WELCOME_THEME:
        app->welcome_choice = app->settings.theme == THEME_DARK ? 1 : 0;
        break;
    case WELCOME_ACCENT:
        app->welcome_choice = app->settings.accent;
        break;
    case WELCOME_LYRICS:
        /* Yes by default when the 3DS can go online now. */
        if (!app->welcome_lyrics_asked) {
            app->welcome_lyrics_asked = true;
            app->welcome_lyrics = welcome_lyrics_possible();
        }
        if (app->welcome_lyrics && !welcome_lyrics_possible())
            app->welcome_lyrics = false;
        app->welcome_choice = app->welcome_lyrics ? 0 : 1;
        break;
    default:
        app->welcome_choice = 0;
        break;
    }
}

static void open_welcome(App *app)
{
    app->welcome_open = true;
    app->welcome_lyrics_asked = false; /* shown again from Settings: ask afresh */
    app->welcome_pressed = WELCOME_HIT_NONE;
    welcome_go(app, WELCOME_HELLO, 1);
    app->anim.welcome = 1.0f;
    app->anim.welcome_turn = 1.0f;
}

static void welcome_choose(App *app, int choice)
{
    if (choice < 0 || choice >= welcome_choice_count((WelcomeStep)app->welcome_step))
        return;
    switch (app->welcome_step) {
    case WELCOME_THEME:
        set_theme(app, choice == 1 ? THEME_DARK : THEME_LIGHT);
        break;
    case WELCOME_ACCENT:
        set_accent(app, choice);
        break;
    case WELCOME_LYRICS:
        if (choice == 0 && !welcome_lyrics_possible())
            return;
        app->welcome_lyrics = choice == 0;
        break;
    default:
        break;
    }
    app->welcome_choice = choice;
}

/* Done or skipped: it isn't shown again. */
static void finish_welcome(App *app)
{
    app->welcome_open = false;
    app->welcome_pressed = WELCOME_HIT_NONE;
    app->settings.welcomed = true;
    app->settings_dirty = true;
    app->settings_save_wanted = true;
    if (app->welcome_lyrics) {
        if (welcome_lyrics_possible())
            app->welcome_lyrics_pending = true; /* once the library is ready */
        else
            show_toast(app, TOAST_WARNING, "Not connected to Wi-Fi: find lyrics later in Settings > Music > Lyrics.");
    }
}

static void welcome_next(App *app)
{
    if (app->welcome_step >= WELCOME_DONE)
        finish_welcome(app);
    else
        welcome_go(app, app->welcome_step + 1, 1);
}

static void welcome_back(App *app)
{
    if (app->welcome_step > WELCOME_HELLO)
        welcome_go(app, app->welcome_step - 1, -1);
}

static void handle_welcome_keys(App *app, const AppInput *in)
{
    u32 d = in->down;
    if (d & KEY_START) {
        finish_welcome(app); /* Skip */
        return;
    }
    if (d & KEY_A) {
        welcome_next(app);
        return;
    }
    if (d & KEY_B) {
        welcome_back(app);
        return;
    }
    int count = welcome_choice_count((WelcomeStep)app->welcome_step);
    if (count == 0) {
        /* Pages without choices: Left and Right turn them too. */
        if (d & KEY_RIGHT)
            welcome_next(app);
        else if (d & KEY_LEFT)
            welcome_back(app);
        return;
    }
    int c = app->welcome_choice;
    if (app->welcome_step == WELCOME_ACCENT) {
        if (d & KEY_LEFT)
            c = (c + count - 1) % count;
        if (d & KEY_RIGHT)
            c = (c + 1) % count;
        if (d & KEY_UP)
            c = (c + count - 4) % count; /* rows of four */
        if (d & KEY_DOWN)
            c = (c + 4) % count;
    } else {
        if (d & (KEY_LEFT | KEY_UP))
            c = 0;
        if (d & (KEY_RIGHT | KEY_DOWN))
            c = 1;
    }
    if (c != app->welcome_choice)
        welcome_choose(app, c);
}

/* Options answer at once; Next, Back and Skip when the stylus lifts on them. */
static void welcome_touch(App *app, bool started, bool ended, float x, float y)
{
    if (started) {
        int hit = welcome_hit(app, x, y);
        app->welcome_pressed = hit;
        if (hit >= 0)
            welcome_choose(app, hit);
    } else if (ended) {
        int pressed = app->welcome_pressed;
        app->welcome_pressed = WELCOME_HIT_NONE;
        if (pressed < WELCOME_HIT_NONE && welcome_hit(app, x, y) == pressed) {
            if (pressed == WELCOME_HIT_NEXT)
                welcome_next(app);
            else if (pressed == WELCOME_HIT_BACK)
                welcome_back(app);
            else
                finish_welcome(app);
        }
    }
}

/* The lyrics asked for in the welcome start when the first library scan is done. */
static void update_welcome_lyrics(App *app)
{
    if (!app->welcome_lyrics_pending || app->library.scanning || app->library.state != LIBRARY_READY)
        return;
    app->welcome_lyrics_pending = false;
    if (app->library.count > 0)
        start_lyrics_batch(app);
    else
        show_toast(app, TOAST_INFO, "No songs yet. Once you add some, Settings > Music > Lyrics finds their lyrics.");
}

static void handle_touch(App *app, const AppInput *in)
{
    bool started = in->touching && !app->was_touching;
    bool ended = !in->touching && app->was_touching;
    app->was_touching = in->touching;

    if (in->touching) {
        app->touch_x = (float)in->touch_x;
        app->touch_y = (float)in->touch_y;
    }
    float x = app->touch_x;
    float y = app->touch_y;

    if (app->welcome_open) {
        welcome_touch(app, started, ended, x, y);
        return;
    }

    if (app->recap.open) {
        recap_touch(app, started, ended, x, y);
        return;
    }

    if (app->panel.open) {
        panel_touch(app, in->touching, started, ended, x, y);
        return;
    }

    if (started) {
        app->touch_button = BTN_NONE;
        app->touch_in_list = false;
        app->touch_in_settings = false;

        if (app->help_open) {
            app->help_open = false; /* any tap closes the controls overlay */
            return;
        }
        if (app->credits_open) {
            /* A drag inside the window scrolls it; a tap outside closes it. */
            if (ui_rect_contains(CREDITS_PANEL, x, y)) {
                app->touch_in_credits = true;
                app->credits_touch_y = y;
                app->credits_touch_scroll = app->credits_scroll;
            } else {
                app->credits_open = false;
            }
            return;
        }

        ButtonId hit = button_at(app, x, y);
        app->touch_lyrics = false;
        app->touch_lyrics_drag = false;
        if (now_screen_shown(app) && !app->sleep_open && !app->menu_open && app_lyrics_shown(app) &&
            !ui_rect_contains(NOW_BAR_TOUCH, x, y)) {
            /* On Now Playing, even a drag that starts on a button can scroll the lyrics. */
            app->touch_lyrics = true;
            app->touch_lyrics_y0 = y;
        }
        if (hit != BTN_NONE) {
            app->touch_button = hit;
            app->touch_over_button = true;
        } else if (app->sleep_open) {
            if (!ui_rect_contains(SLEEP_PANEL, x, y))
                close_sleep(app); /* a tap outside the window closes it */
        } else if (app->menu_open) {
            float list_y = app_menu_list_y(app);
            if (!ui_rect_contains(app_menu_panel(app), x, y)) {
                close_menu(app);
            } else if (y >= list_y && y < list_y + app->menu_list.view_height) {
                app->touch_in_menu = true;
                listview_touch_down(&app->menu_list, y - list_y);
            }
        } else if (app->vis_open && !app->settings_open) {
            if (y < VIS_LIST_Y) {
                for (int mode = 0; mode < 2; mode++)
                    if (ui_rect_contains(app_vis_theme_rect(mode), x, y))
                        set_theme(app, mode == 1 ? THEME_DARK : THEME_LIGHT);
            } else {
                app->touch_in_vis = true;
                app->vis_touch_x = x;
                listview_touch_down(&app->vis_list, y - VIS_LIST_Y);
            }
        } else if (app->settings_open) {
            if (y >= LIST_Y) {
                app->touch_in_settings = true;
                listview_touch_down(&app->settings_list, y - LIST_Y);
            }
        } else if (app->queue_open) {
            if (in_list_area(y)) {
                int row = listview_row_at(&app->queue_list, y - LIST_Y);
                if (row >= 1 && x >= QUEUE_GRIP_X && app->queue_list.count > 2) {
                    /* The grip: the song follows the stylus. */
                    listview_select(&app->queue_list, row);
                    app->queue_moving = true;
                    app->touch_queue_drag = true;
                } else {
                    app->touch_in_queue = true;
                    app->queue_hold = 0;
                    listview_touch_down(&app->queue_list, y - LIST_Y);
                }
            }
        } else if (app->now_open) {
            if (ui_rect_contains(NOW_BAR_TOUCH, x, y) && app_can_seek(app)) {
                app->scrubbing = true;
                app->scrub_by_touch = true;
                app->scrub_ms = timebar_position(app, x);
            }
        } else if (app->transfer_open) {
            /* modal: touches outside its buttons do nothing */
        } else if (app->share_open) {
            /* the list of 3DS consoles found: a tap joins one */
            int count = app->share_status.found_count < SHARE_ROWS_SHOWN ? app->share_status.found_count
                                                                          : SHARE_ROWS_SHOWN;
            for (int i = 0; i < count && app_share_view(app) == SHARE_VIEW_SCANNING; i++)
                if (ui_rect_contains(app_share_row_rect(i), x, y))
                    pick_share_sender(app, i);
            for (int i = 0; i < 2 && app_share_view(app) == SHARE_VIEW_CHOOSE; i++)
                if (ui_rect_contains(app_share_choice_rect(i), x, y))
                    choose_share_medium(app, i);
        } else if (app->reorder_active) {
            if (in_list_area(y))
                app->touch_reorder = true; /* the song follows the stylus */
        } else if (in_list_area(y) && app_view(app) == VIEW_HOME) {
            app->home_pressed = home_card_at(x, y);
            app->touch_hold = 0;
        } else if (in_list_area(y) && app_list_mode(app) == LIST_ENTRIES && x >= LIST_SCROLL_TOUCH_X &&
                   listview_max_scroll(&app->list) > 0.0f) {
            app->scrub_list = true;
            scrub_list_to(app, y);
        } else if (in_list_area(y) && app_list_mode(app) == LIST_ENTRIES) {
            app->touch_in_list = true;
            listview_touch_down(&app->list, y - LIST_Y);
        }
        return;
    }

    if (in->touching) {
        if (app->touch_lyrics) {
            float dy = y - app->touch_lyrics_y0;
            if (!app->touch_lyrics_drag && (dy > 10.0f || dy < -10.0f)) {
                app->touch_lyrics_drag = true;
                app->touch_button = BTN_NONE; /* a drag, not a press */
                app->touch_lyrics_y0 = y;
                app->touch_lyrics_from = app->lyrics_manual ? app->lyrics_manual_y : app->anim.lyrics_scroll;
            }
            if (app->touch_lyrics_drag) {
                /* The words follow the stylus: dragging up shows what comes later. */
                scroll_lyrics_to(app, app->touch_lyrics_from - (y - app->touch_lyrics_y0) * 1.5f);
                return;
            }
        }
        if (app->touch_reorder) {
            /* Near the top or bottom edge, keep going one row at a time to scroll. */
            int row = listview_row_at(&app->list, y - LIST_Y);
            float edge = y - LIST_Y;
            float row_h = app->list.row_height;
            if (edge < row_h * 0.5f && app_every(app, 6))
                row = app->list.selected - 1;
            else if (edge > LIST_H - row_h * 0.5f && app_every(app, 6))
                row = app->list.selected + 1;
            if (row >= 0 && row != app->list.selected)
                reorder_to(app, row);
        }
        if (app->home_pressed >= 0) {
            int card = app->home_pressed;
            if (home_card_at(x, y) != card) {
                app->home_pressed = -1; /* slid off the card: nothing happens */
            } else if (row_has_menu(app, card) && ++app->touch_hold >= MENU_HOLD_FRAMES) {
                app->home_pressed = -1;
                open_row_menu(app, card); /* resting on it opens its options */
                return;
            }
        }
        if (app->touch_in_list) {
            listview_touch_move(&app->list, y - LIST_Y);
            /* Resting on a row opens its options. */
            int row = app->list.pressed_row;
            if (row >= 0 && !app->select_active && row_has_menu(app, row) && ++app->touch_hold >= MENU_HOLD_FRAMES) {
                open_row_menu(app, row);
                return;
            }
            if (row < 0)
                app->touch_hold = 0;
        }
        if (app->touch_queue_drag) {
            /* Near the top or bottom edge, keep going one row at a time to scroll. */
            int row = listview_row_at(&app->queue_list, y - LIST_Y);
            float edge = y - LIST_Y;
            if (edge < QUEUE_ROW_H * 0.5f && app_every(app, 6))
                row = app->queue_list.selected - 1;
            else if (edge > LIST_H - QUEUE_ROW_H * 0.5f && app_every(app, 6))
                row = app->queue_list.selected + 1;
            if (row >= 1 && row != app->queue_list.selected)
                queue_move_to(app, row);
        }
        if (app->touch_in_queue) {
            listview_touch_move(&app->queue_list, y - LIST_Y);
            /* Resting on a row opens its options. */
            int row = app->queue_list.pressed_row;
            if (row >= 0 && ++app->queue_hold >= MENU_HOLD_FRAMES) {
                open_queue_menu(app, row);
                return;
            }
            if (row < 0)
                app->queue_hold = 0;
        }
        if (app->touch_in_credits)
            scroll_credits(app, app->credits_touch_scroll + app->credits_touch_y - y);
        if (app->touch_in_menu)
            listview_touch_move(&app->menu_list, y - app_menu_list_y(app));
        if (app->scrub_list)
            scrub_list_to(app, y);
        if (app->touch_in_settings)
            listview_touch_move(&app->settings_list, y - LIST_Y);
        if (app->touch_in_vis)
            listview_touch_move(&app->vis_list, y - VIS_LIST_Y);
        if (app->scrubbing && app->scrub_by_touch)
            app->scrub_ms = timebar_position(app, x);
        if (app->touch_button != BTN_NONE) {
            UiRect r;
            app->touch_over_button = app_button_rect(app, app->touch_button, &r) && ui_rect_contains(r, x, y);
        }
        return;
    }

    if (ended) {
        app->touch_in_credits = false;
        app->touch_lyrics = false;
        app->touch_lyrics_drag = false;
        app->touch_hold = 0;
        app->touch_reorder = false;
        app->scrub_list = false;
        if (app->touch_in_menu) {
            app->touch_in_menu = false;
            int tapped = listview_touch_up(&app->menu_list);
            if (tapped >= 0)
                run_menu_row(app, tapped);
        }
        if (app->home_pressed >= 0) {
            int card = app->home_pressed;
            app->home_pressed = -1;
            app->list.selected = card;
            activate_row(app, card);
        }
        if (app->touch_in_list) {
            app->touch_in_list = false;
            int tapped = listview_touch_up(&app->list);
            if (tapped >= 0 && app->select_active)
                toggle_select(app, tapped);
            else if (tapped >= 0)
                activate_row(app, tapped);
        }
        if (app->touch_queue_drag) {
            app->touch_queue_drag = false;
            app->queue_moving = false;
        }
        if (app->touch_in_queue) {
            app->touch_in_queue = false;
            app->queue_hold = 0;
            int tapped = listview_touch_up(&app->queue_list);
            if (tapped >= 0)
                queue_play_row(app, tapped);
        }
        if (app->touch_in_settings) {
            app->touch_in_settings = false;
            int tapped = listview_touch_up(&app->settings_list);
            if (tapped >= 0)
                tap_setting(app, tapped, x, y);
        }
        if (app->touch_in_vis) {
            app->touch_in_vis = false;
            int tapped = listview_touch_up(&app->vis_list);
            if (tapped >= 0) {
                int col = (int)((x - VIS_GRID_X + VIS_GRID_GAP * 0.5f) / (VIS_TILE_W + VIS_GRID_GAP));
                int index = tapped * VIS_COLS + (col < 0 ? 0 : (col >= VIS_COLS ? VIS_COLS - 1 : col));
                if (index < app_vis_count(app) && ui_rect_contains(app_vis_tile_rect(app, index), x, y)) {
                    app->vis_selected = index;
                    choose_visualizer(app, app_vis_at(app, index));
                }
            }
        }
        if (app->scrubbing && app->scrub_by_touch) {
            app->scrubbing = false;
            app->scrub_by_touch = false;
            seek_to(app, app->scrub_ms);
        }
        if (app->touch_button != BTN_NONE) {
            ButtonId id = app->touch_button;
            app->touch_button = BTN_NONE;
            if (app->touch_over_button && app_button_enabled(app, id))
                press_button(app, id);
        }
    }
}

static void handle_settings_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_START | KEY_SELECT)) {
        close_settings(app);
        return;
    }
    if (in->down & KEY_B) {
        settings_back(app);
        return;
    }

    ListView *lv = &app->settings_list;
    int up = repeat_key(in, KEY_UP, &app->hold_up);
    int down = repeat_key(in, KEY_DOWN, &app->hold_down);
    int left = repeat_key(in, KEY_LEFT, &app->hold_left);
    int right = repeat_key(in, KEY_RIGHT, &app->hold_right);

    if (!app->touch_in_settings) {
        if (up && !down)
            listview_move(lv, -1, up == 1);
        else if (down && !up)
            listview_move(lv, 1, down == 1);
    }

    int row = lv->selected;
    if (left && !right)
        change_setting(app, row, -1);
    else if (right && !left)
        change_setting(app, row, 1);

    if (in->down & KEY_A)
        activate_setting(app, row);
    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
    if (in->down & KEY_Y)
        show_in_list(app);
}

/* Presses the Now Playing control that has the focus. */
static void activate_now_focus(App *app)
{
    switch (app->now_focus) {
    case NOW_FOCUS_SLEEP:   press_button(app, BTN_SLEEP); break;
    case NOW_FOCUS_EFFECTS: press_button(app, BTN_EFFECTS); break;
    case NOW_FOCUS_ADD:     press_button(app, BTN_NP_ADD); break;
    case NOW_FOCUS_FAVORITE: press_button(app, BTN_NP_FAVORITE); break;
    case NOW_FOCUS_LYRICS:  press_button(app, BTN_LYRICS); break;
    case NOW_FOCUS_SHUFFLE: press_button(app, BTN_SHUFFLE); break;
    case NOW_FOCUS_PREV:    press_button(app, BTN_NP_PREV); break;
    case NOW_FOCUS_NEXT:    press_button(app, BTN_NP_NEXT); break;
    case NOW_FOCUS_REPEAT:  press_button(app, BTN_REPEAT); break;
    case NOW_FOCUS_TIMEBAR:
    case NOW_FOCUS_PLAY:
    default:                toggle_play(app); break;
    }
}

/*
 * The D-Pad moves the focus between the sleep timer button, the timebar and the
 * row of controls; A presses the focused control. On the timebar, Left/Right
 * scrub through the song and the jump happens when the button is let go.
 */
static void handle_now_keys(App *app, const AppInput *in)
{
    if (in->down & KEY_START) {
        press_start(app);
        return;
    }
    if (in->down & KEY_SELECT) {
        open_settings(app);
        return;
    }
    if (in->down & KEY_B) {
        close_now(app);
        return;
    }
    if (in->down & KEY_Y) {
        close_now(app); /* Y goes back and forth between the library and Now Playing */
        return;
    }

    int up = repeat_key(in, KEY_UP, &app->hold_up);
    int down = repeat_key(in, KEY_DOWN, &app->hold_down);
    int left = repeat_key(in, KEY_LEFT, &app->hold_left);
    int right = repeat_key(in, KEY_RIGHT, &app->hold_right);
    NowFocus focus = app->now_focus;
    bool in_row = focus >= NOW_FOCUS_SHUFFLE;
    bool in_top = focus <= NOW_FOCUS_SLEEP;

    if (up == 1 && !app->scrubbing)
        focus = in_row ? NOW_FOCUS_TIMEBAR : (in_top ? focus : app->now_top_focus);
    else if (down == 1 && !app->scrubbing)
        focus = in_top ? NOW_FOCUS_TIMEBAR : (in_row ? focus : NOW_FOCUS_PLAY);
    else if (in_top && left == 1 && !right && focus > NOW_FOCUS_FAVORITE)
        focus = (NowFocus)(focus - 1);
    else if (in_top && right == 1 && !left && focus < NOW_FOCUS_SLEEP)
        focus = (NowFocus)(focus + 1);
    else if (in_row && left && !right && focus > NOW_FOCUS_SHUFFLE)
        focus = (NowFocus)(focus - 1);
    else if (in_row && right && !left && focus < NOW_FOCUS_REPEAT)
        focus = (NowFocus)(focus + 1);
    app->now_focus = focus;
    if (focus <= NOW_FOCUS_SLEEP)
        app->now_top_focus = focus; /* Up from the timebar returns to it */

    if (focus == NOW_FOCUS_TIMEBAR && (left || right) && !(left && right) && app_can_seek(app) &&
        !app->scrub_by_touch) {
        if (!app->scrubbing) {
            app->scrub_ms = app_position_ms(app);
            app->scrubbing = true;
            app->scrub_by_touch = false;
        }
        /* Held: half the chosen step, so it moves smoothly. */
        long long step = (long long)app->settings.seek_step * 1000;
        if (left == 2 || right == 2)
            step /= 2;
        app->scrub_ms = clamp_position(app, (long long)app->scrub_ms + (right ? step : -step));
    }
    if (app->scrubbing && !app->scrub_by_touch && !(in->held & (KEY_LEFT | KEY_RIGHT))) {
        app->scrubbing = false;
        seek_to(app, app->scrub_ms);
    }

    if (in->down & KEY_A)
        activate_now_focus(app);
    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
}

static void handle_sleep_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_B | KEY_START | KEY_SELECT)) {
        close_sleep(app);
        return;
    }
    int left = repeat_key(in, KEY_LEFT, &app->hold_left);
    int right = repeat_key(in, KEY_RIGHT, &app->hold_right);
    if (left && !right)
        change_sleep_minutes(app, -SLEEP_STEP_MINUTES);
    else if (right && !left)
        change_sleep_minutes(app, SLEEP_STEP_MINUTES);
    if (in->down & KEY_A)
        start_sleep_timer(app);
    if ((in->down & KEY_X) && app->sleep_end_ms) {
        stop_sleep_timer(app, false);
        close_sleep(app);
    }
}

static void handle_keys(App *app, const AppInput *in)
{
    if (in->down & KEY_START) {
        press_start(app);
        return;
    }
    if (in->down & KEY_SELECT) {
        open_settings(app);
        return;
    }

    if (app_list_mode(app) == LIST_ENTRIES && !app->touch_in_list) {
        int up = repeat_key(in, KEY_UP, &app->hold_up);
        int down = repeat_key(in, KEY_DOWN, &app->hold_down);
        /* Lists page with the D-Pad only; Home's cards follow the Circle Pad too. */
        bool home = app_view(app) == VIEW_HOME;
        int left = repeat_key(in, home ? KEY_LEFT : KEY_DLEFT, &app->hold_left);
        int right = repeat_key(in, home ? KEY_RIGHT : KEY_DRIGHT, &app->hold_right);

        if (home) {
            if (up && !down)
                home_move(app, 0, -1);
            else if (down && !up)
                home_move(app, 0, 1);
            else if (left && !right)
                home_move(app, -1, 0);
            else if (right && !left)
                home_move(app, 1, 0);
        } else {
            if (up && !down)
                listview_move(&app->list, -1, up == 1);
            else if (down && !up)
                listview_move(&app->list, 1, down == 1);

            if (left && !right)
                listview_page(&app->list, -1);
            else if (right && !left)
                listview_page(&app->list, 1);
        }

        /* A acts at once on rows without options; on others, holding it opens them. */
        if (in->down & KEY_A) {
            app->a_hold_row = app->list.selected;
            if (row_has_menu(app, app->a_hold_row)) {
                app->a_hold = 1;
            } else {
                app->a_hold = 0;
                activate_row(app, app->a_hold_row);
            }
        } else if (app->a_hold > 0 && (in->held & KEY_A)) {
            if (++app->a_hold >= MENU_HOLD_FRAMES)
                open_row_menu(app, app->a_hold_row);
        } else if (app->a_hold > 0) {
            app->a_hold = 0;
            activate_row(app, app->a_hold_row);
        }
    } else if (in->down & KEY_A) {
        run_state_action(app);
    }
    if (!(in->held & KEY_A) && app->a_hold < 0)
        app->a_hold = 0;

    if (in->down & KEY_B)
        go_back(app);
    if (in->down & KEY_X)
        toggle_play(app);
    if (in->down & KEY_L)
        skip(app, -1);
    if (in->down & KEY_R)
        skip(app, 1);
    if (in->down & KEY_Y)
        open_now(app);
}

/* ZL and ZR jump back and forward by the seek step, wherever you are (New 3DS models). */
static void handle_seek_keys(App *app, const AppInput *in)
{
    if (app->menu_open || app->help_open || app->credits_open || app->sleep_open || app->scrubbing || !app_can_seek(app))
        return;
    long long step = (long long)app->settings.seek_step * 1000;
    if ((in->down & KEY_ZL) && !(in->down & KEY_ZR))
        seek_to(app, (long long)app_position_ms(app) - step);
    else if ((in->down & KEY_ZR) && !(in->down & KEY_ZL))
        seek_to(app, (long long)app_position_ms(app) + step);
}

static void handle_menu_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_B | KEY_START | KEY_SELECT)) {
        close_menu(app);
        return;
    }
    /* The A press that opened the menu is still held: wait for a fresh one. */
    if (app->a_hold < 0) {
        if (!(in->held & KEY_A))
            app->a_hold = 0;
        return;
    }
    ListView *lv = &app->menu_list;
    int up = repeat_key(in, KEY_UP, &app->hold_up);
    int down = repeat_key(in, KEY_DOWN, &app->hold_down);
    if (!app->touch_in_menu) {
        if (up && !down)
            listview_move(lv, -1, up == 1);
        else if (down && !up)
            listview_move(lv, 1, down == 1);
    }
    if (in->down & KEY_A)
        run_menu_row(app, lv->selected);
    else if (in->down & KEY_X)
        toggle_play(app);
}

static void handle_help_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_A | KEY_B | KEY_SELECT | KEY_START))
        app->help_open = false;
}

static void handle_credits_keys(App *app, const AppInput *in)
{
    if (in->down & (KEY_A | KEY_B | KEY_SELECT | KEY_START)) {
        app->credits_open = false;
        return;
    }
    if (in->down & KEY_X)
        toggle_play(app);
    /* Up/Down (or the Circle Pad) scroll while held; Left/Right a page at a time. */
    float steps = (float)(app->frame_steps > 0 ? app->frame_steps : 1);
    if (in->held & (KEY_DUP | KEY_CPAD_UP))
        scroll_credits(app, app->credits_scroll - 4.0f * steps);
    if (in->held & (KEY_DDOWN | KEY_CPAD_DOWN))
        scroll_credits(app, app->credits_scroll + 4.0f * steps);
    if (in->down & KEY_DLEFT)
        scroll_credits(app, app->credits_scroll - CREDITS_VIEW_H * 0.8f);
    if (in->down & KEY_DRIGHT)
        scroll_credits(app, app->credits_scroll + CREDITS_VIEW_H * 0.8f);
}

/* ---- Animation and redrawing ---------------------------------------------------------------------- */

static float approach(float value, float target, float rate)
{
    float next = value + (target - value) * rate;
    return fabsf(target - next) < 0.002f ? target : next;
}

static unsigned hash_text(const char *s)
{
    unsigned h = 2166136261u;
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

bool app_now_focus_rect(const App *app, NowFocus focus, UiRect *out, float *radius)
{
    static const ButtonId buttons[] = {
        [NOW_FOCUS_FAVORITE] = BTN_NP_FAVORITE,
        [NOW_FOCUS_ADD] = BTN_NP_ADD,       [NOW_FOCUS_LYRICS] = BTN_LYRICS, [NOW_FOCUS_SLEEP] = BTN_SLEEP,
        [NOW_FOCUS_EFFECTS] = BTN_EFFECTS,
        [NOW_FOCUS_TIMEBAR] = BTN_NONE,     [NOW_FOCUS_SHUFFLE] = BTN_SHUFFLE, [NOW_FOCUS_PREV] = BTN_NP_PREV,
        [NOW_FOCUS_PLAY] = BTN_NP_PLAY,     [NOW_FOCUS_NEXT] = BTN_NP_NEXT,  [NOW_FOCUS_REPEAT] = BTN_REPEAT,
    };
    if (focus == NOW_FOCUS_TIMEBAR) {
        *out = (UiRect){ NOW_BAR_X - 16.0f, NOW_BAR_Y - 12.0f, NOW_BAR_W + 32.0f, 44.0f };
        *radius = 10.0f;
        return true;
    }
    if ((unsigned)focus > (unsigned)NOW_FOCUS_REPEAT || buttons[focus] == BTN_NONE)
        return false;
    *out = k_button_rects[buttons[focus]];
    *radius = out->h * 0.32f;
    (void)app;
    return true;
}

/* The focus ring glides from control to control, like the list highlight. */
static void update_focus_ring(App *app, bool on)
{
    AppAnim *a = &app->anim;
    UiRect r;
    float radius;
    if (!app_now_focus_rect(app, app->now_focus, &r, &radius))
        return;
    if (!on || a->focus_snap || a->focus_w <= 0.0f) {
        a->focus_x = r.x, a->focus_y = r.y, a->focus_w = r.w, a->focus_h = r.h, a->focus_r = radius;
        a->focus_snap = false;
        return;
    }
    a->focus_x = approach(a->focus_x, r.x, 0.35f);
    a->focus_y = approach(a->focus_y, r.y, 0.35f);
    a->focus_w = approach(a->focus_w, r.w, 0.35f);
    a->focus_h = approach(a->focus_h, r.h, 0.35f);
    a->focus_r = approach(a->focus_r, radius, 0.35f);
}

/* Home's ring follows the selected card the same way. */
static void update_home_ring(App *app, bool on)
{
    AppAnim *a = &app->anim;
    int card = app->list.selected >= 0 && app->list.selected < HOME_COUNT ? app->list.selected : 0;
    UiRect r = app_home_card_rect(card);
    float radius = card <= HOME_FAVORITES ? 12.0f : 10.0f;
    if (!on || a->home_snap || a->home_w <= 0.0f || app_view(app) != VIEW_HOME) {
        a->home_x = r.x, a->home_y = r.y, a->home_w = r.w, a->home_h = r.h, a->home_r = radius;
        a->home_snap = app_view(app) != VIEW_HOME; /* snap again when Home comes back */
        return;
    }
    a->home_x = approach(a->home_x, r.x, 0.35f);
    a->home_y = approach(a->home_y, r.y, 0.35f);
    a->home_w = approach(a->home_w, r.w, 0.35f);
    a->home_h = approach(a->home_h, r.h, 0.35f);
    a->home_r = approach(a->home_r, radius, 0.35f);
}

static void update_animations(App *app)
{
    AppAnim *a = &app->anim;
    bool on = app->settings.animations;
    update_focus_ring(app, on);
    update_home_ring(app, on);

    float highlight = app->list.selected >= 0 ? (float)app->list.selected * app->list.row_height : 0.0f;
    float settings_highlight = (float)(app->settings_list.selected * SETTINGS_ROW_H);
    if (!on)
        a->settings_page = 1.0f;
    else
        a->settings_page = approach(a->settings_page, 1.0f, 0.25f);
    unsigned title = hash_text(app_header_title(app));

    if (!on) {
        a->splash = app->splash ? 1.0f : 0.0f;
        a->settings = app->settings_open ? 1.0f : 0.0f;
        a->queue = app->queue_open ? 1.0f : 0.0f;
        a->vis = app->vis_open ? 1.0f : 0.0f;
        a->vis_highlight = vis_highlight_x(app->vis_selected);
        a->vis_highlight_y = vis_highlight_y(app->vis_selected);
        a->queue_highlight = (float)(app->queue_list.selected * QUEUE_ROW_H);
        a->now = app->now_open ? 1.0f : 0.0f;
        a->help = app->help_open ? 1.0f : 0.0f;
        a->credits = app->credits_open ? 1.0f : 0.0f;
        a->welcome = app->welcome_open ? 1.0f : 0.0f;
        a->welcome_turn = 1.0f;
        a->sleep = app->sleep_open ? 1.0f : 0.0f;
        a->menu = app->menu_open ? 1.0f : 0.0f;
        a->transfer = app->transfer_open ? 1.0f : 0.0f;
        a->share = app->share_open ? 1.0f : 0.0f;
        a->cover = 1.0f;
        a->lyrics = app_lyrics_shown(app) ? 1.0f : 0.0f;
        a->visual = 1.0f;
        a->lyrics_scroll = app_lyrics_target(app);
        a->menu_highlight = (float)(app->menu_list.selected * MENU_ROW_H);
        a->list_frame = 1000;
        a->title_frame = 1000;
        a->title_hash = title;
        a->highlight = highlight;
        a->settings_highlight = settings_highlight;
        a->snap_highlight = false;
        return;
    }

    a->splash = approach(a->splash, app->splash ? 1.0f : 0.0f, 0.12f);
    a->settings = approach(a->settings, app->settings_open ? 1.0f : 0.0f, 0.25f);
    a->queue = approach(a->queue, app->queue_open ? 1.0f : 0.0f, 0.25f);
    a->vis = approach(a->vis, app->vis_open ? 1.0f : 0.0f, 0.25f);
    a->vis_highlight = approach(a->vis_highlight, vis_highlight_x(app->vis_selected), 0.4f);
    a->vis_highlight_y = approach(a->vis_highlight_y, vis_highlight_y(app->vis_selected), 0.4f);
    a->queue_highlight = approach(a->queue_highlight, (float)(app->queue_list.selected * QUEUE_ROW_H),
                                  app->queue_moving ? 0.6f : 0.4f);
    a->now = approach(a->now, app->now_open ? 1.0f : 0.0f, 0.25f);
    a->help = approach(a->help, app->help_open ? 1.0f : 0.0f, 0.3f);
    a->credits = approach(a->credits, app->credits_open ? 1.0f : 0.0f, 0.3f);
    a->welcome = approach(a->welcome, app->welcome_open ? 1.0f : 0.0f, 0.18f);
    a->welcome_turn = approach(a->welcome_turn, 1.0f, 0.2f);
    a->sleep = approach(a->sleep, app->sleep_open ? 1.0f : 0.0f, 0.3f);
    a->menu = approach(a->menu, app->menu_open ? 1.0f : 0.0f, 0.3f);
    a->transfer = approach(a->transfer, app->transfer_open ? 1.0f : 0.0f, 0.25f);
    a->share = approach(a->share, app->share_open ? 1.0f : 0.0f, 0.25f);
    a->cover = approach(a->cover, 1.0f, 0.15f);
    a->lyrics = approach(a->lyrics, app_lyrics_shown(app) ? 1.0f : 0.0f, 0.18f);
    a->visual = screen_vis_preparing() ? 0.0f : approach(a->visual, 1.0f, 0.12f);
    a->lyrics_scroll = approach(a->lyrics_scroll, app_lyrics_target(app), app->lyrics_manual ? 0.35f : 0.14f);
    a->menu_highlight = approach(a->menu_highlight, (float)(app->menu_list.selected * MENU_ROW_H), 0.4f);
    if (a->list_frame < 1000)
        a->list_frame++;
    if (a->snap_highlight) {
        a->highlight = highlight;
        a->snap_highlight = false;
    } else {
        a->highlight = approach(a->highlight, highlight, 0.4f);
    }
    a->settings_highlight = approach(a->settings_highlight, settings_highlight, 0.4f);
    if (title != a->title_hash) {
        a->title_hash = title;
        a->title_frame = 0;
    } else if (a->title_frame < 1000) {
        a->title_frame++;
    }
}

/* A fingerprint of everything visible, so a still screen needn't be redrawn. */
static int home_covers_shown(const App *app)
{
    int bits = 0;
    for (int k = 0; k < AUTO_COUNT; k++)
        for (int i = 0; i < HOME_COVERS; i++)
            bits = bits * 2 + (app->home_cover_ok[k][i] ? 1 : 0);
    return bits;
}

static unsigned state_signature(const App *app)
{
    const int values[] = {
        app_view(app), app->nav_depth, app->list.count, app->list.selected, (int)app->list.scroll,
        app->list.pressed_row, app->settings_list.selected, (int)app->settings_list.scroll,
        app->settings_list.pressed_row, app->settings_open, app->now_open, app->help_open,
        app->credits_open, app->credits_changes, (int)app->credits_scroll,
        app->welcome_open, app->welcome_step, app->welcome_choice, app->welcome_pressed, app->welcome_lyrics,
        app->toast.frames > 0, (int)hash_text(app->toast.text), (int)app->audio.state, app->audio.paused,
        (int)(app_position_ms(app) / 1000u), (int)app_duration_ms(app), app->player.index,
        (int)app->player.status, (int)app->player.changes, (int)app->library.generation,
        app->library.scanning, library_scan_found(&app->library), app->browser.loading,
        app->browser.state, app->folder_row_count, app->settings.theme, app->settings.accent,
        app->settings.animations, app->settings.smooth, app->settings_page, app->settings.offline, app->settings.updates, app->update_version[0],
        app->settings.dim, app->settings.screen_off, app->settings.half_rate, app->settings.seek_step, app->settings.clock_12h, app->show_perf,
        app->queue_open, app->queue_moving, app->vis_open, app->vis_selected, (int)app->vis_list.scroll,
        app->vis_list.pressed_row, app->queue_list.selected, (int)app->queue_list.scroll,
        app->queue_list.pressed_row, app->queue_list.count, player_queued_count(&app->player),
        app->lyrics_manual, (int)app->lyrics_manual_y, (int)app->anim.focus_x, (int)app->anim.focus_y,
        (int)app->anim.focus_w, (int)app->anim.home_x, (int)app->anim.home_y, (int)app->anim.home_w,
        app->show_perf ? (int)(app->perf_cpu_ms * 10.0f) : 0, app->show_perf ? (int)(app->perf_gpu_ms * 10.0f) : 0,
        app->touch_button, app->touch_over_button,
        app->battery_level, app->battery_percent, app->charging, app->scrubbing, (int)app->audio_request,
        app->now_focus, app->sleep_open, app->sleep_minutes, (int)(app_sleep_remaining_ms(app) / 1000u),
        app->settings.shuffle, app->settings.repeat, app->settings.even_volume, app->settings.equalizer,
        app->select_active, app->select_count, app_undo_shown(app), (int)app->list_covers_changes,
        app->menu_open, app->menu_pick, app->reorder_active, app->scrub_list, (int)hash_text(app->scrub_initial), app->menu_list.selected, (int)app->menu_list.scroll,
        app->menu_list.pressed_row, app->menu_item_count, (int)app->playlists.generation,
        app->search.count, (int)hash_text(app->search_query), app->home_pressed, (int)app->stats.generation,
        (int)app->settings.list_spaced, app->settings.language, home_covers_shown(app),
        (int)hash_text(app->menu_title), app->transfer_open, (int)app->transfer_status.state,
        app->transfer_status.browser_connected, (int)(app->transfer_status.upload_done >> 15),
        app->transfer_status.files_received, app->transfer_status.changes,
        (int)hash_text(app->transfer_status.last_event), (int)hash_text(app->transfer_status.upload_name),
        app->cover_shown, (int)hash_text(app->cover_path), app->lyrics_job.active, app->lyrics_batch.running,
        app->lyrics_batch.checked, app->lyrics_batch.words + app->lyrics_batch.lines + app->lyrics_batch.plain, app->settings.visualizer, (int)hash_text(app->settings.vis_theme), app->theme_generation, app_lyrics_shown(app),
        app_lyrics_shown(app) ? (int)(app_lyrics_time(app) / 40u) : 0,
        app->share_open, app->share_open ? (int)app_share_view(app) : 0, app->share_pick, app->share_choice,
        (int)app->share_status.medium,
        app->share_status.found_count, (int)(app->share_status.progress.done >> 14), app->share_status.progress.files_done,
        (int)hash_text(app->share_status.progress.error), (int)hash_text(app->share_status.peer),
        (int)app->share_status.found[0].code, (int)app->share_status.found[1].code, (int)app->share_status.found[2].code,
        (int)(app->share_speed / 4096.0f), (int)hash_text(app->share_playlist),
    };
    unsigned h = 2166136261u ^ panel_signature(app) ^ recap_signature(app);
    for (size_t i = 0; i < sizeof values / sizeof values[0]; i++)
        h = (h ^ (unsigned)values[i]) * 16777619u;
    for (int i = 0; i < BTN_COUNT; i++)
        h = (h ^ (unsigned)(app->button_flash[i] > 0)) * 16777619u;
    return h;
}

bool app_every(const App *app, unsigned n)
{
    int steps = app->frame_steps > 0 ? app->frame_steps : 1;
    return n > 0 && app->frame % n < (unsigned)steps;
}

bool app_needs_redraw(const App *app)
{
    /* Visualizers follow the music, so they redraw while it plays (with animations off, only the bars move). */
    int vis = app_visualizer(app);
    bool reactive = vis >= VIS_NOSTALGIC && vis != VIS_SIMPLE && app_is_playing(app);
    return app->splash || app->anim.splash > 0.0f || app->settings.animations || reactive || app->dirty || app_every(app, IDLE_REDRAW_FRAMES);
}

void app_drawn(App *app)
{
    app->dirty = false;
}

/* ---- Lifecycle --------------------------------------------------------------------------------- */

void app_init(App *app, bool audio_ok)
{
    uint64_t started = app->perf_started_ms;
    memset(app, 0, sizeof *app);
    app->perf_started_ms = started;
    browser_init(&app->browser, MUSIC_ROOT);
    library_init(&app->library, MUSIC_ROOT, LIBRARY_CACHE);
    listview_init(&app->list, ROW_H, LIST_H);
    listview_init(&app->settings_list, SETTINGS_ROW_H, SETTINGS_LIST_H);
    listview_init(&app->queue_list, QUEUE_ROW_H, LIST_H);
    player_init(&app->player);
    playlists_init(&app->playlists, PLAYLIST_DIR, PLAYLIST_EXPORT_DIR);
    library_set_edits_file(&app->library, TAG_EDITS_FILE);
    library_set_file_time(&app->library);
    stats_init(&app->stats);
    app->home_pressed = -1;
    listview_init(&app->menu_list, MENU_ROW_H, MENU_ROW_H);
    listview_init(&app->vis_list, VIS_ROW_H, SCREEN_H - VIS_LIST_Y);
    app->touch_button = BTN_NONE;
    app->audio_ok = audio_ok;
    app->dirty = true;

    /* A missing or unreadable settings file simply means defaults. */
    settings_defaults(&app->settings);
    settings_load(&app->settings, SETTINGS_FILE);
    apply_language(app);
    audio_set_sound(app->settings.even_volume, app->settings.equalizer, app->settings.eq_levels);
    effects_defaults(&app->effects);
    audio_set_effects(&app->effects);
#ifdef __3DS__
    covercache_init(&app->covercache, COVERS_DIR, sd_file_time);
#else
    covercache_init(&app->covercache, COVERS_DIR, NULL);
#endif
    for (int i = 0; i < UI_LIST_COVERS; i++)
        app->list_covers[i].track = -1;
    perf_watch(app, PERF_START, 60000);
    app->list.row_height = app_row_height(app);
    theme_apply(app->settings.theme, app->settings.accent);
    if (!app->settings.welcomed)
        open_welcome(app);
    apply_motion(app);
    player_set_shuffle(&app->player, app->settings.shuffle);
    player_set_repeat(&app->player, (RepeatMode)app->settings.repeat);
    app->sleep_minutes = 30;
    app->now_focus = NOW_FOCUS_PLAY;
    app->now_top_focus = NOW_FOCUS_SLEEP;
    app->resume_pending = true;
    app->particles_for = -1;
    spectrum_init(&app->spectrum);

    app->nav[0] = level_of(VIEW_HOME, 0, NULL, 0);
    app->nav_depth = 1;
    refresh_list(app);
    start_list_transition(app, 0);

    app->splash = true; /* the rest is loaded behind it (load_more) */
    app->anim.splash = 1.0f;
}

#define LOAD_STEPS      5
#define SPLASH_MIN_MS   900  /* shorter would only be a flicker */
#define SPLASH_MAX_MS   6000

static void load_stats(App *app)
{
    int year, month;
    char file[96];
    year_date((long long)time(NULL), &year, &month);
    app_year_file(file, sizeof file, year);
    stats_load(&app->stats, STATS_FILE);
    year_load(&app->year, file, year);
    if (app->year.count == 0)
        year_seed(&app->year, &app->stats, year_start(year)); /* what was counted before months were */
}

/* One thing a frame, so the splash screen keeps moving. */
static void load_more(App *app)
{
    switch (app->load_step++) {
    case 0:
        break; /* the first picture first */
    case 1:
        load_stats(app);
        break;
    case 2:
        find_themes(app);
        break;
    case 3:
        library_open_saved(&app->library); /* last time's songs at once; the scan then looks for changes */
        break;
    case 4:
        /* My playlists; the SD card's join them when the library scan finds them. */
        playlists_reload(&app->playlists, NULL, 0, &app->library);
        app->playlists_generation = app->playlists.generation;
        library_scan(&app->library, false);
        break;
    default:
        break;
    }
}

/* The splash goes once the songs, the last session, its cover and the visualizer's pictures are there. */
static void update_splash(App *app)
{
    if (!app->splash_ms)
        app->splash_ms = app->now_ms;
    uint64_t shown = app->now_ms - app->splash_ms;
    bool known = app->load_step >= LOAD_STEPS && app->library.state != LIBRARY_IDLE;
    bool busy = !known || (app->library.state == LIBRARY_READY && app->resume_pending) ||
                app->audio.state == AUDIO_LOADING || worker_busy() || files_busy() || ui_sprites_waiting() ||
                screen_vis_preparing();
    app->splash_idle = busy ? 0 : app->splash_idle + 1;
    float to = 0.8f / (float)LOAD_STEPS * (float)(app->load_step < LOAD_STEPS ? app->load_step : LOAD_STEPS);
    if (app->splash_idle > 0)
        to = 1.0f;
    app->anim.splash_progress = approach(app->anim.splash_progress, to, 0.2f);
    /* The very first time, songs are looked for and read for longer than anyone should wait here: Home says how far. */
    bool first_time = app->load_step >= LOAD_STEPS && app->library.state == LIBRARY_IDLE;
    if ((app->splash_idle < 4 && shown < SPLASH_MAX_MS && !first_time) || shown < SPLASH_MIN_MS)
        return;
    app->splash = false;
    if (app->toast.frames > 0)
        app->toast.frames = app->toast.total; /* a message from the last session is only seen now */
}

/* Once a day, after the app has opened: is there a new version? Only says so; installing it is for the Update window. */
static void look_for_update(App *app)
{
    if (app->update_quiet) {
        UpdaterStatus now;
        updater_status(&now);
        if (now.state == UPDATER_LOOKING)
            return;
        app->update_quiet = false;
        if (now.state == UPDATER_FOUND) {
            app->settings.updates_day = (int)(time(NULL) / 86400);
            app->settings_dirty = true;
            if (!now.same && !now.missing) {
                copy_text(app->update_version, sizeof app->update_version, now.offer.version);
                show_toast(app, TOAST_INFO, "Aqua Wave %s is out: Settings > Help & about > Update.", now.offer.version);
            }
        }
        updater_stop();
        return;
    }
    if (app->update_asked || app->splash || app->welcome_open || app->library.scanning || app->audio.state == AUDIO_LOADING)
        return;
    app->update_asked = true;
    const Settings *s = &app->settings;
    if (!s->updates || s->offline || !net_https_available() || s->updates_day == (int)(time(NULL) / 86400) ||
        app->panel.open == PANEL_UPDATE)
        return;
    updater_look(UPDATER_GITHUB);
    app->update_quiet = true;
}

void app_exit(App *app)
{
    updater_stop();
    worker_wait();
    files_wait();
    if (app->lyrics_load.active && app->lyrics_load.ok)
        lyrics_free(&app->lyrics_load.lyrics);
    vistheme_free(app->theme_load.theme);
    vistheme_free(app->vistheme);
    app->vistheme = NULL;
    if (app->lyrics_batch.running || app->lyrics_job.active)
        net_release();
    free_lyrics_batch(app);
    if (!app->resume_pending)
        save_session(app, true);
    if (app->settings_dirty || (app->settings_saving && !app->settings_job.ok))
        settings_save(&app->settings, SETTINGS_FILE);
    if (app->perf_seen)
        perf_save(app);
    covercache_free(&app->covercache);
    drop_undo(app);
    end_select(app);
    browser_free(&app->browser);
    search_free(&app->search);
    app->stats_saving = false;
    app_count_listening(app);
    if (app->stats.dirty || app->year.dirty)
        stats_job(app);
    stats_free(&app->stats);
    year_free(&app->year);
    year_free(&app->recap.other);
    for (int k = 0; k < AUTO_COUNT; k++)
        free(app->auto_tracks[k]);
    library_free(&app->library);
    player_free(&app->player);
    playlists_free(&app->playlists);
    free_lyrics(app);
    transfer_destroy(app->transfer);
    sharelink_close();
    app->transfer = NULL;
    free(app->folder_rows);
    app->folder_rows = NULL;
}

void app_set_perf(App *app, float cpu_ms, float gpu_ms)
{
    app->perf_cpu_ms = cpu_ms;
    app->perf_gpu_ms = gpu_ms;
    uint64_t now = osGetTime();
    if (app->perf[PERF_START].count == 0) {
        perf_note(app, PERF_START, now - app->perf_started_ms);
        if (app->perf[PERF_LIBRARY].count == 0)
            perf_watch(app, PERF_LIBRARY, 60000);
    }
    /* The picker is open and drawn, with no preview still being made. */
    if (app->perf_picker_ms && !ui_sprites_waiting()) {
        perf_note(app, PERF_PICKER, now - app->perf_picker_ms);
        app->perf_picker_ms = 0;
    }
}

void app_set_battery(App *app, bool known, int level, int percent, bool charging)
{
    app->battery_known = known;
    app->battery_level = level;
    app->battery_percent = percent;
    app->charging = charging;
}

/*
 * How many 60ths of a second have gone by since the last update. Usually one;
 * when a frame takes longer to draw than the screen's refresh (heavy
 * visualizers with Smooth edges on), two or more, so animations keep their
 * speed instead of slowing down with the frame rate.
 */
static int time_steps(App *app, uint64_t now_ms)
{
    if (now_ms == 0 || app->step_clock_ms == 0 || now_ms <= app->step_clock_ms) {
        app->step_clock_ms = now_ms;
        app->step_carry = 0.0f;
        return 1;
    }
    float ticks = (float)(now_ms - app->step_clock_ms) * 0.06f + app->step_carry;
    app->step_clock_ms = now_ms;
    int steps = (int)(ticks + 0.5f);
    if (steps < 1)
        steps = 1;
    if (steps > 4)
        steps = 4; /* a long stall (loading, the Home Menu): just carry on */
    app->step_carry = ticks - (float)steps;
    if (app->step_carry < -0.5f || app->step_carry > 0.5f)
        app->step_carry = 0.0f;
    return steps;
}

static int count_down(int value, int steps)
{
    return value > steps ? value - steps : 0;
}

void app_update(App *app, const AppInput *input)
{
    perf_frame(app, app->step_clock_ms, input->now_ms);
    app->perf_part = NULL;
    app->perf_part_ms = 0;
    app->perf_part_since = osGetTime();
    int steps = time_steps(app, input->now_ms);
    app->frame_steps = steps;
    app->frame += (unsigned)steps;
    app->now_ms = input->now_ms ? input->now_ms : (uint64_t)app->frame * 1000u / 60u;
    for (int i = 0; i < BTN_COUNT; i++)
        app->button_flash[i] = count_down(app->button_flash[i], steps);
    app->toast.frames = count_down(app->toast.frames, steps);
    AppInput nothing = { .now_ms = input->now_ms };
    if (app->splash) {
        input = &nothing; /* buttons do nothing yet */
        if (app->load_step < LOAD_STEPS)
            load_more(app);
    }
    app->track_flash = count_down(app->track_flash, steps);
    look_for_update(app);

    switch (browser_update(&app->browser, FOLDER_ENTRIES_PER_FRAME)) {
    case BROWSER_EVENT_LOADED:
        on_folder_loaded(app);
        break;
    case BROWSER_EVENT_FAILED:
        on_folder_failed(app);
        break;
    case BROWSER_EVENT_NONE:
        break;
    }

    perf_part(app, "folders");

    /* As many steps as fit in part of a frame, so a quick SD card is used fully. */
    uint64_t scan_start = osGetTime();
    /* With last time's songs shown, gently: it is only a check. It waits while a song is being opened, as the SD card
       can then take long to answer. */
    bool check = app->library.from_saved && !app->splash;
    if (!app->library.from_saved || app->audio.state != AUDIO_LOADING) {
        do {
            library_update(&app->library, check ? 8 : LIBRARY_ENTRIES_PER_STEP, check ? 1 : LIBRARY_TAGS_PER_STEP);
        } while (app->library.scanning && osGetTime() - scan_start < (check ? 3 : LIBRARY_SCAN_MS));
    }
    perf_part(app, "library scan");
    if (app->library.generation != app->library_generation) {
        on_library_changed(app);
        perf_part(app, "library lists");
        reload_playlists(app);
        perf_part(app, "playlists");
        if (app->perf[PERF_LIBRARY].count == 0 && app->library.state == LIBRARY_READY) {
            perf_note(app, PERF_LIBRARY, osGetTime() - app->perf_started_ms);
            perf_watch(app, PERF_LIBRARY, 1000); /* settling in, the last song included, is still the start */
        }
    } else if (app->resume_pending && app->library.state == LIBRARY_READY) {
        restore_session(app); /* a frame later: listing the songs took this long enough */
    }

    panel_update(app);
    recap_update(app);
    perf_part(app, "last session");

    poll_audio(app);
    update_next(app);
    perf_part(app, "sound");
    count_plays(app);
    time_listening(app);
    save_stats_soon(app);
    perf_part(app, "play counts");
    update_settings_save(app);
    refresh_auto(app);
    perf_part(app, "automatic playlists");
    update_cover(app);
    perf_part(app, "cover");
    update_home_covers(app);
    update_list_covers(app);
    perf_part(app, "small covers");
    update_lyrics(app);
    perf_part(app, "lyrics");
    update_lyrics_jobs(app);
    update_welcome_lyrics(app);
    perf_part(app, "lyrics downloads");
    update_theme(app);
    update_visual(app);
    if (app->splash)
        update_splash(app);
    perf_part(app, "visualizer");
    update_sleep_timer(app);
    update_session(app);
    perf_part(app, "saving the session");
    if (app->tag_job.active) {
        if (worker_busy()) {
            app->toast.frames = TOAST_FRAMES; /* "Saving..." stays up until it is done */
        } else {
            app->tag_job.active = false;
            finish_tag_save(app);
        }
    }
    if (app->share_open)
        update_share(app);
    if (app->transfer_open && app->transfer) {
        transfer_poll(app->transfer);
        WebLyricsRequest lyrics_request;
        if (transfer_take_lyrics(app->transfer, &lyrics_request)) {
            web_lyrics_request(app, &lyrics_request);
            webserver_free_lyrics(&lyrics_request);
        }
        web_lyrics_status(app);
        transfer_status(app->transfer, &app->transfer_status);
        if (app->web_restart) {
            app->web_restart = false;
            if (player_current(&app->player)) {
                play_current(app); /* if the file is gone, it is skipped with a message */
                if (app->web_restart_ms > 0 && app->audio_ok) {
                    audio_seek(app->web_restart_ms);
                    app->seek_hold_ms = app->web_restart_ms;
                    app->seek_hold_frames = 120;
                }
            }
        }
    }

    /* L+R+SELECT: show or hide the frame timing (SELECT then does nothing else). */
    AppInput in = *input;
    if ((in.down & KEY_SELECT) && (in.held & KEY_L) && (in.held & KEY_R)) {
        app->show_perf = !app->show_perf;
        app->perf_seen = true;
        in.down &= ~(u32)KEY_SELECT;
    } else if ((in.down & KEY_SELECT) && app_undo_shown(app)) {
        press_undo(app);
        in.down &= ~(u32)KEY_SELECT;
    }
    input = &in;

    perf_part(app, "transfers");
    handle_touch(app, input);
    if (app->welcome_open)
        handle_welcome_keys(app, input);
    else if (app->help_open)
        handle_help_keys(app, input);
    else if (app->credits_open)
        handle_credits_keys(app, input);
    else if (app->recap.open)
        recap_keys(app, input);
    else if (app->panel.open)
        panel_keys(app, input);
    else if (app->menu_open)
        handle_menu_keys(app, input);
    else if (app->transfer_open)
        handle_transfer_keys(app, input);
    else if (app->share_open)
        handle_share_keys(app, input);
    else if (app->reorder_active)
        handle_reorder_keys(app, input);
    else if (app->select_active)
        handle_select_keys(app, input);
    else if (app->sleep_open)
        handle_sleep_keys(app, input);
    else if (app->settings_open)
        handle_settings_keys(app, input);
    else if (app->vis_open)
        handle_vis_keys(app, input);
    else if (app->queue_open)
        handle_queue_keys(app, input);
    else if (app->now_open)
        handle_now_keys(app, input);
    else
        handle_keys(app, input);

    update_lyrics_scroll(app, input);
    handle_seek_keys(app, input);
    perf_part(app, "buttons and touch");

    /* The Now Playing screen closes by itself if the queue goes away. */
    if (app->now_open && !player_current(&app->player))
        app->now_open = false;
    if (app->sleep_open && !app->now_open)
        app->sleep_open = false;

    if (app->vis_open && !app->now_open)
        close_visualizer_picker(app);
    listview_set_count(&app->queue_list, queue_rows(app));
    if (app->queue_list.count < 2)
        app->queue_moving = false;
    for (int step = 0; step < steps; step++) {
        listview_update(&app->list);
        listview_update(&app->settings_list);
        listview_update(&app->menu_list);
        listview_update(&app->vis_list);
        listview_update(&app->queue_list);
        update_animations(app);
        panel_animate(app);
        recap_animate(app);
    }
    perf_part(app, "lists and animations");

    /* Decide whether the screens need redrawing (only matters with animations off). */
    if (app->settings.animations)
        return; /* always redrawn */
    unsigned signature = state_signature(app);
    if (signature != app->signature || input->down || input->held || input->touching ||
        app->list.velocity != 0.0f || app->list.scroll != app->list.scroll_target) {
        app->signature = signature;
        app->dirty = true;
    }
}
