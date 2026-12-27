#ifndef KEYBOARD_H
#define KEYBOARD_H

/*
 * Text entry with the system's on-screen keyboard (3DS only).
 * The keyboard takes over both screens until it closes.
 */

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    KEYBOARD_NAME,    /* text that can't be left blank (a playlist name) */
    KEYBOARD_TEXT,    /* text that may be cleared */
    KEYBOARD_NUMBER   /* digits only, may be cleared */
} KeyboardKind;

/*
 * Asks for a line of text of at most `max_chars` characters. `initial` is
 * shown ready to edit (may be ""). Returns false if the listener cancelled.
 */
bool keyboard_input(const char *hint, const char *initial, int max_chars, KeyboardKind kind, char *out,
                    size_t out_size);

#endif
