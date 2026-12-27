#ifndef WELCOME_H
#define WELCOME_H

/*
 * The first-launch welcome (3DS only): a few pages that set the theme and
 * accent, offer to download lyrics, show the buttons and explain how to add
 * songs from a computer. app.c moves between the pages; this file lays them
 * out (for touch) and draws them on both screens.
 */

#include <stdbool.h>

#include "app.h"

typedef enum {
    WELCOME_HELLO,
    WELCOME_THEME,
    WELCOME_ACCENT,
    WELCOME_LYRICS,
    WELCOME_BUTTONS,
    WELCOME_COMPUTER,
    WELCOME_DONE,
    WELCOME_COUNT
} WelcomeStep;

/* What a tap on the lower screen lands on. */
#define WELCOME_HIT_NONE  (-1)
#define WELCOME_HIT_NEXT  (-2)
#define WELCOME_HIT_BACK  (-3)
#define WELCOME_HIT_SKIP  (-4)

/* Rectangles on the lower screen. */
#define WELCOME_NEXT_RECT ((UiRect){ 206.0f, 202.0f, 104.0f, 30.0f })
#define WELCOME_BACK_RECT ((UiRect){ 10.0f, 202.0f, 104.0f, 30.0f })
#define WELCOME_SKIP_RECT ((UiRect){ 244.0f, 4.0f, 70.0f, 24.0f })

/* How many choices a page has (0 when it only explains). */
int    welcome_choice_count(WelcomeStep step);
UiRect welcome_choice_rect(WelcomeStep step, int choice);
/* Option index, or a WELCOME_HIT_ value. */
int    welcome_hit(const App *app, float x, float y);
/* Lyrics can be offered: this build can go online and the 3DS is on Wi-Fi. */
bool   welcome_lyrics_possible(void);

void welcome_draw_top(const App *app);
void welcome_draw_bottom(const App *app);

#endif
