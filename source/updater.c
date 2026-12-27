#include "updater.h"

#include <3ds.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "net.h"
#include "textutil.h"
#include "lang.h"

#define STACK        (128 * 1024) /* HTTPS needs a lot */
#define DEFAULT_PATH "sdmc:/3ds/aqua-wave.3dsx"

static struct {
    char          path[512];
    bool          title;
    Thread        thread;
    LightLock     lock;
    UpdaterStatus status;       /* guarded by lock */
    volatile bool stop, running;
    volatile uint32_t done;
    bool          net;
    UpdaterSource source;
} s;

void updater_init(int argc, char *const *argv)
{
    LightLock_Init(&s.lock);
    s.title = !envIsHomebrew();
    if (s.title)
        return;
    /* Sent with 3dslink, or started some other way: the usual place. */
    const char *path = argc > 0 && argv && argv[0] ? argv[0] : "";
    if (strncmp(path, "sdmc:/", 6) != 0 || !text_copy(s.path, sizeof s.path - 8, path))
        text_copy(s.path, sizeof s.path, DEFAULT_PATH);
}

bool updater_is_title(void)
{
    return s.title;
}

const char *updater_path(void)
{
    return s.path;
}

static void set_state(UpdaterState state, const char *error)
{
    LightLock_Lock(&s.lock);
    s.status.state = state;
    text_copy(s.status.error, sizeof s.status.error, error ? error : "");
    LightLock_Unlock(&s.lock);
}

static UpdateKind kind(void)
{
    return s.title ? UPDATE_CIA : UPDATE_3DSX;
}

static bool keep_text(const void *data, size_t size, void *context)
{
    char *text = context; /* 1024 bytes */
    size_t had = strlen(text);
    if (had + size >= 1024)
        return false;
    memcpy(text + had, data, size);
    text[had + size] = '\0';
    return true;
}

static void look_on_github(void)
{
    char text[1024] = "";
    long status = 0;
    UpdateOffer offer;
    bool got = net_download(UPDATE_LATEST, keep_text, text, &status, &s.stop);
    bool found = got && update_parse_release(text, &offer);
    if (!found) {
        set_state(UPDATER_NOT_FOUND, status == 404 || got ? "There is no release to download yet." :
                  "GitHub couldn't be reached. Check the Wi-Fi, and the date and time in the System Settings.");
        return;
    }
    LightLock_Lock(&s.lock);
    s.status.offer = offer;
    s.status.same = update_compare(offer.version, app_version) <= 0;
    s.status.missing = offer.size[kind()] == 0;
    s.status.state = UPDATER_FOUND;
    LightLock_Unlock(&s.lock);
}

static void look_for_computer(void)
{
    struct in_addr ip, mask, broadcast = { 0 };
    if (SOCU_GetIPInfo(&ip, &mask, &broadcast) != 0)
        broadcast.s_addr = 0;
    UpdateOffer offer;
    bool found = update_find(&offer, broadcast.s_addr, 6000, &s.stop);
    LightLock_Lock(&s.lock);
    if (found) {
        s.status.offer = offer;
        s.status.same = strcmp(offer.build, app_build_id) == 0;
        s.status.missing = offer.size[kind()] == 0;
    }
    s.status.state = found ? UPDATER_FOUND : UPDATER_NOT_FOUND;
    LightLock_Unlock(&s.lock);
}

static const char *result_text(UpdateResult result, bool from_github)
{
    switch (result) {
    case UPDATE_ERR_CONNECT: return from_github ? "GitHub couldn't be reached." :
                                                  "The computer didn't answer. Its firewall may be blocking it.";
    case UPDATE_ERR_LOST:    return from_github ? "The connection was lost." : "The connection to the computer was lost.";
    case UPDATE_ERR_DAMAGED: return from_github ? "The download was damaged." :
                                                  "The app was built again meanwhile. Look for it once more.";
    case UPDATE_ERR_WRITE:   return "The SD card couldn't be written. Is it full?";
    default:                 return "Stopped.";
    }
}

static bool take_piece(const void *data, size_t size, void *context)
{
    return update_sink_take(context, data, size);
}

/* The file, from wherever the offer came. */
static UpdateResult download(const UpdateOffer *offer, bool (*write)(const void *data, size_t size, void *context), void *context)
{
    if (!offer->release)
        return update_download(offer, kind(), write, context, &s.done, &s.stop);
    char url[160];
    long status;
    UpdateSink sink;
    update_sink_start(&sink, offer, kind(), write, context, &s.done);
    if (!update_release_url(offer, kind(), url, sizeof url))
        return UPDATE_ERR_CONNECT;
    bool ok = net_download(url, take_piece, &sink, &status, &s.stop);
    if (s.stop)
        return UPDATE_STOPPED;
    if (sink.result != UPDATE_OK)
        return sink.result;
    if (!ok)
        return s.done ? UPDATE_ERR_LOST : UPDATE_ERR_CONNECT;
    return s.done == offer->size[kind()] ? UPDATE_OK : UPDATE_ERR_DAMAGED; /* shorter than promised */
}

static bool write_file(const void *data, size_t size, void *context)
{
    return fwrite(data, 1, size, context) == size;
}

/* The new file is complete before the old one goes, and the old one comes back if the swap fails. */
static void install_file(const UpdateOffer *offer)
{
    char fresh[sizeof s.path + 8], old[sizeof s.path + 8];
    snprintf(fresh, sizeof fresh, "%s.new", s.path);
    snprintf(old, sizeof old, "%s.old", s.path);
    path_make_parent_folders(s.path);
    remove(fresh);
    FILE *f = file_open_buffered(fresh, "wb", 32 * 1024);
    if (!f) {
        set_state(UPDATER_FAILED, result_text(UPDATE_ERR_WRITE, offer->release));
        return;
    }
    UpdateResult result = download(offer, write_file, f);
    if (fclose(f) != 0 && result == UPDATE_OK)
        result = UPDATE_ERR_WRITE;
    if (result == UPDATE_OK) {
        struct stat st;
        bool had = stat(s.path, &st) == 0;
        remove(old);
        if (had && rename(s.path, old) != 0) {
            result = UPDATE_ERR_WRITE;
        } else if (rename(fresh, s.path) != 0) {
            if (had)
                rename(old, s.path);
            result = UPDATE_ERR_WRITE;
        } else {
            remove(old);
        }
    }
    if (result != UPDATE_OK)
        remove(fresh);
    set_state(result == UPDATE_OK ? UPDATER_DONE : UPDATER_FAILED, result == UPDATE_OK ? NULL : result_text(result, offer->release));
}

typedef struct {
    Handle handle;
    u64    offset;
    Result error;
} CiaWriter;

static bool write_cia(const void *data, size_t size, void *context)
{
    CiaWriter *w = context;
    u32 written = 0;
    w->error = FSFILE_Write(w->handle, &written, w->offset, data, (u32)size, FS_WRITE_FLUSH);
    w->offset += written;
    return R_SUCCEEDED(w->error) && written == size;
}

static void install_title(const UpdateOffer *offer)
{
    char error[240];
    Result rc = amInit();
    if (R_FAILED(rc)) {
        snprintf(error, sizeof error, T("The 3DS didn't allow installing (%08lX)."), (unsigned long)rc);
        set_state(UPDATER_FAILED, error);
        return;
    }
    CiaWriter w = { 0 };
    rc = AM_StartCiaInstall(MEDIATYPE_SD, &w.handle);
    if (R_SUCCEEDED(rc)) {
        UpdateResult result = download(offer, write_cia, &w);
        if (result == UPDATE_OK) {
            rc = AM_FinishCiaInstall(w.handle);
        } else {
            AM_CancelCIAInstall(w.handle);
            if (R_SUCCEEDED(w.error)) {
                amExit();
                set_state(UPDATER_FAILED, result_text(result, offer->release));
                return;
            }
            rc = w.error;
        }
    }
    amExit();
    snprintf(error, sizeof error, T("The 3DS couldn't install it (%08lX)."), (unsigned long)rc);
    set_state(R_SUCCEEDED(rc) ? UPDATER_DONE : UPDATER_FAILED, R_SUCCEEDED(rc) ? NULL : error);
}

static void run(void *arg)
{
    if (!arg) {
        if (s.source == UPDATER_GITHUB)
            look_on_github();
        else
            look_for_computer();
    } else {
        LightLock_Lock(&s.lock);
        UpdateOffer offer = s.status.offer;
        LightLock_Unlock(&s.lock);
        if (s.title)
            install_title(&offer);
        else
            install_file(&offer);
    }
    s.running = false;
}

static void finish_thread(void)
{
    if (!s.thread)
        return;
    threadJoin(s.thread, U64_MAX);
    threadFree(s.thread);
    s.thread = NULL;
}

static void start(bool install)
{
    s.stop = false;
    s.done = 0;
    s.running = true;
    set_state(install ? UPDATER_GETTING : UPDATER_LOOKING, NULL);
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    s.thread = threadCreate(run, install ? &s : NULL, STACK, priority < 0x3F ? priority + 1 : priority, -1, false);
    if (!s.thread) {
        s.running = false;
        set_state(UPDATER_FAILED, "Not enough memory.");
    }
}

void updater_look(UpdaterSource source)
{
    updater_stop();
    s.source = source;
    LightLock_Lock(&s.lock);
    memset(&s.status, 0, sizeof s.status);
    s.status.source = source;
    LightLock_Unlock(&s.lock);
    if (source == UPDATER_GITHUB && !net_https_available()) {
        set_state(UPDATER_NO_HTTPS, NULL);
        return;
    }
    if (!net_wifi_connected() || !net_acquire()) {
        set_state(UPDATER_NO_WIFI, NULL);
        return;
    }
    s.net = true;
    start(false);
}

void updater_install(void)
{
    UpdaterStatus now;
    updater_status(&now);
    if (now.state != UPDATER_FOUND || now.missing || s.running)
        return;
    finish_thread();
    start(true);
}

void updater_stop(void)
{
    s.stop = true;
    finish_thread();
    if (s.net) {
        net_release();
        s.net = false;
    }
    if (s.status.state != UPDATER_DONE)
        set_state(UPDATER_IDLE, NULL);
}

bool updater_busy(void)
{
    return s.running;
}

void updater_status(UpdaterStatus *out)
{
    LightLock_Lock(&s.lock);
    *out = s.status;
    LightLock_Unlock(&s.lock);
    uint32_t size = out->offer.size[kind()];
    out->progress = size ? (float)s.done / (float)size : 0.0f;
}

void updater_prepare_restart(void)
{
    if (!s.title) {
        /* Luma's loader starts the .3dsx named here the next time the homebrew title starts, which is now
           (the same as the Homebrew Launcher does). Without it, the Homebrew Launcher opens instead. */
        Handle loader;
        if (R_FAILED(svcConnectToPort(&loader, "hb:ldr")))
            return;
        const char *path = s.path + 5; /* without "sdmc:" */
        u32 *cmdbuf = getThreadCommandBuffer();
        cmdbuf[0] = IPC_MakeHeader(2, 0, 2);
        cmdbuf[1] = IPC_Desc_StaticBuffer(strlen(path) + 1, 0);
        cmdbuf[2] = (u32)path;
        svcSendSyncRequest(loader);
        static u32 args[0x400 / 4]; /* how many, then the texts */
        args[0] = 1;
        text_copy((char *)&args[1], sizeof args - 4, s.path);
        cmdbuf = getThreadCommandBuffer();
        cmdbuf[0] = IPC_MakeHeader(3, 0, 2);
        cmdbuf[1] = IPC_Desc_StaticBuffer(sizeof args, 1);
        cmdbuf[2] = (u32)args;
        svcSendSyncRequest(loader);
        svcCloseHandle(loader);
        return;
    }
    aptSetChainloaderToSelf();
}
