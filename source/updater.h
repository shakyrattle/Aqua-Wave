#ifndef UPDATER_H
#define UPDATER_H

/*
 * The app replacing itself with a new version from its GitHub releases, or a
 * build from the computer while developing it (3DS only): the .3dsx file it was started from, or the installed Home Menu title. Runs on its
 * own thread; update.c does the network part.
 */

#include <stdbool.h>

#include "update.h"

typedef enum { UPDATER_GITHUB, UPDATER_COMPUTER } UpdaterSource;

typedef enum {
    UPDATER_IDLE,
    UPDATER_LOOKING,
    UPDATER_NOT_FOUND,
    UPDATER_FOUND,      /* a build, waiting for the go-ahead */
    UPDATER_GETTING,    /* downloading and installing */
    UPDATER_DONE,       /* installed: the app must close, and starts again by itself */
    UPDATER_FAILED,
    UPDATER_NO_WIFI,
    UPDATER_NO_HTTPS    /* built without curl: only from a computer */
} UpdaterState;

typedef struct {
    UpdaterState state;
    UpdaterSource source;
    UpdateOffer  offer;
    bool         same;      /* nothing newer than what is running */
    bool         missing;   /* there is a new one, but not of this kind */
    float        progress;  /* 0..1 */
    char         error[120];
} UpdaterStatus;

extern const char app_version[];  /* "1.0.0": VERSION in the Makefile */
extern const char app_build_id[]; /* when this build was made (build_info.c) */

/* How the app was started (main's argv), so it knows which file it is. */
void updater_init(int argc, char *const *argv);
bool updater_is_title(void);        /* installed on the Home Menu, rather than a .3dsx */
const char *updater_path(void);     /* the .3dsx file, "" for a title */

void updater_look(UpdaterSource source);
void updater_install(void);
void updater_stop(void);            /* also when closing the app */
bool updater_busy(void);            /* installing: don't sleep */
void updater_status(UpdaterStatus *out);
void updater_prepare_restart(void); /* after UPDATER_DONE, just before the app closes */

#endif
