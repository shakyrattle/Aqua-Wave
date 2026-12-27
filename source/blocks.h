#ifndef AQUA_BLOCKS_H
#define AQUA_BLOCKS_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Blocks visualizer: a falling-blocks game that plays itself. The well is 10
 * wide and 20 high, with 2 hidden rows on top where pieces appear. Each new
 * piece gets the place that leaves the stack best (few holes, low and flat),
 * turns and slides there, and falls; on a beat a piece that is in place drops
 * straight down. Full rows flash and clear. When the stack reaches the top the
 * well fills up and empties, and a new game starts. No libctru: tested on the
 * computer.
 */

#define BLOCKS_W      10
#define BLOCKS_H      22 /* the top BLOCKS_HIDDEN rows are above the well */
#define BLOCKS_HIDDEN 2

/* The seven pieces (cells hold these, 0 for empty). */
enum { BLOCK_NONE, BLOCK_I, BLOCK_O, BLOCK_T, BLOCK_S, BLOCK_Z, BLOCK_J, BLOCK_L, BLOCK_KINDS };

#define BLOCKS_CLEAR_FRAMES 24 /* how long full rows flash before they go */
#define BLOCKS_OVER_FRAMES  90 /* the well filling up and emptying after a lost game */

typedef struct {
    uint8_t  cells[BLOCKS_H][BLOCKS_W];
    int      piece, rot, x, y;          /* the falling piece: kind, turn (0-3), its 4 x 4 box's top left */
    bool     falling;                   /* false between pieces (rows clearing, game over) */
    int      target_rot, target_x;      /* where it is going */
    int      next;                      /* the piece after it */
    uint8_t  bag[7];                    /* pieces come in shuffled sets of seven */
    int      bag_left;
    uint32_t rng;
    float    fall;                      /* progress to the next row down */
    int      move_timer;                /* frames to the next turn or slide */
    bool     dropping;                  /* dropping straight down (on a beat) */
    int      clearing[4], clear_count;  /* full rows flashing */
    int      clear_timer;
    int      over_timer;                /* > 0 while the well fills up and empties */
    int      lines;                     /* rows cleared this game */
    int      landed;                    /* frames since a piece landed (for a little bump), large when long ago */
} BlocksGame;

void blocks_init(BlocksGame *g, uint32_t seed);

/*
 * One 60th of a second. `speed` (0..1, the music's loudness) makes pieces
 * fall faster; `beat` drops a piece that is already in place.
 */
void blocks_step(BlocksGame *g, float speed, bool beat);

/* True if the cell (cx, cy) of a piece's 4 x 4 box is filled in that turn. */
bool blocks_shape(int piece, int rot, int cx, int cy);

/* The row the falling piece's box would land on. */
int blocks_landing_y(const BlocksGame *g);

#endif
