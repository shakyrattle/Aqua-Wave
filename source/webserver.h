#ifndef WEBSERVER_H
#define WEBSERVER_H

/*
 * A small web server for organizing the Music folder from a computer's
 * browser on the same Wi-Fi network: list folders, upload songs, make,
 * rename, move and delete files and folders, and download songs.
 *
 * Portable: BSD sockets and C file functions (libctru provides both on the
 * 3DS), unit-tested on the host over the loopback interface.
 *
 * It is driven from the app's main loop: webserver_poll() does a bounded
 * amount of non-blocking work per call, so drawing stays responsive.
 *
 * The page can also read and change songs' details (tagwrite.c; Ogg changes
 * go to the app's edits file), manage the app's playlists (playlist.c), save
 * a selection as one ZIP, and ask the app to download lyrics.
 *
 * Every /api request needs a session from POST /api/login with the PIN shown
 * on the 3DS; repeated wrong PINs lock logins for a while. All paths are
 * relative to the Music folder and can't leave it.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "zipstream.h"

#define WEB_MAX_CONNECTIONS 6
#define WEB_MAX_SESSIONS    4
#define WEB_PATH_MAX        768
#define WEB_HEAD_MAX        8192
#define WEB_BODY_MAX        (1024 * 1024)

typedef struct {
    const char          *root;        /* the Music folder */
    const char          *pin;         /* digits shown on the 3DS */
    const unsigned char *page;        /* the web page served at "/" */
    size_t               page_size;
    uint64_t           (*now_ms)(void);
    uint32_t           (*random)(void);       /* for session tokens */
    long long          (*free_bytes)(void);   /* SD card free space, or NULL */
    const char          *edits_file;          /* where Ogg details are kept (library.h), or NULL */
    const char          *playlist_dir;        /* the app's playlists, or NULL to leave them out */
    const char          *export_dir;          /* where the app exports playlists (see playlist.h) */
    const char          *theme_json;          /* the app's colours for the page (theme_web_json), or NULL */
    /* Called before a file (or anything under a folder) is changed, so a song playing from it can be closed. */
    void               (*release)(const char *path, void *context);
    void                *release_context;
} WebServerConfig;

/* Lyrics downloads asked for from the page. The app (which can go online) takes the request,
   downloads them from LRCLIB (lrclib.h) and reports how it is going here. */
typedef struct {
    char **paths;      /* full paths of songs or folders */
    int    count;
    bool   all;        /* every song in the library */
    bool   replace;    /* look again even for songs that have lyrics */
    bool   stop;       /* stop the downloads in progress */
} WebLyricsRequest;

typedef struct {
    bool     available;      /* the app can download lyrics now */
    char     reason[160];    /* why it can't, shown on the page */
    bool     running;
    int      done, total;    /* songs looked at, songs to look at */
    int      words, lines, plain, not_found;
    char     current[256];   /* the song being looked up */
    char     message[200];   /* how the last run went */
    unsigned finished;       /* counts finished runs, so the page can refresh */
} WebLyricsStatus;

typedef enum {
    CONN_FREE,
    CONN_HEADERS,    /* reading the request line and headers */
    CONN_BODY,       /* reading a request body (an upload streams to a file) */
    CONN_RESPONSE    /* sending */
} WebConnState;

typedef struct {
    int          fd;
    WebConnState state;
    uint64_t     last_ms;
    char         head[WEB_HEAD_MAX];
    size_t       head_len;

    /* The request */
    char         method[8];
    char         target[2048];
    long long    content_length;
    long long    body_read;
    bool         authed;
    bool         keep_alive;
    int          route;
    char        *body;                /* request bodies that aren't uploads (up to WEB_BODY_MAX) */
    size_t       body_len;
    FILE        *upload;
    char         upload_temp[WEB_PATH_MAX + 8];
    char         upload_final[WEB_PATH_MAX];

    /* The response */
    char        *out;                 /* headers and any generated body */
    size_t       out_len;
    size_t       out_sent;
    const unsigned char *mem;         /* a body in memory (the page) */
    size_t       mem_len;
    size_t       mem_sent;
    FILE        *stream;              /* a body read from a file (downloads) */
    ZipStream   *zip;                 /* or a folder as a ZIP made while sending */
    long long    stream_left;
    unsigned char chunk[16384];
    size_t       chunk_len;
    size_t       chunk_sent;
    bool         close_after;
} WebConn;

typedef struct {
    WebServerConfig config;
    int       listen_fd;
    int       port;
    WebConn   conns[WEB_MAX_CONNECTIONS];
    char      sessions[WEB_MAX_SESSIONS][33];
    int       next_session;
    int       failed_logins;
    uint64_t  locked_until_ms;

    /* What the 3DS screen shows */
    uint64_t  last_authed_ms;     /* the last request from a logged-in browser */
    char      upload_name[256];   /* the song arriving now, or "" */
    long long upload_done;
    long long upload_total;
    int       files_received;
    int       changes;            /* anything changed in the Music folder or playlists (rescan when done) */
    char    **edited;             /* songs whose contents changed (their cached details are out of date) */
    int       edited_count;
    char      last_event[160];

    WebLyricsRequest lyrics_request;  /* waiting for the app (webserver_take_lyrics) */
    bool             lyrics_pending;
    WebLyricsStatus  lyrics;          /* set by the app (webserver_set_lyrics_status) */
} WebServer;

/* Starts listening on `port` (0 picks a free one; see server->port). False if the port can't be used. */
bool webserver_start(WebServer *server, const WebServerConfig *config, int port);

/* Accepts connections and moves data, up to about `byte_budget` bytes of file data. */
void webserver_poll(WebServer *server, size_t byte_budget);

void webserver_stop(WebServer *server);

/* True when a logged-in browser was active in the last `ms` milliseconds. */
bool webserver_browser_active(const WebServer *server, uint64_t ms);

/* A lyrics request from the page, if one is waiting: *out takes it over (free it with webserver_free_lyrics). */
bool webserver_take_lyrics(WebServer *server, WebLyricsRequest *out);
void webserver_free_lyrics(WebLyricsRequest *request);
/* What the page shows about lyrics downloads. */
void webserver_set_lyrics_status(WebServer *server, const WebLyricsStatus *status);

/* Turns a path relative to the Music folder ("/Rock/song.mp3") into a full one; false if it
   tries to leave the folder or uses characters the SD card can't store. (Exposed for tests.) */
bool webserver_resolve(const char *root, const char *relative, char *out, size_t out_size);

#endif
