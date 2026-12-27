#ifndef TEXTUTIL_H
#define TEXTUTIL_H

/*
 * String and path helpers.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 * Paths use '/' separators, as both the 3DS SD card ("sdmc:/Music") and
 * POSIX hosts do.
 */

#include <stdbool.h>
#include <stddef.h>

/* Heap copy of s, or NULL when out of memory. */
char *text_dup(const char *s);

/* Copies src into dst and always NUL-terminates. Returns false if src was cut short. */
bool text_copy(char *dst, size_t dst_size, const char *src);

/*
 * Case-insensitive "natural" ordering: runs of digits compare by value,
 * so "Track 2" sorts before "Track 10". Ties fall back to a byte comparison
 * so the order is always deterministic.
 */
int text_natural_compare(const char *a, const char *b);

/* Like text_natural_compare, but returns 0 for names that differ only in letter case. */
int text_natural_compare_ci(const char *a, const char *b);

/* Copies name without its extension ("Song.mp3" -> "Song"). */
void text_strip_extension(char *out, size_t out_size, const char *name);

/* Upper-cases ASCII letters in place. */
void text_ascii_upper(char *s);

/*
 * Upper-cases UTF-8 text in place: ASCII and the Latin-1 letters (é -> É), and œ, š, ž and ł. Every change keeps the
 * text's length; anything else (ß, ÿ, other scripts) is left as it is.
 */
void text_upper(char *s);

/* Joins dir and name with exactly one '/'. Returns false if the result does not fit. */
bool path_join(char *out, size_t out_size, const char *dir, const char *name);

/* Last component of a path ("Album" for "sdmc:/Music/Album"). */
const char *path_basename(const char *path);

/*
 * Removes the last component in place ("sdmc:/Music/Album" -> "sdmc:/Music").
 * Returns false when there is no component left to remove.
 */
bool path_strip_last(char *path);

/*
 * fopen with a large stdio buffer. On the 3DS the default buffer is 1 KB, and
 * every refill or flush is a separate, slow SD card request, so streaming a
 * whole song through it takes minutes instead of seconds.
 */
#include <stdio.h>
FILE *file_open_buffered(const char *path, const char *mode, size_t buffer_size);

/* Creates every missing folder on the way to the file at `path` (errors are left to the caller's fopen). */
void path_make_parent_folders(const char *path);

#endif
