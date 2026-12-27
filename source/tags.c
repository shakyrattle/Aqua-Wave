#include "tags.h"

#include "mp4.h"
#include "textutil.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TEXT_FRAME   (64u * 1024u)   /* larger text frames are skipped */
#define MAX_TAG_IN_RAM   (1024u * 1024u) /* whole tags read into memory only up to this size */
#define MAX_OGG_PAGES    64

/* ---- Text conversion ----------------------------------------------------------------- */

typedef struct {
    char  *out;
    size_t len;
} TextOut;

static void put_codepoint(TextOut *t, uint32_t cp)
{
    char buf[4];
    size_t n;
    if (cp < 0x80) {
        buf[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (t->len + n >= TAG_TEXT_MAX)
        return; /* drop characters that no longer fit, never half of one */
    memcpy(t->out + t->len, buf, n);
    t->len += n;
}

/* Length of a valid UTF-8 sequence starting at p (within n bytes), or 0. */
static size_t utf8_sequence(const unsigned char *p, size_t n)
{
    size_t len;
    if (p[0] < 0x80)
        return 1;
    else if ((p[0] & 0xE0) == 0xC0 && p[0] >= 0xC2)
        len = 2;
    else if ((p[0] & 0xF0) == 0xE0)
        len = 3;
    else if ((p[0] & 0xF8) == 0xF0 && p[0] <= 0xF4)
        len = 4;
    else
        return 0;
    if (len > n)
        return 0;
    for (size_t i = 1; i < len; i++) {
        if ((p[i] & 0xC0) != 0x80)
            return 0;
    }
    return len;
}

static bool valid_utf8(const unsigned char *p, size_t n)
{
    while (n > 0 && *p) {
        size_t len = utf8_sequence(p, n);
        if (len == 0)
            return false;
        p += len;
        n -= len;
    }
    return true;
}

static void finish(TextOut *t)
{
    t->out[t->len] = '\0';
    /* Trim surrounding spaces. */
    size_t start = 0;
    while (t->out[start] == ' ' || t->out[start] == '\t')
        start++;
    size_t end = t->len;
    while (end > start && (t->out[end - 1] == ' ' || t->out[end - 1] == '\t'))
        end--;
    memmove(t->out, t->out + start, end - start);
    t->out[end - start] = '\0';
}

static void text_from_latin1(char *dst, const unsigned char *src, size_t n)
{
    TextOut t = { dst, 0 };
    for (size_t i = 0; i < n && src[i]; i++)
        put_codepoint(&t, src[i]);
    finish(&t);
}

/* UTF-8 when valid, otherwise Latin-1 (common in older tags). */
static void text_from_8bit(char *dst, const unsigned char *src, size_t n)
{
    if (!valid_utf8(src, n)) {
        text_from_latin1(dst, src, n);
        return;
    }
    TextOut t = { dst, 0 };
    size_t i = 0;
    while (i < n && src[i]) {
        size_t len = utf8_sequence(src + i, n - i);
        if (t.len + len >= TAG_TEXT_MAX)
            break;
        memcpy(t.out + t.len, src + i, len);
        t.len += len;
        i += len;
    }
    finish(&t);
}

static void text_from_utf16(char *dst, const unsigned char *src, size_t n, bool big_endian)
{
    TextOut t = { dst, 0 };
    if (n >= 2 && ((src[0] == 0xFF && src[1] == 0xFE) || (src[0] == 0xFE && src[1] == 0xFF))) {
        big_endian = src[0] == 0xFE;
        src += 2;
        n -= 2;
    }
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t unit = big_endian ? (uint32_t)(src[i] << 8 | src[i + 1]) : (uint32_t)(src[i + 1] << 8 | src[i]);
        if (unit == 0)
            break;
        if (unit >= 0xD800 && unit < 0xDC00 && i + 3 < n) {
            uint32_t low = big_endian ? (uint32_t)(src[i + 2] << 8 | src[i + 3])
                                      : (uint32_t)(src[i + 3] << 8 | src[i + 2]);
            if (low >= 0xDC00 && low < 0xE000) {
                put_codepoint(&t, 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
                i += 2;
                continue;
            }
        }
        if (unit >= 0xD800 && unit < 0xE000)
            unit = 0xFFFD;
        put_codepoint(&t, unit);
    }
    finish(&t);
}

static int leading_number(const char *s)
{
    int value = 0;
    while (*s == ' ')
        s++;
    for (; *s >= '0' && *s <= '9'; s++) {
        if (value < 100000)
            value = value * 10 + (*s - '0');
    }
    return value;
}

/* ---- Field assignment ---------------------------------------------------------------------- */

typedef enum {
    FIELD_NONE,
    FIELD_TITLE,
    FIELD_ARTIST,
    FIELD_ALBUM,
    FIELD_ALBUM_ARTIST,
    FIELD_TRACK,
    FIELD_DISC,
    FIELD_USER,        /* ID3's TXXX: its own name inside says what it is */
    FIELD_TRACK_GAIN,  /* loudness */
    FIELD_TRACK_PEAK,
    FIELD_ALBUM_GAIN,
    FIELD_ALBUM_PEAK,
    FIELD_TRACK_R128,  /* Opus: 1/256 dB, for a target 5 dB quieter than ReplayGain's */
    FIELD_ALBUM_R128
} Field;

static char *field_text(TrackTags *tags, Field field)
{
    switch (field) {
    case FIELD_TITLE:        return tags->title;
    case FIELD_ARTIST:       return tags->artist;
    case FIELD_ALBUM:        return tags->album;
    case FIELD_ALBUM_ARTIST: return tags->album_artist;
    default:                 return NULL;
    }
}

static void assign_loudness(TagLoudness *l, Field field, const char *text)
{
    char *end = NULL;
    float v = strtof(text, &end);
    if (end == text || !(v > -100000.0f && v < 100000.0f))
        return;
    switch (field) {
    case FIELD_TRACK_R128:
    case FIELD_TRACK_GAIN:
        if (!l->has_track)
            l->track_gain = field == FIELD_TRACK_R128 ? v / 256.0f + 5.0f : v;
        l->has_track = true;
        break;
    case FIELD_ALBUM_R128:
    case FIELD_ALBUM_GAIN:
        if (!l->has_album)
            l->album_gain = field == FIELD_ALBUM_R128 ? v / 256.0f + 5.0f : v;
        l->has_album = true;
        break;
    case FIELD_TRACK_PEAK: l->track_peak = v; break;
    case FIELD_ALBUM_PEAK: l->album_peak = v; break;
    default:               break;
    }
}

/* Stores already-converted text in a field, keeping the first value found. */
static void assign(TrackTags *tags, Field field, const char *text)
{
    if (!text[0])
        return;
    if (field == FIELD_TRACK) {
        if (tags->track == 0)
            tags->track = leading_number(text);
        return;
    }
    if (field == FIELD_DISC) {
        if (tags->disc == 0)
            tags->disc = leading_number(text);
        return;
    }
    if (field >= FIELD_TRACK_GAIN) {
        assign_loudness(&tags->loudness, field, text);
        return;
    }
    char *dst = field_text(tags, field);
    if (dst && !dst[0])
        memcpy(dst, text, strlen(text) + 1);
}

void tags_clear(TrackTags *tags)
{
    memset(tags, 0, sizeof *tags);
}

/* ---- ID3v2 ---------------------------------------------------------------------------- */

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

/* Removes ID3 unsynchronisation (0xFF 0x00 -> 0xFF) in place; returns the new length. */
static size_t id3_unsync(unsigned char *buf, size_t n)
{
    size_t w = 0;
    for (size_t r = 0; r < n; r++) {
        buf[w++] = buf[r];
        if (buf[r] == 0xFF && r + 1 < n && buf[r + 1] == 0x00)
            r++;
    }
    return w;
}

static Field id3_field(int version, const unsigned char *id)
{
    static const struct { const char v22[4]; const char v23[5]; Field field; } k_map[] = {
        { "TT2", "TIT2", FIELD_TITLE },
        { "TP1", "TPE1", FIELD_ARTIST },
        { "TAL", "TALB", FIELD_ALBUM },
        { "TP2", "TPE2", FIELD_ALBUM_ARTIST },
        { "TRK", "TRCK", FIELD_TRACK },
        { "TPA", "TPOS", FIELD_DISC },
        { "TXX", "TXXX", FIELD_USER },
    };
    for (size_t i = 0; i < sizeof k_map / sizeof k_map[0]; i++) {
        if (version == 2 ? memcmp(id, k_map[i].v22, 3) == 0 : memcmp(id, k_map[i].v23, 4) == 0)
            return k_map[i].field;
    }
    return FIELD_NONE;
}

static Field vorbis_field(const unsigned char *key, size_t n);

/* Where the text after a TXXX frame's own name starts (its end is a zero, two in UTF-16). */
static size_t id3_after_name(int encoding, const unsigned char *data, size_t n)
{
    if (encoding == 1 || encoding == 2) {
        for (size_t i = 0; i + 1 < n; i += 2)
            if (data[i] == 0 && data[i + 1] == 0)
                return i + 2;
        return n;
    }
    const unsigned char *end = memchr(data, 0, n);
    return end ? (size_t)(end - data) + 1 : n;
}

/* Decodes a text frame body (encoding byte + text) into a field. */
static void id3_text_frame(TrackTags *tags, Field field, const unsigned char *data, size_t n)
{
    if (field == FIELD_NONE || n < 2)
        return;
    char text[TAG_TEXT_MAX];
    const unsigned char *body = data + 1;
    size_t len = n - 1;
    for (;;) {
        switch (data[0]) {
        case 0:  text_from_latin1(text, body, len); break;
        case 1:  text_from_utf16(text, body, len, false); break;
        case 2:  text_from_utf16(text, body, len, true); break;
        case 3:  text_from_8bit(text, body, len); break;
        default: return;
        }
        if (field != FIELD_USER)
            break;
        /* That was the name (such as "replaygain_track_gain"): the value follows. */
        field = vorbis_field((const unsigned char *)text, strlen(text));
        if (field < FIELD_TRACK_GAIN)
            return;
        size_t skip = id3_after_name(data[0], body, len);
        body += skip;
        len -= skip;
    }
    assign(tags, field, text);
}

/* Handles one frame's payload, undoing per-frame encodings first. */
static void id3_frame(TrackTags *tags, int version, const unsigned char *id, unsigned flags,
                      unsigned char *data, size_t n)
{
    Field field = id3_field(version, id);
    if (field == FIELD_NONE)
        return;
    if (version == 3) {
        if (flags & 0x00C0)
            return; /* compressed or encrypted */
        if (flags & 0x0020) {
            if (n < 1)
                return;
            data++; /* grouping identity */
            n--;
        }
    } else if (version == 4) {
        if (flags & 0x000C)
            return; /* compressed or encrypted */
        if (flags & 0x0040) {
            if (n < 1)
                return;
            data++;
            n--;
        }
        if (flags & 0x0002)
            n = id3_unsync(data, n);
        if (flags & 0x0001) {
            if (n < 4)
                return;
            data += 4; /* data length indicator */
            n -= 4;
        }
    }
    id3_text_frame(tags, field, data, n);
}

bool tags_parse_id3v2(const unsigned char *data, size_t size, TrackTags *tags)
{
    if (size < 10 || memcmp(data, "ID3", 3) != 0)
        return false;
    int version = data[3];
    unsigned tag_flags = data[5];
    if (version < 2 || version > 4)
        return false;

    size_t body_len = syncsafe32(data + 6);
    if (body_len > size - 10)
        body_len = size - 10;
    unsigned char *body = malloc(body_len ? body_len : 1);
    if (!body)
        return false;
    memcpy(body, data + 10, body_len);

    if ((tag_flags & 0x80) && version < 4)
        body_len = id3_unsync(body, body_len);

    size_t pos = 0;
    if (tag_flags & 0x40) {
        if (version == 2 || body_len < 4) {
            free(body);
            return false; /* v2.2 used this bit for compression */
        }
        size_t ext = version == 3 ? be32(body) + 4 : syncsafe32(body);
        pos = ext;
    }

    size_t header_len = version == 2 ? 6 : 10;
    while (pos + header_len <= body_len) {
        const unsigned char *h = body + pos;
        if (h[0] == 0)
            break; /* padding */
        size_t frame_len;
        unsigned flags = 0;
        if (version == 2) {
            frame_len = (size_t)h[3] << 16 | (size_t)h[4] << 8 | h[5];
        } else {
            frame_len = version == 4 ? syncsafe32(h + 4) : be32(h + 4);
            flags = (unsigned)(h[8] << 8 | h[9]);
        }
        if (frame_len > body_len - pos - header_len)
            break;
        id3_frame(tags, version, h, flags, body + pos + header_len, frame_len);
        pos += header_len + frame_len;
    }
    free(body);
    return true;
}

/* Reads an ID3v2 tag at the file's current position, skipping big frames (pictures) on disk. */
static void id3v2_from_file(FILE *f, TrackTags *tags)
{
    unsigned char header[10];
    if (fread(header, 1, 10, f) != 10 || memcmp(header, "ID3", 3) != 0)
        return;
    int version = header[3];
    unsigned tag_flags = header[5];
    uint32_t body_len = syncsafe32(header + 6);
    if (version < 2 || version > 4)
        return;

    /* Whole-tag unsynchronisation or an extended header: parse the tag in memory. */
    if (((tag_flags & 0x80) && version < 4) || (tag_flags & 0x40)) {
        size_t n = body_len < MAX_TAG_IN_RAM ? body_len : MAX_TAG_IN_RAM;
        unsigned char *buf = malloc(n + 10);
        if (!buf)
            return;
        memcpy(buf, header, 10);
        n = fread(buf + 10, 1, n, f);
        tags_parse_id3v2(buf, n + 10, tags);
        free(buf);
        return;
    }

    size_t header_len = version == 2 ? 6 : 10;
    uint32_t pos = 0;
    while (pos + header_len <= body_len) {
        unsigned char h[10];
        if (fread(h, 1, header_len, f) != header_len || h[0] == 0)
            return;
        uint32_t frame_len;
        unsigned flags = 0;
        if (version == 2) {
            frame_len = (uint32_t)h[3] << 16 | (uint32_t)h[4] << 8 | h[5];
        } else {
            frame_len = version == 4 ? syncsafe32(h + 4) : be32(h + 4);
            flags = (unsigned)(h[8] << 8 | h[9]);
        }
        if (frame_len > body_len - pos - header_len)
            return;

        if (id3_field(version, h) != FIELD_NONE && frame_len <= MAX_TEXT_FRAME) {
            unsigned char *data = malloc(frame_len ? frame_len : 1);
            if (!data)
                return;
            if (fread(data, 1, frame_len, f) != frame_len) {
                free(data);
                return;
            }
            id3_frame(tags, version, h, flags, data, frame_len);
            free(data);
        } else if (fseek(f, (long)frame_len, SEEK_CUR) != 0) {
            return;
        }
        pos += (uint32_t)header_len + frame_len;
    }
}

/* Size of an ID3v2 tag at the start of a file (0 if none), so other formats can skip it. */
static long id3v2_total_size(FILE *f)
{
    unsigned char header[10];
    if (fseek(f, 0, SEEK_SET) != 0 || fread(header, 1, 10, f) != 10 || memcmp(header, "ID3", 3) != 0)
        return 0;
    return 10 + (long)syncsafe32(header + 6) + ((header[5] & 0x10) ? 10 : 0);
}

static void id3v1_from_file(FILE *f, TrackTags *tags)
{
    unsigned char t[128];
    if (fseek(f, -128, SEEK_END) != 0 || fread(t, 1, 128, f) != 128 || memcmp(t, "TAG", 3) != 0)
        return;
    char text[TAG_TEXT_MAX];
    text_from_8bit(text, t + 3, 30);
    assign(tags, FIELD_TITLE, text);
    text_from_8bit(text, t + 33, 30);
    assign(tags, FIELD_ARTIST, text);
    text_from_8bit(text, t + 63, 30);
    assign(tags, FIELD_ALBUM, text);
    if (t[125] == 0 && t[126] != 0 && tags->track == 0)
        tags->track = t[126]; /* ID3v1.1 track number */
}

/* ---- Vorbis comments ----------------------------------------------------------------- */

static Field vorbis_field(const unsigned char *key, size_t n)
{
    static const struct { const char *name; Field field; } k_map[] = {
        { "TITLE", FIELD_TITLE },
        { "ARTIST", FIELD_ARTIST },
        { "ALBUM", FIELD_ALBUM },
        { "ALBUMARTIST", FIELD_ALBUM_ARTIST },
        { "ALBUM ARTIST", FIELD_ALBUM_ARTIST },
        { "ALBUM_ARTIST", FIELD_ALBUM_ARTIST },
        { "TRACKNUMBER", FIELD_TRACK },
        { "DISCNUMBER", FIELD_DISC },
        { "REPLAYGAIN_TRACK_GAIN", FIELD_TRACK_GAIN },
        { "REPLAYGAIN_TRACK_PEAK", FIELD_TRACK_PEAK },
        { "REPLAYGAIN_ALBUM_GAIN", FIELD_ALBUM_GAIN },
        { "REPLAYGAIN_ALBUM_PEAK", FIELD_ALBUM_PEAK },
        { "R128_TRACK_GAIN", FIELD_TRACK_R128 },
        { "R128_ALBUM_GAIN", FIELD_ALBUM_R128 },
    };
    for (size_t i = 0; i < sizeof k_map / sizeof k_map[0]; i++) {
        const char *name = k_map[i].name;
        if (strlen(name) != n)
            continue;
        size_t j = 0;
        while (j < n) {
            unsigned char c = key[j];
            if (c >= 'a' && c <= 'z')
                c = (unsigned char)(c - 'a' + 'A');
            if (c != (unsigned char)name[j])
                break;
            j++;
        }
        if (j == n)
            return k_map[i].field;
    }
    return FIELD_NONE;
}

void tags_parse_vorbis_comments(const unsigned char *data, size_t size, TrackTags *tags)
{
    if (size < 8)
        return;
    size_t pos = 4 + (size_t)le32(data); /* skip the vendor string */
    if (pos + 4 > size || pos < 4)
        return;
    uint32_t count = le32(data + pos);
    pos += 4;

    for (uint32_t i = 0; i < count && pos + 4 <= size; i++) {
        size_t len = le32(data + pos);
        pos += 4;
        if (len > size - pos)
            return;
        const unsigned char *comment = data + pos;
        const unsigned char *equals = memchr(comment, '=', len);
        if (equals) {
            Field field = vorbis_field(comment, (size_t)(equals - comment));
            if (field != FIELD_NONE) {
                char text[TAG_TEXT_MAX];
                text_from_8bit(text, equals + 1, len - (size_t)(equals + 1 - comment));
                assign(tags, field, text);
            }
        }
        pos += len;
    }
}

/* ---- FLAC ------------------------------------------------------------------------------ */

static void flac_from_file(FILE *f, TrackTags *tags)
{
    long start = id3v2_total_size(f);
    unsigned char magic[4];
    if (fseek(f, start, SEEK_SET) != 0 || fread(magic, 1, 4, f) != 4 || memcmp(magic, "fLaC", 4) != 0)
        return;

    for (int block = 0; block < 64; block++) {
        unsigned char h[4];
        if (fread(h, 1, 4, f) != 4)
            return;
        bool last = (h[0] & 0x80) != 0;
        int type = h[0] & 0x7F;
        uint32_t len = (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];

        if (type == 4 && len <= MAX_TAG_IN_RAM) {
            unsigned char *buf = malloc(len ? len : 1);
            if (!buf)
                return;
            if (fread(buf, 1, len, f) == len)
                tags_parse_vorbis_comments(buf, len, tags);
            free(buf);
            return;
        }
        if (last || fseek(f, (long)len, SEEK_CUR) != 0)
            return;
    }
}

/* ---- Ogg ------------------------------------------------------------------------------- */

/* Collects the stream's second packet (the comment header) from the first pages. */
unsigned char *tags_ogg_comment_packet(FILE *f, size_t max_size, size_t *out_len)
{
    unsigned char *packet = NULL;
    size_t packet_len = 0;
    int packet_index = 0;
    bool done = false;
    bool complete = false;

    for (int page = 0; page < MAX_OGG_PAGES * 16 && !done; page++) {
        unsigned char h[27];
        unsigned char segments[255];
        if (fread(h, 1, 27, f) != 27 || memcmp(h, "OggS", 4) != 0)
            break;
        int count = h[26];
        if (fread(segments, 1, (size_t)count, f) != (size_t)count)
            break;

        for (int s = 0; s < count && !done; s++) {
            size_t len = segments[s];
            if (packet_index == 1) {
                if (packet_len + len > max_size) {
                    done = true;
                    break;
                }
                unsigned char *grown = realloc(packet, packet_len + len + 1);
                if (!grown) {
                    done = true;
                    break;
                }
                packet = grown;
                if (fread(packet + packet_len, 1, len, f) != len) {
                    done = true;
                    break;
                }
                packet_len += len;
            } else if (len && fseek(f, (long)len, SEEK_CUR) != 0) {
                done = true;
                break;
            }
            if (len < 255) { /* packet ends here */
                if (packet_index == 1) {
                    complete = true;
                    done = true;
                }
                packet_index++;
            }
        }
    }
    if (!complete) {
        free(packet);
        return NULL;
    }
    *out_len = packet_len;
    return packet;
}

static void ogg_from_file(FILE *f, TrackTags *tags)
{
    size_t len = 0;
    unsigned char *packet = tags_ogg_comment_packet(f, MAX_TAG_IN_RAM, &len);
    if (!packet)
        return;
    if (len > 7 && memcmp(packet, "\x03vorbis", 7) == 0)
        tags_parse_vorbis_comments(packet + 7, len - 7, tags);
    else if (len > 8 && memcmp(packet, "OpusTags", 8) == 0)
        tags_parse_vorbis_comments(packet + 8, len - 8, tags);
    free(packet);
}

/* ---- WAV ------------------------------------------------------------------------------- */

static void riff_info(TrackTags *tags, const unsigned char *data, size_t size)
{
    size_t pos = 0;
    while (pos + 8 <= size) {
        const unsigned char *id = data + pos;
        size_t len = le32(data + pos + 4);
        pos += 8;
        if (len > size - pos)
            return;
        Field field = FIELD_NONE;
        if (memcmp(id, "INAM", 4) == 0)
            field = FIELD_TITLE;
        else if (memcmp(id, "IART", 4) == 0)
            field = FIELD_ARTIST;
        else if (memcmp(id, "IPRD", 4) == 0)
            field = FIELD_ALBUM;
        else if (memcmp(id, "ITRK", 4) == 0 || memcmp(id, "IPRT", 4) == 0)
            field = FIELD_TRACK;
        if (field != FIELD_NONE) {
            char text[TAG_TEXT_MAX];
            text_from_8bit(text, data + pos, len);
            assign(tags, field, text);
        }
        pos += len + (len & 1);
    }
}

static void wav_chunks(FILE *f, TrackTags *tags, TrackTags *info, bool *has_id3);

/* An ID3 chunk wins over INFO text: it is what tag editors (this app included) write. */
static void wav_from_file(FILE *f, TrackTags *tags)
{
    TrackTags info;
    tags_clear(&info);
    bool has_id3 = false;
    wav_chunks(f, tags, &info, &has_id3);
    if (!has_id3)
        *tags = info;
}

static void wav_chunks(FILE *f, TrackTags *tags, TrackTags *info, bool *has_id3)
{
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0)
        return;

    for (int chunk = 0; chunk < 256; chunk++) {
        unsigned char c[8];
        if (fread(c, 1, 8, f) != 8)
            return;
        uint32_t len = le32(c + 4);
        long next = ftell(f) + (long)len + (long)(len & 1);
        bool is_list = memcmp(c, "LIST", 4) == 0;
        bool is_id3 = memcmp(c, "id3 ", 4) == 0 || memcmp(c, "ID3 ", 4) == 0;

        if ((is_list || is_id3) && len >= 4 && len <= MAX_TAG_IN_RAM) {
            unsigned char *buf = malloc(len);
            if (!buf)
                return;
            if (fread(buf, 1, len, f) == len) {
                if (is_id3) {
                    /* Several id3 chunks: the last one is the newest. */
                    tags_clear(tags);
                    tags_parse_id3v2(buf, len, tags);
                    *has_id3 = true;
                } else if (memcmp(buf, "INFO", 4) == 0) {
                    riff_info(info, buf + 4, len - 4);
                }
            }
            free(buf);
        }
        if (next <= 0 || fseek(f, next, SEEK_SET) != 0)
            return;
    }
}

/* ---- MP4 (iTunes details) --------------------------------------------------------------- */

static void mp4_from_file(FILE *f, TrackTags *tags)
{
    static const struct { char type[5]; Field field; } k_map[] = {
        { "\251nam", FIELD_TITLE }, { "\251ART", FIELD_ARTIST }, { "\251alb", FIELD_ALBUM },
        { "aART", FIELD_ALBUM_ARTIST }, { "trkn", FIELD_TRACK }, { "disk", FIELD_DISC }, { "----", FIELD_USER },
    };
    long pos, end;
    Mp4Item item;
    if (!mp4_find_items(f, &pos, &end))
        return;
    while (mp4_next_item(f, &pos, end, &item)) {
        Field field = FIELD_NONE;
        for (size_t i = 0; i < sizeof k_map / sizeof k_map[0]; i++)
            if (memcmp(item.type, k_map[i].type, 4) == 0)
                field = k_map[i].field;
        if (field == FIELD_USER) {
            field = vorbis_field((const unsigned char *)item.name, strlen(item.name));
            if (field < FIELD_TRACK_GAIN)
                continue;
        }
        unsigned char data[TAG_TEXT_MAX * 2];
        size_t n = item.size < sizeof data ? item.size : sizeof data;
        if (field == FIELD_NONE || fseek(f, item.offset, SEEK_SET) != 0 || fread(data, 1, n, f) != n)
            continue;
        if (field == FIELD_TRACK || field == FIELD_DISC) {
            int number = n >= 4 ? data[2] << 8 | data[3] : 0;
            int *out = field == FIELD_TRACK ? &tags->track : &tags->disc;
            if (*out == 0)
                *out = number;
            continue;
        }
        char text[TAG_TEXT_MAX];
        if (item.size > sizeof data)
            while (n > 0 && (data[n - 1] & 0xC0) == 0x80)
                n--; /* cut short: not in the middle of a character */
        if (item.size > sizeof data && n > 0 && data[n - 1] >= 0xC0)
            n--;
        text_from_8bit(text, data, n);
        assign(tags, field, text);
    }
}

/* ---- Entry point ---------------------------------------------------------------------- */

bool tags_read(const char *path, AudioFormat format, TrackTags *tags)
{
    tags_clear(tags);
    FILE *f = file_open_buffered(path, "rb", 32 * 1024); /* tags with pictures can be large */
    if (!f)
        return false;
    tags_read_file(f, format, tags);
    fclose(f);
    return true;
}

void tags_read_file(FILE *f, AudioFormat format, TrackTags *tags)
{
    tags_clear(tags);
    switch (format) {
    case AUDIO_MP3:
        id3v2_from_file(f, tags);
        id3v1_from_file(f, tags); /* fills anything the ID3v2 tag lacked */
        break;
    case AUDIO_FLAC:
        flac_from_file(f, tags);
        break;
    case AUDIO_M4A:
        mp4_from_file(f, tags);
        break;
    case AUDIO_OGG:
    case AUDIO_OPUS:
        ogg_from_file(f, tags);
        break;
    case AUDIO_WAV:
        wav_from_file(f, tags);
        break;
    default:
        break;
    }
}
