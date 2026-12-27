#ifndef FORMATS_H
#define FORMATS_H

/*
 * Audio file classification by extension.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 * Classification only decides how a file appears in the library; it does not
 * mean the file can be decoded yet.
 */

#include <stdbool.h>

typedef enum {
    AUDIO_NONE = 0,     /* not an audio file: hidden from the library */
    AUDIO_MP3,
    AUDIO_WAV,
    AUDIO_FLAC,
    AUDIO_OGG,
    AUDIO_OPUS,         /* these two only when the app is built with their decoders (HAVE_OPUS, HAVE_AAC) */
    AUDIO_M4A,
    AUDIO_UNSUPPORTED   /* recognisably audio, but not a format the player plans to handle */
} AudioFormat;

/* Classifies a file name (or path) by its extension, ignoring case. */
AudioFormat format_from_filename(const char *name);

/* True for the formats the player plays. */
bool format_is_planned(AudioFormat format);

/* The same, in words: "MP3, WAV, FLAC or Ogg" ("and" instead of "or" when not `or_last`). */
const char *format_list(bool or_last);

/* Short label for the format, such as "MP3"; "" for AUDIO_NONE. */
const char *format_label(AudioFormat format);

/*
 * Returns the text after the last '.' of the final path component,
 * or "" when there is no extension (including hidden files like ".mp3").
 */
const char *path_extension(const char *name);

#endif
