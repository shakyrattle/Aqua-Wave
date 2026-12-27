#ifndef MP4_H
#define MP4_H

/*
 * MP4 files (.m4a): finds the sound track and its packets, and the song's
 * details (iTunes-style "ilst" items).
 *
 * Portable: plain C file reading, unit-tested on the host (see tests/). It
 * doesn't decode: the packets go to an AAC decoder.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define MP4_CONFIG_MAX 64

typedef struct {
    unsigned char *data; /* a table's entries, as in the file (big-endian) */
    uint32_t       count;
} Mp4Table;

typedef struct {
    FILE         *file;
    bool          aac;                      /* the sound is AAC (otherwise nothing below is filled in but codec) */
    char          codec[5];                 /* "mp4a", "alac"... */
    unsigned char config[MP4_CONFIG_MAX];   /* AAC's AudioSpecificConfig */
    int           config_size;
    unsigned      channels, sample_rate;    /* as the file says; the decoder knows better */
    uint32_t      timescale;                /* units per second of the times below */
    uint32_t      packets;
    uint32_t      largest;                  /* bytes in the largest packet */
    uint64_t      skip;                     /* encoder delay: the song starts here */
    uint64_t      length;                   /* and is this long; 0: to the end */
    uint64_t      total;                    /* all packets together */

    Mp4Table      times, chunks, sizes, offsets; /* stts, stsc, stsz, stco or co64 */
    uint32_t      fixed_size;               /* every packet's size, or 0 */
    bool          wide_offsets;
    /* Where the last packet read was, so reading on is quick. */
    uint32_t      at, at_chunk, at_left, at_run;
    long          at_offset;
} Mp4;

typedef enum { MP4_OK, MP4_DAMAGED, MP4_NO_MEMORY } Mp4Result;

Mp4Result mp4_open(Mp4 *m, FILE *f);
void      mp4_close(Mp4 *m); /* the file stays open */

/* Reads packet `index` into `out`; its size, or 0 at the end or on an error. */
size_t mp4_read_packet(Mp4 *m, uint32_t index, unsigned char *out, size_t max);

/* The packet playing at `time` (in timescale units), and when it starts. */
uint32_t mp4_packet_at(const Mp4 *m, uint64_t time, uint64_t *start);

/* One of the song's details. */
typedef struct {
    char     type[5];     /* "\251nam", "trkn", "covr"..., or "----" for a named one */
    char     name[64];    /* the name of a "----" one, such as "replaygain_track_gain" */
    long     offset;      /* its value in the file */
    uint32_t size;
    uint32_t kind;        /* 1: UTF-8, 13: JPEG, 14: PNG, 0: binary */
} Mp4Item;

/* Finds the list of details; then mp4_next_item goes through it (start with *pos = *start). */
bool mp4_find_items(FILE *f, long *start, long *end);
bool mp4_next_item(FILE *f, long *pos, long end, Mp4Item *item);

#endif
