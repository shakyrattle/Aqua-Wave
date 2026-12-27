#include "player.h"

#include <stdlib.h>
#include <string.h>

#include "textutil.h"

void player_init(Player *p)
{
    memset(p, 0, sizeof *p);
    p->index = -1;
    p->status = PLAYBACK_STOPPED;
    p->context = PLAY_CONTEXT_NONE;
    p->repeat = REPEAT_ALL;
    p->seed = 0x9E3779B9u;
}

static void free_track(PlayerTrack *t)
{
    free(t->path);
    free(t->title);
    free(t->artist);
    free(t->album);
}

void player_clear(Player *p)
{
    for (int i = 0; i < p->count; i++)
        free_track(&p->tracks[i]);
    free(p->tracks);
    free(p->order);
    p->queue_id++;
    p->tracks = NULL;
    p->order = NULL;
    p->position = 0;
    p->queue_end = 0;
    p->count = 0;
    p->capacity = 0;
    p->index = -1;
    p->status = PLAYBACK_STOPPED;
    p->context = PLAY_CONTEXT_NONE;
    p->context_key[0] = '\0';
    p->context_title[0] = '\0';
}

static void drop_carried(Player *p)
{
    for (int i = 0; i < p->carried_count; i++)
        free_track(&p->carried[i]);
    free(p->carried);
    p->carried = NULL;
    p->carried_count = 0;
}

void player_free(Player *p)
{
    player_clear(p);
    drop_carried(p);
}

void player_set_context(Player *p, PlayContext context, const char *key, const char *title)
{
    p->context = context;
    text_copy(p->context_key, sizeof p->context_key, key ? key : "");
    text_copy(p->context_title, sizeof p->context_title, title ? title : "");
}

bool player_add_track(Player *p, const char *path, const char *title, const char *artist,
                      const char *album, AudioFormat format)
{
    if (p->count == p->capacity) {
        int capacity = p->capacity ? p->capacity * 2 : 32;
        PlayerTrack *grown = realloc(p->tracks, (size_t)capacity * sizeof *grown);
        if (!grown)
            return false;
        p->tracks = grown;
        int *order = realloc(p->order, (size_t)capacity * sizeof *order);
        if (!order)
            return false;
        p->order = order;
        p->capacity = capacity;
    }

    PlayerTrack t = {
        .path = text_dup(path),
        .title = text_dup(title ? title : ""),
        .artist = text_dup(artist ? artist : ""),
        .album = text_dup(album ? album : ""),
        .format = format,
    };
    if (!t.path || !t.title || !t.artist || !t.album) {
        free_track(&t);
        return false;
    }
    p->order[p->count] = p->count;
    p->tracks[p->count++] = t;
    return true;
}

static unsigned next_random(Player *p)
{
    /* xorshift32: small, and good enough to shuffle songs */
    unsigned x = p->seed ? p->seed : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    p->seed = x;
    return x;
}

/* Without shuffle the tracks are kept in play order, so turning shuffle off later finds them in place. */
static void keep_tracks_in_order(Player *p)
{
    if (p->shuffle || p->count == 0)
        return;
    PlayerTrack *sorted = malloc((size_t)p->count * sizeof *sorted);
    if (!sorted)
        return; /* the order still works, it just isn't stored in the tracks */
    for (int i = 0; i < p->count; i++)
        sorted[i] = p->tracks[p->order[i]];
    memcpy(p->tracks, sorted, (size_t)p->count * sizeof *sorted);
    free(sorted);
    for (int i = 0; i < p->count; i++)
        p->order[i] = i;
    if (p->index >= 0)
        p->index = p->position;
}

/* Moves the play order entry at `from` to `to`, shifting those between. */
static void move_order(Player *p, int from, int to)
{
    int v = p->order[from];
    if (from < to)
        memmove(&p->order[from], &p->order[from + 1], (size_t)(to - from) * sizeof *p->order);
    else if (from > to)
        memmove(&p->order[to + 1], &p->order[to], (size_t)(from - to) * sizeof *p->order);
    p->order[to] = v;
}

static void build_order_plain(Player *p, int first);

/* Rebuilds the play order with `first` first; songs queued after the current one stay right after it. */
static void build_order(Player *p, int first)
{
    if (p->count == 0)
        return;
    int queued = first == p->index ? player_queued_count(p) : 0;
    int *keep = queued ? malloc((size_t)queued * sizeof *keep) : NULL;
    if (keep)
        memcpy(keep, &p->order[p->position + 1], (size_t)queued * sizeof *keep);
    else
        queued = 0;
    build_order_plain(p, first);
    for (int k = 0; k < queued; k++) {
        for (int i = 0; i < p->count; i++) {
            if (p->order[i] == keep[k]) {
                if (i < p->position)
                    p->position--; /* it was before the current song */
                move_order(p, i, p->position + 1 + k);
                break;
            }
        }
    }
    free(keep);
    p->queue_end = queued ? p->position + 1 + queued : 0;
    keep_tracks_in_order(p);
}

/* Rebuilds the play order with `first` at position 0 (shuffled after it when shuffle is on). */
static void build_order_plain(Player *p, int first)
{
    for (int i = 0; i < p->count; i++)
        p->order[i] = i;
    if (p->shuffle) {
        for (int i = p->count - 1; i > 0; i--) {
            int j = (int)(next_random(p) % (unsigned)(i + 1));
            int t = p->order[i];
            p->order[i] = p->order[j];
            p->order[j] = t;
        }
        for (int i = 0; i < p->count; i++) {
            if (p->order[i] == first) {
                p->order[i] = p->order[0];
                p->order[0] = first;
                break;
            }
        }
        p->position = 0;
    } else {
        p->position = first;
    }
}

bool player_play(Player *p, int index)
{
    if (index < 0 || index >= p->count)
        return false;
    p->index = index;
    p->status = PLAYBACK_PLAYING;
    p->changes++;
    p->queue_end = 0;
    build_order(p, index);
    /* Songs queued before this started still come next. */
    for (int i = 0; i < p->carried_count; i++) {
        const PlayerTrack *t = &p->carried[i];
        if (!player_enqueue(p, PLAYER_ADD_TO_QUEUE, t->path, t->title, t->artist, t->album, t->format))
            break;
    }
    drop_carried(p);
    return true;
}

void player_toggle_pause(Player *p)
{
    if (!player_current(p))
        return;
    p->status = (p->status == PLAYBACK_PLAYING) ? PLAYBACK_PAUSED : PLAYBACK_PLAYING;
}

void player_set_status(Player *p, PlaybackStatus status)
{
    if (player_current(p))
        p->status = status;
}

static bool step(Player *p, int delta)
{
    if (!player_current(p))
        return false;
    int position = p->position + delta;
    if (position >= p->count && p->shuffle && p->count > 1) {
        /* A fresh shuffle for the next round. The song just heard goes last, so it
         * isn't repeated straight away and Previous still leads back to it. */
        int last = p->index;
        build_order(p, (int)(next_random(p) % (unsigned)p->count));
        for (int i = 0; i < p->count; i++) {
            if (p->order[i] == last) {
                p->order[i] = p->order[p->count - 1];
                p->order[p->count - 1] = last;
                break;
            }
        }
        position = 0;
    }
    /* Going back: songs already heard don't count as queued any more. */
    if (delta < 0 && p->queue_end <= p->position + 1)
        p->queue_end = 0;
    p->position = (position % p->count + p->count) % p->count;
    p->index = p->order[p->position];
    if (p->status == PLAYBACK_STOPPED)
        p->status = PLAYBACK_PLAYING;
    p->changes++;
    return true;
}

bool player_next(Player *p)
{
    return step(p, 1);
}

bool player_prev(Player *p)
{
    return step(p, -1);
}

bool player_advance(Player *p)
{
    if (!player_current(p))
        return false;
    if (p->repeat == REPEAT_ONE) {
        p->changes++;
        return true;
    }
    if (p->repeat == REPEAT_OFF && p->position == p->count - 1) {
        p->position = 0;
        p->index = p->order[0];
        p->status = PLAYBACK_PAUSED;
        p->changes++;
        return false;
    }
    return step(p, 1);
}

void player_set_shuffle(Player *p, bool on)
{
    if (p->shuffle == on)
        return;
    p->shuffle = on;
    p->queue_id++;
    if (player_current(p))
        build_order(p, p->index);
}

void player_set_repeat(Player *p, RepeatMode mode)
{
    p->repeat = mode;
}

const PlayerTrack *player_current(const Player *p)
{
    if (p->index < 0 || p->index >= p->count)
        return NULL;
    return &p->tracks[p->index];
}

bool player_is_current(const Player *p, const char *path)
{
    const PlayerTrack *track = player_current(p);
    return track && strcmp(track->path, path) == 0;
}

static void replace_text(char **slot, const char *text)
{
    char *copy = text_dup(text);
    if (!copy)
        return;
    free(*slot);
    *slot = copy;
}

void player_rename_track(Player *p, const char *path, const char *title, const char *artist, const char *album)
{
    bool changed = false;
    for (int i = 0; i < p->count; i++) {
        PlayerTrack *t = &p->tracks[i];
        if (strcmp(t->path, path) != 0)
            continue;
        replace_text(&t->title, title);
        replace_text(&t->artist, artist);
        replace_text(&t->album, album);
        changed = true;
    }
    if (changed)
        p->changes++; /* redraw the upper screen */
}

const PlayerTrack *player_peek_next(const Player *p)
{
    if (p->index < 0 || p->count == 0)
        return NULL;
    if (p->repeat == REPEAT_ONE)
        return &p->tracks[p->index];
    if (p->position + 1 < p->count)
        return &p->tracks[p->order[p->position + 1]];
    if (p->repeat == REPEAT_ALL && !p->shuffle)
        return &p->tracks[p->order[0]];
    return NULL;
}

/* ---- Up Next ------------------------------------------------------------------------------- */

int player_upcoming_count(const Player *p)
{
    if (!player_current(p))
        return 0;
    return p->count - p->position - 1;
}

const PlayerTrack *player_upcoming(const Player *p, int i)
{
    if (i < 0 || i >= player_upcoming_count(p))
        return NULL;
    return &p->tracks[p->order[p->position + 1 + i]];
}

int player_queued_count(const Player *p)
{
    if (!player_current(p))
        return 0;
    int n = p->queue_end - p->position - 1;
    int upcoming = player_upcoming_count(p);
    return n < 0 ? 0 : (n > upcoming ? upcoming : n);
}

bool player_enqueue(Player *p, PlayerQueueMode mode, const char *path, const char *title, const char *artist,
                    const char *album, AudioFormat format)
{
    if (!player_add_track(p, path, title, artist, album, format))
        return false;
    if (!player_current(p))
        return true; /* nothing playing: just the end of the list */
    int first = p->position + 1;
    int block_end = p->queue_end > first ? p->queue_end : first;
    int at = mode == PLAYER_PLAY_NEXT ? first : block_end;
    move_order(p, p->count - 1, at);
    p->queue_end = block_end + 1;
    keep_tracks_in_order(p);
    return true;
}

bool player_remove_upcoming(Player *p, int i)
{
    if (i < 0 || i >= player_upcoming_count(p))
        return false;
    int pos = p->position + 1 + i;
    int ti = p->order[pos];
    free_track(&p->tracks[ti]);
    memmove(&p->tracks[ti], &p->tracks[ti + 1], (size_t)(p->count - ti - 1) * sizeof *p->tracks);
    memmove(&p->order[pos], &p->order[pos + 1], (size_t)(p->count - pos - 1) * sizeof *p->order);
    p->count--;
    for (int k = 0; k < p->count; k++)
        if (p->order[k] > ti)
            p->order[k]--;
    if (p->index > ti)
        p->index--;
    if (pos < p->queue_end)
        p->queue_end--;
    return true;
}

bool player_move_upcoming(Player *p, int from, int to)
{
    int n = player_upcoming_count(p);
    if (from < 0 || from >= n || to < 0 || to >= n)
        return false;
    if (from == to)
        return true;
    int a = p->position + 1 + from;
    int b = p->position + 1 + to;
    /* Moving into or out of the queued songs changes where they end. */
    bool was_queued = a < p->queue_end;
    move_order(p, a, b);
    if (was_queued && b >= p->queue_end)
        p->queue_end--;
    else if (!was_queued && b < p->queue_end)
        p->queue_end++;
    keep_tracks_in_order(p);
    return true;
}

bool player_jump_to_upcoming(Player *p, int i)
{
    if (i < 0 || i >= player_upcoming_count(p))
        return false;
    p->position += 1 + i;
    p->index = p->order[p->position];
    p->status = PLAYBACK_PLAYING;
    p->changes++;
    return true;
}

void player_clear_upcoming(Player *p, bool queued_only)
{
    int n = queued_only ? player_queued_count(p) : player_upcoming_count(p);
    if (n <= 0)
        return;
    int first = p->position + 1;
    int *moved = malloc((size_t)p->count * sizeof *moved); /* each track's new index, or -1: removed */
    if (!moved) {
        for (int i = n - 1; i >= 0; i--)
            player_remove_upcoming(p, i);
        return;
    }
    memset(moved, 0, (size_t)p->count * sizeof *moved);
    for (int i = first; i < first + n; i++)
        moved[p->order[i]] = -1;
    int kept = 0;
    for (int i = 0; i < p->count; i++) {
        if (moved[i] < 0) {
            free_track(&p->tracks[i]);
            continue;
        }
        moved[i] = kept;
        p->tracks[kept++] = p->tracks[i];
    }
    memmove(&p->order[first], &p->order[first + n], (size_t)(p->count - first - n) * sizeof *p->order);
    for (int i = 0; i < kept; i++)
        p->order[i] = moved[p->order[i]];
    p->index = moved[p->index];
    p->count = kept;
    p->queue_end = 0;
    free(moved);
}

PlayerRemoved *player_copy_upcoming(const Player *p, int first, int count)
{
    if (first < 0 || count <= 0 || first + count > player_upcoming_count(p))
        return NULL;
    PlayerRemoved *list = calloc((size_t)count, sizeof *list);
    if (!list)
        return NULL;
    for (int i = 0; i < count; i++) {
        const PlayerTrack *t = player_upcoming(p, first + i);
        list[i].place = p->position + 1 + first + i;
        list[i].queued = first + i < player_queued_count(p);
        list[i].track = (PlayerTrack){ text_dup(t->path), text_dup(t->title), text_dup(t->artist),
                                       text_dup(t->album), t->format };
        if (!list[i].track.path || !list[i].track.title || !list[i].track.artist || !list[i].track.album) {
            player_free_removed(list, i + 1);
            return NULL;
        }
    }
    return list;
}

void player_free_removed(PlayerRemoved *list, int count)
{
    for (int i = 0; list && i < count; i++)
        free_track(&list[i].track);
    free(list);
}

int player_restore_upcoming(Player *p, const PlayerRemoved *list, int count)
{
    if (!player_current(p))
        return 0;
    int before = p->count;
    int queued = player_queued_count(p);
    int n = 0;
    while (n < count && player_add_track(p, list[n].track.path, list[n].track.title, list[n].track.artist,
                                         list[n].track.album, list[n].track.format))
        n++;
    int *order = malloc((size_t)p->count * sizeof *order);
    if (!order)
        return n; /* at the end of the list instead */
    int out = 0, next = 0;
    for (int i = 0; i < before; i++) {
        /* Never before the current song, which may have moved on since. */
        while (i > p->position && next < n && list[next].place <= out)
            order[out++] = before + next++;
        order[out++] = p->order[i];
    }
    while (next < n)
        order[out++] = before + next++;
    memcpy(p->order, order, (size_t)p->count * sizeof *order);
    free(order);
    for (int i = 0; i < n; i++)
        queued += list[i].queued;
    p->queue_end = queued ? p->position + 1 + queued : 0;
    keep_tracks_in_order(p);
    return n;
}

void player_carry_queue(Player *p)
{
    drop_carried(p);
    int n = player_queued_count(p);
    if (n == 0)
        return;
    p->carried = calloc((size_t)n, sizeof *p->carried);
    if (!p->carried)
        return;
    for (int i = 0; i < n; i++) {
        const PlayerTrack *t = player_upcoming(p, i);
        PlayerTrack c = { text_dup(t->path), text_dup(t->title), text_dup(t->artist), text_dup(t->album), t->format };
        if (!c.path || !c.title || !c.artist || !c.album) {
            free_track(&c);
            break;
        }
        p->carried[p->carried_count++] = c;
    }
}
