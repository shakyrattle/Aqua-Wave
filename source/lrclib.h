#ifndef LRCLIB_H
#define LRCLIB_H

/*
 * Finding lyrics online, from LRCLIB (https://lrclib.net), an open lyrics
 * database with a free API that needs no account.
 *
 * Portable: plain C, unit-tested on the host. The download itself is handed
 * in as a function (net.c on the 3DS, canned replies in the tests).
 *
 * The best lyrics win: word by word (LRCLIB's "lyricsfile", saved as TTML),
 * then line by line ("syncedLyrics", saved as LRC), then plain text
 * ("plainLyrics", saved as TXT). Files the app saved are listed in an index
 * file, so they (and only they) can be deleted again from the app.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LRCLIB_USER_AGENT "AquaWave/1.0 (Nintendo 3DS homebrew music player)"

typedef enum {
    LYRICS_FOUND_NONE,
    LYRICS_FOUND_PLAIN,
    LYRICS_FOUND_LINES,
    LYRICS_FOUND_WORDS
} LyricsFound;

typedef struct {
    long   id;
    char   track[256];
    char   artist[256];
    double duration;      /* seconds, 0 when unknown */
    bool   instrumental;
    char  *synced;        /* LRC text, or NULL */
    char  *plain;         /* or NULL */
    char  *lyricsfile;    /* LRCLIB's word-timed YAML, or NULL */
} LrclibRecord;

/* Request addresses (query values are percent-encoded). */
bool lrclib_url_get(char *out, size_t size, const char *artist, const char *track, const char *album, int duration_s);
bool lrclib_url_search(char *out, size_t size, const char *artist, const char *track);

/* Reads one record (an object) or a list of them. Returns how many; *out is malloc'd. */
int  lrclib_parse(const char *json, size_t len, LrclibRecord **out);
void lrclib_free(LrclibRecord *records, int count);

/* How good a record's lyrics are. */
LyricsFound lrclib_quality(const LrclibRecord *r);

/*
 * The best record for a song of `duration_s` seconds (0 when unknown): its
 * length must be within 4 seconds when both are known; better lyrics, then a
 * closer length, win. -1 when none fits.
 */
int lrclib_pick(const LrclibRecord *records, int count, double duration_s);

/* LRCLIB's word-timed YAML as TTML text (malloc'd), or NULL if it has no word times. */
char *lrclib_lyricsfile_to_ttml(const char *yaml, size_t *out_len);

/* ---- Downloading for a song -------------------------------------------------------- */

/* Fetches `url`: fills *body (malloc'd) and *status. Returns false when the network failed. */
typedef bool (*LrclibFetch)(const char *url, char **body, size_t *len, long *status, void *context);

typedef enum {
    LRCLIB_SAVED,          /* lyrics were saved (see *found and saved_path) */
    LRCLIB_NOT_FOUND,      /* LRCLIB has nothing for this song */
    LRCLIB_INSTRUMENTAL,   /* LRCLIB says the song has no words */
    LRCLIB_NETWORK,        /* the service couldn't be reached */
    LRCLIB_WRITE           /* the file couldn't be written */
} LrclibResult;

typedef struct {
    const char *song_path;   /* "sdmc:/Music/Album/Song.mp3": lyrics go next to it */
    const char *artist;
    const char *title;
    const char *album;       /* "" when unknown */
    uint32_t    duration_ms; /* 0 when unknown */
} LrclibSong;

/*
 * Looks the song up and saves its best lyrics next to it ("Song.ttml",
 * ".lrc" or ".txt"), replacing lyrics the app saved before and adding the
 * file to `index_file`.
 */
LrclibResult lrclib_download(const LrclibSong *song, LrclibFetch fetch, void *context, const char *index_file,
                             LyricsFound *found, char *saved_path, size_t saved_size);

/* ---- Files the app saved ------------------------------------------------------------ */

/* The lyrics file the app saved for a song, or false (lyrics the listener added are never listed).
 * `lyrics_path` may be NULL. */
bool lrclib_downloaded(const char *index_file, const char *song_path, char *lyrics_path, size_t size);
/* Deletes the lyrics the app saved for a song. */
bool lrclib_delete(const char *index_file, const char *song_path);

#endif
