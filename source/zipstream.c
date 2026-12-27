#include "zipstream.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "textutil.h"

#define MAX_NAME        900
#define LOCAL_HEADER    30u
#define DESCRIPTOR      16u
#define CENTRAL_HEADER  46u
#define ZIP64_EXTRA     12u   /* id, size and a 64-bit offset */
#define END_RECORD      22u
#define ZIP64_END       56u
#define ZIP64_LOCATOR   20u
#define FLAG_DESCRIPTOR 0x0008u
#define FLAG_UTF8       0x0800u

/* ---- CRC-32 (the ZIP polynomial) ------------------------------------------------------ */

static uint32_t s_crc_table[256];

static void crc_init(void)
{
    if (s_crc_table[1])
        return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        s_crc_table[i] = c;
    }
}

static uint32_t crc_update(uint32_t crc, const unsigned char *p, size_t n)
{
    crc = ~crc;
    while (n--)
        crc = s_crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

/* ---- Building the list ------------------------------------------------------------------ */

void zip_init(ZipStream *z)
{
    memset(z, 0, sizeof *z);
    z->zip64_limit = 0xFFFFFFFFull;
    crc_init();
}

void zip_free(ZipStream *z)
{
    for (int i = 0; i < z->count; i++) {
        free(z->entries[i].name);
        free(z->entries[i].path);
        free(z->entries[i].data);
    }
    free(z->entries);
    if (z->file)
        fclose(z->file);
    memset(z, 0, sizeof *z);
}

static void dos_time(time_t when, uint16_t *time_out, uint16_t *date_out)
{
    struct tm *tm = gmtime(&when);
    if (!tm || tm->tm_year < 80) {
        *time_out = 0;
        *date_out = (uint16_t)((1 << 5) | 1); /* 1980-01-01 */
        return;
    }
    *time_out = (uint16_t)((tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec / 2));
    *date_out = (uint16_t)(((tm->tm_year - 80) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday);
}

static ZipEntry *add_entry(ZipStream *z, const char *name, time_t when)
{
    if (z->finished || !name[0] || strlen(name) > MAX_NAME)
        return NULL;
    if (z->count == z->capacity) {
        int capacity = z->capacity ? z->capacity * 2 : 64;
        ZipEntry *grown = realloc(z->entries, (size_t)capacity * sizeof *grown);
        if (!grown)
            return NULL;
        z->entries = grown;
        z->capacity = capacity;
    }
    ZipEntry *e = &z->entries[z->count];
    memset(e, 0, sizeof *e);
    e->name = text_dup(name);
    if (!e->name)
        return NULL;
    dos_time(when, &e->dos_time, &e->dos_date);
    z->count++;
    return e;
}

bool zip_add_file(ZipStream *z, const char *name, const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || S_ISDIR(st.st_mode) || (uint64_t)st.st_size >= 0xFFFFFFFFull)
        return false;
    ZipEntry *e = add_entry(z, name, st.st_mtime);
    if (!e)
        return false;
    e->path = text_dup(path);
    e->size = (uint64_t)st.st_size;
    if (!e->path) {
        free(e->name);
        z->count--;
        return false;
    }
    return true;
}

bool zip_add_data(ZipStream *z, const char *name, const void *data, size_t size, time_t when)
{
    ZipEntry *e = add_entry(z, name, when);
    if (!e)
        return false;
    e->data = malloc(size ? size : 1);
    if (!e->data) {
        free(e->name);
        z->count--;
        return false;
    }
    memcpy(e->data, data, size);
    e->size = size;
    e->crc = crc_update(0, e->data, size);
    return true;
}

bool zip_add_folder(ZipStream *z, const char *name, time_t when)
{
    size_t len = strlen(name);
    if (len == 0 || name[len - 1] != '/')
        return false;
    ZipEntry *e = add_entry(z, name, when);
    if (e)
        e->folder = true;
    return e != NULL;
}

/* ---- Layout -------------------------------------------------------------------------------- */

static uint64_t s_limit = 0xFFFFFFFFull; /* the stream being laid out or sent (one at a time) */

static bool needs_zip64_offset(const ZipEntry *e)
{
    return e->offset >= s_limit;
}

static bool needs_zip64_end(const ZipStream *z)
{
    return z->central_offset >= z->zip64_limit || z->central_size >= z->zip64_limit || z->count >= 0xFFFF;
}

uint64_t zip_total_size(ZipStream *z)
{
    s_limit = z->zip64_limit;
    if (z->finished)
        return z->total;
    uint64_t at = 0;
    for (int i = 0; i < z->count; i++) {
        ZipEntry *e = &z->entries[i];
        e->offset = at;
        at += LOCAL_HEADER + strlen(e->name);
        if (!e->folder)
            at += e->size + DESCRIPTOR;
    }
    z->central_offset = at;
    uint64_t central = 0;
    for (int i = 0; i < z->count; i++)
        central += CENTRAL_HEADER + strlen(z->entries[i].name) + (needs_zip64_offset(&z->entries[i]) ? ZIP64_EXTRA : 0);
    z->central_size = central;
    z->total = at + central + END_RECORD + (needs_zip64_end(z) ? ZIP64_END + ZIP64_LOCATOR : 0);
    z->finished = true;
    return z->total;
}

/* ---- Writing records ---------------------------------------------------------------------- */

typedef struct {
    unsigned char *p;
} Out;

static void put16(Out *o, uint32_t v)
{
    o->p[0] = (unsigned char)v;
    o->p[1] = (unsigned char)(v >> 8);
    o->p += 2;
}

static void put32(Out *o, uint32_t v)
{
    put16(o, v & 0xFFFF);
    put16(o, v >> 16);
}

static void put64(Out *o, uint64_t v)
{
    put32(o, (uint32_t)v);
    put32(o, (uint32_t)(v >> 32));
}

static void put_bytes(Out *o, const void *data, size_t n)
{
    memcpy(o->p, data, n);
    o->p += n;
}

static uint16_t entry_flags(const ZipEntry *e)
{
    return (uint16_t)(FLAG_UTF8 | (e->folder ? 0 : FLAG_DESCRIPTOR));
}

static size_t local_header(const ZipEntry *e, unsigned char *buf)
{
    Out o = { buf };
    size_t name_len = strlen(e->name);
    put32(&o, 0x04034b50);
    put16(&o, 20);              /* version needed */
    put16(&o, entry_flags(e));
    put16(&o, 0);               /* stored */
    put16(&o, e->dos_time);
    put16(&o, e->dos_date);
    put32(&o, 0);               /* CRC and sizes follow the data */
    put32(&o, 0);
    put32(&o, 0);
    put16(&o, (uint32_t)name_len);
    put16(&o, 0);
    put_bytes(&o, e->name, name_len);
    return (size_t)(o.p - buf);
}

static size_t descriptor(const ZipEntry *e, unsigned char *buf)
{
    Out o = { buf };
    put32(&o, 0x08074b50);
    put32(&o, e->crc);
    put32(&o, (uint32_t)e->size);
    put32(&o, (uint32_t)e->size);
    return (size_t)(o.p - buf);
}

static size_t central_header(const ZipEntry *e, unsigned char *buf)
{
    Out o = { buf };
    size_t name_len = strlen(e->name);
    bool zip64 = needs_zip64_offset(e);
    put32(&o, 0x02014b50);
    put16(&o, (3u << 8) | 45u);           /* made by: Unix, ZIP 4.5 */
    put16(&o, zip64 ? 45 : 20);
    put16(&o, entry_flags(e));
    put16(&o, 0);
    put16(&o, e->dos_time);
    put16(&o, e->dos_date);
    put32(&o, e->crc);
    put32(&o, (uint32_t)e->size);
    put32(&o, (uint32_t)e->size);
    put16(&o, (uint32_t)name_len);
    put16(&o, zip64 ? ZIP64_EXTRA : 0);
    put16(&o, 0);                         /* comment */
    put16(&o, 0);                         /* disk */
    put16(&o, 0);                         /* internal attributes */
    put32(&o, e->folder ? (0040755u << 16) | 0x10 : (0100644u << 16));
    put32(&o, zip64 ? 0xFFFFFFFFu : (uint32_t)e->offset);
    put_bytes(&o, e->name, name_len);
    if (zip64) {
        put16(&o, 0x0001);
        put16(&o, 8);
        put64(&o, e->offset);
    }
    return (size_t)(o.p - buf);
}

static size_t end_records(const ZipStream *z, unsigned char *buf)
{
    Out o = { buf };
    bool zip64 = needs_zip64_end(z);
    if (zip64) {
        uint64_t record_at = z->central_offset + z->central_size;
        put32(&o, 0x06064b50);
        put64(&o, ZIP64_END - 12);
        put16(&o, (3u << 8) | 45u);
        put16(&o, 45);
        put32(&o, 0);
        put32(&o, 0);
        put64(&o, (uint64_t)z->count);
        put64(&o, (uint64_t)z->count);
        put64(&o, z->central_size);
        put64(&o, z->central_offset);
        put32(&o, 0x07064b50);
        put32(&o, 0);
        put64(&o, record_at);
        put32(&o, 1);
    }
    put32(&o, 0x06054b50);
    put16(&o, 0);
    put16(&o, 0);
    put16(&o, zip64 ? 0xFFFF : (uint32_t)z->count);
    put16(&o, zip64 ? 0xFFFF : (uint32_t)z->count);
    put32(&o, zip64 ? 0xFFFFFFFFu : (uint32_t)z->central_size);
    put32(&o, zip64 ? 0xFFFFFFFFu : (uint32_t)z->central_offset);
    put16(&o, 0);
    return (size_t)(o.p - buf);
}

/* ---- Sending ----------------------------------------------------------------------------- */

enum { PART_HEADER, PART_DATA, PART_DESCRIPTOR, PART_CENTRAL, PART_END, PART_DONE };

/* Fills buf with the next record; false when the next part is file data or the end. */
static void next_part(ZipStream *z)
{
    z->buf_len = z->buf_pos = 0;
    for (;;) {
        if (z->part == PART_HEADER) {
            if (z->index >= z->count) {
                z->part = PART_CENTRAL;
                z->index = 0;
                continue;
            }
            ZipEntry *e = &z->entries[z->index];
            z->buf_len = local_header(e, z->buf);
            z->part = e->folder ? PART_HEADER : PART_DATA;
            if (e->folder)
                z->index++;
            else {
                z->left = e->size;
                if (!e->data) {
                    z->file = file_open_buffered(e->path, "rb", 128 * 1024);
                    e->crc = 0;
                }
            }
            return;
        }
        if (z->part == PART_DESCRIPTOR) {
            ZipEntry *e = &z->entries[z->index];
            z->buf_len = descriptor(e, z->buf);
            z->index++;
            z->part = PART_HEADER;
            return;
        }
        if (z->part == PART_CENTRAL) {
            if (z->index >= z->count) {
                z->part = PART_END;
                continue;
            }
            z->buf_len = central_header(&z->entries[z->index++], z->buf);
            return;
        }
        if (z->part == PART_END) {
            z->buf_len = end_records(z, z->buf);
            z->part = PART_DONE;
            return;
        }
        return; /* PART_DATA or PART_DONE: nothing to buffer */
    }
}

size_t zip_read(ZipStream *z, unsigned char *out, size_t max)
{
    zip_total_size(z);
    size_t done = 0;
    while (done < max) {
        if (z->buf_pos < z->buf_len) {
            size_t n = z->buf_len - z->buf_pos;
            if (n > max - done)
                n = max - done;
            memcpy(out + done, z->buf + z->buf_pos, n);
            z->buf_pos += n;
            done += n;
            continue;
        }
        if (z->part == PART_DATA) {
            ZipEntry *e = &z->entries[z->index];
            if (z->left == 0) {
                if (z->file) {
                    fclose(z->file);
                    z->file = NULL;
                }
                z->part = PART_DESCRIPTOR;
                next_part(z);
                continue;
            }
            size_t want = z->left < (uint64_t)(max - done) ? (size_t)z->left : max - done;
            size_t got = 0;
            if (e->data) {
                memcpy(out + done, e->data + (e->size - z->left), want);
                got = want;
            } else {
                got = z->file ? fread(out + done, 1, want, z->file) : 0;
                if (got < want) {
                    /* The file shrank since it was listed: keep the promised size. */
                    memset(out + done + got, 0, want - got);
                    z->short_file = true;
                    got = want;
                }
                e->crc = crc_update(e->crc, out + done, got);
            }
            z->left -= got;
            done += got;
            continue;
        }
        if (z->part == PART_DONE)
            break;
        next_part(z);
    }
    z->sent += done;
    return done;
}
