#include "mp4.h"

#include <stdlib.h>
#include <string.h>

#define TABLE_MAX (16u * 1024u * 1024u) /* bytes: hours of music */

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint64_t be64(const unsigned char *p)
{
    return (uint64_t)be32(p) << 32 | be32(p + 4);
}

/* ---- Boxes --------------------------------------------------------------------------------- */

typedef struct {
    char type[5];
    long start, end; /* of what is inside */
} Box;

/* Reads the box at *pos and moves *pos past it. */
static bool next_box(FILE *f, long *pos, long end, Box *box)
{
    unsigned char h[16];
    if (*pos < 0 || *pos > end - 8 || fseek(f, *pos, SEEK_SET) != 0 || fread(h, 1, 8, f) != 8)
        return false;
    uint64_t size = be32(h);
    long header = 8;
    if (size == 1) {
        if (fread(h + 8, 1, 8, f) != 8)
            return false;
        size = be64(h + 8);
        header = 16;
    } else if (size == 0) {
        size = (uint64_t)(end - *pos);
    }
    if (size < (uint64_t)header || size > (uint64_t)(end - *pos))
        return false;
    memcpy(box->type, h + 4, 4);
    box->type[4] = '\0';
    box->start = *pos + header;
    box->end = *pos + (long)size;
    *pos = box->end;
    return true;
}

static bool find_box(FILE *f, long start, long end, const char *type, Box *box)
{
    long pos = start;
    while (next_box(f, &pos, end, box))
        if (memcmp(box->type, type, 4) == 0)
            return true;
    return false;
}

/* Goes down a path such as "mdia/minf/stbl". */
static bool find_path(FILE *f, long start, long end, const char *path, Box *box)
{
    for (;;) {
        if (!find_box(f, start, end, path, box))
            return false;
        if (path[4] != '/')
            return true;
        path += 5;
        start = box->start;
        end = box->end;
    }
}

static long file_size(FILE *f)
{
    return fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
}

static size_t read_at(FILE *f, long pos, long end, void *out, size_t max)
{
    size_t n = end > pos ? (size_t)(end - pos) : 0;
    if (n > max)
        n = max;
    return n && fseek(f, pos, SEEK_SET) == 0 ? fread(out, 1, n, f) : 0;
}

/* ---- The song's details ------------------------------------------------------------------------ */

bool mp4_find_items(FILE *f, long *start, long *end)
{
    Box moov, meta, ilst;
    long size = file_size(f);
    if (size <= 0 || !find_box(f, 0, size, "moov", &moov))
        return false;
    if (!find_path(f, moov.start, moov.end, "udta/meta", &meta) && !find_box(f, moov.start, moov.end, "meta", &meta))
        return false;
    /* "meta" starts with four more bytes, except in some QuickTime files. */
    if (!find_box(f, meta.start + 4, meta.end, "ilst", &ilst) && !find_box(f, meta.start, meta.end, "ilst", &ilst))
        return false;
    *start = ilst.start;
    *end = ilst.end;
    return true;
}

bool mp4_next_item(FILE *f, long *pos, long end, Mp4Item *item)
{
    Box box, part;
    while (next_box(f, pos, end, &box)) {
        memset(item, 0, sizeof *item);
        memcpy(item->type, box.type, 4);
        long at = box.start;
        bool found = false;
        while (!found && next_box(f, &at, box.end, &part)) {
            unsigned char h[8];
            if (memcmp(part.type, "name", 4) == 0) {
                size_t n = read_at(f, part.start + 4, part.end, item->name, sizeof item->name - 1);
                item->name[n] = '\0';
            } else if (memcmp(part.type, "data", 4) == 0 && read_at(f, part.start, part.end, h, 8) == 8) {
                item->kind = be32(h) & 0xFFFFFF;
                item->offset = part.start + 8;
                item->size = (uint32_t)(part.end - item->offset);
                found = true;
            }
        }
        if (found)
            return true;
    }
    return false;
}

/* iTunes's note of the silence its encoder adds: " 00000000 delay padding length ...", in hexadecimal. */
static void read_gapless_note(Mp4 *m)
{
    long pos, end;
    Mp4Item item;
    if (!mp4_find_items(m->file, &pos, &end))
        return;
    while (mp4_next_item(m->file, &pos, end, &item)) {
        if (strcmp(item.type, "----") != 0 || strcmp(item.name, "iTunSMPB") != 0)
            continue;
        char text[256];
        size_t n = read_at(m->file, item.offset, item.offset + (long)item.size, text, sizeof text - 1);
        text[n] = '\0';
        unsigned long zero, delay, padding;
        unsigned long long length;
        if (sscanf(text, "%lx %lx %lx %llx", &zero, &delay, &padding, &length) == 4 && length > 0 &&
            delay + length <= m->total) {
            m->skip = delay;
            m->length = length;
        }
        return;
    }
}

/* ---- The sound track --------------------------------------------------------------------------- */

/* The AudioSpecificConfig inside an "esds" box: descriptors within descriptors. */
static void read_config(Mp4 *m, long start, long end)
{
    unsigned char d[256];
    size_t n = read_at(m->file, start + 4, end, d, sizeof d), i = 0;
    while (i + 2 <= n) {
        unsigned tag = d[i++];
        uint32_t len = 0;
        for (int k = 0; k < 4 && i < n; k++) {
            unsigned char b = d[i++];
            len = len << 7 | (b & 0x7F);
            if (!(b & 0x80))
                break;
        }
        if (tag == 3) { /* ES descriptor: go inside */
            if (i + 3 > n)
                return;
            unsigned flags = d[i + 2];
            i += 3;
            if (flags & 0x80)
                i += 2;
            if ((flags & 0x40) && i < n)
                i += 1 + d[i];
            if (flags & 0x20)
                i += 2;
        } else if (tag == 4) { /* decoder config: go inside, if it is AAC */
            if (i + 13 > n || (d[i] != 0x40 && !(d[i] >= 0x66 && d[i] <= 0x68)))
                return;
            i += 13;
        } else if (tag == 5) {
            if (len >= 2 && len <= MP4_CONFIG_MAX && i + len <= n) {
                memcpy(m->config, d + i, len);
                m->config_size = (int)len;
                m->aac = true;
            }
            return;
        } else {
            i += len;
        }
    }
}

/* Reads a table of `width`-byte entries after `skip` bytes, with its count just before them. */
static Mp4Result read_table(Mp4 *m, const Box *box, long skip, uint32_t width, Mp4Table *t)
{
    unsigned char h[4];
    if (read_at(m->file, box->start + skip, box->end, h, 4) != 4)
        return MP4_DAMAGED;
    uint32_t count = be32(h);
    long at = box->start + skip + 4;
    if (count > TABLE_MAX / width || (long)(count * width) > box->end - at)
        return MP4_DAMAGED;
    t->data = malloc((size_t)count * width + 1);
    if (!t->data)
        return MP4_NO_MEMORY;
    t->count = count;
    return read_at(m->file, at, box->end, t->data, (size_t)count * width) == (size_t)count * width ? MP4_OK
                                                                                                    : MP4_DAMAGED;
}

static uint32_t packet_size(const Mp4 *m, uint32_t index)
{
    return m->fixed_size ? m->fixed_size : be32(m->sizes.data + (size_t)index * 4);
}

static Mp4Result read_track(Mp4 *m, const Box *trak, uint32_t movie_scale)
{
    FILE *f = m->file;
    Box box, stbl;
    unsigned char h[64];

    /* Its time units (a longer header in version 1). */
    if (!find_path(f, trak->start, trak->end, "mdia/mdhd", &box) || read_at(f, box.start, box.end, h, 24) != 24)
        return MP4_DAMAGED;
    m->timescale = be32(h + (h[0] == 1 ? 20 : 12));
    if (m->timescale == 0 || !find_path(f, trak->start, trak->end, "mdia/minf/stbl", &stbl))
        return MP4_DAMAGED;

    /* What the sound is: the first entry of "stsd". */
    Box stsd, entry;
    if (!find_box(f, stbl.start, stbl.end, "stsd", &stsd))
        return MP4_DAMAGED;
    long pos = stsd.start + 8;
    if (!next_box(f, &pos, stsd.end, &entry) || read_at(f, entry.start, entry.end, h, 28) != 28)
        return MP4_DAMAGED;
    memcpy(m->codec, entry.type, 5);
    m->channels = (unsigned)(h[16] << 8 | h[17]);
    m->sample_rate = be32(h + 24) >> 16;
    if (strcmp(m->codec, "mp4a") != 0)
        return MP4_OK;
    long inside = entry.start + 28;
    unsigned version = (unsigned)(h[8] << 8 | h[9]); /* QuickTime's longer entries */
    inside += version == 1 ? 16 : (version == 2 ? 36 : 0);
    if (find_box(f, inside, entry.end, "esds", &box) || find_path(f, inside, entry.end, "wave/esds", &box))
        read_config(m, box.start, box.end);
    if (!m->aac)
        return MP4_OK; /* MP3 or something else in an MP4 file */

    Mp4Result r;
    if (!find_box(f, stbl.start, stbl.end, "stts", &box))
        return MP4_DAMAGED;
    if ((r = read_table(m, &box, 4, 8, &m->times)) != MP4_OK)
        return r;
    if (!find_box(f, stbl.start, stbl.end, "stsc", &box))
        return MP4_DAMAGED;
    if ((r = read_table(m, &box, 4, 12, &m->chunks)) != MP4_OK)
        return r;
    if (!find_box(f, stbl.start, stbl.end, "stsz", &box) || read_at(f, box.start, box.end, h, 12) != 12)
        return MP4_DAMAGED;
    m->fixed_size = be32(h + 4);
    m->packets = be32(h + 8);
    if (!m->fixed_size && (r = read_table(m, &box, 8, 4, &m->sizes)) != MP4_OK)
        return r;
    m->wide_offsets = !find_box(f, stbl.start, stbl.end, "stco", &box);
    if (m->wide_offsets && !find_box(f, stbl.start, stbl.end, "co64", &box))
        return MP4_DAMAGED;
    if ((r = read_table(m, &box, 4, m->wide_offsets ? 8 : 4, &m->offsets)) != MP4_OK)
        return r;
    if (m->packets == 0 || m->offsets.count == 0 || m->chunks.count == 0 || m->times.count == 0)
        return MP4_DAMAGED; /* or in fragments (streaming), which songs aren't */

    m->largest = m->fixed_size;
    for (uint32_t i = 0; i < m->sizes.count; i++)
        if (packet_size(m, i) > m->largest)
            m->largest = packet_size(m, i);
    for (uint32_t i = 0; i < m->times.count; i++)
        m->total += (uint64_t)be32(m->times.data + i * 8) * be32(m->times.data + i * 8 + 4);

    /* An edit list says which part is the song, without the silence the encoder adds. */
    if (find_path(f, trak->start, trak->end, "edts/elst", &box)) {
        size_t n = read_at(f, box.start, box.end, h, 48);
        bool wide = h[0] == 1;
        size_t width = wide ? 20 : 12;
        uint32_t edits = n >= 8 ? be32(h + 4) : 0;
        for (uint32_t i = 0; i < edits && 8 + (i + 1) * width <= n; i++) {
            const unsigned char *e = h + 8 + i * width;
            uint64_t length = wide ? be64(e) : be32(e);
            uint64_t from = wide ? be64(e + 8) : be32(e + 4);
            if (from == (wide ? UINT64_MAX : UINT32_MAX))
                continue; /* an empty edit: silence before it */
            if (from < m->total) {
                m->skip = from;
                if (movie_scale)
                    m->length = length * m->timescale / movie_scale;
                if (m->length > m->total - m->skip)
                    m->length = m->total - m->skip;
            }
            break;
        }
    }
    read_gapless_note(m);
    return MP4_OK;
}

Mp4Result mp4_open(Mp4 *m, FILE *f)
{
    memset(m, 0, sizeof *m);
    m->file = f;
    m->at = UINT32_MAX;
    Box moov, box, hdlr;
    long size = file_size(f);
    unsigned char h[24];
    if (size <= 0 || !find_box(f, 0, size, "moov", &moov))
        return MP4_DAMAGED;
    uint32_t movie_scale = 0;
    if (find_box(f, moov.start, moov.end, "mvhd", &box) && read_at(f, box.start, box.end, h, 24) == 24)
        movie_scale = be32(h + (h[0] == 1 ? 20 : 12));
    long pos = moov.start;
    while (next_box(f, &pos, moov.end, &box)) {
        if (memcmp(box.type, "trak", 4) != 0 || !find_path(f, box.start, box.end, "mdia/hdlr", &hdlr) ||
            read_at(f, hdlr.start, hdlr.end, h, 12) != 12 || memcmp(h + 8, "soun", 4) != 0)
            continue; /* a cover kept as a video track, chapters... */
        Mp4Result r = read_track(m, &box, movie_scale);
        if (r != MP4_OK)
            mp4_close(m);
        return r;
    }
    return MP4_DAMAGED;
}

void mp4_close(Mp4 *m)
{
    free(m->times.data);
    free(m->chunks.data);
    free(m->sizes.data);
    free(m->offsets.data);
    memset(m, 0, sizeof *m);
}

/* ---- Packets ------------------------------------------------------------------------------------ */

static bool chunk_offset(const Mp4 *m, uint32_t chunk, long *out)
{
    if (chunk >= m->offsets.count)
        return false;
    uint64_t at = m->wide_offsets ? be64(m->offsets.data + (size_t)chunk * 8) : be32(m->offsets.data + (size_t)chunk * 4);
    *out = (long)at;
    return at <= 0x7FFFFFFF;
}

/* Finds the chunk that holds packet `index`, and the packet's place in it. */
static bool locate(Mp4 *m, uint32_t index)
{
    uint32_t first = 0; /* the first packet of the run of chunks */
    for (uint32_t run = 0; run < m->chunks.count; run++) {
        const unsigned char *e = m->chunks.data + (size_t)run * 12;
        uint32_t chunk = be32(e), each = be32(e + 4);
        uint32_t next = run + 1 < m->chunks.count ? be32(e + 12) : m->offsets.count + 1;
        if (chunk < 1 || next <= chunk || each == 0)
            return false;
        uint64_t held = (uint64_t)(next - chunk) * each;
        if (index - first >= held) {
            first += (uint32_t)held;
            continue;
        }
        uint32_t in = index - first;
        m->at_run = run;
        m->at_chunk = chunk - 1 + in / each;
        uint32_t before = in % each;
        m->at_left = each - before;
        if (!chunk_offset(m, m->at_chunk, &m->at_offset))
            return false;
        for (uint32_t i = index - before; i < index; i++)
            m->at_offset += (long)packet_size(m, i);
        m->at = index;
        return true;
    }
    return false;
}

size_t mp4_read_packet(Mp4 *m, uint32_t index, unsigned char *out, size_t max)
{
    if (index >= m->packets || (!m->fixed_size && index >= m->sizes.count))
        return 0;
    if (m->at != index && !locate(m, index))
        return 0;
    size_t size = packet_size(m, index);
    if (size == 0 || size > max || fseek(m->file, m->at_offset, SEEK_SET) != 0 || fread(out, 1, size, m->file) != size) {
        m->at = UINT32_MAX;
        return 0;
    }
    /* On to the next one: usually right after it. */
    m->at++;
    m->at_offset += (long)size;
    if (--m->at_left == 0) {
        m->at_chunk++;
        const unsigned char *e = m->chunks.data + (size_t)m->at_run * 12;
        if (m->at_run + 1 < m->chunks.count && m->at_chunk + 1 >= be32(e + 12)) {
            m->at_run++;
            e += 12;
        }
        m->at_left = be32(e + 4);
        if (m->at_left == 0 || !chunk_offset(m, m->at_chunk, &m->at_offset))
            m->at = UINT32_MAX;
    }
    return size;
}

uint32_t mp4_packet_at(const Mp4 *m, uint64_t time, uint64_t *start)
{
    uint64_t at = 0;
    uint32_t packet = 0;
    for (uint32_t i = 0; i < m->times.count; i++) {
        uint32_t count = be32(m->times.data + (size_t)i * 8), each = be32(m->times.data + (size_t)i * 8 + 4);
        if (each && time < at + (uint64_t)count * each) {
            uint32_t n = (uint32_t)((time - at) / each);
            *start = at + (uint64_t)n * each;
            return packet + n;
        }
        at += (uint64_t)count * each;
        packet += count;
    }
    *start = at;
    return m->packets;
}
