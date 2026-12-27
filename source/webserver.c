#define _GNU_SOURCE /* strcasestr */
#include "webserver.h"
#include "lang.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <unistd.h>

#include "formats.h"
#include "library.h"
#include "playlist.h"
#include "tags.h"
#include "tagwrite.h"
#include "textutil.h"

#define IDLE_TIMEOUT_MS   30000u
#define LOGIN_ATTEMPTS    5
#define LOGIN_LOCK_MS     30000u
#define MAX_LIST_ENTRIES  4000
#define MAX_DELETE_DEPTH  16

#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

typedef enum {
    ROUTE_NONE,
    ROUTE_PAGE,
    ROUTE_LOGIN,
    ROUTE_LOGOUT,
    ROUTE_INFO,
    ROUTE_LIST,
    ROUTE_UPLOAD,
    ROUTE_MKDIR,
    ROUTE_RENAME,
    ROUTE_MOVE,
    ROUTE_DELETE,
    ROUTE_DOWNLOAD,
    ROUTE_ARCHIVE,
    ROUTE_THEME,
    ROUTE_TAGS,
    ROUTE_PLAYLISTS,
    ROUTE_PLAYLIST,
    ROUTE_PLAYLIST_SAVE,
    ROUTE_PLAYLIST_DELETE,
    ROUTE_LYRICS,
    ROUTE_LYRICS_STOP,
    ROUTE_NOT_FOUND
} Route;

/* ---- Growing text --------------------------------------------------------------------- */

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
    bool   failed;
} Str;

static void str_put(Str *s, const char *text, size_t n)
{
    if (s->failed)
        return;
    if (s->len + n + 1 > s->cap) {
        size_t cap = s->cap ? s->cap : 512;
        while (cap < s->len + n + 1)
            cap *= 2;
        char *grown = realloc(s->data, cap);
        if (!grown) {
            s->failed = true;
            return;
        }
        s->data = grown;
        s->cap = cap;
    }
    memcpy(s->data + s->len, text, n);
    s->len += n;
    s->data[s->len] = '\0';
}

static void str_add(Str *s, const char *text)
{
    str_put(s, text, strlen(text));
}

static void str_printf(Str *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void str_printf(Str *s, const char *fmt, ...)
{
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    if (n > 0)
        str_put(s, buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1);
}

/* A JSON string, quoted, with the characters JSON needs escaped. */
static void str_json(Str *s, const char *text)
{
    str_add(s, "\"");
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == '"' || *p == '\\') {
            char e[3] = { '\\', (char)*p, 0 };
            str_add(s, e);
        } else if (*p < 0x20) {
            str_printf(s, "\\u%04x", *p);
        } else {
            str_put(s, (const char *)p, 1);
        }
    }
    str_add(s, "\"");
}

/* ---- Paths -------------------------------------------------------------------------------- */

static bool valid_name(const char *name)
{
    size_t len = strlen(name);
    if (len == 0 || len > 255 || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return false;
    if (name[len - 1] == ' ' || name[len - 1] == '.')
        return false; /* the SD card would quietly drop them */
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        if (*p < 0x20 || strchr("\\/:*?\"<>|", *p))
            return false;
    }
    return true;
}

bool webserver_resolve(const char *root, const char *relative, char *out, size_t out_size)
{
    if (!text_copy(out, out_size, root))
        return false;
    if (relative[0] != '/' && relative[0] != '\0')
        return false;
    const char *p = relative;
    while (*p) {
        while (*p == '/')
            p++;
        const char *end = strchr(p, '/');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == 0)
            break;
        char part[256];
        if (len >= sizeof part)
            return false;
        memcpy(part, p, len);
        part[len] = '\0';
        if (!valid_name(part))
            return false;
        size_t used = strlen(out);
        if (used + 1 + len + 1 > out_size)
            return false;
        out[used] = '/';
        memcpy(out + used + 1, part, len + 1);
        p += len;
    }
    return true;
}

static bool is_folder(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* ---- Query parameters ----------------------------------------------------------------------- */

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* Copies the URL-decoded value of `name` from the query string. False when it isn't there. */
static bool query_param(const char *target, const char *name, char *out, size_t out_size)
{
    const char *q = strchr(target, '?');
    if (!q || out_size == 0)
        return false;
    size_t name_len = strlen(name);
    for (const char *p = q + 1; *p;) {
        const char *end = strchr(p, '&');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len > name_len && strncmp(p, name, name_len) == 0 && p[name_len] == '=') {
            size_t o = 0;
            for (size_t i = name_len + 1; i < len && o + 1 < out_size; i++) {
                int hi, lo;
                if (p[i] == '%' && i + 2 < len + 1 && (hi = hex_value(p[i + 1])) >= 0 && (lo = hex_value(p[i + 2])) >= 0) {
                    out[o++] = (char)(hi * 16 + lo);
                    i += 2;
                } else {
                    out[o++] = p[i] == '+' ? ' ' : p[i];
                }
            }
            out[o] = '\0';
            return true;
        }
        if (!end)
            break;
        p = end + 1;
    }
    return false;
}

/* ---- Connections ---------------------------------------------------------------------------- */

static void set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}

static bool would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

static void reset_request(WebConn *c)
{
    c->head_len = 0;
    c->method[0] = c->target[0] = '\0';
    c->content_length = 0;
    c->body_read = 0;
    c->authed = false;
    c->keep_alive = true;
    c->route = ROUTE_NONE;
    free(c->body);
    c->body = NULL;
    c->body_len = 0;
    free(c->out);
    c->out = NULL;
    c->out_len = c->out_sent = 0;
    c->mem = NULL;
    c->mem_len = c->mem_sent = 0;
    if (c->stream)
        fclose(c->stream);
    if (c->zip) {
        zip_free(c->zip);
        free(c->zip);
        c->zip = NULL;
    }
    c->stream = NULL;
    c->stream_left = 0;
    c->chunk_len = c->chunk_sent = 0;
    c->close_after = false;
}

/* Drops a connection; an unfinished upload is removed so no half file is left. */
static void close_conn(WebServer *s, WebConn *c)
{
    if (c->upload) {
        fclose(c->upload);
        c->upload = NULL;
        remove(c->upload_temp);
        s->upload_name[0] = '\0';
        snprintf(s->last_event, sizeof s->last_event, T("An upload was interrupted."));
    }
    reset_request(c);
    if (c->fd >= 0)
        close(c->fd);
    c->fd = -1;
    c->state = CONN_FREE;
}

static const char *status_text(int status)
{
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 507: return "Insufficient Storage";
    default:  return "Internal Server Error";
    }
}

/* Queues a response: headers plus an optional body (copied). */
static void respond(WebConn *c, int status, const char *type, const char *body, size_t body_len, const char *extra)
{
    Str s = { 0 };
    str_printf(&s, "HTTP/1.1 %d %s\r\n", status, status_text(status));
    str_printf(&s, "Content-Type: %s\r\nContent-Length: %lu\r\n", type, (unsigned long)body_len);
    str_add(&s, "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n");
    if (extra)
        str_add(&s, extra);
    if (!c->keep_alive || c->close_after)
        str_add(&s, "Connection: close\r\n");
    str_add(&s, "\r\n");
    if (body)
        str_put(&s, body, body_len);
    free(c->out);
    c->out = s.data;
    c->out_len = s.failed ? 0 : s.len;
    c->out_sent = 0;
    if (s.failed)
        c->close_after = true;
    c->state = CONN_RESPONSE;
}

static void respond_json(WebConn *c, int status, const Str *json)
{
    respond(c, status, "application/json; charset=utf-8", json->data ? json->data : "{}", json->data ? json->len : 2,
            NULL);
}

static void respond_error(WebConn *c, int status, const char *message)
{
    Str s = { 0 };
    str_add(&s, "{\"error\":");
    str_json(&s, message);
    str_add(&s, "}");
    respond_json(c, status, &s);
    free(s.data);
}

static void respond_ok(WebConn *c)
{
    Str s = { 0 };
    str_add(&s, "{\"ok\":true}");
    respond_json(c, 200, &s);
    free(s.data);
}

/* ---- Sessions ---------------------------------------------------------------------------- */

/* Which session the request's cookie names, or -1. */
static int session_index(const WebServer *s, const char *head)
{
    const char *cookie = head;
    while ((cookie = strcasestr(cookie, "\nCookie:")) != NULL) {
        cookie += 8;
        const char *end = strchr(cookie, '\r');
        const char *token = strstr(cookie, "mp_session=");
        if (!token || (end && token > end))
            continue;
        token += 11;
        for (int i = 0; i < WEB_MAX_SESSIONS; i++) {
            if (s->sessions[i][0] && strncmp(token, s->sessions[i], 32) == 0)
                return i;
        }
    }
    return -1;
}

static bool cookie_session(const WebServer *s, const char *head)
{
    return session_index(s, head) >= 0;
}

static void handle_login(WebServer *s, WebConn *c)
{
    uint64_t now = s->config.now_ms();
    if (now < s->locked_until_ms) {
        respond_error(c, 429, "Too many wrong PINs. Wait a moment and try again.");
        return;
    }
    /* The body holds the PIN, as JSON or a form: take its digits. */
    char pin[16];
    size_t n = 0;
    for (size_t i = 0; i < c->body_len && n + 1 < sizeof pin; i++) {
        if (c->body[i] >= '0' && c->body[i] <= '9')
            pin[n++] = c->body[i];
    }
    pin[n] = '\0';
    if (strcmp(pin, s->config.pin) != 0) {
        if (++s->failed_logins >= LOGIN_ATTEMPTS) {
            s->failed_logins = 0;
            s->locked_until_ms = now + LOGIN_LOCK_MS;
            snprintf(s->last_event, sizeof s->last_event, T("Several wrong PINs were tried."));
        }
        respond_error(c, 403, "That PIN isn't right. Check the code on the 3DS's lower screen.");
        return;
    }
    s->failed_logins = 0;
    char *token = s->sessions[s->next_session];
    s->next_session = (s->next_session + 1) % WEB_MAX_SESSIONS;
    for (int i = 0; i < 4; i++)
        snprintf(token + i * 8, 9, "%08x", (unsigned)s->config.random());
    char cookie[128];
    snprintf(cookie, sizeof cookie, "Set-Cookie: mp_session=%s; Path=/; HttpOnly; SameSite=Strict\r\n", token);
    respond(c, 200, "application/json; charset=utf-8", "{\"ok\":true}", 11, cookie);
    s->last_authed_ms = now;
    snprintf(s->last_event, sizeof s->last_event, T("A browser connected."));
}

/* ---- Folder listing ---------------------------------------------------------------------- */

typedef struct {
    char     *name;
    bool      folder;
    long long size;
} ListEntry;

#define LYRICS_CHECK_MAX 1500 /* entries in a folder: above that, lyrics aren't looked for */

/* True when the folder also holds lyrics for this song: the same name ending in .ttml, .lrc or .txt. */
static bool has_lyrics(const ListEntry *entries, int count, const char *song)
{
    const char *dot = strrchr(song, '.');
    size_t base = dot ? (size_t)(dot - song) : strlen(song);
    for (int i = 0; i < count; i++) {
        const char *name = entries[i].name;
        if (entries[i].folder || strncasecmp(name, song, base) != 0 || name[base] != '.')
            continue;
        const char *ext = name + base + 1;
        if (strcasecmp(ext, "ttml") == 0 || strcasecmp(ext, "lrc") == 0 || strcasecmp(ext, "txt") == 0)
            return true;
    }
    return false;
}

static int compare_list(const void *pa, const void *pb)
{
    const ListEntry *a = pa;
    const ListEntry *b = pb;
    if (a->folder != b->folder)
        return a->folder ? -1 : 1;
    return text_natural_compare(a->name, b->name);
}

static const char *file_kind(const char *name)
{
    const char *ext = path_extension(name);
    if (strcasecmp(ext, "m3u") == 0 || strcasecmp(ext, "m3u8") == 0)
        return "playlist";
    if (strcasecmp(ext, "ttml") == 0 || strcasecmp(ext, "lrc") == 0)
        return "lyrics";
    AudioFormat format = format_from_filename(name);
    if (format_is_planned(format))
        return "song";
    return format == AUDIO_UNSUPPORTED ? "audio" : "file";
}

static void handle_list(WebServer *s, WebConn *c, const char *rel, const char *full)
{
    DIR *dir = opendir(full);
    if (!dir) {
        respond_error(c, 404, "That folder isn't on the SD card any more.");
        return;
    }
    ListEntry *entries = NULL;
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && count < MAX_LIST_ENTRIES) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char path[WEB_PATH_MAX];
        if (!path_join(path, sizeof path, full, ent->d_name))
            continue;
        struct stat st;
        if (stat(path, &st) != 0)
            continue;
        ListEntry *grown = realloc(entries, (size_t)(count + 1) * sizeof *entries);
        if (!grown)
            break;
        entries = grown;
        entries[count].name = text_dup(ent->d_name);
        entries[count].folder = S_ISDIR(st.st_mode);
        entries[count].size = (long long)st.st_size;
        if (entries[count].name)
            count++;
    }
    closedir(dir);
    qsort(entries, (size_t)count, sizeof *entries, compare_list);

    Str json = { 0 };
    str_add(&json, "{\"path\":");
    str_json(&json, rel[0] ? rel : "/");
    str_add(&json, ",\"entries\":[");
    for (int i = 0; i < count; i++) {
        str_add(&json, i ? ",{\"name\":" : "{\"name\":");
        str_json(&json, entries[i].name);
        if (entries[i].folder) {
            str_add(&json, ",\"kind\":\"folder\"}");
            continue;
        }
        const char *kind = file_kind(entries[i].name);
        bool lyrics = strcmp(kind, "song") == 0 && count <= LYRICS_CHECK_MAX &&
                      has_lyrics(entries, count, entries[i].name);
        str_printf(&json, ",\"kind\":\"%s\",\"size\":%lld%s}", kind, entries[i].size,
                   lyrics ? ",\"lyrics\":true" : "");
    }
    for (int i = 0; i < count; i++)
        free(entries[i].name);
    free(entries);
    str_add(&json, "]}");
    if (json.failed)
        respond_error(c, 500, "Not enough memory to list this folder.");
    else
        respond_json(c, 200, &json);
    free(json.data);
    (void)s;
}

/* ---- Changing files -------------------------------------------------------------------- */

static bool delete_tree(const char *path, int depth)
{
    if (!is_folder(path))
        return remove(path) == 0;
    if (depth > MAX_DELETE_DEPTH)
        return false;
    DIR *dir = opendir(path);
    if (!dir)
        return false;
    bool ok = true;
    struct dirent *ent;
    while (ok && (ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char child[WEB_PATH_MAX];
        ok = path_join(child, sizeof child, path, ent->d_name) && delete_tree(child, depth + 1);
    }
    closedir(dir);
    return ok && rmdir(path) == 0;
}

static void release(WebServer *s, const char *path)
{
    if (s->config.release)
        s->config.release(path, s->config.release_context);
}

/* Remembers a song whose contents changed, so the app reads its details again. */
static void note_edited(WebServer *s, const char *path)
{
    for (int i = 0; i < s->edited_count; i++) {
        if (strcmp(s->edited[i], path) == 0)
            return;
    }
    char **grown = realloc(s->edited, (size_t)(s->edited_count + 1) * sizeof *grown);
    if (!grown)
        return;
    s->edited = grown;
    char *copy = text_dup(path);
    if (copy)
        s->edited[s->edited_count++] = copy;
}

static void changed(WebServer *s, const char *fmt, const char *name)
{
    s->changes++;
    snprintf(s->last_event, sizeof s->last_event, T(fmt), name);
}

/* ---- Saving folders as ZIP archives ----------------------------------------------------- */

#define MAX_ARCHIVE_ENTRIES 100000

/* Adds a folder and everything in it, named `prefix` + its relative path. */
static bool add_tree(ZipStream *z, const char *full, const char *prefix, int depth)
{
    if (depth > 24 || z->count > MAX_ARCHIVE_ENTRIES)
        return false;
    struct stat st;
    time_t when = stat(full, &st) == 0 ? st.st_mtime : 0;
    if (!zip_add_folder(z, prefix, when))
        return false;
    DIR *dir = opendir(full);
    if (!dir)
        return true; /* an unreadable folder stays empty */
    bool ok = true;
    struct dirent *ent;
    while (ok && (ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char child[WEB_PATH_MAX];
        char name[1024];
        if (!path_join(child, sizeof child, full, ent->d_name) ||
            snprintf(name, sizeof name, "%s%s", prefix, ent->d_name) >= (int)sizeof name)
            continue;
        if (is_folder(child)) {
            strcat(name, "/");
            ok = add_tree(z, child, name, depth + 1);
        } else if (!zip_add_file(z, name, child)) {
            /* too large for a ZIP entry (4 GB) or gone: left out */
        }
    }
    closedir(dir);
    return ok;
}

/* The app's playlists, next to the Music folder in the archive, pointing at it with relative paths. */
static void add_playlists(WebServer *s, ZipStream *z)
{
    if (!s->config.playlist_dir)
        return;
    PlaylistStore store;
    playlists_init(&store, s->config.playlist_dir, s->config.export_dir ? s->config.export_dir : "");
    playlists_reload(&store, NULL, 0, NULL);
    if (store.own_count > 0) {
        /* Where "Playlists" would sit beside the Music folder, so "../Music/..." paths work after unzipping. */
        char beside[WEB_PATH_MAX];
        text_copy(beside, sizeof beside, s->config.root);
        playlist_normalize_path(beside);
        path_strip_last(beside);
        char virtual_dir[WEB_PATH_MAX];
        path_join(virtual_dir, sizeof virtual_dir, beside, "Playlists");
        zip_add_folder(z, "Playlists/", time(NULL));
        for (int i = 0; i < store.own_count; i++) {
            size_t len = 0;
            char *text = playlist_text(&store.lists[i], virtual_dir, NULL, &len);
            char name[512];
            snprintf(name, sizeof name, "Playlists/%s", path_basename(store.lists[i].path));
            if (text)
                zip_add_data(z, name, text, len, time(NULL));
            free(text);
        }
    }
    playlists_free(&store);
}

/*
 * Calls `each` for every line of a request body that names something in the
 * Music folder ("/Album/Song.mp3"). A body sent by a form as plain text
 * starts with the field's name ("paths="). False when a line can't be used.
 */
static bool each_body_path(WebServer *s, WebConn *c, bool (*each)(WebServer *, const char *, void *), void *context)
{
    char *line = c->body;
    if (line && strncmp(line, "paths=", 6) == 0)
        line += 6;
    bool ok = true;
    while (ok && line && *line) {
        char *end = strchr(line, '\n');
        if (end)
            *end = '\0';
        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\r')
            line[--len] = '\0';
        char full[WEB_PATH_MAX];
        if (line[0])
            ok = line[0] == '/' && webserver_resolve(s->config.root, line, full, sizeof full) && exists(full) &&
                 each(s, full, context);
        line = end ? end + 1 : NULL;
    }
    return ok;
}

static bool add_selected(WebServer *s, const char *full, void *context)
{
    ZipStream *z = context;
    if (strcmp(full, s->config.root) == 0)
        return add_tree(z, full, "Music/", 0);
    if (!is_folder(full)) {
        zip_add_file(z, path_basename(full), full); /* too large for a ZIP entry: left out */
        return true;
    }
    char prefix[300];
    snprintf(prefix, sizeof prefix, "%s/", path_basename(full));
    return add_tree(z, full, prefix, 0);
}

/* A folder as a ZIP (GET ?path=), or several files and folders picked on the page (POST, one path per line). */
static void handle_archive(WebServer *s, WebConn *c, const char *full, bool at_root)
{
    bool selection = strcmp(c->method, "POST") == 0;
    if (!selection && !is_folder(full)) {
        respond_error(c, 404, "That folder isn't there any more.");
        return;
    }
    char flag[4] = "";
    bool with_playlists = !selection && at_root && query_param(c->target, "playlists", flag, sizeof flag) &&
                          flag[0] == '1';
    const char *top = selection ? "3DS Music selection" : at_root ? "Music" : path_basename(full);
    char prefix[300];
    snprintf(prefix, sizeof prefix, "%s/", top);

    ZipStream *z = malloc(sizeof *z);
    if (!z) {
        respond_error(c, 500, "Not enough memory to make the archive.");
        return;
    }
    zip_init(z);
    bool ok = selection ? each_body_path(s, c, add_selected, z) && z->count > 0 : add_tree(z, full, prefix, 0);
    if (!ok) {
        zip_free(z);
        free(z);
        if (selection)
            respond_error(c, 400, "Some of the selected items aren't there any more, or there are too many files.");
        else
            respond_error(c, 413, "That folder holds too many files to save at once. Save its folders one by one.");
        return;
    }
    if (with_playlists)
        add_playlists(s, z);
    uint64_t total = zip_total_size(z);

    char archive[300];
    snprintf(archive, sizeof archive, "%s%s.zip", top, with_playlists ? " and playlists" : "");
    Str extra = { 0 };
    str_add(&extra, "Content-Disposition: attachment; filename*=UTF-8''");
    for (const unsigned char *p = (const unsigned char *)archive; *p; p++) {
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || strchr("-._~", *p))
            str_put(&extra, (const char *)p, 1);
        else
            str_printf(&extra, "%%%02X", *p);
    }
    Str h = { 0 };
    str_printf(&h, "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Length: %llu\r\n%s\r\n%s\r\n",
               (unsigned long long)total, extra.data ? extra.data : "", c->keep_alive ? "" : "Connection: close\r\n");
    free(extra.data);
    free(c->out);
    c->out = h.data;
    c->out_len = h.failed ? 0 : h.len;
    c->out_sent = 0;
    c->zip = z;
    c->state = CONN_RESPONSE;
    snprintf(s->last_event, sizeof s->last_event, T("Sending \"%.100s\" as a ZIP..."), archive);
}

/* ---- Song details ---------------------------------------------------------------------- */

static void json_field(Str *json, const char *name, const char *value, bool comma)
{
    str_printf(json, "%s\"%s\":", comma ? "," : "", name);
    str_json(json, value);
}

static void handle_tags(WebServer *s, WebConn *c, const char *full)
{
    AudioFormat format = format_from_filename(full);
    if (!format_is_planned(format) || is_folder(full)) {
        respond_error(c, 400, "Only songs the 3DS plays have details to edit.");
        return;
    }
    TrackTags tags;
    if (!tags_read(full, format, &tags)) {
        respond_error(c, 404, "That song isn't there any more.");
        return;
    }
    bool in_file = tagwrite_supported(format);

    if (strcmp(c->method, "POST") == 0) {
        /* Only the fields given change. */
        static const char *const names[4] = { "title", "artist", "album", "album_artist" };
        char *fields[4] = { tags.title, tags.artist, tags.album, tags.album_artist };
        char value[TAG_TEXT_MAX];
        for (int i = 0; i < 4; i++) {
            if (query_param(c->target, names[i], value, sizeof value))
                text_copy(fields[i], TAG_TEXT_MAX, value);
        }
        if (query_param(c->target, "track", value, sizeof value)) {
            int track = atoi(value);
            tags.track = track > 0 && track < 10000 ? track : 0;
        }
        if (in_file) {
            release(s, full);
            TagWriteResult result = tagwrite_file(full, format, &tags);
            if (result != TAGWRITE_OK) {
                respond_error(c, 500, tagwrite_error_text(result));
                return;
            }
        } else if (!s->config.edits_file || !library_store_edit(s->config.edits_file, full, &tags)) {
            respond_error(c, 500, "The details couldn't be saved on the SD card.");
            return;
        }
        note_edited(s, full);
        changed(s, "Changed the details of \"%s\".", path_basename(full));
    }

    Str json = { 0 };
    json_field(&json, "title", tags.title, false);
    json_field(&json, "artist", tags.artist, true);
    json_field(&json, "album", tags.album, true);
    json_field(&json, "album_artist", tags.album_artist, true);
    str_printf(&json, ",\"track\":%d,\"in_file\":%s}", tags.track, in_file ? "true" : "false");
    Str out = { 0 };
    str_add(&out, "{");
    str_add(&out, json.data ? json.data : "");
    respond_json(c, 200, &out);
    free(json.data);
    free(out.data);
}

/* ---- Playlists --------------------------------------------------------------------------- */

static bool open_playlists(WebServer *s, WebConn *c, PlaylistStore *store)
{
    if (!s->config.playlist_dir) {
        respond_error(c, 404, "Playlists aren't available.");
        return false;
    }
    playlists_init(store, s->config.playlist_dir, s->config.export_dir ? s->config.export_dir : "");
    playlists_reload(store, NULL, 0, NULL);
    return true;
}

/* One of the app's playlists by its file name ("Road Trip.m3u8"), or -1. */
static int playlist_by_file(const WebServer *s, const PlaylistStore *store, const char *file)
{
    char path[WEB_PATH_MAX];
    if (!valid_name(file) || !path_join(path, sizeof path, s->config.playlist_dir, file))
        return -1;
    int index = playlists_find(store, path);
    return index >= 0 && index < store->own_count ? index : -1;
}

static void handle_playlists(WebServer *s, WebConn *c)
{
    PlaylistStore store;
    if (!open_playlists(s, c, &store))
        return;
    Str json = { 0 };
    str_add(&json, "{\"playlists\":[");
    for (int i = 0; i < store.own_count; i++) {
        str_add(&json, i ? ",{\"file\":" : "{\"file\":");
        str_json(&json, path_basename(store.lists[i].path));
        str_add(&json, ",\"name\":");
        str_json(&json, store.lists[i].name);
        str_printf(&json, ",\"count\":%d}", store.lists[i].count);
    }
    str_add(&json, "]}");
    respond_json(c, 200, &json);
    free(json.data);
    playlists_free(&store);
}

static void handle_playlist(WebServer *s, WebConn *c)
{
    PlaylistStore store;
    char file[256] = "";
    query_param(c->target, "file", file, sizeof file);
    if (!open_playlists(s, c, &store))
        return;
    int index = playlist_by_file(s, &store, file);
    if (index < 0) {
        respond_error(c, 404, "That playlist isn't there any more.");
        playlists_free(&store);
        return;
    }
    const Playlist *pl = &store.lists[index];
    char root[WEB_PATH_MAX];
    text_copy(root, sizeof root, s->config.root);
    playlist_normalize_path(root); /* playlist paths are stored normalised */
    size_t root_len = strlen(root);
    Str json = { 0 };
    str_add(&json, "{\"file\":");
    str_json(&json, file);
    str_add(&json, ",\"name\":");
    str_json(&json, pl->name);
    str_add(&json, ",\"items\":[");
    for (int i = 0; i < pl->count; i++) {
        const char *item = pl->items[i];
        bool inside = strncmp(item, root, root_len) == 0 && item[root_len] == '/';
        bool found = exists(item);
        TrackTags tags;
        tags_clear(&tags);
        AudioFormat format = format_from_filename(item);
        if (found && i < 1000 && format_is_planned(format))
            tags_read(item, format, &tags);
        if (!tags.title[0])
            text_strip_extension(tags.title, sizeof tags.title, path_basename(item));
        str_add(&json, i ? ",{\"path\":" : "{\"path\":");
        if (inside)
            str_json(&json, item + root_len);
        else
            str_add(&json, "null");
        str_add(&json, ",\"raw\":");
        str_json(&json, item);
        json_field(&json, "title", tags.title, true);
        json_field(&json, "artist", tags.artist, true);
        str_printf(&json, ",\"found\":%s}", found ? "true" : "false");
    }
    str_add(&json, "]}");
    if (json.failed)
        respond_error(c, 500, "Not enough memory to read this playlist.");
    else
        respond_json(c, 200, &json);
    free(json.data);
    playlists_free(&store);
}

/*
 * Saves a playlist: the body lists its songs, one per line, as paths in the
 * Music folder ("/Album/Song.mp3") or "raw:" plus a path kept as it was. A
 * missing "file" makes a new playlist; a different "name" renames it.
 */
static void handle_playlist_save(WebServer *s, WebConn *c)
{
    PlaylistStore store;
    char file[256] = "";
    char name[PLAYLIST_NAME_MAX] = "";
    bool has_file = query_param(c->target, "file", file, sizeof file) && file[0];
    query_param(c->target, "name", name, sizeof name);
    if (!open_playlists(s, c, &store))
        return;

    int index = -1;
    if (has_file) {
        index = playlist_by_file(s, &store, file);
        if (index < 0) {
            respond_error(c, 404, "That playlist isn't there any more.");
            playlists_free(&store);
            return;
        }
        if (name[0] && strcmp(name, store.lists[index].name) != 0)
            index = playlists_rename(&store, index, name, NULL);
    } else {
        index = playlists_create(&store, name[0] ? name : "New playlist", NULL);
    }
    if (index < 0) {
        respond_error(c, 500, "The playlist couldn't be saved on the SD card.");
        playlists_free(&store);
        return;
    }

    Playlist *pl = &store.lists[index];
    for (int i = pl->count - 1; i >= 0; i--)
        playlist_remove(pl, i);
    char *line = c->body ? c->body : NULL;
    bool bad = false;
    while (line && *line) {
        char *end = strchr(line, '\n');
        if (end)
            *end = '\0';
        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\r')
            line[--len] = '\0';
        char full[WEB_PATH_MAX];
        if (strncmp(line, "raw:", 4) == 0 && line[4])
            playlist_add(pl, line + 4);
        else if (line[0] == '/' && webserver_resolve(s->config.root, line, full, sizeof full))
            playlist_add(pl, full);
        else if (line[0])
            bad = true;
        line = end ? end + 1 : NULL;
    }
    if (bad) {
        respond_error(c, 400, "Some songs in that list can't be used.");
    } else if (!playlists_save(&store, index, NULL)) {
        respond_error(c, 500, "The playlist couldn't be saved on the SD card.");
    } else {
        changed(s, "Saved the playlist \"%s\".", pl->name);
        Str json = { 0 };
        str_add(&json, "{\"file\":");
        str_json(&json, path_basename(pl->path));
        str_add(&json, ",\"name\":");
        str_json(&json, pl->name);
        str_add(&json, "}");
        respond_json(c, 200, &json);
        free(json.data);
    }
    playlists_free(&store);
}

static void handle_playlist_delete(WebServer *s, WebConn *c)
{
    PlaylistStore store;
    char file[256] = "";
    query_param(c->target, "file", file, sizeof file);
    if (!open_playlists(s, c, &store))
        return;
    int index = playlist_by_file(s, &store, file);
    if (index < 0) {
        respond_error(c, 404, "That playlist isn't there any more.");
    } else {
        char name[PLAYLIST_NAME_MAX];
        text_copy(name, sizeof name, store.lists[index].name);
        if (!playlists_delete(&store, index)) {
            respond_error(c, 500, "The playlist couldn't be deleted. Is the SD card locked?");
        } else {
            changed(s, "Deleted the playlist \"%s\".", name);
            respond_ok(c);
        }
    }
    playlists_free(&store);
}

/* ---- Lyrics downloads (done by the app) ------------------------------------------------ */

static bool queue_lyrics_path(WebServer *s, const char *full, void *context)
{
    (void)context;
    WebLyricsRequest *r = &s->lyrics_request;
    for (int i = 0; i < r->count; i++) {
        if (strcmp(r->paths[i], full) == 0)
            return true;
    }
    char **grown = realloc(r->paths, (size_t)(r->count + 1) * sizeof *grown);
    if (!grown)
        return false;
    r->paths = grown;
    char *copy = text_dup(full);
    if (!copy)
        return false;
    r->paths[r->count++] = copy;
    return true;
}

static void lyrics_status_json(const WebServer *s, Str *json)
{
    const WebLyricsStatus *l = &s->lyrics;
    str_printf(json, "{\"available\":%s,\"running\":%s,\"done\":%d,\"total\":%d,\"words\":%d,\"lines\":%d,"
                     "\"plain\":%d,\"not_found\":%d,\"finished\":%u,\"waiting\":%s",
               l->available ? "true" : "false", l->running ? "true" : "false", l->done, l->total, l->words, l->lines,
               l->plain, l->not_found, l->finished, s->lyrics_pending ? "true" : "false");
    json_field(json, "reason", l->reason, true);
    json_field(json, "current", l->current, true);
    json_field(json, "message", l->message, true);
    str_add(json, "}");
}

/* GET: how downloads are going. POST: download lyrics for the songs listed in the body (one path per line;
   folders mean every song in them), or ?all=1 for every song; ?replace=1 looks again for songs that have some. */
static void handle_lyrics(WebServer *s, WebConn *c)
{
    if (strcmp(c->method, "POST") == 0) {
        char all[4] = "", replace[4] = "";
        query_param(c->target, "all", all, sizeof all);
        query_param(c->target, "replace", replace, sizeof replace);
        if (!s->lyrics.available) {
            respond_error(c, 503, s->lyrics.reason[0] ? s->lyrics.reason : "The 3DS can't download lyrics right now.");
            return;
        }
        int before = s->lyrics_request.count;
        bool ok = each_body_path(s, c, queue_lyrics_path, NULL);
        if (!ok) {
            respond_error(c, 400, "Some of the selected items aren't there any more.");
            return;
        }
        bool every = all[0] == '1';
        if (!every && s->lyrics_request.count == before) {
            respond_error(c, 400, "Choose songs or folders to find lyrics for.");
            return;
        }
        s->lyrics_request.all |= every;
        s->lyrics_request.replace |= replace[0] == '1';
        s->lyrics_request.stop = false;
        s->lyrics_pending = true;
        snprintf(s->last_event, sizeof s->last_event, T("Asked to find lyrics online."));
    }
    Str json = { 0 };
    lyrics_status_json(s, &json);
    respond_json(c, 200, &json);
    free(json.data);
}

static void handle_lyrics_stop(WebServer *s, WebConn *c)
{
    webserver_free_lyrics(&s->lyrics_request);
    s->lyrics_request.stop = true;
    s->lyrics_pending = true;
    respond_ok(c);
}

bool webserver_take_lyrics(WebServer *s, WebLyricsRequest *out)
{
    if (!s->lyrics_pending)
        return false;
    *out = s->lyrics_request;
    memset(&s->lyrics_request, 0, sizeof s->lyrics_request);
    s->lyrics_pending = false;
    return true;
}

void webserver_free_lyrics(WebLyricsRequest *r)
{
    for (int i = 0; i < r->count; i++)
        free(r->paths[i]);
    free(r->paths);
    memset(r, 0, sizeof *r);
}

void webserver_set_lyrics_status(WebServer *s, const WebLyricsStatus *status)
{
    s->lyrics = *status;
}

/* Handles a request whose headers (and any small body) have arrived. */
static void handle_request(WebServer *s, WebConn *c)
{
    const char *root = s->config.root;
    char rel[WEB_PATH_MAX] = "";
    char full[WEB_PATH_MAX];
    char name[256] = "";
    char target_path[WEB_PATH_MAX];
    query_param(c->target, "path", rel, sizeof rel);
    bool has_path = webserver_resolve(root, rel, full, sizeof full);
    bool at_root = strcmp(full, root) == 0;

    switch ((Route)c->route) {
    case ROUTE_PAGE:
        if (strcmp(c->method, "GET") != 0) {
            respond_error(c, 405, "Use GET.");
            return;
        }
        respond(c, 200, "text/html; charset=utf-8", NULL, 0, NULL);
        /* Content-Length was 0 above: rewrite the headers with the page's size. */
        {
            Str h = { 0 };
            str_printf(&h, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %lu\r\n"
                           "Cache-Control: no-store\r\n%s\r\n",
                       (unsigned long)s->config.page_size, c->keep_alive ? "" : "Connection: close\r\n");
            free(c->out);
            c->out = h.data;
            c->out_len = h.failed ? 0 : h.len;
            c->mem = s->config.page;
            c->mem_len = s->config.page_size;
        }
        return;
    case ROUTE_LOGIN:
        handle_login(s, c);
        return;
    case ROUTE_LOGOUT: {
        int session = session_index(s, c->head);
        if (session >= 0)
            s->sessions[session][0] = '\0';
        respond(c, 200, "application/json; charset=utf-8", "{\"ok\":true}", 11,
                "Set-Cookie: mp_session=; Path=/; Max-Age=0\r\n");
        return;
    }
    case ROUTE_NOT_FOUND:
        respond_error(c, 404, "There's nothing here.");
        return;
    case ROUTE_THEME: {
        /* Only colours: shown before signing in, so the page looks like the app straight away. */
        const char *json = s->config.theme_json ? s->config.theme_json : "{}";
        respond(c, 200, "application/json; charset=utf-8", json, strlen(json), NULL);
        return;
    }
    default:
        break;
    }

    if (!c->authed) {
        respond_error(c, 401, "Enter the PIN shown on the 3DS.");
        return;
    }
    s->last_authed_ms = s->config.now_ms();
    if (!has_path) {
        respond_error(c, 400, "That path can't be used on the SD card.");
        return;
    }

    switch ((Route)c->route) {
    case ROUTE_INFO: {
        Str json = { 0 };
        long long free_bytes = s->config.free_bytes ? s->config.free_bytes() : -1;
        str_printf(&json, "{\"free\":%lld,\"pin_locked\":false}", free_bytes);
        respond_json(c, 200, &json);
        free(json.data);
        return;
    }
    case ROUTE_LIST:
        handle_list(s, c, rel, full);
        return;
    case ROUTE_TAGS:
        handle_tags(s, c, full);
        return;
    case ROUTE_ARCHIVE:
        handle_archive(s, c, full, at_root);
        return;
    case ROUTE_PLAYLISTS:
        handle_playlists(s, c);
        return;
    case ROUTE_PLAYLIST:
        handle_playlist(s, c);
        return;
    case ROUTE_PLAYLIST_SAVE:
        handle_playlist_save(s, c);
        return;
    case ROUTE_PLAYLIST_DELETE:
        handle_playlist_delete(s, c);
        return;
    case ROUTE_LYRICS:
        handle_lyrics(s, c);
        return;
    case ROUTE_LYRICS_STOP:
        handle_lyrics_stop(s, c);
        return;
    case ROUTE_MKDIR:
        if (!query_param(c->target, "name", name, sizeof name) || !valid_name(name) ||
            !path_join(target_path, sizeof target_path, full, name)) {
            respond_error(c, 400, "Folder names can't be empty, end with a dot or use \\ / : * ? \" < > |.");
        } else if (exists(target_path)) {
            respond_error(c, 409, "Something with that name is already here.");
        } else if (mkdir(target_path, 0777) != 0) {
            respond_error(c, 500, "The folder couldn't be made. Is the SD card locked or full?");
        } else {
            changed(s, "Made the folder \"%s\".", name);
            respond_ok(c);
        }
        return;
    case ROUTE_RENAME: {
        char parent[WEB_PATH_MAX];
        text_copy(parent, sizeof parent, full);
        if (at_root || !exists(full)) {
            respond_error(c, 404, "That item isn't there any more.");
        } else if (!query_param(c->target, "name", name, sizeof name) || !valid_name(name) ||
                   !path_strip_last(parent) || !path_join(target_path, sizeof target_path, parent, name)) {
            respond_error(c, 400, "Names can't be empty, end with a dot or use \\ / : * ? \" < > |.");
        } else if (strcasecmp(target_path, full) != 0 && exists(target_path)) {
            respond_error(c, 409, "Something with that name is already here.");
        } else if ((release(s, full), rename(full, target_path) != 0)) {
            respond_error(c, 500, "Renaming failed. Is the SD card locked?");
        } else {
            changed(s, "Renamed to \"%s\".", name);
            respond_ok(c);
        }
        return;
    }
    case ROUTE_MOVE: {
        char to_rel[WEB_PATH_MAX] = "";
        char to_full[WEB_PATH_MAX];
        query_param(c->target, "to", to_rel, sizeof to_rel);
        size_t len = strlen(full);
        if (at_root || !exists(full)) {
            respond_error(c, 404, "That item isn't there any more.");
        } else if (!webserver_resolve(root, to_rel, to_full, sizeof to_full) || !is_folder(to_full)) {
            respond_error(c, 400, "Choose a folder to move it to.");
        } else if (strncmp(to_full, full, len) == 0 && (to_full[len] == '/' || to_full[len] == '\0')) {
            respond_error(c, 400, "A folder can't go inside itself.");
        } else if (!path_join(target_path, sizeof target_path, to_full, path_basename(full))) {
            respond_error(c, 400, "That path is too long.");
        } else if (strcmp(target_path, full) == 0) {
            respond_ok(c); /* already there */
        } else if (exists(target_path)) {
            respond_error(c, 409, "That folder already has something with the same name.");
        } else if ((release(s, full), rename(full, target_path) != 0)) {
            respond_error(c, 500, "Moving failed. Is the SD card locked?");
        } else {
            changed(s, "Moved \"%s\".", path_basename(full));
            respond_ok(c);
        }
        return;
    }
    case ROUTE_DELETE:
        if (at_root) {
            respond_error(c, 400, "The Music folder itself can't be deleted.");
        } else if (!exists(full)) {
            respond_error(c, 404, "That item isn't there any more.");
        } else if ((release(s, full), !delete_tree(full, 0))) {
            respond_error(c, 500, "Some files couldn't be deleted. Is the SD card locked?");
        } else {
            changed(s, "Deleted \"%s\".", path_basename(full));
            respond_ok(c);
        }
        return;
    case ROUTE_DOWNLOAD: {
        FILE *f = (!at_root && !is_folder(full)) ? file_open_buffered(full, "rb", 128 * 1024) : NULL;
        if (!f) {
            respond_error(c, 404, "That file isn't there any more.");
            return;
        }
        struct stat st;
        long long size = stat(full, &st) == 0 ? (long long)st.st_size : 0;
        /* filename* carries the UTF-8 name, percent-encoded. */
        Str extra = { 0 };
        str_add(&extra, "Content-Disposition: attachment; filename*=UTF-8''");
        for (const unsigned char *p = (const unsigned char *)path_basename(full); *p; p++) {
            if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || strchr("-._~", *p))
                str_put(&extra, (const char *)p, 1);
            else
                str_printf(&extra, "%%%02X", *p);
        }
        str_add(&extra, "\r\n");
        Str h = { 0 };
        str_printf(&h, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %lld\r\n%s%s\r\n",
                   size, extra.data ? extra.data : "", c->keep_alive ? "" : "Connection: close\r\n");
        free(extra.data);
        free(c->out);
        c->out = h.data;
        c->out_len = h.failed ? 0 : h.len;
        c->out_sent = 0;
        c->stream = f;
        c->stream_left = size;
        c->state = CONN_RESPONSE;
        return;
    }
    default:
        respond_error(c, 404, "There's nothing here.");
        return;
    }
}

/* Called once the headers are in: decides the route and how to read the body. */
static void begin_request(WebServer *s, WebConn *c, size_t header_end)
{
    char *head = c->head;
    head[header_end - 2] = '\0'; /* end the text at the blank line, keep the body bytes after it */
    if (sscanf(head, "%7s %2047s", c->method, c->target) != 2) {
        c->close_after = true;
        respond_error(c, 400, "That request couldn't be read.");
        return;
    }
    const char *length = strcasestr(head, "\nContent-Length:");
    c->content_length = length ? strtoll(length + 16, NULL, 10) : 0;
    if (c->content_length < 0)
        c->content_length = 0;
    const char *connection = strcasestr(head, "\nConnection:");
    if (connection && strncasecmp(connection + 12 + strspn(connection + 12, " "), "close", 5) == 0)
        c->keep_alive = false;
    if (strstr(head, "HTTP/1.0"))
        c->keep_alive = false;
    c->authed = cookie_session(s, head);

    char path[64];
    size_t plen = strcspn(c->target, "?");
    if (plen >= sizeof path)
        plen = sizeof path - 1;
    memcpy(path, c->target, plen);
    path[plen] = '\0';
    static const struct { const char *path; Route route; } routes[] = {
        { "/", ROUTE_PAGE }, { "/index.html", ROUTE_PAGE }, { "/api/login", ROUTE_LOGIN },
        { "/api/logout", ROUTE_LOGOUT }, { "/api/info", ROUTE_INFO }, { "/api/list", ROUTE_LIST },
        { "/api/upload", ROUTE_UPLOAD }, { "/api/mkdir", ROUTE_MKDIR }, { "/api/rename", ROUTE_RENAME },
        { "/api/move", ROUTE_MOVE }, { "/api/delete", ROUTE_DELETE }, { "/api/download", ROUTE_DOWNLOAD },
        { "/api/tags", ROUTE_TAGS }, { "/api/archive", ROUTE_ARCHIVE },
        { "/api/theme", ROUTE_THEME }, { "/api/playlists", ROUTE_PLAYLISTS }, { "/api/playlist", ROUTE_PLAYLIST },
        { "/api/playlist/save", ROUTE_PLAYLIST_SAVE }, { "/api/playlist/delete", ROUTE_PLAYLIST_DELETE },
        { "/api/lyrics", ROUTE_LYRICS }, { "/api/lyrics/stop", ROUTE_LYRICS_STOP },
    };
    c->route = ROUTE_NOT_FOUND;
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        if (strcmp(path, routes[i].path) == 0)
            c->route = routes[i].route;
    }
    bool post = strcmp(c->method, "POST") == 0;
    bool changes = (c->route >= ROUTE_UPLOAD && c->route <= ROUTE_DELETE) || c->route == ROUTE_PLAYLIST_SAVE ||
                   c->route == ROUTE_PLAYLIST_DELETE || c->route == ROUTE_LYRICS_STOP;
    if ((changes || c->route == ROUTE_LOGIN || c->route == ROUTE_LOGOUT) && !post) {
        c->close_after = c->content_length > 0;
        respond_error(c, 405, "Use POST.");
        return;
    }

    /* Bytes that arrived after the headers are the start of the body. */
    size_t extra = c->head_len - header_end;
    const char *start = c->head + header_end;

    if (c->route == ROUTE_UPLOAD) {
        char rel[WEB_PATH_MAX] = "";
        char name[256] = "";
        char folder[WEB_PATH_MAX];
        char overwrite[8] = "";
        query_param(c->target, "path", rel, sizeof rel);
        query_param(c->target, "overwrite", overwrite, sizeof overwrite);
        c->close_after = true; /* refusing an upload means not reading the rest of it */
        if (!c->authed) {
            respond_error(c, 401, "Enter the PIN shown on the 3DS.");
            return;
        }
        if (!webserver_resolve(s->config.root, rel, folder, sizeof folder) || !is_folder(folder) ||
            !query_param(c->target, "name", name, sizeof name) || !valid_name(name) ||
            !path_join(c->upload_final, sizeof c->upload_final, folder, name)) {
            respond_error(c, 400, "File names can't end with a dot or use \\ / : * ? \" < > |.");
            return;
        }
        if (exists(c->upload_final) && strcmp(overwrite, "1") != 0) {
            respond_error(c, 409, "A file with that name is already here.");
            return;
        }
        snprintf(c->upload_temp, sizeof c->upload_temp, "%s.part", c->upload_final);
        c->upload = file_open_buffered(c->upload_temp, "wb", 128 * 1024);
        if (!c->upload) {
            respond_error(c, 500, "The file couldn't be created. Is the SD card locked?");
            return;
        }
        c->close_after = false;
        s->last_authed_ms = s->config.now_ms();
        text_copy(s->upload_name, sizeof s->upload_name, name);
        s->upload_done = 0;
        s->upload_total = c->content_length;
        snprintf(s->last_event, sizeof s->last_event, T("Receiving \"%s\"..."), name);
        if (extra > (size_t)c->content_length)
            extra = (size_t)c->content_length;
        if (extra > 0 && fwrite(start, 1, extra, c->upload) != extra) {
            close_conn(s, c);
            return;
        }
        c->body_read = (long long)extra;
        s->upload_done = c->body_read;
        c->state = CONN_BODY;
        return;
    }

    if (c->content_length > WEB_BODY_MAX) {
        c->close_after = true;
        respond_error(c, 413, "That request is too large.");
        return;
    }
    c->body = malloc((size_t)c->content_length + 1);
    if (!c->body) {
        c->close_after = true;
        respond_error(c, 500, "Not enough memory for that request.");
        return;
    }
    if (extra > (size_t)c->content_length)
        extra = (size_t)c->content_length;
    memcpy(c->body, start, extra);
    c->body[extra] = '\0';
    c->body_len = extra;
    c->body_read = (long long)extra;
    c->state = CONN_BODY;
}

/* An upload's last byte has arrived: put the file in place. */
static void finish_upload(WebServer *s, WebConn *c)
{
    bool ok = fclose(c->upload) == 0;
    c->upload = NULL;
    if (ok && exists(c->upload_final)) {
        release(s, c->upload_final);
        remove(c->upload_final); /* overwriting was asked for */
        note_edited(s, c->upload_final);
    }
    if (!ok || rename(c->upload_temp, c->upload_final) != 0) {
        remove(c->upload_temp);
        s->upload_name[0] = '\0';
        respond_error(c, 507, "The file couldn't be saved. Is the SD card full?");
        return;
    }
    s->files_received++;
    s->upload_name[0] = '\0';
    changed(s, "Received \"%s\".", path_basename(c->upload_final));
    respond_ok(c);
}

/* ---- The loop -------------------------------------------------------------------------- */

static void accept_new(WebServer *s)
{
    for (;;) {
        struct sockaddr_in addr;
        socklen_t len = sizeof addr;
        int fd = accept(s->listen_fd, (struct sockaddr *)&addr, &len);
        if (fd < 0)
            return;
        WebConn *slot = NULL;
        for (int i = 0; i < WEB_MAX_CONNECTIONS && !slot; i++) {
            if (s->conns[i].state == CONN_FREE)
                slot = &s->conns[i];
        }
        if (!slot) {
            close(fd); /* too many at once: the browser retries */
            continue;
        }
        set_nonblocking(fd);
        slot->fd = fd;
        slot->state = CONN_HEADERS;
        slot->last_ms = s->config.now_ms();
        reset_request(slot);
    }
}

/* Reads request bytes. Returns false when the connection was closed. */
static bool read_headers(WebServer *s, WebConn *c)
{
    for (;;) {
        if (c->head_len >= sizeof c->head - 1) {
            c->close_after = true;
            respond_error(c, 431, "The request headers are too large.");
            return true;
        }
        ssize_t n = recv(c->fd, c->head + c->head_len, sizeof c->head - 1 - c->head_len, 0);
        if (n == 0 || (n < 0 && !would_block())) {
            close_conn(s, c);
            return false;
        }
        if (n < 0)
            return true;
        c->head_len += (size_t)n;
        c->head[c->head_len] = '\0';
        c->last_ms = s->config.now_ms();
        char *end = strstr(c->head, "\r\n\r\n");
        if (end) {
            begin_request(s, c, (size_t)(end - c->head) + 4);
            return true;
        }
    }
}

static bool read_body(WebServer *s, WebConn *c, size_t *budget)
{
    while (c->body_read < c->content_length && *budget > 0) {
        unsigned char buf[16384];
        long long want = c->content_length - c->body_read;
        size_t n_want = want < (long long)sizeof buf ? (size_t)want : sizeof buf;
        ssize_t n = recv(c->fd, buf, n_want, 0);
        if (n == 0 || (n < 0 && !would_block())) {
            close_conn(s, c);
            return false;
        }
        if (n < 0)
            return true;
        c->last_ms = s->config.now_ms();
        if (c->upload) {
            if (fwrite(buf, 1, (size_t)n, c->upload) != (size_t)n) {
                fclose(c->upload);
                c->upload = NULL;
                remove(c->upload_temp);
                s->upload_name[0] = '\0';
                c->close_after = true;
                respond_error(c, 507, "The SD card is full.");
                return true;
            }
            s->upload_done += n;
            s->last_authed_ms = c->last_ms;
        } else if (c->body && c->body_len + (size_t)n <= (size_t)c->content_length) {
            memcpy(c->body + c->body_len, buf, (size_t)n);
            c->body_len += (size_t)n;
            c->body[c->body_len] = '\0';
        }
        c->body_read += n;
        *budget = *budget > (size_t)n ? *budget - (size_t)n : 0;
    }
    if (c->body_read >= c->content_length) {
        if (c->upload)
            finish_upload(s, c);
        else
            handle_request(s, c);
    }
    return true;
}

/* Sends what it can. Returns false when the connection was closed. */
static bool send_some(WebServer *s, WebConn *c, size_t *budget)
{
    for (;;) {
        const void *data;
        size_t left;
        if (c->out_sent < c->out_len) {
            data = c->out + c->out_sent;
            left = c->out_len - c->out_sent;
        } else if (c->mem_sent < c->mem_len) {
            data = c->mem + c->mem_sent;
            left = c->mem_len - c->mem_sent;
        } else if (c->chunk_sent < c->chunk_len) {
            data = c->chunk + c->chunk_sent;
            left = c->chunk_len - c->chunk_sent;
        } else if (c->stream && c->stream_left > 0 && *budget > 0) {
            size_t want = c->stream_left < (long long)sizeof c->chunk ? (size_t)c->stream_left : sizeof c->chunk;
            c->chunk_len = fread(c->chunk, 1, want, c->stream);
            c->chunk_sent = 0;
            if (c->chunk_len == 0) {
                close_conn(s, c); /* the file got shorter */
                return false;
            }
            c->stream_left -= (long long)c->chunk_len;
            *budget = *budget > c->chunk_len ? *budget - c->chunk_len : 0;
            continue;
        } else if (c->stream && c->stream_left > 0) {
            return true; /* budget used up: more next time */
        } else if (c->zip && c->zip->sent < c->zip->total && *budget > 0) {
            c->chunk_len = zip_read(c->zip, c->chunk, sizeof c->chunk);
            c->chunk_sent = 0;
            if (c->chunk_len == 0) {
                close_conn(s, c);
                return false;
            }
            *budget = *budget > c->chunk_len ? *budget - c->chunk_len : 0;
            continue;
        } else if (c->zip && c->zip->sent < c->zip->total) {
            return true;
        } else {
            /* Done. */
            if (c->close_after || !c->keep_alive) {
                close_conn(s, c);
                return false;
            }
            reset_request(c);
            c->state = CONN_HEADERS;
            return true;
        }
        ssize_t n = send(c->fd, data, left, SEND_FLAGS);
        if (n < 0 && would_block())
            return true;
        if (n <= 0) {
            close_conn(s, c);
            return false;
        }
        c->last_ms = s->config.now_ms();
        if (c->out_sent < c->out_len)
            c->out_sent += (size_t)n;
        else if (c->mem_sent < c->mem_len)
            c->mem_sent += (size_t)n;
        else
            c->chunk_sent += (size_t)n;
    }
}

bool webserver_start(WebServer *s, const WebServerConfig *config, int port)
{
    memset(s, 0, sizeof *s);
    s->config = *config;
    for (int i = 0; i < WEB_MAX_CONNECTIONS; i++) {
        s->conns[i].fd = -1;
        s->conns[i].state = CONN_FREE;
    }
    s->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (s->listen_fd < 0)
        return false;
    int one = 1;
    setsockopt(s->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s->listen_fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(s->listen_fd, 8) != 0) {
        close(s->listen_fd);
        s->listen_fd = -1;
        return false;
    }
    socklen_t len = sizeof addr;
    s->port = getsockname(s->listen_fd, (struct sockaddr *)&addr, &len) == 0 ? ntohs(addr.sin_port) : port;
    set_nonblocking(s->listen_fd);
    snprintf(s->last_event, sizeof s->last_event, T("Waiting for a browser."));
    return true;
}

void webserver_poll(WebServer *s, size_t byte_budget)
{
    if (s->listen_fd < 0)
        return;
    accept_new(s);
    uint64_t now = s->config.now_ms();
    for (int i = 0; i < WEB_MAX_CONNECTIONS; i++) {
        WebConn *c = &s->conns[i];
        if (c->state == CONN_FREE)
            continue;
        if (now - c->last_ms > IDLE_TIMEOUT_MS) {
            close_conn(s, c);
            continue;
        }
        if (c->state == CONN_HEADERS && !read_headers(s, c))
            continue;
        if (c->state == CONN_BODY && !read_body(s, c, &byte_budget))
            continue;
        if (c->state == CONN_RESPONSE)
            send_some(s, c, &byte_budget);
    }
}

void webserver_stop(WebServer *s)
{
    for (int i = 0; i < WEB_MAX_CONNECTIONS; i++) {
        if (s->conns[i].state != CONN_FREE)
            close_conn(s, &s->conns[i]);
    }
    if (s->listen_fd >= 0)
        close(s->listen_fd);
    s->listen_fd = -1;
    for (int i = 0; i < s->edited_count; i++)
        free(s->edited[i]);
    free(s->edited);
    s->edited = NULL;
    s->edited_count = 0;
    webserver_free_lyrics(&s->lyrics_request);
    s->lyrics_pending = false;
}

bool webserver_browser_active(const WebServer *s, uint64_t ms)
{
    return s->last_authed_ms != 0 && s->config.now_ms() - s->last_authed_ms < ms;
}
