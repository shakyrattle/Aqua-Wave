#ifndef OGGOPUS_H
#define OGGOPUS_H

/*
 * Opus songs (.opus, or .ogg with Opus inside): reads the Ogg pages and hands
 * the packets to libopus. Output is 48 kHz, 16-bit, one or two channels
 * (surround files give their front left and right).
 *
 * Portable, unit-tested on the host. Only built when libopus is there
 * (HAVE_OPUS in the Makefile).
 */

#ifdef HAVE_OPUS

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "decoder.h"

typedef struct OggOpus OggOpus;

/* The file stays the caller's; it is read until oggopus_close. */
OggOpus    *oggopus_open(FILE *f, DecoderInfo *info, DecoderError *error);
size_t      oggopus_read(OggOpus *o, int16_t *out, size_t frames);
bool        oggopus_seek(OggOpus *o, uint64_t frame); /* exact */
void        oggopus_close(OggOpus *o);

#endif
#endif
