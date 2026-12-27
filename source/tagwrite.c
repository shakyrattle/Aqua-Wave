#include "tagwrite.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "textutil.h"

#define MAX_BLOCK_BYTES  (16u * 1024u * 1024u)  /* largest tag or metadata kept in memory */
#define MP3_PADDING      4096u
#define FLAC_PADDING     4096u
#define COPY_CHUNK       (128u * 1024u)
#define FILE_BUFFER      (256u * 1024u)  /* see file_open_buffered */

/* ---- Growing byte buffer ------------------------------------------------------------- */

typedef struct {
    unsigned char *data;
    size_t         len;
    size_t         cap;
    bool           failed;
} Buf;

static void buf_put(Buf *b, const void *data, size_t n)
{
    if (b->failed || n == 0)
        return;
    if (b->len + n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n)
            cap *= 2;
        unsigned char *grown = realloc(b->data, cap);
        if (!grown) {
            b->failed = true;
            return;
        }
        b->data = grown;
        b->cap = cap;
    }
    memcpy(b->data + b->len, data, n);
    b->len += n;
}

static void buf_byte(Buf *b, unsigned value)
{
    unsigned char c = (unsigned char)value;
    buf_put(b, &c, 1);
}

static void buf_zeros(Buf *b, size_t n)
{
    static const unsigned char zeros[256];
    while (n > 0) {
        size_t k = n < sizeof zeros ? n : sizeof zeros;
        buf_put(b, zeros, k);
        n -= k;
    }
}

static void buf_be32(Buf *b, uint32_t v)
{
    unsigned char p[4] = { (unsigned char)(v >> 24), (unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v };
    buf_put(b, p, 4);
}

static void buf_le32(Buf *b, uint32_t v)
{
    unsigned char p[4] = { (unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    buf_put(b, p, 4);
}

static void buf_syncsafe(Buf *b, uint32_t v)
{
    unsigned char p[4] = { (unsigned char)((v >> 21) & 0x7F), (unsigned char)((v >> 14) & 0x7F),
                           (unsigned char)((v >> 7) & 0x7F), (unsigned char)(v & 0x7F) };
    buf_put(b, p, 4);
}

static void buf_free(Buf *b)
{
    free(b->data);
    memset(b, 0, sizeof *b);
}

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

static uint32_t syncsafe32(const unsigned char *p)
{
    return (uint32_t)(p[0] & 0x7F) << 21 | (uint32_t)(p[1] & 0x7F) << 14 | (uint32_t)(p[2] & 0x7F) << 7 | (p[3] & 0x7F);
}

/* Next code point of UTF-8 text (invalid bytes read as Latin-1). */
static uint32_t next_codepoint(const unsigned char **s)
{
    const unsigned char *p = *s;
    uint32_t c = *p++;
    int extra = 0;
    if (c >= 0xF0 && c < 0xF8) {
        c &= 0x07;
        extra = 3;
    } else if (c >= 0xE0) {
        c &= 0x0F;
        extra = 2;
    } else if (c >= 0xC2 && c < 0xE0) {
        c &= 0x1F;
        extra = 1;
    }
    for (int i = 0; i < extra; i++) {
        if ((*p & 0xC0) != 0x80) {
            *s = *s + 1;
            return (*s)[-1];
        }
        c = c << 6 | (*p++ & 0x3F);
    }
    *s = p;
    return c;
}

static bool is_ascii(const char *s)
{
    for (; *s; s++) {
        if ((unsigned char)*s >= 0x80)
            return false;
    }
    return true;
}

/* ---- Replacing a file safely ---------------------------------------------------------- */

/*
 * Writes `head` followed by the old file's bytes from `keep_from` into
 * "<path>.tmp", then swaps it in. The original is renamed aside first and
 * only deleted once the new file is in place (the SD card can't rename over
 * an existing file), so a failure at any step leaves the song intact.
 */
static TagWriteResult replace_file(const char *path, const Buf *head, long keep_from)
{
    char temp[1100];
    char old[1100];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    snprintf(old, sizeof old, "%s.old", path);

    FILE *src = file_open_buffered(path, "rb", FILE_BUFFER);
    if (!src)
        return TAGWRITE_OPEN;
    FILE *dst = file_open_buffered(temp, "wb", FILE_BUFFER);
    if (!dst) {
        fclose(src);
        return TAGWRITE_WRITE;
    }
    unsigned char *chunk = malloc(COPY_CHUNK);
    bool ok = chunk && fwrite(head->data, 1, head->len, dst) == head->len && fseek(src, keep_from, SEEK_SET) == 0;
    while (ok) {
        size_t n = fread(chunk, 1, COPY_CHUNK, src);
        if (n == 0) {
            ok = !ferror(src);
            break;
        }
        ok = fwrite(chunk, 1, n, dst) == n;
    }
    free(chunk);
    fclose(src);
    if (fclose(dst) != 0)
        ok = false;
    if (!ok) {
        remove(temp);
        return chunk ? TAGWRITE_WRITE : TAGWRITE_MEMORY;
    }

    remove(old);
    if (rename(path, old) != 0) {
        remove(temp);
        return TAGWRITE_WRITE;
    }
    if (rename(temp, path) != 0) {
        rename(old, path); /* put the original back */
        remove(temp);
        return TAGWRITE_WRITE;
    }
    remove(old);
    return TAGWRITE_OK;
}

static TagWriteResult write_at(const char *path, long offset, const void *data, size_t n)
{
    FILE *f = fopen(path, "r+b");
    if (!f)
        return TAGWRITE_OPEN;
    bool ok = fseek(f, offset, SEEK_SET) == 0 && fwrite(data, 1, n, f) == n;
    if (fclose(f) != 0)
        ok = false;
    return ok ? TAGWRITE_OK : TAGWRITE_WRITE;
}

/* Reads `n` bytes at `offset` into a new buffer (NULL on failure). */
static unsigned char *read_at(FILE *f, long offset, size_t n)
{
    unsigned char *data = malloc(n ? n : 1);
    if (!data)
        return NULL;
    if (fseek(f, offset, SEEK_SET) != 0 || fread(data, 1, n, f) != n) {
        free(data);
        return NULL;
    }
    return data;
}

/* ---- ID3v2 ----------------------------------------------------------------------------- */

static bool id3_replaced(const unsigned char *id)
{
    static const char *const ids[] = { "TIT2", "TPE1", "TALB", "TPE2", "TRCK" };
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        if (memcmp(id, ids[i], 4) == 0)
            return true;
    }
    return false;
}

static void id3_text_frame(Buf *b, int version, const char *id, const char *text)
{
    if (!text[0])
        return;
    Buf body = { 0 };
    if (version == 4) {
        buf_byte(&body, 3); /* UTF-8 */
        buf_put(&body, text, strlen(text));
    } else if (is_ascii(text)) {
        buf_byte(&body, 0); /* ISO-8859-1 */
        buf_put(&body, text, strlen(text));
    } else {
        buf_byte(&body, 1); /* UTF-16 with a byte order mark */
        buf_byte(&body, 0xFF);
        buf_byte(&body, 0xFE);
        const unsigned char *p = (const unsigned char *)text;
        while (*p) {
            uint32_t c = next_codepoint(&p);
            if (c >= 0x10000) {
                c -= 0x10000;
                uint32_t hi = 0xD800 | (c >> 10), lo = 0xDC00 | (c & 0x3FF);
                buf_byte(&body, hi & 0xFF);
                buf_byte(&body, hi >> 8);
                buf_byte(&body, lo & 0xFF);
                buf_byte(&body, lo >> 8);
            } else {
                buf_byte(&body, c & 0xFF);
                buf_byte(&body, c >> 8);
            }
        }
    }
    buf_put(b, id, 4);
    if (version == 4)
        buf_syncsafe(b, (uint32_t)body.len);
    else
        buf_be32(b, (uint32_t)body.len);
    buf_byte(b, 0);
    buf_byte(b, 0);
    buf_put(b, body.data, body.len);
    if (body.failed)
        b->failed = true;
    buf_free(&body);
}

static bool frame_id_valid(const unsigned char *id)
{
    for (int i = 0; i < 4; i++) {
        bool ok = (id[i] >= 'A' && id[i] <= 'Z') || (id[i] >= '0' && id[i] <= '9');
        if (!ok)
            return false;
    }
    return true;
}

/*
 * Builds a whole tag: the old tag's other frames, then the new text frames,
 * padded with zeros to at least `min_total` bytes plus `padding`.
 */
static void id3_build(Buf *out, const unsigned char *old, size_t old_size, const TrackTags *tags,
                      size_t min_total, size_t padding)
{
    int version = 3;
    const unsigned char *frames = NULL;
    size_t frames_len = 0;
    if (old && old_size >= 10 && memcmp(old, "ID3", 3) == 0) {
        int major = old[3];
        unsigned flags = old[5];
        size_t body = syncsafe32(old + 6);
        if (body > old_size - 10)
            body = old_size - 10;
        /* v2.2 frames and whole-tag unsynchronisation can't be carried over: those tags start afresh. */
        if ((major == 3 || major == 4) && !(flags & 0x80)) {
            version = major;
            frames = old + 10;
            frames_len = body;
            if ((flags & 0x40) && frames_len >= 4) {
                size_t ext = major == 3 ? 4 + be32(frames) : syncsafe32(frames);
                if (ext > frames_len)
                    ext = frames_len;
                frames += ext;
                frames_len -= ext;
            }
        }
    }

    Buf body = { 0 };
    size_t pos = 0;
    while (frames && pos + 10 <= frames_len) {
        const unsigned char *h = frames + pos;
        if (!frame_id_valid(h))
            break; /* padding */
        size_t size = version == 4 ? syncsafe32(h + 4) : be32(h + 4);
        if (size > frames_len - pos - 10)
            break;
        if (!id3_replaced(h))
            buf_put(&body, h, 10 + size);
        pos += 10 + size;
    }
    id3_text_frame(&body, version, "TIT2", tags->title);
    id3_text_frame(&body, version, "TPE1", tags->artist);
    id3_text_frame(&body, version, "TALB", tags->album);
    id3_text_frame(&body, version, "TPE2", tags->album_artist);
    if (tags->track > 0) {
        char number[16];
        snprintf(number, sizeof number, "%d", tags->track);
        id3_text_frame(&body, version, "TRCK", number);
    }

    size_t total = 10 + body.len + padding;
    if (total < min_total)
        total = min_total;
    buf_put(out, "ID3", 3);
    buf_byte(out, (unsigned)version);
    buf_byte(out, 0);
    buf_byte(out, 0); /* no flags */
    buf_syncsafe(out, (uint32_t)(total - 10));
    buf_put(out, body.data, body.len);
    buf_zeros(out, total - 10 - body.len);
    if (body.failed)
        out->failed = true;
    buf_free(&body);
}

/* ---- MP3 ------------------------------------------------------------------------------- */

static void latin1_field(unsigned char *out, size_t size, const char *text)
{
    memset(out, 0, size);
    const unsigned char *p = (const unsigned char *)text;
    for (size_t i = 0; i < size && *p; i++) {
        uint32_t c = next_codepoint(&p);
        out[i] = (unsigned char)(c < 0x100 ? c : '?');
    }
}

/* Keeps an ID3v1 tag at the end of the file in step, so it can't fill in a field that was cleared. */
static TagWriteResult update_id3v1(const char *path, const TrackTags *tags)
{
    FILE *f = fopen(path, "r+b");
    if (!f)
        return TAGWRITE_OPEN;
    unsigned char v1[128];
    bool ok = true;
    if (fseek(f, -128, SEEK_END) == 0 && fread(v1, 1, 128, f) == 128 && memcmp(v1, "TAG", 3) == 0) {
        latin1_field(v1 + 3, 30, tags->title);
        latin1_field(v1 + 33, 30, tags->artist);
        latin1_field(v1 + 63, 30, tags->album);
        v1[125] = 0; /* ID3v1.1: the last comment byte holds the track */
        v1[126] = (unsigned char)(tags->track > 0 && tags->track < 256 ? tags->track : 0);
        ok = fseek(f, -128, SEEK_END) == 0 && fwrite(v1, 1, 128, f) == 128;
    }
    if (fclose(f) != 0)
        ok = false;
    return ok ? TAGWRITE_OK : TAGWRITE_WRITE;
}

static TagWriteResult write_mp3(const char *path, const TrackTags *tags)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return TAGWRITE_OPEN;
    unsigned char h[10];
    size_t old_total = 0;
    unsigned char *old = NULL;
    if (fread(h, 1, 10, f) == 10 && memcmp(h, "ID3", 3) == 0 && h[3] >= 2 && h[3] <= 4) {
        old_total = 10 + syncsafe32(h + 6) + ((h[3] == 4 && (h[5] & 0x10)) ? 10 : 0);
        if (old_total > MAX_BLOCK_BYTES) {
            fclose(f);
            return TAGWRITE_FORMAT;
        }
        old = read_at(f, 0, old_total);
        if (!old) {
            fclose(f);
            return TAGWRITE_FORMAT;
        }
    }
    fclose(f);

    Buf tag = { 0 };
    id3_build(&tag, old, old_total, tags, 0, 0);
    TagWriteResult result;
    if (tag.failed) {
        result = TAGWRITE_MEMORY;
    } else if (old_total > 0 && tag.len <= old_total) {
        /* It fits in the old tag's space: pad it to the same size and write it over. */
        buf_free(&tag);
        id3_build(&tag, old, old_total, tags, old_total, 0);
        result = tag.failed ? TAGWRITE_MEMORY : write_at(path, 0, tag.data, tag.len);
    } else {
        buf_free(&tag);
        id3_build(&tag, old, old_total, tags, 0, MP3_PADDING);
        result = tag.failed ? TAGWRITE_MEMORY : replace_file(path, &tag, (long)old_total);
    }
    buf_free(&tag);
    free(old);
    if (result == TAGWRITE_OK)
        result = update_id3v1(path, tags);
    return result;
}

/* ---- FLAC ------------------------------------------------------------------------------ */

typedef struct {
    int            type;
    unsigned char *data;
    uint32_t       len;
} FlacBlock;

static bool vorbis_replaced(const unsigned char *comment, uint32_t len)
{
    static const char *const keys[] = { "TITLE", "ARTIST", "ALBUM", "ALBUMARTIST", "ALBUM ARTIST", "TRACKNUMBER" };
    const unsigned char *eq = memchr(comment, '=', len);
    if (!eq)
        return false;
    size_t key_len = (size_t)(eq - comment);
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (strlen(keys[i]) == key_len && strncasecmp((const char *)comment, keys[i], key_len) == 0)
            return true;
    }
    return false;
}

static void vorbis_add(Buf *b, uint32_t *count, const char *key, const char *value)
{
    if (!value[0])
        return;
    size_t k = strlen(key), v = strlen(value);
    buf_le32(b, (uint32_t)(k + 1 + v));
    buf_put(b, key, k);
    buf_byte(b, '=');
    buf_put(b, value, v);
    (*count)++;
}

/* A new Vorbis comment block: the old vendor and other comments, then the edited fields. */
static void vorbis_build(Buf *out, const unsigned char *old, uint32_t old_len, const TrackTags *tags)
{
    static const char vendor[] = "Aqua Wave";
    Buf comments = { 0 };
    uint32_t count = 0;
    const unsigned char *vendor_data = (const unsigned char *)vendor;
    uint32_t vendor_len = (uint32_t)strlen(vendor);

    if (old && old_len >= 8) {
        uint32_t vlen = le32(old);
        if (vlen <= old_len - 8) {
            vendor_data = old + 4;
            vendor_len = vlen;
            uint32_t pos = 4 + vlen;
            uint32_t n = le32(old + pos);
            pos += 4;
            for (uint32_t i = 0; i < n && pos + 4 <= old_len; i++) {
                uint32_t len = le32(old + pos);
                if (len > old_len - pos - 4)
                    break;
                if (!vorbis_replaced(old + pos + 4, len)) {
                    buf_put(&comments, old + pos, 4 + len);
                    count++;
                }
                pos += 4 + len;
            }
        }
    }
    vorbis_add(&comments, &count, "TITLE", tags->title);
    vorbis_add(&comments, &count, "ARTIST", tags->artist);
    vorbis_add(&comments, &count, "ALBUM", tags->album);
    vorbis_add(&comments, &count, "ALBUMARTIST", tags->album_artist);
    if (tags->track > 0) {
        char number[16];
        snprintf(number, sizeof number, "%d", tags->track);
        vorbis_add(&comments, &count, "TRACKNUMBER", number);
    }

    buf_le32(out, vendor_len);
    buf_put(out, vendor_data, vendor_len);
    buf_le32(out, count);
    buf_put(out, comments.data, comments.len);
    if (comments.failed)
        out->failed = true;
    buf_free(&comments);
}

static void flac_block_header(Buf *b, int type, bool last, uint32_t len)
{
    buf_byte(b, (unsigned)(type | (last ? 0x80 : 0)));
    buf_byte(b, (len >> 16) & 0xFF);
    buf_byte(b, (len >> 8) & 0xFF);
    buf_byte(b, len & 0xFF);
}

static TagWriteResult write_flac(const char *path, const TrackTags *tags)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return TAGWRITE_OPEN;
    unsigned char magic[4];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "fLaC", 4) != 0) {
        fclose(f);
        return TAGWRITE_FORMAT;
    }

    FlacBlock blocks[128];
    int count = 0;
    int vc_at = -1;          /* where the comment block goes among `blocks` */
    unsigned char *vc = NULL;
    uint32_t vc_len = 0;
    size_t kept = 0;
    TagWriteResult result = TAGWRITE_OK;
    long pos = 4;
    for (;;) {
        unsigned char h[4];
        if (fseek(f, pos, SEEK_SET) != 0 || fread(h, 1, 4, f) != 4) {
            result = TAGWRITE_FORMAT;
            break;
        }
        int type = h[0] & 0x7F;
        bool last = (h[0] & 0x80) != 0;
        uint32_t len = (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
        if (type == 127 || (count == 0 && type != 0)) {
            result = TAGWRITE_FORMAT; /* the first block must be STREAMINFO */
            break;
        }
        if (type == 4 && !vc) {
            vc = read_at(f, pos + 4, len);
            vc_len = len;
            vc_at = count;
            if (!vc) {
                result = TAGWRITE_FORMAT;
                break;
            }
        } else if (type != 1 && type != 4) {
            kept += len;
            if (count >= 127 || kept > MAX_BLOCK_BYTES) {
                result = TAGWRITE_MEMORY;
                break;
            }
            blocks[count].type = type;
            blocks[count].len = len;
            blocks[count].data = read_at(f, pos + 4, len);
            if (!blocks[count].data) {
                result = TAGWRITE_FORMAT;
                break;
            }
            count++;
        }
        pos += 4 + (long)len;
        if (last)
            break;
    }
    fclose(f);
    long audio_start = pos;

    Buf comment = { 0 };
    Buf out = { 0 };
    if (result == TAGWRITE_OK) {
        vorbis_build(&comment, vc, vc_len, tags);
        if (vc_at < 0)
            vc_at = 1; /* right after STREAMINFO */

        size_t needed = 0;
        for (int i = 0; i < count; i++)
            needed += 4 + blocks[i].len;
        needed += 4 + comment.len;
        size_t space = (size_t)(audio_start - 4);
        bool in_place = needed == space || needed + 4 <= space;
        size_t padding = in_place ? (needed == space ? 0 : space - needed - 4) : FLAC_PADDING;
        bool has_padding = !in_place || needed != space;

        buf_put(&out, "fLaC", 4);
        for (int i = 0; i <= count; i++) {
            if (i == vc_at) {
                bool last = i == count && !has_padding;
                flac_block_header(&out, 4, last, (uint32_t)comment.len);
                buf_put(&out, comment.data, comment.len);
            }
            if (i < count) {
                bool last = i == count - 1 && vc_at <= i && !has_padding;
                flac_block_header(&out, blocks[i].type, last, blocks[i].len);
                buf_put(&out, blocks[i].data, blocks[i].len);
            }
        }
        if (has_padding) {
            flac_block_header(&out, 1, true, (uint32_t)padding);
            buf_zeros(&out, padding);
        }
        if (out.failed || comment.failed || comment.len >= (1u << 24))
            result = TAGWRITE_MEMORY;
        else if (in_place)
            result = write_at(path, 0, out.data, out.len);
        else
            result = replace_file(path, &out, audio_start);
    }

    for (int i = 0; i < count; i++)
        free(blocks[i].data);
    free(vc);
    buf_free(&comment);
    buf_free(&out);
    return result;
}

/* ---- WAV ------------------------------------------------------------------------------- */

static TagWriteResult write_wav(const char *path, const TrackTags *tags)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return TAGWRITE_OPEN;
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0 ||
        fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return TAGWRITE_FORMAT;
    }
    long file_size = ftell(f);

    long id3_at = -1;
    uint32_t id3_size = 0;
    long pos = 12;
    for (int chunk = 0; chunk < 256 && pos + 8 <= file_size; chunk++) {
        unsigned char c[8];
        if (fseek(f, pos, SEEK_SET) != 0 || fread(c, 1, 8, f) != 8)
            break;
        uint32_t len = le32(c + 4);
        if (memcmp(c, "id3 ", 4) == 0 || memcmp(c, "ID3 ", 4) == 0) {
            id3_at = pos;
            id3_size = len;
        }
        long next = pos + 8 + (long)len + (long)(len & 1);
        if (next <= pos || next > file_size)
            break;
        pos = next;
    }

    unsigned char *old = NULL;
    if (id3_at >= 0 && id3_size <= MAX_BLOCK_BYTES && id3_at + 8 + (long)id3_size <= file_size)
        old = read_at(f, id3_at + 8, id3_size);
    fclose(f);

    Buf tag = { 0 };
    id3_build(&tag, old, old ? id3_size : 0, tags, 0, 0);
    TagWriteResult result;
    if (tag.failed) {
        result = TAGWRITE_MEMORY;
    } else if (old && tag.len <= id3_size) {
        /* Fits in the existing chunk: fill it exactly. */
        buf_free(&tag);
        id3_build(&tag, old, id3_size, tags, id3_size, 0);
        result = tag.failed ? TAGWRITE_MEMORY : write_at(path, id3_at + 8, tag.data, tag.len);
    } else {
        /* Append a new chunk at the end; an older, smaller one becomes JUNK (ignored by readers). */
        buf_free(&tag);
        id3_build(&tag, old, old ? id3_size : 0, tags, 0, 256);
        if (tag.len & 1)
            buf_byte(&tag, 0);
        Buf chunk = { 0 };
        if (file_size & 1)
            buf_byte(&chunk, 0);
        buf_put(&chunk, "id3 ", 4);
        buf_le32(&chunk, (uint32_t)tag.len);
        buf_put(&chunk, tag.data, tag.len);
        long new_size = file_size + (long)chunk.len;
        if (tag.failed || chunk.failed) {
            result = TAGWRITE_MEMORY;
        } else {
            result = id3_at >= 0 ? write_at(path, id3_at, "JUNK", 4) : TAGWRITE_OK;
            if (result == TAGWRITE_OK)
                result = write_at(path, file_size, chunk.data, chunk.len);
            if (result == TAGWRITE_OK) {
                unsigned char riff[4] = { (unsigned char)(new_size - 8), (unsigned char)((new_size - 8) >> 8),
                                          (unsigned char)((new_size - 8) >> 16), (unsigned char)((new_size - 8) >> 24) };
                result = write_at(path, 4, riff, 4);
            }
        }
        buf_free(&chunk);
    }
    buf_free(&tag);
    free(old);
    return result;
}

/* ---- Entry points ---------------------------------------------------------------------- */

bool tagwrite_supported(AudioFormat format)
{
    return format == AUDIO_MP3 || format == AUDIO_FLAC || format == AUDIO_WAV;
}

TagWriteResult tagwrite_file(const char *path, AudioFormat format, const TrackTags *tags)
{
    switch (format) {
    case AUDIO_MP3:  return write_mp3(path, tags);
    case AUDIO_FLAC: return write_flac(path, tags);
    case AUDIO_WAV:  return write_wav(path, tags);
    default:         return TAGWRITE_UNSUPPORTED;
    }
}

const char *tagwrite_error_text(TagWriteResult result)
{
    switch (result) {
    case TAGWRITE_OK:          return "Saved.";
    case TAGWRITE_UNSUPPORTED: return "This kind of file can't hold song details.";
    case TAGWRITE_OPEN:        return "The file couldn't be opened. Is the SD card locked?";
    case TAGWRITE_FORMAT:      return "The file is laid out in a way the app doesn't change safely.";
    case TAGWRITE_MEMORY:      return "Not enough memory to change this file.";
    case TAGWRITE_WRITE:
    default:                   return "Writing to the SD card failed. Is it full or locked?";
    }
}
