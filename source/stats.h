#ifndef STATS_H
#define STATS_H

/*
 * What the app remembers about each song: how often it was played (and when
 * last), and whether it is a favourite (and since when). Feeds the Most played
 * and Favorites lists.
 *
 * Portable: plain C, unit-tested on the host.
 *
 * Kept in a text file: a header line, then one song per line:
 * plays <tab> last played <tab> favourite since (0 = not) <tab> seconds listened <tab> path
 * (times in seconds since 1970). The header line ends with when listening
 * started being timed. Files of version 1 had no seconds, nor that time.
 */

#include <stdbool.h>

#include "library.h"

#define STATS_HEADER   "Aqua Wave songs 2"
#define STATS_HEADER_1 "Aqua Wave songs 1"

typedef struct {
    char     *path;
    int       plays;
    long long last_played;
    long long favorite;  /* when it became a favourite; 0 when it isn't one */
    long long listened;  /* seconds */
} SongStat;

typedef struct {
    SongStat *items;      /* sorted by path */
    int       count;
    int       capacity;
    unsigned  generation; /* increases on every change */
    bool      dirty;      /* changed since the last save */
    long long since;      /* when listening started being timed, 0: not yet */
} Stats;

void stats_init(Stats *s);
void stats_free(Stats *s);

/* Reads the file (a missing file is an empty list). False only for an unreadable or unknown file. */
bool stats_load(Stats *s, const char *file);
/* Writes the file; clears dirty on success. */
bool stats_save(Stats *s, const char *file);

/* The song's line, or NULL when nothing is known about it. */
const SongStat *stats_find(const Stats *s, const char *path);
int  stats_plays(const Stats *s, const char *path);
bool stats_is_favorite(const Stats *s, const char *path);

/* One more play, at time `now`. False when out of memory. */
bool stats_count_play(Stats *s, const char *path, long long now);
/* Listened to for that long. The lists stay the same, so the generation does too. False when out of memory. */
bool stats_add_time(Stats *s, const char *path, long long seconds, long long now);
/* Makes the song a favourite (since `now`) or not. False when out of memory. */
bool stats_set_favorite(Stats *s, const char *path, bool on, long long now);

/* All together, songs no longer in the library included. */
typedef struct {
    int       songs;    /* different ones, played at least once */
    int       plays;
    long long listened; /* seconds */
} StatsTotals;
void stats_totals(const Stats *s, StatsTotals *out);

/* The artists or albums played most, by their songs' plays together. Returns how many. */
typedef struct {
    int       group;    /* in the library's artists or albums */
    int       plays;
    long long listened;
} StatsTop;
int stats_top_groups(const Stats *s, const LibraryGroup *groups, int count, const LibraryTrack *tracks, StatsTop *out,
                     int max);

/*
 * The automatic playlists, as track indexes into the library (at most `max`):
 * Recently added (newest first), Most played (most plays first, then the most
 * recently played) and Favorites (newest favourite first). Return how many.
 */
#define AUTO_LIST_MAX 100
typedef enum { AUTO_RECENT, AUTO_MOST_PLAYED, AUTO_FAVORITES, AUTO_COUNT } AutoList;
int stats_auto_list(const Stats *s, const Library *lib, AutoList which, int *out, int max);

#endif
