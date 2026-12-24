/* The virtual file system: PAK archives and loose files in game directories.
 * Later additions win, and a loose file overrides the paks of its directory. */
#include "quake.h"
#include <ctype.h>

typedef struct {
    char name[57];
    int offset, size;
} entry_t;

typedef struct {
    char path[1024];
    entry_t *entries;
    int count;
} pak_t;

typedef struct {
    char dir[1024];     /* loose files, or "" */
    pak_t *pak;         /* or an archive */
} source_t;

static source_t sources[64];
static int num_sources;
static char write_dir[1024] = ".";

const char *fs_write_dir(void) { return write_dir; }
void fs_set_write_dir(const char *dir) { q_strlcpy(write_dir, dir, sizeof(write_dir)); }

static int entry_compare(const void *a, const void *b)
{
    return strcmp(((const entry_t *)a)->name, ((const entry_t *)b)->name);
}

static void normalise(char *out, const char *name, size_t size)
{
    size_t i;
    for (i = 0; i + 1 < size && name[i]; i++)
        out[i] = name[i] == '\\' ? '/' : (char)tolower((unsigned char)name[i]);
    out[i] = 0;
}

static pak_t *open_pak(const char *path)
{
    uint8_t head[12], rec[64];
    int dirofs, dirlen, i;
    long length;
    pak_t *pak;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    length = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fread(head, 1, 12, f) != 12 || memcmp(head, "PACK", 4)) {
        con_printf("%s is not a .pak file\n", path);
        fclose(f);
        return NULL;
    }
    dirofs = get_i32(head + 4);
    dirlen = get_i32(head + 8);
    if (dirofs < 12 || dirlen < 0 || dirlen % 64 || dirofs > length - dirlen) {
        con_printf("%s is incomplete or damaged\n", path);
        fclose(f);
        return NULL;
    }
    pak = xcalloc(1, sizeof(*pak));
    q_strlcpy(pak->path, path, sizeof(pak->path));
    pak->count = dirlen / 64;
    pak->entries = xcalloc((size_t)pak->count, sizeof(entry_t));
    fseek(f, dirofs, SEEK_SET);
    for (i = 0; i < pak->count; i++) {
        char raw[57];
        entry_t *e = &pak->entries[i];
        if (fread(rec, 1, 64, f) != 64) break;
        memcpy(raw, rec, 56);
        raw[56] = 0;
        normalise(e->name, raw, sizeof(e->name));
        e->offset = get_i32(rec + 56);
        e->size = get_i32(rec + 60);
        if (e->offset < 0 || e->size < 0 || e->offset > length - e->size) e->size = e->offset = 0;
    }
    pak->count = i;
    qsort(pak->entries, (size_t)pak->count, sizeof(entry_t), entry_compare);
    fclose(f);
    return pak;
}

static void add_source(const char *dir, pak_t *pak)
{
    source_t *s;
    if (num_sources == COUNTOF(sources)) return;
    s = &sources[num_sources++];
    q_strlcpy(s->dir, dir, sizeof(s->dir));
    s->pak = pak;
}

void fs_add_game_dir(const char *dir)
{
    int i;
    char path[1100];
    for (i = 0; i < 16; i++) {
        pak_t *pak;
        snprintf(path, sizeof(path), "%s/pak%d.pak", dir, i);
        pak = open_pak(path);
        if (!pak) {
            snprintf(path, sizeof(path), "%s/PAK%d.PAK", dir, i);
            pak = open_pak(path);
        }
        if (!pak) break;
        add_source("", pak);
    }
    add_source(dir, NULL);
}

void fs_shutdown(void)
{
    int i;
    for (i = 0; i < num_sources; i++) {
        if (sources[i].pak) {
            free(sources[i].pak->entries);
            free(sources[i].pak);
        }
    }
    num_sources = 0;
}

static const entry_t *find_entry(const pak_t *pak, const char *name)
{
    entry_t key;
    if (strlen(name) >= sizeof(key.name)) return NULL;
    strcpy(key.name, name);
    return bsearch(&key, pak->entries, (size_t)pak->count, sizeof(entry_t), entry_compare);
}

/* Names come from game data, so never let one climb out of the game directory. */
static bool safe_name(const char *name)
{
    return *name && name[0] != '/' && !strstr(name, "..") && !strchr(name, ':');
}

static FILE *open_file(const char *name, int *size)
{
    char low[512], path[1600];
    int i;
    normalise(low, name, sizeof(low));
    if (!safe_name(low)) return NULL;
    for (i = num_sources - 1; i >= 0; i--) {
        const source_t *s = &sources[i];
        FILE *f;
        if (s->pak) {
            const entry_t *e = find_entry(s->pak, low);
            if (!e) continue;
            f = fopen(s->pak->path, "rb");
            if (!f) continue;
            fseek(f, e->offset, SEEK_SET);
            *size = e->size;
            return f;
        }
        snprintf(path, sizeof(path), "%s/%s", s->dir, low);
        f = fopen(path, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        *size = (int)ftell(f);
        fseek(f, 0, SEEK_SET);
        if (*size < 0) {
            fclose(f);
            continue;
        }
        return f;
    }
    return NULL;
}

bool fs_exists(const char *name)
{
    int size;
    FILE *f = open_file(name, &size);
    if (f) fclose(f);
    return f != NULL;
}

uint8_t *fs_load(const char *name, int *size)
{
    int n = 0;
    uint8_t *data;
    FILE *f = open_file(name, &n);
    if (size) *size = 0;
    if (!f) return NULL;
    data = xmalloc((size_t)n + 1);
    if (fread(data, 1, (size_t)n, f) != (size_t)n) {
        free(data);
        fclose(f);
        return NULL;
    }
    data[n] = 0;
    fclose(f);
    if (size) *size = n;
    return data;
}

void fs_list(const char *prefix, const char *suffix, void (*fn)(const char *name, void *ctx), void *ctx)
{
    int i, k;
    size_t plen = strlen(prefix), slen = strlen(suffix);
    for (i = 0; i < num_sources; i++) {
        const pak_t *pak = sources[i].pak;
        if (!pak) continue;
        for (k = 0; k < pak->count; k++) {
            const char *n = pak->entries[k].name;
            size_t len = strlen(n);
            if (len >= plen + slen && !strncmp(n, prefix, plen) && !strcmp(n + len - slen, suffix)) fn(n, ctx);
        }
    }
}

void fs_print_path(void)
{
    int i;
    for (i = 0; i < num_sources; i++) {
        if (sources[i].pak) con_printf("%s: %d files\n", sources[i].pak->path, sources[i].pak->count);
        else con_printf("%s/\n", sources[i].dir);
    }
}
