#include "session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "textutil.h"

void session_clear(Session *s)
{
    memset(s, 0, sizeof *s);
}

bool session_load(Session *s, const char *file)
{
    session_clear(s);
    FILE *f = fopen(file, "rb");
    if (!f)
        return false;
    char line[SESSION_TEXT_MAX + 32];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char *value = eq + 1;
        if (strcmp(line, "context") == 0)
            s->context = atoi(value);
        else if (strcmp(line, "key") == 0)
            text_copy(s->key, sizeof s->key, value);
        else if (strcmp(line, "title") == 0)
            text_copy(s->title, sizeof s->title, value);
        else if (strcmp(line, "song") == 0)
            text_copy(s->path, sizeof s->path, value);
        else if (strcmp(line, "position") == 0)
            s->position_ms = (uint32_t)strtoul(value, NULL, 10);
    }
    fclose(f);
    return s->path[0] != '\0';
}

/* Values are single lines: line breaks would end them early, so they become spaces. */
static void write_value(FILE *f, const char *name, const char *value)
{
    fprintf(f, "%s=", name);
    for (const char *p = value; *p; p++)
        fputc(*p == '\n' || *p == '\r' ? ' ' : *p, f);
    fputc('\n', f);
}

bool session_save(const Session *s, const char *file)
{
    path_make_parent_folders(file);
    FILE *f = file_open_buffered(file, "wb", 4 * 1024);
    if (!f)
        return false;
    fprintf(f, "# Aqua Wave: the last song, to continue after a restart\n");
    fprintf(f, "context=%d\n", s->context);
    write_value(f, "key", s->key);
    write_value(f, "title", s->title);
    write_value(f, "song", s->path);
    fprintf(f, "position=%lu\n", (unsigned long)s->position_ms);
    return fclose(f) == 0;
}
