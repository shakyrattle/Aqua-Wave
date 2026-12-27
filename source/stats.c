#include "stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "textutil.h"

void stats_init(Stats *s)
{
    memset(s, 0, sizeof *s);
}

void stats_free(Stats *s)
{
    for (int i = 0; i < s->count; i++)
        free(s->items[i].path);
    free(s->items);
    unsigned generation = s->generation;
    memset(s, 0, sizeof *s);
    s->generation = generation + 1;
}

/* Where `path` is, or where it would go (as -1 - index). */
static int locate(const Stats *s, const char *path)
{
    int lo = 0, hi = s->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = strcmp(s->items[mid].path, path);
        if (c == 0)
            return mid;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1 - lo;
}

const SongStat *stats_find(const Stats *s, const char *path)
{
    int i = path ? locate(s, path) : -1;
    return i >= 0 ? &s->items[i] : NULL;
}

int stats_plays(const Stats *s, const char *path)
{
    const SongStat *e = stats_find(s, path);
    return e ? e->plays : 0;
}

bool stats_is_favorite(const Stats *s, const char *path)
{
    const SongStat *e = stats_find(s, path);
    return e && e->favorite > 0;
}

/* The song's line, made when missing. */
static SongStat *entry(Stats *s, const char *path)
{
    int i = locate(s, path);
    if (i >= 0)
        return &s->items[i];
    i = -1 - i;
    if (s->count == s->capacity) {
        int capacity = s->capacity ? s->capacity * 2 : 64;
        SongStat *grown = realloc(s->items, (size_t)capacity * sizeof *grown);
        if (!grown)
            return NULL;
        s->items = grown;
        s->capacity = capacity;
    }
    char *copy = text_dup(path);
    if (!copy)
        return NULL;
    memmove(&s->items[i + 1], &s->items[i], (size_t)(s->count - i) * sizeof *s->items);
    s->count++;
    memset(&s->items[i], 0, sizeof s->items[i]);
    s->items[i].path = copy;
    return &s->items[i];
}

static void drop(Stats *s, int i)
{
    free(s->items[i].path);
    memmove(&s->items[i], &s->items[i + 1], (size_t)(s->count - i - 1) * sizeof *s->items);
    s->count--;
}

static void changed(Stats *s)
{
    s->generation++;
    s->dirty = true;
}

bool stats_count_play(Stats *s, const char *path, long long now)
{
    SongStat *e = path && path[0] ? entry(s, path) : NULL;
    if (!e)
        return false;
    e->plays++;
    e->last_played = now;
    changed(s);
    return true;
}

bool stats_add_time(Stats *s, const char *path, long long seconds, long long now)
{
    if (seconds <= 0)
        return true;
    SongStat *e = path && path[0] ? entry(s, path) : NULL;
    if (!e)
        return false;
    e->listened += seconds;
    if (s->since <= 0)
        s->since = now;
    s->dirty = true;
    return true;
}

bool stats_set_favorite(Stats *s, const char *path, bool on, long long now)
{
    if (!path || !path[0])
        return false;
    if (!on) {
        int i = locate(s, path);
        if (i < 0 || s->items[i].favorite == 0)
            return true;
        s->items[i].favorite = 0;
        if (s->items[i].plays == 0 && s->items[i].listened == 0)
            drop(s, i); /* nothing else to remember */
        changed(s);
        return true;
    }
    SongStat *e = entry(s, path);
    if (!e)
        return false;
    if (e->favorite > 0)
        return true;
    e->favorite = now > 0 ? now : 1;
    changed(s);
    return true;
}

typedef struct {
    long long key1, key2; /* larger first */
    int       order;      /* then A-Z */
    int       track;
} Ranked;

static int compare_ranked(const void *a, const void *b)
{
    const Ranked *x = a, *y = b;
    if (x->key1 != y->key1)
        return x->key1 > y->key1 ? -1 : 1;
    if (x->key2 != y->key2)
        return x->key2 > y->key2 ? -1 : 1;
    return x->order - y->order;
}

void stats_totals(const Stats *s, StatsTotals *out)
{
    memset(out, 0, sizeof *out);
    for (int i = 0; i < s->count; i++) {
        out->songs += s->items[i].plays > 0;
        out->plays += s->items[i].plays;
        out->listened += s->items[i].listened;
    }
}

static int compare_top(const void *a, const void *b)
{
    const StatsTop *x = a, *y = b;
    if (x->plays != y->plays)
        return x->plays > y->plays ? -1 : 1;
    if (x->listened != y->listened)
        return x->listened > y->listened ? -1 : 1;
    return x->group - y->group;
}

int stats_top_groups(const Stats *s, const LibraryGroup *groups, int count, const LibraryTrack *tracks, StatsTop *out,
                     int max)
{
    if (count <= 0 || max <= 0)
        return 0;
    StatsTop *list = malloc((size_t)count * sizeof *list);
    if (!list)
        return 0;
    int n = 0;
    for (int g = 0; g < count; g++) {
        StatsTop t = { g, 0, 0 };
        for (int i = 0; i < groups[g].count; i++) {
            const SongStat *e = stats_find(s, tracks[groups[g].tracks[i]].path);
            if (e) {
                t.plays += e->plays;
                t.listened += e->listened;
            }
        }
        if (t.plays > 0)
            list[n++] = t;
    }
    qsort(list, (size_t)n, sizeof *list, compare_top);
    if (n > max)
        n = max;
    memcpy(out, list, (size_t)n * sizeof *out);
    free(list);
    return n;
}

int stats_auto_list(const Stats *s, const Library *lib, AutoList which, int *out, int max)
{
    if (!lib->songs || lib->count == 0 || max <= 0)
        return 0;
    Ranked *list = malloc((size_t)lib->count * sizeof *list);
    if (!list)
        return 0;
    int n = 0;
    for (int i = 0; i < lib->count; i++) {
        int track = lib->songs[i];
        const LibraryTrack *t = &lib->tracks[track];
        Ranked r = { 0, 0, i, track };
        if (which == AUTO_RECENT) {
            r.key1 = t->added;
        } else {
            const SongStat *e = stats_find(s, t->path);
            if (!e)
                continue;
            if (which == AUTO_MOST_PLAYED) {
                if (e->plays <= 0)
                    continue;
                r.key1 = e->plays;
                r.key2 = e->last_played;
            } else {
                if (e->favorite <= 0)
                    continue;
                r.key1 = e->favorite;
            }
        }
        list[n++] = r;
    }
    qsort(list, (size_t)n, sizeof *list, compare_ranked);
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++)
        out[i] = list[i].track;
    free(list);
    return n;
}

bool stats_load(Stats *s, const char *file)
{
    stats_free(s);
    FILE *f = file_open_buffered(file, "rb", 16 * 1024);
    if (!f)
        return true; /* nothing remembered yet */
    char line[1024];
    bool ok = fgets(line, sizeof line, f) != NULL;
    bool old = ok && strncmp(line, STATS_HEADER_1, strlen(STATS_HEADER_1)) == 0;
    if (ok && !old)
        ok = strncmp(line, STATS_HEADER, strlen(STATS_HEADER)) == 0;
    long long since = ok && !old ? strtoll(line + strlen(STATS_HEADER), NULL, 10) : 0;
    const int columns = old ? 4 : 5;
    while (ok && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *fields[5];
        int found = 0;
        char *p = line;
        while (found < columns) {
            fields[found++] = p;
            if (found == columns)
                break;
            char *tab = strchr(p, '\t');
            if (!tab)
                break;
            *tab = '\0';
            p = tab + 1;
        }
        if (found < columns || !fields[columns - 1][0])
            continue;
        int plays = atoi(fields[0]);
        long long last = strtoll(fields[1], NULL, 10);
        long long favorite = strtoll(fields[2], NULL, 10);
        long long listened = old ? 0 : strtoll(fields[3], NULL, 10);
        if (plays <= 0 && favorite <= 0 && listened <= 0)
            continue;
        SongStat *e = entry(s, fields[columns - 1]);
        if (!e)
            break;
        e->plays = plays > 0 ? plays : 0;
        e->last_played = last;
        e->favorite = favorite > 0 ? favorite : 0;
        e->listened = listened > 0 ? listened : 0;
    }
    fclose(f);
    s->since = since > 0 ? since : 0;
    s->generation++;
    s->dirty = false;
    return ok;
}

bool stats_save(Stats *s, const char *file)
{
    path_make_parent_folders(file);
    FILE *f = file_open_buffered(file, "wb", 16 * 1024);
    if (!f)
        return false;
    fprintf(f, "%s %lld\n", STATS_HEADER, s->since);
    for (int i = 0; i < s->count; i++) {
        const SongStat *e = &s->items[i];
        fprintf(f, "%d\t%lld\t%lld\t%lld\t%s\n", e->plays, e->last_played, e->favorite, e->listened, e->path);
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0)
        ok = false;
    if (ok)
        s->dirty = false;
    return ok;
}
