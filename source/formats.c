#include "formats.h"
#include "lang.h"

#include <stddef.h>
#include <string.h>

/* Extensions of audio files that are common on computers but not planned for the player. */
static const char *const k_unsupported_audio[] = {
    "aac", "ac3", "aif", "aifc", "aiff", "alac", "amr", "ape", "caf", "dff",
    "dsf", "m4a", "m4b", "mid", "midi", "mka", "mp2", "mpc", "opus", "tta",
    "weba", "wma", "wv", NULL
};

static char ascii_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* Compares an extension against a lower-case candidate, ignoring the extension's case. */
static bool ext_is(const char *ext, const char *lower)
{
    while (*ext && *lower) {
        if (ascii_lower(*ext) != *lower)
            return false;
        ext++;
        lower++;
    }
    return *ext == '\0' && *lower == '\0';
}

const char *path_extension(const char *name)
{
    if (!name)
        return "";

    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;

    const char *dot = strrchr(base, '.');
    if (!dot || dot == base)
        return "";
    return dot + 1;
}

AudioFormat format_from_filename(const char *name)
{
    const char *ext = path_extension(name);
    if (!*ext)
        return AUDIO_NONE;

    if (ext_is(ext, "mp3"))
        return AUDIO_MP3;
    if (ext_is(ext, "wav") || ext_is(ext, "wave"))
        return AUDIO_WAV;
    if (ext_is(ext, "flac"))
        return AUDIO_FLAC;
    if (ext_is(ext, "ogg") || ext_is(ext, "oga"))
        return AUDIO_OGG;

#ifdef HAVE_OPUS
    if (ext_is(ext, "opus"))
        return AUDIO_OPUS;
#endif
#ifdef HAVE_AAC
    if (ext_is(ext, "m4a"))
        return AUDIO_M4A;
#endif

    for (size_t i = 0; k_unsupported_audio[i]; i++) {
        if (ext_is(ext, k_unsupported_audio[i]))
            return AUDIO_UNSUPPORTED;
    }
    return AUDIO_NONE;
}

bool format_is_planned(AudioFormat format)
{
    return format == AUDIO_MP3 || format == AUDIO_WAV ||
           format == AUDIO_FLAC || format == AUDIO_OGG ||
           format == AUDIO_OPUS || format == AUDIO_M4A;
}

#ifdef HAVE_OPUS
#define WITH_OPUS ", Opus"
#else
#define WITH_OPUS ""
#endif

const char *format_list(bool or_last)
{
#ifdef HAVE_AAC
    return T(or_last ? "MP3, WAV, FLAC, Ogg" WITH_OPUS " or M4A" : "MP3, WAV, FLAC, Ogg" WITH_OPUS " and M4A");
#elif defined HAVE_OPUS
    return or_last ? "MP3, WAV, FLAC, Ogg or Opus" : "MP3, WAV, FLAC, Ogg and Opus";
#else
    return or_last ? "MP3, WAV, FLAC or Ogg" : "MP3, WAV, FLAC and Ogg";
#endif
}

const char *format_label(AudioFormat format)
{
    switch (format) {
    case AUDIO_MP3:         return "MP3";
    case AUDIO_WAV:         return "WAV";
    case AUDIO_FLAC:        return "FLAC";
    case AUDIO_OGG:         return "OGG";
    case AUDIO_OPUS:        return "OPUS";
    case AUDIO_M4A:         return "M4A";
    case AUDIO_UNSUPPORTED: return "?";
    case AUDIO_NONE:
    default:                return "";
    }
}
