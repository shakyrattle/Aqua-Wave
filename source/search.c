#include "search.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---- Folding -------------------------------------------------------------------------------- */

/* U+00C0-U+00FF without accents ('\0': handled apart, '_': a space). */
static const char k_latin1[65] = "aaaaaa\0ceeeeiiii" "dnooooo_ouuuuy\0\0" "aaaaaa\0ceeeeiiii" "dnooooo_ouuuuy\0y";
/* U+0100-U+017F ('?': two letters, handled apart). */
static const char k_latin_a[129] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii??jjkkkllllllllllnnnnnnnnnoooooo??rr"
                                   "rrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

/* The next character of `s` (UTF-8), moving `*i` past it. Bad bytes come back as themselves. */
static uint32_t next_char(const unsigned char *s, size_t *i)
{
    unsigned c = s[*i];
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t cp = extra == 3 ? (c & 0x07u) : extra == 2 ? (c & 0x0Fu) : extra == 1 ? (c & 0x1Fu) : c;
    size_t at = *i + 1;
    for (int k = 0; k < extra; k++, at++) {
        if ((s[at] & 0xC0u) != 0x80u) {
            *i += 1;
            return c; /* not valid UTF-8: the byte alone */
        }
        cp = cp << 6 | (s[at] & 0x3Fu);
    }
    *i = at;
    return cp;
}

typedef struct {
    char  *out;
    size_t size, len;
    bool   space;   /* the last thing written was a space (or nothing yet) */
} Folder;

static void put_text(Folder *f, const char *t)
{
    size_t n = strlen(t);
    if (f->len + n >= f->size)
        return;
    memcpy(f->out + f->len, t, n);
    f->len += n;
    f->space = false;
}

static void put_space(Folder *f)
{
    if (!f->space && f->len + 1 < f->size) {
        f->out[f->len++] = ' ';
        f->space = true;
    }
}

static void put_char(Folder *f, uint32_t cp)
{
    char buf[5];
    size_t n;
    if (cp < 0x80) {
        buf[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | cp >> 6);
        buf[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | cp >> 12);
        buf[1] = (char)(0x80 | (cp >> 6 & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        buf[0] = (char)(0xF0 | cp >> 18);
        buf[1] = (char)(0x80 | (cp >> 12 & 0x3F));
        buf[2] = (char)(0x80 | (cp >> 6 & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    buf[n] = '\0';
    put_text(f, buf);
}

void search_fold(char *out, size_t size, const char *text)
{
    if (size == 0)
        return;
    Folder f = { out, size, 0, true };
    const unsigned char *s = (const unsigned char *)(text ? text : "");
    size_t i = 0;
    while (s[i]) {
        uint32_t cp = next_char(s, &i);
        if (cp < 0x80) {
            if (cp >= 'A' && cp <= 'Z')
                put_char(&f, cp + 32);
            else if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9'))
                put_char(&f, cp);
            else if (cp != '\'' && cp != '`')
                put_space(&f); /* punctuation separates words; apostrophes join them */
        } else if (cp >= 0xC0 && cp <= 0xFF) {
            char c = k_latin1[cp - 0xC0];
            if (cp == 0xC6 || cp == 0xE6)
                put_text(&f, "ae");
            else if (cp == 0xDF)
                put_text(&f, "ss");
            else if (cp == 0xDE || cp == 0xFE)
                put_text(&f, "th");
            else if (c == '_' || c == '\0')
                put_space(&f);
            else
                put_char(&f, (uint32_t)(unsigned char)c);
        } else if (cp >= 0x100 && cp <= 0x17F) {
            char c = k_latin_a[cp - 0x100];
            if (cp == 0x132 || cp == 0x133)
                put_text(&f, "ij");
            else if (cp == 0x152 || cp == 0x153)
                put_text(&f, "oe");
            else
                put_char(&f, (uint32_t)(unsigned char)c);
        } else if (cp == 0x2018 || cp == 0x2019 || cp == 0x02BC) {
            /* typographic apostrophes: left out, like ' */
        } else if (cp < 0xC0 || (cp >= 0x2000 && cp <= 0x206F) || (cp >= 0x3000 && cp <= 0x3003) ||
                   cp == 0xFF01 || cp == 0xFF0C || cp == 0xFF1F) {
            put_space(&f); /* symbols and punctuation, Latin-1's and others */
        } else if (cp >= 0x391 && cp <= 0x3A9) {
            put_char(&f, cp + 0x20); /* Greek capitals */
        } else if (cp >= 0x410 && cp <= 0x42F) {
            put_char(&f, cp + 0x20); /* Cyrillic capitals */
        } else if (cp >= 0x400 && cp <= 0x40F) {
            put_char(&f, cp + 0x50);
        } else {
            put_char(&f, cp); /* other scripts as they are */
        }
    }
    if (f.len > 0 && f.out[f.len - 1] == ' ')
        f.len--;
    out[f.len] = '\0';
}

/* ---- Matching ------------------------------------------------------------------------------- */

int search_score(const char *name, const char *query)
{
    if (!query[0])
        return -1;
    if (strcmp(name, query) == 0)
        return 0;
    int total = 1;
    const char *w = query;
    bool first = true;
    while (*w) {
        size_t n = strcspn(w, " ");
        /* The best place for this word: the start of the name, the start of a word, or inside one. */
        int best = -1;
        for (const char *at = name; *at; at++) {
            if (strncmp(at, w, n) != 0)
                continue;
            int here = at == name ? 0 : at[-1] == ' ' ? 1 : 3;
            if (here == 0 && !first)
                here = 1;
            if (best < 0 || here < best)
                best = here;
            if (best == 0)
                break;
        }
        if (best < 0)
            return -1;
        total += best;
        first = false;
        w += n;
        while (*w == ' ')
            w++;
    }
    return total;
}

/* ---- Running a search ----------------------------------------------------------------------- */

typedef struct {
    int score;
    int order;   /* the library's A-Z order */
    int index;
} Candidate;

static int compare_candidates(const void *a, const void *b)
{
    const Candidate *x = a, *y = b;
    if (x->score != y->score)
        return x->score < y->score ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}

#define NAME_FOLD 512
#define WIDE_FOLD 1024
#define WIDER     100   /* a match only with the artist or album, after those on the name itself */

/* How well a name (or, failing that, the name with `more` and `more2`) matches. */
static int score_with(const char *query, const char *name, const char *more, const char *more2)
{
    char folded[NAME_FOLD];
    search_fold(folded, sizeof folded, name);
    int score = search_score(folded, query);
    if (score >= 0 || (!more && !more2))
        return score;
    char wide[WIDE_FOLD];
    char joined[WIDE_FOLD];
    size_t n = 0;
    const char *parts[3] = { name, more, more2 };
    for (int p = 0; p < 3; p++) {
        if (!parts[p] || !parts[p][0])
            continue;
        size_t len = strlen(parts[p]);
        if (n + len + 2 > sizeof joined)
            break;
        if (n)
            joined[n++] = ' ';
        memcpy(joined + n, parts[p], len);
        n += len;
    }
    joined[n] = '\0';
    search_fold(wide, sizeof wide, joined);
    score = search_score(wide, query);
    return score < 0 ? -1 : score + WIDER;
}

/* Keeps the best `max` of `list` (sorted), adding them to the results. */
static int take_best(SearchResults *r, Candidate *list, int n, int max, SearchKind kind)
{
    qsort(list, (size_t)n, sizeof *list, compare_candidates);
    if (n > max) {
        r->more = true;
        n = max;
    }
    for (int i = 0; i < n; i++) {
        r->hits[r->count].kind = kind;
        r->hits[r->count].index = list[i].index;
        r->count++;
    }
    return n;
}

void search_free(SearchResults *r)
{
    free(r->hits);
    memset(r, 0, sizeof *r);
}

bool search_run(SearchResults *r, const Library *lib, const char *query)
{
    search_free(r);
    char folded[SEARCH_QUERY_MAX * 3];
    search_fold(folded, sizeof folded, query);
    if (!folded[0] || lib->count == 0)
        return true;

    int most = lib->count > lib->artist_count ? lib->count : lib->artist_count;
    if (lib->album_count > most)
        most = lib->album_count;
    Candidate *list = malloc((size_t)most * sizeof *list);
    r->hits = malloc((size_t)(SEARCH_MAX_ARTISTS + SEARCH_MAX_ALBUMS + SEARCH_MAX_SONGS) * sizeof *r->hits);
    if (!list || !r->hits) {
        free(list);
        search_free(r);
        return false;
    }

    int n = 0;
    for (int i = 0; i < lib->artist_count; i++) {
        int score = score_with(folded, lib->artists[i].name, NULL, NULL);
        if (score >= 0)
            list[n++] = (Candidate){ score, i, i };
    }
    r->artists = take_best(r, list, n, SEARCH_MAX_ARTISTS, SEARCH_ARTIST);

    n = 0;
    for (int i = 0; i < lib->album_count; i++) {
        int score = score_with(folded, lib->albums[i].name, lib->albums[i].detail, NULL);
        if (score >= 0)
            list[n++] = (Candidate){ score, i, i };
    }
    r->albums = take_best(r, list, n, SEARCH_MAX_ALBUMS, SEARCH_ALBUM);

    n = 0;
    for (int i = 0; lib->songs && i < lib->count; i++) {
        const LibraryTrack *t = &lib->tracks[lib->songs[i]];
        int score = score_with(folded, t->title, t->artist, t->album);
        if (score >= 0)
            list[n++] = (Candidate){ score, i, lib->songs[i] };
    }
    r->songs = take_best(r, list, n, SEARCH_MAX_SONGS, SEARCH_SONG);
    free(list);
    return true;
}
