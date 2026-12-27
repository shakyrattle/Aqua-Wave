#include "sharelink.h"

#include <3ds.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "net.h"
#include "lang.h"

/*
 * Two ways across (see sharelink.h); share.c's engine runs over either through
 * a ShareLink.
 *
 * Local wireless (libctru's UDS service): the sender creates a network that
 * carries a short description of the offer in its beacon (the "application
 * data", read by consoles scanning), the receiver joins it, and the two send
 * each other data frames on one channel.
 *
 * Wi-Fi: UDP on DISCOVERY_PORT finds the senders (each says what it offers
 * every second, and at once when a receiver asks), then a TCP connection
 * carries the engine's packets, each with its length in front.
 */

#define WLAN_COMM_ID    0x41715761u   /* this app's networks only ("AqWa") */
#define DATA_CHANNEL    1
#define SHAREDMEM_BIG   0x21000       /* room for the biggest receive buffer below (page-aligned) */
#define SHAREDMEM_SMALL 0xA000
#define SCAN_BUFFER     0x4000
#define THREAD_STACK    (32 * 1024)
#define LINGER_MS       1500u         /* after the end, keep answering so the last ACKs get across */

#define DISCOVERY_PORT  47201         /* UDP: who is sending */
#define DATA_PORT       47202         /* TCP: the transfer (the next few are tried if it is taken) */
#define TCP_BUFFER      (128 * 1024)  /* gathered packets each way */
#define FOUND_STALE_MS  4000u         /* a Wi-Fi sender not heard for this long leaves the list */

/* The receive buffers tried for local wireless, biggest first (a big one rides out SD card writes). */
static const u32 k_recv_sizes[] = { 0x20000, 0x10000, 0x8000, UDS_DEFAULT_RECVBUFSIZE };
#define RECV_SIZES (sizeof k_recv_sizes / sizeof k_recv_sizes[0])

static const char k_passphrase[] = "Aqua Wave local share 1 - b7e2c9415d";

/* The beacon's description: "AWSH", version, kind, code, files, bytes, title. */
typedef struct {
    char     magic[4];
    uint8_t  version;
    uint8_t  kind;
    uint16_t code;
    uint32_t files;
    uint64_t total;
    char     title[SHARE_TITLE_MAX];
} __attribute__((packed)) Beacon;

/* On Wi-Fi: the same, with the TCP port and the console's name. A receiver's question is just "AWWQ". */
typedef struct {
    Beacon   b;
    uint16_t port;
    char     name[32];
} __attribute__((packed)) WifiBeacon;

typedef enum { CMD_NONE, CMD_USE, CMD_PICK, CMD_ACCEPT, CMD_DECLINE, CMD_CANCEL } Command;

typedef struct {
    uint32_t ip;      /* network byte order */
    uint16_t port;
    uint32_t seen;    /* ms */
} WifiPeer;

static struct {
    Thread          thread;
    volatile bool   quit;
    LightLock       lock;
    bool            lock_ready;
    bool            open;
    LinkStatus      status;          /* shared with the main thread (under lock) */
    Command         command;
    int             pick;
    LinkMedium      medium;          /* set before CMD_USE, then read-only */
    bool            net_held;        /* net_acquire was called (main thread) */
    /* Thread-only state */
    bool            sending;
    char            music_root[256];
    ShareKind       kind;
    char            title[SHARE_TITLE_MAX];
    char          **songs;
    int             song_count;
    char           *folder;
    ShareOffer      offer;
    ShareSender     sender;
    ShareReceiver   receiver;
    bool            engine_ready;
    /* Local wireless */
    bool            uds_ready, network_up;
    udsBindContext  bind;
    u16             peer_node;
    udsNetworkScanInfo *networks;    /* the last scan's (for joining one) */
    size_t          network_count;
    int             found_map[LINK_FOUND_MAX];  /* found[i] is networks[found_map[i]] */
    /* Wi-Fi */
    int             udp_fd, listen_fd, tcp_fd;
    bool            tcp_closed;      /* the other console hung up */
    char            tcp_detail[40];  /* how that showed (for the message) */
    unsigned char  *out, *in;        /* TCP_BUFFER each */
    size_t          out_len, in_len;
    WifiPeer        peers[LINK_FOUND_MAX];
    LinkFound       wifi_found[LINK_FOUND_MAX];
    int             peer_count;
} s = { .udp_fd = -1, .listen_fd = -1, .tcp_fd = -1 };

static uint32_t now_ms(void)
{
    return (uint32_t)osGetTime();
}

/* ---- Status (under the lock) --------------------------------------------------------------- */

static void lock(void)
{
    LightLock_Lock(&s.lock);
}

static void unlock(void)
{
    LightLock_Unlock(&s.lock);
}

static void set_phase(LinkPhase phase, const char *error)
{
    lock();
    s.status.phase = phase;
    if (error)
        snprintf(s.status.error, sizeof s.status.error, "%s", error);
    unlock();
}

static Command take_command(int *pick)
{
    lock();
    Command c = s.command;
    if (pick)
        *pick = s.pick;
    s.command = CMD_NONE;
    unlock();
    return c;
}

static long long sd_free_bytes(void)
{
    FS_ArchiveResource resource;
    if (R_FAILED(FSUSER_GetSdmcArchiveResource(&resource)))
        return -1;
    return (long long)resource.freeClusters * (long long)resource.clusterSize;
}

/* This console's name (System Settings > Other Settings > Profile > User Name). */
static void own_name(char *out, size_t size)
{
    snprintf(out, size, "A 3DS");
    if (R_FAILED(cfguInit()))
        return;
    u16 name[14];
    memset(name, 0, sizeof name);
    if (R_SUCCEEDED(CFGU_GetConfigInfoBlk2(sizeof name, 0x000A0000, name))) {
        name[13] = 0;
        uint8_t utf8[64];
        memset(utf8, 0, sizeof utf8);
        ssize_t len = utf16_to_utf8(utf8, name, sizeof utf8 - 1);
        if (len > 0 && utf8[0])
            snprintf(out, size, "%s", (const char *)utf8);
    }
    cfguExit();
}

/* ---- Local wireless ------------------------------------------------------------------------- */

static bool radio_send(void *context, const void *data, size_t len)
{
    (void)context;
    u16 to = s.sending ? (s.peer_node ? s.peer_node : UDS_BROADCAST_NETWORKNODEID) : UDS_HOST_NETWORKNODEID;
    return R_SUCCEEDED(udsSendTo(to, DATA_CHANNEL, UDS_SENDFLAG_Default, data, len));
}

static size_t radio_receive(void *context, void *data, size_t size)
{
    (void)context;
    size_t got = 0;
    u16 from = 0;
    if (R_FAILED(udsPullPacket(&s.bind, data, size, &got, &from)))
        return 0;
    if (got && s.sending && !s.peer_node && from != UDS_HOST_NETWORKNODEID)
        s.peer_node = from; /* the receiver: send to it alone (frames to one console are resent by the radio) */
    return got;
}

static const ShareLink k_radio_link = { radio_send, radio_receive, NULL, NULL, false };

static bool radio_start(void)
{
    if (s.uds_ready)
        return true;
    if (R_FAILED(udsInit(SHAREDMEM_BIG, NULL)) && R_FAILED(udsInit(SHAREDMEM_SMALL, NULL)))
        return false;
    s.uds_ready = true;
    return true;
}

static void radio_stop(void)
{
    if (s.network_up) {
        if (s.sending)
            udsDestroyNetwork();
        else
            udsDisconnectNetwork();
        udsUnbind(&s.bind);
        s.network_up = false;
    }
    if (s.uds_ready) {
        udsExit();
        s.uds_ready = false;
    }
}

static void node_name(const udsNodeInfo *node, char *out, size_t size)
{
    char name[64] = "";
    if (R_FAILED(udsGetNodeInfoUsername(node, name)) || !name[0])
        snprintf(name, sizeof name, "A 3DS");
    snprintf(out, size, "%s", name);
}

static void fill_beacon(Beacon *b, unsigned code)
{
    memset(b, 0, sizeof *b);
    memcpy(b->magic, "AWSH", 4);
    b->version = 1;
    b->kind = (uint8_t)s.kind;
    b->code = (uint16_t)code;
    b->files = (uint32_t)s.offer.count;
    b->total = s.offer.total;
    snprintf(b->title, sizeof b->title, "%s", s.offer.title);
}

static bool beacon_ok(Beacon *b)
{
    b->title[sizeof b->title - 1] = '\0';
    return memcmp(b->magic, "AWSH", 4) == 0 && b->version == 1 && b->kind <= SHARE_KIND_PLAYLIST;
}

static void found_from_beacon(LinkFound *f, const Beacon *b, const char *name)
{
    memset(f, 0, sizeof *f);
    snprintf(f->name, sizeof f->name, "%s", name);
    snprintf(f->title, sizeof f->title, "%s", b->title);
    f->kind = (ShareKind)b->kind;
    f->files = (int)b->files;
    f->total = b->total;
    f->code = b->code;
}

static bool host_network(unsigned code)
{
    udsNetworkStruct network;
    udsGenerateDefaultNetworkStruct(&network, WLAN_COMM_ID, 0, 2);
    Result r = -1;
    for (size_t i = 0; i < RECV_SIZES && R_FAILED(r); i++)
        r = udsCreateNetwork(&network, k_passphrase, sizeof k_passphrase, &s.bind, DATA_CHANNEL, k_recv_sizes[i]);
    if (R_FAILED(r))
        return false;
    s.network_up = true;
    Beacon b;
    fill_beacon(&b, code);
    udsSetApplicationData(&b, sizeof b);
    return true;
}

static void radio_scan(void)
{
    u8 *buffer = malloc(SCAN_BUFFER);
    if (!buffer)
        return;
    memset(buffer, 0, SCAN_BUFFER);
    udsNetworkScanInfo *networks = NULL;
    size_t count = 0;
    Result r = udsScanBeacons(buffer, SCAN_BUFFER, &networks, &count, WLAN_COMM_ID, 0, NULL, false);
    free(buffer);
    if (R_FAILED(r)) {
        free(networks);
        return;
    }
    free(s.networks);
    s.networks = networks;
    s.network_count = count;

    LinkFound found[LINK_FOUND_MAX];
    int n = 0;
    for (size_t i = 0; i < count && n < LINK_FOUND_MAX; i++) {
        Beacon b;
        size_t got = 0;
        if (R_FAILED(udsGetNetworkStructApplicationData(&networks[i].network, &b, sizeof b, &got)) ||
            got != sizeof b || !beacon_ok(&b))
            continue;
        char name[32];
        node_name(&networks[i].nodes[0], name, sizeof name);
        found_from_beacon(&found[n], &b, name);
        s.found_map[n] = (int)i;
        n++;
    }
    lock();
    memcpy(s.status.found, found, sizeof found);
    s.status.found_count = n;
    unlock();
}

static bool radio_join(int index)
{
    if (index < 0 || index >= LINK_FOUND_MAX || !s.networks)
        return false;
    int at = s.found_map[index];
    if (at < 0 || (size_t)at >= s.network_count)
        return false;
    const udsNetworkStruct *network = &s.networks[at].network;
    for (size_t attempt = 0; attempt < RECV_SIZES + 2 && !s.quit; attempt++) {
        /* The biggest receive buffer first, then smaller ones; the smallest twice more. */
        u32 size = k_recv_sizes[attempt < RECV_SIZES ? attempt : RECV_SIZES - 1];
        Result r = udsConnectNetwork(network, k_passphrase, sizeof k_passphrase, &s.bind, UDS_HOST_NETWORKNODEID,
                                     UDSCONTYPE_Client, DATA_CHANNEL, size);
        if (R_SUCCEEDED(r)) {
            s.network_up = true;
            return true;
        }
        svcSleepThread(200000000LL);
    }
    return false;
}

/* ---- Wi-Fi ---------------------------------------------------------------------------------- */

static void nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static bool would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == EINPROGRESS;
}

static void close_fd(int *fd)
{
    if (*fd >= 0)
        close(*fd);
    *fd = -1;
}

/*
 * Only a clear end counts as the other console leaving: anything else is let pass, and if the connection is really
 * gone the engine notices the silence.
 */
static bool connection_gone(void)
{
    return errno == ECONNRESET || errno == ECONNABORTED || errno == EPIPE || errno == ENOTCONN ||
           errno == ETIMEDOUT || errno == EBADF || errno == ENETDOWN || errno == EHOSTUNREACH;
}

static void mark_closed(const char *what, int error)
{
    if (s.tcp_closed)
        return;
    s.tcp_closed = true;
    snprintf(s.tcp_detail, sizeof s.tcp_detail, "%s %d", what, error);
}

/* Sends what was gathered, as far as the connection takes it now. */
static void tcp_flush(void *context)
{
    (void)context;
    size_t sent = 0;
    while (s.tcp_fd >= 0 && sent < s.out_len) {
        ssize_t n = send(s.tcp_fd, s.out + sent, s.out_len - sent, 0);
        if (n > 0) {
            sent += (size_t)n;
        } else {
            if (n < 0 && !would_block() && connection_gone())
                mark_closed("send", errno);
            break;
        }
    }
    if (sent > 0) {
        memmove(s.out, s.out + sent, s.out_len - sent);
        s.out_len -= sent;
    }
}

static bool tcp_send(void *context, const void *data, size_t len)
{
    if (s.tcp_fd < 0 || s.tcp_closed)
        return false;
    if (s.out_len + 2 + len > TCP_BUFFER) {
        tcp_flush(context);
        if (s.out_len + 2 + len > TCP_BUFFER)
            return false; /* the connection is full: the engine tries again later */
    }
    s.out[s.out_len] = (unsigned char)len;
    s.out[s.out_len + 1] = (unsigned char)(len >> 8);
    memcpy(s.out + s.out_len + 2, data, len);
    s.out_len += 2 + len;
    return true;
}

/* The receiver's first frame: "AWNM" and its name, for the sender's screen. */
static void peer_named(const unsigned char *frame, size_t len)
{
    char name[32];
    size_t n = len - 4 < sizeof name - 1 ? len - 4 : sizeof name - 1;
    memcpy(name, frame + 4, n);
    name[n] = '\0';
    lock();
    snprintf(s.status.peer, sizeof s.status.peer, "%s", name[0] ? name : T("A 3DS"));
    unlock();
}

static size_t tcp_receive(void *context, void *data, size_t size)
{
    (void)context;
    for (;;) {
        if (s.in_len >= 2) {
            size_t len = (size_t)s.in[0] | (size_t)s.in[1] << 8;
            if (len > SHARE_PACKET_MAX) {
                mark_closed("frame", (int)len); /* not ours */
                return 0;
            }
            if (s.in_len >= 2 + len) {
                const unsigned char *frame = s.in + 2;
                size_t got = 0;
                if (len >= 4 && memcmp(frame, "AWNM", 4) == 0) {
                    peer_named(frame, len);
                } else {
                    got = len < size ? len : size;
                    memcpy(data, frame, got);
                }
                memmove(s.in, s.in + 2 + len, s.in_len - 2 - len);
                s.in_len -= 2 + len;
                if (got)
                    return got;
                continue;
            }
        }
        if (s.tcp_fd < 0 || s.in_len == TCP_BUFFER)
            return 0;
        ssize_t n = recv(s.tcp_fd, s.in + s.in_len, TCP_BUFFER - s.in_len, 0);
        if (n > 0) {
            s.in_len += (size_t)n;
            continue;
        }
        if (n == 0)
            mark_closed("recv", 0);
        else if (!would_block() && connection_gone())
            mark_closed("recv", errno);
        return 0;
    }
}

static const ShareLink k_tcp_link = { tcp_send, tcp_receive, NULL, tcp_flush, true };

static bool wifi_buffers(void)
{
    if (!s.out)
        s.out = malloc(TCP_BUFFER);
    if (!s.in)
        s.in = malloc(TCP_BUFFER);
    s.out_len = s.in_len = 0;
    s.tcp_closed = false;
    s.tcp_detail[0] = '\0';
    return s.out && s.in;
}

static void wifi_stop(void)
{
    close_fd(&s.tcp_fd);
    close_fd(&s.listen_fd);
    close_fd(&s.udp_fd);
    free(s.out);
    free(s.in);
    s.out = s.in = NULL;
    s.out_len = s.in_len = 0;
    s.peer_count = 0;
}

static const char *const k_no_wifi = "This 3DS isn't connected to Wi-Fi. Connect both consoles to the same Wi-Fi "
                                     "network (System Settings > Internet Settings), then try again.";

/* The UDP socket both ends use to find each other. False without Wi-Fi. */
static bool wifi_discovery(void)
{
    if (!s.net_held || gethostid() == 0)
        return false;
    s.udp_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (s.udp_fd < 0)
        return false;
    int one = 1;
    setsockopt(s.udp_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(DISCOVERY_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s.udp_fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close_fd(&s.udp_fd);
        return false;
    }
    nonblocking(s.udp_fd);
    return true;
}

/* To everyone on the network: the general broadcast address, and this subnet's. */
static void wifi_broadcast(const void *data, size_t len)
{
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(DISCOVERY_PORT);
    to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendto(s.udp_fd, data, len, 0, (struct sockaddr *)&to, sizeof to);
    struct in_addr ip, mask, broadcast;
    if (SOCU_GetIPInfo(&ip, &mask, &broadcast) == 0 && broadcast.s_addr != 0 &&
        broadcast.s_addr != htonl(INADDR_BROADCAST)) {
        to.sin_addr = broadcast;
        sendto(s.udp_fd, data, len, 0, (struct sockaddr *)&to, sizeof to);
    }
}

static bool wifi_listen(uint16_t *port)
{
    s.listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (s.listen_fd < 0)
        return false;
    int one = 1;
    setsockopt(s.listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    for (uint16_t p = DATA_PORT; p < DATA_PORT + 8; p++) {
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof addr);
        addr.sin_family = AF_INET;
        addr.sin_port = htons(p);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(s.listen_fd, (struct sockaddr *)&addr, sizeof addr) == 0 && listen(s.listen_fd, 1) == 0) {
            nonblocking(s.listen_fd);
            *port = p;
            return true;
        }
    }
    close_fd(&s.listen_fd);
    return false;
}

static void tcp_tune(int fd)
{
    nonblocking(fd); /* the system's buffer sizes, as the computer transfer uses */
}

/* Receiver: what senders said on the network. */
static void wifi_listen_for_senders(uint32_t now)
{
    WifiBeacon wb;
    struct sockaddr_in from;
    socklen_t from_len = sizeof from;
    ssize_t n;
    bool changed = false;
    while ((n = recvfrom(s.udp_fd, &wb, sizeof wb, 0, (struct sockaddr *)&from, &from_len)) > 0) {
        from_len = sizeof from;
        if ((size_t)n != sizeof wb || !beacon_ok(&wb.b))
            continue;
        wb.name[sizeof wb.name - 1] = '\0';
        int i = 0;
        while (i < s.peer_count && !(s.peers[i].ip == from.sin_addr.s_addr && s.peers[i].port == wb.port))
            i++;
        if (i == s.peer_count) {
            if (s.peer_count == LINK_FOUND_MAX)
                continue;
            s.peer_count++;
        }
        s.peers[i].ip = from.sin_addr.s_addr;
        s.peers[i].port = wb.port;
        s.peers[i].seen = now;
        found_from_beacon(&s.wifi_found[i], &wb.b, wb.name[0] ? wb.name : "A 3DS");
        changed = true;
    }
    /* Senders that went quiet leave the list. */
    for (int i = 0; i < s.peer_count;) {
        if (now - s.peers[i].seen > FOUND_STALE_MS) {
            memmove(&s.peers[i], &s.peers[i + 1], (size_t)(s.peer_count - i - 1) * sizeof s.peers[0]);
            memmove(&s.wifi_found[i], &s.wifi_found[i + 1], (size_t)(s.peer_count - i - 1) * sizeof s.wifi_found[0]);
            s.peer_count--;
            changed = true;
        } else {
            i++;
        }
    }
    if (changed) {
        lock();
        memcpy(s.status.found, s.wifi_found, sizeof s.wifi_found);
        s.status.found_count = s.peer_count;
        unlock();
    }
}

static bool wifi_connect(int index)
{
    if (index < 0 || index >= s.peer_count)
        return false;
    for (int attempt = 0; attempt < 3 && !s.quit; attempt++) {
        s.tcp_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (s.tcp_fd < 0)
            return false;
        struct sockaddr_in to;
        memset(&to, 0, sizeof to);
        to.sin_family = AF_INET;
        to.sin_port = htons(s.peers[index].port);
        to.sin_addr.s_addr = s.peers[index].ip;
        /* Connected for sure before anything is sent (it is quick on a home network, or fails quickly). */
        if (connect(s.tcp_fd, (struct sockaddr *)&to, sizeof to) == 0) {
            tcp_tune(s.tcp_fd);
            return true;
        }
        close_fd(&s.tcp_fd);
        svcSleepThread(300000000LL);
    }
    return false;
}

/* ---- Sending -------------------------------------------------------------------------------- */

static bool prepare_offer(void)
{
    share_offer_init(&s.offer, s.kind, s.title);
    if (s.folder) {
        share_offer_add_folder(&s.offer, s.folder, s.music_root);
    } else {
        for (int i = 0; i < s.song_count && !s.quit; i++) {
            int index = share_offer_add_song(&s.offer, s.songs[i], s.music_root);
            if (s.kind == SHARE_KIND_PLAYLIST)
                share_offer_add_order(&s.offer, index);
        }
    }
    lock();
    s.status.files = s.offer.count;
    s.status.total = s.offer.total;
    s.status.too_many = s.offer.too_many;
    unlock();
    return s.offer.count > 0;
}

/* Waits for sharelink_use. False when cancelled first. */
static bool wait_for_medium(void)
{
    while (!s.quit) {
        Command c = take_command(NULL);
        if (c == CMD_CANCEL)
            return false;
        if (c == CMD_USE)
            return true;
        svcSleepThread(20000000LL);
    }
    return false;
}

static void sender_lost(const char *why)
{
    if (s.sender.state == SHARE_WAITING || s.sender.state == SHARE_OFFERING || s.sender.state == SHARE_SENDING) {
        s.sender.state = SHARE_FAILED;
        s.sender.progress.state = SHARE_FAILED;
        snprintf(s.sender.progress.error, sizeof s.sender.progress.error, "%s", why);
    }
}

/* Local wireless: has the receiver joined (or left)? */
static void radio_watch(bool *joined)
{
    udsConnectionStatus cs;
    if (R_FAILED(udsGetConnectionStatus(&cs)))
        return;
    if (!*joined && cs.total_nodes >= 2) {
        *joined = true;
        udsSetNewConnectionsBlocked(true, true, false); /* one receiver */
        udsNodeInfo node;
        char name[32] = "";
        for (u16 id = 2; id <= UDS_MAXNODES && !name[0]; id++)
            if ((cs.node_bitmask & (1u << (id - 1))) && R_SUCCEEDED(udsGetNodeInformation(id, &node)))
                node_name(&node, name, sizeof name);
        lock();
        snprintf(s.status.peer, sizeof s.status.peer, "%s", name);
        s.status.phase = LINK_ACTIVE;
        unlock();
    } else if (*joined && cs.total_nodes < 2 && s.sender.state != SHARE_WAITING) {
        sender_lost("The other 3DS left (out of range, or its wireless was turned off).");
    }
}

/* Wi-Fi, until a receiver connects: say what is offered (every second, and to anyone asking); take the first. */
static void wifi_host(const WifiBeacon *wb, bool *joined, uint32_t now, uint32_t *last_beacon)
{
    char ask[8];
    struct sockaddr_in from;
    socklen_t from_len = sizeof from;
    ssize_t n;
    while ((n = recvfrom(s.udp_fd, ask, sizeof ask, 0, (struct sockaddr *)&from, &from_len)) > 0) {
        if (n == 4 && memcmp(ask, "AWWQ", 4) == 0) {
            from.sin_port = htons(DISCOVERY_PORT);
            sendto(s.udp_fd, wb, sizeof *wb, 0, (struct sockaddr *)&from, sizeof from);
        }
        from_len = sizeof from;
    }
    if (now - *last_beacon >= 1000u) {
        wifi_broadcast(wb, sizeof *wb);
        *last_beacon = now;
    }
    int fd = accept(s.listen_fd, NULL, NULL);
    if (fd < 0)
        return;
    tcp_tune(fd);
    s.tcp_fd = fd;
    *joined = true; /* one receiver: no more are taken (the listening socket stays until the end) */
    lock();
    s.status.phase = LINK_ACTIVE;
    if (!s.status.peer[0])
        snprintf(s.status.peer, sizeof s.status.peer, T("A 3DS"));
    unlock();
}

static void run_sender(void)
{
    set_phase(LINK_PREPARING, NULL);
    bool ready = prepare_offer();
    if (!wait_for_medium())
        return;
    if (!ready) {
        set_phase(LINK_ERROR, s.quit ? NULL : "There's nothing to send: the files weren't found on the SD card.");
        return;
    }
    unsigned code = (unsigned)(svcGetSystemTick() % 9000u) + 1000u;
    lock();
    s.status.code = code;
    unlock();
    const ShareLink *link = &k_radio_link;
    WifiBeacon wb;
    memset(&wb, 0, sizeof wb);
    if (s.medium == LINK_MEDIUM_LOCAL) {
        if (!radio_start() || !host_network(code)) {
            set_phase(LINK_ERROR, "Local wireless didn't start. Check that wireless is on (the switch, or the "
                                  "Home Menu's settings), then try again.");
            return;
        }
    } else {
        if (!wifi_discovery()) {
            set_phase(LINK_ERROR, k_no_wifi);
            return;
        }
        uint16_t port = 0;
        if (!wifi_buffers() || !wifi_listen(&port)) {
            set_phase(LINK_ERROR, "Sharing over Wi-Fi didn't start. Try again, or use local wireless.");
            return;
        }
        fill_beacon(&wb.b, code);
        wb.port = port;
        own_name(wb.name, sizeof wb.name);
        link = &k_tcp_link;
    }
    if (!share_sender_init(&s.sender, link, &s.offer, (uint32_t)svcGetSystemTick() | 1u, now_ms())) {
        set_phase(LINK_ERROR, "Not enough memory to send these files.");
        return;
    }
    s.engine_ready = true;
    set_phase(LINK_HOSTING, NULL);

    bool joined = false;
    uint32_t last_check = 0, last_beacon = 0, finished = 0;
    while (!s.quit) {
        uint32_t now = now_ms();
        Command c = take_command(NULL);
        if (c == CMD_CANCEL)
            share_sender_cancel(&s.sender);

        if (s.medium == LINK_MEDIUM_LOCAL) {
            if (now - last_check >= 200u) {
                last_check = now;
                radio_watch(&joined);
            }
        } else if (!joined) {
            if (s.sender.state == SHARE_WAITING)
                wifi_host(&wb, &joined, now, &last_beacon);
        } else if (s.tcp_closed) {
            char why[320];
            snprintf(why, sizeof why, T("The connection to the other 3DS closed (it left, or its Wi-Fi went off). [%s]"),
                     s.tcp_detail);
            sender_lost(why);
        }

        ShareState before = s.sender.state;
        if (s.medium == LINK_MEDIUM_LOCAL || joined || s.sender.state != SHARE_WAITING)
            share_sender_step(&s.sender, now);
        lock();
        s.status.progress = s.sender.progress;
        if (before != SHARE_SENDING && s.sender.state == SHARE_SENDING)
            s.status.moving_ms = now;
        unlock();

        bool over = s.sender.state != SHARE_WAITING && s.sender.state != SHARE_OFFERING &&
                    s.sender.state != SHARE_SENDING;
        if (over) {
            if (!finished)
                finished = now ? now : 1;
            else if (now - finished > LINGER_MS)
                break;
        }
        svcSleepThread(1000000LL); /* 1 ms */
    }
    /* The network stays up until sharelink_close, so the receiver isn't left wondering. */
}

/* ---- Receiving ------------------------------------------------------------------------------ */

static void run_receiver(void)
{
    if (!wait_for_medium())
        return;
    if (s.medium == LINK_MEDIUM_LOCAL) {
        if (!radio_start()) {
            set_phase(LINK_ERROR, "Local wireless didn't start. Check that wireless is on (the switch, or the "
                                  "Home Menu's settings), then try again.");
            return;
        }
    } else if (!wifi_discovery() || !wifi_buffers()) {
        set_phase(LINK_ERROR, k_no_wifi);
        return;
    }
    set_phase(LINK_SCANNING, NULL);
    /* Look until one is picked. */
    int pick = -1;
    uint32_t last_scan = 0;
    while (!s.quit) {
        int which = -1;
        Command c = take_command(&which);
        if (c == CMD_CANCEL)
            return;
        if (c == CMD_PICK) {
            pick = which;
            break;
        }
        uint32_t now = now_ms();
        if (s.medium == LINK_MEDIUM_LOCAL) {
            if (now - last_scan >= 1000u) {
                radio_scan();
                last_scan = now_ms();
            }
        } else {
            if (now - last_scan >= 1000u) {
                wifi_broadcast("AWWQ", 4); /* senders answer at once */
                last_scan = now;
            }
            wifi_listen_for_senders(now);
        }
        svcSleepThread(20000000LL);
    }
    if (s.quit)
        return;

    lock();
    if (pick >= 0 && pick < s.status.found_count) {
        const LinkFound *f = &s.status.found[pick];
        snprintf(s.status.title, sizeof s.status.title, "%s", f->title);
        snprintf(s.status.peer, sizeof s.status.peer, "%s", f->name);
        s.status.kind = f->kind;
        s.status.files = f->files;
        s.status.total = f->total;
        s.status.code = f->code;
    }
    s.status.phase = LINK_CONNECTING;
    unlock();
    const ShareLink *link = &k_radio_link;
    if (s.medium == LINK_MEDIUM_LOCAL) {
        if (!radio_join(pick)) {
            set_phase(LINK_ERROR, "Couldn't connect to that 3DS. Bring the two closer together and try again.");
            return;
        }
    } else {
        if (!wifi_connect(pick)) {
            set_phase(LINK_ERROR, "Couldn't connect to that 3DS. Check that both are on the same Wi-Fi network "
                                  "and try again.");
            return;
        }
        close_fd(&s.udp_fd);
        /* Our name first, for the sender's screen. */
        unsigned char hello[4 + 32];
        char name[32];
        own_name(name, sizeof name);
        size_t n = strlen(name);
        memcpy(hello, "AWNM", 4);
        memcpy(hello + 4, name, n);
        tcp_send(NULL, hello, 4 + n);
        link = &k_tcp_link;
    }
    share_receiver_init(&s.receiver, link, s.music_root, sd_free_bytes, now_ms());
    s.engine_ready = true;
    set_phase(LINK_ACTIVE, NULL);

    uint32_t finished = 0;
    while (!s.quit) {
        uint32_t now = now_ms();
        switch (take_command(NULL)) {
        case CMD_ACCEPT:
            share_receiver_accept(&s.receiver, now);
            break;
        case CMD_DECLINE:
            share_receiver_decline(&s.receiver);
            break;
        case CMD_CANCEL:
            share_receiver_cancel(&s.receiver);
            break;
        default:
            break;
        }
        ShareState before = s.receiver.state;
        share_receiver_step(&s.receiver, now);
        if (s.medium == LINK_MEDIUM_WIFI && s.tcp_closed &&
            (s.receiver.state == SHARE_WAITING || s.receiver.state == SHARE_OFFERED ||
             s.receiver.state == SHARE_SENDING)) {
            /* The sender hung up without a word (a Stop arrives as its own message first). */
            share_receiver_cancel(&s.receiver); /* removes the half-written file */
            s.receiver.state = SHARE_FAILED;
            s.receiver.progress.state = SHARE_FAILED;
            snprintf(s.receiver.progress.error, sizeof s.receiver.progress.error,
                     T("The connection to the other 3DS closed (it left, or its Wi-Fi went off). [%s]"), s.tcp_detail);
        }
        lock();
        s.status.progress = s.receiver.progress;
        if (before != SHARE_SENDING && s.receiver.state == SHARE_SENDING)
            s.status.moving_ms = now;
        unlock();
        bool over = s.receiver.state != SHARE_WAITING && s.receiver.state != SHARE_OFFERED &&
                    s.receiver.state != SHARE_SENDING;
        if (over) {
            if (!finished)
                finished = now ? now : 1;
            else if (now - finished > LINGER_MS)
                break;
        }
        svcSleepThread(1000000LL);
    }
}

/* ---- The thread and the main thread's side --------------------------------------------------- */

static void thread_main(void *arg)
{
    (void)arg;
    if (s.sending)
        run_sender();
    else
        run_receiver();
}

static void free_request(void)
{
    for (int i = 0; i < s.song_count; i++)
        free(s.songs[i]);
    free(s.songs);
    s.songs = NULL;
    s.song_count = 0;
    free(s.folder);
    s.folder = NULL;
}

static char *dup_text(const char *t)
{
    size_t n = strlen(t) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, t, n);
    return d;
}

static bool start(bool sending, const char *music_root)
{
    if (!s.lock_ready) {
        LightLock_Init(&s.lock);
        s.lock_ready = true;
    }
    s.sending = sending;
    s.quit = false;
    s.command = CMD_NONE;
    s.peer_node = 0;
    s.medium = LINK_MEDIUM_LOCAL;
    memset(&s.status, 0, sizeof s.status);
    s.status.sending = sending;
    s.status.phase = sending ? LINK_PREPARING : LINK_SCANNING;
    snprintf(s.music_root, sizeof s.music_root, "%s", music_root);
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    /* Below the main thread (drawing and input stay smooth), above nothing that plays the music. */
    s.thread = threadCreate(thread_main, NULL, THREAD_STACK, priority < 0x3F ? priority + 1 : priority, -1, false);
    if (!s.thread) {
        free_request();
        return false;
    }
    s.open = true;
    return true;
}

bool sharelink_send(const LinkRequest *request)
{
    sharelink_close();
    s.kind = request->kind;
    snprintf(s.title, sizeof s.title, "%s", request->title ? request->title : "");
    if (request->folder) {
        s.folder = dup_text(request->folder);
        if (!s.folder)
            return false;
    } else if (request->song_count > 0) {
        s.songs = calloc((size_t)request->song_count, sizeof *s.songs);
        if (!s.songs)
            return false;
        for (int i = 0; i < request->song_count; i++) {
            s.songs[i] = dup_text(request->songs[i]);
            if (!s.songs[i]) {
                s.song_count = i;
                free_request();
                return false;
            }
        }
        s.song_count = request->song_count;
    }
    if (!start(true, request->music_root))
        return false;
    lock();
    snprintf(s.status.title, sizeof s.status.title, "%s", s.title);
    s.status.kind = s.kind;
    unlock();
    return true;
}

bool sharelink_receive(const char *music_root)
{
    sharelink_close();
    return start(false, music_root);
}

static void command(Command c, int pick)
{
    if (!s.open)
        return;
    lock();
    s.command = c;
    s.pick = pick;
    unlock();
}

void sharelink_use(LinkMedium medium)
{
    if (!s.open)
        return;
    /* The network is started here, on the main thread (net.c counts its users without a lock). */
    if (medium == LINK_MEDIUM_WIFI && !s.net_held)
        s.net_held = net_acquire();
    lock();
    s.medium = medium;
    s.status.medium = medium;
    s.status.medium_chosen = true;
    s.command = CMD_USE;
    unlock();
}

void sharelink_pick(int index)  { command(CMD_PICK, index); }
void sharelink_accept(void)     { command(CMD_ACCEPT, 0); }
void sharelink_decline(void)    { command(CMD_DECLINE, 0); }
void sharelink_cancel(void)     { command(CMD_CANCEL, 0); }

void sharelink_close(void)
{
    if (!s.open)
        return;
    lock();
    if (s.engine_ready) {
        /* Tell the other console, if it is still going. */
        s.command = CMD_CANCEL;
    }
    unlock();
    /* One more pass of the thread's loop sends the cancel; then it stops. */
    svcSleepThread(20000000LL);
    s.quit = true;
    threadJoin(s.thread, U64_MAX);
    threadFree(s.thread);
    s.thread = NULL;
    if (s.engine_ready) {
        if (s.sending)
            share_sender_free(&s.sender);
        else
            share_receiver_free(&s.receiver);
    }
    s.engine_ready = false;
    radio_stop();
    wifi_stop();
    if (s.net_held)
        net_release();
    s.net_held = false;
    free(s.networks);
    s.networks = NULL;
    s.network_count = 0;
    share_offer_free(&s.offer);
    free_request();
    s.open = false;
    memset(&s.status, 0, sizeof s.status);
}

void sharelink_status(LinkStatus *out)
{
    if (!s.open) {
        memset(out, 0, sizeof *out);
        return;
    }
    lock();
    *out = s.status;
    unlock();
}

const ShareOffer *sharelink_received_offer(void)
{
    return s.open && !s.sending && s.engine_ready && s.receiver.state == SHARE_DONE ? &s.receiver.offer : NULL;
}

const char *sharelink_received_path(int index)
{
    return sharelink_received_offer() ? share_receiver_path(&s.receiver, index) : NULL;
}
