#ifndef SEARCH_H
#define SEARCH_H

/*
 * Searching the library: artists, albums and songs whose names hold every
 * word typed. Portable (host-tested).
 *
 * Text is compared folded: lower case, accents dropped (é is e, ß is ss, œ is
 * oe), punctuation as spaces and apostrophes left out ("don't" is "dont"), so
 * "beyonce" finds "Beyoncé". Each word typed must be found somewhere in the
 * name; names where the words start words rank first, then names where they
 * are inside words. A song matches on its title, or failing that on its
 * title, artist and album together (ranked after title matches).
 */

#include <stdbool.h>
#include <stddef.h>

#include "library.h"

#define SEARCH_QUERY_MAX   64    /* bytes typed */
#define SEARCH_MAX_ARTISTS 20
#define SEARCH_MAX_ALBUMS  30
#define SEARCH_MAX_SONGS   300

typedef enum {
    SEARCH_ARTIST,   /* index: into lib->artists */
    SEARCH_ALBUM,    /* index: into lib->albums */
    SEARCH_SONG      /* index: into lib->tracks */
} SearchKind;

typedef struct {
    SearchKind kind;
    int        index;
} SearchHit;

/* Artists first, then albums, then songs, each best first. */
typedef struct {
    SearchHit *hits;
    int        count;
    int        artists, albums, songs;
    bool       more;      /* some were left out past the limits */
} SearchResults;

/* `text` folded for comparing (see above); `out` always ends with '\0'. */
void search_fold(char *out, size_t size, const char *text);

/*
 * How well a folded name matches the folded query words: -1 if a word is missing, else lower is better (0: the name
 * starts with the first word and every word starts a word).
 */
int search_score(const char *folded_name, const char *folded_query);

/* Fills `r` (freed first) for `query` in `lib`. False only when out of memory. An empty query finds nothing. */
bool search_run(SearchResults *r, const Library *lib, const char *query);
void search_free(SearchResults *r);

#endif
