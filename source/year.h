#ifndef YEAR_H
#define YEAR_H

/*
 * One year of listening, month by month: how often each song was played and for
 * how long. Feeds "Your year in music".
 *
 * Portable: plain C, unit-tested on the host.
 *
 * Each year has its own text file: a header line with the year, then one song
 * per line: its months (month:plays:seconds, separated by spaces; only those it
 * was heard in) <tab> path. Month 0 is listening from before months were kept.
 */

#include <stdbool.h>
#include <stdint.h>

#include "library.h"
#include "stats.h"

#define YEAR_HEADER "Aqua Wave year 1"
#define YEAR_MONTHS 13 /* 0: earlier in the year, month unknown; 1-12 */

typedef struct {
    char    *path;
    uint16_t plays[YEAR_MONTHS];
    uint32_t seconds[YEAR_MONTHS];
} YearSong;

typedef struct {
    int       year;     /* 0: none yet */
    YearSong *items;    /* sorted by path */
    int       count, capacity;
    bool      dirty;    /* changed since the last save */
} Year;

void year_init(Year *y, int year);
void year_free(Year *y);

/* Reads a year's file (a missing one is an empty year). False for an unreadable or unknown file, or another year's. */
bool year_load(Year *y, const char *file, int year);
/* Writes it; clears dirty on success. */
bool year_save(Year *y, const char *file);

/* One more play, or more seconds listened, in `month` (1-12). False when out of memory. */
bool year_count_play(Year *y, const char *path, int month);
bool year_add_time(Year *y, const char *path, int month, long long seconds);

/*
 * The first time months are kept: what the play counts already know goes into
 * month 0, for songs last played from `year_start` on, if listening only
 * started being counted this year (its months can't be told apart any more).
 */
void year_seed(Year *y, const Stats *s, long long year_start);

/* The year in numbers. */
#define RECAP_TOP 5
typedef struct {
    int       item;     /* the song's track, or the artist's or album's place in the library */
    int       plays;
    long long seconds;
} RecapTop;

typedef struct {
    int       year;
    long long seconds;
    int       plays, songs;               /* songs: different ones, played at least once */
    long long month_seconds[YEAR_MONTHS];
    int       best_month;                 /* 1-12, 0: unknown */
    RecapTop  top_songs[RECAP_TOP], top_artists[RECAP_TOP], top_albums[RECAP_TOP];
    int       song_count, artist_count, album_count; /* how many of each */
    int       new_songs;                  /* added to the library during the year */
} YearRecap;

/* Tops only have songs still in the library; the totals have all. year_start and year_end: seconds since 1970. */
void year_recap(const Year *y, const Library *lib, long long year_start, long long year_end, YearRecap *out);

/* The year's songs, most played first, as tracks. Returns how many. */
int year_top_tracks(const Year *y, const Library *lib, int *out, int max);

/* The calendar, for a time in seconds since 1970, and when a year began. */
void      year_date(long long time, int *year, int *month);
long long year_start(int year);

#endif
