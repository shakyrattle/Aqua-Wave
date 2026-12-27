#ifndef LIBRARY_H
#define LIBRARY_H

/*
 * The music library: every playable song under the Music folder, with its
 * tags, and the Songs / Artists / Albums lists built from them.
 *
 * Portable: plain C and POSIX directory functions, unit-tested on the host.
 *
 * A scan walks the folder tree a few entries per update and reads tags a few
 * files per update, so the interface stays responsive. Tags are cached in a
 * text file on the SD card and reused for files seen before; a "full" rescan
 * reads every file again (for tags edited on a computer). The previous index
 * stays usable until a rescan finishes.
 *
 * Playlist files (.m3u, .m3u8) found on the way are listed too (see playlist.h).
 *
 * Display rules: a missing title becomes the file name, a missing album the
 * song's folder name; songs without an artist are grouped as "Unknown Artist".
 */

#include <dirent.h>
#include <stdbool.h>

#include "formats.h"
#include "tags.h"

#define LIBRARY_PATH_MAX 768

typedef struct {
    char       *path;          /* full path on the SD card */
    const char *title;         /* display title */
    const char *artist;        /* "" when unknown */
    const char *album;         /* display album, "" when unknown */
    const char *album_artist;  /* "" when not tagged */
    char       *tags;          /* raw tags: title, artist, album, album artist ('\0'-separated) */
    char       *fallbacks;     /* display strings made from the path, when tags are missing */
    int         track;
    int         disc;
    AudioFormat format;
    bool        has_tags;
    long long   added;         /* when the library first saw it (seconds since 1970), 0 if unknown */
} LibraryTrack;

typedef struct {
    const char *name;    /* artist or album name, ready to display */
    const char *detail;  /* albums: who made it ("Various Artists" for mixes) */
    int        *tracks;  /* track indices in play order */
    int         count;
} LibraryGroup;

typedef enum {
    LIBRARY_IDLE,     /* never scanned */
    LIBRARY_READY,
    LIBRARY_MISSING,  /* there is no Music folder */
    LIBRARY_ERROR     /* the Music folder could not be read */
} LibraryState;

typedef struct {
    const char *path;
    const char *title, *artist, *album, *album_artist;
    int         track, disc;
    long long   added;
} LibraryCacheEntry;

/* Song details changed in the app and kept by it (for files it can't write, such as Ogg). */
typedef struct {
    char *path;
    char *tags;   /* title, artist, album, album artist ('\0'-separated) */
    int   track;
} LibraryEdit;

typedef struct {
    char          root[LIBRARY_PATH_MAX];
    char          cache_path[LIBRARY_PATH_MAX];
    LibraryState  state;       /* result of the last finished scan */
    bool          scanning;
    int           error_code;
    unsigned      generation;  /* increases whenever a new index replaces the old one */

    /* The current index. */
    LibraryTrack *tracks;
    int           count;
    int          *songs;       /* all tracks, A-Z by title */
    int          *by_path;     /* all tracks, sorted by path (for lookups) */
    LibraryGroup *artists;
    int           artist_count;
    LibraryGroup *albums;
    int           album_count;
    int          *artist_order;
    int          *album_order;
    char        **audio_dirs;  /* folders holding at least one audio file, sorted */
    int           audio_dir_count;
    char        **playlist_files;  /* .m3u and .m3u8 files found, sorted */
    int           playlist_file_count;

    /* The scan in progress. */
    LibraryTrack *scan_tracks;
    int           scan_count;
    int           scan_capacity;
    char        **dirs;
    int           dir_count;
    int           dir_capacity;
    DIR          *dir;
    char          dir_path[LIBRARY_PATH_MAX];
    bool          dir_has_audio;
    char        **scan_audio_dirs;
    int           scan_audio_dir_count;
    int           scan_audio_dir_capacity;
    char        **scan_playlists;
    int           scan_playlist_count;
    int           scan_playlist_capacity;
    bool          walking;
    int           next_tag;
    int           tags_needed;
    int           tags_done;
    int           cache_hits;
    bool          reread_tags;

    /* Cached tags from the last scan (entries point into cache_text). */
    LibraryCacheEntry *cache;
    int           cache_count;
    char         *cache_text;
    bool          cache_loaded;
    bool          from_saved;  /* the index is last time's (library_open_saved): the scan checks it */

    /* Edits kept by the app, applied over the files' own tags at every scan. */
    char          edits_path[LIBRARY_PATH_MAX];
    LibraryEdit  *edits;
    int           edit_count;
    bool          edits_loaded;

    /* Songs changed outside the library (on the web page): their cached tags are read again. */
    char        **stale;
    int           stale_count;

    /* When songs were added: a file's time, for songs found before dates were kept (and on the first scan). */
    long long   (*file_time)(const char *path); /* NULL: the file's modification time from stat */
    bool          added_missing;                /* a song had no date: the cache is written again */
} Library;

void library_init(Library *lib, const char *root, const char *cache_path);
void library_free(Library *lib);

/*
 * Shows the songs found last time at once, without looking at the SD card
 * (false when there are none saved). Scan afterwards: the index is only
 * replaced (and the generation goes up) when something is different.
 */
bool library_open_saved(Library *lib);

/* Starts a scan (restarting one in progress). With reread_tags, cached tags are ignored. */
void library_scan(Library *lib, bool reread_tags);

/* Advances the scan. Returns true when a scan finished during this call. */
bool library_update(Library *lib, int entry_budget, int tag_budget);

/* Progress of the scan in progress, for messages. */
int library_scan_found(const Library *lib);
int library_scan_tags_left(const Library *lib);

/* Where edits kept by the app are stored ("" keeps them in memory only). */
void library_set_edits_file(Library *lib, const char *path);

/*
 * Changes one song's title, artist, album, album artist and track number in
 * the index (the disc number stays), rebuilding the lists and saving the tag
 * cache. With keep_in_app, the change is also stored in the edits file so it
 * survives rescans (for files whose own tags can't be written).
 * Returns false when out of memory (the library then reports an error).
 */
bool library_set_tags(Library *lib, int track, const TrackTags *tags, bool keep_in_app);

/* The next scan reads this song's tags from the file again (its cached ones are out of date). */
void library_forget(Library *lib, const char *path);

/* Edits kept by the app were changed on disk: read them again at the next scan. */
void library_reload_edits(Library *lib);

/* Stores one song's details in an edits file without a library (used by the web server). */
bool library_store_edit(const char *edits_file, const char *song_path, const TrackTags *tags);

/* A song's own details (not the stand-ins used for display when they are missing). */
void library_track_tags(const Library *lib, int track, TrackTags *out);

/* Index of the track with this path, or -1. */
int library_find(const Library *lib, const char *path);

/*
 * True if `folder` or any folder inside it holds an audio file (including
 * unsupported formats, so those can still be explained). Always true before
 * the first scan has finished.
 */
bool library_folder_has_audio(const Library *lib, const char *folder);

/* The artist or album group containing a track, or -1; *row receives its position in that group. */
int library_artist_of(const Library *lib, int track, int *row);
int library_album_of(const Library *lib, int track, int *row);

#endif
