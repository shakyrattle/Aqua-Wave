#ifndef SHARELINK_H
#define SHARELINK_H

/*
 * Local share on the 3DS: two consoles, one sending songs, a folder or a
 * playlist, the other receiving them into its Music folder. What goes across,
 * and how, is share.c; this runs it on a thread of its own, so the screens and
 * the music carry on. It goes one of two ways, chosen on both consoles:
 *
 * - Local wireless (the radio Download Play and local multiplayer use; no
 *   router or internet): the sender hosts a small network named by what it
 *   offers, with a code to tell consoles apart; the receiver looks for such
 *   networks and joins one.
 * - Wi-Fi: both on the same Wi-Fi network. The sender says what it offers on
 *   the network (UDP broadcasts, answering the receiver's questions too) and
 *   waits for a TCP connection; the receiver lists the senders it hears and
 *   connects to one.
 */

#include <stdbool.h>
#include <stdint.h>

#include "share.h"

typedef enum {
    LINK_MEDIUM_LOCAL,  /* local wireless */
    LINK_MEDIUM_WIFI    /* the same Wi-Fi network */
} LinkMedium;

typedef enum {
    LINK_OFF,
    LINK_PREPARING,   /* sender: listing the files (and waiting for sharelink_use) */
    LINK_HOSTING,     /* sender: waiting for another 3DS to join */
    LINK_SCANNING,    /* receiver: looking for 3DS consoles sending */
    LINK_CONNECTING,  /* receiver: joining one */
    LINK_ACTIVE,      /* connected: see progress */
    LINK_ERROR        /* see error */
} LinkPhase;

/* A 3DS found sending, as the receiver sees it. */
typedef struct {
    char      name[32];                /* the console's user name */
    char      title[SHARE_TITLE_MAX];
    ShareKind kind;
    int       files;
    uint64_t  total;
    unsigned  code;                    /* four digits, also shown on the sender */
} LinkFound;

#define LINK_FOUND_MAX 6

typedef struct {
    bool          sending;
    LinkMedium    medium;
    bool          medium_chosen;      /* sharelink_use was called */
    LinkPhase     phase;
    ShareProgress progress;           /* while LINK_ACTIVE (and after) */
    /* What is sent (sender), or what was chosen (receiver). */
    char          title[SHARE_TITLE_MAX];
    ShareKind     kind;
    int           files;
    uint64_t      total;
    unsigned      code;
    bool          too_many;            /* sender: only the first SHARE_MAX_FILES files go */
    char          peer[32];            /* the other console's name, once connected */
    LinkFound     found[LINK_FOUND_MAX];
    int           found_count;
    uint32_t      moving_ms;           /* when the files started going across (for the speed) */
    char          error[320];
} LinkStatus;

/* What to send: songs (or a playlist's, in its order), or a folder. The lists are copied. */
typedef struct {
    ShareKind          kind;
    const char        *title;
    const char *const *songs;
    int                song_count;
    const char        *folder;
    const char        *music_root;
} LinkRequest;

/* Both start waiting for sharelink_use (the sender lists its files meanwhile). */
bool sharelink_send(const LinkRequest *request);
bool sharelink_receive(const char *music_root);
/* Goes ahead over local wireless or Wi-Fi. */
void sharelink_use(LinkMedium medium);
/* Receiver: join the sender in found[index]. */
void sharelink_pick(int index);
void sharelink_accept(void);
void sharelink_decline(void);
/* Stops what is going on (the other console is told). */
void sharelink_cancel(void);
/* Ends local share altogether (waits for its thread). */
void sharelink_close(void);
void sharelink_status(LinkStatus *out);

/*
 * Receiver, after it is done (and before sharelink_close): the offer that came, and where each of its files is now (for
 * making a received playlist).
 */
const ShareOffer *sharelink_received_offer(void);
const char       *sharelink_received_path(int index);

#endif
