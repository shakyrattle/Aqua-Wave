#ifndef COVER_H
#define COVER_H

/*
 * Cover art: finding a song's picture and turning it into a small square.
 *
 * Portable: plain C, unit-tested on the host.
 *
 * The picture comes from the song itself when it has one (ID3 APIC frames in
 * MP3 and WAV, FLAC PICTURE blocks, Ogg METADATA_BLOCK_PICTURE comments; the
 * front cover is preferred), otherwise from an image in the song's folder:
 * cover, folder, front, album or albumart (.jpg, .jpeg or .png) first, then
 * any JPEG or PNG there.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "formats.h"

#define COVER_SIZE        128           /* the square handed to the screen, in pixels */
#define COVER_MAX_BYTES   (12u << 20)    /* pictures larger than this are left alone */
#define COVER_MAX_PIXELS  (2600u * 2600u) /* decoding needs about 4 bytes per pixel */

/* The picture's file data (malloc'd) for a song, or NULL when there is none. */
unsigned char *cover_find(const char *song_path, AudioFormat format, size_t *out_size);

/* Its parts: the picture inside the song, the best image file in its folder, and reading such a file. */
unsigned char *cover_find_embedded(const char *song_path, AudioFormat format, size_t *out_size);
bool           cover_find_in_folder(const char *song_path, char *out, size_t size);
unsigned char *cover_read_image(const char *path, size_t *out_size);

/*
 * Decodes a JPEG or PNG and scales it to COVER_SIZE x COVER_SIZE (a centred
 * square crop, averaged down). Pixels are RGBA, one byte each, row by row.
 * False if the data isn't a usable picture or is too large to decode safely.
 */
bool cover_decode(const unsigned char *data, size_t size, uint8_t *rgba_out);

/*
 * Makes the corners transparent so the square shows as a rounded rectangle of
 * corner radius `radius` pixels (in COVER_SIZE pixels), with a soft edge.
 */
void cover_round_corners(uint8_t *rgba, float radius);

/*
 * Up to three vivid colours from a decoded cover (most present first), as
 * RGB triplets, brightened enough to glow on a dark background. Returns how
 * many were found: 0 for a grey or very dark picture.
 */
int cover_palette(const uint8_t *rgba, uint8_t out[3][3]);

/*
 * A small, heavily blurred copy of a decoded cover (COVER_BLUR_SIZE square,
 * RGBA, opaque), for soft moving backgrounds: the GPU stretches it smoothly.
 */
#define COVER_BLUR_SIZE 32
void cover_blur(const uint8_t *rgba, uint8_t *out);

/* Both, for one song. */
bool cover_load(const char *song_path, AudioFormat format, uint8_t *rgba_out);

#endif
