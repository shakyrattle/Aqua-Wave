#ifndef SHARE_H
#define SHARE_H

/*
 * Sending songs, folders and playlists from one 3DS to another (Local share).
 *
 * Portable: plain C and file functions, unit-tested on the host. The radio
 * itself (the 3DS's local wireless, as Download Play uses) is in sharelink.c;
 * this is what goes over it, through two callbacks that send and receive one
 * packet at a time.
 *
 * What is sent is an offer: a list of files (paths inside the Music folder,
 * with their sizes), its title, and for a playlist the order of its songs.
 * A song brings its lyrics files and its folder's cover picture with it.
 *
 * On the air it is one stream of bytes, from the sender to the receiver: the
 * offer first, then (once the receiver accepts) every file's bytes one after
 * the other. Packets can be lost, so the receiver says how far it has got
 * (ACK) and where the first gap ends; it keeps packets that arrive after a
 * gap, so the sender resends only what went missing. How much is sent ahead
 * (the window) doubles at the start and then grows slowly while things go
 * well, and halves when packets go missing. Over a link that never loses
 * anything (a TCP connection on Wi-Fi) the window stays wide open.
 *
 * The receiver leaves out files it already has (same place, same size) and
 * never replaces one: a different file with the same name arrives as
 * "Name (2).mp3". Each file is written next to its place as "Name.part" and
 * renamed when complete, so a dropped connection leaves no broken songs.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define SHARE_PACKET_MAX   1400          /* bytes in one packet: fits a local wireless data frame (1478) */
#define SHARE_HEADER       16            /* of those, the header */
#define SHARE_MAX_FILES    4000
#define SHARE_TITLE_MAX    96
#define SHARE_PATH_MAX     512           /* a file's path inside the Music folder */
#define SHARE_WINDOW_BYTES (256 * 1024)  /* most bytes sent ahead of the receiver's ACK (a power of two) */
#define SHARE_HOLD_RANGES  64            /* receiver: gaps it can keep packets across */

typedef enum {
    SHARE_KIND_SONGS,     /* songs (one, an album's or an artist's) */
    SHARE_KIND_FOLDER,    /* a folder and everything in it */
    SHARE_KIND_PLAYLIST   /* a playlist and its songs */
} ShareKind;

typedef struct {
    char    *rel;    /* path inside the Music folder, '/'-separated */
    char    *src;    /* the sender's file (NULL on the receiver) */
    uint64_t size;
} ShareFile;

typedef struct {
    ShareKind  kind;
    char       title[SHARE_TITLE_MAX];  /* the album, artist, folder, playlist or song */
    ShareFile *files;
    int        count;
    int        capacity;
    int       *order;                   /* playlist: its songs, as indices into files */
    int        order_count;
    uint64_t   total;                   /* bytes in all files */
    bool       too_many;                /* files were left out past SHARE_MAX_FILES */
} ShareOffer;

void share_offer_init(ShareOffer *o, ShareKind kind, const char *title);
void share_offer_free(ShareOffer *o);

/*
 * Adds a file (once: the same place twice is kept once). `music_root` is the Music folder: the file's place in it is
 * kept; a file outside it goes into "Received". Returns its index, or -1 (missing, unreadable or too many).
 */
int  share_offer_add_file(ShareOffer *o, const char *path, const char *music_root);
/* A song, with its lyrics files (.ttml, .lrc, .txt) and its folder's cover picture, if any. Returns its index. */
int  share_offer_add_song(ShareOffer *o, const char *path, const char *music_root);
/* Everything in a folder and the folders inside it (hidden files left out). Returns how many files were added. */
int  share_offer_add_folder(ShareOffer *o, const char *dir, const char *music_root);
/* Playlist: the next song in its order (an index from share_offer_add_song). */
void share_offer_add_order(ShareOffer *o, int index);

/* The offer as bytes, and back. Decoding checks everything: false for anything malformed. */
unsigned char *share_offer_encode(const ShareOffer *o, size_t *out_len);
bool share_offer_decode(ShareOffer *o, const unsigned char *data, size_t len);

/*
 * A path from the other 3DS made safe to write inside the Music folder: no "..", no empty parts, no characters the
 * SD card can't take (replaced with '_'), no spaces or dots at the end of a name. False if nothing is left of it.
 */
bool share_safe_path(char *out, size_t out_size, const char *rel);

/* ---- The two ends --------------------------------------------------------------------------- */

typedef struct {
    /* One packet. False when it couldn't go (it is tried again later). */
    bool   (*send)(void *context, const void *data, size_t len);
    size_t (*receive)(void *context, void *data, size_t size);  /* one packet, or 0 when none is waiting */
    void    *context;
    void   (*flush)(void *context);  /* optional: called at the end of each step (send what was gathered) */
    bool     reliable;               /* nothing is ever lost or reordered (TCP): no resending */
} ShareLink;

typedef enum {
    SHARE_WAITING,     /* sender: for a receiver; receiver: for the sender's answer */
    SHARE_OFFERING,    /* sender: the offer is going across, waiting for the answer */
    SHARE_OFFERED,     /* receiver: the offer has arrived, waiting for the user */
    SHARE_SENDING,     /* the files are going across */
    SHARE_DONE,
    SHARE_DECLINED,    /* the receiver said no */
    SHARE_CANCELLED,   /* stopped on this 3DS */
    SHARE_STOPPED,     /* stopped on the other 3DS */
    SHARE_FAILED       /* see `error` */
} ShareState;

/* How it is going, for the screens. */
typedef struct {
    ShareState state;
    int        files;          /* in the offer */
    int        files_done;     /* sent / received so far (receiver: including those it already had) */
    int        files_skipped;  /* receiver: already there */
    uint64_t   total;          /* bytes to send (receiver: once it accepted, without the skipped files) */
    uint64_t   done;
    char       current[SHARE_PATH_MAX];  /* the file going across now */
    char       error[160];
} ShareProgress;

typedef struct {
    ShareLink      link;
    ShareState     state;
    ShareOffer    *offer;
    unsigned char *manifest;
    size_t         manifest_len;
    bool          *skip;           /* files the receiver already has */
    uint64_t       end;            /* the whole stream's length, once accepted */
    /* The window: bytes from `base` (acknowledged) to `filled` are kept in `ring` for resending. */
    unsigned char *ring;
    uint64_t       base, next, filled;
    float          window;         /* packets in flight allowed */
    float          threshold;      /* the window doubles each round trip below this, then grows slowly */
    uint64_t       recover;        /* after a loss: the window isn't cut again until `base` passes this */
    uint64_t       repaired;       /* gaps up to here were resent */
    uint64_t       repaired_fresh; /* ...and up to here at least once (a gap seen for the first time is a loss) */
    uint64_t       repair_base;    /* the first gap (at `base`) was last resent at repair_ms */
    uint32_t       repair_ms;
    uint64_t       lost;           /* bytes lost in this round of losses (until `base` passes `recover`) */
    bool           cut;            /* the window was cut in this round */
    uint64_t       probe_end;      /* timing a round trip: when the bytes up to here are acknowledged */
    uint32_t       probe_ms;
    uint32_t       rtt_ms;         /* smoothed round trip (0 until measured) */
    uint64_t       held;           /* bytes the receiver holds past a gap (they aren't in flight) */
    int            progress_file;  /* sender_progress: the files fully acknowledged so far, and their bytes */
    uint64_t       progress_pos;
    uint32_t       last_progress;  /* ms: when `base` last moved */
    uint32_t       last_heard;     /* ms: when the receiver last said anything */
    uint32_t       session;
    /* Reading the files in order */
    int            file;           /* the one being read */
    uint64_t       file_left;
    FILE          *fp;
    bool           short_read;     /* a file was shorter than offered (padded) */
    ShareProgress  progress;
} ShareSender;

/* `offer` must outlive the sender. `session` is any number both ends will see (to ignore strays). */
bool share_sender_init(ShareSender *s, const ShareLink *link, ShareOffer *offer, uint32_t session, uint32_t now_ms);
void share_sender_step(ShareSender *s, uint32_t now_ms);
void share_sender_cancel(ShareSender *s);
void share_sender_free(ShareSender *s);

typedef struct {
    ShareLink      link;
    ShareState     state;
    const char    *music_root;
    uint32_t       session;        /* learnt from the sender's first packet */
    bool           have_session;
    unsigned char *manifest;       /* the offer as it arrives */
    size_t         manifest_len, manifest_cap;
    ShareOffer     offer;          /* once it has all arrived */
    bool          *skip;
    char         **dest;           /* where each file goes (or is, if skipped) */
    uint64_t       got;            /* bytes of the stream received in order */
    uint64_t       end;
    bool           ack_now;        /* answer at once (a gap, a repeat, the end) */
    uint64_t       unacked;        /* bytes taken since the last ACK */
    uint32_t       last_hello, last_ack_sent, last_heard, last_accept;
    /* Packets that arrived past a gap, kept until it is filled: bytes at stream offset o are at hold[o % window]. */
    unsigned char *hold;
    struct { uint64_t start, end; } held[SHARE_HOLD_RANGES];  /* in order, apart */
    int            held_count;
    int            file;           /* the one being written */
    uint64_t       file_left;
    FILE          *fp;
    char           part[SHARE_PATH_MAX + 300];
    long long    (*free_bytes)(void);  /* free space on the SD card, or -1 if unknown */
    ShareProgress  progress;
} ShareReceiver;

void share_receiver_init(ShareReceiver *r, const ShareLink *link, const char *music_root,
                         long long (*free_bytes)(void), uint32_t now_ms);
void share_receiver_step(ShareReceiver *r, uint32_t now_ms);
/* While SHARE_OFFERED: false (with progress.error) when there isn't room for it on the SD card. */
bool share_receiver_accept(ShareReceiver *r, uint32_t now_ms);
void share_receiver_decline(ShareReceiver *r);
void share_receiver_cancel(ShareReceiver *r);
void share_receiver_free(ShareReceiver *r);

/* After SHARE_DONE: where each of the offer's files now is on this 3DS (the playlist's songs among them). */
const char *share_receiver_path(const ShareReceiver *r, int index);

/* How long without a word from the other 3DS before giving up. */
#define SHARE_SILENCE_MS 15000u

#endif
