#ifndef APP_H
#define APP_H

/*
 * Application state and input handling.
 *
 * Buttons and touch drive the same actions, so either can be used at any time
 * (docs/UI-UX.md). Drawing lives in screens.c and only reads this state.
 *
 * The lower screen shows one view at a time from a navigation stack (Home:
 * Songs, Artists, Albums, Playlists, Folders, and the lists below it). The Now
 * Playing screen and Settings open on top of it, so closing them returns to the
 * same place.
 *
 * Holding A (or touching and holding) on a row opens its options menu, such
 * as "Add to playlist". Rows that have a menu act when A is released; other
 * rows act as soon as A is pressed.
 */

#include <3ds.h>
#include <stdbool.h>

#include "audio.h"
#include "blocks.h"
#include "browser.h"
#include "cover.h"
#include "covercache.h"
#include "effects.h"
#include "library.h"
#include "listview.h"
#include "lyrics.h"
#include "panels.h"
#include "recap.h"
#include "player.h"
#include "search.h"
#include "stats.h"
#include "playlist.h"
#include "session.h"
#include "spectrum.h"
#include "transfer.h"
#include "updater.h"
#include "sharelink.h"
#include "settings.h"
#include "sound.h"
#include "ui.h"
#include "vistheme.h"

#define MUSIC_ROOT    "sdmc:/Music"
/* The app's own folder on the SD card. */
#define SETTINGS_FILE "sdmc:/3ds/aqua-wave/settings.ini"
#define LIBRARY_CACHE "sdmc:/3ds/aqua-wave/library.txt"
#define PLAYLIST_DIR  "sdmc:/3ds/aqua-wave/playlists"
#define RESUME_FILE   "sdmc:/3ds/aqua-wave/resume.txt"
#define TAG_EDITS_FILE "sdmc:/3ds/aqua-wave/tag-edits.txt"
#define LYRICS_INDEX_FILE "sdmc:/3ds/aqua-wave/downloaded-lyrics.txt"
#define COVERS_DIR    "sdmc:/3ds/aqua-wave/covers"
#define THEMES_DIR    "sdmc:/3ds/aqua-wave/themes"
#define TIMING_FILE   "sdmc:/3ds/aqua-wave/timing.txt"
#define STATS_FILE    "sdmc:/3ds/aqua-wave/songs.txt"
#define YEARS_DIR     "sdmc:/3ds/aqua-wave/years"
#define PLAYLIST_EXPORT_DIR MUSIC_ROOT "/Playlists"

typedef enum {
    BTN_NONE = -1,
    BTN_BACK,          /* header: back one level, or close Now Playing / Settings */
    BTN_SETTINGS,      /* header: open or close Settings */
    BTN_NOW,           /* control bar: open Now Playing ("Now"), or back to the library ("Library") */
    BTN_PREV,
    BTN_PLAY,
    BTN_NEXT,
    BTN_QUEUE,         /* control bar: opens or closes Up Next */
    BTN_STATE_ACTION,  /* "Check again" / "Go back" on empty and error screens */
    /* Now Playing screen */
    BTN_SLEEP,         /* opens the sleep timer; shows the time left while it runs */
    BTN_NP_ADD,        /* adds the playing song to a playlist */
    BTN_LYRICS,        /* shows or hides lyrics on the upper screen */
    BTN_SHUFFLE,
    BTN_NP_PREV,
    BTN_NP_PLAY,
    BTN_NP_NEXT,
    BTN_REPEAT,        /* all -> one -> off */
    /* Sleep timer window */
    BTN_SLEEP_MINUS,
    BTN_SLEEP_PLUS,
    BTN_SLEEP_PRESET,  /* four presets: BTN_SLEEP_PRESET + 0..3 */
    BTN_SLEEP_PRESET_LAST = BTN_SLEEP_PRESET + 3,
    BTN_SLEEP_OFF,     /* "Cancel", or "Turn off" while the timer runs */
    BTN_SLEEP_START,
    /* Options menu */
    BTN_MENU_CLOSE,
    /* Control bar while moving a song in a playlist */
    BTN_REORDER_CANCEL,
    BTN_REORDER_DONE,
    /* Computer transfer screen: Stop, or Try again */
    BTN_TRANSFER_ACTION,
    /* Local share screen: its main button (A), and No thanks (B) when an offer arrives */
    BTN_SHARE_ACTION,
    BTN_SHARE_ALT,
    BTN_SEARCH,        /* header: magnifier, opens search from the library lists */
    BTN_NP_FAVORITE,   /* Now Playing: the heart, makes the playing song a favourite or not */
    /* Control bar while choosing several songs */
    BTN_SELECT_CANCEL,
    BTN_SELECT_ALL,
    BTN_SELECT_MENU,   /* the options for the chosen songs */
    BTN_UNDO,          /* on a message, after songs were removed */
    BTN_EFFECTS,       /* Now Playing: opens the effects; filled while one is on */
    BTN_COUNT
} ButtonId;

/* Now Playing timebar geometry (shared by drawing and touch). */
#define NOW_BAR_X      24.0f
#define NOW_BAR_W      272.0f
#define NOW_BAR_Y      90.0f
#define NOW_BAR_TOUCH  ((UiRect){ 8.0f, 72.0f, 304.0f, 48.0f })

/* Items the D-Pad moves between on the Now Playing screen. */
typedef enum {
    NOW_FOCUS_FAVORITE,
    NOW_FOCUS_ADD,
    NOW_FOCUS_LYRICS,
    NOW_FOCUS_EFFECTS,
    NOW_FOCUS_SLEEP,
    NOW_FOCUS_TIMEBAR,
    NOW_FOCUS_SHUFFLE,
    NOW_FOCUS_PREV,
    NOW_FOCUS_PLAY,
    NOW_FOCUS_NEXT,
    NOW_FOCUS_REPEAT
} NowFocus;

/* Sleep timer window and its choices. */
#define SLEEP_PANEL        ((UiRect){ 16.0f, 38.0f, 288.0f, 160.0f })

/* Credits window, and the part of it where the list scrolls. */
#define CREDITS_PANEL      ((UiRect){ 10.0f, 6.0f, 300.0f, 228.0f })
#define CREDITS_VIEW_TOP   42.0f
#define CREDITS_VIEW_H     166.0f
#define SLEEP_MIN_MINUTES  5
#define SLEEP_MAX_MINUTES  180
#define SLEEP_STEP_MINUTES 5
extern const int k_sleep_presets[4];

/* Rows of the Settings pages (which page shows which: k_settings_pages in app.c). */
typedef enum {
    /* Settings: the categories, each opening its page */
    SETTING_CAT_LOOK,    /* Appearance */
    SETTING_CAT_MUSIC,   /* Music */
    SETTING_CAT_CONNECT, /* Connections */
    SETTING_BATTERY,     /* Battery saving */
    SETTING_CAT_ABOUT,   /* Help & about */
    /* Appearance */
    SETTING_THEME,
    SETTING_ACCENT,
    SETTING_LIST_STYLE,  /* library rows: Compact or Spaced */
    SETTING_CLOCK,       /* 24-hour or 12-hour clock */
    SETTING_LANGUAGE,
    /* Music */
    SETTING_LIBRARY,
    SETTING_LYRICS,
    SETTING_EVEN_VOLUME, /* songs about as loud as each other, from their loudness tags */
    SETTING_EQUALIZER,
    SETTING_SEEK,        /* how far Left/Right jump on the time bar */
    /* Connections */
    SETTING_TRANSFER,
    SETTING_RECEIVE,     /* receive songs from another 3DS (local share) */
    /* Help & about */
    SETTING_HELP,
    SETTING_WELCOME,     /* shows the first-launch welcome again */
    SETTING_UPDATE,      /* a new version of the app */
    SETTING_UPDATES,     /* look for one by itself, once a day */
    SETTING_CHANGES,     /* what is new in each version */
    SETTING_CREDITS,     /* who and what made the app */
    /* Battery saving */
    SETTING_SAVER,       /* every option below on or off */
    SETTING_ANIMATIONS,
    SETTING_SMOOTH,
    SETTING_OFFLINE,
    SETTING_DIM,
    SETTING_SCREEN_OFF,
    SETTING_HALF_RATE,
    SETTING_COUNT
} SettingRow;

typedef enum {
    SETTINGS_PAGE_MAIN,
    SETTINGS_PAGE_LOOK,
    SETTINGS_PAGE_MUSIC,
    SETTINGS_PAGE_CONNECT,
    SETTINGS_PAGE_BATTERY,
    SETTINGS_PAGE_ABOUT,
    SETTINGS_PAGE_COUNT
} SettingsPage;

#define SETTINGS_ROW_H 40

/*
 * Visualizer picker, over the whole lower screen below the header: a bar
 * saying styles follow the theme (with a Light/Dark switch), then three
 * previews to a row, three rows in view. Previews are laid out at
 * VIS_THUMB_DESIGN_W x VIS_THUMB_DESIGN_H (the upper screen's shape) and drawn
 * smaller (ui_view_begin), so each keeps its proportions.
 */
#define VIS_BAR_H          28.0f
#define VIS_LIST_Y         (LIST_Y + VIS_BAR_H)
#define VIS_COLS           3
#define VIS_THUMB_DESIGN_W 136.0f
#define VIS_THUMB_DESIGN_H 82.0f
#define VIS_THUMB_SCALE    0.645f
#define VIS_THUMB_W        (VIS_THUMB_DESIGN_W * VIS_THUMB_SCALE)
#define VIS_THUMB_H        (VIS_THUMB_DESIGN_H * VIS_THUMB_SCALE)
#define VIS_TILE_W         96.0f
#define VIS_TILE_H         57.0f
#define VIS_ROW_H          60
#define VIS_GRID_X         6.0f
#define VIS_GRID_GAP       4.0f

/* A theme found on the SD card (a folder in THEMES_DIR). */
typedef struct {
    char folder[VIS_THEME_FOLDER];
    char name[VT_NAME_MAX];
    bool preview;               /* it has a picture for the picker (UI_SPRITE_PREVIEW + its place in the list) */
} ThemeEntry;

/*
 * The picker shows the visualizers grouped by style, then the SD card's themes: how many there are, the one in place
 * `slot` (a Visualizer, or VIS_CUSTOM + n for the nth theme), and whether it is the one chosen.
 */
struct App;
int  app_vis_count(const struct App *app);
int  app_vis_at(const struct App *app, int slot);
bool app_vis_chosen(const struct App *app, int which);
int  app_chosen_visualizer(const struct App *app);

/* Up Next rows: title and artist on two lines; the grip at the right moves a song. */
#define QUEUE_ROW_H     34
#define QUEUE_GRIP_X    268.0f
/* Settings use the whole lower screen below the header: no music bar. */
#define SETTINGS_LIST_H (SCREEN_H - LIST_Y)

typedef enum {
    VIEW_HOME,          /* Songs, Artists, Albums, Playlists, Folders */
    VIEW_SONGS,         /* every song A-Z */
    VIEW_ARTISTS,
    VIEW_ARTIST_SONGS,  /* one artist's songs */
    VIEW_ALBUMS,
    VIEW_ALBUM_SONGS,   /* one album's songs */
    VIEW_PLAYLISTS,     /* "New playlist", then my playlists, then those found on the SD card */
    VIEW_PLAYLIST_SONGS,/* one playlist's songs */
    VIEW_FOLDERS,       /* the folder browser */
    VIEW_SEARCH,        /* the query row, then matching artists, albums and songs */
    VIEW_AUTO           /* an automatic playlist (group = AutoList) */
} ViewKind;

/* Rows of the Home view. */
typedef enum {
    HOME_RECENT,        /* the big cards: the automatic playlists */
    HOME_MOST_PLAYED,   /* opens the Most played window, with the listening stats */
    HOME_FAVORITES,
    HOME_SONGS,         /* the small cards: the library */
    HOME_ARTISTS,
    HOME_ALBUMS,
    HOME_PLAYLISTS,
    HOME_FOLDERS,
    HOME_COUNT
} HomeRow;

#define HOME_COVERS 3 /* covers fanned out on each big Home card */

#define NAV_MAX 6

typedef struct {
    ViewKind kind;
    int      group;     /* artist or album index for the *_SONGS views */
    char     key[LIBRARY_PATH_MAX];  /* that group's name or playlist file, to find it again later */
    int      selected;  /* restored when coming back to this level */
    float    scroll;    /* restored scroll position, or -1 to centre the selection */
} NavLevel;

/* What the list area of the lower screen is showing. */
typedef enum {
    LIST_BLANK,     /* first instant of a read, before "loading" is worth showing */
    LIST_LOADING,
    LIST_MISSING,   /* no Music folder */
    LIST_ERROR,     /* Music folder unreadable */
    LIST_EMPTY,     /* nothing to show */
    LIST_ENTRIES
} ListMode;

typedef enum {
    ROW_ICON_FOLDER,
    ROW_ICON_SONG,
    ROW_ICON_UNSUPPORTED,
    ROW_ICON_ARTIST,
    ROW_ICON_ALBUM,
    ROW_ICON_PLAYLIST,
    ROW_ICON_NEW,       /* "New playlist" */
    ROW_ICON_SEARCH,
    ROW_ICON_RECENT,    /* a clock */
    ROW_ICON_MOST,      /* rising bars */
    ROW_ICON_FAVORITE   /* a heart */
} RowIcon;

/* One row of the current list, ready to draw. */
typedef struct {
    RowIcon     icon;
    char        title[LIBRARY_PATH_MAX];
    char        detail[96];         /* secondary text on the right, may be "" */
    const char *chip;               /* small format label, or NULL */
    bool        chevron;            /* opens another list */
    bool        unsupported;        /* shown dimmed with "Not supported" */
    bool        missing;            /* a playlist song that isn't on the SD card: dimmed, "Not found" */
    bool        moving;             /* picked up to be moved (playlist Move mode) */
    bool        now_playing;        /* this is the current song */
    bool        checkable;          /* several songs are being chosen and this one can be */
    bool        checked;
} ListRow;

/* Options menu (hold A on a row). */
typedef enum {
    MENU_ACT_PLAY,
    MENU_ACT_PLAY_NEXT,      /* queues the songs right after the playing one */
    MENU_ACT_ADD_QUEUE,      /* queues the songs after those already queued */
    MENU_ACT_QUEUE_PLAY,     /* Up Next: play this song now */
    MENU_ACT_QUEUE_MOVE,     /* Up Next: pick the song up to move it */
    MENU_ACT_QUEUE_REMOVE,
    MENU_ACT_QUEUE_CLEAR,    /* Up Next: remove every song after the playing one */
    MENU_ACT_SHOW_IN_LIST,   /* Up Next, the playing song: go to it in the list it was started from */
    MENU_ACT_ADD,            /* opens the playlist picker */
    MENU_ACT_MOVE_UP,
    MENU_ACT_MOVE_DOWN,
    MENU_ACT_MOVE,           /* picks the song up to move it with the D-Pad or the stylus */
    MENU_ACT_SORT,           /* opens the sort choices */
    MENU_ACT_SORT_BY,        /* arg = PlaylistSort */
    MENU_ACT_REMOVE,
    MENU_ACT_RENAME,
    MENU_ACT_EXPORT,
    MENU_ACT_DELETE,         /* asks first */
    MENU_ACT_COPY,           /* copies a playlist from the SD card into my playlists */
    MENU_ACT_CONFIRM_DELETE,
    MENU_ACT_EDIT_TAGS,      /* opens the song details editor */
    MENU_ACT_FIND_LYRICS,    /* looks the song's lyrics up online (arg 1: again, replacing a download) */
    MENU_ACT_DELETE_LYRICS,  /* deletes lyrics the app downloaded */
    MENU_ACT_EDIT_FIELD,     /* editor: arg = TagField */
    MENU_ACT_SAVE_TAGS,
    MENU_ACT_SEND,           /* sends the songs, folder or playlist to another 3DS */
    MENU_ACT_SELECT,         /* starts choosing several songs, this one first */
    MENU_ACT_FAVORITE,       /* arg 1: make it a favourite, 0: no longer */
    MENU_ACT_DETAILS,        /* opens the Song details window */
    MENU_ACT_CANCEL          /* arg 1: "Cancel" (editor), otherwise "Keep it" */
} MenuAction;

typedef enum {
    MENU_ICON_PLAY,
    MENU_ICON_NEXT,
    MENU_ICON_QUEUE,
    MENU_ICON_ADD,
    MENU_ICON_UP,
    MENU_ICON_DOWN,
    MENU_ICON_REMOVE,
    MENU_ICON_RENAME,
    MENU_ICON_EXPORT,
    MENU_ICON_DELETE,
    MENU_ICON_COPY,
    MENU_ICON_PLAYLIST,
    MENU_ICON_MOVE,
    MENU_ICON_SAVE,
    MENU_ICON_LYRICS,
    MENU_ICON_SORT,
    MENU_ICON_HEART,
    MENU_ICON_HEART_OFF,
    MENU_ICON_SELECT,
    MENU_ICON_INFO,
    MENU_ICON_NONE
} MenuIcon;

typedef struct {
    MenuAction action;
    int        arg;
} MenuItem;

/* One menu row, ready to draw. */
typedef struct {
    char     label[PLAYLIST_NAME_MAX + 8];
    char     detail[64];
    MenuIcon icon;
    bool     danger;   /* deleting: drawn in the error colour */
    bool     field;    /* editor field: label on the left, value after it */
} MenuRow;

/* Fields of the song details editor, in display order. */
typedef enum {
    TAG_FIELD_TITLE,
    TAG_FIELD_ARTIST,
    TAG_FIELD_ALBUM,
    TAG_FIELD_ALBUM_ARTIST,
    TAG_FIELD_TRACK,
    TAG_FIELD_COUNT
} TagField;

#define MENU_MAX       14
#define MENU_ROW_H     32
#define MENU_VISIBLE   5     /* rows shown before the menu scrolls */
#define MENU_HOLD_FRAMES 30  /* how long A or a touch is held to open the menu */

typedef enum {
    TOAST_INFO,
    TOAST_WARNING,
    TOAST_ERROR
} ToastKind;

typedef struct {
    char      text[360];
    ToastKind kind;
    int       frames;  /* frames left on screen */
    int       total;   /* how many it started with */
    bool      undo;    /* offers to put back what was just removed (App.undo) */
} Toast;

/* What Undo puts back: songs removed from one of my playlists, or from Up Next. */
typedef enum { UNDO_NONE, UNDO_PLAYLIST, UNDO_QUEUE } UndoKind;
typedef struct {
    UndoKind       kind;
    int            count;
    char           playlist[LIBRARY_PATH_MAX]; /* its file */
    int           *places;                     /* in the playlist, from the first to the last */
    char         **paths;
    PlayerRemoved *queue;
    unsigned       queue_id;                   /* Player.queue_id: Undo is only for the same queue */
} Undo;

/* Album covers in the lists: the last ones shown stay ready. */
typedef struct {
    int      track;   /* the library song whose cover it is, or -1 */
    bool     ok;
    unsigned used;    /* App.frame when it was last in view */
} ListCover;

/* How long things take, for the hidden timing display (L+R+SELECT) and TIMING_FILE. */
typedef enum {
    PERF_START,    /* the app starting, up to its first picture */
    PERF_LIBRARY,  /* the app starting, up to the songs being listed */
    PERF_SONG,     /* a song asked for, up to its first sound */
    PERF_PICKER,   /* the visualizer picker opening, up to every preview in view being there */
    PERF_OTHER,    /* the rest of the time: only its slowest frame */
    PERF_COUNT
} PerfKind;
typedef struct {
    int      count;
    uint32_t last, worst, total;  /* ms */
    uint32_t frame;               /* the longest time between two frames meanwhile, ms */
    uint32_t frame_update, frame_wait, frame_draw; /* that frame: app_update, waiting for the GPU, drawing (ms) */
    uint32_t frame_top;           /* of the drawing: the upper screen */
    int      visualizer;          /* that it showed, or -1 */
    uint32_t slow;                /* frames of 40 ms or more */
    const char *part;             /* what took longest in that frame's app_update, and for how long */
    uint32_t part_ms;
} PerfMoment;

/* Transition state. Values ease toward their targets; with animations off they jump. */
typedef struct {
    float    settings;            /* 0 closed ... 1 open */
    float    now;                 /* Now Playing screen */
    float    help;
    float    credits;             /* the credits window */
    float    welcome;             /* the first-launch welcome over everything */
    float    welcome_turn;        /* its page turning (0 to 1) */
    float    sleep;               /* sleep timer window */
    float    menu;                /* options menu */
    float    transfer;            /* computer transfer screen */
    float    share;               /* local share screen */
    float    cover;               /* cover art fading in */
    float    lyrics;              /* 0 song card ... 1 lyrics on the upper screen */
    float    lyrics_scroll;       /* lyrics position, in pixels from the first line */
    float    visual;              /* 0 just switched ... 1 the visualizer fully shown */
    float    menu_highlight;
    int      list_frame;          /* frames since the list's contents changed */
    int      list_dir;            /* entrance direction: +1 from the right, -1 from the left, 0 fade */
    float    highlight;           /* selection highlight position, in list pixels */
    float    settings_highlight;
    float    queue;               /* Up Next */
    float    queue_highlight;
    float    vis;                 /* visualizer picker */
    float    vis_highlight;       /* its focus, in pixels across the grid (x, y) */
    float    vis_highlight_y;
    float    settings_page;       /* 0 just changed page ... 1 settled */
    int      settings_page_dir;   /* +1 went deeper, -1 came back */
    float    focus_x, focus_y, focus_w, focus_h, focus_r;  /* Now Playing's focus ring, gliding between controls */
    bool     focus_snap;          /* put the ring in place without gliding (Now Playing just opened) */
    float    home_x, home_y, home_w, home_h, home_r; /* Home's focus ring, gliding from card to card */
    bool     home_snap;           /* put it on the selected card at once (Home just shown) */
    bool     snap_highlight;      /* jump instead of gliding (after the list changes) */
    int      title_frame;         /* frames since the header title changed */
    unsigned title_hash;
    float splash;          /* 1 while starting up, then fades out */
    float splash_progress;
} AppAnim;

typedef struct AppInput {
    u32  down;      /* hidKeysDown() */
    u32  held;      /* hidKeysHeld() */
    bool touching;
    int  touch_x;
    int  touch_y;
    uint64_t now_ms;  /* a clock in milliseconds (osGetTime() on the 3DS), for the sleep timer */
} AppInput;

/* Moving things in the visualizers (bubbles, sparkles, stars, smoke). */
#define VIS_PARTICLES 80
typedef struct {
    float x, y, vx, vy, size, phase, life;
} VisParticle;

/* Rainy Window: the glass on the screen (two panes either side of a bar; tools/make_rain_sheet.py), and a drop on it. */
#define RAIN_GLASS_L 30.0f
#define RAIN_GLASS_R 370.0f
#define RAIN_GLASS_T 32.0f
#define RAIN_GLASS_B 186.0f
#define RAIN_BAR_L   196.0f
#define RAIN_BAR_R   204.0f
#define RAIN_DROPS 72
#define OKAY_WAVE  100 /* Okay Hey's waveform: one bar every 4 pixels across the screen */


typedef enum {
    RAIN_FREE,  /* not on the glass */
    RAIN_SIT,   /* sitting still */
    RAIN_RUN,   /* running down, leaving a trail */
    RAIN_MERGE, /* taken up by a running drop: sliding into it and going */
    RAIN_DRY,   /* drying up, slowly */
    RAIN_GONE,  /* gone into the water at the bottom (or merged): only its trail is left, drying */
} RainState;
typedef struct {
    float x, y, r;            /* where, and its radius in pixels */
    float vy;                 /* speed while running */
    float shown;              /* 0..1: spreading out as it lands, shrinking as it goes */
    float tx, ty;             /* where it slides to when merging */
    float trail_top, trail_bottom, trail; /* its wet trail, and how wet (0..1) */
    float since_bead;         /* pixels run since it last left a bead behind */
    uint8_t state;
} RainDrop;

/* Spectrum: bars that rise and settle smoothly. */
#define VIS_BARS 32

/* Nostalgic: one shape of the music, kept a while as it zooms out of the middle. */
#define VIS_TRAIL        14
#define VIS_TRAIL_POINTS 32
typedef struct {
    float radius[VIS_TRAIL_POINTS];
    float angle;   /* its turn when it was made */
    float hue;     /* 0..1 around the colour wheel */
} VisTrail;

/* Lyrics on the upper screen (layout shared by app.c and screens.c). */
#define LYRIC_SCALE      0.64f
#define LYRIC_MANUAL_MS  2500   /* timed lyrics follow the song again this long after scrolling by hand */
#define LYRIC_BG_SCALE   0.46f
#define LYRIC_WIDTH      352.0f    /* text column width */
#define LYRIC_LINE_GAP   10.0f
#define LYRIC_DOTS_H     24.0f     /* room for the "..." of an instrumental break */
#define LYRIC_GAP_MS     4000u     /* a break at least this long shows the dots */
#define LYRIC_LEAD_MS    60u       /* words light up this much early (feels in time) */
#define LYRIC_AREA_TOP   88.0f
#define LYRIC_AREA_BOTTOM 200.0f
#define LYRIC_ANCHOR     22.0f     /* the current line sits this far below the top of the area */

typedef struct {
    float x, y;   /* a word piece's place within its line */
} LyricPos;

typedef struct {
    float top, height;
    bool  gap_before;   /* an instrumental break before it: room for the dots */
} LyricBox;

typedef struct App {
    Browser  browser;
    Library  library;
    ListView list;
    ListView settings_list;
    ListView queue_list;            /* row 0: the playing song; then Up Next */
    Player   player;
    PlaylistStore playlists;
    unsigned playlists_generation;
    Stats    stats;                          /* play counts and favourites (STATS_FILE) */
    Year     year;                           /* this year, month by month (YEARS_DIR) */
    int      year_next;                      /* the year being changed to */
    Recap    recap;                          /* Your year in music */
    bool     stats_saving;                   /* being written: the counts mustn't change until it is done */
    int      stats_save_frames;              /* changes are written this many frames after the last one */
    int     *auto_tracks[AUTO_COUNT];        /* the automatic playlists, as library track indexes */
    int      auto_count[AUTO_COUNT];
    unsigned auto_library_generation, auto_stats_generation;
    bool     auto_built;
    int      home_cover_track[AUTO_COUNT][HOME_COVERS]; /* whose covers the cards show; worked out with the lists */
    int      home_cover_count[AUTO_COUNT];
    char     count_path[LIBRARY_PATH_MAX];   /* the song being listened to, counted once it has played enough */
    bool     counted;
    uint32_t count_last_ms;
    int      home_pressed;                   /* the Home card under the stylus, or -1 */
    /* Covers on Home's cards: the first songs (of different albums) of each automatic playlist. */
    char     home_cover_path[AUTO_COUNT][HOME_COVERS][LIBRARY_PATH_MAX]; /* loaded (or tried) for each slot */
    bool     home_cover_ok[AUTO_COUNT][HOME_COVERS];
    struct {
        bool        active;
        int         slot;                    /* list * HOME_COVERS + place; from UI_LIST_COVER on: list_covers */
        int         track;                   /* for list_covers */
        unsigned    generation;              /* Library.generation when it was asked for */
        char        path[LIBRARY_PATH_MAX];
        AudioFormat format;
        bool        ok;
        uint8_t     pixels[COVER_SIZE * COVER_SIZE * 4];
    } home_cover_job;
    ListCover  list_covers[UI_LIST_COVERS];
    unsigned   list_covers_changes;
    CoverCache covercache;                   /* ready-made covers on the SD card (worker thread only) */
    char     search_query[SEARCH_QUERY_MAX]; /* the last search, shown again when the keyboard opens */
    SearchResults search;                    /* what it found (indexes into the library) */
    Toast    toast;
    Undo     undo;
    Settings settings;
    bool     update_asked, update_quiet; /* looking for a new version by itself: done this time, going on */
    char     update_version[16];         /* the new one it found, or "" */
    AppAnim  anim;

    NavLevel nav[NAV_MAX];
    int      nav_depth;
    unsigned library_generation;

    /* Folder view: browser entries shown (folders without any audio are left out). */
    int     *folder_rows;
    int      folder_row_count;
    int      folder_row_capacity;
    int      folder_dir;           /* entrance direction for the folder being opened */
    int      visible_folders;
    int      visible_songs;

    /* Sound */
    bool        audio_ok;          /* NDSP started */
    AudioStatus audio;             /* latest snapshot from the audio engine */
    unsigned    audio_request;     /* last audio_play() request */
    unsigned    audio_handled;     /* request whose end or failure was already acted on */
    int         failures_in_row;   /* songs skipped because they couldn't be played */
    unsigned    next_request;      /* the song the engine will play next without a gap (audio_set_next) */
    unsigned    next_for;          /* the audio_request that next_request follows */
    char        next_path[LIBRARY_PATH_MAX];
    bool        warned_no_sound;

    /* Continuing after a restart */
    bool           resume_pending;    /* restore the last song once the library is ready */
    bool           start_paused;      /* the next queue starts paused (when restoring) */
    unsigned       session_changes;   /* player.changes when the session was last saved */
    PlaybackStatus session_status;
    uint64_t       session_saved_ms;
    unsigned       session_seen;      /* player.changes a frame ago */
    int            session_wait;      /* frames until a change is saved */
    Session        session_job;       /* what the files thread is writing */

    /* Now Playing screen and seeking */
    bool     now_open;
    bool     scrubbing;            /* the timebar is being dragged, or Left/Right held */
    bool     scrub_by_touch;
    uint32_t scrub_ms;
    uint32_t seek_hold_ms;         /* shown until the engine reports the new position */
    int      seek_hold_frames;
    NowFocus now_focus;
    NowFocus now_top_focus;        /* Add to playlist or Sleep: where Up from the timebar goes */

    /* Sleep timer */
    bool     sleep_open;           /* the timer window is showing */
    int      sleep_minutes;        /* chosen length */
    uint64_t sleep_end_ms;         /* when to stop, or 0 when off */
    bool     sleep_fading;
    uint64_t now_ms;

    /* Options menu */
    bool     menu_open;
    bool     menu_pick;            /* choosing a playlist to add songs to */
    MenuItem menu_items[MENU_MAX]; /* the fixed menus (the picker lists playlists instead) */
    int      menu_item_count;
    char     menu_title[PLAYLIST_NAME_MAX + 32];
    ListView menu_list;
    int      menu_row;             /* the list row it is for */
    bool     menu_from_now;        /* opened from Now Playing: about the playing song */
    bool     menu_from_select;     /* about the songs chosen (select_on) */
    bool     menu_from_queue;      /* opened from Up Next: about the song at menu_row there */
    int      menu_playlist;        /* the playlist it is about, or -1 */
    bool     touch_in_menu;

    /* Song details editor */
    TrackTags edit_tags;
    char      edit_path[LIBRARY_PATH_MAX];
    bool      edit_changed;
    struct {
        bool           active;     /* the worker thread is writing the file */
        char           path[LIBRARY_PATH_MAX];
        AudioFormat    format;
        TrackTags      tags;
        int            result;     /* TagWriteResult */
        bool           restart;    /* it was the playing song: reopen it afterwards */
        uint32_t       position;
    } tag_job;

    /* Online lyrics (lrclib.h), one song at a time on the worker thread */
    struct {
        bool        active;
        bool        batch;         /* part of a batch: skip songs that already have lyrics */
        bool        replace;       /* look again, unless the listener added the song's lyrics */
        bool        read_tags;     /* not in the library yet: read artist and title from the file */
        char        path[LIBRARY_PATH_MAX];
        AudioFormat format;
        char        artist[256], title[256], album[256];
        uint32_t    duration_ms;
        int         result;        /* LrclibResult, or -1: skipped (already has lyrics) */
        int         found;         /* LyricsFound */
    } lyrics_job;
    struct LyricsBatch {
        bool running;
        bool stop;                 /* finish the song in progress, then stop */
        int  next;                 /* position in `paths` */
        int  checked, missing;     /* songs looked at; songs that had no lyrics */
        int  words, lines, plain;  /* what was found */
        int  not_found;
        bool network_failed;
        char **paths;              /* the songs to look at: 'R' (look again) or '-', then the full path */
        int  count, cap;
        bool want_all;             /* add every song once the library is ready */
    } lyrics_batch;              /* LyricsBatch */
    char     lyrics_message[400];  /* how the last batch went, for the web page */
    unsigned lyrics_finished;

    /* Move mode: one song of the shown playlist is picked up and follows the D-Pad or stylus. */
    bool     reorder_active;
    int      reorder_from;         /* where it was, for Cancel */
    bool     touch_reorder;

    /* Choosing several songs of the shown list (from a song's options): A or a tap adds and removes. */
    bool     select_active;
    bool    *select_on;            /* per row */
    int      select_rows;
    int      select_count;
    char     select_title[64];     /* "3 songs chosen" */

    int      a_hold;               /* frames A has been held on a row with a menu; -1 once used */
    int      a_hold_row;
    int      touch_hold;           /* frames a touch has rested on one row */

    /* Lyrics of the playing song (lyrics.h) and their layout */
    Lyrics    lyrics;
    char      lyrics_song[LIBRARY_PATH_MAX];  /* the song they were looked up for */
    struct {
        bool   active;
        bool   ok;
        char   path[LIBRARY_PATH_MAX];
        Lyrics lyrics;
    } lyrics_load;                            /* being read on the files thread */
    LyricPos *lyric_pos;                      /* per word piece */
    LyricBox *lyric_box;                      /* per line */
    float     lyrics_height;                  /* all lines, top to bottom */

    /* Visualizers: the music analysed, the cover's colours and particles */
    Spectrum    spectrum;
    uint8_t     palette[3][3];        /* vivid colours of the cover (RGB) */
    int         palette_count;        /* 0: use the accent colours */
    VisParticle particles[VIS_PARTICLES];
    BlocksGame  blocks;               /* Blocks' game (playing while it shows) */
    RainDrop    rain[RAIN_DROPS];     /* Rainy Window's drops on the glass */
    /* Okay Hey: the waveform scrolling by (newest at okay_head), the word showing, and the beat's effects. */
    float       okay_wave[OKAY_WAVE];
    int         okay_head;
    int         okay_key;             /* which word is showing (changes when the next one starts) */
    unsigned    okay_word_frame;      /* app->frame when it started */
    int         okay_stroke;          /* the brush stroke behind it */
    float       okay_shake, okay_flash;
    /* The chosen theme from the SD card (NULL while it is read, or without one); the song it last started for, and where in it. */
    VisTheme   *vistheme;
    char        theme_folder[VIS_THEME_FOLDER]; /* whose it is, or which couldn't be read */
    bool        theme_failed, theme_warned;
    int         theme_generation;               /* goes up with every theme read */
    uint32_t    theme_song, theme_pos;
    struct {
        bool      active;
        char      folder[VIS_THEME_FOLDER];
        VisTheme *theme;
        char      error[VT_ERROR_MAX];
    } theme_load;                               /* being read on the files thread */
    int         particles_for;        /* the visualizer they were set up for, or -1 */
    VisTrail    trail[VIS_TRAIL];     /* Nostalgic: the last shapes, newest at trail_head */
    int         trail_head;
    float       vis_bars[VIS_BARS];   /* Spectrum's bars, smoothed over time */
    float       vis_bass, vis_level;  /* the bass and loudness, smoothed: things breathe rather than jump */
    float       vis_travel;           /* how far grids have run toward you (faster when loud) */
    int         vis_tile;             /* Tiles: the tile outlined, moving on with each beat */
    float       vis_tile_glow;        /* ...and its glow, bright on the beat */
    uint32_t    vis_seed;

    /* Cover art of the playing song, decoded on the worker thread */
    char     cover_path[LIBRARY_PATH_MAX];  /* the song the shown (or missing) cover belongs to */
    bool     cover_shown;
    struct {
        bool        active;
        char        path[LIBRARY_PATH_MAX];
        AudioFormat format;
        bool        ok;
        uint8_t     pixels[COVER_SIZE * COVER_SIZE * 4];
        uint8_t     blur[COVER_BLUR_SIZE * COVER_BLUR_SIZE * 4];
        uint8_t     palette[3][3];
        int         palette_count;
    } cover_job;
    bool     blur_shown;           /* the blurred copy of the cover is ready (Flow) */

    /* Local share: sending to or receiving from another 3DS */
    bool           share_open;
    LinkStatus     share_status;
    int            share_pick;         /* the sender chosen in the list of those found */
    bool           share_done_seen;    /* the received files were taken in (library, playlist) */
    char           share_playlist[64]; /* the playlist made from what arrived */
    float          share_speed;        /* bytes a second */
    int            share_choice;       /* highlighted way to connect: 0 local wireless, 1 Wi-Fi */
    int            share_medium;       /* the way chosen last time (highlighted first next time) */

    /* Computer transfer */
    Transfer      *transfer;
    bool           transfer_open;
    TransferStatus transfer_status;
    bool           web_restart;        /* the page changed the playing song's file: reopen it */
    uint32_t       web_restart_ms;

    ThemeEntry     themes[UI_THEME_PREVIEWS]; /* the SD card's, by name */
    int            theme_count;

    /* Visualizer picker: a grid of previews, two to a row */
    bool     vis_open;
    int      vis_selected;
    ListView vis_list;             /* rows of two previews */
    bool     touch_in_vis;
    float    vis_touch_x;     /* where the finger went down in the picker (which tile of the row) */

    bool     help_open;

    /* Settings > Credits: a window whose list scrolls (screen_credits_height in screens.c) */
    bool     credits_open;
    bool     credits_changes;      /* it shows What's new instead */
    float    credits_scroll;       /* pixels scrolled down */
    bool     touch_in_credits;
    float    credits_touch_y, credits_touch_scroll;

    /* The first-launch welcome (welcome.h) */
    bool     welcome_open;
    int      welcome_step;         /* WelcomeStep */
    int      welcome_choice;       /* the option picked on this page */
    int      welcome_dir;          /* +1 went forward, -1 back (which side the page slides in from) */
    int      welcome_pressed;      /* what the stylus is on (WELCOME_HIT_ or an option) */
    bool     welcome_lyrics;       /* chose to download lyrics */
    bool     welcome_lyrics_asked; /* the lyrics page was shown (its default was set) */
    bool     welcome_lyrics_pending; /* start downloading once the library is ready */
    bool     settings_open;
    bool     queue_open;           /* Up Next */
    /* Lyrics scrolled by hand (C-Stick, ZL/ZR, or dragging on Now Playing) */
    bool     lyrics_manual;
    float    lyrics_manual_y;      /* where the reader scrolled to, like anim.lyrics_scroll */
    uint64_t lyrics_manual_ms;     /* when they last did */
    bool     touch_lyrics;         /* a drag on Now Playing may scroll the lyrics */
    bool     touch_lyrics_drag;    /* ...and it does */
    float    touch_lyrics_y0, touch_lyrics_from;
    bool     queue_moving;         /* a song in Up Next is picked up (D-Pad or stylus moves it) */
    bool     touch_in_queue;
    bool     touch_queue_drag;     /* the stylus holds a song's grip */
    int      queue_hold;           /* frames a touch has rested on a row */
    int      settings_page;        /* SettingsPage */
    bool     settings_dirty;       /* changed since last saved */
    bool     settings_save_wanted; /* to be written on the files thread as soon as it is free */
    bool     settings_saving;
    struct {
        Settings settings;
        bool     ok;
    } settings_job;
    bool     quit;
    bool     can_dim;              /* main.c: the console lets the app lower the backlight */
    unsigned frame;                /* counts 60ths of a second (more than one per update when drawing falls behind) */
    int      frame_steps;          /* 60ths of a second this update covers: 1, or more after a slow frame */
    uint64_t step_clock_ms;        /* when the last update was */
    float    step_carry;           /* the part of a 60th left over, so the clock doesn't drift */

    /* Redrawing: with animations off, the screens are only redrawn when something changed. */
    bool     dirty;
    unsigned signature;

    /* Dragging the list's scroll bar */
    bool     scrub_list;
    char     scrub_initial[8];     /* letter shown beside the thumb, or "" */

    /* Touch tracking */
    bool     was_touching;
    bool     touch_in_list;
    bool     touch_in_settings;
    ButtonId touch_button;
    bool     touch_over_button;
    float    touch_x;
    float    touch_y;

    /* Held-button repeat counters */
    int      hold_up;
    int      hold_down;
    int      hold_left;
    int      hold_right;

    /* Visual feedback */
    int      button_flash[BTN_COUNT]; /* a physical button triggered this on-screen button */
    int      track_flash;             /* the current track just changed */

    /* The windows (panels.c), and the effects chosen there: until the app closes, so nothing sounds odd at the next start */
    Panels   panel;
    Effects  effects;
    /* Listening time not yet added to the play counts */
    char     listen_path[LIBRARY_PATH_MAX];
    uint32_t listen_ms;
    uint64_t listen_clock;

    /* Starting up, behind the splash screen (splash.c) */
    bool     splash;
    int      load_step;               /* what is loaded so far, one thing a frame */
    int      splash_idle;             /* frames since anything was still loading */
    uint64_t splash_ms;               /* when it began */

    /* Frame timing, shown when L+R+SELECT turns it on */
    bool     show_perf;
    float    perf_cpu_ms;
    float    perf_gpu_ms;
    int      perf_visualizer;         /* on the upper screen in the last frame, or -1 */
    const char *perf_part;            /* the slowest part of the last app_update */
    uint32_t perf_part_ms;
    uint64_t perf_part_since;
    uint32_t perf_update, perf_wait, perf_draw, perf_top; /* the last frame (main.c), ms */
    PerfMoment perf[PERF_COUNT];
    PerfKind perf_kind;               /* what is going on, for the slowest frames */
    uint64_t perf_kind_until;
    uint64_t perf_started_ms;         /* when the app started (main.c) */
    uint64_t perf_picker_ms;          /* when the picker opened, until its previews are there */
    unsigned perf_song;               /* the audio request last measured */
    bool     perf_skip;               /* the keyboard or the Home Menu was open: this frame's time means nothing */
    bool     perf_seen;               /* the display was on: the numbers are saved on exit */

    /* System status for the upper screen */
    bool     battery_known;
    int      battery_level;           /* 0-5 */
    int      battery_percent;         /* 0-100, or -1 when the system doesn't say */
    bool     charging;
} App;

void app_init(App *app, bool audio_ok);
void app_exit(App *app);
void app_update(App *app, const AppInput *input);
void app_set_battery(App *app, bool known, int level, int percent, bool charging);
/* How long the last frame took to prepare (CPU) and draw (GPU), in milliseconds. */
void app_set_perf(App *app, float cpu_ms, float gpu_ms);

/* True while music should keep the console awake (used for lid-closed playback). */
bool app_is_playing(const App *app);
/* True while the console should stay awake with the lid closed (music, or a computer transfer). */
bool app_keeps_awake(const App *app);
bool app_animations(const App *app);
/* Rainy Window: how far the rain outside slants (x per y), changing slowly like the wind. */
float app_rain_wind(const App *app);
/* Okay Hey: the word to show now (the synced lyric word being sung); its key changes when the next word starts.
 * False when there is nothing to show (no synced lyrics, or nothing being sung). */
bool app_okay_word(const App *app, char *out, size_t size, int *key);

/* True while the upper screen shows lyrics (the setting is on and the song has some). */
bool app_lyrics_shown(const App *app);
/* True when the song has lyrics ready to show. */
bool app_has_lyrics(const App *app);
/* The visualizer shown now (Lyrics becomes Classic for songs without lyrics). */
int  app_visualizer(const App *app);
/* What the local share screen shows. */
typedef enum {
    SHARE_VIEW_CHOOSE,      /* local wireless or Wi-Fi? */
    SHARE_VIEW_PREPARING,   /* sender: listing the files */
    SHARE_VIEW_HOSTING,     /* sender: waiting for a 3DS to join */
    SHARE_VIEW_SCANNING,    /* receiver: the 3DS consoles sending nearby */
    SHARE_VIEW_CONNECTING,
    SHARE_VIEW_WAITING,     /* connected: the offer is on its way, or waiting for the answer */
    SHARE_VIEW_OFFER,       /* receiver: Receive or No thanks */
    SHARE_VIEW_MOVING,      /* the files are going across */
    SHARE_VIEW_DONE,
    SHARE_VIEW_DECLINED,
    SHARE_VIEW_STOPPED,     /* by the other 3DS */
    SHARE_VIEW_CANCELLED,   /* on this one */
    SHARE_VIEW_FAILED
} ShareView;

ShareView app_share_view(const App *app);
/* The error to show with SHARE_VIEW_FAILED (or an offer that doesn't fit), or "". */
const char *app_share_error(const App *app);
/* Rows of the list of 3DS consoles found (SHARE_VIEW_SCANNING). */
#define SHARE_ROWS_SHOWN 3
UiRect app_share_row_rect(int index);
/* The two ways to connect (SHARE_VIEW_CHOOSE): 0 local wireless, 1 Wi-Fi. */
UiRect app_share_choice_rect(int index);
/* Home's cards: three big ones (the automatic playlists) over five small ones (the library). */
UiRect app_home_card_rect(int card);
bool app_home_cover_ready(const App *app, int list, int place);
/* The height of library rows: Compact or Spaced (Settings > List rows). */
float app_row_height(const App *app);
/* The ready cover for an album's row (for ui_home_cover_draw), or -1. */
int  app_row_cover(const App *app, int row);
/* Where the message is, and whether it offers Undo now. */
UiRect app_toast_rect(const App *app);
bool app_undo_shown(const App *app);
bool app_is_favorite(const App *app, const char *path);

/* What the windows (panels.c) need from the app. */
void app_effects_changed(App *app);
void app_equalizer_changed(App *app);
void app_count_listening(App *app); /* adds the time so far to the play counts */
void app_play_top(App *app, int tab, int index); /* plays a song, or an artist's or album's songs, from Stats */
/* A year's listening file. */
void app_year_file(char *out, size_t size, int year);
/* Makes a playlist of the songs played most that year. */
bool app_save_year_playlist(App *app, const Year *year);
/* The small cover of a track, as a slot for ui_home_cover_draw, or -1 when it has none (yet). */
int  app_track_cover(const App *app, int track);
void app_open_most_played(App *app); /* the automatic playlist as a list, from Stats */
void app_toggle_play(App *app);
void app_skip(App *app, int direction);
void app_cancel_touch(App *app);
int  app_repeat_key(const AppInput *in, u32 mask, int *hold); /* 1: pressed, 2: repeating while held, 0: neither */

/* A visualizer's name, for buttons and the picker. */
const char *app_visualizer_name(const App *app, int which); /* VIS_CUSTOM + n: the nth theme */
/* Colour `index` (0-2) for visualizers: the cover's, or the accent's. Alpha 255. */
uint32_t app_vis_color(const App *app, int index);
/* The playback time the lyrics follow (slightly ahead, so words light up in time). */
uint32_t app_lyrics_time(const App *app);
/* Where the lyrics view should be scrolled to now (app_update eases toward it). */
float app_lyrics_target(const App *app);

/* True once every n 60ths of a second (on the update that reaches a multiple of n). */
bool app_every(const App *app, unsigned n);
/* True when the screens need drawing this frame (always, while animations are on). */
bool app_needs_redraw(const App *app);
void app_drawn(App *app);

/* Queries used by the screens. */
ViewKind    app_view(const App *app);
const char *app_view_title(const App *app);
const char *app_header_title(const App *app);
int         app_list_count(const App *app);
void        app_list_row(const App *app, int index, ListRow *row);
ListMode    app_list_mode(const App *app);
bool        app_list_busy(const App *app);
bool        app_button_rect(const App *app, ButtonId id, UiRect *out);
bool        app_button_enabled(const App *app, ButtonId id);
bool        app_button_pressed(const App *app, ButtonId id);

/* Playback position as the listener should see it (follows the timebar while dragging). */
uint32_t app_position_ms(const App *app);
uint32_t app_sleep_remaining_ms(const App *app); /* 0 when the sleep timer is off */
uint32_t app_duration_ms(const App *app);
bool     app_can_seek(const App *app);

/* The scroll bar's touch zone and track (shared by drawing and touch). */
#define LIST_SCROLL_TOUCH_X 288.0f
#define LIST_SCROLL_TRACK_Y (LIST_Y + 4.0f)
#define LIST_SCROLL_TRACK_H (LIST_H - 8.0f)

/* Options menu, shared by drawing and touch handling. */
UiRect app_menu_panel(const App *app);

/* Where Now Playing's focus ring goes around `focus`, and its corner radius. */
bool   app_now_focus_rect(const App *app, NowFocus focus, UiRect *out, float *radius);
float  app_menu_list_y(const App *app);
int    app_menu_count(const App *app);
void   app_menu_row(const App *app, int index, MenuRow *row);

/* Settings list layout, shared by drawing and touch handling. */
float  app_settings_row_y(const App *app, int row);
float  app_queue_row_y(const App *app, int row);
const char *app_settings_page_title(int page);
int    app_setting_at(const App *app, int row);   /* the SettingRow shown at a row of the current page */
int    app_settings_rows(const App *app);         /* rows on the current page */
UiRect app_settings_segment_rect(float row_y, int segment, int count); /* Light/Dark, On/Off, seek steps */
UiRect app_settings_swatch_rect(float row_y, int accent);
/* The visualizer picker's tile for visualizer `index`, on screen (scrolled). */
UiRect app_vis_tile_rect(const App *app, int index);
/* The picker's Light (0) and Dark (1) switch. */
UiRect app_vis_theme_rect(int mode);

#endif
