#include "cover.h"

#include "mp4.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "tags.h"
#include "textutil.h"
#include "third_party/stb_image.h"

/* ---- Little helpers ------------------------------------------------------------------ */

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

static uint32_t syncsafe(const unsigned char *p)
{
    return (uint32_t)(p[0] & 0x7F) << 21 | (uint32_t)(p[1] & 0x7F) << 14 | (uint32_t)(p[2] & 0x7F) << 7 | (p[3] & 0x7F);
}

static unsigned char *copy_bytes(const unsigned char *p, size_t n)
{
    if (n == 0 || n > COVER_MAX_BYTES)
        return NULL;
    unsigned char *out = malloc(n);
    if (out)
        memcpy(out, p, n);
    return out;
}

/* The best picture seen so far: a front cover beats any other. */
typedef struct {
    const unsigned char *data;
    size_t               size;
    bool                 front;
} Pick;

static void consider(Pick *pick, const unsigned char *data, size_t size, int type)
{
    if (size < 8 || (pick->data && (pick->front || type != 3)))
        return;
    pick->data = data;
    pick->size = size;
    pick->front = type == 3;
}

/* Removes ID3 unsynchronisation (FF 00 -> FF) in place; returns the new length. */
static size_t unsync(unsigned char *buf, size_t n)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        buf[o++] = buf[i];
        if (buf[i] == 0xFF && i + 1 < n && buf[i + 1] == 0x00)
            i++;
    }
    return o;
}

/* Skips a text that ends with a terminator in the given ID3 encoding. */
static size_t skip_text(const unsigned char *p, size_t n, int encoding)
{
    bool wide = encoding == 1 || encoding == 2;
    size_t i = 0;
    if (wide) {
        while (i + 1 < n && (p[i] || p[i + 1]))
            i += 2;
        return i + 2 <= n ? i + 2 : n;
    }
    while (i < n && p[i])
        i++;
    return i + 1 <= n ? i + 1 : n;
}

/* ---- ID3v2 (MP3, and id3 chunks in WAV) ------------------------------------------------------ */

static unsigned char *picture_from_id3(unsigned char *tag, size_t size, size_t *out_size)
{
    if (size < 10 || memcmp(tag, "ID3", 3) != 0)
        return NULL;
    int major = tag[3];
    unsigned flags = tag[5];
    size_t body = syncsafe(tag + 6);
    if (body > size - 10)
        body = size - 10;
    unsigned char *p = tag + 10;
    if ((flags & 0x80) && major < 4)
        body = unsync(p, body);
    size_t pos = 0;
    if ((flags & 0x40) && major >= 3 && body >= 4)
        pos = major == 3 ? 4 + be32(p) : syncsafe(p);

    Pick pick = { 0 };
    size_t header = major == 2 ? 6 : 10;
    while (pos + header <= body) {
        const unsigned char *h = p + pos;
        if (h[0] == 0)
            break;
        size_t len = major == 2 ? ((size_t)h[3] << 16 | (size_t)h[4] << 8 | h[5])
                                : (major == 4 ? syncsafe(h + 4) : be32(h + 4));
        if (len > body - pos - header)
            break;
        unsigned char *data = p + pos + header;
        bool picture = major == 2 ? memcmp(h, "PIC", 3) == 0 : memcmp(h, "APIC", 4) == 0;
        if (picture && len > 4) {
            size_t n = len;
            if (major == 4) {
                unsigned format = h[9];
                if (format & 0x08)
                    picture = false; /* compressed: rare, skipped */
                if (format & 0x01 && n > 4) {
                    data += 4; /* data length indicator */
                    n -= 4;
                }
                if (format & 0x02)
                    n = unsync(data, n);
            }
            if (picture) {
                int encoding = data[0];
                size_t i = 1;
                if (major == 2)
                    i += 3; /* image format, "JPG" */
                else
                    i += skip_text(data + i, n - i, 0); /* MIME type */
                if (i < n) {
                    int type = data[i++];
                    i += skip_text(data + i, n - i, encoding); /* description */
                    if (i < n)
                        consider(&pick, data + i, n - i, type);
                }
            }
        }
        pos += header + len;
    }
    if (!pick.data)
        return NULL;
    *out_size = pick.size;
    return copy_bytes(pick.data, pick.size);
}

static unsigned char *read_bytes(FILE *f, long offset, size_t n)
{
    if (n == 0 || n > COVER_MAX_BYTES + (1u << 20))
        return NULL;
    unsigned char *buf = malloc(n);
    if (!buf)
        return NULL;
    if (fseek(f, offset, SEEK_SET) != 0 || fread(buf, 1, n, f) != n) {
        free(buf);
        return NULL;
    }
    return buf;
}

static unsigned char *picture_from_mp3(FILE *f, size_t *out_size)
{
    unsigned char h[10];
    if (fread(h, 1, 10, f) != 10 || memcmp(h, "ID3", 3) != 0)
        return NULL;
    size_t total = 10 + syncsafe(h + 6);
    unsigned char *tag = read_bytes(f, 0, total);
    if (!tag)
        return NULL;
    unsigned char *picture = picture_from_id3(tag, total, out_size);
    free(tag);
    return picture;
}

static unsigned char *picture_from_wav(FILE *f, size_t *out_size)
{
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0)
        return NULL;
    long pos = 12;
    unsigned char *found = NULL;
    for (int chunk = 0; chunk < 256; chunk++) {
        unsigned char c[8];
        if (fseek(f, pos, SEEK_SET) != 0 || fread(c, 1, 8, f) != 8)
            break;
        uint32_t len = le32(c + 4);
        if (memcmp(c, "id3 ", 4) == 0 || memcmp(c, "ID3 ", 4) == 0) {
            unsigned char *tag = read_bytes(f, pos + 8, len);
            if (tag) {
                size_t size = 0;
                unsigned char *picture = picture_from_id3(tag, len, &size);
                free(tag);
                if (picture) {
                    free(found); /* the last id3 chunk is the newest */
                    found = picture;
                    *out_size = size;
                }
            }
        }
        pos += 8 + (long)len + (long)(len & 1);
    }
    return found;
}

/* ---- FLAC and Ogg ------------------------------------------------------------------------ */

/* A FLAC PICTURE block (also the content of Ogg's METADATA_BLOCK_PICTURE). */
static bool parse_flac_picture(const unsigned char *b, size_t n, Pick *pick)
{
    if (n < 32)
        return false;
    int type = (int)be32(b);
    size_t pos = 4;
    uint32_t mime = be32(b + pos);
    if (mime > n - pos - 4)
        return false;
    pos += 4 + mime;
    if (pos + 4 > n)
        return false;
    uint32_t desc = be32(b + pos);
    if (desc > n - pos - 4)
        return false;
    pos += 4 + desc + 16;
    if (pos + 4 > n)
        return false;
    uint32_t len = be32(b + pos);
    pos += 4;
    if (len > n - pos)
        return false;
    consider(pick, b + pos, len, type);
    return true;
}

static unsigned char *picture_from_flac(FILE *f, size_t *out_size)
{
    unsigned char magic[4];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "fLaC", 4) != 0)
        return NULL;
    long pos = 4;
    unsigned char *best = NULL;
    bool best_front = false;
    for (int i = 0; i < 128; i++) {
        unsigned char h[4];
        if (fseek(f, pos, SEEK_SET) != 0 || fread(h, 1, 4, f) != 4)
            break;
        uint32_t len = (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
        if ((h[0] & 0x7F) == 6 && !best_front) {
            unsigned char *block = read_bytes(f, pos + 4, len);
            Pick pick = { 0 };
            if (block && parse_flac_picture(block, len, &pick) && pick.data) {
                free(best);
                best = copy_bytes(pick.data, pick.size);
                *out_size = pick.size;
                best_front = pick.front;
            }
            free(block);
        }
        pos += 4 + (long)len;
        if (h[0] & 0x80)
            break;
    }
    return best;
}

static int base64_value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+' || c == '-')
        return 62;
    if (c == '/' || c == '_')
        return 63;
    return -1;
}

static size_t base64_decode(const unsigned char *in, size_t n, unsigned char *out)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        int v = base64_value(in[i]);
        if (v < 0)
            continue;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (unsigned char)(acc >> bits);
        }
    }
    return o;
}

static unsigned char *picture_from_ogg(FILE *f, size_t *out_size)
{
    size_t len = 0;
    unsigned char *packet = tags_ogg_comment_packet(f, COVER_MAX_BYTES * 2, &len);
    if (!packet)
        return NULL;
    size_t pos = len > 7 && memcmp(packet, "\x03vorbis", 7) == 0 ? 7 : (len > 8 && memcmp(packet, "OpusTags", 8) == 0 ? 8 : 0);
    unsigned char *best = NULL;
    bool best_front = false;
    if (pos && pos + 4 <= len) {
        uint32_t vendor = le32(packet + pos);
        pos += 4 + (size_t)vendor;
        uint32_t count = pos + 4 <= len ? le32(packet + pos) : 0;
        pos += 4;
        static const char key[] = "METADATA_BLOCK_PICTURE=";
        const size_t key_len = sizeof key - 1;
        for (uint32_t i = 0; i < count && pos + 4 <= len && !best_front; i++) {
            uint32_t n = le32(packet + pos);
            pos += 4;
            if (n > len - pos)
                break;
            if (n > key_len && strncasecmp((const char *)packet + pos, key, key_len) == 0) {
                unsigned char *block = malloc(n);
                if (block) {
                    size_t size = base64_decode(packet + pos + key_len, n - key_len, block);
                    Pick pick = { 0 };
                    if (parse_flac_picture(block, size, &pick) && pick.data) {
                        free(best);
                        best = copy_bytes(pick.data, pick.size);
                        *out_size = pick.size;
                        best_front = pick.front;
                    }
                    free(block);
                }
            }
            pos += n;
        }
    }
    free(packet);
    return best;
}

static unsigned char *picture_from_mp4(FILE *f, size_t *out_size)
{
    long pos, end;
    Mp4Item item;
    if (!mp4_find_items(f, &pos, &end))
        return NULL;
    while (mp4_next_item(f, &pos, end, &item)) {
        if (memcmp(item.type, "covr", 4) != 0 || item.size == 0 || item.size > COVER_MAX_BYTES)
            continue;
        unsigned char *data = read_bytes(f, item.offset, item.size);
        if (data)
            *out_size = item.size;
        return data;
    }
    return NULL;
}

/* ---- Pictures in the song's folder ------------------------------------------------------- */

static bool is_image_name(const char *name)
{
    const char *ext = path_extension(name);
    return strcasecmp(ext, "jpg") == 0 || strcasecmp(ext, "jpeg") == 0 || strcasecmp(ext, "png") == 0;
}

/* Lower is better: the usual cover names first, then any picture. */
static int image_rank(const char *name)
{
    static const char *const names[] = { "cover", "folder", "front", "album", "albumart" };
    char stem[256];
    text_strip_extension(stem, sizeof stem, name);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (strcasecmp(stem, names[i]) == 0)
            return (int)i;
    }
    if (strncasecmp(stem, "albumart", 8) == 0)
        return 5;
    return 10;
}

bool cover_find_in_folder(const char *song_path, char *out, size_t size)
{
    char dir[1024];
    if (!text_copy(dir, sizeof dir, song_path) || !path_strip_last(dir))
        return false;
    DIR *d = opendir(dir);
    if (!d)
        return false;
    char best[256] = "";
    int best_rank = 1000;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' || !is_image_name(ent->d_name))
            continue;
        int rank = image_rank(ent->d_name);
        if (rank < best_rank || (rank == best_rank && text_natural_compare(ent->d_name, best) < 0)) {
            best_rank = rank;
            text_copy(best, sizeof best, ent->d_name);
        }
    }
    closedir(d);
    return best[0] && path_join(out, size, dir, best);
}

unsigned char *cover_read_image(const char *path, size_t *out_size)
{
    FILE *f = file_open_buffered(path, "rb", 64 * 1024);
    if (!f)
        return NULL;
    unsigned char *data = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        if (size > 0 && (size_t)size <= COVER_MAX_BYTES) {
            data = read_bytes(f, 0, (size_t)size);
            *out_size = (size_t)size;
        }
    }
    fclose(f);
    return data;
}

/* ---- Finding and decoding --------------------------------------------------------------- */

unsigned char *cover_find_embedded(const char *song_path, AudioFormat format, size_t *out_size)
{
    unsigned char *picture = NULL;
    FILE *f = file_open_buffered(song_path, "rb", 64 * 1024);
    if (f) {
        switch (format) {
        case AUDIO_MP3:  picture = picture_from_mp3(f, out_size); break;
        case AUDIO_WAV:  picture = picture_from_wav(f, out_size); break;
        case AUDIO_FLAC: picture = picture_from_flac(f, out_size); break;
        case AUDIO_OGG:
        case AUDIO_OPUS: picture = picture_from_ogg(f, out_size); break;
        case AUDIO_M4A:  picture = picture_from_mp4(f, out_size); break;
        default:         break;
        }
        fclose(f);
    }
    return picture;
}

unsigned char *cover_find(const char *song_path, AudioFormat format, size_t *out_size)
{
    unsigned char *picture = cover_find_embedded(song_path, format, out_size);
    char path[1300];
    if (!picture && cover_find_in_folder(song_path, path, sizeof path))
        picture = cover_read_image(path, out_size);
    return picture;
}

bool cover_decode(const unsigned char *data, size_t size, uint8_t *rgba_out)
{
    int w = 0, h = 0, channels = 0;
    if (!data || size == 0 || size > COVER_MAX_BYTES || !stbi_info_from_memory(data, (int)size, &w, &h, &channels))
        return false;
    if (w <= 0 || h <= 0 || (uint64_t)w * (uint64_t)h > COVER_MAX_PIXELS)
        return false;
    unsigned char *pixels = stbi_load_from_memory(data, (int)size, &w, &h, &channels, 4);
    if (!pixels)
        return false;

    /* A centred square, averaged down (or stretched up) to COVER_SIZE. */
    int side = w < h ? w : h;
    int x0 = (w - side) / 2;
    int y0 = (h - side) / 2;
    for (int y = 0; y < COVER_SIZE; y++) {
        int sy0 = y0 + y * side / COVER_SIZE;
        int sy1 = y0 + (y + 1) * side / COVER_SIZE;
        if (sy1 <= sy0)
            sy1 = sy0 + 1;
        for (int x = 0; x < COVER_SIZE; x++) {
            int sx0 = x0 + x * side / COVER_SIZE;
            int sx1 = x0 + (x + 1) * side / COVER_SIZE;
            if (sx1 <= sx0)
                sx1 = sx0 + 1;
            uint32_t sum[4] = { 0 };
            uint32_t count = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const unsigned char *row = pixels + ((size_t)sy * (size_t)w + (size_t)sx0) * 4;
                for (int sx = sx0; sx < sx1; sx++, row += 4) {
                    sum[0] += row[0];
                    sum[1] += row[1];
                    sum[2] += row[2];
                    sum[3] += row[3];
                    count++;
                }
            }
            uint8_t *out = rgba_out + ((size_t)y * COVER_SIZE + (size_t)x) * 4;
            for (int c = 0; c < 4; c++)
                out[c] = (uint8_t)(sum[c] / count);
        }
    }
    stbi_image_free(pixels);
    return true;
}

void cover_round_corners(uint8_t *rgba, float radius)
{
    if (radius <= 0.0f)
        return;
    const float size = (float)COVER_SIZE;
    for (int y = 0; y < COVER_SIZE; y++) {
        for (int x = 0; x < COVER_SIZE; x++) {
            /* Distance from the pixel's centre to the nearest corner circle's centre, inside the corner boxes only. */
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float cx = px < radius ? radius : (px > size - radius ? size - radius : px);
            float cy = py < radius ? radius : (py > size - radius ? size - radius : py);
            float dx = px - cx, dy = py - cy;
            if (dx == 0.0f || dy == 0.0f)
                continue;
            float distance = sqrtf(dx * dx + dy * dy);
            float coverage = radius - distance + 0.5f; /* 1 inside, 0 outside, a pixel of blend */
            if (coverage >= 1.0f)
                continue;
            uint8_t *p = rgba + ((size_t)y * COVER_SIZE + (size_t)x) * 4;
            p[3] = coverage <= 0.0f ? 0 : (uint8_t)((float)p[3] * coverage);
        }
    }
}

int cover_palette(const uint8_t *rgba, uint8_t out[3][3])
{
    /* Twelve hue buckets, weighted by how vivid and bright each pixel is. */
    float weight[12] = { 0 };
    float sum[12][3] = { { 0 } };
    float total = 0.0f;
    for (int i = 0; i < COVER_SIZE * COVER_SIZE; i += 2) {
        const uint8_t *p = rgba + (size_t)i * 4;
        if (p[3] < 128)
            continue;
        float r = p[0] / 255.0f, g = p[1] / 255.0f, b = p[2] / 255.0f;
        float max = fmaxf(r, fmaxf(g, b)), min = fminf(r, fminf(g, b));
        float chroma = max - min;
        if (chroma < 0.12f || max < 0.18f)
            continue;
        float hue;
        if (max == r)
            hue = fmodf((g - b) / chroma + 6.0f, 6.0f);
        else if (max == g)
            hue = (b - r) / chroma + 2.0f;
        else
            hue = (r - g) / chroma + 4.0f;
        int bucket = (int)(hue * 2.0f) % 12;
        float w = (chroma / max) * max * chroma;
        weight[bucket] += w;
        sum[bucket][0] += r * w;
        sum[bucket][1] += g * w;
        sum[bucket][2] += b * w;
        total += w;
    }
    int found = 0;
    bool used[12] = { false };
    while (found < 3) {
        int best = -1;
        for (int k = 0; k < 12; k++)
            if (!used[k] && weight[k] > 0.0f && (best < 0 || weight[k] > weight[best]))
                best = k;
        /* Leave out colours that barely appear. */
        if (best < 0 || weight[best] < total * 0.06f || weight[best] < 1.0f)
            break;
        used[best] = true;
        float c[3] = { sum[best][0] / weight[best], sum[best][1] / weight[best], sum[best][2] / weight[best] };
        float max = fmaxf(c[0], fmaxf(c[1], c[2]));
        float lift = max > 0.0f && max < 0.85f ? 0.85f / max : 1.0f;
        for (int ch = 0; ch < 3; ch++) {
            float v = c[ch] * lift;
            out[found][ch] = (uint8_t)(v > 1.0f ? 255 : v * 255.0f);
        }
        found++;
    }
    return found;
}

bool cover_load(const char *song_path, AudioFormat format, uint8_t *rgba_out)
{
    size_t size = 0;
    unsigned char *data = cover_find(song_path, format, &size);
    bool ok = cover_decode(data, size, rgba_out);
    if (!ok && data) {
        /* An embedded picture that can't be used: try the folder's. */
        free(data);
        char path[1300];
        data = cover_find_in_folder(song_path, path, sizeof path) ? cover_read_image(path, &size) : NULL;
        ok = cover_decode(data, size, rgba_out);
    }
    free(data);
    return ok;
}

/* One pass of a box blur (radius 2) across rows, then down columns, edges clamped. */
static void blur_pass(float *img, int n)
{
    static float tmp[COVER_BLUR_SIZE * COVER_BLUR_SIZE * 3];
    for (int dir = 0; dir < 2; dir++) {
        for (int y = 0; y < n; y++) {
            for (int x = 0; x < n; x++) {
                float sum[3] = { 0.0f, 0.0f, 0.0f };
                for (int k = -2; k <= 2; k++) {
                    int sx = dir == 0 ? x + k : x, sy = dir == 0 ? y : y + k;
                    sx = sx < 0 ? 0 : (sx >= n ? n - 1 : sx);
                    sy = sy < 0 ? 0 : (sy >= n ? n - 1 : sy);
                    const float *p = img + ((size_t)sy * (size_t)n + (size_t)sx) * 3;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
                float *o = tmp + ((size_t)y * (size_t)n + (size_t)x) * 3;
                o[0] = sum[0] / 5.0f;
                o[1] = sum[1] / 5.0f;
                o[2] = sum[2] / 5.0f;
            }
        }
        memcpy(img, tmp, (size_t)n * (size_t)n * 3 * sizeof *img);
    }
}

void cover_blur(const uint8_t *rgba, uint8_t *out)
{
    const int n = COVER_BLUR_SIZE, step = COVER_SIZE / COVER_BLUR_SIZE;
    static float img[COVER_BLUR_SIZE * COVER_BLUR_SIZE * 3];
    /* Average down, then blur a few times: close to a gaussian. */
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            float sum[3] = { 0.0f, 0.0f, 0.0f };
            for (int dy = 0; dy < step; dy++) {
                for (int dx = 0; dx < step; dx++) {
                    const uint8_t *p = rgba + ((size_t)(y * step + dy) * COVER_SIZE + (size_t)(x * step + dx)) * 4;
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
            float *o = img + ((size_t)y * (size_t)n + (size_t)x) * 3;
            for (int c = 0; c < 3; c++)
                o[c] = sum[c] / (float)(step * step);
        }
    }
    for (int pass = 0; pass < 3; pass++)
        blur_pass(img, n);
    for (int i = 0; i < n * n; i++) {
        for (int c = 0; c < 3; c++) {
            float v = img[i * 3 + c] + 0.5f;
            out[i * 4 + c] = (uint8_t)(v > 255.0f ? 255.0f : v);
        }
        out[i * 4 + 3] = 255;
    }
}
