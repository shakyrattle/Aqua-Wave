#ifndef SPLASH_H
#define SPLASH_H

/* The start-up picture on both screens (3DS only), while the songs, the last session and the pictures load. */

struct App;

void splash_draw_top(const struct App *app);
void splash_draw_bottom(const struct App *app);

#endif
