#ifndef VISUALIZERS_H
#define VISUALIZERS_H

/*
 * The full-screen visualizers of the upper screen, and the little previews of
 * every visualizer shown in the picker. Drawing only: the music analysis and
 * moving particles live in app.c (update_visual).
 *
 * Every visualizer follows the light or dark theme.
 */

#include "app.h"

/* Draws visualizer `vis` (VIS_NOSTALGIC and later) over the whole upper screen. */
void vis_draw(const App *app, int vis);

/* True when the visualizer shown has a light background (dark text and status bar on it). */
bool vis_is_light(const App *app);

/* The music and the song for a theme from the SD card. */
void vis_music(const App *app, VtMusic *m);

/* A small picture of what visualizer `vis` looks like, filling the rectangle (VIS_CUSTOM + n: the nth theme). */
void vis_draw_thumb(const App *app, int vis, float x, float y, float w, float h);

#endif
