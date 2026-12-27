#ifndef TRANSFER_H
#define TRANSFER_H

/*
 * Computer transfer (3DS only): starts Wi-Fi networking and the web server
 * (webserver.c) for the Music folder, with an address and a PIN to show.
 */

#include <stdbool.h>

#include "webserver.h" /* WebLyricsRequest, WebLyricsStatus */

typedef enum {
    TRANSFER_STOPPED,
    TRANSFER_RUNNING,
    TRANSFER_NO_WIFI,   /* the 3DS isn't connected to a network */
    TRANSFER_FAILED     /* networking or the server couldn't start */
} TransferState;

typedef struct {
    TransferState state;
    char          address[40];     /* "http://192.168.1.23" */
    char          pin[8];
    bool          browser_connected;
    char          upload_name[256];  /* "" when nothing is arriving */
    long long     upload_done;
    long long     upload_total;
    int           files_received;
    int           changes;           /* anything changed in the Music folder */
    char          last_event[160];
} TransferStatus;

typedef struct Transfer Transfer;

Transfer     *transfer_create(void);
void          transfer_destroy(Transfer *t);
typedef struct {
    const char *music_root;
    const char *edits_file;     /* Ogg details kept by the app */
    const char *playlist_dir;   /* the app's playlists */
    const char *export_dir;     /* where playlists are exported */
    const char *theme_json;     /* the app's colours for the page (theme_web_json) */
} TransferPaths;

TransferState transfer_start(Transfer *t, const TransferPaths *paths);

/* Called before the server changes a file or folder, so a song playing from it can be closed. */
void          transfer_set_release(Transfer *t, void (*release)(const char *path, void *context), void *context);

/* Songs whose contents were changed (details edited, file replaced): `*list` gets them. */
int           transfer_edited(const Transfer *t, char *const **list);
void          transfer_poll(Transfer *t);
/* Lyrics downloads asked for from the page (see webserver.h), and how they are going. */
bool          transfer_take_lyrics(Transfer *t, WebLyricsRequest *out);
void          transfer_set_lyrics_status(Transfer *t, const WebLyricsStatus *status);
void          transfer_stop(Transfer *t);
void          transfer_status(const Transfer *t, TransferStatus *out);

#endif
