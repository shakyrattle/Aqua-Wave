#ifndef COVERCACHE_H
#define COVERCACHE_H

/*
 * Small ready-made copies of covers on the SD card, so a song's cover appears
 * without reading and decoding its whole picture again.
 *
 * Portable: plain C, unit-tested on the host (see tests/).
 *
 * Each different picture is kept once (128 x 128, uncompressed), however many
 * songs have it, in a file named after a hash of the picture. index.txt says
 * which picture a song or a cover.jpg has: a hash of its path, size and date,
 * then the picture's hash, so a changed file is looked at again by itself.
 * Songs without any cover are not remembered (one may be added later).
 *
 * Not for several threads at once: the app only uses it on its worker thread
 * (covercache_clear_later may be called from any).
 */

#include <stdbool.h>
#include <stdint.h>

#include "cover.h"
#include "formats.h"

typedef struct {
    uint64_t file, picture; /* file 0: an unused place */
} CoverEntry;

typedef struct {
    char          dir[256];
    long long   (*file_time)(const char *path); /* a file's date; NULL: from stat */
    CoverEntry   *entries;                      /* a hash table */
    int           count, capacity;
    bool          loaded;
    volatile bool clear;
} CoverCache;

void covercache_init(CoverCache *c, const char *dir, long long (*file_time)(const char *path));
void covercache_free(CoverCache *c);

/* Like cover_load, from the copy when there is one; otherwise makes it. */
bool covercache_load(CoverCache *c, const char *song_path, AudioFormat format, uint8_t *rgba_out);

/* Forgets every song's cover at the next load (a rescan was asked for): pictures are looked at again. */
void covercache_clear_later(CoverCache *c);

#endif
