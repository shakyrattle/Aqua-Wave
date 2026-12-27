#ifndef M4A_H
#define M4A_H

/*
 * AAC songs in .m4a files: mp4.c finds the packets and Fraunhofer's FDK AAC
 * decodes them (LC, HE-AAC and HE-AAC v2). Output is 16-bit, one or two
 * channels (surround is mixed down to two).
 *
 * Portable, unit-tested on the host. Only built with the decoder in
 * third_party/fdk-aac (HAVE_AAC in the Makefile).
 */

#ifdef HAVE_AAC

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "decoder.h"

typedef struct M4a M4a;

/* The file stays the caller's; it is read until m4a_close. Apple Lossless gives DECODER_ERR_CODEC. */
M4a   *m4a_open(FILE *f, DecoderInfo *info, DecoderError *error);
size_t m4a_read(M4a *a, int16_t *out, size_t frames);
bool   m4a_seek(M4a *a, uint64_t frame); /* exact */
void   m4a_close(M4a *a);

#endif
#endif
