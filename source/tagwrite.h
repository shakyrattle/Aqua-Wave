#ifndef TAGWRITE_H
#define TAGWRITE_H

/*
 * Writing song details (title, artist, album, album artist, track number)
 * into audio files.
 *
 * Portable: plain C file functions, unit-tested on the host.
 *
 * Only those five fields change; everything else in the file (cover
 * pictures, other tags, the audio) is kept. An empty field or a track of 0
 * removes it. The disc number is left as it is.
 *
 * - MP3: the ID3v2 tag at the start (v2.3, or v2.4 when the file already has
 *   one). It is rewritten in place when its padding leaves room; otherwise
 *   the file is copied with a larger tag to "<file>.tmp", which then replaces
 *   it. An ID3v1 tag at the end is updated too, so it can't contradict.
 * - FLAC: the Vorbis comment block, using the padding block when it fits,
 *   otherwise the same copy-and-replace.
 * - WAV: an "id3 " chunk at the end of the file (the audio is never moved).
 *   An older id3 chunk is reused when it is large enough, or renamed to JUNK.
 * - Ogg: not supported (its comment packet would mean rewriting every page).
 */

#include <stdbool.h>

#include "formats.h"
#include "tags.h"

typedef enum {
    TAGWRITE_OK,
    TAGWRITE_UNSUPPORTED,  /* Ogg, or a file type without tags */
    TAGWRITE_OPEN,         /* the file couldn't be opened for writing */
    TAGWRITE_FORMAT,       /* the file isn't laid out as expected */
    TAGWRITE_MEMORY,
    TAGWRITE_WRITE         /* writing failed (the SD card is full, locked or removed) */
} TagWriteResult;

/* True for the formats tagwrite_file can change. */
bool tagwrite_supported(AudioFormat format);

/* Writes `tags` (title, artist, album, album artist, track) into the file. */
TagWriteResult tagwrite_file(const char *path, AudioFormat format, const TrackTags *tags);

const char *tagwrite_error_text(TagWriteResult result);

#endif
