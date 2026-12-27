#ifndef LYRICS_H
#define LYRICS_H

/*
 * Lyrics read from a file next to the song, with the same name:
 * "Song.mp3" looks for "Song.ttml", then "Song.lrc", then "Song.txt".
 *
 * Portable: plain C, unit-tested on the host.
 *
 * - TTML (Apple Music style, as made by lyric editors): lines (<p>) and words
 *   (<span>) with their own times, background vocals (ttm:role="x-bg"),
 *   singers (ttm:agent; a second singer is shown on the right) and songwriters
 *   (<composer:meta key="songwriter">, iTunes <songwriter>).
 * - LRC: "[mm:ss.xx]line" (several times per line allowed), with optional
 *   word times "<mm:ss.xx>word" (enhanced LRC) and an [offset:] tag.
 * - TXT: plain lyrics without times.
 *
 * Words keep the text between them, so a line reads back exactly as written
 * ("o-" + "nly" stay one word when there is no space between their spans).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    LYRICS_NONE,
    LYRICS_STATIC,  /* no times: plain text */
    LYRICS_LINES,   /* each line has a time */
    LYRICS_WORDS    /* each word has a time */
} LyricsKind;

typedef struct {
    const char *text;          /* this piece of a word, as written */
    uint32_t    begin, end;    /* milliseconds */
    bool        space_before;  /* starts a new word (there was a space before it) */
} LyricWord;

typedef struct {
    uint32_t begin, end;
    int      first, count;          /* main words in Lyrics.words */
    int      bg_first, bg_count;    /* background vocals */
    bool     right;                 /* a second singer: shown on the right */
} LyricLine;

typedef struct {
    LyricsKind kind;
    LyricLine *lines;
    int        line_count;
    LyricWord *words;
    int        word_count;
    char      *pool;                /* the words' text */
    size_t     pool_len, pool_cap;
    char       songwriters[160];    /* "", or names separated by ", " */
    int        line_capacity, word_capacity;
} Lyrics;

void lyrics_init(Lyrics *l);
void lyrics_free(Lyrics *l);

/* Parses from memory. They return false if nothing usable was found. */
bool lyrics_parse_ttml(Lyrics *l, const char *text, size_t len);
bool lyrics_parse_lrc(Lyrics *l, const char *text, size_t len);
bool lyrics_parse_text(Lyrics *l, const char *text, size_t len);

/* The lyrics file next to a song, if there is one (without reading it). */
bool lyrics_file_for(const char *song_path, char *found_path, size_t found_size);

/* Finds and reads the lyrics file for a song. `found_path` (may be NULL) gets the file used. */
bool lyrics_load_for(Lyrics *l, const char *song_path, char *found_path, size_t found_size);

/* The line being sung at `ms` (the last one that has begun), or -1 before the first. */
int lyrics_line_at(const Lyrics *l, uint32_t ms);

/* "1:02.705", "0:09.951", "01:02:03.5", "62.5s", "1500ms" -> milliseconds. Returns false if unreadable. */
bool lyrics_parse_time(const char *s, uint32_t *ms);

#endif
