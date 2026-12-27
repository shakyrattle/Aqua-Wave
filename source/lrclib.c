#include "lrclib.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "textutil.h"

/* ---- Addresses ----------------------------------------------------------------------- */

static bool append(char *out, size_t size, size_t *used, const char *text)
{
    size_t n = strlen(text);
    if (*used + n + 1 > size)
        return false;
    memcpy(out + *used, text, n + 1);
    *used += n;
    return true;
}

static bool append_encoded(char *out, size_t size, size_t *used, const char *text)
{
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        char piece[4];
        if (isalnum(*p) || strchr("-._~", *p)) {
            piece[0] = (char)*p;
            piece[1] = '\0';
        } else {
            snprintf(piece, sizeof piece, "%%%02X", *p);
        }
        if (!append(out, size, used, piece))
            return false;
    }
    return true;
}

bool lrclib_url_get(char *out, size_t size, const char *artist, const char *track, const char *album, int duration_s)
{
    size_t used = 0;
    char seconds[16];
    snprintf(seconds, sizeof seconds, "%d", duration_s);
    bool ok = append(out, size, &used, "https://lrclib.net/api/get?artist_name=") &&
              append_encoded(out, size, &used, artist) && append(out, size, &used, "&track_name=") &&
              append_encoded(out, size, &used, track);
    if (ok && album && album[0])
        ok = append(out, size, &used, "&album_name=") && append_encoded(out, size, &used, album);
    if (ok && duration_s > 0)
        ok = append(out, size, &used, "&duration=") && append(out, size, &used, seconds);
    return ok;
}

bool lrclib_url_search(char *out, size_t size, const char *artist, const char *track)
{
    size_t used = 0;
    bool ok = append(out, size, &used, "https://lrclib.net/api/search?track_name=") &&
              append_encoded(out, size, &used, track);
    if (ok && artist && artist[0])
        ok = append(out, size, &used, "&artist_name=") && append_encoded(out, size, &used, artist);
    return ok;
}

/* ---- A small JSON reader (only what LRCLIB answers) ----------------------------------- */

typedef struct {
    const char *p;
    const char *end;
} Json;

static void skip_ws(Json *j)
{
    while (j->p < j->end && isspace((unsigned char)*j->p))
        j->p++;
}

static void put_utf8(char **o, uint32_t cp)
{
    char *q = *o;
    if (cp < 0x80) {
        *q++ = (char)cp;
    } else if (cp < 0x800) {
        *q++ = (char)(0xC0 | (cp >> 6));
        *q++ = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        *q++ = (char)(0xE0 | (cp >> 12));
        *q++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *q++ = (char)(0x80 | (cp & 0x3F));
    } else {
        *q++ = (char)(0xF0 | (cp >> 18));
        *q++ = (char)(0x80 | ((cp >> 12) & 0x3F));
        *q++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *q++ = (char)(0x80 | (cp & 0x3F));
    }
    *o = q;
}

static uint32_t hex4(const char *p)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v = v * 16 + (uint32_t)(isdigit((unsigned char)c) ? c - '0' : (tolower((unsigned char)c) - 'a' + 10));
    }
    return v;
}

/* Reads a string; *out gets a malloc'd copy (or nothing when out is NULL). */
static bool json_string(Json *j, char **out)
{
    skip_ws(j);
    if (j->p >= j->end || *j->p != '"')
        return false;
    const char *start = ++j->p;
    while (j->p < j->end && *j->p != '"')
        j->p += *j->p == '\\' ? 2 : 1;
    if (j->p >= j->end)
        return false;
    const char *stop = j->p++;
    if (!out)
        return true;
    char *buf = malloc((size_t)(stop - start) + 1);
    if (!buf)
        return false;
    char *o = buf;
    for (const char *p = start; p < stop; p++) {
        if (*p != '\\') {
            *o++ = *p;
            continue;
        }
        p++;
        switch (*p) {
        case 'n': *o++ = '\n'; break;
        case 't': *o++ = '\t'; break;
        case 'r': *o++ = '\r'; break;
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'u':
            if (stop - p >= 5) {
                uint32_t cp = hex4(p + 1);
                p += 4;
                if (cp >= 0xD800 && cp < 0xDC00 && stop - p >= 7 && p[1] == '\\' && p[2] == 'u') {
                    uint32_t lo = hex4(p + 3);
                    if (lo >= 0xDC00 && lo < 0xE000) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        p += 6;
                    }
                }
                put_utf8(&o, cp);
            }
            break;
        default: *o++ = *p; break; /* \" \\ \/ */
        }
    }
    *o = '\0';
    *out = buf;
    return true;
}

static bool json_skip(Json *j, int depth)
{
    skip_ws(j);
    if (j->p >= j->end || depth > 32)
        return false;
    char c = *j->p;
    if (c == '"')
        return json_string(j, NULL);
    if (c == '{' || c == '[') {
        char close = c == '{' ? '}' : ']';
        j->p++;
        skip_ws(j);
        if (j->p < j->end && *j->p == close) {
            j->p++;
            return true;
        }
        for (;;) {
            if (c == '{') {
                if (!json_string(j, NULL))
                    return false;
                skip_ws(j);
                if (j->p >= j->end || *j->p != ':')
                    return false;
                j->p++;
            }
            if (!json_skip(j, depth + 1))
                return false;
            skip_ws(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            if (j->p < j->end && *j->p == close) {
                j->p++;
                return true;
            }
            return false;
        }
    }
    /* number, true, false, null */
    while (j->p < j->end && !strchr(",}] \t\r\n", *j->p))
        j->p++;
    return true;
}

static bool json_record(Json *j, LrclibRecord *r)
{
    memset(r, 0, sizeof *r);
    skip_ws(j);
    if (j->p >= j->end || *j->p != '{')
        return false;
    j->p++;
    skip_ws(j);
    if (j->p < j->end && *j->p == '}') {
        j->p++;
        return true;
    }
    for (;;) {
        char *key = NULL;
        if (!json_string(j, &key))
            return false;
        skip_ws(j);
        if (j->p >= j->end || *j->p != ':') {
            free(key);
            return false;
        }
        j->p++;
        skip_ws(j);
        bool is_null = j->end - j->p >= 4 && strncmp(j->p, "null", 4) == 0;
        bool ok = true;
        char **text = NULL;
        char *value = NULL;
        if (strcmp(key, "syncedLyrics") == 0)
            text = &r->synced;
        else if (strcmp(key, "plainLyrics") == 0)
            text = &r->plain;
        else if (strcmp(key, "lyricsfile") == 0)
            text = &r->lyricsfile;
        if (text && !is_null) {
            ok = json_string(j, text);
        } else if ((strcmp(key, "trackName") == 0 || strcmp(key, "artistName") == 0) && !is_null) {
            ok = json_string(j, &value);
            if (ok)
                text_copy(key[0] == 't' ? r->track : r->artist, sizeof r->track, value);
            free(value);
        } else if (strcmp(key, "id") == 0 || strcmp(key, "duration") == 0) {
            char *end;
            double number = strtod(j->p, &end);
            if (key[0] == 'i')
                r->id = (long)number;
            else
                r->duration = number;
            ok = json_skip(j, 0);
        } else if (strcmp(key, "instrumental") == 0) {
            r->instrumental = j->end - j->p >= 4 && strncmp(j->p, "true", 4) == 0;
            ok = json_skip(j, 0);
        } else {
            ok = json_skip(j, 0);
        }
        free(key);
        if (!ok)
            return false;
        skip_ws(j);
        if (j->p < j->end && *j->p == ',') {
            j->p++;
            continue;
        }
        if (j->p < j->end && *j->p == '}') {
            j->p++;
            return true;
        }
        return false;
    }
}

void lrclib_free(LrclibRecord *records, int count)
{
    for (int i = 0; i < count; i++) {
        free(records[i].synced);
        free(records[i].plain);
        free(records[i].lyricsfile);
    }
    free(records);
}

int lrclib_parse(const char *json, size_t len, LrclibRecord **out)
{
    *out = NULL;
    Json j = { json, json + len };
    skip_ws(&j);
    if (j.p >= j.end)
        return 0;
    if (*j.p == '{') {
        LrclibRecord *r = malloc(sizeof *r);
        if (!r)
            return 0;
        if (!json_record(&j, r)) {
            lrclib_free(r, 1);
            return 0;
        }
        *out = r;
        return 1;
    }
    if (*j.p != '[')
        return 0;
    j.p++;
    LrclibRecord *list = NULL;
    int count = 0;
    for (;;) {
        skip_ws(&j);
        if (j.p >= j.end || *j.p == ']')
            break;
        LrclibRecord *grown = realloc(list, (size_t)(count + 1) * sizeof *grown);
        if (!grown)
            break;
        list = grown;
        if (!json_record(&j, &list[count])) {
            free(list[count].synced);
            free(list[count].plain);
            free(list[count].lyricsfile);
            break;
        }
        count++;
        skip_ws(&j);
        if (j.p < j.end && *j.p == ',')
            j.p++;
    }
    *out = list;
    return count;
}

/* ---- Choosing ------------------------------------------------------------------------ */

static bool has_text(const char *s)
{
    if (!s)
        return false;
    for (; *s; s++) {
        if (!isspace((unsigned char)*s))
            return true;
    }
    return false;
}

LyricsFound lrclib_quality(const LrclibRecord *r)
{
    if (r->lyricsfile && strstr(r->lyricsfile, "words:"))
        return LYRICS_FOUND_WORDS;
    if (has_text(r->synced))
        return LYRICS_FOUND_LINES;
    if (has_text(r->plain))
        return LYRICS_FOUND_PLAIN;
    return LYRICS_FOUND_NONE;
}

int lrclib_pick(const LrclibRecord *records, int count, double duration_s)
{
    int best = -1;
    double best_score = -1e9;
    for (int i = 0; i < count; i++) {
        const LrclibRecord *r = &records[i];
        LyricsFound quality = lrclib_quality(r);
        if (quality == LYRICS_FOUND_NONE)
            continue;
        double diff = duration_s > 0 && r->duration > 0 ? fabs(r->duration - duration_s) : 0.0;
        if (diff > 4.0)
            continue;
        double score = (double)quality * 100.0 - diff;
        if (score > best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

/* ---- Word-timed YAML to TTML -------------------------------------------------------------- */

typedef struct {
    char    *text;
    long     start, end;   /* ms, -1 when missing */
} YamlWord;

typedef struct {
    char     *text;
    long      start, end;
    YamlWord *words;
    int       word_count;
} YamlLine;

/* A YAML scalar: 'single quoted' ('' is '), "double quoted" (with \ escapes) or plain. */
static char *yaml_scalar(const char *s, size_t len)
{
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == ' '))
        len--;
    while (len > 0 && *s == ' ') {
        s++;
        len--;
    }
    char *out = malloc(len + 1);
    if (!out)
        return NULL;
    size_t o = 0;
    if (len >= 2 && s[0] == '\'' && s[len - 1] == '\'') {
        for (size_t i = 1; i + 1 < len; i++) {
            out[o++] = s[i];
            if (s[i] == '\'' && s[i + 1] == '\'')
                i++;
        }
    } else if (len >= 2 && s[0] == '"' && s[len - 1] == '"') {
        for (size_t i = 1; i + 1 < len; i++) {
            if (s[i] == '\\' && i + 2 < len) {
                i++;
                out[o++] = s[i] == 'n' ? '\n' : (s[i] == 't' ? '\t' : s[i]);
            } else {
                out[o++] = s[i];
            }
        }
    } else {
        memcpy(out, s, len);
        o = len;
    }
    out[o] = '\0';
    return out;
}

static void free_yaml(YamlLine *lines, int count)
{
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < lines[i].word_count; k++)
            free(lines[i].words[k].text);
        free(lines[i].words);
        free(lines[i].text);
    }
    free(lines);
}

static void xml_text(char **buf, size_t *len, size_t *cap, const char *s)
{
    for (; *s; s++) {
        const char *piece = NULL;
        char one[2] = { *s, 0 };
        switch (*s) {
        case '&': piece = "&amp;"; break;
        case '<': piece = "&lt;"; break;
        case '>': piece = "&gt;"; break;
        case '"': piece = "&quot;"; break;
        default:  piece = one; break;
        }
        size_t n = strlen(piece);
        if (*len + n + 1 > *cap) {
            size_t grown_cap = *cap ? *cap * 2 : 8192;
            while (grown_cap < *len + n + 1)
                grown_cap *= 2;
            char *grown = realloc(*buf, grown_cap);
            if (!grown)
                return;
            *buf = grown;
            *cap = grown_cap;
        }
        memcpy(*buf + *len, piece, n + 1);
        *len += n;
    }
}

static void xml_raw(char **buf, size_t *len, size_t *cap, const char *s)
{
    size_t n = strlen(s);
    if (*len + n + 1 > *cap) {
        size_t grown_cap = *cap ? *cap * 2 : 8192;
        while (grown_cap < *len + n + 1)
            grown_cap *= 2;
        char *grown = realloc(*buf, grown_cap);
        if (!grown)
            return;
        *buf = grown;
        *cap = grown_cap;
    }
    memcpy(*buf + *len, s, n + 1);
    *len += n;
}

static void ttml_time(char *out, size_t size, long ms)
{
    if (ms < 0)
        ms = 0;
    snprintf(out, size, "%ld:%02ld.%03ld", ms / 60000, (ms / 1000) % 60, ms % 1000);
}

char *lrclib_lyricsfile_to_ttml(const char *yaml, size_t *out_len)
{
    YamlLine *lines = NULL;
    int count = 0;
    int line_indent = -1;  /* where "- text:" of a line starts */
    bool in_lines = false;
    YamlWord *current_word = NULL;

    const char *p = yaml;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t n = eol ? (size_t)(eol - p) : strlen(p);
        int indent = 0;
        while ((size_t)indent < n && p[indent] == ' ')
            indent++;
        const char *s = p + indent;
        size_t rest = n - (size_t)indent;
        bool item = rest >= 2 && s[0] == '-' && s[1] == ' ';
        const char *key = item ? s + 2 : s;
        size_t key_len = item ? rest - 2 : rest;
        const char *colon = memchr(key, ':', key_len);

        if (indent == 0 && !item) {
            in_lines = rest >= 6 && strncmp(s, "lines:", 6) == 0;
            current_word = NULL;
        } else if (in_lines && colon) {
            size_t klen = (size_t)(colon - key);
            const char *value = colon + 1;
            size_t vlen = key_len - klen - 1;
            bool line_item = item && (line_indent < 0 || indent == line_indent);
            bool word_item = item && line_indent >= 0 && indent > line_indent;
            if (line_item) {
                line_indent = indent;
                YamlLine *grown = realloc(lines, (size_t)(count + 1) * sizeof *grown);
                if (!grown)
                    break;
                lines = grown;
                memset(&lines[count], 0, sizeof lines[count]);
                lines[count].start = lines[count].end = -1;
                count++;
                current_word = NULL;
            } else if (word_item && count > 0) {
                YamlLine *line = &lines[count - 1];
                YamlWord *grown = realloc(line->words, (size_t)(line->word_count + 1) * sizeof *grown);
                if (!grown)
                    break;
                line->words = grown;
                current_word = &line->words[line->word_count++];
                memset(current_word, 0, sizeof *current_word);
                current_word->start = current_word->end = -1;
            } else if (!item && indent <= line_indent + 2) {
                current_word = NULL; /* a key of the line itself ("start_ms", "words") */
            }
            if (count > 0) {
                YamlLine *line = &lines[count - 1];
                YamlWord *word = current_word;
                if (klen == 4 && strncmp(key, "text", 4) == 0) {
                    char *text = yaml_scalar(value, vlen);
                    if (word) {
                        free(word->text);
                        word->text = text;
                    } else {
                        free(line->text);
                        line->text = text;
                    }
                } else if ((klen == 8 && strncmp(key, "start_ms", 8) == 0) || (klen == 6 && strncmp(key, "end_ms", 6) == 0)) {
                    long v = strtol(value, NULL, 10);
                    bool start = key[0] == 's';
                    if (word)
                        *(start ? &word->start : &word->end) = v;
                    else
                        *(start ? &line->start : &line->end) = v;
                }
            }
        }
        p = eol ? eol + 1 : p + n;
    }

    bool any_words = false;
    for (int i = 0; i < count; i++)
        any_words |= lines[i].word_count > 0;
    if (!any_words) {
        free_yaml(lines, count);
        return NULL;
    }

    char *buf = NULL;
    size_t len = 0, cap = 0;
    xml_raw(&buf, &len, &cap, "<tt xmlns=\"http://www.w3.org/ns/ttml\" xmlns:ttm=\"http://www.w3.org/ns/ttml#metadata\" "
                              "xmlns:itunes=\"http://music.apple.com/lyric-ttml-internal\" itunes:timing=\"Word\">\n"
                              "<head><metadata><ttm:agent xml:id=\"v1\" type=\"person\"/></metadata></head>\n<body><div>\n");
    for (int i = 0; i < count; i++) {
        YamlLine *line = &lines[i];
        if (line->start < 0)
            continue;
        long line_end = line->end >= 0 ? line->end
                       : (i + 1 < count && lines[i + 1].start >= 0 ? lines[i + 1].start : line->start + 4000);
        char b[24], e[24], tag[128];
        ttml_time(b, sizeof b, line->start);
        ttml_time(e, sizeof e, line_end);
        snprintf(tag, sizeof tag, "<p begin=\"%s\" end=\"%s\" ttm:agent=\"v1\">", b, e);
        xml_raw(&buf, &len, &cap, tag);
        if (line->word_count == 0) {
            xml_text(&buf, &len, &cap, line->text ? line->text : "");
        }
        for (int k = 0; k < line->word_count; k++) {
            YamlWord *w = &line->words[k];
            const char *text = w->text ? w->text : "";
            long start = w->start >= 0 ? w->start : line->start;
            long end = w->end >= 0 ? w->end : (k + 1 < line->word_count && line->words[k + 1].start >= 0 ? line->words[k + 1].start : line_end);
            /* A word's trailing space goes between the spans, so words stay apart. */
            size_t tl = strlen(text);
            bool space_after = tl > 0 && text[tl - 1] == ' ';
            while (tl > 0 && text[tl - 1] == ' ')
                tl--;
            char word[512];
            snprintf(word, sizeof word, "%.*s", (int)tl, text);
            ttml_time(b, sizeof b, start);
            ttml_time(e, sizeof e, end);
            snprintf(tag, sizeof tag, "<span begin=\"%s\" end=\"%s\">", b, e);
            xml_raw(&buf, &len, &cap, tag);
            xml_text(&buf, &len, &cap, word);
            xml_raw(&buf, &len, &cap, space_after && k + 1 < line->word_count ? "</span> " : "</span>");
        }
        xml_raw(&buf, &len, &cap, "</p>\n");
    }
    xml_raw(&buf, &len, &cap, "</div></body></tt>\n");
    free_yaml(lines, count);
    if (out_len)
        *out_len = len;
    return buf;
}

/* ---- The index of saved files ----------------------------------------------------------- */

/* Reads the index ("song path<TAB>lyrics path" per line); returns the text (malloc'd) or NULL. */
static char *read_index(const char *file)
{
    FILE *f = file_open_buffered(file, "rb", 32 * 1024);
    if (!f)
        return NULL;
    char *text = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        if (size >= 0 && size < (8 << 20) && fseek(f, 0, SEEK_SET) == 0) {
            text = malloc((size_t)size + 1);
            if (text) {
                size_t n = fread(text, 1, (size_t)size, f);
                text[n] = '\0';
            }
        }
    }
    fclose(f);
    return text;
}

/* Rewrites the index without `song_path`'s entry, adding `lyrics_path` for it when given. */
static bool update_index(const char *file, const char *song_path, const char *lyrics_path)
{
    char *text = read_index(file);
    char temp[1100];
    snprintf(temp, sizeof temp, "%s.tmp", file);
    path_make_parent_folders(file);
    FILE *f = file_open_buffered(temp, "wb", 16 * 1024);
    if (!f) {
        free(text);
        return false;
    }
    size_t song_len = strlen(song_path);
    for (char *line = text; line && *line;) {
        char *eol = strchr(line, '\n');
        size_t n = eol ? (size_t)(eol - line) : strlen(line);
        bool same = n > song_len && strncmp(line, song_path, song_len) == 0 && line[song_len] == '\t';
        if (!same && n > 0) {
            fwrite(line, 1, n, f);
            fputc('\n', f);
        }
        line = eol ? eol + 1 : line + n;
    }
    if (lyrics_path)
        fprintf(f, "%s\t%s\n", song_path, lyrics_path);
    bool ok = fclose(f) == 0;
    free(text);
    if (ok) {
        remove(file);
        ok = rename(temp, file) == 0;
    }
    return ok;
}

bool lrclib_downloaded(const char *index_file, const char *song_path, char *lyrics_path, size_t size)
{
    char own[1100];
    if (!lyrics_path) { /* only asking whether there is one */
        lyrics_path = own;
        size = sizeof own;
    }
    char *text = read_index(index_file);
    bool found = false;
    size_t song_len = strlen(song_path);
    for (char *line = text; line && *line && !found;) {
        char *eol = strchr(line, '\n');
        size_t n = eol ? (size_t)(eol - line) : strlen(line);
        if (n > song_len && strncmp(line, song_path, song_len) == 0 && line[song_len] == '\t') {
            size_t m = n - song_len - 1;
            if (m > 0 && line[song_len + m] == '\r')
                m--;
            if (m < size) {
                memcpy(lyrics_path, line + song_len + 1, m);
                lyrics_path[m] = '\0';
                /* Only while the file is still there. */
                FILE *f = fopen(lyrics_path, "rb");
                found = f != NULL;
                if (f)
                    fclose(f);
            }
        }
        line = eol ? eol + 1 : line + n;
    }
    free(text);
    return found;
}

bool lrclib_delete(const char *index_file, const char *song_path)
{
    char path[1100];
    if (!lrclib_downloaded(index_file, song_path, path, sizeof path))
        return false;
    if (remove(path) != 0)
        return false;
    return update_index(index_file, song_path, NULL);
}

/* ---- Downloading -------------------------------------------------------------------------- */

static LrclibRecord *fetch_records(LrclibFetch fetch, void *context, const char *url, int *count, bool *network_ok)
{
    char *body = NULL;
    size_t len = 0;
    long status = 0;
    *count = 0;
    if (!fetch(url, &body, &len, &status, context)) {
        *network_ok = false;
        free(body);
        return NULL;
    }
    LrclibRecord *records = NULL;
    if (status == 200 && body)
        *count = lrclib_parse(body, len, &records);
    free(body);
    return records;
}

static bool write_file(const char *path, const char *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, len, f) == len;
    return fclose(f) == 0 && ok;
}

LrclibResult lrclib_download(const LrclibSong *song, LrclibFetch fetch, void *context, const char *index_file,
                             LyricsFound *found, char *saved_path, size_t saved_size)
{
    *found = LYRICS_FOUND_NONE;
    double duration = song->duration_ms / 1000.0;
    char url[2048];
    bool network_ok = true;
    bool instrumental = false;
    LrclibRecord *records = NULL;
    int count = 0, pick = -1;

    /* The exact lookup first (it needs the song's length), then a search. */
    if (song->duration_ms > 0 &&
        lrclib_url_get(url, sizeof url, song->artist, song->title, song->album, (int)(duration + 0.5))) {
        records = fetch_records(fetch, context, url, &count, &network_ok);
        pick = lrclib_pick(records, count, duration);
        for (int i = 0; i < count; i++)
            instrumental |= records[i].instrumental;
    }
    if (pick < 0 && network_ok && lrclib_url_search(url, sizeof url, song->artist, song->title)) {
        lrclib_free(records, count);
        records = fetch_records(fetch, context, url, &count, &network_ok);
        pick = lrclib_pick(records, count, duration);
        for (int i = 0; i < count && pick < 0; i++) {
            double diff = duration > 0 && records[i].duration > 0 ? fabs(records[i].duration - duration) : 0.0;
            instrumental |= records[i].instrumental && diff <= 4.0;
        }
    }
    if (pick < 0) {
        lrclib_free(records, count);
        return !network_ok ? LRCLIB_NETWORK : (instrumental ? LRCLIB_INSTRUMENTAL : LRCLIB_NOT_FOUND);
    }

    /* The best form: word by word (TTML), line by line (LRC), plain (TXT). */
    const LrclibRecord *r = &records[pick];
    LyricsFound quality = lrclib_quality(r);
    char *data = NULL;
    size_t len = 0;
    const char *ext = ".txt";
    if (quality == LYRICS_FOUND_WORDS) {
        data = lrclib_lyricsfile_to_ttml(r->lyricsfile, &len);
        ext = ".ttml";
        if (!data)
            quality = has_text(r->synced) ? LYRICS_FOUND_LINES : LYRICS_FOUND_PLAIN;
    }
    if (!data && quality == LYRICS_FOUND_LINES) {
        data = text_dup(r->synced);
        len = data ? strlen(data) : 0;
        ext = ".lrc";
    }
    if (!data && quality == LYRICS_FOUND_PLAIN) {
        data = text_dup(r->plain);
        len = data ? strlen(data) : 0;
        ext = ".txt";
    }
    lrclib_free(records, count);
    if (!data)
        return LRCLIB_NOT_FOUND;

    char path[1100];
    text_copy(path, sizeof path, song->song_path);
    char *dot = strrchr(path, '.');
    char *slash = strrchr(path, '/');
    if (dot && (!slash || dot > slash))
        *dot = '\0';
    if (strlen(path) + strlen(ext) + 1 > sizeof path) {
        free(data);
        return LRCLIB_WRITE;
    }
    strcat(path, ext);

    /* Lyrics the app saved before (maybe in another format) make way for the new ones. */
    char old[1100];
    if (lrclib_downloaded(index_file, song->song_path, old, sizeof old) && strcmp(old, path) != 0)
        remove(old);
    bool ok = write_file(path, data, len) && update_index(index_file, song->song_path, path);
    free(data);
    if (!ok)
        return LRCLIB_WRITE;
    *found = quality;
    if (saved_path)
        text_copy(saved_path, saved_size, path);
    return LRCLIB_SAVED;
}
