#ifndef PLAYLIST_H
#define PLAYLIST_H

/*
 * Playlists: M3U files read from and written to the SD card.
 *
 * Portable: plain C and POSIX file functions, unit-tested on the host.
 *
 * Two kinds of playlist appear in the app:
 * - "My playlists", kept in the app's own folder (sdmc:/3ds/aqua-wave/
 *   playlists). They are made and changed in the app and saved as .m3u8 files
 *   with full paths, so they keep working wherever the songs are.
 * - Playlists found in the Music folder (.m3u or .m3u8, made on a computer or
 *   another player). They can be played as they are and copied into "My
 *   playlists" to change them; the app never rewrites them.
 *
 * Exporting writes a copy of one of "My playlists" into the Music folder
 * (Music/Playlists) with paths relative to that file, which most players on
 * a computer understand.
 *
 * Paths read from a playlist are matched to the library: exactly, then
 * ignoring letter case, then by the last folders and file name (for lists
 * made on a computer, such as "D:\Music\Album\Song.mp3"). Entries that match
 * nothing are kept and shown as missing.
 */

#include <stdbool.h>

#include "library.h"

#define PLAYLIST_NAME_MAX   100   /* bytes, including the terminator */
#define PLAYLIST_NAME_CHARS 32    /* longest name typed in the app, in characters */
#define PLAYLIST_MAX_ITEMS  5000

typedef struct {
    char   name[PLAYLIST_NAME_MAX];
    char   path[LIBRARY_PATH_MAX];  /* the file on the SD card */
    bool   sd;                      /* found in the Music folder (read-only) */
    char **items;                   /* song paths, in order */
    int    count;
    int    capacity;
} Playlist;

void playlist_init(Playlist *pl, const char *name, const char *path);
void playlist_free(Playlist *pl);

/*
 * Reads an M3U or M3U8 file. Relative paths are taken from the playlist's
 * folder; "/Music/x.mp3" gets the playlist's drive ("sdmc:"). The name comes
 * from a #PLAYLIST: line, or else the file name. Returns false if the file
 * could not be opened.
 */
bool playlist_load(Playlist *pl, const char *path);

/*
 * Writes the playlist to `path` (an .m3u8 file, UTF-8). With relative_to set,
 * song paths are written relative to that folder; otherwise they are written
 * in full. Titles for #EXTINF lines come from the library when given.
 */
bool playlist_save(const Playlist *pl, const char *path, const char *relative_to, const Library *lib);

/* The playlist as .m3u8 text (malloc'd), as playlist_save would write it. */
char *playlist_text(const Playlist *pl, const char *relative_to, const Library *lib, size_t *out_len);

/* Matches item paths to library songs (rewriting them to the library's spelling). Returns how many matched. */
int  playlist_resolve(Playlist *pl, const Library *lib);

bool playlist_add(Playlist *pl, const char *song_path);
bool playlist_contains(const Playlist *pl, const char *song_path);
void playlist_remove(Playlist *pl, int index);
/* Moves an item one place up (-1) or down (+1). Returns false at either end. */
bool playlist_move(Playlist *pl, int index, int delta);
/* Moves the item at `from` so it ends up at `to`, shifting the ones between. */
bool playlist_move_to(Playlist *pl, int from, int to);

typedef enum {
    PLAYLIST_SORT_TITLE,
    PLAYLIST_SORT_ARTIST,   /* then album, disc and track */
    PLAYLIST_SORT_ALBUM,    /* then disc and track */
    PLAYLIST_SORT_FILE,     /* file name */
    PLAYLIST_SORT_COUNT
} PlaylistSort;

/* Sorts once (ties keep their order); songs not in the library go last. */
void playlist_sort(Playlist *pl, const Library *lib, PlaylistSort by);

/* ---- Helpers (exposed for tests) ---------------------------------------------- */

/* Normalises "a//b/./c/../d" to "a/b/d" in place, keeping a "sdmc:/" or "/" root. */
void playlist_normalize_path(char *path);

/* Path of `target` relative to the folder `from_dir` ("../Album/Song.mp3"). */
bool playlist_relative_path(char *out, size_t out_size, const char *from_dir, const char *target);

/* A file name made from a playlist name: characters FAT can't store become '_'. */
void playlist_file_stem(char *out, size_t out_size, const char *name);

/* Converts Latin-1 text to UTF-8 when it is not valid UTF-8 already. */
void playlist_fix_encoding(char *out, size_t out_size, const char *in);

/* ---- The set of playlists shown in the app -------------------------------------- */

typedef struct {
    char      dir[LIBRARY_PATH_MAX];         /* "My playlists" folder */
    char      export_dir[LIBRARY_PATH_MAX];  /* where exports go (inside the Music folder) */
    Playlist *lists;                         /* "My playlists" A-Z, then the SD card's A-Z */
    int       count;
    int       capacity;
    int       own_count;                     /* how many of `lists` are "My playlists" */
    unsigned  generation;                    /* increases whenever the set or an item changes */
} PlaylistStore;

void playlists_init(PlaylistStore *store, const char *dir, const char *export_dir);
void playlists_free(PlaylistStore *store);

/*
 * Reloads everything: the app's folder and the given playlist files found in
 * the Music folder (exports of "My playlists" are left out, as they would
 * only repeat them). Items are matched to the library.
 */
void playlists_reload(PlaylistStore *store, char *const *sd_files, int sd_count, const Library *lib);

/*
 * Creates an empty playlist (a name already in use gets " (2)" and so on).
 * Returns its index in store->lists, or -1 if the file could not be written.
 */
int  playlists_create(PlaylistStore *store, const char *name, const Library *lib);

/* Renames one of "My playlists". Returns its new index, or -1 on failure. */
int  playlists_rename(PlaylistStore *store, int index, const char *name, const Library *lib);

/* Deletes one of "My playlists" (the file too). */
bool playlists_delete(PlaylistStore *store, int index);

/* Saves one of "My playlists" after its items changed. */
bool playlists_save(PlaylistStore *store, int index, const Library *lib);

/* Copies any playlist into "My playlists". Returns the new index, or -1. */
int  playlists_copy(PlaylistStore *store, int index, const Library *lib);

/* Writes one of "My playlists" to the export folder. `out_path` receives the file written. */
bool playlists_export(PlaylistStore *store, int index, const Library *lib, char *out_path, size_t out_size);

/* Index of the playlist stored in `path`, or -1. */
int  playlists_find(const PlaylistStore *store, const char *path);

#endif
