#include "oggopus.h"

#ifdef HAVE_OPUS

#include <opus_multistream.h>
#include <stdlib.h>
#include <string.h>

#define RATE        48000
#define MAX_FRAME   5760            /* a packet is at most 120 ms */
#define PREROLL     3840            /* decode this much before the place sought: 80 ms, for the decoder to settle */
#define MAX_PACKET  (128 * 1024)
#define NO_GRANULE  (-1)            /* no packet ends on this page */

typedef struct {
    long          offset, size;     /* in the file */
    int64_t       granule;
    uint32_t      serial;
    bool          continued;
    int           segment_count;
    unsigned char segments[255];
} Page;

struct OggOpus {
    FILE         *file;
    OpusMSDecoder *decoder;
    unsigned      channels;
    uint32_t      serial;
    long          data_start;       /* the first page with sound */
    long          file_size;
    int64_t       start;            /* granule position where the first packet starts */
    int64_t       first;            /* and of the song's first sound */
    int64_t       last;             /* and just after its last */

    Page          page;             /* being read */
    int           segment;
    unsigned char *packet;
    size_t        packet_len;
    bool          packet_broken;    /* its start was missing: thrown away when it ends */
    bool          ended;

    int16_t       pcm[MAX_FRAME * 2];
    int           pcm_at, pcm_count;
    int64_t       position;         /* granule position of the next packet's first sample */
    int64_t       wanted;           /* samples before this are thrown away */
};

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

/* ---- Pages --------------------------------------------------------------------------------- */

/* Reads the page header at `offset`, leaving the file at its data. */
static bool read_page(FILE *f, long offset, Page *page)
{
    unsigned char h[27];
    if (offset < 0 || fseek(f, offset, SEEK_SET) != 0 || fread(h, 1, 27, f) != 27 || memcmp(h, "OggS", 4) != 0 ||
        h[4] != 0)
        return false;
    page->offset = offset;
    page->continued = (h[5] & 1) != 0;
    page->granule = (int64_t)((uint64_t)le32(h + 10) << 32 | le32(h + 6));
    page->serial = le32(h + 14);
    page->segment_count = h[26];
    if (fread(page->segments, 1, (size_t)page->segment_count, f) != (size_t)page->segment_count)
        return false;
    page->size = 27 + page->segment_count;
    for (int i = 0; i < page->segment_count; i++)
        page->size += page->segments[i];
    return true;
}

/* The first page of the song starting in [from, to) on which a packet ends. */
static bool find_page(OggOpus *o, long from, long to, Page *page)
{
    unsigned char buf[4096 + 3];
    while (from < to) {
        if (read_page(o->file, from, page)) {
            if (page->serial == o->serial && page->granule != NO_GRANULE)
                return true;
            from += page->size;
            continue;
        }
        /* Not at a page: look for the next one. */
        if (fseek(o->file, from, SEEK_SET) != 0)
            return false;
        size_t n = fread(buf, 1, sizeof buf, o->file);
        if (n < 4)
            return false;
        size_t i = 1;
        while (i + 4 <= n && memcmp(buf + i, "OggS", 4) != 0)
            i++;
        from += (long)i;
    }
    return false;
}

static int64_t last_granule(OggOpus *o)
{
    /* From the end, in growing steps: pages are at most 64 KB. */
    for (long back = 16 * 1024;; back *= 4) {
        long from = o->file_size > back ? o->file_size - back : 0;
        if (from < o->data_start)
            from = o->data_start;
        Page page;
        int64_t last = NO_GRANULE;
        long at = from;
        while (find_page(o, at, o->file_size, &page)) {
            last = page.granule;
            at = page.offset + page.size;
        }
        if (last != NO_GRANULE || from == o->data_start)
            return last;
    }
}

/* ---- Packets ------------------------------------------------------------------------------- */

static void start_page(OggOpus *o)
{
    o->segment = 0;
    if (!o->page.continued) {
        o->packet_len = 0;
        o->packet_broken = false;
    } else if (o->packet_len == 0) {
        o->packet_broken = true; /* the rest of a packet we don't have the start of */
    }
}

/* The next whole packet of the song, in o->packet. */
static bool next_packet(OggOpus *o)
{
    if (o->ended)
        return false;
    for (;;) {
        if (o->segment >= o->page.segment_count) {
            long next = o->page.offset + o->page.size;
            Page page;
            do {
                if (!read_page(o->file, next, &page) && !find_page(o, next, o->file_size, &page)) {
                    o->ended = true;
                    return false;
                }
                if (fseek(o->file, page.offset + 27 + page.segment_count, SEEK_SET) != 0) {
                    o->ended = true;
                    return false;
                }
                next = page.offset + page.size;
            } while (page.serial != o->serial);
            o->page = page;
            start_page(o);
            continue;
        }
        size_t len = o->page.segments[o->segment++];
        if (o->packet_len + len > MAX_PACKET) {
            o->packet_broken = true;
            if (fseek(o->file, (long)len, SEEK_CUR) != 0) {
                o->ended = true;
                return false;
            }
        } else if (fread(o->packet + o->packet_len, 1, len, o->file) != len) {
            o->ended = true;
            return false;
        } else {
            o->packet_len += len;
        }
        if (len == 255)
            continue;
        if (!o->packet_broken && o->packet_len > 0)
            return true;
        o->packet_len = 0;
        o->packet_broken = false;
    }
}

/* Decodes the next packet into o->pcm. */
static bool decode_next(OggOpus *o)
{
    while (next_packet(o)) {
        int length = opus_packet_get_nb_samples(o->packet, (opus_int32)o->packet_len, RATE);
        int n = opus_multistream_decode(o->decoder, o->packet, (opus_int32)o->packet_len, o->pcm, MAX_FRAME, 0);
        o->packet_len = 0;
        if (n <= 0) {
            /* A damaged packet: silence for as long as it says it is, so the rest stays in place. */
            if (length <= 0 || length > MAX_FRAME)
                continue;
            n = length;
            memset(o->pcm, 0, (size_t)n * o->channels * sizeof *o->pcm);
        }
        int64_t start = o->position;
        o->position += n;
        o->pcm_at = 0;
        o->pcm_count = n;
        if (start < o->wanted)
            o->pcm_at = o->wanted - start < n ? (int)(o->wanted - start) : n;
        if (o->last != NO_GRANULE && o->position > o->last)
            o->pcm_count = o->last > start ? (int)(o->last - start) : 0; /* the padding after the end */
        if (o->pcm_at < o->pcm_count)
            return true;
        if (o->last != NO_GRANULE && o->position >= o->last)
            return false;
    }
    return false;
}

/* ---- Public interface -------------------------------------------------------------------------- */

static bool go_to_start(OggOpus *o)
{
    if (!read_page(o->file, o->data_start, &o->page))
        return false;
    o->packet_len = 0;
    o->packet_broken = false;
    o->ended = false;
    start_page(o);
    o->pcm_at = o->pcm_count = 0;
    opus_multistream_decoder_ctl(o->decoder, OPUS_RESET_STATE);
    return true;
}

OggOpus *oggopus_open(FILE *f, DecoderInfo *info, DecoderError *error)
{
    *error = DECODER_ERR_FORMAT;
    OggOpus *o = calloc(1, sizeof *o);
    if (o)
        o->packet = malloc(MAX_PACKET);
    if (!o || !o->packet) {
        *error = DECODER_ERR_MEMORY;
        oggopus_close(o);
        return NULL;
    }
    o->file = f;
    o->last = NO_GRANULE;
    if (fseek(f, 0, SEEK_END) != 0 || (o->file_size = ftell(f)) <= 0 || !read_page(f, 0, &o->page)) {
        oggopus_close(o);
        return NULL;
    }
    o->serial = o->page.serial;

    /* "OpusHead": channels, how much to skip at the start, and the gain. */
    if (!next_packet(o) || o->packet_len < 19 || memcmp(o->packet, "OpusHead", 8) != 0 || o->packet[8] > 15) {
        oggopus_close(o);
        return NULL;
    }
    const unsigned char *h = o->packet;
    int channels = h[9], family = h[18];
    int preskip = h[10] | h[11] << 8;
    int gain = (int16_t)(h[16] | h[17] << 8);
    int streams = 1, coupled = channels == 2;
    unsigned char mapping[2] = { 0, 1 };
    if (family != 0) {
        /* Surround, in Vorbis's order: the front right is after the centre with 3 channels, or 5 and up. */
        if (channels < 1 || o->packet_len < 21 + (size_t)channels) {
            oggopus_close(o);
            return NULL;
        }
        streams = h[19];
        coupled = h[20];
        int right = channels == 3 || channels >= 5 ? 2 : (channels > 1 ? 1 : 0);
        mapping[0] = h[21];
        mapping[1] = h[21 + right];
    }
    if (channels < 1 || (family == 0 && channels > 2) || family > 1) {
        *error = DECODER_ERR_CODEC;
        oggopus_close(o);
        return NULL;
    }
    o->channels = channels > 1 ? 2 : 1;
    int err = OPUS_OK;
    o->decoder = opus_multistream_decoder_create(RATE, (int)o->channels, streams, coupled, mapping, &err);
    if (!o->decoder) {
        *error = err == OPUS_ALLOC_FAIL ? DECODER_ERR_MEMORY : DECODER_ERR_FORMAT;
        oggopus_close(o);
        return NULL;
    }
    opus_multistream_decoder_ctl(o->decoder, OPUS_SET_GAIN(gain));
    o->packet_len = 0;

    /* Past the comments, which end their page: the sound starts on the next one. */
    if (!next_packet(o)) {
        oggopus_close(o);
        return NULL;
    }
    o->packet_len = 0;
    o->data_start = o->page.offset + o->page.size;
    Page page;
    if (!find_page(o, o->data_start, o->file_size, &page) || !go_to_start(o)) {
        oggopus_close(o);
        return NULL;
    }

    /* A song cut out of a longer one doesn't start at 0: count back from the first page's end. */
    long first_end = page.offset + page.size;
    int64_t length = 0;
    while (next_packet(o) && o->page.offset < first_end) {
        int n = opus_packet_get_nb_samples(o->packet, (opus_int32)o->packet_len, RATE);
        length += n > 0 ? n : 0;
        o->packet_len = 0;
    }
    o->last = last_granule(o);
    int64_t start = page.granule - length;
    if (start < 0 || o->last == page.granule)
        start = 0; /* the only page may end early, to cut off the padding */
    o->start = start;
    o->first = start + preskip;
    if (o->last < o->first)
        o->last = o->first;

    if (!go_to_start(o)) {
        oggopus_close(o);
        return NULL;
    }
    o->position = start;
    o->wanted = o->first;
    info->channels = o->channels;
    info->sample_rate = RATE;
    info->total_frames = (uint64_t)(o->last - o->first);
    *error = DECODER_OK;
    return o;
}

size_t oggopus_read(OggOpus *o, int16_t *out, size_t frames)
{
    size_t done = 0;
    while (done < frames) {
        if (o->pcm_at >= o->pcm_count && !decode_next(o))
            break;
        size_t n = (size_t)(o->pcm_count - o->pcm_at);
        if (n > frames - done)
            n = frames - done;
        memcpy(out + done * o->channels, o->pcm + (size_t)o->pcm_at * o->channels, n * o->channels * sizeof *out);
        o->pcm_at += (int)n;
        done += n;
    }
    return done;
}

bool oggopus_seek(OggOpus *o, uint64_t frame)
{
    int64_t target = o->first + (int64_t)frame;
    if (target > o->last)
        target = o->last;
    int64_t from = target - PREROLL;

    /* Halve the file until the last page ending before `from` is found: the next one follows it. */
    long lo = o->data_start, hi = o->file_size;
    Page page, best = { 0 };
    bool found = false;
    while (lo < hi) {
        long mid = hi - lo > 32 * 1024 ? lo + (hi - lo) / 2 : lo; /* close: page by page */
        if (find_page(o, mid, hi, &page) && page.granule <= from) {
            best = page;
            found = true;
            lo = page.offset + page.size;
        } else if (mid == lo) {
            break;
        } else {
            hi = mid;
        }
    }
    if (!found) {
        if (!go_to_start(o))
            return false;
        o->position = o->start;
        o->wanted = target;
        return true;
    }

    /* That page's own packets are over, but the last may go on: keep its beginning. */
    if (!read_page(o->file, best.offset, &o->page))
        return false;
    int last_end = -1;
    long skip = 0, sum = 0;
    for (int i = 0; i < o->page.segment_count; i++) {
        sum += o->page.segments[i];
        if (o->page.segments[i] < 255) {
            last_end = i;
            skip = sum;
        }
    }
    if (fseek(o->file, skip, SEEK_CUR) != 0)
        return false;
    o->segment = last_end + 1;
    o->packet_len = 0;
    o->packet_broken = false;
    o->ended = false;
    o->pcm_at = o->pcm_count = 0;
    opus_multistream_decoder_ctl(o->decoder, OPUS_RESET_STATE);
    o->position = o->page.granule;
    o->wanted = target;
    return true;
}

void oggopus_close(OggOpus *o)
{
    if (!o)
        return;
    if (o->decoder)
        opus_multistream_decoder_destroy(o->decoder);
    free(o->packet);
    free(o);
}

#endif
