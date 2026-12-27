#include "listview.h"

#include <math.h>
#include <string.h>

#define DRAG_THRESHOLD   6.0f  /* pixels a touch must travel before it becomes a swipe */
#define FRICTION         0.92f /* fling slow-down per frame */
#define MIN_VELOCITY     0.25f
#define MAX_VELOCITY     40.0f
#define EASE             0.35f /* fraction of the remaining distance scrolled per frame */
#define STOP_TAP_SPEED   2.0f  /* touching a list moving faster than this only stops it */

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

float listview_max_scroll(const ListView *lv)
{
    float content = (float)lv->count * lv->row_height;
    return content > lv->view_height ? content - lv->view_height : 0.0f;
}

int listview_visible_rows(const ListView *lv)
{
    int rows = (int)(lv->view_height / lv->row_height);
    return rows > 0 ? rows : 1;
}

int listview_row_at(const ListView *lv, float y)
{
    if (y < 0.0f || y >= lv->view_height)
        return -1;
    int row = (int)floorf((y + lv->scroll) / lv->row_height);
    return (row >= 0 && row < lv->count) ? row : -1;
}

/* Visibility is judged against where the view is heading, not mid-animation. */
static bool row_visible_at(const ListView *lv, int index, float scroll)
{
    float top = (float)index * lv->row_height;
    return top >= scroll - 0.5f && top + lv->row_height <= scroll + lv->view_height + 0.5f;
}

bool listview_row_fully_visible(const ListView *lv, int index)
{
    return row_visible_at(lv, index, lv->scroll);
}

/* Scrolls just enough to show the row, keeping one neighbour visible when there is room. */
static void ensure_visible(ListView *lv, int index)
{
    if (index < 0 || index >= lv->count)
        return;

    float margin = listview_visible_rows(lv) >= 4 ? lv->row_height : 0.0f;
    float top = (float)index * lv->row_height - margin;
    float bottom = (float)(index + 1) * lv->row_height + margin;
    float target = lv->scroll_target;

    if (top < target)
        target = top;
    else if (bottom > target + lv->view_height)
        target = bottom - lv->view_height;

    lv->scroll_target = clampf(target, 0.0f, listview_max_scroll(lv));
}

void listview_init(ListView *lv, float row_height, float view_height)
{
    memset(lv, 0, sizeof *lv);
    lv->row_height = row_height > 1.0f ? row_height : 1.0f;
    lv->view_height = view_height > 0.0f ? view_height : 1.0f;
    lv->selected = -1;
    lv->pressed_row = -1;
    lv->animate = true;
}

void listview_reset(ListView *lv, int count, int selected)
{
    lv->count = count > 0 ? count : 0;
    lv->velocity = 0.0f;
    lv->touch_active = false;
    lv->dragging = false;
    lv->pressed_row = -1;

    if (lv->count == 0) {
        lv->selected = -1;
        lv->scroll = lv->scroll_target = 0.0f;
        return;
    }

    lv->selected = clampi(selected, 0, lv->count - 1);

    /* Restore the selection near the middle of the view, aligned to whole rows. */
    float rows_above = floorf((lv->view_height / lv->row_height - 1.0f) / 2.0f);
    float scroll = ((float)lv->selected - rows_above) * lv->row_height;
    lv->scroll = lv->scroll_target = clampf(scroll, 0.0f, listview_max_scroll(lv));
}

bool listview_move(ListView *lv, int delta, bool wrap)
{
    if (lv->count == 0 || delta == 0)
        return false;

    lv->velocity = 0.0f;
    int current = lv->selected < 0 ? 0 : lv->selected;

    if (!row_visible_at(lv, current, lv->scroll_target)) {
        /* The list was swiped away from the selection: continue from what is on screen. */
        int first = (int)ceilf(lv->scroll_target / lv->row_height - 0.01f);
        int last = (int)floorf((lv->scroll_target + lv->view_height) / lv->row_height + 0.01f) - 1;
        first = clampi(first, 0, lv->count - 1);
        last = clampi(last, first, lv->count - 1);
        lv->selected = current < first ? first : last;
        ensure_visible(lv, lv->selected);
        return true;
    }

    int next = current + delta;
    if (next < 0)
        next = (wrap && current == 0) ? lv->count - 1 : 0;
    else if (next >= lv->count)
        next = (wrap && current == lv->count - 1) ? 0 : lv->count - 1;

    bool changed = next != lv->selected;
    lv->selected = next;
    ensure_visible(lv, next);
    return changed;
}

void listview_page(ListView *lv, int direction)
{
    if (lv->count == 0 || direction == 0)
        return;

    lv->velocity = 0.0f;
    int rows = listview_visible_rows(lv);
    int current = lv->selected < 0 ? 0 : lv->selected;
    int next = clampi(current + (direction > 0 ? rows : -rows), 0, lv->count - 1);

    lv->scroll_target = clampf(lv->scroll_target + (float)(direction > 0 ? rows : -rows) * lv->row_height,
                               0.0f, listview_max_scroll(lv));
    lv->selected = next;
    ensure_visible(lv, next);
}

void listview_select(ListView *lv, int index)
{
    if (index < 0 || index >= lv->count)
        return;
    lv->velocity = 0.0f;
    lv->selected = index;
    ensure_visible(lv, index);
}

void listview_touch_down(ListView *lv, float y)
{
    bool was_moving = fabsf(lv->velocity) > STOP_TAP_SPEED;
    lv->touch_active = true;
    lv->dragging = false;
    lv->velocity = 0.0f;
    lv->touch_start_y = y;
    lv->touch_last_y = y;
    lv->scroll_target = lv->scroll;
    lv->pressed_row = was_moving ? -1 : listview_row_at(lv, y);
}

void listview_touch_move(ListView *lv, float y)
{
    if (!lv->touch_active)
        return;

    float dy = y - lv->touch_last_y;
    lv->touch_last_y = y;

    if (!lv->dragging) {
        if (fabsf(y - lv->touch_start_y) <= DRAG_THRESHOLD)
            return;
        /* Becoming a swipe: catch up with the finger so the content stays under it. */
        lv->dragging = true;
        lv->pressed_row = -1;
        dy = y - lv->touch_start_y;
    }

    lv->scroll = clampf(lv->scroll - dy, 0.0f, listview_max_scroll(lv));
    lv->scroll_target = lv->scroll;
    lv->velocity = lv->velocity * 0.4f - dy * 0.6f;
}

int listview_touch_up(ListView *lv)
{
    if (!lv->touch_active)
        return -1;

    int tapped = -1;
    if (lv->dragging) {
        lv->velocity = clampf(lv->velocity, -MAX_VELOCITY, MAX_VELOCITY);
        if (fabsf(lv->velocity) < 1.0f || !lv->animate)
            lv->velocity = 0.0f;
    } else {
        lv->velocity = 0.0f;
        tapped = lv->pressed_row;
        if (tapped >= 0) {
            lv->selected = tapped;
            ensure_visible(lv, tapped);
        }
    }

    lv->touch_active = false;
    lv->dragging = false;
    lv->pressed_row = -1;
    return tapped;
}

void listview_touch_cancel(ListView *lv)
{
    lv->touch_active = false;
    lv->dragging = false;
    lv->pressed_row = -1;
    lv->velocity = 0.0f;
}

void listview_update(ListView *lv)
{
    if (lv->touch_active)
        return;

    float max = listview_max_scroll(lv);

    if (lv->velocity != 0.0f) {
        lv->scroll += lv->velocity;
        lv->velocity *= FRICTION;
        if (lv->scroll <= 0.0f || lv->scroll >= max) {
            lv->scroll = clampf(lv->scroll, 0.0f, max);
            lv->velocity = 0.0f;
        }
        if (fabsf(lv->velocity) < MIN_VELOCITY)
            lv->velocity = 0.0f;
        lv->scroll_target = lv->scroll;
        return;
    }

    lv->scroll_target = clampf(lv->scroll_target, 0.0f, max);
    float diff = lv->scroll_target - lv->scroll;
    if (fabsf(diff) < 0.5f || !lv->animate)
        lv->scroll = lv->scroll_target;
    else
        lv->scroll += diff * EASE;
}

void listview_set_count(ListView *lv, int count)
{
    if (count < 0)
        count = 0;
    if (count == lv->count)
        return;
    lv->count = count;
    if (count == 0)
        lv->selected = -1;
    else
        lv->selected = clampi(lv->selected < 0 ? 0 : lv->selected, 0, count - 1);
    if (lv->pressed_row >= count)
        lv->pressed_row = -1;
    float max = listview_max_scroll(lv);
    lv->scroll = clampf(lv->scroll, 0.0f, max);
    lv->scroll_target = clampf(lv->scroll_target, 0.0f, max);
}
