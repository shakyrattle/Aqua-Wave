#include "share.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "textutil.h"
#include "lang.h"

/* ---- Packets -------------------------------------------------------------------------------
 *
 *   0  'A' 'W'      magic
 *   2  version      SHARE_VERSION
 *   3  type         SHARE_PKT_*
 *   4  session      u32 (0 in HELLO: the receiver doesn't know it yet)
 *   8  value        u64: the stream offset of DATA, the bytes received so far of ACK
 *  16  payload      DATA: stream bytes; ACCEPT: one bit a file, set for files the receiver already has;
 *                   ACK: u64, how many bytes past gaps the receiver holds; u8, a count; then that many
 *                   (u64 start, u64 end): the ranges it holds, in order (the gaps between are missing)
 */
#define SHARE_VERSION 2
#define PAYLOAD_MAX   (SHARE_PACKET_MAX - SHARE_HEADER)

enum {
    PKT_HELLO = 1,   /* receiver -> sender: here I am, send the offer */
    PKT_DATA,        /* sender -> receiver */
    PKT_ACK,         /* receiver -> sender */
    PKT_ACCEPT,      /* receiver -> sender: yes (with the files it already has) */
    PKT_DECLINE,     /* receiver -> sender: no thanks */
    PKT_CANCEL       /* either way: stopped */
};

#define HELLO_MS        400u
#define KEEPALIVE_MS    250u   /* the receiver says how far it is at least this often */
#define ACK_DELAY_MS    4u     /* ...and within this of new bytes arriving */
#define ACK_BYTES       (4u * PAYLOAD_MAX)  /* ...or after this many */
#define GAP_ACK_MS      3u     /* while there is a gap, at most this often */
#define POKE_MS         500u   /* the sender reminds a receiver it is waiting for (a lost ACCEPT) */
#define SEND_BURST      64     /* packets sent in one step at most */
#define WINDOW_START    16.0f
#define WINDOW_MIN      2.0f
#define WINDOW_MAX      ((float)(SHARE_WINDOW_BYTES / PAYLOAD_MAX))
#define WINDOW_MASK     ((uint64_t)SHARE_WINDOW_BYTES - 1u)
#define ACK_RANGES      16     /* held ranges told in an ACK at most */
#define MANIFEST_MAX    (4u * 1024u * 1024u)
#define FILE_BUFFER     (64u * 1024u)

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void put64(unsigned char *p, uint64_t v)
{
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t get32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t get64(const unsigned char *p)
{
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}

static bool send_packet(const ShareLink *link, int type, uint32_t session, uint64_t value, const void *payload,
                        size_t len)
{
    unsigned char buf[SHARE_PACKET_MAX];
    if (len > PAYLOAD_MAX)
        return false;
    buf[0] = 'A';
    buf[1] = 'W';
    buf[2] = SHARE_VERSION;
    buf[3] = (unsigned char)type;
    put32(buf + 4, session);
    put64(buf + 8, value);
    if (len)
        memcpy(buf + SHARE_HEADER, payload, len);
    return link->send(link->context, buf, SHARE_HEADER + len);
}

/* One packet from the link: false when none is waiting. Anything not ours is skipped. */
static bool next_packet(const ShareLink *link, unsigned char *buf, int *type, uint32_t *session, uint64_t *value,
                        const unsigned char **payload, size_t *len)
{
    for (;;) {
        size_t n = link->receive(link->context, buf, SHARE_PACKET_MAX);
        if (n == 0)
            return false;
        if (n < SHARE_HEADER || buf[0] != 'A' || buf[1] != 'W' || buf[2] != SHARE_VERSION)
            continue;
        *type = buf[3];
        *session = get32(buf + 4);
        *value = get64(buf + 8);
        *payload = buf + SHARE_HEADER;
        *len = n - SHARE_HEADER;
        return true;
    }
}

/* ---- The offer ------------------------------------------------------------------------------ */

static void copy_text_cut(char *out, size_t size, const char *s)
{
    size_t n = strlen(s);
    if (n >= size) {
        n = size - 1;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
            n--; /* not in the middle of a character */
    }
    memcpy(out, s, n);
    out[n] = '\0';
}

void share_offer_init(ShareOffer *o, ShareKind kind, const char *title)
{
    memset(o, 0, sizeof *o);
    o->kind = kind;
    copy_text_cut(o->title, sizeof o->title, title ? title : "");
}

void share_offer_free(ShareOffer *o)
{
    for (int i = 0; i < o->count; i++) {
        free(o->files[i].rel);
        free(o->files[i].src);
    }
    free(o->files);
    free(o->order);
    memset(o, 0, sizeof *o);
}

static int find_rel(const ShareOffer *o, const char *rel)
{
    for (int i = o->count - 1; i >= 0; i--)
        if (strcmp(o->files[i].rel, rel) == 0)
            return i;
    return -1;
}

static char *dup_text(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

static int add_entry(ShareOffer *o, const char *rel, const char *src, uint64_t size)
{
    int found = find_rel(o, rel);
    if (found >= 0)
        return found;
    if (o->count >= SHARE_MAX_FILES) {
        o->too_many = true;
        return -1;
    }
    if (o->count == o->capacity) {
        int cap = o->capacity ? o->capacity * 2 : 32;
        ShareFile *files = realloc(o->files, (size_t)cap * sizeof *files);
        if (!files)
            return -1;
        o->files = files;
        o->capacity = cap;
    }
    ShareFile *f = &o->files[o->count];
    f->rel = dup_text(rel);
    f->src = src ? dup_text(src) : NULL;
    f->size = size;
    if (!f->rel || (src && !f->src)) {
        free(f->rel);
        free(f->src);
        return -1;
    }
    o->total += size;
    return o->count++;
}

/* The file's place in the Music folder ("Album/01 Song.mp3"), or "Received/<name>" for one outside it. */
static void place_in_music(char *out, size_t size, const char *path, const char *music_root)
{
    size_t root = strlen(music_root);
    if (root > 0 && strncmp(path, music_root, root) == 0 && path[root] == '/' && path[root + 1]) {
        copy_text_cut(out, size, path + root + 1);
        return;
    }
    const char *name = strrchr(path, '/');
    snprintf(out, size, "Received/%s", name ? name + 1 : path);
}

int share_offer_add_file(ShareOffer *o, const char *path, const char *music_root)
{
    struct stat st;
    if (!path || stat(path, &st) != 0 || !S_ISREG(st.st_mode))
        return -1;
    char rel[SHARE_PATH_MAX];
    place_in_music(rel, sizeof rel, path, music_root);
    return add_entry(o, rel, path, (uint64_t)st.st_size);
}

static bool is_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int share_offer_add_song(ShareOffer *o, const char *path, const char *music_root)
{
    int index = share_offer_add_file(o, path, music_root);
    if (index < 0)
        return -1;
    char other[SHARE_PATH_MAX + 32];
    /* Its lyrics: the same name with another extension. */
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(path, '.');
    size_t stem = dot && (!slash || dot > slash) ? (size_t)(dot - path) : strlen(path);
    static const char *const lyrics[] = { ".ttml", ".lrc", ".txt" };
    if (stem < SHARE_PATH_MAX) {
        for (size_t i = 0; i < sizeof lyrics / sizeof lyrics[0]; i++) {
            memcpy(other, path, stem);
            strcpy(other + stem, lyrics[i]);
            if (is_file(other))
                share_offer_add_file(o, other, music_root);
        }
    }
    /* The folder's cover picture, the first found in the order the app looks for one (cover.c). */
    size_t dir = slash ? (size_t)(slash - path) : 0;
    static const char *const names[] = { "cover", "folder", "front", "album", "albumart" };
    static const char *const exts[] = { ".jpg", ".jpeg", ".png" };
    if (slash && dir < SHARE_PATH_MAX) {
        for (size_t n = 0; n < sizeof names / sizeof names[0]; n++)
            for (size_t e = 0; e < sizeof exts / sizeof exts[0]; e++) {
                snprintf(other, sizeof other, "%.*s/%s%s", (int)dir, path, names[n], exts[e]);
                if (is_file(other)) {
                    share_offer_add_file(o, other, music_root);
                    return index;
                }
            }
    }
    return index;
}

static int add_folder(ShareOffer *o, const char *dir, const char *music_root, int depth)
{
    if (depth > 16)
        return 0;
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    /* Names first, sorted, so the files go across in a sensible order. */
    char **names = NULL;
    int count = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.')
            continue; /* ".", "..", and hidden files (such as macOS's "._" copies) */
        if (count == cap) {
            int ncap = cap ? cap * 2 : 32;
            char **grown = realloc(names, (size_t)ncap * sizeof *grown);
            if (!grown)
                break;
            names = grown;
            cap = ncap;
        }
        if (!(names[count] = dup_text(e->d_name)))
            break;
        count++;
    }
    closedir(d);
    for (int i = 1; i < count; i++)
        for (int j = i; j > 0 && text_natural_compare(names[j - 1], names[j]) > 0; j--) {
            char *t = names[j];
            names[j] = names[j - 1];
            names[j - 1] = t;
        }
    int added = 0;
    char path[SHARE_PATH_MAX + 300];
    for (int i = 0; i < count; i++) {
        if (snprintf(path, sizeof path, "%s/%s", dir, names[i]) < (int)sizeof path && !o->too_many) {
            struct stat st;
            if (stat(path, &st) == 0) {
                if (S_ISDIR(st.st_mode))
                    added += add_folder(o, path, music_root, depth + 1);
                else if (S_ISREG(st.st_mode) && share_offer_add_file(o, path, music_root) >= 0)
                    added++;
            }
        }
        free(names[i]);
    }
    free(names);
    return added;
}

int share_offer_add_folder(ShareOffer *o, const char *dir, const char *music_root)
{
    return add_folder(o, dir, music_root, 0);
}

void share_offer_add_order(ShareOffer *o, int index)
{
    if (index < 0 || index >= o->count || o->order_count >= SHARE_MAX_FILES * 2)
        return;
    int *grown = realloc(o->order, (size_t)(o->order_count + 1) * sizeof *grown);
    if (!grown)
        return;
    o->order = grown;
    o->order[o->order_count++] = index;
}

/*
 * The offer's bytes:
 *   "AWOF", u32 length of all of it, u8 kind, 3 zero bytes, u32 files, u32 order, u64 total,
 *   u16 + title, then each file: u16 + its path, u64 size; then the order, u32 each.
 */
unsigned char *share_offer_encode(const ShareOffer *o, size_t *out_len)
{
    size_t len = 4 + 4 + 4 + 4 + 4 + 8 + 2 + strlen(o->title);
    for (int i = 0; i < o->count; i++)
        len += 2 + strlen(o->files[i].rel) + 8;
    len += 4u * (size_t)o->order_count;
    if (len > MANIFEST_MAX)
        return NULL;
    unsigned char *buf = malloc(len), *p = buf;
    if (!buf)
        return NULL;
    memcpy(p, "AWOF", 4);
    put32(p + 4, (uint32_t)len);
    p[8] = (unsigned char)o->kind;
    p[9] = p[10] = p[11] = 0;
    put32(p + 12, (uint32_t)o->count);
    put32(p + 16, (uint32_t)o->order_count);
    put64(p + 20, o->total);
    p += 28;
    size_t t = strlen(o->title);
    p[0] = (unsigned char)t;
    p[1] = (unsigned char)(t >> 8);
    memcpy(p + 2, o->title, t);
    p += 2 + t;
    for (int i = 0; i < o->count; i++) {
        size_t n = strlen(o->files[i].rel);
        p[0] = (unsigned char)n;
        p[1] = (unsigned char)(n >> 8);
        memcpy(p + 2, o->files[i].rel, n);
        put64(p + 2 + n, o->files[i].size);
        p += 2 + n + 8;
    }
    for (int i = 0; i < o->order_count; i++, p += 4)
        put32(p, (uint32_t)o->order[i]);
    *out_len = len;
    return buf;
}

bool share_offer_decode(ShareOffer *o, const unsigned char *data, size_t len)
{
    memset(o, 0, sizeof *o);
    if (len < 30 || memcmp(data, "AWOF", 4) != 0 || get32(data + 4) != len || data[8] > SHARE_KIND_PLAYLIST)
        return false;
    uint32_t count = get32(data + 12), order = get32(data + 16);
    if (count > SHARE_MAX_FILES || order > SHARE_MAX_FILES * 2)
        return false;
    const unsigned char *p = data + 28, *end = data + len;
    size_t t = (size_t)p[0] | (size_t)p[1] << 8;
    if (t >= SHARE_TITLE_MAX || (size_t)(end - p) < 2 + t)
        return false;
    char title[SHARE_TITLE_MAX];
    memcpy(title, p + 2, t);
    title[t] = '\0';
    share_offer_init(o, (ShareKind)data[8], title);
    p += 2 + t;
    for (uint32_t i = 0; i < count; i++) {
        if (end - p < 2)
            goto bad;
        size_t n = (size_t)p[0] | (size_t)p[1] << 8;
        if (n == 0 || n >= SHARE_PATH_MAX || (size_t)(end - p) < 2 + n + 8)
            goto bad;
        char rel[SHARE_PATH_MAX];
        memcpy(rel, p + 2, n);
        rel[n] = '\0';
        if (memchr(rel, '\0', n))
            goto bad;
        int before = o->count;
        if (add_entry(o, rel, NULL, get64(p + 2 + n)) != before)
            goto bad; /* a repeat, or out of memory */
        p += 2 + n + 8;
    }
    if ((size_t)(end - p) != 4u * order)
        goto bad;
    for (uint32_t i = 0; i < order; i++, p += 4) {
        uint32_t index = get32(p);
        if (index >= count)
            goto bad;
        share_offer_add_order(o, (int)index);
    }
    if (o->order_count != (int)order || o->total != get64(data + 20))
        goto bad;
    return true;
bad:
    share_offer_free(o);
    return false;
}

bool share_safe_path(char *out, size_t out_size, const char *rel)
{
    size_t o = 0;
    const char *p = rel;
    if (out_size == 0)
        return false;
    while (*p) {
        while (*p == '/' || *p == '\\')
            p++;
        const char *start = p;
        while (*p && *p != '/' && *p != '\\')
            p++;
        size_t n = (size_t)(p - start);
        if (n == 0 || (n == 1 && start[0] == '.'))
            continue;
        if (n == 2 && start[0] == '.' && start[1] == '.')
            return false; /* never out of the Music folder */
        /* No spaces or dots at the end of a name (the SD card drops them). */
        while (n > 0 && (start[n - 1] == ' ' || start[n - 1] == '.'))
            n--;
        if (n == 0)
            continue;
        if (o + (o ? 1 : 0) + n >= out_size)
            return false;
        if (o)
            out[o++] = '/';
        for (size_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)start[i];
            out[o++] = (c < 0x20 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
                        c == '|') ? '_' : (char)c;
        }
    }
    out[o] = '\0';
    return o > 0;
}

/* ---- Sender --------------------------------------------------------------------------------- */

static void sender_fail(ShareSender *s, ShareState state, const char *error)
{
    if (s->fp) {
        fclose(s->fp);
        s->fp = NULL;
    }
    s->state = state;
    s->progress.state = state;
    if (error)
        copy_text_cut(s->progress.error, sizeof s->progress.error, error);
}

bool share_sender_init(ShareSender *s, const ShareLink *link, ShareOffer *offer, uint32_t session, uint32_t now_ms)
{
    memset(s, 0, sizeof *s);
    s->link = *link;
    s->offer = offer;
    s->session = session ? session : 1;
    s->manifest = share_offer_encode(offer, &s->manifest_len);
    s->ring = malloc(SHARE_WINDOW_BYTES);
    s->skip = calloc((size_t)(offer->count > 0 ? offer->count : 1), sizeof *s->skip);
    if (!s->manifest || !s->ring || !s->skip) {
        share_sender_free(s);
        return false;
    }
    s->window = link->reliable ? WINDOW_MAX : WINDOW_START;
    s->threshold = WINDOW_MAX;
    s->end = s->manifest_len;
    s->last_progress = s->last_heard = now_ms;
    s->file = -1;
    s->state = SHARE_WAITING;
    s->progress.state = SHARE_WAITING;
    s->progress.files = offer->count;
    s->progress.total = offer->total;
    return true;
}

void share_sender_free(ShareSender *s)
{
    if (s->fp)
        fclose(s->fp);
    free(s->manifest);
    free(s->ring);
    free(s->skip);
    memset(s, 0, sizeof *s);
}

/* The next file to read, past those the receiver already has. False at the end. */
static bool sender_next_file(ShareSender *s)
{
    if (s->fp) {
        fclose(s->fp);
        s->fp = NULL;
    }
    while (++s->file < s->offer->count) {
        if (s->skip[s->file])
            continue;
        s->file_left = s->offer->files[s->file].size;
        if (s->file_left == 0)
            continue;
        s->fp = file_open_buffered(s->offer->files[s->file].src, "rb", FILE_BUFFER);
        if (!s->fp)
            s->short_read = true; /* gone since it was offered: zeros keep the stream in step */
        return true;
    }
    return false;
}

/* Reads `n` bytes of the stream at `filled` into `out`. */
static void sender_read(ShareSender *s, unsigned char *out, size_t n)
{
    while (n > 0) {
        if (s->filled < s->manifest_len) {
            size_t k = (size_t)(s->manifest_len - s->filled);
            if (k > n)
                k = n;
            memcpy(out, s->manifest + s->filled, k);
            out += k;
            n -= k;
            s->filled += k;
            continue;
        }
        if (s->file_left == 0 && !sender_next_file(s)) {
            memset(out, 0, n); /* can't happen: `end` counts exactly the files' bytes */
            s->filled += n;
            return;
        }
        size_t k = s->file_left < n ? (size_t)s->file_left : n;
        size_t got = s->fp ? fread(out, 1, k, s->fp) : 0;
        if (got < k) {
            memset(out + got, 0, k - got);
            s->short_read = true;
        }
        out += k;
        n -= k;
        s->filled += k;
        s->file_left -= k;
    }
}

/* Keeps the ring full up to `limit`. */
static void sender_fill(ShareSender *s, uint64_t limit)
{
    unsigned char chunk[4096];
    while (s->filled < limit && s->filled - s->base < SHARE_WINDOW_BYTES) {
        uint64_t room = SHARE_WINDOW_BYTES - (s->filled - s->base);
        uint64_t want = limit - s->filled;
        size_t n = (size_t)(want < room ? want : room);
        size_t at = (size_t)(s->filled & WINDOW_MASK);
        if (n > SHARE_WINDOW_BYTES - at)
            n = SHARE_WINDOW_BYTES - at; /* up to the ring's end */
        if (n > sizeof chunk)
            n = sizeof chunk;
        sender_read(s, chunk, n);
        memcpy(s->ring + at, chunk, n);
    }
}

static bool sender_send_from_ring(ShareSender *s, uint64_t offset, size_t n)
{
    unsigned char payload[PAYLOAD_MAX];
    size_t at = (size_t)(offset & WINDOW_MASK);
    size_t first = n < SHARE_WINDOW_BYTES - at ? n : SHARE_WINDOW_BYTES - at;
    memcpy(payload, s->ring + at, first);
    memcpy(payload + first, s->ring, n - first); /* past the ring's end: from its start */
    return send_packet(&s->link, PKT_DATA, s->session, offset, payload, n);
}

/* Sends the bytes from `from` to `to` again (they are still in the ring). */
static void sender_resend(ShareSender *s, uint64_t from, uint64_t to)
{
    while (from < to) {
        size_t n = (size_t)(to - from < PAYLOAD_MAX ? to - from : PAYLOAD_MAX);
        if (!sender_send_from_ring(s, from, n))
            return;
        from += n;
    }
}

/* Waiting this long without anything acknowledged means the packets in flight are lost. */
static uint32_t sender_timeout(const ShareSender *s)
{
    if (!s->rtt_ms)
        return 300u;
    uint32_t t = s->rtt_ms * 3u + 60u;
    return t < 150u ? 150u : t > 1500u ? 1500u : t;
}

/* How far it has got, worked out from what the receiver has acknowledged. */
static void sender_progress(ShareSender *s)
{
    ShareProgress *p = &s->progress;
    p->state = s->state;
    if (s->state == SHARE_WAITING || s->state == SHARE_OFFERING)
        return;
    uint64_t at = s->base > s->manifest_len ? s->base - s->manifest_len : 0;
    p->done = at;
    /* `base` only moves forward, so carry on from the last file counted. */
    int i = s->progress_file;
    uint64_t pos = s->progress_pos;
    for (; i < s->offer->count; i++) {
        if (s->skip[i])
            continue;
        uint64_t size = s->offer->files[i].size;
        if (!(pos + size <= at && (size > 0 || s->state == SHARE_DONE || pos < at)))
            break;
        pos += size;
    }
    if (i != s->progress_file || !p->current[0] || s->state == SHARE_DONE) {
        s->progress_file = i;
        s->progress_pos = pos;
        p->files_done = i; /* those before it, skipped or sent */
        if (i < s->offer->count)
            copy_text_cut(p->current, sizeof p->current, s->offer->files[i].rel);
        else
            p->current[0] = '\0';
    }
}

/*
 * The receiver holds the given ranges past `base`: resend the gaps between them (each once a round trip). Losing many
 * packets in one round trip means a buffer on the way overflowed: then the window shrinks (once a round trip). One or
 * two lost now and then is the radio's noise and doesn't slow things down.
 */
static void sender_repair(ShareSender *s, const unsigned char *list, int ranges, uint32_t now_ms)
{
    uint32_t wait = s->rtt_ms ? s->rtt_ms * 2u + 40u : 100u;
    if (s->repaired < s->base)
        s->repaired = s->base;
    /* The first gap was resent a while ago and is still missing: the resent packets were lost too. */
    uint64_t first_end = get64(list);
    if (s->repair_base != s->base) {
        s->repair_base = s->base; /* a new first gap: its wait starts now */
        s->repair_ms = now_ms;
    } else if (s->repaired > s->base && now_ms - s->repair_ms >= wait && first_end > s->base && first_end <= s->next) {
        sender_resend(s, s->base, first_end);
        s->repair_ms = now_ms;
        s->last_progress = now_ms;
    }
    uint64_t cursor = s->base, fresh = 0;
    for (int i = 0; i < ranges; i++) {
        uint64_t start = get64(list + i * 16), end = get64(list + i * 16 + 8);
        if (start < cursor || end <= start || end > s->next)
            break; /* out of order or stale */
        uint64_t from = cursor > s->repaired ? cursor : s->repaired;
        if (start > from) {
            sender_resend(s, from, start);
            if (from >= s->repaired_fresh) {
                fresh += start - from;
                s->repaired_fresh = start;
            }
            s->repaired = start;
            if (from == s->base) {
                s->repair_base = s->base;
                s->repair_ms = now_ms;
            }
        }
        cursor = end;
    }
    if (fresh == 0)
        return;
    s->last_progress = now_ms;
    s->probe_end = 0; /* an answer held up by the gap would time the round trip too long */
    if (s->base >= s->recover) {
        s->recover = s->next; /* a new round of losses */
        s->lost = 0;
        s->cut = false;
    }
    s->lost += fresh;
    if (!s->cut && s->lost > 2u * PAYLOAD_MAX) {
        s->threshold = s->window * 0.7f < WINDOW_MIN ? WINDOW_MIN : s->window * 0.7f;
        s->window = s->threshold;
        s->cut = true;
    }
}

void share_sender_step(ShareSender *s, uint32_t now_ms)
{
    unsigned char buf[SHARE_PACKET_MAX];
    int type;
    uint32_t session;
    uint64_t value;
    const unsigned char *payload;
    size_t len;
    for (int i = 0; i < 256 && next_packet(&s->link, buf, &type, &session, &value, &payload, &len); i++) {
        if (type == PKT_HELLO) {
            s->last_heard = now_ms;
            if (s->state == SHARE_WAITING) {
                s->state = SHARE_OFFERING;
                s->last_progress = now_ms;
            }
            continue;
        }
        if (session != s->session)
            continue;
        s->last_heard = now_ms;
        switch (type) {
        case PKT_ACK: {
            /* What the receiver holds past gaps: u64 bytes, u8 count, then (u64 start, u64 end) each. */
            s->held = len >= 9 ? get64(payload) : 0;
            int ranges = len >= 9 ? payload[8] : 0;
            if (ranges > ACK_RANGES || len < 9 + (size_t)ranges * 16)
                ranges = 0;
            if (value > s->base && value <= s->filled) {
                float packets = (float)(value - s->base) / (float)PAYLOAD_MAX;
                s->base = value;
                if (s->next < value)
                    s->next = value; /* after going back, the receiver turned out to have more */
                s->last_progress = now_ms;
                if (s->probe_end && value >= s->probe_end) {
                    uint32_t rtt = now_ms - s->probe_ms;
                    s->rtt_ms = s->rtt_ms ? (s->rtt_ms * 7u + rtt + 4u) / 8u : (rtt ? rtt : 1u);
                    s->probe_end = 0;
                }
                if (!s->link.reliable && !(s->cut && value < s->recover)) {
                    /*
                     * Doubling each round trip, then about one packet more each round trip. An ACK can cover a lot at
                     * once (a gap filled): it counts for a few packets at most, so the window never leaps.
                     */
                    if (packets > 4.0f)
                        packets = 4.0f;
                    s->window += s->window < s->threshold ? packets : packets / s->window;
                    if (s->window > WINDOW_MAX)
                        s->window = WINDOW_MAX;
                }
            }
            if (!s->link.reliable && ranges > 0 && s->state != SHARE_WAITING)
                sender_repair(s, payload + 9, ranges, now_ms);
            break;
        }
        case PKT_ACCEPT:
            if (s->state == SHARE_OFFERING) {
                uint64_t data = 0;
                for (int f = 0; f < s->offer->count; f++) {
                    size_t byte = (size_t)f / 8;
                    s->skip[f] = byte < len && (payload[byte] >> (f % 8) & 1);
                    if (!s->skip[f])
                        data += s->offer->files[f].size;
                }
                s->end = s->manifest_len + data;
                s->progress.total = data;
                s->state = SHARE_SENDING;
                s->last_progress = now_ms;
            }
            break;
        case PKT_DECLINE:
            if (s->state == SHARE_OFFERING)
                sender_fail(s, SHARE_DECLINED, NULL);
            break;
        case PKT_CANCEL:
            if (s->state == SHARE_OFFERING || s->state == SHARE_SENDING)
                sender_fail(s, SHARE_STOPPED, NULL);
            break;
        default:
            break;
        }
    }

    if (s->state == SHARE_SENDING && s->base >= s->end) {
        if (s->fp) {
            fclose(s->fp);
            s->fp = NULL;
        }
        s->state = SHARE_DONE;
    }
    if (s->state == SHARE_OFFERING || s->state == SHARE_SENDING) {
        if (now_ms - s->last_heard > SHARE_SILENCE_MS) {
            sender_fail(s, SHARE_FAILED, "The other 3DS stopped answering.");
        } else {
            uint64_t limit = s->state == SHARE_SENDING ? s->end : s->manifest_len;
            sender_fill(s, limit);
            /* Nothing acknowledged for a while: go back and send again from the first missing byte. */
            if (!s->link.reliable && s->next > s->base && now_ms - s->last_progress > sender_timeout(s)) {
                s->threshold = s->window * 0.5f < WINDOW_MIN ? WINDOW_MIN : s->window * 0.5f;
                s->window = WINDOW_MIN;
                s->recover = s->base; /* starting again: the window grows from here */
                s->cut = false;
                s->next = s->base;
                s->repaired = s->repaired_fresh = s->base;
                s->held = 0;
                s->probe_end = 0;
                s->last_progress = now_ms;
            }
            /* In flight: sent and not acknowledged, less what the receiver holds past a gap. */
            uint64_t ahead = (uint64_t)(s->window * (float)PAYLOAD_MAX) + (s->link.reliable ? 0 : s->held);
            for (int sent = 0; sent < SEND_BURST && s->next < s->filled && s->next - s->base < ahead; sent++) {
                size_t n = (size_t)(s->filled - s->next < PAYLOAD_MAX ? s->filled - s->next : PAYLOAD_MAX);
                if (!sender_send_from_ring(s, s->next, n))
                    break; /* the link is full: the rest next time */
                s->next += n;
                if (!s->probe_end && s->next > s->recover) {
                    s->probe_end = s->next;
                    s->probe_ms = now_ms;
                }
            }
            /* The offer is all there and acknowledged but no answer came: remind the receiver (an answer may be lost). */
            if (s->state == SHARE_OFFERING && s->base >= s->manifest_len && now_ms - s->last_progress > POKE_MS) {
                size_t n = s->manifest_len < PAYLOAD_MAX ? s->manifest_len : PAYLOAD_MAX;
                send_packet(&s->link, PKT_DATA, s->session, s->manifest_len - n, s->manifest + s->manifest_len - n, n);
                s->last_progress = now_ms;
            }
        }
    }
    sender_progress(s);
    if (s->link.flush)
        s->link.flush(s->link.context);
}

void share_sender_cancel(ShareSender *s)
{
    if (s->state == SHARE_DONE || s->state == SHARE_FAILED || s->state == SHARE_CANCELLED ||
        s->state == SHARE_DECLINED || s->state == SHARE_STOPPED)
        return;
    for (int i = 0; i < 3; i++)
        send_packet(&s->link, PKT_CANCEL, s->session, 0, NULL, 0);
    sender_fail(s, SHARE_CANCELLED, NULL);
    s->progress.state = SHARE_CANCELLED;
}

/* ---- Receiver ------------------------------------------------------------------------------- */

void share_receiver_init(ShareReceiver *r, const ShareLink *link, const char *music_root,
                         long long (*free_bytes)(void), uint32_t now_ms)
{
    memset(r, 0, sizeof *r);
    r->link = *link;
    r->music_root = music_root;
    r->free_bytes = free_bytes;
    r->state = SHARE_WAITING;
    r->progress.state = SHARE_WAITING;
    r->last_heard = now_ms;
    r->last_hello = now_ms - HELLO_MS;
    r->file = -1;
    if (!link->reliable)
        r->hold = malloc(SHARE_WINDOW_BYTES); /* without it, packets after a gap are dropped and sent again */
}

static void receiver_drop_part(ShareReceiver *r)
{
    if (r->fp) {
        fclose(r->fp);
        r->fp = NULL;
        remove(r->part);
    }
}

void share_receiver_free(ShareReceiver *r)
{
    receiver_drop_part(r);
    free(r->manifest);
    free(r->hold);
    free(r->skip);
    if (r->dest)
        for (int i = 0; i < r->offer.count; i++)
            free(r->dest[i]);
    free(r->dest);
    share_offer_free(&r->offer);
    memset(r, 0, sizeof *r);
}

static void receiver_fail(ShareReceiver *r, ShareState state, const char *error)
{
    receiver_drop_part(r);
    r->state = state;
    r->progress.state = state;
    if (error)
        copy_text_cut(r->progress.error, sizeof r->progress.error, error);
}

static bool file_size(const char *path, uint64_t *size)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return false;
    *size = (uint64_t)st.st_size;
    return true;
}

/* "Folder/Name (2).ext": the first of these not on the SD card yet. */
static char *unique_path(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(path, '.');
    size_t stem = dot && dot > (slash ? slash : path) + 1 ? (size_t)(dot - path) : strlen(path);
    size_t size = strlen(path) + 8;
    char *out = malloc(size);
    if (!out)
        return NULL;
    for (int n = 2; n < 1000; n++) {
        snprintf(out, size, "%.*s (%d)%s", (int)stem, path, n, path + stem);
        uint64_t ignored;
        if (!file_size(out, &ignored))
            return out;
    }
    free(out);
    return NULL;
}

static void receiver_send_accept(ShareReceiver *r, uint32_t now_ms);

bool share_receiver_accept(ShareReceiver *r, uint32_t now_ms)
{
    if (r->state != SHARE_OFFERED)
        return false;
    int count = r->offer.count;
    r->skip = calloc((size_t)(count > 0 ? count : 1), sizeof *r->skip);
    r->dest = calloc((size_t)(count > 0 ? count : 1), sizeof *r->dest);
    if (!r->skip || !r->dest) {
        receiver_fail(r, SHARE_FAILED, "Not enough memory to receive these files.");
        return false;
    }
    uint64_t need = 0;
    int skipped = 0;
    char safe[SHARE_PATH_MAX], path[SHARE_PATH_MAX + 300];
    for (int i = 0; i < count; i++) {
        const ShareFile *f = &r->offer.files[i];
        if (!share_safe_path(safe, sizeof safe, f->rel))
            snprintf(safe, sizeof safe, "Received/file %d", i + 1);
        snprintf(path, sizeof path, "%s/%s", r->music_root, safe);
        uint64_t size;
        if (file_size(path, &size)) {
            if (size == f->size) {
                r->skip[i] = true; /* already here */
                skipped++;
                r->dest[i] = dup_text(path);
            } else {
                r->dest[i] = unique_path(path); /* a different file by that name: keep both */
            }
        } else {
            r->dest[i] = dup_text(path);
        }
        if (!r->dest[i]) {
            receiver_fail(r, SHARE_FAILED, "Not enough memory to receive these files.");
            return false;
        }
        if (!r->skip[i])
            need += f->size;
    }
    long long free_space = r->free_bytes ? r->free_bytes() : -1;
    if (free_space >= 0 && need + 1024u * 1024u > (uint64_t)free_space) {
        double mb = (double)need / (1024.0 * 1024.0), have = (double)free_space / (1024.0 * 1024.0);
        snprintf(r->progress.error, sizeof r->progress.error,
                 T("Not enough room on the SD card: these need %.0f MB and %.0f MB is free."), mb + 0.5, have);
        free(r->skip);
        r->skip = NULL;
        for (int i = 0; i < count; i++)
            free(r->dest[i]);
        free(r->dest);
        r->dest = NULL;
        return false;
    }
    r->end = r->manifest_len + need;
    r->progress.total = need;
    r->progress.files_skipped = skipped;
    r->progress.files_done = skipped;
    r->progress.error[0] = '\0';
    r->state = SHARE_SENDING;
    r->progress.state = SHARE_SENDING;
    r->last_heard = now_ms;
    receiver_send_accept(r, now_ms);
    return true;
}

static void receiver_send_accept(ShareReceiver *r, uint32_t now_ms)
{
    unsigned char bits[SHARE_MAX_FILES / 8 + 1];
    size_t n = ((size_t)r->offer.count + 7) / 8;
    memset(bits, 0, sizeof bits);
    for (int i = 0; i < r->offer.count; i++)
        if (r->skip[i])
            bits[i / 8] |= (unsigned char)(1u << (i % 8));
    send_packet(&r->link, PKT_ACCEPT, r->session, 0, bits, n);
    r->last_accept = now_ms;
}

void share_receiver_decline(ShareReceiver *r)
{
    if (r->state != SHARE_OFFERED)
        return;
    for (int i = 0; i < 3; i++)
        send_packet(&r->link, PKT_DECLINE, r->session, 0, NULL, 0);
    receiver_fail(r, SHARE_DECLINED, NULL);
}

void share_receiver_cancel(ShareReceiver *r)
{
    if (r->state == SHARE_DONE || r->state == SHARE_FAILED || r->state == SHARE_CANCELLED ||
        r->state == SHARE_DECLINED || r->state == SHARE_STOPPED)
        return;
    for (int i = 0; i < 3; i++)
        send_packet(&r->link, PKT_CANCEL, r->session, 0, NULL, 0);
    receiver_fail(r, SHARE_CANCELLED, NULL);
}

const char *share_receiver_path(const ShareReceiver *r, int index)
{
    return r->dest && index >= 0 && index < r->offer.count ? r->dest[index] : NULL;
}

/* Finishes the file being written; false if it couldn't be kept. */
static bool receiver_close_file(ShareReceiver *r)
{
    if (!r->fp)
        return true;
    bool ok = fclose(r->fp) == 0;
    r->fp = NULL;
    if (ok && rename(r->part, r->dest[r->file]) != 0)
        ok = false;
    if (!ok)
        remove(r->part);
    r->progress.files_done++;
    return ok;
}

/* Opens the next file to write (empty ones are made at once). False on an SD card error. */
static bool receiver_next_file(ShareReceiver *r)
{
    while (++r->file < r->offer.count) {
        if (r->skip[r->file])
            continue;
        const char *dest = r->dest[r->file];
        snprintf(r->part, sizeof r->part, "%s.part", dest);
        path_make_parent_folders(r->part);
        r->fp = file_open_buffered(r->part, "wb", FILE_BUFFER);
        if (!r->fp) {
            char msg[320];
            const char *name = strrchr(dest, '/');
            snprintf(msg, sizeof msg, T("Couldn't write \"%s\" on the SD card."), name ? name + 1 : dest);
            receiver_fail(r, SHARE_FAILED, msg);
            return false;
        }
        copy_text_cut(r->progress.current, sizeof r->progress.current, r->offer.files[r->file].rel);
        r->file_left = r->offer.files[r->file].size;
        if (r->file_left > 0)
            return true;
        if (!receiver_close_file(r)) {
            receiver_fail(r, SHARE_FAILED, "Couldn't write on the SD card.");
            return false;
        }
    }
    return true;
}

/* Bytes that arrived in order. */
static void receiver_take(ShareReceiver *r, const unsigned char *data, size_t n)
{
    /* The offer first. */
    if (r->got < r->manifest_len || r->state == SHARE_WAITING) {
        if (r->manifest_len + n > r->manifest_cap) {
            size_t cap = r->manifest_cap ? r->manifest_cap * 2 : 4096;
            while (cap < r->manifest_len + n)
                cap *= 2;
            unsigned char *grown = realloc(r->manifest, cap);
            if (!grown) {
                receiver_fail(r, SHARE_FAILED, "Not enough memory for the list of files.");
                return;
            }
            r->manifest = grown;
            r->manifest_cap = cap;
        }
        memcpy(r->manifest + r->manifest_len, data, n);
        r->manifest_len += n;
        r->got += n;
        if (r->manifest_len >= 8) {
            uint32_t want = get32(r->manifest + 4);
            if (memcmp(r->manifest, "AWOF", 4) != 0 || want < 30 || want > MANIFEST_MAX ||
                r->manifest_len > want) {
                receiver_fail(r, SHARE_FAILED, "The other 3DS sent something this app can't read.");
                return;
            }
            if (r->manifest_len == want) {
                if (!share_offer_decode(&r->offer, r->manifest, r->manifest_len)) {
                    receiver_fail(r, SHARE_FAILED, "The other 3DS sent something this app can't read.");
                    return;
                }
                r->state = SHARE_OFFERED;
                r->progress.state = SHARE_OFFERED;
                r->progress.files = r->offer.count;
                r->progress.total = r->offer.total;
            }
        }
        return;
    }
    /* Then the files. */
    while (n > 0 && r->state == SHARE_SENDING) {
        if (r->file_left == 0) {
            if (!receiver_close_file(r)) {
                receiver_fail(r, SHARE_FAILED, "Couldn't write on the SD card.");
                return;
            }
            if (!receiver_next_file(r))
                return;
            if (r->file >= r->offer.count)
                return; /* more bytes than the files: ignored */
        }
        size_t k = r->file_left < n ? (size_t)r->file_left : n;
        if (fwrite(data, 1, k, r->fp) != k) {
            receiver_fail(r, SHARE_FAILED, "Couldn't write on the SD card (is it full?).");
            return;
        }
        data += k;
        n -= k;
        r->file_left -= k;
        r->got += k;
    }
}

/* Keeps bytes that arrived past a gap (those already kept, or too far ahead, are left out). */
static void receiver_hold(ShareReceiver *r, uint64_t at, const unsigned char *data, size_t n)
{
    if (!r->hold || at + n > r->got + SHARE_WINDOW_BYTES)
        return;
    uint64_t end = at + n;
    /* Where it goes in the list: ranges are in order and apart; this one may join some. */
    int i = 0;
    while (i < r->held_count && r->held[i].end < at)
        i++;
    int j = i;
    uint64_t start = at, stop = end;
    while (j < r->held_count && r->held[j].start <= end) {
        if (r->held[j].start < start)
            start = r->held[j].start;
        if (r->held[j].end > stop)
            stop = r->held[j].end;
        j++;
    }
    if (j == i && r->held_count >= SHARE_HOLD_RANGES)
        return; /* too many gaps: this one will be sent again */
    size_t pos = (size_t)(at & WINDOW_MASK);
    size_t first = n < SHARE_WINDOW_BYTES - pos ? n : SHARE_WINDOW_BYTES - pos;
    memcpy(r->hold + pos, data, first);
    memcpy(r->hold, data + first, n - first);
    /* Ranges i..j-1 become one. */
    int removed = j - i;
    if (removed == 0) {
        memmove(&r->held[i + 1], &r->held[i], (size_t)(r->held_count - i) * sizeof r->held[0]);
        r->held_count++;
    } else if (removed > 1) {
        memmove(&r->held[i + 1], &r->held[j], (size_t)(r->held_count - j) * sizeof r->held[0]);
        r->held_count -= removed - 1;
    }
    r->held[i].start = start;
    r->held[i].end = stop;
}

/* Takes kept bytes that now follow on from what was received in order. */
static void receiver_take_held(ShareReceiver *r)
{
    while (r->held_count > 0 && r->held[0].start <= r->got &&
           (r->state == SHARE_WAITING || r->state == SHARE_SENDING)) {
        uint64_t end = r->held[0].end;
        memmove(&r->held[0], &r->held[1], (size_t)(r->held_count - 1) * sizeof r->held[0]);
        r->held_count--;
        while (r->got < end && (r->state == SHARE_WAITING || r->state == SHARE_SENDING)) {
            size_t at = (size_t)(r->got & WINDOW_MASK);
            uint64_t left = end - r->got;
            size_t n = SHARE_WINDOW_BYTES - at;
            if (n > left)
                n = (size_t)left;
            uint64_t before = r->got;
            receiver_take(r, r->hold + at, n);
            if (r->got == before)
                return; /* the offer is complete: the rest waits for the answer */
        }
    }
}

void share_receiver_step(ShareReceiver *r, uint32_t now_ms)
{
    if (r->state == SHARE_WAITING && r->got == 0 && now_ms - r->last_hello >= HELLO_MS) {
        send_packet(&r->link, PKT_HELLO, 0, 0, NULL, 0);
        r->last_hello = now_ms;
    }
    unsigned char buf[SHARE_PACKET_MAX];
    int type;
    uint32_t session;
    uint64_t value;
    const unsigned char *payload;
    size_t len;
    bool active = r->state == SHARE_WAITING || r->state == SHARE_OFFERED || r->state == SHARE_SENDING ||
                  r->state == SHARE_DONE;
    for (int i = 0; i < 256 && active && next_packet(&r->link, buf, &type, &session, &value, &payload, &len); i++) {
        if (!r->have_session && type == PKT_DATA) {
            r->session = session;
            r->have_session = true;
        }
        if (!r->have_session || session != r->session)
            continue;
        r->last_heard = now_ms;
        if (type == PKT_CANCEL) {
            if (r->state != SHARE_DONE)
                receiver_fail(r, SHARE_STOPPED, NULL);
            break;
        }
        if (type != PKT_DATA || len == 0)
            continue;
        bool taking = r->state == SHARE_WAITING || r->state == SHARE_SENDING;
        if (value + len <= r->manifest_len && value < r->got &&
            (r->state == SHARE_SENDING || r->state == SHARE_DONE) && now_ms - r->last_accept >= 100u) {
            receiver_send_accept(r, now_ms); /* the sender is still waiting for the answer: it was lost */
        } else if (value <= r->got && value + len > r->got) {
            if (taking) {
                size_t skip = (size_t)(r->got - value);
                uint64_t before = r->got;
                receiver_take(r, payload + skip, len - skip);
                receiver_take_held(r);
                r->unacked += r->got - before;
            }
        } else if (value > r->got) {
            if (taking)
                receiver_hold(r, value, payload, len);
            r->ack_now = true; /* a gap: say so */
        } else {
            r->ack_now = true; /* a repeat: the sender doesn't know how far we are */
        }
        active = r->state == SHARE_WAITING || r->state == SHARE_OFFERED || r->state == SHARE_SENDING ||
                 r->state == SHARE_DONE;
    }

    if (r->state == SHARE_SENDING) {
        if (r->got >= r->end) {
            /* All here: close the last file (and make any empty ones after it). */
            if (!receiver_close_file(r)) {
                receiver_fail(r, SHARE_FAILED, "Couldn't write on the SD card.");
            } else {
                /* Only empty files can be left: receiver_next_file makes them and stops at one with bytes. */
                if (r->file < r->offer.count && receiver_next_file(r) && r->file < r->offer.count)
                    receiver_fail(r, SHARE_FAILED, "The other 3DS sent less than it offered.");
                if (r->state == SHARE_SENDING) {
                    r->state = SHARE_DONE;
                    r->progress.state = SHARE_DONE;
                    r->progress.current[0] = '\0';
                    r->ack_now = true;
                }
            }
        } else if (r->got == r->manifest_len && now_ms - r->last_accept >= KEEPALIVE_MS) {
            receiver_send_accept(r, now_ms); /* until the files start coming */
        }
    }
    bool talking = r->state == SHARE_OFFERED || r->state == SHARE_SENDING || r->state == SHARE_DONE ||
                   (r->state == SHARE_WAITING && r->have_session);
    uint32_t since = now_ms - r->last_ack_sent;
    bool due = since >= KEEPALIVE_MS || r->unacked >= ACK_BYTES || (r->unacked > 0 && since >= ACK_DELAY_MS) ||
               (r->ack_now && (r->held_count == 0 || since >= GAP_ACK_MS)) ||
               (r->got == r->manifest_len && r->unacked > 0); /* the whole offer: answer at once */
    if (talking && due) {
        unsigned char info[9 + ACK_RANGES * 16];
        uint64_t held = 0;
        int count = r->held_count < ACK_RANGES ? r->held_count : ACK_RANGES;
        for (int i = 0; i < r->held_count; i++)
            held += r->held[i].end - r->held[i].start;
        put64(info, held);
        info[8] = (unsigned char)count;
        for (int i = 0; i < count; i++) {
            put64(info + 9 + i * 16, r->held[i].start);
            put64(info + 9 + i * 16 + 8, r->held[i].end);
        }
        send_packet(&r->link, PKT_ACK, r->session, r->got, info, 9 + (size_t)count * 16);
        r->ack_now = false;
        r->unacked = 0;
        r->last_ack_sent = now_ms;
    }
    if ((r->state == SHARE_WAITING || r->state == SHARE_SENDING) && now_ms - r->last_heard > SHARE_SILENCE_MS)
        receiver_fail(r, SHARE_FAILED, "The other 3DS stopped answering.");
    if (r->state == SHARE_SENDING || r->state == SHARE_DONE)
        r->progress.done = r->got > r->manifest_len ? r->got - r->manifest_len : 0;
    if (r->link.flush)
        r->link.flush(r->link.context);
}
