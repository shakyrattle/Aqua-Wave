#ifndef SESSION_H
#define SESSION_H

/*
 * The listening session kept between launches: the last song, where it was
 * playing from (all songs, an artist, an album, a playlist or a folder) and
 * the position in it.
 *
 * Portable: plain C, unit-tested on the host. Stored as a small text file of
 * "name=value" lines on the SD card.
 */

#include <stdbool.h>
#include <stdint.h>

#define SESSION_TEXT_MAX 768

typedef struct {
    int      context;                  /* a PlayContext value */
    char     key[SESSION_TEXT_MAX];    /* artist, album, playlist file or folder */
    char     title[256];               /* the context's display title */
    char     path[SESSION_TEXT_MAX];   /* the song */
    uint32_t position_ms;
} Session;

void session_clear(Session *s);

/* Returns false if the file is missing or doesn't describe a song. */
bool session_load(Session *s, const char *file);
bool session_save(const Session *s, const char *file);

#endif
