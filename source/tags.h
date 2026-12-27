#ifndef TAGS_H
#define TAGS_H

/*
 * Song details (title, artist, album...) read from audio files.
 *
 * Portable: plain C file reading, unit-tested on the host (see tests/).
 * Supports ID3v2.2-2.4 and ID3v1 (MP3, and ID3 chunks in WAV), Vorbis
 * comments (FLAC, Ogg and Opus), iTunes items (M4A) and RIFF INFO lists (WAV). Only the start of the
 * file is read; large embedded pictures are skipped, not loaded.
 * All text is converted to UTF-8.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "formats.h"

#define TAG_TEXT_MAX 256

/* Loudness (ReplayGain, or Opus's R128 gain): how many decibels to turn the song up or down, and its loudest moment. */
typedef struct {
    bool  has_track, has_album;
    float track_gain, album_gain; /* dB */
    float track_peak, album_peak; /* 1 = full scale; 0 when unknown */
} TagLoudness;

typedef struct {
    char title[TAG_TEXT_MAX];
    char artist[TAG_TEXT_MAX];
    char album[TAG_TEXT_MAX];
    char album_artist[TAG_TEXT_MAX];
    int  track;  /* 0 when unknown */
    int  disc;   /* 0 when unknown */
    TagLoudness loudness;
} TrackTags;

void tags_clear(TrackTags *tags);

/* Reads the file's tags into `tags` (missing fields stay empty). False if the file can't be opened. */
bool tags_read(const char *path, AudioFormat format, TrackTags *tags);

/* The same from an open file (its position changes). */
void tags_read_file(FILE *f, AudioFormat format, TrackTags *tags);

/* Parsers for in-memory tag blocks (also used by the tests). They only fill empty fields. */
bool tags_parse_id3v2(const unsigned char *data, size_t size, TrackTags *tags);
void tags_parse_vorbis_comments(const unsigned char *data, size_t size, TrackTags *tags);

/*
 * The comment packet of an Ogg Vorbis or Opus file (malloc'd), read from the
 * start of `f`; NULL if it isn't complete within `max_size` bytes.
 */
unsigned char *tags_ogg_comment_packet(FILE *f, size_t max_size, size_t *out_len);

#endif
