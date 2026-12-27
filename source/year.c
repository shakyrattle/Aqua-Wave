#include "year.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "textutil.h"

void year_init(Year *y, int year)
{
    memset(y, 0, sizeof *y);
    y->year = year;
}

void year_free(Year *y)
{
    for (int i = 0; i < y->count; i++)
        free(y->items[i].path);
    free(y->items);
    memset(y, 0, sizeof *y);
}

/* Where `path` is, or where it would go (as -1 - index). */
static int locate(const Year *y, const char *path)
{
    int lo = 0, hi = y->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = strcmp(y->items[mid].path, path);
        if (c == 0)
            return mid;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1 - lo;
}

static const YearSong *find(const Year *y, const char *path)
{
    int i = locate(y, path);
    return i >= 0 ? &y->items[i] : NULL;
}

/* The song's line, made when missing. */
static YearSong *entry(Year *y, const char *path)
{
    int i = locate(y, path);
    if (i >= 0)
        return &y->items[i];
    i = -1 - i;
    if (y->count == y->capacity) {
        int capacity = y->capacity ? y->capacity * 2 : 64;
        YearSong *grown = realloc(y->items, (size_t)capacity * sizeof *grown);
        if (!grown)
            return NULL;
        y->items = grown;
        y->capacity = capacity;
    }
    char *copy = text_dup(path);
    if (!copy)
        return NULL;
    memmove(&y->items[i + 1], &y->items[i], (size_t)(y->count - i) * sizeof *y->items);
    y->count++;
    memset(&y->items[i], 0, sizeof y->items[i]);
    y->items[i].path = copy;
    return &y->items[i];
}

static void add_plays(YearSong *s, int month, int plays)
{
    int sum = s->plays[month] + plays;
    s->plays[month] = (uint16_t)(sum > UINT16_MAX ? UINT16_MAX : sum);
}

bool year_count_play(Year *y, const char *path, int month)
{
    if (!path || !path[0] || month < 0 || month >= YEAR_MONTHS)
        return false;
    YearSong *s = entry(y, path);
    if (!s)
        return false;
    add_plays(s, month, 1);
    y->dirty = true;
    return true;
}

bool year_add_time(Year *y, const char *path, int month, long long seconds)
{
    if (seconds <= 0)
        return true;
    if (!path || !path[0] || month < 0 || month >= YEAR_MONTHS)
        return false;
    YearSong *s = entry(y, path);
    if (!s)
        return false;
    s->seconds[month] += (uint32_t)seconds;
    y->dirty = true;
    return true;
}

void year_seed(Year *y, const Stats *s, long long start)
{
    if (s->since < start)
        return;
    for (int i = 0; i < s->count; i++) {
        const SongStat *e = &s->items[i];
        if ((e->plays <= 0 && e->listened <= 0) || (e->plays > 0 && e->last_played < start))
            continue;
        YearSong *song = entry(y, e->path);
        if (!song)
            return;
        add_plays(song, 0, e->plays);
        song->seconds[0] += (uint32_t)e->listened;
        y->dirty = true;
    }
}

static int song_plays(const YearSong *s)
{
    int n = 0;
    for (int m = 0; m < YEAR_MONTHS; m++)
        n += s->plays[m];
    return n;
}

static long long song_seconds(const YearSong *s)
{
    long long n = 0;
    for (int m = 0; m < YEAR_MONTHS; m++)
        n += s->seconds[m];
    return n;
}

static bool before(const RecapTop *a, const RecapTop *b)
{
    if (a->plays != b->plays)
        return a->plays > b->plays;
    return a->seconds > b->seconds;
}

/* Puts one in its place among the best `max`. */
static void place(RecapTop *top, int *count, int max, RecapTop one)
{
    if (one.plays <= 0)
        return;
    int at = *count;
    while (at > 0 && before(&one, &top[at - 1]))
        at--;
    if (at >= max)
        return;
    if (*count < max)
        (*count)++;
    memmove(&top[at + 1], &top[at], (size_t)(*count - at - 1) * sizeof *top);
    top[at] = one;
}

static void top_groups(const Year *y, const Library *lib, const LibraryGroup *groups, int count, RecapTop *top, int *found)
{
    for (int g = 0; g < count; g++) {
        RecapTop t = { g, 0, 0 };
        for (int i = 0; i < groups[g].count; i++) {
            const YearSong *s = find(y, lib->tracks[groups[g].tracks[i]].path);
            if (s) {
                t.plays += song_plays(s);
                t.seconds += song_seconds(s);
            }
        }
        place(top, found, RECAP_TOP, t);
    }
}

void year_recap(const Year *y, const Library *lib, long long start, long long end, YearRecap *out)
{
    memset(out, 0, sizeof *out);
    out->year = y->year;
    for (int i = 0; i < y->count; i++) {
        const YearSong *s = &y->items[i];
        int plays = song_plays(s);
        out->plays += plays;
        out->songs += plays > 0;
        for (int m = 0; m < YEAR_MONTHS; m++)
            out->month_seconds[m] += s->seconds[m];
    }
    for (int m = 0; m < YEAR_MONTHS; m++) {
        out->seconds += out->month_seconds[m];
        if (m > 0 && out->month_seconds[m] > (out->best_month ? out->month_seconds[out->best_month] : 0))
            out->best_month = m;
    }
    for (int i = 0; i < lib->count; i++) {
        const LibraryTrack *t = &lib->tracks[i];
        out->new_songs += t->added >= start && t->added < end;
        const YearSong *s = find(y, t->path);
        if (s)
            place(out->top_songs, &out->song_count, RECAP_TOP, (RecapTop){ i, song_plays(s), song_seconds(s) });
    }
    top_groups(y, lib, lib->artists, lib->artist_count, out->top_artists, &out->artist_count);
    top_groups(y, lib, lib->albums, lib->album_count, out->top_albums, &out->album_count);
}

static int compare_top(const void *a, const void *b)
{
    const RecapTop *x = a, *y = b;
    if (before(x, y))
        return -1;
    return before(y, x) ? 1 : x->item - y->item;
}

int year_top_tracks(const Year *y, const Library *lib, int *out, int max)
{
    RecapTop *list = malloc((size_t)(y->count > 0 ? y->count : 1) * sizeof *list);
    if (!list)
        return 0;
    int n = 0;
    for (int i = 0; i < lib->count && n < y->count; i++) {
        const YearSong *s = find(y, lib->tracks[i].path);
        if (s && song_plays(s) > 0)
            list[n++] = (RecapTop){ i, song_plays(s), song_seconds(s) };
    }
    qsort(list, (size_t)n, sizeof *list, compare_top);
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++)
        out[i] = list[i].item;
    free(list);
    return n;
}

static bool leap(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

long long year_start(int year)
{
    long long days = 0;
    for (int y = 1970; y < year; y++)
        days += leap(y) ? 366 : 365;
    return days * 86400;
}

void year_date(long long time, int *year, int *month)
{
    static const int lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    long long days = time > 0 ? time / 86400 : 0;
    int y = 1970;
    while (days >= (leap(y) ? 366 : 365))
        days -= leap(y++) ? 366 : 365;
    int m = 0;
    while (m < 11 && days >= lengths[m] + (m == 1 && leap(y)))
        days -= lengths[m] + (m == 1 && leap(y)), m++;
    *year = y;
    *month = m + 1;
}

bool year_load(Year *y, const char *file, int year)
{
    year_free(y);
    y->year = year;
    FILE *f = file_open_buffered(file, "rb", 16 * 1024);
    if (!f)
        return true; /* nothing heard yet */
    char line[1400];
    bool ok = fgets(line, sizeof line, f) && strncmp(line, YEAR_HEADER, strlen(YEAR_HEADER)) == 0 &&
              atoi(line + strlen(YEAR_HEADER)) == year;
    while (ok && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *tab = strchr(line, '\t');
        if (!tab || !tab[1])
            continue;
        *tab = '\0';
        YearSong *s = NULL;
        for (char *p = line; *p;) {
            char *end;
            long month = strtol(p, &end, 10);
            if (end == p || *end != ':')
                break;
            p = end + 1;
            long plays = strtol(p, &end, 10);
            if (end == p || *end != ':')
                break;
            p = end + 1;
            long long seconds = strtoll(p, &end, 10);
            if (end == p)
                break;
            p = end;
            while (*p == ' ')
                p++;
            if (month < 0 || month >= YEAR_MONTHS || plays < 0 || seconds < 0)
                continue;
            if (!s && !(s = entry(y, tab + 1))) {
                fclose(f);
                return false;
            }
            add_plays(s, (int)month, plays > UINT16_MAX ? UINT16_MAX : (int)plays);
            s->seconds[month] += (uint32_t)seconds;
        }
    }
    fclose(f);
    y->dirty = false;
    return ok;
}

bool year_save(Year *y, const char *file)
{
    path_make_parent_folders(file);
    FILE *f = file_open_buffered(file, "wb", 16 * 1024);
    if (!f)
        return false;
    fprintf(f, "%s %d\n", YEAR_HEADER, y->year);
    for (int i = 0; i < y->count; i++) {
        const YearSong *s = &y->items[i];
        const char *gap = "";
        for (int m = 0; m < YEAR_MONTHS; m++) {
            if (!s->plays[m] && !s->seconds[m])
                continue;
            fprintf(f, "%s%d:%u:%lu", gap, m, (unsigned)s->plays[m], (unsigned long)s->seconds[m]);
            gap = " ";
        }
        if (gap[0])
            fprintf(f, "\t%s\n", s->path);
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0)
        ok = false;
    if (ok)
        y->dirty = false;
    return ok;
}
