#include "lyrics.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "textutil.h"

#define LYRICS_MAX_BYTES (2u << 20)  /* larger files aren't lyrics */
#define DEFAULT_LINE_MS  4000u       /* how long a line lasts when nothing says */

/* ---- Building ------------------------------------------------------------------------ */

void lyrics_init(Lyrics *l)
{
    memset(l, 0, sizeof *l);
}

void lyrics_free(Lyrics *l)
{
    free(l->lines);
    free(l->words);
    free(l->pool);
    lyrics_init(l);
}

/* Stores text in the pool; returns its offset (the words' pointers are set at the end). */
static bool pool_add(Lyrics *l, const char *text, size_t len, size_t *offset)
{
    if (l->pool_len + len + 1 > l->pool_cap) {
        size_t cap = l->pool_cap ? l->pool_cap * 2 : 4096;
        while (cap < l->pool_len + len + 1)
            cap *= 2;
        char *grown = realloc(l->pool, cap);
        if (!grown)
            return false;
        l->pool = grown;
        l->pool_cap = cap;
    }
    *offset = l->pool_len;
    memcpy(l->pool + l->pool_len, text, len);
    l->pool[l->pool_len + len] = '\0';
    l->pool_len += len + 1;
    return true;
}

static bool add_word(Lyrics *l, const char *text, size_t len, uint32_t begin, uint32_t end, bool space_before)
{
    if (l->word_count == l->word_capacity) {
        int cap = l->word_capacity ? l->word_capacity * 2 : 256;
        LyricWord *grown = realloc(l->words, (size_t)cap * sizeof *grown);
        if (!grown)
            return false;
        l->words = grown;
        l->word_capacity = cap;
    }
    size_t offset;
    if (!pool_add(l, text, len, &offset))
        return false;
    LyricWord *w = &l->words[l->word_count++];
    w->text = (const char *)(uintptr_t)offset; /* made a pointer in finish() */
    w->begin = begin;
    w->end = end > begin ? end : begin;
    w->space_before = space_before;
    return true;
}

static LyricLine *add_line(Lyrics *l, uint32_t begin, uint32_t end)
{
    if (l->line_count == l->line_capacity) {
        int cap = l->line_capacity ? l->line_capacity * 2 : 64;
        LyricLine *grown = realloc(l->lines, (size_t)cap * sizeof *grown);
        if (!grown)
            return NULL;
        l->lines = grown;
        l->line_capacity = cap;
    }
    LyricLine *line = &l->lines[l->line_count++];
    memset(line, 0, sizeof *line);
    line->begin = begin;
    line->end = end;
    line->first = l->word_count;
    return line;
}

/* Adds a line's text as words split at spaces, all timed like the line. */
static void add_words_of(Lyrics *l, const char *text, size_t len, uint32_t begin, uint32_t end, bool first_space)
{
    size_t i = 0;
    bool space = first_space;
    while (i < len) {
        while (i < len && isspace((unsigned char)text[i])) {
            i++;
            space = true;
        }
        size_t start = i;
        while (i < len && !isspace((unsigned char)text[i]))
            i++;
        if (i > start) {
            add_word(l, text + start, i - start, begin, end, space);
            space = false;
        }
    }
}

static int compare_lines(const void *a, const void *b)
{
    const LyricLine *x = a, *y = b;
    return (x->begin > y->begin) - (x->begin < y->begin);
}

/* Final touches: word pointers, sorting, missing end times. */
static bool finish(Lyrics *l, LyricsKind kind)
{
    for (int i = 0; i < l->word_count; i++)
        l->words[i].text = l->pool + (uintptr_t)l->words[i].text;
    if (l->line_count == 0) {
        lyrics_free(l);
        return false;
    }
    l->kind = kind;
    if (kind == LYRICS_STATIC)
        return true;
    qsort(l->lines, (size_t)l->line_count, sizeof *l->lines, compare_lines);
    for (int i = 0; i < l->line_count; i++) {
        LyricLine *line = &l->lines[i];
        if (line->end <= line->begin)
            line->end = i + 1 < l->line_count ? l->lines[i + 1].begin : line->begin + DEFAULT_LINE_MS;
    }
    return true;
}

/* ---- Times --------------------------------------------------------------------------- */

bool lyrics_parse_time(const char *s, uint32_t *ms)
{
    while (*s == ' ')
        s++;
    if (!*s)
        return false;
    /* "62.5s", "1500ms" */
    char *end;
    double value = strtod(s, &end);
    if (end != s && *end != ':') {
        if (strncmp(end, "ms", 2) == 0)
            value /= 1000.0;
        else if (*end && *end != 's' && *end != '"' && *end != ' ')
            return false;
        if (value < 0)
            return false;
        *ms = (uint32_t)(value * 1000.0 + 0.5);
        return true;
    }
    /* "h:mm:ss.fff", "m:ss.fff" */
    double total = 0;
    const char *p = s;
    for (int part = 0; part < 3; part++) {
        double v = strtod(p, &end);
        if (end == p || v < 0)
            return false;
        total = total * 60.0 + v;
        if (*end != ':')
            break;
        p = end + 1;
    }
    *ms = (uint32_t)(total * 1000.0 + 0.5);
    return true;
}

/* ---- TTML ------------------------------------------------------------------------------- */

/* Copies an attribute's value (unescaped) from a tag's text, e.g. attr(tag, "begin"). */
static bool attr(const char *tag, size_t tag_len, const char *name, char *out, size_t out_size)
{
    size_t name_len = strlen(name);
    for (size_t i = 0; i + name_len + 2 < tag_len; i++) {
        if (strncmp(tag + i, name, name_len) != 0 || tag[i + name_len] != '=')
            continue;
        if (i > 0 && !isspace((unsigned char)tag[i - 1]))
            continue; /* "xbegin" isn't "begin" */
        char quote = tag[i + name_len + 1];
        if (quote != '"' && quote != '\'')
            continue;
        size_t start = i + name_len + 2;
        size_t end = start;
        while (end < tag_len && tag[end] != quote)
            end++;
        size_t n = end - start < out_size - 1 ? end - start : out_size - 1;
        memcpy(out, tag + start, n);
        out[n] = '\0';
        return true;
    }
    return false;
}

/* Decodes XML entities in place; returns the new length. */
static size_t unescape(char *s, size_t len)
{
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] != '&') {
            s[o++] = s[i];
            continue;
        }
        const char *semi = memchr(s + i, ';', len - i < 12 ? len - i : 12);
        if (!semi) {
            s[o++] = s[i];
            continue;
        }
        size_t n = (size_t)(semi - (s + i));
        uint32_t cp = 0;
        if (n == 4 && strncmp(s + i, "&amp", 4) == 0) cp = '&';
        else if (n == 3 && strncmp(s + i, "&lt", 3) == 0) cp = '<';
        else if (n == 3 && strncmp(s + i, "&gt", 3) == 0) cp = '>';
        else if (n == 5 && strncmp(s + i, "&quot", 5) == 0) cp = '"';
        else if (n == 5 && strncmp(s + i, "&apos", 5) == 0) cp = '\'';
        else if (n > 2 && s[i + 1] == '#')
            cp = (uint32_t)strtoul(s + i + (s[i + 2] == 'x' ? 3 : 2), NULL, s[i + 2] == 'x' ? 16 : 10);
        if (cp == 0) {
            s[o++] = s[i];
            continue;
        }
        /* Write the code point as UTF-8. */
        if (cp < 0x80) {
            s[o++] = (char)cp;
        } else if (cp < 0x800) {
            s[o++] = (char)(0xC0 | (cp >> 6));
            s[o++] = (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            s[o++] = (char)(0xE0 | (cp >> 12));
            s[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            s[o++] = (char)(0x80 | (cp & 0x3F));
        } else {
            s[o++] = (char)(0xF0 | (cp >> 18));
            s[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
            s[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            s[o++] = (char)(0x80 | (cp & 0x3F));
        }
        i += n;
    }
    return o;
}

typedef struct {
    LyricWord *items;
    int        count, capacity;
    char      *text;
    size_t     len, cap;
} Pending; /* a line's words, kept apart until the line ends (main and background) */

static void pending_add(Pending *p, const char *text, size_t len, uint32_t begin, uint32_t end, bool space)
{
    if (p->count == p->capacity) {
        int cap = p->capacity ? p->capacity * 2 : 32;
        LyricWord *grown = realloc(p->items, (size_t)cap * sizeof *grown);
        if (!grown)
            return;
        p->items = grown;
        p->capacity = cap;
    }
    if (p->len + len + 1 > p->cap) {
        size_t cap = p->cap ? p->cap * 2 : 512;
        while (cap < p->len + len + 1)
            cap *= 2;
        char *grown = realloc(p->text, cap);
        if (!grown)
            return;
        p->text = grown;
        p->cap = cap;
    }
    memcpy(p->text + p->len, text, len);
    p->text[p->len + len] = '\0';
    LyricWord *w = &p->items[p->count++];
    w->text = (const char *)(uintptr_t)p->len;
    w->begin = begin;
    w->end = end;
    w->space_before = space;
    p->len += len + 1;
}

static void pending_flush(Lyrics *l, Pending *p)
{
    for (int i = 0; i < p->count; i++) {
        const char *text = p->text + (uintptr_t)p->items[i].text;
        add_word(l, text, strlen(text), p->items[i].begin, p->items[i].end, p->items[i].space_before);
    }
    p->count = 0;
    p->len = 0;
}

static void pending_free(Pending *p)
{
    free(p->items);
    free(p->text);
}

static void add_songwriter(Lyrics *l, const char *name)
{
    if (!name[0] || strstr(l->songwriters, name))
        return;
    size_t used = strlen(l->songwriters);
    snprintf(l->songwriters + used, sizeof l->songwriters - used, "%s%s", used ? ", " : "", name);
}

bool lyrics_parse_ttml(Lyrics *l, const char *text, size_t len)
{
    lyrics_init(l);
    if (len > LYRICS_MAX_BYTES)
        return false;
    char *buf = malloc(len + 1);
    if (!buf)
        return false;
    memcpy(buf, text, len);
    buf[len] = '\0';

    /* Element state: inside <p>, inside a timed <span> (and its times), inside background vocals... */
    bool in_p = false;
    uint32_t p_begin = 0, p_end = 0;
    char p_agent[32] = "";
    char first_agent[32] = "";
    int span_depth = 0;            /* open <span>s in the current <p> */
    int bg_depth = -1;             /* the span depth where background vocals started, or -1 */
    int skip_depth = -1;           /* translations and pronunciations: their text is left out */
    int timed_depth = -1;          /* the timed span whose text is being read */
    uint32_t span_begin = 0, span_end = 0;
    bool space_pending = false;    /* whitespace between words: the next word starts a new word */
    bool any_word_times = false;
    bool in_songwriter = false;
    bool p_has_timed = false;
    Pending main_words = { 0 }, bg_words = { 0 };
    char *untimed = NULL;          /* a <p> without timed spans: its plain text */
    size_t untimed_len = 0, untimed_cap = 0;

    size_t i = 0;
    while (i < len) {
        if (buf[i] == '<') {
            /* A tag (comments and declarations are skipped). */
            if (strncmp(buf + i, "<!--", 4) == 0) {
                char *close = strstr(buf + i + 4, "-->");
                i = close ? (size_t)(close - buf) + 3 : len;
                continue;
            }
            char *close = strchr(buf + i, '>');
            if (!close)
                break;
            const char *tag = buf + i + 1;
            size_t tag_len = (size_t)(close - tag);
            bool closing = tag[0] == '/';
            bool self_closing = tag_len > 0 && tag[tag_len - 1] == '/';
            const char *name = closing ? tag + 1 : tag;
            size_t name_len = strcspn(name, " \t\r\n/>");
            /* Ignore a namespace prefix ("tt:p" is a p). */
            const char *colon = memchr(name, ':', name_len);
            const char *local = colon ? colon + 1 : name;
            size_t local_len = colon ? name_len - (size_t)(colon + 1 - name) : name_len;
            char value[64];

            if (local_len == 1 && local[0] == 'p') {
                if (!closing) {
                    in_p = true;
                    p_has_timed = false;
                    span_depth = 0;
                    bg_depth = skip_depth = timed_depth = -1;
                    space_pending = false;
                    untimed_len = 0;
                    p_begin = attr(tag, tag_len, "begin", value, sizeof value) && lyrics_parse_time(value, &p_begin) ? p_begin : 0;
                    p_end = attr(tag, tag_len, "end", value, sizeof value) && lyrics_parse_time(value, &p_end) ? p_end : 0;
                    p_agent[0] = '\0';
                    attr(tag, tag_len, "ttm:agent", p_agent, sizeof p_agent);
                    if (p_agent[0] && !first_agent[0])
                        text_copy(first_agent, sizeof first_agent, p_agent);
                } else if (in_p) {
                    in_p = false;
                    if (!p_has_timed && untimed_len > 0 && main_words.count == 0)
                        pending_add(&main_words, untimed, untimed_len, p_begin, p_end, false);
                    if (main_words.count > 0 || bg_words.count > 0) {
                        uint32_t begin = p_begin, end = p_end;
                        if (!begin && main_words.count)
                            begin = main_words.items[0].begin;
                        LyricLine *line = add_line(l, begin, end);
                        if (line) {
                            line->right = p_agent[0] && first_agent[0] && strcmp(p_agent, first_agent) != 0;
                            if (!p_has_timed && main_words.count == 1) {
                                /* Line-timed: split its text into words sharing the line's times. */
                                const char *t = main_words.text;
                                add_words_of(l, t, strlen(t), begin, end ? end : begin, false);
                                main_words.count = 0;
                                main_words.len = 0;
                            } else {
                                pending_flush(l, &main_words);
                            }
                            line->count = l->word_count - line->first;
                            line->bg_first = l->word_count;
                            pending_flush(l, &bg_words);
                            line->bg_count = l->word_count - line->bg_first;
                        }
                    }
                    main_words.count = bg_words.count = 0;
                    main_words.len = bg_words.len = 0;
                }
            } else if (in_p && local_len == 4 && strncmp(local, "span", 4) == 0) {
                if (!closing && !self_closing) {
                    span_depth++;
                    char role[32] = "";
                    attr(tag, tag_len, "ttm:role", role, sizeof role);
                    if (strcmp(role, "x-bg") == 0 && bg_depth < 0)
                        bg_depth = span_depth;
                    else if (role[0] && strcmp(role, "x-bg") != 0 && skip_depth < 0)
                        skip_depth = span_depth;
                    uint32_t b, e;
                    if (attr(tag, tag_len, "begin", value, sizeof value) && lyrics_parse_time(value, &b)) {
                        span_begin = b;
                        span_end = attr(tag, tag_len, "end", value, sizeof value) && lyrics_parse_time(value, &e) ? e : b;
                        timed_depth = span_depth;
                    }
                } else if (closing) {
                    if (timed_depth == span_depth)
                        timed_depth = -1;
                    if (bg_depth == span_depth)
                        bg_depth = -1;
                    if (skip_depth == span_depth)
                        skip_depth = -1;
                    if (span_depth > 0)
                        span_depth--;
                }
            } else if (in_p && local_len == 2 && strncmp(local, "br", 2) == 0) {
                space_pending = true;
            } else if (local_len == 4 && strncmp(local, "meta", 4) == 0 && !closing) {
                char key[32] = "", val[128] = "";
                if (attr(tag, tag_len, "key", key, sizeof key) && strcmp(key, "songwriter") == 0 &&
                    attr(tag, tag_len, "value", val, sizeof val)) {
                    val[unescape(val, strlen(val))] = '\0';
                    add_songwriter(l, val);
                }
            } else if (local_len == 10 && strncmp(local, "songwriter", 10) == 0) {
                in_songwriter = !closing && !self_closing;
            }
            i = (size_t)(close - buf) + 1;
            continue;
        }

        /* Text up to the next tag. */
        size_t start = i;
        while (i < len && buf[i] != '<')
            i++;
        size_t n = unescape(buf + start, i - start);
        char *t = buf + start;
        if (in_songwriter) {
            char name[128];
            size_t a = 0, b = n;
            while (a < b && isspace((unsigned char)t[a]))
                a++;
            while (b > a && isspace((unsigned char)t[b - 1]))
                b--;
            size_t m = b - a < sizeof name - 1 ? b - a : sizeof name - 1;
            memcpy(name, t + a, m);
            name[m] = '\0';
            add_songwriter(l, name);
            continue;
        }
        if (!in_p || skip_depth >= 0 || n == 0)
            continue;
        if (timed_depth >= 0) {
            /* A timed word piece; spaces around it mark word boundaries. */
            size_t a = 0, b = n;
            bool lead = false;
            while (a < b && isspace((unsigned char)t[a])) {
                a++;
                lead = true;
            }
            while (b > a && isspace((unsigned char)t[b - 1]))
                b--;
            if (b > a) {
                Pending *target = bg_depth >= 0 ? &bg_words : &main_words;
                bool space = target->count > 0 && (space_pending || lead);
                pending_add(target, t + a, b - a, span_begin, span_end, space);
                p_has_timed = true;
                any_word_times = true;
                space_pending = b < n; /* trailing space */
            }
        } else {
            bool only_space = true;
            for (size_t k = 0; k < n; k++) {
                if (!isspace((unsigned char)t[k]))
                    only_space = false;
            }
            if (only_space) {
                space_pending = true;
            } else {
                /* Untimed text in the line: kept in case the line has no timed words at all. */
                if (untimed_len + n + 2 > untimed_cap) {
                    size_t cap = untimed_cap ? untimed_cap * 2 : 256;
                    while (cap < untimed_len + n + 2)
                        cap *= 2;
                    char *grown = realloc(untimed, cap);
                    if (grown) {
                        untimed = grown;
                        untimed_cap = cap;
                    }
                }
                if (untimed_len + n + 2 <= untimed_cap) {
                    memcpy(untimed + untimed_len, t, n);
                    untimed_len += n;
                    untimed[untimed_len] = '\0';
                }
            }
        }
    }

    pending_free(&main_words);
    pending_free(&bg_words);
    free(untimed);
    free(buf);
    return finish(l, any_word_times ? LYRICS_WORDS : LYRICS_LINES);
}

/* ---- LRC -------------------------------------------------------------------------------- */

/* Reads "[mm:ss.xx]" at p (returns the length, or 0). */
static size_t lrc_time_tag(const char *p, uint32_t *ms, char open, char close)
{
    if (*p != open || !isdigit((unsigned char)p[1]))
        return 0;
    const char *end = strchr(p, close);
    if (!end || end - p > 16)
        return 0;
    char tmp[20];
    size_t n = (size_t)(end - p - 1);
    memcpy(tmp, p + 1, n);
    tmp[n] = '\0';
    if (!strchr(tmp, ':') || !lyrics_parse_time(tmp, ms))
        return 0;
    return (size_t)(end - p) + 1;
}

typedef struct {
    uint32_t    time;
    const char *text;
    size_t      len;
} LrcEntry;

static int compare_lrc(const void *a, const void *b)
{
    const LrcEntry *x = a, *y = b;
    return (x->time > y->time) - (x->time < y->time);
}

bool lyrics_parse_lrc(Lyrics *l, const char *text, size_t len)
{
    lyrics_init(l);
    if (len > LYRICS_MAX_BYTES)
        return false;
    LrcEntry *entries = NULL;
    int count = 0, cap = 0;
    long offset = 0;

    const char *p = text, *end = text + len;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        const char *line_end = eol ? eol : end;
        if (line_end > p && line_end[-1] == '\r')
            line_end--;
        if (p + 3 <= line_end && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
            p += 3;
        /* Leading time tags; an [offset:] tag; other tags such as [ar:] are left out. */
        uint32_t times[16];
        int n_times = 0;
        const char *q = p;
        for (;;) {
            uint32_t t;
            size_t tag = lrc_time_tag(q, &t, '[', ']');
            if (tag) {
                if (n_times < 16)
                    times[n_times++] = t;
                q += tag;
                continue;
            }
            if (*q == '[' && q < line_end && strncasecmp(q, "[offset:", 8) == 0) {
                offset = strtol(q + 8, NULL, 10);
            }
            break;
        }
        for (int k = 0; k < n_times; k++) {
            if (count == cap) {
                cap = cap ? cap * 2 : 128;
                LrcEntry *grown = realloc(entries, (size_t)cap * sizeof *grown);
                if (!grown)
                    break;
                entries = grown;
            }
            entries[count++] = (LrcEntry){ times[k], q, (size_t)(line_end - q) };
        }
        p = eol ? eol + 1 : end;
    }
    if (count == 0) {
        free(entries);
        return false;
    }
    qsort(entries, (size_t)count, sizeof *entries, compare_lrc);

    bool any_word_times = false;
    for (int k = 0; k < count; k++) {
        /* A positive offset shows the lyrics sooner. */
        long begin_l = (long)entries[k].time - offset;
        uint32_t begin = begin_l > 0 ? (uint32_t)begin_l : 0;
        long next_l = k + 1 < count ? (long)entries[k + 1].time - offset : (long)begin + (long)DEFAULT_LINE_MS;
        uint32_t next = next_l > (long)begin ? (uint32_t)next_l : begin + DEFAULT_LINE_MS;
        const char *t = entries[k].text;
        size_t n = entries[k].len;
        /* An empty line is an instrumental break: no line, the one before simply ends. */
        size_t visible = 0;
        for (size_t c = 0; c < n; c++) {
            if (!isspace((unsigned char)t[c]))
                visible++;
        }
        if (visible == 0)
            continue;
        LyricLine *line = add_line(l, begin, next);
        if (!line)
            break;
        if (memchr(t, '<', n)) {
            /* Enhanced LRC: "<00:12.30>word <00:12.80>word" */
            size_t c = 0;
            uint32_t word_begin = begin;
            bool space = false;
            while (c < n) {
                uint32_t wt;
                size_t tag = lrc_time_tag(t + c, &wt, '<', '>');
                if (tag) {
                    long adjusted = (long)wt - offset;
                    word_begin = adjusted > 0 ? (uint32_t)adjusted : 0;
                    c += tag;
                    any_word_times = true;
                    continue;
                }
                if (isspace((unsigned char)t[c])) {
                    space = true;
                    c++;
                    continue;
                }
                size_t s = c;
                while (c < n && !isspace((unsigned char)t[c]) && !(t[c] == '<' && lrc_time_tag(t + c, &wt, '<', '>')))
                    c++;
                add_word(l, t + s, c - s, word_begin, word_begin, space && l->word_count > line->first);
                space = false;
            }
            /* Each word lasts until the next one starts. */
            for (int w = line->first; w < l->word_count; w++)
                l->words[w].end = w + 1 < l->word_count ? l->words[w + 1].begin : next;
        } else {
            add_words_of(l, t, n, begin, next, false);
        }
        line->count = l->word_count - line->first;
        line->bg_first = l->word_count;
    }
    free(entries);
    return finish(l, any_word_times ? LYRICS_WORDS : LYRICS_LINES);
}

/* ---- Plain text ------------------------------------------------------------------------ */

bool lyrics_parse_text(Lyrics *l, const char *text, size_t len)
{
    lyrics_init(l);
    if (len > LYRICS_MAX_BYTES)
        return false;
    const char *p = text, *end = text + len;
    if (len >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
        p += 3;
    while (p < end) {
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        const char *line_end = eol ? eol : end;
        if (line_end > p && line_end[-1] == '\r')
            line_end--;
        LyricLine *line = add_line(l, 0, 0); /* blank lines stay: they separate verses */
        if (!line)
            break;
        add_words_of(l, p, (size_t)(line_end - p), 0, 0, false);
        line->count = l->word_count - line->first;
        line->bg_first = l->word_count;
        p = eol ? eol + 1 : end;
    }
    /* Leave out blank lines at the very end. */
    while (l->line_count > 0 && l->lines[l->line_count - 1].count == 0)
        l->line_count--;
    return finish(l, LYRICS_STATIC);
}

/* ---- Finding the file ------------------------------------------------------------------ */

static char *read_file(const char *path, size_t *len)
{
    FILE *f = file_open_buffered(path, "rb", 32 * 1024);
    if (!f)
        return NULL;
    char *data = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        if (size > 0 && (size_t)size <= LYRICS_MAX_BYTES && fseek(f, 0, SEEK_SET) == 0) {
            data = malloc((size_t)size + 1);
            if (data && fread(data, 1, (size_t)size, f) == (size_t)size) {
                data[size] = '\0';
                *len = (size_t)size;
            } else {
                free(data);
                data = NULL;
            }
        }
    }
    fclose(f);
    return data;
}

bool lyrics_file_for(const char *song_path, char *found_path, size_t found_size)
{
    static const char *const exts[] = { ".ttml", ".lrc", ".txt" };
    char base[1024];
    text_copy(base, sizeof base, song_path);
    char *dot = strrchr(base, '.');
    char *slash = strrchr(base, '/');
    if (dot && (!slash || dot > slash))
        *dot = '\0';
    for (size_t e = 0; e < sizeof exts / sizeof exts[0]; e++) {
        char path[1100];
        snprintf(path, sizeof path, "%s%s", base, exts[e]);
        FILE *f = fopen(path, "rb");
        if (f) {
            fclose(f);
            if (found_path)
                text_copy(found_path, found_size, path);
            return true;
        }
    }
    return false;
}

bool lyrics_load_for(Lyrics *l, const char *song_path, char *found_path, size_t found_size)
{
    static const char *const exts[] = { ".ttml", ".lrc", ".txt" };
    lyrics_init(l);
    char base[1024];
    text_copy(base, sizeof base, song_path);
    char *dot = strrchr(base, '.');
    char *slash = strrchr(base, '/');
    if (dot && (!slash || dot > slash))
        *dot = '\0';
    for (size_t e = 0; e < sizeof exts / sizeof exts[0]; e++) {
        char path[1100];
        snprintf(path, sizeof path, "%s%s", base, exts[e]);
        size_t len = 0;
        char *data = read_file(path, &len);
        if (!data)
            continue;
        bool ok = e == 0 ? lyrics_parse_ttml(l, data, len) : (e == 1 ? lyrics_parse_lrc(l, data, len)
                                                                      : lyrics_parse_text(l, data, len));
        free(data);
        if (ok) {
            if (found_path)
                text_copy(found_path, found_size, path);
            return true;
        }
    }
    return false;
}

int lyrics_line_at(const Lyrics *l, uint32_t ms)
{
    if (l->kind == LYRICS_NONE || l->kind == LYRICS_STATIC || l->line_count == 0 || ms < l->lines[0].begin)
        return -1;
    int lo = 0, hi = l->line_count - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (l->lines[mid].begin <= ms)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}
