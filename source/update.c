#include "update.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "textutil.h"

#define WAIT_MS    200    /* how often stopping is noticed */
#define QUIET_MS   10000  /* nothing arriving for this long: the computer is gone */

uint32_t update_crc(uint32_t crc, const void *data, size_t size)
{
    static uint32_t table[256];
    if (!table[1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++)
                v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            table[i] = v;
        }
    }
    const uint8_t *p = data;
    crc = ~crc;
    while (size--)
        crc = table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

/* Three numbers with points between them. */
static bool read_version(const char *text, int out[3])
{
    for (int i = 0; i < 3; i++) {
        char *end;
        if (*text < '0' || *text > '9')
            return false;
        long n = strtol(text, &end, 10);
        if (n > 999 || *end != (i < 2 ? '.' : '\0'))
            return false;
        out[i] = (int)n;
        text = end + 1;
    }
    return true;
}

int update_compare(const char *a, const char *b)
{
    int x[3] = { 0 }, y[3] = { 0 };
    if (!read_version(a, x))
        memset(x, 0, sizeof x);
    if (!read_version(b, y))
        memset(y, 0, sizeof y);
    for (int i = 0; i < 3; i++)
        if (x[i] != y[i])
            return x[i] < y[i] ? -1 : 1;
    return 0;
}

bool update_release_url(const UpdateOffer *offer, UpdateKind kind, char *out, size_t size)
{
    int n = snprintf(out, size, UPDATE_RELEASES "/download/v%s/aqua-wave.%s", offer->version,
                     kind == UPDATE_CIA ? "cia" : "3dsx");
    return n > 0 && (size_t)n < size;
}

static bool read_offer(const char *text, UpdateOffer *out)
{
    memset(out, 0, sizeof *out);
    size_t header = strlen(UPDATE_HEADER);
    if (strncmp(text, UPDATE_HEADER, header) != 0 || (text[header] != '\n' && text[header] != '\r'))
        return false;
    for (const char *p = strchr(text, '\n'); p && *++p; p = strchr(p, '\n')) {
        char line[128];
        size_t n = strcspn(p, "\r\n");
        if (n >= sizeof line)
            continue;
        memcpy(line, p, n);
        line[n] = '\0';
        char *value = strstr(line, " = ");
        if (!value)
            continue;
        *value = '\0';
        value += 3;
        if (strcmp(line, "computer") == 0) {
            text_copy(out->computer, sizeof out->computer, value);
        } else if (strcmp(line, "build") == 0) {
            text_copy(out->build, sizeof out->build, value);
        } else if (strcmp(line, "version") == 0) {
            text_copy(out->version, sizeof out->version, value);
        } else if (strcmp(line, "port") == 0) {
            out->port = atoi(value);
        } else if (strcmp(line, "3dsx") == 0 || strcmp(line, "cia") == 0) {
            UpdateKind kind = line[0] == '3' ? UPDATE_3DSX : UPDATE_CIA;
            char *end;
            unsigned long size = strtoul(value, &end, 10);
            if (end == value || *end != ' ' || size > UPDATE_MAX_SIZE)
                continue;
            out->size[kind] = (uint32_t)size;
            out->crc[kind] = (uint32_t)strtoul(end + 1, NULL, 16);
        }
    }
    return out->build[0] && (out->size[UPDATE_3DSX] || out->size[UPDATE_CIA]);
}

bool update_parse(const char *text, UpdateOffer *out)
{
    return read_offer(text, out) && out->port > 0 && out->port < 65536;
}

bool update_parse_release(const char *text, UpdateOffer *out)
{
    int version[3];
    out->release = false;
    if (!read_offer(text, out) || !read_version(out->version, version)) /* it becomes part of an address */
        return false;
    out->release = true;
    return true;
}

void update_sink_start(UpdateSink *sink, const UpdateOffer *offer, UpdateKind kind,
                       bool (*write)(const void *data, size_t size, void *context), void *context, volatile uint32_t *done)
{
    *sink = (UpdateSink){ .size = offer->size[kind], .crc = offer->crc[kind], .done = done, .write = write, .context = context };
    *done = 0;
}

bool update_sink_take(UpdateSink *sink, const void *data, size_t size)
{
    if (sink->result != UPDATE_OK)
        return false;
    if (size > sink->size - *sink->done) {
        sink->result = UPDATE_ERR_DAMAGED; /* more than promised: built again meanwhile */
        return false;
    }
    /* Checked before the last piece is written, so a damaged file is never complete. */
    sink->sum = update_crc(sink->sum, data, size);
    if (*sink->done + size == sink->size && sink->sum != sink->crc)
        sink->result = UPDATE_ERR_DAMAGED;
    else if (size && !sink->write(data, size, sink->context))
        sink->result = UPDATE_ERR_WRITE;
    if (sink->result != UPDATE_OK)
        return false;
    *sink->done += (uint32_t)size;
    return true;
}

/* 1: ready, 0: not yet, -1: broken. */
static int wait_for(int fd)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval tv = { 0, WAIT_MS * 1000 };
    int n = select(fd + 1, &set, NULL, NULL, &tv);
    if (n < 0)
        return errno == EINTR ? 0 : -1;
    return n > 0 ? 1 : 0;
}

bool update_find(UpdateOffer *out, uint32_t broadcast, int timeout_ms, const volatile bool *stop)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return false;
#ifndef __3DS__
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one); /* the 3DS allows it without */
#endif
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(UPDATE_PORT);
    bool found = false;
    for (int waited = 0; waited < timeout_ms && !found && !*stop; waited += WAIT_MS) {
        if (waited % (WAIT_MS * 4) == 0) { /* asked again now and then: Wi-Fi may lose it */
            to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
            sendto(fd, UPDATE_QUESTION, strlen(UPDATE_QUESTION), 0, (struct sockaddr *)&to, sizeof to);
            if (broadcast && broadcast != htonl(INADDR_BROADCAST)) {
                to.sin_addr.s_addr = broadcast;
                sendto(fd, UPDATE_QUESTION, strlen(UPDATE_QUESTION), 0, (struct sockaddr *)&to, sizeof to);
            }
        }
        if (wait_for(fd) <= 0)
            continue;
        char text[1024];
        struct sockaddr_in from;
        socklen_t from_len = sizeof from;
        int n = (int)recvfrom(fd, text, sizeof text - 1, 0, (struct sockaddr *)&from, &from_len);
        if (n <= 0)
            continue;
        text[n] = '\0';
        if (update_parse(text, out)) {
            out->address = from.sin_addr.s_addr;
            found = true;
        }
    }
    close(fd);
    return found;
}

static int connect_to(const UpdateOffer *offer, const volatile bool *stop)
{
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons((uint16_t)offer->port);
    to.sin_addr.s_addr = offer->address;
    for (int attempt = 0; attempt < 3 && !*stop; attempt++) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            return -1;
        /* Waiting for the connection is what works on the 3DS (it is quick on a home network, or fails quickly). */
        if (connect(fd, (struct sockaddr *)&to, sizeof to) == 0) {
            fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
            return fd;
        }
        close(fd);
        usleep(200000);
    }
    return -1;
}

UpdateResult update_download(const UpdateOffer *offer, UpdateKind kind,
                             bool (*write)(const void *data, size_t size, void *context), void *context,
                             volatile uint32_t *done, const volatile bool *stop)
{
    UpdateSink sink;
    update_sink_start(&sink, offer, kind, write, context, done);
    int fd = connect_to(offer, stop);
    if (fd < 0)
        return *stop ? UPDATE_STOPPED : UPDATE_ERR_CONNECT;
    enum { ROOM = 32 * 1024 };
    char *buffer = malloc(ROOM + 1);
    if (!buffer) {
        close(fd);
        return UPDATE_ERR_WRITE;
    }
    int asked = snprintf(buffer, ROOM, "GET /aqua-wave.%s HTTP/1.0\r\n\r\n", kind == UPDATE_CIA ? "cia" : "3dsx");
    UpdateResult result = send(fd, buffer, (size_t)asked, 0) == asked ? UPDATE_OK : UPDATE_ERR_LOST;

    size_t held = 0;
    bool in_file = false;
    int quiet = 0;
    while (result == UPDATE_OK && *done < sink.size) {
        if (*stop) {
            result = UPDATE_STOPPED;
            break;
        }
        int ready = wait_for(fd);
        int n = ready > 0 ? (int)recv(fd, buffer + held, ROOM - held, 0) : 0;
        if (ready < 0 || (ready > 0 && n == 0) ||
            (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            result = UPDATE_ERR_LOST;
            break;
        }
        if (n <= 0) {
            quiet += WAIT_MS;
            if (quiet >= QUIET_MS)
                result = UPDATE_ERR_LOST;
            continue;
        }
        quiet = 0;
        held += (size_t)n;
        const char *data = buffer;
        if (!in_file) {
            buffer[held] = '\0';
            const char *end = strstr(buffer, "\r\n\r\n");
            if (!end) {
                if (held >= ROOM)
                    result = UPDATE_ERR_LOST;
                continue;
            }
            if (strncmp(buffer, "HTTP/1.", 7) != 0 || strncmp(buffer + 8, " 200", 4) != 0) {
                result = UPDATE_ERR_LOST;
                break;
            }
            in_file = true;
            data = end + 4;
            held -= (size_t)(data - buffer);
        }
        if (!update_sink_take(&sink, data, held)) {
            result = sink.result;
            break;
        }
        held = 0;
    }
    free(buffer);
    close(fd);
    return result;
}
