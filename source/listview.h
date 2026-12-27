#ifndef LISTVIEW_H
#define LISTVIEW_H

/*
 * Scrolling list model shared by button and touch navigation.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 * The model only tracks selection and scroll position in pixels; drawing
 * happens elsewhere. Coordinates passed to the touch functions are relative
 * to the top of the list area.
 */

#include <stdbool.h>

typedef struct {
    int   count;          /* number of rows */
    int   selected;       /* focused row, or -1 when the list is empty */
    float row_height;     /* pixels per row */
    float view_height;    /* visible height of the list area */
    float scroll;         /* current offset of the first row, in pixels */
    float scroll_target;  /* where button navigation wants the view to settle */
    float velocity;       /* fling speed after a swipe, pixels per frame */
    bool  animate;        /* ease scrolling and let swipes glide; off jumps straight there */

    bool  touch_active;   /* a finger or stylus is on the list */
    bool  dragging;       /* the touch moved far enough to count as a swipe */
    int   pressed_row;    /* row under the touch while it may still be a tap, or -1 */
    float touch_start_y;
    float touch_last_y;
} ListView;

void listview_init(ListView *lv, float row_height, float view_height);

/* Replaces the contents and places `selected` comfortably in view without animating. */
void listview_reset(ListView *lv, int count, int selected);

/*
 * Moves the selection by `delta` rows. When the list was scrolled away from the
 * selection by touch, the first press picks the nearest visible row instead.
 * `wrap` lets a fresh press at either end jump to the other end.
 * Returns true if the selection changed.
 */
bool listview_move(ListView *lv, int delta, bool wrap);

/* Moves the selection and view by one page in `direction` (-1 or +1). */
void listview_page(ListView *lv, int direction);

/* Selects a row and scrolls it into view. */
void listview_select(ListView *lv, int index);

/* The rows changed in number but not in meaning: keeps the selection and scroll where they can stay. */
void listview_set_count(ListView *lv, int count);

/* Touch handling: call down once, move every frame while held, then up. */
void listview_touch_down(ListView *lv, float y);
void listview_touch_move(ListView *lv, float y);
int  listview_touch_up(ListView *lv); /* returns the tapped row, or -1 for swipes */
void listview_touch_cancel(ListView *lv);

/* Advances fling and scroll animations by one frame. */
void listview_update(ListView *lv);

float listview_max_scroll(const ListView *lv);
int   listview_visible_rows(const ListView *lv);
int   listview_row_at(const ListView *lv, float y);
bool  listview_row_fully_visible(const ListView *lv, int index);

#endif
