#ifndef RECAP_H
#define RECAP_H

/*
 * Your year in music (3DS only): the year's listening (year.c) as a few pages
 * over both screens, opened from the Most played window.
 */

#include <stdbool.h>

#include "ui.h"
#include "year.h"

typedef enum {
    RECAP_HELLO,
    RECAP_TIME,
    RECAP_SONGS,
    RECAP_ARTISTS,
    RECAP_ALBUMS,
    RECAP_MONTHS,
    RECAP_END,
    RECAP_PAGES
} RecapPage;

typedef struct {
    bool      open;
    int       page, dir;       /* RecapPage; which side it slides in from */
    int       frames;          /* since the page was turned to: numbers count up, bars grow */
    float     anim, turn;
    int       pressed;         /* what the stylus is on */
    YearRecap data;
    unsigned  generation;      /* the library's, when `data` was made */
    bool      last_year;       /* last year is shown instead of this one */
    bool      loading;         /* last year is being read */
    int       load_year;       /* the year to read (for the thread that does) */
    Year      other;           /* last year's listening, once read */
    bool      saved;           /* the playlist was made */
} Recap;

struct App;
struct AppInput;

void recap_open(struct App *app);
void recap_close(struct App *app);
void recap_update(struct App *app);  /* once a frame */
void recap_animate(struct App *app); /* once per 60th of a second */
void recap_keys(struct App *app, const struct AppInput *in);
void recap_touch(struct App *app, bool started, bool ended, float x, float y);
/* The songs whose covers it shows (as tracks); returns how many. */
int  recap_cover_tracks(const struct App *app, int *out, int max);
unsigned recap_signature(const struct App *app);
void recap_draw_top(const struct App *app);
void recap_draw_bottom(const struct App *app);

#endif
