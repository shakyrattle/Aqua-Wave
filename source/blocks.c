#include "blocks.h"

#include <string.h>

/* The pieces as they first appear (cells x, y in their box), and their box's size. */
static const struct {
    int size;
    int cells[4][2];
} k_shapes[BLOCK_KINDS] = {
    [BLOCK_I] = { 4, { { 0, 1 }, { 1, 1 }, { 2, 1 }, { 3, 1 } } },
    [BLOCK_O] = { 4, { { 1, 0 }, { 2, 0 }, { 1, 1 }, { 2, 1 } } },
    [BLOCK_T] = { 3, { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 2, 1 } } },
    [BLOCK_S] = { 3, { { 1, 0 }, { 2, 0 }, { 0, 1 }, { 1, 1 } } },
    [BLOCK_Z] = { 3, { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 2, 1 } } },
    [BLOCK_J] = { 3, { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 2, 1 } } },
    [BLOCK_L] = { 3, { { 2, 0 }, { 0, 1 }, { 1, 1 }, { 2, 1 } } },
};

#define SPAWN_X 3

/* Cell i of a piece in a turn: turned clockwise in its box (the O doesn't turn). */
static void cell_of(int piece, int rot, int i, int *cx, int *cy)
{
    int x = k_shapes[piece].cells[i][0], y = k_shapes[piece].cells[i][1], n = k_shapes[piece].size;
    if (piece != BLOCK_O)
        for (int r = 0; r < (rot & 3); r++) {
            int t = x;
            x = n - 1 - y;
            y = t;
        }
    *cx = x;
    *cy = y;
}

bool blocks_shape(int piece, int rot, int cx, int cy)
{
    if (piece <= BLOCK_NONE || piece >= BLOCK_KINDS)
        return false;
    for (int i = 0; i < 4; i++) {
        int x, y;
        cell_of(piece, rot, i, &x, &y);
        if (x == cx && y == cy)
            return true;
    }
    return false;
}

static bool fits(const uint8_t cells[BLOCKS_H][BLOCKS_W], int piece, int rot, int px, int py)
{
    for (int i = 0; i < 4; i++) {
        int x, y;
        cell_of(piece, rot, i, &x, &y);
        x += px;
        y += py;
        if (x < 0 || x >= BLOCKS_W || y >= BLOCKS_H || (y >= 0 && cells[y][x]))
            return false;
    }
    return true;
}

static int drop_y(const uint8_t cells[BLOCKS_H][BLOCKS_W], int piece, int rot, int px, int py)
{
    while (fits(cells, piece, rot, px, py + 1))
        py++;
    return py;
}

int blocks_landing_y(const BlocksGame *g)
{
    return drop_y(g->cells, g->piece, g->rot, g->x, g->y);
}

static uint32_t next_random(BlocksGame *g)
{
    uint32_t x = g->rng ? g->rng : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g->rng = x;
    return x;
}

static int draw_piece(BlocksGame *g)
{
    if (g->bag_left == 0) {
        for (int i = 0; i < 7; i++)
            g->bag[i] = (uint8_t)(BLOCK_I + i);
        for (int i = 6; i > 0; i--) {
            int j = (int)(next_random(g) % (uint32_t)(i + 1));
            uint8_t t = g->bag[i];
            g->bag[i] = g->bag[j];
            g->bag[j] = t;
        }
        g->bag_left = 7;
    }
    return g->bag[--g->bag_left];
}

/* Removes full rows (pulling the ones above down); returns how many. */
static int remove_full_rows(uint8_t cells[BLOCKS_H][BLOCKS_W])
{
    int removed = 0;
    for (int y = BLOCKS_H - 1; y >= 0; y--) {
        bool full = true;
        for (int x = 0; x < BLOCKS_W && full; x++)
            full = cells[y][x] != 0;
        if (!full)
            continue;
        memmove(&cells[1][0], &cells[0][0], (size_t)y * BLOCKS_W);
        memset(&cells[0][0], 0, BLOCKS_W);
        removed++;
        y++; /* look at the row that moved down into this one */
    }
    return removed;
}

/* How good a well is to keep playing on (higher is better): rows cleared, and a low, flat stack without holes. */
static float judge(const uint8_t cells[BLOCKS_H][BLOCKS_W], int cleared)
{
    int heights[BLOCKS_W], holes = 0, total = 0, bumps = 0;
    for (int x = 0; x < BLOCKS_W; x++) {
        int y = 0;
        while (y < BLOCKS_H && !cells[y][x])
            y++;
        heights[x] = BLOCKS_H - y;
        total += heights[x];
        for (y++; y < BLOCKS_H; y++)
            holes += !cells[y][x];
    }
    for (int x = 1; x < BLOCKS_W; x++)
        bumps += heights[x] > heights[x - 1] ? heights[x] - heights[x - 1] : heights[x - 1] - heights[x];
    return -0.51f * (float)total + 0.76f * (float)cleared - 0.36f * (float)holes - 0.18f * (float)bumps;
}

/* Can the piece turn to `rot` where it appears, then slide to `x`, one column at a time? */
static bool reachable(const BlocksGame *g, int piece, int rot, int x, int y)
{
    for (int r = 0; r <= rot; r++)
        if (!fits(g->cells, piece, r, SPAWN_X, y))
            return false;
    int step = x > SPAWN_X ? 1 : -1;
    for (int cx = SPAWN_X; cx != x; cx += step)
        if (!fits(g->cells, piece, rot, cx + step, y))
            return false;
    return true;
}

/* Picks where the falling piece goes. */
static void choose_target(BlocksGame *g)
{
    float best = -1e9f;
    g->target_rot = 0;
    g->target_x = SPAWN_X;
    int turns = g->piece == BLOCK_O ? 1 : 4;
    for (int rot = 0; rot < turns; rot++)
        for (int x = -2; x < BLOCKS_W; x++) {
            if (!fits(g->cells, g->piece, rot, x, g->y) || !reachable(g, g->piece, rot, x, g->y))
                continue;
            uint8_t trial[BLOCKS_H][BLOCKS_W];
            memcpy(trial, g->cells, sizeof trial);
            int y = drop_y(trial, g->piece, rot, x, g->y);
            for (int i = 0; i < 4; i++) {
                int cx, cy;
                cell_of(g->piece, rot, i, &cx, &cy);
                if (y + cy >= 0)
                    trial[y + cy][x + cx] = (uint8_t)g->piece;
            }
            int cleared = remove_full_rows(trial);
            /* A little randomness, so games don't all look alike. */
            float score = judge(trial, cleared) + (float)(next_random(g) % 100u) * 0.002f;
            if (score > best) {
                best = score;
                g->target_rot = rot;
                g->target_x = x;
            }
        }
}

static void spawn(BlocksGame *g)
{
    g->piece = g->next;
    g->next = draw_piece(g);
    g->rot = 0;
    g->x = SPAWN_X;
    g->y = 0;
    g->fall = 0.0f;
    g->dropping = false;
    g->move_timer = 8; /* a moment before it starts moving */
    if (!fits(g->cells, g->piece, 0, g->x, g->y)) {
        g->falling = false;
        g->over_timer = BLOCKS_OVER_FRAMES;
        return;
    }
    g->falling = true;
    choose_target(g);
}

void blocks_init(BlocksGame *g, uint32_t seed)
{
    memset(g, 0, sizeof *g);
    g->rng = seed ? seed : 1u;
    g->landed = 1000;
    g->next = draw_piece(g);
    spawn(g);
}

static void lock_piece(BlocksGame *g)
{
    for (int i = 0; i < 4; i++) {
        int cx, cy;
        cell_of(g->piece, g->rot, i, &cx, &cy);
        if (g->y + cy >= 0)
            g->cells[g->y + cy][g->x + cx] = (uint8_t)g->piece;
    }
    g->falling = false;
    g->landed = 0;
    g->clear_count = 0;
    for (int y = 0; y < BLOCKS_H; y++) {
        bool full = true;
        for (int x = 0; x < BLOCKS_W && full; x++)
            full = g->cells[y][x] != 0;
        if (full && g->clear_count < 4)
            g->clearing[g->clear_count++] = y;
    }
    if (g->clear_count > 0)
        g->clear_timer = BLOCKS_CLEAR_FRAMES;
    else
        spawn(g);
}

void blocks_step(BlocksGame *g, float speed, bool beat)
{
    if (g->landed < 1000)
        g->landed++;
    if (g->over_timer > 0) {
        /* The lost game: the well fills from the bottom (drawn), then starts again empty. */
        if (--g->over_timer == 0) {
            memset(g->cells, 0, sizeof g->cells);
            g->lines = 0;
            spawn(g);
        }
        return;
    }
    if (g->clear_timer > 0) {
        if (--g->clear_timer == 0) {
            g->lines += remove_full_rows(g->cells);
            g->clear_count = 0;
            spawn(g);
        }
        return;
    }
    if (!g->falling)
        return;

    /* Turn, then slide, toward its place. */
    bool in_place = g->rot == g->target_rot && g->x == g->target_x;
    if (!in_place && --g->move_timer <= 0) {
        g->move_timer = 4;
        if (g->rot != g->target_rot) {
            if (fits(g->cells, g->piece, (g->rot + 1) & 3, g->x, g->y))
                g->rot = (g->rot + 1) & 3;
            else
                g->target_rot = g->rot; /* blocked: settle for this */
        } else {
            int step = g->target_x > g->x ? 1 : -1;
            if (fits(g->cells, g->piece, g->rot, g->x + step, g->y))
                g->x += step;
            else
                g->target_x = g->x;
        }
        in_place = g->rot == g->target_rot && g->x == g->target_x;
    }
    if (in_place && beat)
        g->dropping = true;

    /* Falling: a row every so often (sooner with more lines cleared and louder music), fast when dropping. */
    float level = (float)(g->lines / 10);
    float frames = (34.0f - (level > 12.0f ? 12.0f : level) * 2.0f) * (1.0f - 0.65f * (speed < 0.0f ? 0.0f : speed > 1.0f ? 1.0f : speed));
    g->fall += g->dropping ? 1.0f : 1.0f / (frames < 3.0f ? 3.0f : frames);
    int rows = g->dropping ? 2 : 0;
    while (g->fall >= 1.0f || rows > 0) {
        if (g->fall >= 1.0f)
            g->fall -= 1.0f;
        if (rows > 0)
            rows--;
        if (fits(g->cells, g->piece, g->rot, g->x, g->y + 1)) {
            g->y++;
        } else if (in_place || g->y > BLOCKS_HIDDEN + 2) {
            lock_piece(g);
            return;
        } else {
            break; /* still on its way to its place: let it slide first */
        }
        if (!g->dropping)
            break;
    }
}
