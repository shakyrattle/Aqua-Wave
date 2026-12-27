#include "library.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "tags.h"
#include "textutil.h"

#define CACHE_HEADER     "3DSMP-LIBRARY 1"
#define CACHE_MAX_BYTES  (16 * 1024 * 1024)

static const char *const k_unknown_artist = "Unknown Artist";
static const char *const k_unknown_album = "Unknown Album";
static const char *const k_various_artists = "Various Artists";

/* ---- Small helpers ---------------------------------------------------------------------- */

/* Raw tag strings are packed one after another; returns the n-th. */
static const char *packed(const char *block, int n)
{
    if (!block)
        return "";
    while (n-- > 0)
        block += strlen(block) + 1;
    return block;
}

/* Packs strings into one allocation, each followed by '\0'. */
static char *pack(const char *const *parts, int count)
{
    size_t total = 0;
    for (int i = 0; i < count; i++)
        total += strlen(parts[i]) + 1;
    char *block = malloc(total);
    if (!block)
        return NULL;
    char *p = block;
    for (int i = 0; i < count; i++) {
        size_t len = strlen(parts[i]) + 1;
        memcpy(p, parts[i], len);
        p += len;
    }
    return block;
}

static void free_tracks(LibraryTrack *tracks, int count)
{
    for (int i = 0; i < count; i++) {
        free(tracks[i].path);
        free(tracks[i].tags);
        free(tracks[i].fallbacks);
    }
    free(tracks);
}

static void free_strings(char **strings, int count)
{
    for (int i = 0; i < count; i++)
        free(strings[i]);
    free(strings);
}

static void free_index(Library *lib)
{
    free_tracks(lib->tracks, lib->count);
    free_strings(lib->audio_dirs, lib->audio_dir_count);
    lib->audio_dirs = NULL;
    lib->audio_dir_count = 0;
    free_strings(lib->playlist_files, lib->playlist_file_count);
    lib->playlist_files = NULL;
    lib->playlist_file_count = 0;
    free(lib->songs);
    free(lib->by_path);
    free(lib->artists);
    free(lib->albums);
    free(lib->artist_order);
    free(lib->album_order);
    lib->tracks = NULL;
    lib->count = 0;
    lib->songs = lib->by_path = lib->artist_order = lib->album_order = NULL;
    lib->artists = lib->albums = NULL;
    lib->artist_count = lib->album_count = 0;
}

static void free_cache(Library *lib)
{
    free(lib->cache);
    free(lib->cache_text);
    lib->cache = NULL;
    lib->cache_text = NULL;
    lib->cache_count = 0;
    lib->cache_loaded = false;
}

static void stop_scan(Library *lib)
{
    if (lib->dir) {
        closedir(lib->dir);
        lib->dir = NULL;
    }
    for (int i = 0; i < lib->dir_count; i++)
        free(lib->dirs[i]);
    free(lib->dirs);
    lib->dirs = NULL;
    lib->dir_count = lib->dir_capacity = 0;
    free_tracks(lib->scan_tracks, lib->scan_count);
    lib->scan_tracks = NULL;
    lib->scan_count = lib->scan_capacity = 0;
    free_strings(lib->scan_audio_dirs, lib->scan_audio_dir_count);
    lib->scan_audio_dirs = NULL;
    lib->scan_audio_dir_count = lib->scan_audio_dir_capacity = 0;
    free_strings(lib->scan_playlists, lib->scan_playlist_count);
    lib->scan_playlists = NULL;
    lib->scan_playlist_count = lib->scan_playlist_capacity = 0;
    lib->scanning = false;
}

static void push_string(char ***list, int *count, int *capacity, const char *s)
{
    if (*count == *capacity) {
        int grown_capacity = *capacity ? *capacity * 2 : 32;
        char **grown = realloc(*list, (size_t)grown_capacity * sizeof *grown);
        if (!grown)
            return;
        *list = grown;
        *capacity = grown_capacity;
    }
    char *copy = text_dup(s);
    if (copy)
        (*list)[(*count)++] = copy;
}

/* Remembers the folder being read as one that holds audio (once per folder). */
static void note_audio_dir(Library *lib)
{
    if (lib->dir_has_audio)
        return;
    lib->dir_has_audio = true;
    push_string(&lib->scan_audio_dirs, &lib->scan_audio_dir_count, &lib->scan_audio_dir_capacity, lib->dir_path);
}

void library_init(Library *lib, const char *root, const char *cache_path)
{
    memset(lib, 0, sizeof *lib);
    text_copy(lib->root, sizeof lib->root, root);
    size_t len = strlen(lib->root);
    while (len > 1 && lib->root[len - 1] == '/' && lib->root[len - 2] != ':')
        lib->root[--len] = '\0';
    text_copy(lib->cache_path, sizeof lib->cache_path, cache_path ? cache_path : "");
    lib->state = LIBRARY_IDLE;
}

static void free_edits(Library *lib)
{
    for (int i = 0; i < lib->edit_count; i++) {
        free(lib->edits[i].path);
        free(lib->edits[i].tags);
    }
    free(lib->edits);
    lib->edits = NULL;
    lib->edit_count = 0;
}

static void free_stale(Library *lib)
{
    free_strings(lib->stale, lib->stale_count);
    lib->stale = NULL;
    lib->stale_count = 0;
}

void library_free(Library *lib)
{
    stop_scan(lib);
    free_index(lib);
    free_cache(lib);
    free_edits(lib);
    free_stale(lib);
}

void library_forget(Library *lib, const char *path)
{
    char **grown = realloc(lib->stale, (size_t)(lib->stale_count + 1) * sizeof *grown);
    if (!grown)
        return;
    lib->stale = grown;
    char *copy = text_dup(path);
    if (copy)
        lib->stale[lib->stale_count++] = copy;
}

static bool is_stale(const Library *lib, const char *path)
{
    for (int i = 0; i < lib->stale_count; i++) {
        if (strcmp(lib->stale[i], path) == 0)
            return true;
    }
    return false;
}

void library_reload_edits(Library *lib)
{
    lib->edits_loaded = false;
}

/* ---- Edits kept by the app ------------------------------------------------------------------ */

#define EDITS_HEADER "3DSMP-EDITS 1"

void library_set_edits_file(Library *lib, const char *path)
{
    text_copy(lib->edits_path, sizeof lib->edits_path, path ? path : "");
    lib->edits_loaded = false;
}

static int compare_edits(const void *a, const void *b)
{
    return strcmp(((const LibraryEdit *)a)->path, ((const LibraryEdit *)b)->path);
}

static bool add_edit(Library *lib, const char *path, const char *const parts[4], int track)
{
    for (int i = 0; i < lib->edit_count; i++) {
        if (strcmp(lib->edits[i].path, path) == 0) {
            char *tags = pack(parts, 4);
            if (!tags)
                return false;
            free(lib->edits[i].tags);
            lib->edits[i].tags = tags;
            lib->edits[i].track = track;
            return true;
        }
    }
    LibraryEdit *grown = realloc(lib->edits, (size_t)(lib->edit_count + 1) * sizeof *grown);
    if (!grown)
        return false;
    lib->edits = grown;
    LibraryEdit *e = &lib->edits[lib->edit_count];
    e->path = text_dup(path);
    e->tags = pack(parts, 4);
    e->track = track;
    if (!e->path || !e->tags) {
        free(e->path);
        free(e->tags);
        return false;
    }
    lib->edit_count++;
    qsort(lib->edits, (size_t)lib->edit_count, sizeof *lib->edits, compare_edits);
    return true;
}

static void load_edits(Library *lib)
{
    lib->edits_loaded = true;
    free_edits(lib);
    if (!lib->edits_path[0])
        return;
    FILE *f = file_open_buffered(lib->edits_path, "rb", 16 * 1024);
    if (!f)
        return;
    char line[LIBRARY_PATH_MAX * 3];
    bool header = false;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!header) {
            header = strcmp(line, EDITS_HEADER) == 0;
            if (!header)
                break; /* unknown format */
            continue;
        }
        char *fields[6];
        int found = 0;
        char *p = line;
        while (found < 6) {
            fields[found++] = p;
            char *tab = strchr(p, '\t');
            if (!tab)
                break;
            *tab = '\0';
            p = tab + 1;
        }
        if (found == 6 && fields[0][0]) {
            const char *parts[4] = { fields[1], fields[2], fields[3], fields[4] };
            add_edit(lib, fields[0], parts, atoi(fields[5]));
        }
    }
    fclose(f);
}

static void write_field(FILE *f, const char *s);

static bool save_edits(const Library *lib);

bool library_store_edit(const char *edits_file, const char *song_path, const TrackTags *tags)
{
    Library temp;
    memset(&temp, 0, sizeof temp);
    library_set_edits_file(&temp, edits_file);
    load_edits(&temp);
    const char *parts[4] = { tags->title, tags->artist, tags->album, tags->album_artist };
    bool ok = add_edit(&temp, song_path, parts, tags->track) && save_edits(&temp);
    free_edits(&temp);
    return ok;
}

static bool save_edits(const Library *lib)
{
    if (!lib->edits_path[0])
        return true;
    path_make_parent_folders(lib->edits_path);
    FILE *f = file_open_buffered(lib->edits_path, "wb", 16 * 1024);
    if (!f)
        return false;
    fputs(EDITS_HEADER "\n", f);
    for (int i = 0; i < lib->edit_count; i++) {
        write_field(f, lib->edits[i].path);
        for (int k = 0; k < 4; k++) {
            fputc('\t', f);
            write_field(f, packed(lib->edits[i].tags, k));
        }
        fprintf(f, "\t%d\n", lib->edits[i].track);
    }
    return fclose(f) == 0;
}

/* Puts kept edits over the tags just read or cached. */
static void apply_edits(Library *lib, LibraryTrack *tracks, int count)
{
    if (!lib->edits_loaded)
        load_edits(lib);
    for (int i = 0; i < count && lib->edit_count > 0; i++) {
        LibraryEdit key = { .path = tracks[i].path };
        const LibraryEdit *e = bsearch(&key, lib->edits, (size_t)lib->edit_count, sizeof key, compare_edits);
        if (!e)
            continue;
        const char *parts[4] = { packed(e->tags, 0), packed(e->tags, 1), packed(e->tags, 2), packed(e->tags, 3) };
        char *tags = pack(parts, 4);
        if (!tags)
            continue;
        free(tracks[i].tags);
        tracks[i].tags = tags;
        tracks[i].track = e->track;
        tracks[i].has_tags = true;
    }
}

/* ---- Tag cache ------------------------------------------------------------------------------ */

static int compare_cache_entries(const void *a, const void *b)
{
    return strcmp(((const LibraryCacheEntry *)a)->path, ((const LibraryCacheEntry *)b)->path);
}

static void load_cache(Library *lib)
{
    lib->cache_loaded = true;
    if (!lib->cache_path[0])
        return;
    FILE *f = file_open_buffered(lib->cache_path, "rb", 64 * 1024);
    if (!f)
        return;

    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0)
        size = ftell(f);
    if (size <= 0 || size > CACHE_MAX_BYTES || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return;
    }
    char *text = malloc((size_t)size + 1);
    if (!text) {
        fclose(f);
        return;
    }
    size_t n = fread(text, 1, (size_t)size, f);
    fclose(f);
    text[n] = '\0';

    size_t header = strlen(CACHE_HEADER);
    if (n < header || memcmp(text, CACHE_HEADER, header) != 0 || (text[header] != '\n' && text[header] != '\r')) {
        free(text); /* unknown version: ignore it, it will be rewritten */
        return;
    }

    int lines = 0;
    for (size_t i = 0; i < n; i++)
        lines += text[i] == '\n';
    LibraryCacheEntry *entries = malloc((size_t)(lines + 1) * sizeof *entries);
    if (!entries) {
        free(text);
        return;
    }

    int count = 0;
    char *line = strchr(text, '\n');
    while (line && *++line) {
        char *end = strchr(line, '\n');
        if (end) {
            *end = '\0';
            if (end > line && end[-1] == '\r')
                end[-1] = '\0';
        }
        char *fields[8];
        int found = 0;
        char *p = line;
        while (found < 8) {
            fields[found++] = p;
            char *tab = strchr(p, '\t');
            if (!tab)
                break;
            *tab = '\0';
            p = tab + 1;
        }
        if (found >= 7 && fields[0][0]) {
            LibraryCacheEntry *e = &entries[count++];
            e->path = fields[0];
            e->title = fields[1];
            e->artist = fields[2];
            e->album = fields[3];
            e->album_artist = fields[4];
            e->track = atoi(fields[5]);
            e->disc = atoi(fields[6]);
            e->added = found == 8 ? strtoll(fields[7], NULL, 10) : 0; /* older caches have no date */
        }
        line = end;
    }

    qsort(entries, (size_t)count, sizeof *entries, compare_cache_entries);
    lib->cache = entries;
    lib->cache_count = count;
    lib->cache_text = text;
}

static const LibraryCacheEntry *cache_lookup(const Library *lib, const char *path)
{
    if (!lib->cache_count)
        return NULL;
    LibraryCacheEntry key = { .path = path };
    return bsearch(&key, lib->cache, (size_t)lib->cache_count, sizeof key, compare_cache_entries);
}

/* Writes a tag value with characters that would break the line format replaced. */
static void write_field(FILE *f, const char *s)
{
    for (; *s; s++)
        fputc((*s == '\t' || *s == '\n' || *s == '\r') ? ' ' : *s, f);
}

static bool save_cache(const Library *lib)
{
    if (!lib->cache_path[0])
        return true;
    path_make_parent_folders(lib->cache_path);
    FILE *f = file_open_buffered(lib->cache_path, "wb", 32 * 1024);
    if (!f)
        return false;

    fputs(CACHE_HEADER "\n", f);
    for (int i = 0; i < lib->count; i++) {
        const LibraryTrack *t = &lib->tracks[i];
        write_field(f, t->path);
        for (int k = 0; k < 4; k++) {
            fputc('\t', f);
            write_field(f, packed(t->tags, k));
        }
        fprintf(f, "\t%d\t%d\t%lld\n", t->track, t->disc, t->added);
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0)
        ok = false;
    return ok;
}

/* ---- Scanning ------------------------------------------------------------------------------ */

static bool push_dir(Library *lib, const char *path)
{
    if (lib->dir_count == lib->dir_capacity) {
        int capacity = lib->dir_capacity ? lib->dir_capacity * 2 : 16;
        char **grown = realloc(lib->dirs, (size_t)capacity * sizeof *grown);
        if (!grown)
            return false;
        lib->dirs = grown;
        lib->dir_capacity = capacity;
    }
    char *copy = text_dup(path);
    if (!copy)
        return false;
    lib->dirs[lib->dir_count++] = copy;
    return true;
}

static long long file_time(const Library *lib, const char *path)
{
    if (lib->file_time)
        return lib->file_time(path);
    struct stat st;
    return stat(path, &st) == 0 ? (long long)st.st_mtime : 0;
}

static bool add_track(Library *lib, const char *path, AudioFormat format)
{
    if (lib->scan_count == lib->scan_capacity) {
        int capacity = lib->scan_capacity ? lib->scan_capacity * 2 : 256;
        LibraryTrack *grown = realloc(lib->scan_tracks, (size_t)capacity * sizeof *grown);
        if (!grown)
            return false;
        lib->scan_tracks = grown;
        lib->scan_capacity = capacity;
    }
    LibraryTrack *t = &lib->scan_tracks[lib->scan_count];
    memset(t, 0, sizeof *t);
    t->path = text_dup(path);
    if (!t->path)
        return false;
    t->format = format;
    lib->scan_count++;

    /* When it was added: kept from the last scan; songs new since then get the time now. Songs from before
       dates were kept, and every song on the very first scan, get their file's time instead. */
    const LibraryCacheEntry *known = cache_lookup(lib, path);
    if (known && known->added > 0) {
        t->added = known->added;
    } else {
        if (!known && lib->cache_count > 0)
            t->added = (long long)time(NULL);
        else
            t->added = file_time(lib, path);
        if (t->added <= 0)
            t->added = 1; /* unknown: oldest of all, and not looked up again */
        lib->added_missing = true;
    }

    const LibraryCacheEntry *cached = (lib->reread_tags || is_stale(lib, path)) ? NULL : cache_lookup(lib, path);
    if (cached) {
        const char *parts[4] = { cached->title, cached->artist, cached->album, cached->album_artist };
        t->tags = pack(parts, 4);
        t->track = cached->track;
        t->disc = cached->disc;
        t->has_tags = t->tags != NULL;
        lib->cache_hits++;
    }
    if (!t->has_tags)
        lib->tags_needed++;
    return true;
}

static int is_folder(const char *dir, const struct dirent *ent)
{
#ifdef DT_DIR
    if (ent->d_type == DT_DIR)
        return 1;
    if (ent->d_type == DT_REG)
        return 0;
#endif
    char full[LIBRARY_PATH_MAX];
    struct stat st;
    if (!path_join(full, sizeof full, dir, ent->d_name) || stat(full, &st) != 0)
        return -1;
    return S_ISDIR(st.st_mode) ? 1 : 0;
}

static bool is_playlist_name(const char *name)
{
    const char *ext = path_extension(name);
    return strcasecmp(ext, "m3u") == 0 || strcasecmp(ext, "m3u8") == 0;
}

void library_scan(Library *lib, bool reread_tags)
{
    stop_scan(lib);
    if (!lib->cache_loaded)
        load_cache(lib); /* for the dates songs were added, even when every file's tags are read again */
    lib->added_missing = false;
    lib->scanning = true;
    lib->walking = true;
    lib->reread_tags = reread_tags;
    lib->next_tag = 0;
    lib->tags_needed = 0;
    lib->tags_done = 0;
    lib->cache_hits = 0;
    if (!push_dir(lib, lib->root))
        lib->scanning = false;
}

static void fail_scan(Library *lib, int err)
{
    stop_scan(lib);
    free_index(lib);
    lib->error_code = err;
    lib->state = (err == ENOENT || err == ENOTDIR) ? LIBRARY_MISSING : LIBRARY_ERROR;
    lib->generation++;
}

/* Returns false when the walk is complete. */
static bool walk_step(Library *lib, int *budget)
{
    while (*budget > 0) {
        if (!lib->dir) {
            if (lib->dir_count == 0)
                return false;
            char *path = lib->dirs[--lib->dir_count];
            text_copy(lib->dir_path, sizeof lib->dir_path, path);
            free(path);
            errno = 0;
            lib->dir = opendir(lib->dir_path);
            lib->dir_has_audio = false;
            (*budget)--;
            if (!lib->dir) {
                if (strcmp(lib->dir_path, lib->root) == 0) {
                    fail_scan(lib, errno ? errno : EIO);
                    return false;
                }
                continue; /* an unreadable subfolder is skipped */
            }
        }

        struct dirent *ent = readdir(lib->dir);
        (*budget)--;
        if (!ent) {
            closedir(lib->dir);
            lib->dir = NULL;
            continue;
        }
        if (ent->d_name[0] == '.')
            continue;

        char full[LIBRARY_PATH_MAX];
        if (!path_join(full, sizeof full, lib->dir_path, ent->d_name))
            continue;
        int folder = is_folder(lib->dir_path, ent);
        if (folder == 1) {
            push_dir(lib, full);
        } else if (folder == 0) {
            AudioFormat format = format_from_filename(ent->d_name);
            if (format != AUDIO_NONE)
                note_audio_dir(lib);
            if (format_is_planned(format))
                add_track(lib, full, format);
            else if (format == AUDIO_NONE && is_playlist_name(ent->d_name))
                push_string(&lib->scan_playlists, &lib->scan_playlist_count, &lib->scan_playlist_capacity, full);
        }
    }
    return true;
}

static void read_tags_step(Library *lib, int budget)
{
    while (budget > 0 && lib->next_tag < lib->scan_count) {
        LibraryTrack *t = &lib->scan_tracks[lib->next_tag++];
        if (t->has_tags)
            continue;
        TrackTags tags;
        tags_read(t->path, t->format, &tags); /* unreadable files simply have no tags */
        const char *parts[4] = { tags.title, tags.artist, tags.album, tags.album_artist };
        t->tags = pack(parts, 4);
        t->track = tags.track;
        t->disc = tags.disc;
        t->has_tags = true;
        lib->tags_done++;
        budget--;
    }
}

/* ---- Building the lists ----------------------------------------------------------------- */

static size_t folder_length(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? (size_t)(slash - path) : 0;
}

/* Fills the display fields from the tags, falling back to the file and folder names. */
static void prepare_display(Library *lib, LibraryTrack *t)
{
    const char *tag_title = packed(t->tags, 0);
    const char *tag_album = packed(t->tags, 2);
    t->artist = packed(t->tags, 1);
    t->album_artist = packed(t->tags, 3);

    char name[LIBRARY_PATH_MAX];
    char folder[LIBRARY_PATH_MAX] = "";
    text_strip_extension(name, sizeof name, path_basename(t->path));
    size_t folder_len = folder_length(t->path);
    if (folder_len > strlen(lib->root) && folder_len < sizeof folder) {
        memcpy(folder, t->path, folder_len);
        folder[folder_len] = '\0';
    }
    const char *parts[2] = { name, path_basename(folder) };
    t->fallbacks = (!tag_title[0] || !tag_album[0]) ? pack(parts, 2) : NULL;
    t->title = tag_title[0] ? tag_title : packed(t->fallbacks, 0);
    t->album = tag_album[0] ? tag_album : packed(t->fallbacks, 1);
}

static const Library *s_sort_lib; /* qsort has no context argument */

static int compare_ints(int a, int b)
{
    return (a > b) - (a < b);
}

static int compare_song_order(const LibraryTrack *a, const LibraryTrack *b)
{
    int c = compare_ints(a->disc, b->disc);
    if (!c)
        c = compare_ints(a->track, b->track);
    if (!c)
        c = text_natural_compare(a->title, b->title);
    if (!c)
        c = strcmp(a->path, b->path);
    return c;
}

/* Unknown names (empty) sort after everything else. */
static int compare_names(const char *a, const char *b)
{
    if (!a[0] || !b[0])
        return (!a[0]) - (!b[0]);
    return text_natural_compare_ci(a, b);
}

static int sort_by_title(const void *pa, const void *pb)
{
    const LibraryTrack *a = &s_sort_lib->tracks[*(const int *)pa];
    const LibraryTrack *b = &s_sort_lib->tracks[*(const int *)pb];
    int c = text_natural_compare(a->title, b->title);
    if (!c)
        c = compare_names(a->artist, b->artist);
    if (!c)
        c = strcmp(a->path, b->path);
    return c;
}

static int sort_by_path(const void *pa, const void *pb)
{
    return strcmp(s_sort_lib->tracks[*(const int *)pa].path, s_sort_lib->tracks[*(const int *)pb].path);
}

static int sort_by_artist(const void *pa, const void *pb)
{
    const LibraryTrack *a = &s_sort_lib->tracks[*(const int *)pa];
    const LibraryTrack *b = &s_sort_lib->tracks[*(const int *)pb];
    int c = compare_names(a->artist, b->artist);
    if (!c)
        c = compare_names(a->album, b->album);
    return c ? c : compare_song_order(a, b);
}

/* Albums are told apart by album artist when tagged, otherwise by folder. */
static int compare_album_key(const LibraryTrack *a, const LibraryTrack *b)
{
    bool aa = a->album_artist[0] != 0;
    bool ba = b->album_artist[0] != 0;
    if (aa != ba)
        return aa ? -1 : 1;
    if (aa)
        return text_natural_compare_ci(a->album_artist, b->album_artist);
    size_t al = folder_length(a->path);
    size_t bl = folder_length(b->path);
    int c = strncmp(a->path, b->path, al < bl ? al : bl);
    return c ? c : compare_ints((int)al, (int)bl);
}

static int sort_by_album(const void *pa, const void *pb)
{
    const LibraryTrack *a = &s_sort_lib->tracks[*(const int *)pa];
    const LibraryTrack *b = &s_sort_lib->tracks[*(const int *)pb];
    int c = compare_names(a->album, b->album);
    if (!c)
        c = compare_album_key(a, b);
    return c ? c : compare_song_order(a, b);
}

static int *sorted_indices(Library *lib, int (*cmp)(const void *, const void *))
{
    int *order = malloc((size_t)(lib->count ? lib->count : 1) * sizeof *order);
    if (!order)
        return NULL;
    for (int i = 0; i < lib->count; i++)
        order[i] = i;
    s_sort_lib = lib;
    qsort(order, (size_t)lib->count, sizeof *order, cmp);
    return order;
}

/* Splits a sorted order into groups of consecutive tracks that belong together. */
static LibraryGroup *make_groups(Library *lib, int *order, bool albums, int *out_count)
{
    LibraryGroup *groups = malloc((size_t)(lib->count ? lib->count : 1) * sizeof *groups);
    if (!groups)
        return NULL;
    int count = 0;
    for (int i = 0; i < lib->count; i++) {
        const LibraryTrack *t = &lib->tracks[order[i]];
        LibraryGroup *g = count ? &groups[count - 1] : NULL;
        bool same = false;
        if (g) {
            const LibraryTrack *first = &lib->tracks[g->tracks[0]];
            same = albums ? compare_names(first->album, t->album) == 0 && compare_album_key(first, t) == 0
                          : compare_names(first->artist, t->artist) == 0;
        }
        if (same) {
            g->count++;
            continue;
        }
        g = &groups[count++];
        g->tracks = &order[i];
        g->count = 1;
        g->detail = NULL;
        if (albums)
            g->name = t->album[0] ? t->album : k_unknown_album;
        else
            g->name = t->artist[0] ? t->artist : k_unknown_artist;
    }

    if (albums) {
        for (int i = 0; i < count; i++) {
            LibraryGroup *g = &groups[i];
            const LibraryTrack *first = &lib->tracks[g->tracks[0]];
            if (first->album_artist[0]) {
                g->detail = first->album_artist;
                continue;
            }
            const char *artist = first->artist;
            bool mixed = false;
            for (int k = 1; k < g->count && !mixed; k++)
                mixed = compare_names(lib->tracks[g->tracks[k]].artist, artist) != 0;
            g->detail = mixed ? k_various_artists : (artist[0] ? artist : k_unknown_artist);
        }
    }
    *out_count = count;
    return groups;
}

static int compare_strings(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Sorts the songs and builds the artist and album groups from lib->tracks. */
static bool build_lists(Library *lib)
{
    free(lib->songs);
    free(lib->by_path);
    free(lib->artists);
    free(lib->albums);
    free(lib->artist_order);
    free(lib->album_order);
    lib->songs = lib->by_path = lib->artist_order = lib->album_order = NULL;
    lib->artists = lib->albums = NULL;
    lib->artist_count = lib->album_count = 0;

    lib->songs = sorted_indices(lib, sort_by_title);
    lib->by_path = sorted_indices(lib, sort_by_path);
    lib->artist_order = sorted_indices(lib, sort_by_artist);
    lib->album_order = sorted_indices(lib, sort_by_album);
    if (lib->artist_order)
        lib->artists = make_groups(lib, lib->artist_order, false, &lib->artist_count);
    if (lib->album_order)
        lib->albums = make_groups(lib, lib->album_order, true, &lib->album_count);
    return lib->songs && lib->by_path && lib->artists && lib->albums;
}

/* `saved`: these are last time's songs, from the cache, rather than those just found. */
static void finish_scan(Library *lib, bool saved)
{
    free_stale(lib);
    bool changed = lib->tags_done > 0 || lib->cache_hits != lib->cache_count || lib->reread_tags ||
                   lib->added_missing;
    if (lib->from_saved && !saved && !changed && lib->state == LIBRARY_READY && lib->count == lib->scan_count &&
        lib->scan_playlist_count == 0 && lib->audio_dir_count == lib->scan_audio_dir_count) {
        lib->from_saved = false;
        stop_scan(lib); /* the songs are the ones shown already */
        return;
    }
    lib->from_saved = saved;
    apply_edits(lib, lib->scan_tracks, lib->scan_count);

    free_index(lib);
    lib->tracks = lib->scan_tracks;
    lib->count = lib->scan_count;
    lib->scan_tracks = NULL;
    lib->scan_count = lib->scan_capacity = 0;
    lib->audio_dirs = lib->scan_audio_dirs;
    lib->audio_dir_count = lib->scan_audio_dir_count;
    lib->scan_audio_dirs = NULL;
    lib->scan_audio_dir_count = lib->scan_audio_dir_capacity = 0;
    if (lib->audio_dir_count > 1)
        qsort(lib->audio_dirs, (size_t)lib->audio_dir_count, sizeof *lib->audio_dirs, compare_strings);
    lib->playlist_files = lib->scan_playlists;
    lib->playlist_file_count = lib->scan_playlist_count;
    lib->scan_playlists = NULL;
    lib->scan_playlist_count = lib->scan_playlist_capacity = 0;
    if (lib->playlist_file_count > 1)
        qsort(lib->playlist_files, (size_t)lib->playlist_file_count, sizeof *lib->playlist_files, compare_strings);
    stop_scan(lib);

    for (int i = 0; i < lib->count; i++)
        prepare_display(lib, &lib->tracks[i]);

    if (!build_lists(lib)) {
        fail_scan(lib, ENOMEM);
        return;
    }

    if (!saved && changed && save_cache(lib))
        free_cache(lib); /* reload the new file next time */
    lib->state = LIBRARY_READY;
    lib->error_code = 0;
    lib->generation++;
}

bool library_open_saved(Library *lib)
{
    stop_scan(lib);
    if (!lib->cache_loaded)
        load_cache(lib);
    if (lib->cache_count == 0)
        return false;
    lib->reread_tags = false;
    lib->added_missing = false;
    lib->next_tag = lib->tags_needed = lib->tags_done = lib->cache_hits = 0;
    lib->dir_path[0] = '\0';
    for (int i = 0; i < lib->cache_count; i++) {
        const char *path = lib->cache[i].path;
        AudioFormat format = format_from_filename(path);
        if (!format_is_planned(format))
            continue;
        size_t len = folder_length(path);
        if (len >= sizeof lib->dir_path)
            continue;
        if (strncmp(lib->dir_path, path, len) != 0 || lib->dir_path[len] != '\0') {
            memcpy(lib->dir_path, path, len);
            lib->dir_path[len] = '\0';
            lib->dir_has_audio = false;
        }
        add_track(lib, path, format);
        note_audio_dir(lib);
    }
    if (lib->scan_count == 0) {
        stop_scan(lib);
        return false;
    }
    finish_scan(lib, true);
    return lib->state == LIBRARY_READY;
}

bool library_update(Library *lib, int entry_budget, int tag_budget)
{
    if (!lib->scanning)
        return false;
    if (lib->walking) {
        if (walk_step(lib, &entry_budget))
            return false;
        if (!lib->scanning)
            return true; /* the Music folder could not be read */
        lib->walking = false;
    }
    read_tags_step(lib, tag_budget);
    if (lib->next_tag < lib->scan_count)
        return false;
    finish_scan(lib, false);
    return true;
}

void library_track_tags(const Library *lib, int index, TrackTags *out)
{
    tags_clear(out);
    if (index < 0 || index >= lib->count)
        return;
    const LibraryTrack *t = &lib->tracks[index];
    text_copy(out->title, sizeof out->title, packed(t->tags, 0));
    text_copy(out->artist, sizeof out->artist, packed(t->tags, 1));
    text_copy(out->album, sizeof out->album, packed(t->tags, 2));
    text_copy(out->album_artist, sizeof out->album_artist, packed(t->tags, 3));
    out->track = t->track;
    out->disc = t->disc;
}

bool library_set_tags(Library *lib, int index, const TrackTags *tags, bool keep_in_app)
{
    if (index < 0 || index >= lib->count)
        return false;
    LibraryTrack *t = &lib->tracks[index];
    const char *parts[4] = { tags->title, tags->artist, tags->album, tags->album_artist };
    char *packed_tags = pack(parts, 4);
    if (!packed_tags)
        return false;
    if (keep_in_app) {
        if (!lib->edits_loaded)
            load_edits(lib);
        if (add_edit(lib, t->path, parts, tags->track))
            save_edits(lib);
    }
    free(t->tags);
    free(t->fallbacks);
    t->tags = packed_tags;
    t->fallbacks = NULL;
    t->track = tags->track;
    t->has_tags = true;
    prepare_display(lib, t);
    if (!build_lists(lib)) {
        fail_scan(lib, ENOMEM);
        return false;
    }
    if (save_cache(lib))
        free_cache(lib); /* reload the new file next time */
    lib->generation++;
    if (lib->scanning)
        library_scan(lib, lib->reread_tags); /* it had read the old details */
    return true;
}

int library_scan_found(const Library *lib)
{
    return lib->scan_count;
}

int library_scan_tags_left(const Library *lib)
{
    return lib->tags_needed - lib->tags_done;
}

/* ---- Lookups -------------------------------------------------------------------------- */

int library_find(const Library *lib, const char *path)
{
    int lo = 0;
    int hi = lib->count - 1;
    while (lo <= hi && lib->by_path) {
        int mid = (lo + hi) / 2;
        int c = strcmp(lib->tracks[lib->by_path[mid]].path, path);
        if (c == 0)
            return lib->by_path[mid];
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

bool library_folder_has_audio(const Library *lib, const char *folder)
{
    if (lib->state != LIBRARY_READY)
        return true; /* not known yet: show everything */

    /* Folders sharing this prefix sit together in the sorted list; find the first. */
    size_t len = strlen(folder);
    int lo = 0;
    int hi = lib->audio_dir_count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (strcmp(lib->audio_dirs[mid], folder) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (int i = lo; i < lib->audio_dir_count && strncmp(lib->audio_dirs[i], folder, len) == 0; i++) {
        char next = lib->audio_dirs[i][len];
        if (next == '\0' || next == '/')
            return true;
    }
    return false;
}

static int group_of(const LibraryGroup *groups, int count, int track, int *row)
{
    for (int g = 0; g < count; g++) {
        for (int i = 0; i < groups[g].count; i++) {
            if (groups[g].tracks[i] == track) {
                if (row)
                    *row = i;
                return g;
            }
        }
    }
    return -1;
}

int library_artist_of(const Library *lib, int track, int *row)
{
    return group_of(lib->artists, lib->artist_count, track, row);
}

int library_album_of(const Library *lib, int track, int *row)
{
    return group_of(lib->albums, lib->album_count, track, row);
}
