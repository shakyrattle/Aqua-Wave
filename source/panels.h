#ifndef PANELS_H
#define PANELS_H

/*
 * Windows over the lower screen: Effects, Equalizer, Stats, Song details
 * and Update (3DS only). Each has a cross at the top right; B or a tap outside closes it.
 * The music goes on: X, L and R work as everywhere.
 */

#include <stdbool.h>

#include "decoder.h"
#include "library.h"
#include "listview.h"
#include "stats.h"
#include "updater.h"

typedef enum { PANEL_NONE, PANEL_EFFECTS, PANEL_EQUALIZER, PANEL_STATS, PANEL_DETAILS, PANEL_UPDATE } PanelKind;
typedef enum { STATS_TAB_SONGS, STATS_TAB_ARTISTS, STATS_TAB_ALBUMS, STATS_TAB_COUNT } StatsTab;

#define PANEL_TOP_MAX 50 /* rows in each of the Stats lists */

/* What a song's file says, read on the files thread. */
typedef struct {
    char        path[LIBRARY_PATH_MAX];
    AudioFormat format;
    DecoderInfo info;
    long long   size;   /* bytes, -1: unknown */
    bool        ok;
} FileFacts;

typedef struct {
    PanelKind open;
    PanelKind shown;       /* the one drawn while it fades out */
    float     anim;
    int       row, col;    /* the control in focus (Effects, Equalizer) */
    int       hold_up, hold_down, hold_left, hold_right;

    /* Touch */
    bool      touching;    /* a touch that started in the window */
    bool      on_close;    /* ...on the cross */
    int       touch_row, touch_col; /* ...on this control, or -1 */
    bool      touch_over;
    bool      in_list;

    /* Stats */
    StatsTab   tab;
    ListView   list;
    StatsTotals totals;
    StatsTop   top[STATS_TAB_COUNT][PANEL_TOP_MAX]; /* group: the track for songs */
    int        top_count[STATS_TAB_COUNT];
    unsigned   library_generation;

    /* Update */
    UpdaterStatus update;
    bool       restart;     /* installed: close the app */
    int        restart_frames;

    /* Song details */
    char       path[LIBRARY_PATH_MAX];
    bool       facts_wanted, facts_busy, facts_ready;
    FileFacts  facts;
} Panels;

struct App;
struct AppInput;

void panel_open(struct App *app, PanelKind kind);
void panel_open_details(struct App *app, const char *path);
void panel_close(struct App *app);
void panel_keys(struct App *app, const struct AppInput *in);
void panel_touch(struct App *app, bool touching, bool started, bool ended, float x, float y);
void panel_update(struct App *app);  /* once a frame */
void panel_animate(struct App *app); /* once per 60th of a second */
void panel_draw(const struct App *app);
unsigned panel_signature(const struct App *app); /* changes when what it shows does */

#endif
