#ifndef PLAYER_H
#define PLAYER_H

/*
 * Playback queue and intent: which songs are queued, which one is current,
 * and whether the listener wants it playing or paused.
 *
 * Portable: no 3DS dependencies, unit-tested on the host (see tests/).
 * The audio engine (audio.c) does the actual decoding and output; the app
 * keeps the two in step.
 */

#include <stdbool.h>

#include "formats.h"

#define PLAYER_PATH_MAX  768
#define PLAYER_TITLE_MAX 256

typedef enum {
    PLAYBACK_STOPPED,
    PLAYBACK_PLAYING,
    PLAYBACK_PAUSED
} PlaybackStatus;

/* What happens when a song ends. */
typedef enum {
    REPEAT_OFF,   /* stop after the last song */
    REPEAT_ALL,   /* start again from the first (the default) */
    REPEAT_ONE    /* play the same song again */
} RepeatMode;

/* Where the queue came from, so "Now playing" can lead back to it. */
typedef enum {
    PLAY_CONTEXT_NONE,
    PLAY_CONTEXT_FOLDER,   /* key: folder path */
    PLAY_CONTEXT_SONGS,    /* every song */
    PLAY_CONTEXT_ARTIST,   /* key: artist name */
    PLAY_CONTEXT_ALBUM,    /* key: album name */
    PLAY_CONTEXT_PLAYLIST, /* key: playlist file */
    PLAY_CONTEXT_AUTO      /* key: "recent", "most played" or "favorites" (an automatic playlist) */
} PlayContext;

typedef struct {
    char       *path;    /* full path of the file */
    char       *title;   /* display title */
    char       *artist;  /* "" when unknown */
    char       *album;   /* "" when unknown */
    AudioFormat format;
} PlayerTrack;

typedef struct {
    PlayerTrack   *tracks;
    int            count;
    int            capacity;
    int            index;          /* current track, or -1 */
    PlaybackStatus status;
    unsigned       changes;        /* increases whenever the current track changes */
    PlayContext    context;
    char           context_key[PLAYER_PATH_MAX];
    char           context_title[PLAYER_TITLE_MAX];

    /* Play order: the queue order, or a shuffled one. */
    bool           shuffle;
    RepeatMode     repeat;
    int           *order;          /* order[position] = track index */
    int            position;       /* where the current track is in `order` */
    unsigned       seed;           /* shuffle randomness */

    /* Songs the listener queued play right after the current one, in the order queued. */
    unsigned       queue_id;       /* changes when the queue is another one (or in another order) altogether */
    int            queue_end;      /* order position just after them (nothing queued when <= position + 1) */
    PlayerTrack   *carried;        /* queued songs kept for the next player_play (see player_carry_queue) */
    int            carried_count;
} Player;

typedef enum {
    PLAYER_PLAY_NEXT,     /* right after the current song */
    PLAYER_ADD_TO_QUEUE   /* after the songs already queued */
} PlayerQueueMode;

void player_init(Player *p);
void player_free(Player *p);

/* Empties the queue and stops. */
void player_clear(Player *p);

/* Describes where the queue comes from. */
void player_set_context(Player *p, PlayContext context, const char *key, const char *title);

/* Appends a track. Returns false when out of memory. */
bool player_add_track(Player *p, const char *path, const char *title, const char *artist,
                      const char *album, AudioFormat format);

/* Makes `index` the current track and starts playing it. */
bool player_play(Player *p, int index);

/* Switches between playing and paused. Does nothing without a current track. */
void player_toggle_pause(Player *p);
void player_set_status(Player *p, PlaybackStatus status);

/* Moves to the next/previous track in play order, wrapping around. Keeps play/pause status. */
bool player_next(Player *p);
bool player_prev(Player *p);

/*
 * The current song finished: moves on according to the repeat mode.
 * Returns true if something should play next; false when playback stops
 * (repeat off, after the last song: the first song is made current, paused).
 */
bool player_advance(Player *p);

/*
 * The song player_advance() would move to, without moving: the same song for
 * repeat one, NULL at the end with repeat off, and NULL when a new shuffled
 * round would start (its order isn't chosen yet).
 */
const PlayerTrack *player_peek_next(const Player *p);

/* Shuffle keeps the current song and shuffles the rest after it. */
void player_set_shuffle(Player *p, bool on);
void player_set_repeat(Player *p, RepeatMode mode);

/* Updates the details shown for every queued copy of the song at `path`. */
void player_rename_track(Player *p, const char *path, const char *title, const char *artist, const char *album);

/*
 * Queues a song (see PlayerQueueMode). Without a current song it is just added
 * at the end. Returns false when out of memory.
 */
bool player_enqueue(Player *p, PlayerQueueMode mode, const char *path, const char *title, const char *artist,
                    const char *album, AudioFormat format);

/* Up Next: the songs after the current one, in play order. */
int                player_upcoming_count(const Player *p);
const PlayerTrack *player_upcoming(const Player *p, int i);
int                player_queued_count(const Player *p);   /* the first ones of them were queued by the listener */

/* Editing Up Next (i counts from the song after the current one). */
bool player_remove_upcoming(Player *p, int i);
bool player_move_upcoming(Player *p, int from, int to);
bool player_jump_to_upcoming(Player *p, int i);           /* makes it the current song, playing */
void player_clear_upcoming(Player *p, bool queued_only);

/* Undo: copies of songs about to be removed from Up Next, and putting them back where they were. */
typedef struct {
    int         place;    /* in play order */
    bool        queued;   /* one of those the listener queued */
    PlayerTrack track;
} PlayerRemoved;

PlayerRemoved *player_copy_upcoming(const Player *p, int first, int count); /* NULL when out of memory */
void           player_free_removed(PlayerRemoved *list, int count);
/* Returns how many were put back. Only for the same queue: see Player.queue_id. */
int            player_restore_upcoming(Player *p, const PlayerRemoved *list, int count);

/*
 * Starting something new keeps what the listener queued: call this before
 * player_clear, and the next player_play queues those songs again.
 */
void player_carry_queue(Player *p);

/* The current track, or NULL. */
const PlayerTrack *player_current(const Player *p);

/* True when the file at `path` is the current track. */
bool player_is_current(const Player *p, const char *path);

#endif
