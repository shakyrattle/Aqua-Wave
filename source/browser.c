#include "browser.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "textutil.h"

static void free_entries(BrowserEntry *entries, int count)
{
    for (int i = 0; i < count; i++)
        free(entries[i].name);
    free(entries);
}

static void cancel_load(Browser *b)
{
    if (b->dir) {
        closedir(b->dir);
        b->dir = NULL;
    }
    free_entries(b->load_entries, b->load_count);
    b->load_entries = NULL;
    b->load_count = 0;
    b->load_capacity = 0;
    b->load_hidden = 0;
    b->loading = false;
}

static void clear_shown(Browser *b)
{
    free_entries(b->entries, b->count);
    b->entries = NULL;
    b->count = 0;
    b->folder_count = 0;
    b->song_count = 0;
    b->unsupported_count = 0;
    b->hidden_count = 0;
}

void browser_init(Browser *b, const char *root)
{
    memset(b, 0, sizeof *b);
    text_copy(b->root, sizeof b->root, root);

    /* Store the root without a trailing slash so path comparisons are exact. */
    size_t len = strlen(b->root);
    while (len > 1 && b->root[len - 1] == '/' && b->root[len - 2] != ':')
        b->root[--len] = '\0';

    text_copy(b->path, sizeof b->path, b->root);
    b->state = BROWSER_NONE;
}

void browser_free(Browser *b)
{
    cancel_load(b);
    clear_shown(b);
}

bool browser_open(Browser *b, const char *path, const char *focus_name)
{
    cancel_load(b);
    if (!text_copy(b->load_path, sizeof b->load_path, path)) {
        b->error_code = ENAMETOOLONG;
        return false;
    }
    text_copy(b->focus_name, sizeof b->focus_name, focus_name ? focus_name : "");
    b->loading = true;
    b->load_steps = 0;
    return true;
}

static bool push_entry(Browser *b, const char *name, EntryKind kind, AudioFormat format)
{
    if (b->load_count == b->load_capacity) {
        int capacity = b->load_capacity ? b->load_capacity * 2 : 64;
        BrowserEntry *grown = realloc(b->load_entries, (size_t)capacity * sizeof *grown);
        if (!grown)
            return false;
        b->load_entries = grown;
        b->load_capacity = capacity;
    }

    char *copy = text_dup(name);
    if (!copy)
        return false;

    BrowserEntry *entry = &b->load_entries[b->load_count++];
    entry->name = copy;
    entry->kind = kind;
    entry->format = format;
    return true;
}

/* 1 for a folder, 0 for a file, -1 when it cannot be determined. */
static int entry_is_folder(const Browser *b, const struct dirent *ent)
{
#ifdef DT_DIR
    if (ent->d_type == DT_DIR)
        return 1;
    if (ent->d_type == DT_REG)
        return 0;
#endif
    /* Unknown type (or a link on a computer): ask the file system. */
    char full[BROWSER_PATH_MAX];
    if (!path_join(full, sizeof full, b->load_path, ent->d_name))
        return -1;
    struct stat st;
    if (stat(full, &st) != 0)
        return -1;
    return S_ISDIR(st.st_mode) ? 1 : 0;
}

static int compare_entries(const void *pa, const void *pb)
{
    const BrowserEntry *a = pa;
    const BrowserEntry *b = pb;
    bool a_folder = a->kind == ENTRY_FOLDER;
    bool b_folder = b->kind == ENTRY_FOLDER;
    if (a_folder != b_folder)
        return a_folder ? -1 : 1;
    return text_natural_compare(a->name, b->name);
}

static BrowserEvent finish_failed(Browser *b, int err)
{
    bool was_root = strcmp(b->load_path, b->root) == 0;
    cancel_load(b);
    b->error_code = err ? err : EIO;

    if (was_root) {
        /* Without a readable Music folder there is nothing left to show. */
        clear_shown(b);
        text_copy(b->path, sizeof b->path, b->root);
        b->state = (err == ENOENT || err == ENOTDIR) ? BROWSER_MISSING : BROWSER_ERROR;
    }
    return BROWSER_EVENT_FAILED;
}

static BrowserEvent finish_loaded(Browser *b)
{
    closedir(b->dir);
    b->dir = NULL;

    if (b->load_count > 1)
        qsort(b->load_entries, (size_t)b->load_count, sizeof *b->load_entries, compare_entries);

    clear_shown(b);
    b->entries = b->load_entries;
    b->count = b->load_count;
    b->hidden_count = b->load_hidden;
    for (int i = 0; i < b->count; i++) {
        switch (b->entries[i].kind) {
        case ENTRY_FOLDER:      b->folder_count++; break;
        case ENTRY_SONG:        b->song_count++; break;
        case ENTRY_UNSUPPORTED: b->unsupported_count++; break;
        }
    }

    b->load_entries = NULL;
    b->load_count = 0;
    b->load_capacity = 0;
    b->load_hidden = 0;
    b->loading = false;

    text_copy(b->path, sizeof b->path, b->load_path);
    b->state = BROWSER_READY;
    b->error_code = 0;
    return BROWSER_EVENT_LOADED;
}

BrowserEvent browser_update(Browser *b, int budget)
{
    if (!b->loading)
        return BROWSER_EVENT_NONE;

    b->load_steps++;

    if (!b->dir) {
        errno = 0;
        b->dir = opendir(b->load_path);
        if (!b->dir)
            return finish_failed(b, errno);
    }

    while (budget-- > 0) {
        struct dirent *ent = readdir(b->dir);
        if (!ent)
            return finish_loaded(b);

        const char *name = ent->d_name;
        /* Skip ".", ".." and hidden files such as the "._" copies macOS leaves on SD cards. */
        if (name[0] == '.')
            continue;

        int folder = entry_is_folder(b, ent);
        bool ok = true;
        if (folder < 0) {
            b->load_hidden++;
        } else if (folder) {
            ok = push_entry(b, name, ENTRY_FOLDER, AUDIO_NONE);
        } else {
            AudioFormat format = format_from_filename(name);
            if (format == AUDIO_NONE)
                b->load_hidden++;
            else
                ok = push_entry(b, name, format_is_planned(format) ? ENTRY_SONG : ENTRY_UNSUPPORTED, format);
        }
        if (!ok)
            return finish_failed(b, ENOMEM);
    }
    return BROWSER_EVENT_NONE;
}

bool browser_enter(Browser *b, int index)
{
    if (index < 0 || index >= b->count || b->entries[index].kind != ENTRY_FOLDER)
        return false;

    char child[BROWSER_PATH_MAX];
    if (!path_join(child, sizeof child, b->path, b->entries[index].name)) {
        b->error_code = ENAMETOOLONG;
        return false;
    }
    return browser_open(b, child, NULL);
}

bool browser_go_up(Browser *b)
{
    if (browser_at_root(b))
        return false;

    char parent[BROWSER_PATH_MAX];
    text_copy(parent, sizeof parent, b->path);
    if (!path_strip_last(parent))
        return false;
    return browser_open(b, parent, path_basename(b->path));
}

bool browser_at_root(const Browser *b)
{
    return strcmp(b->path, b->root) == 0;
}

const char *browser_title(const Browser *b)
{
    const char *name = path_basename(b->path);
    return *name ? name : b->path;
}

int browser_find(const Browser *b, const char *name)
{
    if (!name || !*name)
        return -1;
    for (int i = 0; i < b->count; i++) {
        if (strcmp(b->entries[i].name, name) == 0)
            return i;
    }
    return -1;
}
