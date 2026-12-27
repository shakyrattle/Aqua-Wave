#include "keyboard.h"

#include <3ds.h>
#include <string.h>

#include "lang.h"

bool keyboard_input(const char *hint, const char *initial, int max_chars, KeyboardKind kind, char *out,
                    size_t out_size)
{
    SwkbdState kb;
    swkbdInit(&kb, kind == KEYBOARD_NUMBER ? SWKBD_TYPE_NUMPAD : SWKBD_TYPE_NORMAL, 2, max_chars);
    swkbdSetHintText(&kb, T(hint));
    swkbdSetInitialText(&kb, initial ? initial : "");
    swkbdSetValidation(&kb, kind == KEYBOARD_NAME ? SWKBD_NOTEMPTY_NOTBLANK : SWKBD_ANYTHING, 0, 0);
    swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, T("Cancel"), false);
    swkbdSetButton(&kb, SWKBD_BUTTON_RIGHT, "OK", true);

    char buf[256];
    memset(buf, 0, sizeof buf);
    SwkbdButton button = swkbdInputText(&kb, buf, sizeof buf);
    if (button != SWKBD_BUTTON_CONFIRM || (kind == KEYBOARD_NAME && buf[0] == '\0'))
        return false;
    size_t len = strlen(buf);
    if (len >= out_size)
        return false;
    memcpy(out, buf, len + 1);
    return true;
}
