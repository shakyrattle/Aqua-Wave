#include "playlist.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#include "formats.h"
#include "textutil.h"

/* ---- One playlist ------------------------------------------------------------------ */

void playlist_init(Playlist *pl, const char *name, const char *path)
{
    memset(pl, 0, sizeof *pl);
    text_copy(pl->name, sizeof pl->name, name ? name : "");
    text_copy(pl->path, sizeof pl->path, path ? path : "");
}

void playlist_free(Playlist *pl)
{
    for (int i = 0; i < pl->count; i++)
        free(pl->items[i]);
    free(pl->items);
    pl->items = NULL;
    pl->count = pl->capacity = 0;
}

static bool push_item(Playlist *pl, const char *path)
{
    if (pl->count >= PLAYLIST_MAX_ITEMS)
        return false;
    if (pl->count == pl->capacity) {
        int capacity = pl->capacity ? pl->capacity * 2 : 16;
        char **grown = realloc(pl->items, (size_t)capacity * sizeof *grown);
        if (!grown)
            return false;
        pl->items = grown;
        pl->capacity = capacity;
    }
    char *copy = text_dup(path);
    if (!copy)
        return false;
    pl->items[pl->count++] = copy;
    return true;
}

bool playlist_add(Playlist *pl, const char *song_path)
{
    return push_item(pl, song_path);
}

bool playlist_contains(const Playlist *pl, const char *song_path)
{
    for (int i = 0; i < pl->count; i++) {
        if (strcmp(pl->items[i], song_path) == 0)
            return true;
    }
    return false;
}

void playlist_remove(Playlist *pl, int index)
{
    if (index < 0 || index >= pl->count)
        return;
    free(pl->items[index]);
    memmove(&pl->items[index], &pl->items[index + 1], (size_t)(pl->count - index - 1) * sizeof *pl->items);
    pl->count--;
}

bool playlist_move(Playlist *pl, int index, int delta)
{
    int to = index + delta;
    if (index < 0 || index >= pl->count || to < 0 || to >= pl->count || delta == 0)
        return false;
    char *item = pl->items[index];
    pl->items[index] = pl->items[to];
    pl->items[to] = item;
    return true;
}

bool playlist_move_to(Playlist *pl, int from, int to)
{
    if (from < 0 || from >= pl->count || to < 0 || to >= pl->count || from == to)
        return false;
    char *item = pl->items[from];
    if (from < to)
        memmove(&pl->items[from], &pl->items[from + 1], (size_t)(to - from) * sizeof *pl->items);
    else
        memmove(&pl->items[to + 1], &pl->items[to], (size_t)(from - to) * sizeof *pl->items);
    pl->items[to] = item;
    return true;
}

typedef struct {
    char *item;
    int   track;  /* library index, or -1 */
    int   order;  /* original position, so ties keep their order */
} SortEntry;

static const Library *s_sort_lib;
static PlaylistSort   s_sort_by;

static int compare_numbers(int a, int b)
{
    return (a > b) - (a < b);
}

static int compare_sort_entries(const void *pa, const void *pb)
{
    const SortEntry *a = pa;
    const SortEntry *b = pb;
    if ((a->track < 0) != (b->track < 0))
        return a->track < 0 ? 1 : -1;
    int c = 0;
    if (a->track >= 0) {
        const LibraryTrack *ta = &s_sort_lib->tracks[a->track];
        const LibraryTrack *tb = &s_sort_lib->tracks[b->track];
        switch (s_sort_by) {
        case PLAYLIST_SORT_TITLE:
            c = text_natural_compare_ci(ta->title, tb->title);
            break;
        case PLAYLIST_SORT_ARTIST:
            /* Unknown artists go after the known ones. */
            if (!ta->artist[0] != !tb->artist[0])
                c = ta->artist[0] ? -1 : 1;
            else
                c = text_natural_compare_ci(ta->artist, tb->artist);
            /* fall through to the album order */
            if (c == 0)
                c = text_natural_compare_ci(ta->album, tb->album);
            if (c == 0)
                c = compare_numbers(ta->disc, tb->disc);
            if (c == 0)
                c = compare_numbers(ta->track, tb->track);
            break;
        case PLAYLIST_SORT_ALBUM:
            c = text_natural_compare_ci(ta->album, tb->album);
            if (c == 0)
                c = compare_numbers(ta->disc, tb->disc);
            if (c == 0)
                c = compare_numbers(ta->track, tb->track);
            break;
        default:
            break;
        }
    }
    if (c == 0 && s_sort_by == PLAYLIST_SORT_FILE)
        c = text_natural_compare_ci(path_basename(a->item), path_basename(b->item));
    return c ? c : compare_numbers(a->order, b->order);
}

void playlist_sort(Playlist *pl, const Library *lib, PlaylistSort by)
{
    if (pl->count < 2)
        return;
    SortEntry *entries = malloc((size_t)pl->count * sizeof *entries);
    if (!entries)
        return;
    for (int i = 0; i < pl->count; i++) {
        entries[i].item = pl->items[i];
        entries[i].track = lib ? library_find(lib, pl->items[i]) : -1;
        entries[i].order = i;
    }
    s_sort_lib = lib;
    s_sort_by = by;
    qsort(entries, (size_t)pl->count, sizeof *entries, compare_sort_entries);
    for (int i = 0; i < pl->count; i++)
        pl->items[i] = entries[i].item;
    free(entries);
}

/* ---- Paths ------------------------------------------------------------------------- */

/* Length of a "sdmc:" style drive prefix (two or more letters before ':'), or 0. */
static size_t device_length(const char *path)
{
    const char *colon = strchr(path, ':');
    const char *slash = strchr(path, '/');
    if (!colon || (slash && slash < colon) || colon - path < 2)
        return 0;
    return (size_t)(colon - path + 1);
}

void playlist_normalize_path(char *path)
{
    /* Keep the root ("sdmc:/", "C:/" or "/") as it is and rebuild the rest from its parts. */
    size_t root = 0;
    const char *colon = strchr(path, ':');
    const char *first_slash = strchr(path, '/');
    if (colon && (!first_slash || colon < first_slash))
        root = (size_t)(colon - path + 1);
    bool absolute = path[root] == '/';
    if (absolute)
        root++;

    char *rest = text_dup(path + root);
    if (!rest)
        return;
    const char *parts[256];
    size_t lens[256];
    int n = 0;
    for (char *p = rest; *p;) {
        while (*p == '/')
            p++;
        char *end = p;
        while (*end && *end != '/')
            end++;
        size_t len = (size_t)(end - p);
        bool parent = len == 2 && p[0] == '.' && p[1] == '.';
        if (len == 0 || (len == 1 && p[0] == '.')) {
            /* nothing to keep */
        } else if (parent && n > 0 && !(lens[n - 1] == 2 && strncmp(parts[n - 1], "..", 2) == 0)) {
            n--;
        } else if (parent && absolute) {
            /* ".." above the root stays at the root */
        } else if (n < 256) {
            parts[n] = p;
            lens[n] = len;
            n++;
        }
        p = end;
    }

    char *out = path + root;
    for (int i = 0; i < n; i++) {
        if (i > 0)
            *out++ = '/';
        memmove(out, parts[i], lens[i]);
        out += lens[i];
    }
    *out = '\0';
    free(rest);
}

bool playlist_relative_path(char *out, size_t out_size, const char *from_dir, const char *target)
{
    /* Find the longest shared run of whole folders. */
    size_t common = 0;
    size_t i = 0;
    while (from_dir[i] && target[i] && from_dir[i] == target[i]) {
        if (from_dir[i] == '/')
            common = i + 1;
        i++;
    }
    if (from_dir[i] == '\0' && target[i] == '/')
        common = i + 1;
    if (common == 0 || device_length(from_dir) != device_length(target)
        || strncmp(from_dir, target, device_length(from_dir)) != 0)
        return text_copy(out, out_size, target); /* different drives: keep it in full */

    size_t pos = 0;
    out[0] = '\0';
    size_t from_len = strlen(from_dir);
    const char *rest = from_dir + (common < from_len ? common : from_len);
    while (*rest) {
        if (pos + 3 >= out_size)
            return false;
        memcpy(out + pos, "../", 4);
        pos += 3;
        const char *slash = strchr(rest, '/');
        if (!slash)
            break;
        rest = slash + 1;
    }
    return text_copy(out + pos, out_size - pos, target + common);
}

void playlist_file_stem(char *out, size_t out_size, const char *name)
{
    if (out_size == 0)
        return;
    size_t limit = out_size - 1 < 80 ? out_size - 1 : 80;
    size_t pos = 0;
    const unsigned char *p = (const unsigned char *)name;
    while (*p == ' ')
        p++;
    while (*p) {
        /* Copy whole characters only, so a long name is never cut inside one. */
        size_t len = *p < 0x80 ? 1 : *p >= 0xF0 ? 4 : *p >= 0xE0 ? 3 : 2;
        size_t have = 0;
        while (have < len && p[have])
            have++;
        if (have < len || pos + len > limit)
            break;
        if (len == 1) {
            unsigned char c = *p;
            out[pos++] = (char)((c < 0x20 || strchr("\\/:*?\"<>|", c)) ? '_' : c);
        } else {
            memcpy(out + pos, p, len);
            pos += len;
        }
        p += len;
    }
    while (pos > 0 && (out[pos - 1] == ' ' || out[pos - 1] == '.'))
        pos--;
    out[pos] = '\0';
    if (pos == 0)
        text_copy(out, out_size, "Playlist");
}

static bool valid_utf8(const unsigned char *s)
{
    while (*s) {
        unsigned char c = *s;
        int extra = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (extra < 0 || (extra == 1 && c < 0xC2))
            return false;
        s++;
        for (int i = 0; i < extra; i++, s++) {
            if ((*s & 0xC0) != 0x80)
                return false;
        }
    }
    return true;
}

void playlist_fix_encoding(char *out, size_t out_size, const char *in)
{
    if (out_size == 0)
        return;
    if (valid_utf8((const unsigned char *)in)) {
        text_copy(out, out_size, in);
        return;
    }
    size_t pos = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        if (*p < 0x80) {
            if (pos + 1 >= out_size)
                break;
            out[pos++] = (char)*p;
        } else {
            if (pos + 2 >= out_size)
                break;
            out[pos++] = (char)(0xC0 | (*p >> 6));
            out[pos++] = (char)(0x80 | (*p & 0x3F));
        }
    }
    out[pos] = '\0';
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static void percent_decode(char *s)
{
    char *out = s;
    for (const char *p = s; *p; p++) {
        int hi, lo;
        if (p[0] == '%' && (hi = hex_value(p[1])) >= 0 && (lo = hex_value(p[2])) >= 0) {
            *out++ = (char)(hi * 16 + lo);
            p += 2;
        } else {
            *out++ = *p;
        }
    }
    *out = '\0';
}

/* Turns one playlist line into a full path. Returns false for lines to skip. */
static bool entry_path(char *out, size_t out_size, const char *line, const char *playlist_path)
{
    char text[LIBRARY_PATH_MAX];
    playlist_fix_encoding(text, sizeof text, line);
    for (char *c = text; *c; c++) {
        if (*c == '\\')
            *c = '/';
    }

    char *p = text;
    if (strncasecmp(p, "file://", 7) == 0) {
        p += 7;
        percent_decode(p);
        if (p[0] == '/' && p[1] && p[2] == ':') /* file:///C:/... */
            p++;
    } else if (strstr(p, "://")) {
        return text_copy(out, out_size, p); /* a web address: kept, shown as missing */
    }

    char device[16] = "";
    size_t dev = device_length(playlist_path);
    if (dev > 0 && dev < sizeof device) {
        memcpy(device, playlist_path, dev);
        device[dev] = '\0';
    }

    char full[LIBRARY_PATH_MAX * 2];
    if (device_length(p) > 0 || (p[0] && p[1] == ':')) {
        snprintf(full, sizeof full, "%s", p);           /* "sdmc:/..." or "C:/..." */
    } else if (p[0] == '/') {
        snprintf(full, sizeof full, "%s%s", device, p); /* "/Music/..." on the playlist's drive */
    } else {
        char dir[LIBRARY_PATH_MAX];
        text_copy(dir, sizeof dir, playlist_path);
        path_strip_last(dir);
        snprintf(full, sizeof full, "%s/%s", dir, p);
    }
    playlist_normalize_path(full);
    return text_copy(out, out_size, full);
}

static void trim(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t'))
        s[--len] = '\0';
    size_t lead = 0;
    while (s[lead] == ' ' || s[lead] == '\t')
        lead++;
    if (lead)
        memmove(s, s + lead, len - lead + 1);
}

bool playlist_load(Playlist *pl, const char *path)
{
    FILE *f = file_open_buffered(path, "rb", 16 * 1024);
    if (!f)
        return false;

    char stem[PLAYLIST_NAME_MAX];
    text_strip_extension(stem, sizeof stem, path_basename(path));
    playlist_free(pl);
    playlist_init(pl, stem, path);

    char line[LIBRARY_PATH_MAX];
    bool first = true;
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        if (len == sizeof line - 1 && line[len - 1] != '\n') {
            /* too long to be a path: skip the rest of it */
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n')
                ;
            continue;
        }
        char *s = line;
        if (first && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
            s += 3;
        first = false;
        trim(s);
        if (s[0] == '\0')
            continue;
        if (s[0] == '#') {
            if (strncasecmp(s, "#PLAYLIST:", 10) == 0) {
                char name[PLAYLIST_NAME_MAX];
                playlist_fix_encoding(name, sizeof name, s + 10);
                trim(name);
                if (name[0])
                    text_copy(pl->name, sizeof pl->name, name);
            }
            continue;
        }
        char item[LIBRARY_PATH_MAX];
        if (entry_path(item, sizeof item, s, path) && !push_item(pl, item))
            break;
    }
    fclose(f);
    return true;
}

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
    bool   failed;
} Text;

static void text_add(Text *t, const char *a, const char *b, const char *c)
{
    const char *parts[3] = { a, b, c };
    for (int i = 0; i < 3 && parts[i]; i++) {
        size_t n = strlen(parts[i]);
        if (t->failed)
            return;
        if (t->len + n + 1 > t->cap) {
            size_t cap = t->cap ? t->cap * 2 : 1024;
            while (cap < t->len + n + 1)
                cap *= 2;
            char *grown = realloc(t->data, cap);
            if (!grown) {
                t->failed = true;
                return;
            }
            t->data = grown;
            t->cap = cap;
        }
        memcpy(t->data + t->len, parts[i], n + 1);
        t->len += n;
    }
}

char *playlist_text(const Playlist *pl, const char *relative_to, const Library *lib, size_t *out_len)
{
    Text t = { 0 };
    text_add(&t, "#EXTM3U\n#PLAYLIST:", pl->name, "\n");
    for (int i = 0; i < pl->count; i++) {
        int track = lib ? library_find(lib, pl->items[i]) : -1;
        if (track >= 0) {
            const LibraryTrack *info = &lib->tracks[track];
            text_add(&t, "#EXTINF:-1,", info->artist[0] ? info->artist : NULL, info->artist[0] ? " - " : NULL);
            text_add(&t, info->title, "\n", NULL);
        }
        char rel[LIBRARY_PATH_MAX];
        const char *written = pl->items[i];
        if (relative_to && playlist_relative_path(rel, sizeof rel, relative_to, pl->items[i]))
            written = rel;
        text_add(&t, written, "\n", NULL);
    }
    if (t.failed) {
        free(t.data);
        return NULL;
    }
    if (out_len)
        *out_len = t.len;
    return t.data;
}

/* Writes to a temporary file first, so a failed write never loses the old playlist. */
bool playlist_save(const Playlist *pl, const char *path, const char *relative_to, const Library *lib)
{
    size_t len = 0;
    char *text = playlist_text(pl, relative_to, lib, &len);
    if (!text)
        return false;
    char temp[LIBRARY_PATH_MAX + 8];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    path_make_parent_folders(path);
    FILE *f = fopen(temp, "wb");
    if (!f) {
        free(text);
        return false;
    }
    bool ok = fwrite(text, 1, len, f) == len;
    free(text);
    if (fclose(f) != 0)
        ok = false;
    if (!ok) {
        remove(temp);
        return false;
    }
    remove(path); /* the SD card can't rename over an existing file */
    if (rename(temp, path) != 0) {
        remove(temp);
        return false;
    }
    return true;
}

/* ---- Matching to the library ------------------------------------------------------- */

/* How many trailing path parts (file name, then folders) match, ignoring case. */
static int matching_tail(const char *a, const char *b)
{
    const char *ea = a + strlen(a);
    const char *eb = b + strlen(b);
    int parts = 0;
    while (ea > a && eb > b) {
        const char *sa = ea;
        const char *sb = eb;
        while (sa > a && sa[-1] != '/')
            sa--;
        while (sb > b && sb[-1] != '/')
            sb--;
        size_t la = (size_t)(ea - sa);
        size_t lb = (size_t)(eb - sb);
        if (la == 0 || la != lb || strncasecmp(sa, sb, la) != 0)
            break;
        parts++;
        ea = sa > a ? sa - 1 : a;
        eb = sb > b ? sb - 1 : b;
        if (sa == a || sb == b)
            break;
    }
    return parts;
}

static int count_parts(const char *path)
{
    int parts = 1;
    for (; *path; path++) {
        if (*path == '/')
            parts++;
    }
    return parts;
}

static int find_song(const Library *lib, const char *item)
{
    int t = library_find(lib, item);
    if (t >= 0)
        return t;
    for (int i = 0; i < lib->count; i++) {
        if (strcasecmp(lib->tracks[i].path, item) == 0)
            return i;
    }
    /* Made on another device: match the file name and as many folders above it as possible. */
    int needed = count_parts(item) >= 2 ? 2 : 1;
    int best = -1;
    int best_parts = needed - 1;
    for (int i = 0; i < lib->count; i++) {
        int parts = matching_tail(lib->tracks[i].path, item);
        if (parts > best_parts) {
            best_parts = parts;
            best = i;
        }
    }
    return best;
}

int playlist_resolve(Playlist *pl, const Library *lib)
{
    if (!lib || lib->state != LIBRARY_READY)
        return 0;
    int found = 0;
    for (int i = 0; i < pl->count; i++) {
        int t = find_song(lib, pl->items[i]);
        if (t < 0)
            continue;
        found++;
        if (strcmp(lib->tracks[t].path, pl->items[i]) != 0) {
            char *copy = text_dup(lib->tracks[t].path);
            if (copy) {
                free(pl->items[i]);
                pl->items[i] = copy;
            }
        }
    }
    return found;
}

/* ---- The set of playlists ---------------------------------------------------------- */

void playlists_init(PlaylistStore *store, const char *dir, const char *export_dir)
{
    memset(store, 0, sizeof *store);
    text_copy(store->dir, sizeof store->dir, dir);
    text_copy(store->export_dir, sizeof store->export_dir, export_dir);
}

static void clear_lists(PlaylistStore *store)
{
    for (int i = 0; i < store->count; i++)
        playlist_free(&store->lists[i]);
    store->count = 0;
    store->own_count = 0;
}

void playlists_free(PlaylistStore *store)
{
    clear_lists(store);
    free(store->lists);
    store->lists = NULL;
    store->capacity = 0;
}

static Playlist *append_list(PlaylistStore *store)
{
    if (store->count == store->capacity) {
        int capacity = store->capacity ? store->capacity * 2 : 16;
        Playlist *grown = realloc(store->lists, (size_t)capacity * sizeof *grown);
        if (!grown)
            return NULL;
        store->lists = grown;
        store->capacity = capacity;
    }
    Playlist *pl = &store->lists[store->count++];
    playlist_init(pl, "", "");
    return pl;
}

static int compare_lists(const void *pa, const void *pb)
{
    const Playlist *a = pa;
    const Playlist *b = pb;
    if (a->sd != b->sd)
        return a->sd ? 1 : -1;
    int c = text_natural_compare(a->name, b->name);
    return c ? c : strcmp(a->path, b->path);
}

static void sort_lists(PlaylistStore *store)
{
    qsort(store->lists, (size_t)store->count, sizeof *store->lists, compare_lists);
    store->own_count = 0;
    while (store->own_count < store->count && !store->lists[store->own_count].sd)
        store->own_count++;
    store->generation++;
}

static bool is_playlist_file(const char *name)
{
    const char *ext = path_extension(name);
    return strcasecmp(ext, "m3u") == 0 || strcasecmp(ext, "m3u8") == 0;
}

/* The export of an own playlist: same file name, in the export folder. */
static bool is_export_of_own(const PlaylistStore *store, const char *sd_path)
{
    char parent[LIBRARY_PATH_MAX];
    text_copy(parent, sizeof parent, sd_path);
    if (!path_strip_last(parent) || strcasecmp(parent, store->export_dir) != 0)
        return false;
    for (int i = 0; i < store->own_count; i++) {
        if (strcasecmp(path_basename(store->lists[i].path), path_basename(sd_path)) == 0)
            return true;
    }
    return false;
}

void playlists_reload(PlaylistStore *store, char *const *sd_files, int sd_count, const Library *lib)
{
    clear_lists(store);

    DIR *dir = opendir(store->dir);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.' || !is_playlist_file(ent->d_name))
                continue;
            char path[LIBRARY_PATH_MAX];
            if (!path_join(path, sizeof path, store->dir, ent->d_name))
                continue;
            Playlist *pl = append_list(store);
            if (!pl)
                break;
            if (!playlist_load(pl, path)) {
                playlist_free(pl);
                store->count--;
            }
        }
        closedir(dir);
    }
    sort_lists(store);

    for (int i = 0; i < sd_count; i++) {
        if (is_export_of_own(store, sd_files[i]))
            continue;
        Playlist *pl = append_list(store);
        if (!pl)
            break;
        if (!playlist_load(pl, sd_files[i])) {
            playlist_free(pl);
            store->count--;
            continue;
        }
        pl->sd = true;
    }
    sort_lists(store);
    for (int i = 0; i < store->count; i++)
        playlist_resolve(&store->lists[i], lib);
    store->generation++;
}

int playlists_find(const PlaylistStore *store, const char *path)
{
    for (int i = 0; i < store->count; i++) {
        if (strcmp(store->lists[i].path, path) == 0)
            return i;
    }
    return -1;
}

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/*
 * Picks a name not used by another of "My playlists" and a file name that is
 * free, adding " (2)", " (3)"... when needed. `except` is a playlist to ignore
 * (the one being renamed).
 */
static void unique_name(const PlaylistStore *store, const char *wanted, int except,
                        char *name, size_t name_size, char *path, size_t path_size)
{
    char base[PLAYLIST_NAME_MAX];
    text_copy(base, sizeof base, wanted);
    trim(base);
    if (!base[0])
        text_copy(base, sizeof base, "Playlist");

    for (int n = 1; n < 1000; n++) {
        if (n == 1)
            text_copy(name, name_size, base);
        else
            snprintf(name, name_size, "%.*s (%d)", (int)(name_size - 8), base, n);

        char stem[PLAYLIST_NAME_MAX];
        playlist_file_stem(stem, sizeof stem, name);
        char file[PLAYLIST_NAME_MAX + 8];
        snprintf(file, sizeof file, "%s.m3u8", stem);
        if (!path_join(path, path_size, store->dir, file))
            continue;

        bool taken = false;
        for (int i = 0; i < store->own_count && !taken; i++) {
            if (i == except)
                continue;
            taken = strcasecmp(store->lists[i].name, name) == 0
                 || strcasecmp(store->lists[i].path, path) == 0;
        }
        if (!taken && except >= 0 && strcasecmp(store->lists[except].path, path) == 0) {
            /* Same file name apart from letter case: keep the file (the SD card ignores case). */
            text_copy(path, path_size, store->lists[except].path);
            return;
        }
        if (!taken && !file_exists(path))
            return;
    }
}

static int add_own(PlaylistStore *store, const char *wanted, const Playlist *items, const Library *lib)
{
    char name[PLAYLIST_NAME_MAX];
    char path[LIBRARY_PATH_MAX];
    unique_name(store, wanted, -1, name, sizeof name, path, sizeof path);

    Playlist pl;
    playlist_init(&pl, name, path);
    for (int i = 0; items && i < items->count; i++)
        push_item(&pl, items->items[i]);
    if (!playlist_save(&pl, path, NULL, lib)) {
        playlist_free(&pl);
        return -1;
    }
    Playlist *slot = append_list(store);
    if (!slot) {
        playlist_free(&pl);
        return -1;
    }
    *slot = pl;
    sort_lists(store);
    return playlists_find(store, path);
}

int playlists_create(PlaylistStore *store, const char *name, const Library *lib)
{
    return add_own(store, name, NULL, lib);
}

int playlists_copy(PlaylistStore *store, int index, const Library *lib)
{
    if (index < 0 || index >= store->count)
        return -1;
    /* add_own may move the array, so work from a copy of the source's items. */
    Playlist source;
    playlist_init(&source, store->lists[index].name, "");
    for (int i = 0; i < store->lists[index].count; i++)
        push_item(&source, store->lists[index].items[i]);
    int result = add_own(store, source.name, &source, lib);
    playlist_free(&source);
    return result;
}

int playlists_rename(PlaylistStore *store, int index, const char *wanted, const Library *lib)
{
    if (index < 0 || index >= store->own_count)
        return -1;
    Playlist *pl = &store->lists[index];
    char name[PLAYLIST_NAME_MAX];
    char path[LIBRARY_PATH_MAX];
    unique_name(store, wanted, index, name, sizeof name, path, sizeof path);

    char old_name[PLAYLIST_NAME_MAX];
    text_copy(old_name, sizeof old_name, pl->name);
    text_copy(pl->name, sizeof pl->name, name);
    if (!playlist_save(pl, path, NULL, lib)) {
        text_copy(pl->name, sizeof pl->name, old_name);
        return -1;
    }
    if (strcmp(path, pl->path) != 0) {
        remove(pl->path);
        text_copy(pl->path, sizeof pl->path, path);
    }
    sort_lists(store);
    return playlists_find(store, path);
}

bool playlists_delete(PlaylistStore *store, int index)
{
    if (index < 0 || index >= store->own_count)
        return false;
    Playlist *pl = &store->lists[index];
    if (remove(pl->path) != 0 && errno != ENOENT)
        return false;
    playlist_free(pl);
    memmove(&store->lists[index], &store->lists[index + 1],
            (size_t)(store->count - index - 1) * sizeof *store->lists);
    store->count--;
    store->own_count--;
    store->generation++;
    return true;
}

bool playlists_save(PlaylistStore *store, int index, const Library *lib)
{
    if (index < 0 || index >= store->own_count)
        return false;
    store->generation++;
    return playlist_save(&store->lists[index], store->lists[index].path, NULL, lib);
}

bool playlists_export(PlaylistStore *store, int index, const Library *lib, char *out_path, size_t out_size)
{
    if (index < 0 || index >= store->own_count)
        return false;
    const Playlist *pl = &store->lists[index];
    char path[LIBRARY_PATH_MAX];
    if (!path_join(path, sizeof path, store->export_dir, path_basename(pl->path)))
        return false;
    if (out_path)
        text_copy(out_path, out_size, path);
    return playlist_save(pl, path, store->export_dir, lib);
}
