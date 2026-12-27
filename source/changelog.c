#include "changelog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void changelog_free(Changelog *c)
{
    free(c->lines);
    c->lines = NULL;
    c->count = 0;
}

static bool add_line(Changelog *c, ChangeKind kind, const char *text)
{
    if (c->count % 32 == 0) {
        ChangeLine *grown = realloc(c->lines, (size_t)(c->count + 32) * sizeof *grown);
        if (!grown)
            return false;
        c->lines = grown;
    }
    ChangeLine *l = &c->lines[c->count++];
    l->kind = kind;
    snprintf(l->text, sizeof l->text, "%s", text);
    return true;
}

/* A word, or the space before it, without Markdown's signs. Links keep their name only. */
static void plain(const char *in, size_t len, char *out, size_t size)
{
    size_t n = 0;
    for (size_t i = 0; i < len && n + 1 < size; i++) {
        if (in[i] == '`' || in[i] == '[' || (in[i] == '*' && i + 1 < len && in[i + 1] == '*'))
            continue;
        if (in[i] == '*' && i > 0 && in[i - 1] == '*')
            continue;
        if (in[i] == ']' && i + 1 < len && in[i + 1] == '(') {
            while (i < len && in[i] != ')')
                i++;
            continue;
        }
        out[n++] = in[i];
    }
    out[n] = '\0';
}

/* Breaks a text into lines that fit. */
static bool add_text(Changelog *c, ChangeKind first, ChangeKind more, const char *text, ChangeMeasure measure, float width)
{
    char line[sizeof c->lines->text] = "";
    ChangeKind kind = first;
    const char *p = text;
    while (*p) {
        while (*p == ' ')
            p++;
        size_t len = strcspn(p, " ");
        if (len == 0)
            break;
        char joined[sizeof line];
        int n = snprintf(joined, sizeof joined, "%s%s%.*s", line, line[0] ? " " : "", (int)len, p);
        if (line[0] && (n >= (int)sizeof joined || measure(joined) > width)) {
            if (!add_line(c, kind, line))
                return false;
            kind = more;
            snprintf(line, sizeof line, "%.*s", (int)len, p);
        } else {
            memcpy(line, joined, sizeof line);
        }
        p += len;
    }
    return !line[0] || add_line(c, kind, line);
}

bool changelog_read(Changelog *c, const char *markdown, size_t size, ChangeMeasure measure, float width)
{
    changelog_free(c);
    const char *p = markdown, *end = markdown + size;
    bool started = false, ok = true;
    char text[1024];
    while (p < end && ok) {
        const char *stop = memchr(p, '\n', (size_t)(end - p));
        size_t len = (size_t)((stop ? stop : end) - p);
        if (len > 3 && strncmp(p, "## ", 3) == 0) {
            if (started)
                ok = add_line(c, CHANGE_GAP, "");
            plain(p + 3, len - 3, text, sizeof text);
            ok = ok && add_line(c, CHANGE_VERSION, text);
            started = true;
        } else if (started && len > 2 && strncmp(p, "- ", 2) == 0) {
            plain(p + 2, len - 2, text, sizeof text);
            ok = add_text(c, CHANGE_ITEM, CHANGE_MORE, text, measure, width);
        } else if (started && len > 0) {
            plain(p, len, text, sizeof text);
            ok = add_text(c, CHANGE_TEXT, CHANGE_TEXT, text, measure, width);
        }
        p += len + (stop ? 1 : 0);
        if (!stop)
            break;
    }
    if (!ok)
        changelog_free(c);
    return ok;
}
