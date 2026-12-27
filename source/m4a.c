#include "m4a.h"

#ifdef HAVE_AAC

#include <stdlib.h>
#include <string.h>

#include "mp4.h"
#include <aacdecoder_lib.h>

#define PCM_MAX    (2048 * 8) /* samples: the decoder wants room for every channel before mixing down */
#define PACKET_MAX (64 * 1024)
#define PREROLL    3          /* packets decoded before the place sought, for the decoder to settle */

struct M4a {
    Mp4               mp4;
    HANDLE_AACDECODER decoder;
    unsigned char    *packet;
    uint32_t          next;       /* the next packet to decode */
    bool              restart;    /* a jump: the decoder forgets what came before */
    unsigned          channels;
    uint32_t          frame;      /* frames in a packet, once decoded */
    uint64_t          first;      /* the song within all that is decoded, in frames */
    uint64_t          last;
    uint64_t          wanted;     /* frames before this are thrown away */
    int               pcm_at, pcm_count; /* in frames */
    INT_PCM           pcm[PCM_MAX];
};

/* Decodes the next packet into a->pcm: false when it can't (what is in a->pcm is then of no use). */
static bool decode_packet(M4a *a)
{
    size_t size = mp4_read_packet(&a->mp4, a->next, a->packet, PACKET_MAX);
    if (size == 0)
        return false;
    UINT flags = 0;
    if (a->restart) {
        aacDecoder_SetParam(a->decoder, AAC_TPDEC_CLEAR_BUFFER, 1);
        flags = AACDEC_INTR | AACDEC_CLRHIST;
        a->restart = false;
    }
    UCHAR *data = a->packet;
    UINT length = (UINT)size, left = length;
    if (aacDecoder_Fill(a->decoder, &data, &length, &left) != AAC_DEC_OK)
        return false;
    if (aacDecoder_DecodeFrame(a->decoder, a->pcm, PCM_MAX, flags) != AAC_DEC_OK) {
        a->restart = true; /* nothing of a damaged packet is left for the next one */
        return false;
    }
    const CStreamInfo *s = aacDecoder_GetStreamInfo(a->decoder);
    return s && s->frameSize > 0 && s->numChannels > 0 &&
           (!a->frame || ((uint32_t)s->frameSize == a->frame && (unsigned)s->numChannels == a->channels));
}

M4a *m4a_open(FILE *f, DecoderInfo *info, DecoderError *error)
{
    *error = DECODER_ERR_MEMORY;
    M4a *a = calloc(1, sizeof *a);
    if (!a)
        return NULL;
    Mp4Result r = mp4_open(&a->mp4, f);
    if (r != MP4_OK || !a->mp4.aac) {
        *error = r == MP4_NO_MEMORY ? DECODER_ERR_MEMORY : (r == MP4_OK ? DECODER_ERR_CODEC : DECODER_ERR_FORMAT);
        m4a_close(a);
        return NULL;
    }
    a->packet = malloc(PACKET_MAX);
    a->decoder = aacDecoder_Open(TT_MP4_RAW, 1);
    if (!a->packet || !a->decoder) {
        m4a_close(a);
        return NULL;
    }
    UCHAR *config = a->mp4.config;
    UINT config_size = (UINT)a->mp4.config_size;
    if (aacDecoder_ConfigRaw(a->decoder, &config, &config_size) != AAC_DEC_OK) {
        *error = DECODER_ERR_CODEC;
        m4a_close(a);
        return NULL;
    }
    aacDecoder_SetParam(a->decoder, AAC_CONCEAL_METHOD, 1);     /* the usual one delays everything by a packet */
    aacDecoder_SetParam(a->decoder, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);
    /* Surround mixed down to two channels can pass full level, so the decoder's limiter holds it there. For the
       rest it would only cost time. */
    const CStreamInfo *stream = aacDecoder_GetStreamInfo(a->decoder);
    bool surround = stream && stream->channelConfig != 1 && stream->channelConfig != 2;
    aacDecoder_SetParam(a->decoder, AAC_PCM_LIMITER_ENABLE, surround ? 1 : 0);
    aacDecoder_SetParam(a->decoder, AAC_DRC_REFERENCE_LEVEL, -1); /* as loud as it was made: Even volume does that */

    /* Only decoding tells the real rate and channels (HE-AAC doubles them): try the first few packets. */
    uint32_t delay = 0; /* frames the limiter holds back */
    for (uint32_t i = 0; i < 8 && !a->frame; i++) {
        a->next = i;
        if (!decode_packet(a))
            continue;
        const CStreamInfo *s = aacDecoder_GetStreamInfo(a->decoder);
        if (s->numChannels > 2 || s->sampleRate <= 0 || s->frameSize * s->numChannels > PCM_MAX)
            break;
        a->channels = (unsigned)s->numChannels;
        a->frame = (uint32_t)s->frameSize;
        info->sample_rate = (unsigned)s->sampleRate;
        delay = surround ? s->outputDelay : 0;
    }
    if (!a->frame) {
        *error = DECODER_ERR_FORMAT;
        m4a_close(a);
        return NULL;
    }

    uint64_t all = (uint64_t)a->mp4.packets * a->frame;
    a->first = a->mp4.skip * info->sample_rate / a->mp4.timescale + delay;
    if (a->first > all)
        a->first = 0;
    a->last = a->mp4.length ? a->first + a->mp4.length * info->sample_rate / a->mp4.timescale : all;
    if (a->last > all)
        a->last = all;
    info->channels = a->channels;
    info->total_frames = a->last - a->first;
    m4a_seek(a, 0);
    *error = DECODER_OK;
    return a;
}

/* The next packet with something to hear. */
static bool fill(M4a *a)
{
    while (a->next < a->mp4.packets) {
        uint64_t start = (uint64_t)a->next * a->frame;
        if (start >= a->last)
            return false;
        if (!decode_packet(a)) /* damaged: silence, so the rest stays in its place */
            memset(a->pcm, 0, (size_t)a->frame * a->channels * sizeof *a->pcm);
        a->next++;
        a->pcm_at = a->wanted > start ? (int)(a->wanted - start < a->frame ? a->wanted - start : a->frame) : 0;
        a->pcm_count = a->last - start < a->frame ? (int)(a->last - start) : (int)a->frame;
        if (a->pcm_at < a->pcm_count)
            return true;
    }
    return false;
}

size_t m4a_read(M4a *a, int16_t *out, size_t frames)
{
    size_t done = 0;
    while (done < frames) {
        if (a->pcm_at >= a->pcm_count && !fill(a))
            break;
        size_t n = (size_t)(a->pcm_count - a->pcm_at);
        if (n > frames - done)
            n = frames - done;
        memcpy(out + done * a->channels, a->pcm + (size_t)a->pcm_at * a->channels, n * a->channels * sizeof *out);
        a->pcm_at += (int)n;
        done += n;
    }
    return done;
}

bool m4a_seek(M4a *a, uint64_t frame)
{
    a->wanted = a->first + frame;
    if (a->wanted > a->last)
        a->wanted = a->last;
    uint32_t packet = (uint32_t)(a->wanted / a->frame);
    a->next = packet > PREROLL ? packet - PREROLL : 0;
    a->restart = true;
    a->pcm_at = a->pcm_count = 0;
    return true;
}

void m4a_close(M4a *a)
{
    if (!a)
        return;
    if (a->decoder)
        aacDecoder_Close(a->decoder);
    mp4_close(&a->mp4);
    free(a->packet);
    free(a);
}

#endif
