#ifndef CHANGELOG_H
#define CHANGELOG_H

/*
 * What is new in each version, as lines ready to show (Settings > Help & about >
 * What's new). They come from CHANGELOG.md, which is built into the app.
 *
 * Portable: plain C, unit-tested on the host.
 */

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    CHANGE_VERSION, /* "1.1.0" */
    CHANGE_TEXT,    /* a line of a paragraph */
    CHANGE_ITEM,    /* the first line of a point */
    CHANGE_MORE,    /* the lines after it */
    CHANGE_GAP      /* room before the next version */
} ChangeKind;

typedef struct {
    ChangeKind kind;
    char       text[120];
} ChangeLine;

typedef struct {
    ChangeLine *lines;
    int         count;
} Changelog;

/* How wide a text is drawn. */
typedef float (*ChangeMeasure)(const char *text);

/*
 * Reads Markdown: "## version", paragraphs and "- " points; what comes before
 * the first version is left out, and so are **, ` and the addresses of links.
 * Lines are broken at `width`. False when out of memory.
 */
bool changelog_read(Changelog *c, const char *markdown, size_t size, ChangeMeasure measure, float width);
void changelog_free(Changelog *c);

#endif
