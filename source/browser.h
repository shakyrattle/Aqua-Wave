#ifndef BROWSER_H
#define BROWSER_H

/*
 * Folder browser for the Music folder.
 *
 * Portable: uses only C and POSIX directory functions, which libctru provides
 * for the SD card ("sdmc:/"). Unit-tested on the host (see tests/).
 *
 * Folders are read a few entries per frame so the interface keeps drawing
 * (and can show a loading state) while a large folder is read from the SD card.
 * The listing that is on screen stays in place until the new one is complete.
 */

#include <dirent.h>
#include <stdbool.h>

#include "formats.h"

#define BROWSER_PATH_MAX 768

typedef enum {
    ENTRY_FOLDER,
    ENTRY_SONG,         /* MP3, WAV, FLAC or Ogg */
    ENTRY_UNSUPPORTED   /* an audio file in a format the player does not handle */
} EntryKind;

typedef struct {
    char       *name;   /* file or folder name as stored on the SD card (UTF-8) */
    EntryKind   kind;
    AudioFormat format; /* AUDIO_NONE for folders */
} BrowserEntry;

typedef enum {
    BROWSER_NONE,     /* nothing has been read yet */
    BROWSER_READY,    /* entries holds a folder listing (it may be empty) */
    BROWSER_MISSING,  /* the Music folder does not exist */
    BROWSER_ERROR     /* the Music folder could not be read */
} BrowserState;

typedef enum {
    BROWSER_EVENT_NONE,
    BROWSER_EVENT_LOADED,  /* a new listing replaced the shown one */
    BROWSER_EVENT_FAILED   /* a folder could not be read; see error_code */
} BrowserEvent;

typedef struct {
    char          root[BROWSER_PATH_MAX];   /* the Music folder; browsing never goes above it */

    /* The listing on screen. */
    char          path[BROWSER_PATH_MAX];
    BrowserEntry *entries;
    int           count;
    int           folder_count;
    int           song_count;
    int           unsupported_count;
    int           hidden_count;             /* non-audio files left out of the listing */
    BrowserState  state;
    int           error_code;               /* errno of the last failed read */

    /* A folder being read in the background. */
    bool          loading;
    int           load_steps;               /* frames spent on the current read */
    char          load_path[BROWSER_PATH_MAX];
    char          focus_name[BROWSER_PATH_MAX]; /* entry to select once loaded, or "" */
    DIR          *dir;
    BrowserEntry *load_entries;
    int           load_count;
    int           load_capacity;
    int           load_hidden;
} Browser;

void browser_init(Browser *b, const char *root);
void browser_free(Browser *b);

/* Starts reading `path`, replacing any read in progress. `focus_name` may be NULL. */
bool browser_open(Browser *b, const char *path, const char *focus_name);

/* Reads up to `budget` entries of the folder being loaded. Call once per frame. */
BrowserEvent browser_update(Browser *b, int budget);

/* Starts reading the subfolder at `index`. Returns false if it is not a folder. */
bool browser_enter(Browser *b, int index);

/* Starts reading the parent folder, focusing the folder we came from. False at the root. */
bool browser_go_up(Browser *b);

bool browser_at_root(const Browser *b);

/* Display name of the shown folder ("Music" at the root). */
const char *browser_title(const Browser *b);

/* Index of the entry called `name`, or -1. */
int browser_find(const Browser *b, const char *name);

#endif
