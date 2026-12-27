#include "settings.h"
#include "lang.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sound.h"
#include "textutil.h"

/* The settings file's words for the equalizer's presets. */
static const char *const k_equalizers[EQ_COUNT] = { "off", "bass", "vocal", "speakers", "custom" };

#define SETTINGS_MAX_BYTES 4096

void settings_defaults(Settings *s)
{
    s->theme = THEME_LIGHT;
    s->accent = theme_accent_default();
    s->animations = true;
    s->smooth = true;
    s->offline = false;
    s->updates = true;
    s->updates_day = 0;
    s->dim = false;
    s->screen_off = false;
    s->half_rate = false;
    s->even_volume = false;
    s->equalizer = EQ_OFF;
    s->seek_step = 10;
    s->language = LANG_AUTO;
    s->clock_12h = false;
    s->list_spaced = false;
    s->visualizer = VIS_LYRICS;
    s->shuffle = false;
    s->repeat = 1;
    s->welcomed = false;
}

const int k_seek_steps[SEEK_STEP_COUNT] = { 5, 10, 15, 30 };

void settings_format_clock(const Settings *s, int hour, int minute, char *out, size_t size)
{
    if (size == 0)
        return;
    hour = ((hour % 24) + 24) % 24;
    minute = ((minute % 60) + 60) % 60;
    if (s->clock_12h) {
        int h12 = hour % 12 == 0 ? 12 : hour % 12;
        snprintf(out, size, "%d:%02d %s", h12, minute, hour < 12 ? "AM" : "PM");
    } else {
        snprintf(out, size, "%02d:%02d", hour, minute);
    }
}

int settings_seek_index(const Settings *s)
{
    for (int i = 0; i < SEEK_STEP_COUNT; i++)
        if (k_seek_steps[i] == s->seek_step)
            return i;
    return 1;
}

SaverState settings_saver_state(const Settings *s)
{
    /* Saving means: animations and smooth edges off, the rest on. */
    int on = !s->animations + !s->smooth + s->offline + s->dim + s->screen_off + s->half_rate;
    return on == 0 ? SAVER_OFF : (on == 6 ? SAVER_ALL : SAVER_SOME);
}

void settings_set_saver(Settings *s, bool on)
{
    s->animations = !on;
    s->smooth = !on;
    s->offline = on;
    s->dim = on;
    s->screen_off = on;
    s->half_rate = on;
}

/* "on"/"off" into a flag; anything else leaves it alone. */
static void read_flag(bool *flag, const char *value)
{
    if (strcmp(value, "on") == 0)
        *flag = true;
    else if (strcmp(value, "off") == 0)
        *flag = false;
}

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* Trims spaces from both ends of [start, end) in place and returns the trimmed start. */
static char *trim(char *start, char *end)
{
    while (start < end && is_space(*start))
        start++;
    while (end > start && is_space(end[-1]))
        end--;
    *end = '\0';
    return start;
}

static void apply_setting(Settings *s, const char *key, const char *value)
{
    if (strcmp(key, "theme") == 0) {
        if (strcmp(value, "light") == 0)
            s->theme = THEME_LIGHT;
        else if (strcmp(value, "dark") == 0)
            s->theme = THEME_DARK;
    } else if (strcmp(key, "animations") == 0) {
        if (strcmp(value, "on") == 0)
            s->animations = true;
        else if (strcmp(value, "off") == 0)
            s->animations = false;
    } else if (strcmp(key, "smooth") == 0) {
        if (strcmp(value, "on") == 0)
            s->smooth = true;
        else if (strcmp(value, "off") == 0)
            s->smooth = false;
    } else if (strcmp(key, "offline") == 0) {
        read_flag(&s->offline, value);
    } else if (strcmp(key, "updates") == 0) {
        read_flag(&s->updates, value);
    } else if (strcmp(key, "updates_day") == 0) {
        s->updates_day = atoi(value);
    } else if (strcmp(key, "dim") == 0) {
        read_flag(&s->dim, value);
    } else if (strcmp(key, "screen_off") == 0) {
        read_flag(&s->screen_off, value);
    } else if (strcmp(key, "half_rate") == 0) {
        read_flag(&s->half_rate, value);
    } else if (strcmp(key, "even_volume") == 0) {
        read_flag(&s->even_volume, value);
    } else if (strcmp(key, "equalizer") == 0) {
        for (int i = 0; i < EQ_COUNT; i++)
            if (strcmp(value, k_equalizers[i]) == 0)
                s->equalizer = i;
    } else if (strcmp(key, "equalizer_levels") == 0) {
        const char *p = value;
        for (int i = 0; i < EQ_BANDS; i++) {
            char *end;
            long level = strtol(p, &end, 10);
            if (end == p)
                break;
            s->eq_levels[i] = (int8_t)(level > EQ_LEVEL_MAX ? EQ_LEVEL_MAX : (level < -EQ_LEVEL_MAX ? -EQ_LEVEL_MAX : level));
            p = end;
        }
    } else if (strcmp(key, "welcome") == 0) {
        if (strcmp(value, "done") == 0)
            s->welcomed = true;
        else if (strcmp(value, "pending") == 0)
            s->welcomed = false;
    } else if (strcmp(key, "seek_step") == 0) {
        int v = atoi(value);
        for (int i = 0; i < SEEK_STEP_COUNT; i++)
            if (k_seek_steps[i] == v)
                s->seek_step = v;
    } else if (strcmp(key, "language") == 0) {
        int language = lang_find(value);
        if (language >= 0)
            s->language = language;
    } else if (strcmp(key, "clock") == 0) {
        if (strcmp(value, "12h") == 0)
            s->clock_12h = true;
        else if (strcmp(value, "24h") == 0)
            s->clock_12h = false;
    } else if (strcmp(key, "list_rows") == 0) {
        if (strcmp(value, "spaced") == 0)
            s->list_spaced = true;
        else if (strcmp(value, "compact") == 0)
            s->list_spaced = false;
    } else if (strcmp(key, "visualizer") == 0) {
        /* An unknown word may be a style that is now a theme on the SD card (the app falls back if there is none). */
        int v = visualizer_find(value);
        if (v >= 0) {
            s->visualizer = v;
        } else {
            const char *folder = strncmp(value, "theme:", 6) == 0 ? value + 6 : value;
            if (folder[0] && strlen(folder) < sizeof s->vis_theme && !strpbrk(folder, "/\\:") && folder[0] != '.') {
                s->visualizer = VIS_CUSTOM;
                strcpy(s->vis_theme, folder);
            }
        }
    } else if (strcmp(key, "lyrics") == 0) {
        /* Older files: lyrics on or off. */
        if (strcmp(value, "off") == 0 && s->visualizer == VIS_LYRICS)
            s->visualizer = VIS_CLASSIC;
    } else if (strcmp(key, "shuffle") == 0) {
        if (strcmp(value, "on") == 0)
            s->shuffle = true;
        else if (strcmp(value, "off") == 0)
            s->shuffle = false;
    } else if (strcmp(key, "repeat") == 0) {
        if (strcmp(value, "off") == 0)
            s->repeat = 0;
        else if (strcmp(value, "all") == 0)
            s->repeat = 1;
        else if (strcmp(value, "one") == 0)
            s->repeat = 2;
    } else if (strcmp(key, "accent") == 0) {
        int accent = theme_accent_find(value);
        if (accent >= 0)
            s->accent = accent;
    }
}

/* The settings file's words, in Visualizer order. */
static const char *const k_visualizers[VIS_COUNT] = { "classic", "lyrics", "nostalgic", "flow", "bubbles", "spectrum",
                                                       "aurora", "disc", "wii", "vaporwave", "3ds", "vinyl",
                                                       "moviemaker", "mediaplayer", "3dsamp", "galaxy", "simple",
                                                       "8bit", "cat", "terminal", "blocks", "rain", "okayhey" };

const char *visualizer_key(int visualizer)
{
    return visualizer >= 0 && visualizer < VIS_COUNT ? k_visualizers[visualizer] : k_visualizers[VIS_LYRICS];
}

int visualizer_find(const char *key)
{
    for (int i = 0; i < VIS_COUNT; i++)
        if (strcmp(key, k_visualizers[i]) == 0)
            return i;
    if (strcmp(key, "tiles") == 0) /* its key before it was renamed (now shown as Channels) */
        return VIS_WII;
    return -1;
}

void settings_parse(Settings *s, const char *text)
{
    char line[256];
    while (*text) {
        const char *start = text;
        const char *eol = strchr(text, '\n');
        size_t len = eol ? (size_t)(eol - text) : strlen(text);
        text = eol ? eol + 1 : text + len;
        if (len >= sizeof line)
            continue; /* far too long to be one of ours */

        memcpy(line, start, len);
        line[len] = '\0';

        char *equals = strchr(line, '=');
        if (line[0] == '#' || line[0] == ';' || !equals)
            continue;
        char *key = trim(line, equals);
        char *value = trim(equals + 1, line + len);
        apply_setting(s, key, value);
    }
}

bool settings_format(const Settings *s, char *out, size_t out_size)
{
    int written = snprintf(out, out_size,
                           "# Aqua Wave settings\n"
                           "theme = %s\n"
                           "accent = %s\n"
                           "animations = %s\n"
                           "smooth = %s\n"
                           "offline = %s\n"
                           "updates = %s\n"
                           "updates_day = %d\n"
                           "dim = %s\n"
                           "screen_off = %s\n"
                           "half_rate = %s\n"
                           "even_volume = %s\n"
                           "equalizer = %s\n"
                           "equalizer_levels = %d %d %d %d %d\n"
                           "seek_step = %d\n"
                           "language = %s\n"
                           "clock = %s\n"
                           "list_rows = %s\n"
                           "visualizer = %s%s\n"
                           "shuffle = %s\n"
                           "repeat = %s\n"
                           "welcome = %s\n",
                           s->theme == THEME_DARK ? "dark" : "light",
                           theme_accent_key(s->accent),
                           s->animations ? "on" : "off",
                           s->smooth ? "on" : "off",
                           s->offline ? "on" : "off",
                           s->updates ? "on" : "off",
                           s->updates_day,
                           s->dim ? "on" : "off",
                           s->screen_off ? "on" : "off",
                           s->half_rate ? "on" : "off",
                           s->even_volume ? "on" : "off",
                           k_equalizers[s->equalizer >= 0 && s->equalizer < EQ_COUNT ? s->equalizer : EQ_OFF],
                           s->eq_levels[0], s->eq_levels[1], s->eq_levels[2], s->eq_levels[3], s->eq_levels[4],
                           s->seek_step,
                           lang_key(s->language), s->clock_12h ? "12h" : "24h",
                           s->list_spaced ? "spaced" : "compact",
                           s->visualizer == VIS_CUSTOM ? "theme:" : "",
                           s->visualizer == VIS_CUSTOM ? s->vis_theme : visualizer_key(s->visualizer),
                           s->shuffle ? "on" : "off",
                           s->repeat == 0 ? "off" : (s->repeat == 2 ? "one" : "all"),
                           s->welcomed ? "done" : "pending");
    return written > 0 && (size_t)written < out_size;
}

bool settings_load(Settings *s, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;

    char text[SETTINGS_MAX_BYTES];
    size_t n = fread(text, 1, sizeof text - 1, f);
    bool ok = !ferror(f);
    fclose(f);
    if (!ok)
        return false;

    text[n] = '\0';
    s->welcomed = true; /* the app ran before; a "welcome = pending" line says otherwise */
    settings_parse(s, text);
    return true;
}

bool settings_save(const Settings *s, const char *path)
{
    char text[1024];
    if (!settings_format(s, text, sizeof text))
        return false;

    path_make_parent_folders(path);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    size_t len = strlen(text);
    bool ok = fwrite(text, 1, len, f) == len;
    if (fclose(f) != 0)
        ok = false;
    return ok;
}
