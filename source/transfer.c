#include "transfer.h"

#include <3ds.h>
#include <arpa/inet.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "index_html.h" /* the web page, embedded by the Makefile (bin2s) */
#include "net.h"
#include "webserver.h"

#define BYTES_PER_FRAME   (512u * 1024u)
#define ACTIVE_WINDOW_MS  20000u

struct Transfer {
    TransferState state;
    u32          *soc_buffer;
    bool          soc_ready;
    WebServer     server;
    char          address[40];
    char          pin[8];
    void        (*release)(const char *path, void *context);
    void         *release_context;
};

static uint64_t now_ms(void)
{
    return osGetTime();
}

static uint32_t s_random_state;

/* Session tokens and the PIN: mixed from the system tick (it moves very fast). */
static uint32_t next_random(void)
{
    uint32_t x = s_random_state ^ (uint32_t)svcGetSystemTick();
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_random_state = x ? x : 0x9E3779B9u;
    return s_random_state;
}

static long long free_bytes(void)
{
    FS_ArchiveResource resource;
    if (R_FAILED(FSUSER_GetSdmcArchiveResource(&resource)))
        return -1;
    return (long long)resource.freeClusters * (long long)resource.clusterSize;
}

Transfer *transfer_create(void)
{
    Transfer *t = calloc(1, sizeof *t);
    if (t)
        t->server.listen_fd = -1;
    return t;
}

void transfer_destroy(Transfer *t)
{
    if (!t)
        return;
    transfer_stop(t);
    free(t);
}

static bool wifi_connected(void)
{
    u32 status = 0;
    if (R_FAILED(acInit()))
        return true; /* can't tell: try anyway */
    bool ok = R_SUCCEEDED(ACU_GetWifiStatus(&status)) && status != 0;
    acExit();
    return ok;
}

void transfer_set_release(Transfer *t, void (*release)(const char *path, void *context), void *context)
{
    t->release = release;
    t->release_context = context;
}

int transfer_edited(const Transfer *t, char *const **list)
{
    *list = t->server.edited;
    return t->server.edited_count;
}

TransferState transfer_start(Transfer *t, const TransferPaths *paths)
{
    transfer_stop(t);
    if (!wifi_connected())
        return t->state = TRANSFER_NO_WIFI;

    if (!net_acquire())
        return t->state = TRANSFER_FAILED;
    t->soc_ready = true;

    uint32_t ip = (uint32_t)gethostid();
    if (ip == 0) {
        transfer_stop(t);
        return t->state = TRANSFER_NO_WIFI;
    }

    s_random_state ^= (uint32_t)osGetTime();
    snprintf(t->pin, sizeof t->pin, "%04u", (unsigned)(next_random() % 9000u + 1000u));

    WebServerConfig config = {
        .root = paths->music_root,
        .edits_file = paths->edits_file,
        .playlist_dir = paths->playlist_dir,
        .export_dir = paths->export_dir,
        .theme_json = paths->theme_json,
        .release = t->release,
        .release_context = t->release_context,
        .pin = t->pin,
        .page = index_html,
        .page_size = index_html_size,
        .now_ms = now_ms,
        .random = next_random,
        .free_bytes = free_bytes,
    };
    /* Port 80 lets the address be typed without a number; 8080 if it is taken. */
    int port = 80;
    if (!webserver_start(&t->server, &config, port)) {
        port = 8080;
        if (!webserver_start(&t->server, &config, port)) {
            transfer_stop(t);
            return t->state = TRANSFER_FAILED;
        }
    }
    const unsigned char *b = (const unsigned char *)&ip; /* network byte order */
    if (port == 80)
        snprintf(t->address, sizeof t->address, "http://%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    else
        snprintf(t->address, sizeof t->address, "http://%u.%u.%u.%u:%d", b[0], b[1], b[2], b[3], port);
    return t->state = TRANSFER_RUNNING;
}

void transfer_poll(Transfer *t)
{
    if (t->state == TRANSFER_RUNNING)
        webserver_poll(&t->server, BYTES_PER_FRAME);
}

bool transfer_take_lyrics(Transfer *t, WebLyricsRequest *out)
{
    return t->state == TRANSFER_RUNNING && webserver_take_lyrics(&t->server, out);
}

void transfer_set_lyrics_status(Transfer *t, const WebLyricsStatus *status)
{
    if (t->state == TRANSFER_RUNNING)
        webserver_set_lyrics_status(&t->server, status);
}

void transfer_stop(Transfer *t)
{
    if (t->server.listen_fd >= 0)
        webserver_stop(&t->server);
    if (t->soc_ready)
        net_release();
    t->soc_ready = false;
    t->state = TRANSFER_STOPPED;
}

void transfer_status(const Transfer *t, TransferStatus *out)
{
    memset(out, 0, sizeof *out);
    out->state = t->state;
    if (t->state != TRANSFER_RUNNING)
        return;
    const WebServer *s = &t->server;
    memcpy(out->address, t->address, sizeof out->address);
    memcpy(out->pin, t->pin, sizeof out->pin);
    out->browser_connected = webserver_browser_active(s, ACTIVE_WINDOW_MS);
    memcpy(out->upload_name, s->upload_name, sizeof out->upload_name);
    out->upload_done = s->upload_done;
    out->upload_total = s->upload_total;
    out->files_received = s->files_received;
    out->changes = s->changes;
    memcpy(out->last_event, s->last_event, sizeof out->last_event);
}
