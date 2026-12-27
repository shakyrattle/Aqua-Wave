#ifndef LANG_H
#define LANG_H

/*
 * The app's text in other languages. English is in the code: T("Play") gives it
 * back in the chosen language, or as it is when there is no translation, so a
 * missing line is never an empty one.
 *
 * Portable: plain C, unit-tested on the host.
 *
 * Each language is a file in lang/ (see lang/README.md), built into the app:
 *
 *     name = Français
 *     zero = one            # "0 chanson", not "0 chansons"
 *
 *     = Play
 *     Lire
 */

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    LANG_AUTO,    /* the console's */
    LANG_ENGLISH,
    LANG_FRENCH,
    LANG_SPANISH,
    LANG_GERMAN,
    LANG_ITALIAN,
    LANG_JAPANESE,
    LANG_COUNT
} Language;

/* The settings file's word for a language ("auto", "en", "fr"...), and back (-1 if unknown). */
const char *lang_key(int language);
int         lang_find(const char *key);
/* Its own name for itself; NULL for LANG_AUTO. */
const char *lang_name(int language);

/* The text in the chosen language. Texts that aren't known, such as a song's title, come back as they are. */
const char *T(const char *english) __attribute__((format_arg(1)));
/* One or several: TN("%d song", "%d songs", n), to be formatted with n. */
const char *TN(const char *one, const char *many, int n) __attribute__((format_arg(1), format_arg(2)));

/* Uses a language's file from now on (its text is copied, and kept until lang_free); NULL for English. */
bool lang_use(int language, const char *file, size_t size);
bool lang_loaded(int language);   /* read before: lang_use needs no file */
int  lang_current(void);
/* Whether this very string came from a language file: it may be longer than the English one its place was made for. */
bool lang_is_translation(const char *text);
void lang_free(void);

#endif
