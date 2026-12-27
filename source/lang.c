#include "lang.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *english, *text;
} Entry;

/* A language read once stays: other threads may hold texts of the one before. */
typedef struct {
    char   *data;
    size_t  size;
    Entry  *entries;  /* a hash table, a power of two long and at most half full */
    size_t  slots;
    bool    zero_is_one;
} Table;

static Table s_tables[LANG_COUNT];
static const Table *volatile s_table; /* NULL: English */
static int s_current = LANG_ENGLISH;

static const struct {
    const char *key, *name;
} k_languages[LANG_COUNT] = {
    [LANG_AUTO] = { "auto", NULL },         [LANG_ENGLISH] = { "en", "English" },
    [LANG_FRENCH] = { "fr", "Français" },   [LANG_SPANISH] = { "es", "Español" },
    [LANG_GERMAN] = { "de", "Deutsch" },    [LANG_ITALIAN] = { "it", "Italiano" },
    [LANG_JAPANESE] = { "ja", "日本語" },
};

const char *lang_key(int language)
{
    return language >= 0 && language < LANG_COUNT ? k_languages[language].key : k_languages[LANG_AUTO].key;
}

int lang_find(const char *key)
{
    for (int i = 0; i < LANG_COUNT; i++)
        if (strcmp(k_languages[i].key, key) == 0)
            return i;
    return -1;
}

const char *lang_name(int language)
{
    return language >= 0 && language < LANG_COUNT ? k_languages[language].name : NULL;
}

static uint32_t hash(const char *s)
{
    uint32_t h = 2166136261u;
    for (; *s; s++)
        h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

static Entry *slot_of(const Table *t, const char *english)
{
    size_t i = hash(english) & (t->slots - 1);
    while (t->entries[i].english && strcmp(t->entries[i].english, english) != 0)
        i = (i + 1) & (t->slots - 1);
    return &t->entries[i];
}

const char *T(const char *english)
{
    const Table *t = s_table;
    if (!t || !english || !english[0])
        return english;
    const Entry *e = slot_of(t, english);
    return e->english ? e->text : english;
}

const char *TN(const char *one, const char *many, int n)
{
    const Table *t = s_table;
    return T(n == 1 || (n == 0 && t && t->zero_is_one) ? one : many);
}

static void free_table(Table *t)
{
    free(t->data);
    free(t->entries);
    memset(t, 0, sizeof *t);
}

static bool read_table(Table *t, const char *file, size_t size)
{
    size_t lines = 1;
    for (size_t i = 0; i < size; i++)
        lines += file[i] == '\n';
    t->slots = 64;
    while (t->slots < lines) /* a text takes two lines: at most half full */
        t->slots *= 2;
    t->entries = calloc(t->slots, sizeof *t->entries);
    t->data = malloc(size + 1);
    if (!t->entries || !t->data) {
        free_table(t);
        return false;
    }
    memcpy(t->data, file, size);
    t->data[size] = '\0';
    t->size = size;
    const char *english = NULL;
    for (char *p = t->data; *p;) {
        char *end = p + strcspn(p, "\n");
        bool last = !*end;
        *end = '\0';
        if (end > p && end[-1] == '\r')
            end[-1] = '\0';
        if (p[0] == '=' && p[1] == ' ') {
            english = p + 2;
        } else if (english && p[0]) {
            Entry *e = slot_of(t, english);
            e->english = english;
            e->text = p;
            english = NULL;
        } else if (strcmp(p, "zero = one") == 0) {
            t->zero_is_one = true;
        }
        if (last)
            break;
        p = end + 1;
    }
    return true;
}

bool lang_loaded(int language)
{
    return language == LANG_ENGLISH || (language > LANG_AUTO && language < LANG_COUNT && s_tables[language].data);
}

bool lang_use(int language, const char *file, size_t size)
{
    if (language <= LANG_AUTO || language >= LANG_COUNT)
        return false;
    if (!lang_loaded(language) && (!file || !read_table(&s_tables[language], file, size)))
        return false;
    s_table = language == LANG_ENGLISH ? NULL : &s_tables[language];
    s_current = language;
    return true;
}

int lang_current(void)
{
    return s_current;
}

bool lang_is_translation(const char *text)
{
    const Table *t = s_table;
    return t && text >= t->data && text < t->data + t->size;
}

void lang_free(void)
{
    s_table = NULL;
    s_current = LANG_ENGLISH;
    for (int i = 0; i < LANG_COUNT; i++)
        free_table(&s_tables[i]);
}
