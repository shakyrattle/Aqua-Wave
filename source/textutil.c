#include "textutil.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

char *text_dup(const char *s)
{
    size_t len = strlen(s);
    char *copy = malloc(len + 1);
    if (copy)
        memcpy(copy, s, len + 1);
    return copy;
}

bool text_copy(char *dst, size_t dst_size, const char *src)
{
    if (dst_size == 0)
        return false;
    size_t len = strlen(src);
    if (len >= dst_size) {
        memcpy(dst, src, dst_size - 1);
        dst[dst_size - 1] = '\0';
        return false;
    }
    memcpy(dst, src, len + 1);
    return true;
}

static bool is_digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

static unsigned char fold(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c - 'A' + 'a') : c;
}

int text_natural_compare(const char *a, const char *b)
{
    int c = text_natural_compare_ci(a, b);
    if (c != 0)
        return c;
    c = strcmp(a, b);
    return (c > 0) - (c < 0);
}

int text_natural_compare_ci(const char *a, const char *b)
{
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;

    while (*pa && *pb) {
        if (is_digit(*pa) && is_digit(*pb)) {
            /* Compare whole numbers: skip leading zeros, then longer means larger. */
            while (*pa == '0' && is_digit(pa[1]))
                pa++;
            while (*pb == '0' && is_digit(pb[1]))
                pb++;
            const unsigned char *ea = pa;
            const unsigned char *eb = pb;
            while (is_digit(*ea))
                ea++;
            while (is_digit(*eb))
                eb++;
            size_t la = (size_t)(ea - pa);
            size_t lb = (size_t)(eb - pb);
            if (la != lb)
                return la < lb ? -1 : 1;
            int c = memcmp(pa, pb, la);
            if (c != 0)
                return c < 0 ? -1 : 1;
            pa = ea;
            pb = eb;
            continue;
        }

        unsigned char ca = fold(*pa);
        unsigned char cb = fold(*pb);
        if (ca != cb)
            return ca < cb ? -1 : 1;
        pa++;
        pb++;
    }

    if (*pa)
        return 1;
    if (*pb)
        return -1;
    return 0;
}

void text_strip_extension(char *out, size_t out_size, const char *name)
{
    if (out_size == 0)
        return;
    const char *dot = strrchr(name, '.');
    size_t len = (dot && dot != name) ? (size_t)(dot - name) : strlen(name);
    if (len >= out_size)
        len = out_size - 1;
    memcpy(out, name, len);
    out[len] = '\0';
}

void text_ascii_upper(char *s)
{
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z')
            *s = (char)(*s - 'a' + 'A');
    }
}

void text_upper(char *s)
{
    unsigned char *p = (unsigned char *)s;
    for (; *p; p++) {
        if (*p >= 'a' && *p <= 'z') {
            *p = (unsigned char)(*p - 'a' + 'A');
        } else if (*p == 0xC3 && p[1] >= 0xA0 && p[1] <= 0xBE && p[1] != 0xB7) {
            p[1] -= 0x20; /* à..þ -> À..Þ (not ÷) */
            p++;
        } else if (*p == 0xC5 && (p[1] == 0x93 || p[1] == 0xA1 || p[1] == 0xBE || p[1] == 0x82)) {
            p[1] -= 1; /* œ š ž ł -> Œ Š Ž Ł */
            p++;
        }
    }
}

bool path_join(char *out, size_t out_size, const char *dir, const char *name)
{
    size_t dir_len = strlen(dir);
    size_t name_len = strlen(name);
    bool needs_slash = dir_len > 0 && dir[dir_len - 1] != '/';
    size_t total = dir_len + (needs_slash ? 1 : 0) + name_len;
    if (total + 1 > out_size)
        return false;

    memmove(out, dir, dir_len);
    size_t pos = dir_len;
    if (needs_slash)
        out[pos++] = '/';
    memcpy(out + pos, name, name_len);
    out[total] = '\0';
    return true;
}

const char *path_basename(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

bool path_strip_last(char *path)
{
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/' && path[len - 2] != ':')
        path[--len] = '\0';

    char *slash = strrchr(path, '/');
    if (!slash || slash[1] == '\0')
        return false; /* no separator, or already a root such as "/" or "sdmc:/" */

    if (slash == path || slash[-1] == ':')
        slash[1] = '\0'; /* keep the root separator: "/a" -> "/", "sdmc:/a" -> "sdmc:/" */
    else
        *slash = '\0';
    return true;
}

FILE *file_open_buffered(const char *path, const char *mode, size_t buffer_size)
{
    FILE *f = fopen(path, mode);
    if (f)
        setvbuf(f, NULL, _IOFBF, buffer_size); /* the C library allocates it and frees it in fclose */
    return f;
}

void path_make_parent_folders(const char *path)
{
    char buf[1024];
    if (!text_copy(buf, sizeof buf, path))
        return;
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/' || p[-1] == ':')
            continue; /* skip the root of "sdmc:/" */
        *p = '\0';
        mkdir(buf, 0777);
        *p = '/';
    }
}
