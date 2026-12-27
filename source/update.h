#ifndef UPDATE_H
#define UPDATE_H

/*
 * Updating the app: what a new version is described by, and checking what is
 * downloaded. Portable, unit-tested on the host; asking GitHub over HTTPS
 * (net.c) and installing are done by updater.c.
 *
 * New versions are the releases of the app's GitHub repository. Each has the
 * files aqua-wave.3dsx and aqua-wave.cia, and update.txt describing them
 * (tools/make_release.py): a header line, then "name = value" lines (version,
 * build, and for each file its size in bytes and CRC-32 in hex).
 *
 * For development, a build can also come straight from a computer on the same
 * network (tools/update_server.py, started with "make update"). The question goes out as a UDP broadcast to UPDATE_PORT. The answer is text:
 * a header line, then "name = value" lines (computer, build, port, and for
 * each file its size in bytes and CRC-32 in hex). The file itself comes from
 * that computer over HTTP, and is checked against both.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UPDATE_PORT     27841
#define UPDATE_QUESTION "AQUA WAVE UPDATE?"
#define UPDATE_HEADER   "AQUA WAVE UPDATE 1"
#define UPDATE_MAX_SIZE (64u * 1024u * 1024u)
#define UPDATE_RELEASES "https://github.com/shakyrattle/Aqua-Wave/releases"
#define UPDATE_LATEST   UPDATE_RELEASES "/latest/download/update.txt" /* always the newest release's */

typedef enum { UPDATE_3DSX, UPDATE_CIA, UPDATE_KINDS } UpdateKind;

typedef struct {
    uint32_t address;            /* of the computer (network byte order) */
    int      port;
    bool     release;            /* from GitHub rather than a computer */
    char     version[16];        /* "1.2.0" ("" from a computer) */
    char     computer[48];
    char     build[32];          /* when it was built: the same text as app_build_id */
    uint32_t size[UPDATE_KINDS]; /* 0: it doesn't have that one */
    uint32_t crc[UPDATE_KINDS];
} UpdateOffer;

/* Reads a computer's answer. False when it isn't one. */
bool update_parse(const char *text, UpdateOffer *out);

/* Reads a release's update.txt. False when it isn't one. */
bool update_parse_release(const char *text, UpdateOffer *out);

/* Below 0, 0 or above 0, as version a ("1.2.0") is older than, the same as or newer than b. */
int update_compare(const char *a, const char *b);

/* Where a release's file is. Named by its version, so a release made meanwhile can't mix the two up. */
bool update_release_url(const UpdateOffer *offer, UpdateKind kind, char *out, size_t size);

/*
 * Looks for a computer with a build for up to `timeout_ms`. `broadcast` is the
 * network's own broadcast address (0: only the general one). Stops when *stop
 * becomes true.
 */
bool update_find(UpdateOffer *out, uint32_t broadcast, int timeout_ms, const volatile bool *stop);

typedef enum { UPDATE_OK, UPDATE_ERR_CONNECT, UPDATE_ERR_LOST, UPDATE_ERR_DAMAGED, UPDATE_ERR_WRITE, UPDATE_STOPPED } UpdateResult;

/* Follows a file as it arrives: hands it on piece by piece, and checks its size and CRC-32. */
typedef struct {
    uint32_t           size, crc, sum;
    volatile uint32_t *done;
    bool             (*write)(const void *data, size_t size, void *context);
    void              *context;
    UpdateResult       result;
} UpdateSink;

void update_sink_start(UpdateSink *sink, const UpdateOffer *offer, UpdateKind kind,
                       bool (*write)(const void *data, size_t size, void *context), void *context, volatile uint32_t *done);
/* False when something is wrong (sink->result says what). A damaged file's last piece is never handed on. */
bool update_sink_take(UpdateSink *sink, const void *data, size_t size);

/* Downloads the file from a computer, handing it to `write` piece by piece (false stops it). *done follows along. */
UpdateResult update_download(const UpdateOffer *offer, UpdateKind kind,
                             bool (*write)(const void *data, size_t size, void *context), void *context,
                             volatile uint32_t *done, const volatile bool *stop);

uint32_t update_crc(uint32_t crc, const void *data, size_t size); /* CRC-32, starting from 0 */

#endif
