#ifndef SCREENS_H
#define SCREENS_H

/*
 * The two screens, drawn from the app state.
 *
 * Upper screen: what is playing (track identity, status, listening context)
 * and button hints. Lower screen: the library list and the playback controls.
 */

#include "app.h"

void screen_draw_top(const App *app);
bool screen_vis_preparing(void); /* the visualizer's pictures and font are still being made: it isn't shown yet */
void screen_draw_bottom(const App *app);

/* Height of what the credits window shows (the credits, or What's new), for scrolling it. */
float screen_credits_height(const App *app);
/* Lays out What's new, before it is shown. */
void screen_read_changes(void);

#endif
