#ifndef ZIPSTREAM_H
#define ZIPSTREAM_H

/*
 * A ZIP archive produced on the fly, for downloading folders from the web
 * page without ever holding the archive in memory or on the SD card.
 *
 * Portable: plain C file functions, unit-tested on the host.
 *
 * Files are stored as they are (music doesn't compress), with UTF-8 names.
 * Each file's checksum is worked out while it is sent and written after it
 * (a "data descriptor"), so every file is read only once. The archive's
 * total size is known before the first byte, so a browser can show progress.
 * Archives past 4 GB use the ZIP64 extension; single files must stay under
 * 4 GB (zip_add_file refuses larger ones).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

typedef struct {
    char          *name;      /* inside the archive, '/'-separated; folders end with '/' */
    char          *path;      /* file to read, or NULL */
    unsigned char *data;      /* or bytes held in memory */
    uint64_t       size;
    uint32_t       crc;
    uint64_t       offset;    /* where its local header starts */
    uint16_t       dos_time, dos_date;
    bool           folder;
} ZipEntry;

typedef struct {
    ZipEntry *entries;
    int       count;
    int       capacity;
    bool      finished;       /* zip_total_size has laid it out; nothing more can be added */
    uint64_t  zip64_limit;    /* offsets from here on use ZIP64 (4 GB; lowered by the tests) */
    uint64_t  central_offset;
    uint64_t  central_size;
    uint64_t  total;

    /* Sending */
    int            index;     /* entry being sent */
    int            part;      /* 0 header, 1 data, 2 descriptor; then the central directory */
    unsigned char  buf[1024];
    size_t         buf_len, buf_pos;
    FILE          *file;
    uint64_t       left;
    uint64_t       sent;
    bool           short_file; /* a file was shorter than listed (padded with zeros) */
} ZipStream;

void zip_init(ZipStream *z);
void zip_free(ZipStream *z);

/* Adds a file read from disk when it is sent; its size and time come from stat. */
bool zip_add_file(ZipStream *z, const char *name, const char *path);
/* Adds bytes held in memory (copied). */
bool zip_add_data(ZipStream *z, const char *name, const void *data, size_t size, time_t when);
/* Adds an (empty) folder entry, so empty folders survive. `name` ends with '/'. */
bool zip_add_folder(ZipStream *z, const char *name, time_t when);

/* Lays the archive out: its total size in bytes. Call once everything is added. */
uint64_t zip_total_size(ZipStream *z);

/* The next bytes of the archive, up to `max`; 0 once it is complete. */
size_t zip_read(ZipStream *z, unsigned char *out, size_t max);

#endif
