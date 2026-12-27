#include "covercache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "textutil.h"

#define PIXEL_BYTES  (COVER_SIZE * COVER_SIZE * 3)
#define MAX_ENTRIES  40000              /* more than that is mostly files long gone: start again */
#define NO_PICTURE   1u                 /* the song has none inside: look in its folder */

static uint64_t hash_bytes(uint64_t h, const void *data, size_t n)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < n; i++)
        h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

/* A picture's hash, four bytes at a time (it can be megabytes, and the 3DS multiplies 64 bits slowly). */
static uint64_t hash_picture(const unsigned char *p, size_t n)
{
    uint32_t a = 2166136261u, b = 0x9E3779B9u;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32_t v;
        memcpy(&v, p + i, 4);
        a = (a ^ v) * 16777619u;
        a ^= a >> 15;
        b = (b + v) * 0x85EBCA6Bu;
        b ^= b >> 13;
    }
    for (; i < n; i++)
        a = (a ^ p[i]) * 16777619u;
    uint64_t h = ((uint64_t)a << 32 | b) ^ (uint64_t)n;
    return h > NO_PICTURE ? h : h + 2;
}

void covercache_init(CoverCache *c, const char *dir, long long (*file_time)(const char *path))
{
    memset(c, 0, sizeof *c);
    text_copy(c->dir, sizeof c->dir, dir);
    c->file_time = file_time;
}

void covercache_free(CoverCache *c)
{
    free(c->entries);
    c->entries = NULL;
    c->count = c->capacity = 0;
    c->loaded = false;
}

void covercache_clear_later(CoverCache *c)
{
    c->clear = true;
}

/* ---- The index ------------------------------------------------------------------------------ */

static CoverEntry *place_of(CoverEntry *entries, int capacity, uint64_t file)
{
    int i = (int)(file % (unsigned)capacity);
    while (entries[i].file && entries[i].file != file)
        i = i + 1 < capacity ? i + 1 : 0;
    return &entries[i];
}

static uint64_t find(const CoverCache *c, uint64_t file)
{
    return c->capacity ? place_of(c->entries, c->capacity, file)->picture : 0;
}

static bool insert(CoverCache *c, uint64_t file, uint64_t picture)
{
    if (c->count * 4 >= c->capacity * 3) {
        int capacity = c->capacity ? c->capacity * 2 : 512;
        CoverEntry *grown = calloc((size_t)capacity, sizeof *grown);
        if (!grown)
            return false;
        for (int i = 0; i < c->capacity; i++)
            if (c->entries[i].file)
                *place_of(grown, capacity, c->entries[i].file) = c->entries[i];
        free(c->entries);
        c->entries = grown;
        c->capacity = capacity;
    }
    CoverEntry *e = place_of(c->entries, c->capacity, file);
    if (!e->file)
        c->count++;
    *e = (CoverEntry){ file, picture };
    return true;
}

static void index_path(const CoverCache *c, char *out, size_t size)
{
    snprintf(out, size, "%s/index.txt", c->dir);
}

static void load_index(CoverCache *c)
{
    char path[320];
    index_path(c, path, sizeof path);
    if (c->clear) {
        c->clear = false;
        covercache_free(c);
        remove(path);
    }
    if (c->loaded)
        return;
    c->loaded = true;
    FILE *f = file_open_buffered(path, "rb", 32 * 1024);
    if (!f)
        return;
    char line[64];
    while (fgets(line, sizeof line, f)) {
        unsigned long long file = 0, picture = 0;
        if (strlen(line) == 34 && sscanf(line, "%16llx %16llx", &file, &picture) == 2 && file && picture)
            insert(c, file, picture);
    }
    fclose(f);
    if (c->count > MAX_ENTRIES) {
        covercache_free(c);
        c->loaded = true;
        remove(path);
    }
}

static void remember(CoverCache *c, uint64_t file, uint64_t picture)
{
    if (!insert(c, file, picture))
        return;
    char path[320];
    index_path(c, path, sizeof path);
    path_make_parent_folders(path);
    FILE *f = fopen(path, "ab");
    if (!f)
        return;
    fprintf(f, "%016llx %016llx\n", (unsigned long long)file, (unsigned long long)picture);
    fclose(f);
}

/* ---- The pictures ----------------------------------------------------------------------------- */

/* In sixteen folders: a folder with thousands of files is slow to look through on the SD card. */
static void picture_path(const CoverCache *c, uint64_t picture, char *out, size_t size)
{
    snprintf(out, size, "%s/%x/%016llx.rgb", c->dir, (unsigned)(picture >> 60), (unsigned long long)picture);
}

static bool read_picture(const CoverCache *c, uint64_t picture, uint8_t *rgba)
{
    char path[320];
    picture_path(c, picture, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    /* Read into the end of the buffer, then spread out to four bytes a pixel from the start. */
    uint8_t *rgb = rgba + COVER_SIZE * COVER_SIZE * 4 - PIXEL_BYTES;
    setvbuf(f, NULL, _IONBF, 0);
    bool ok = fread(rgb, 1, PIXEL_BYTES, f) == PIXEL_BYTES;
    fclose(f);
    if (!ok)
        return false;
    for (int i = 0; i < COVER_SIZE * COVER_SIZE; i++) {
        uint8_t r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
        rgba[i * 4] = r;
        rgba[i * 4 + 1] = g;
        rgba[i * 4 + 2] = b;
        rgba[i * 4 + 3] = 255;
    }
    return true;
}

static bool write_picture(const CoverCache *c, uint64_t picture, const uint8_t *rgba)
{
    uint8_t *rgb = malloc(PIXEL_BYTES);
    if (!rgb)
        return false;
    for (int i = 0; i < COVER_SIZE * COVER_SIZE; i++)
        memcpy(rgb + i * 3, rgba + i * 4, 3);
    char path[320];
    picture_path(c, picture, path, sizeof path);
    path_make_parent_folders(path);
    FILE *f = fopen(path, "wb");
    bool ok = f != NULL;
    if (f) {
        setvbuf(f, NULL, _IONBF, 0);
        ok = fwrite(rgb, 1, PIXEL_BYTES, f) == PIXEL_BYTES;
        if (fclose(f) != 0)
            ok = false;
        if (!ok)
            remove(path); /* a full SD card: no half pictures */
    }
    free(rgb);
    return ok;
}

/* ---- Loading ---------------------------------------------------------------------------------- */

/* What stands for a file as it is now: changes when it is replaced. 0 if it can't be read. */
static uint64_t file_key(const CoverCache *c, const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    long long about[2] = { (long long)st.st_size, c->file_time ? c->file_time(path) : (long long)st.st_mtime };
    uint64_t h = hash_bytes(14695981039346656037ull, path, strlen(path));
    h = hash_bytes(h, about, sizeof about);
    return h ? h : 1;
}

/* Decodes a picture (freeing it) and keeps the copy, unless another file had the same one. */
static bool take_picture(CoverCache *c, uint64_t key, unsigned char *data, size_t size, uint8_t *rgba)
{
    uint64_t picture = hash_picture(data, size);
    bool known = read_picture(c, picture, rgba);
    bool ok = known || cover_decode(data, size, rgba);
    free(data);
    if (ok && key && (known || write_picture(c, picture, rgba)))
        remember(c, key, picture);
    return ok;
}

bool covercache_load(CoverCache *c, const char *song_path, AudioFormat format, uint8_t *rgba_out)
{
    load_index(c);
    size_t size = 0;
    uint64_t song = file_key(c, song_path);
    uint64_t picture = song ? find(c, song) : 0;
    if (picture > NO_PICTURE && read_picture(c, picture, rgba_out))
        return true;
    if (picture != NO_PICTURE) {
        unsigned char *data = cover_find_embedded(song_path, format, &size);
        if (data && take_picture(c, song, data, size, rgba_out))
            return true;
        if (song) /* none, or one that can't be used */
            remember(c, song, NO_PICTURE);
    }

    char path[1300];
    if (!cover_find_in_folder(song_path, path, sizeof path))
        return false;
    uint64_t image = file_key(c, path);
    picture = image ? find(c, image) : 0;
    if (picture > NO_PICTURE && read_picture(c, picture, rgba_out))
        return true;
    unsigned char *data = cover_read_image(path, &size);
    return data && take_picture(c, image, data, size, rgba_out);
}
