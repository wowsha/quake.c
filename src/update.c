/* Looks for a newer release on GitHub and, if the player agrees, replaces the
 * program with it. Downloading and unpacking are left to the system's curl and
 * tar, run as child processes, so the game never stalls or needs a TLS library.
 * Only builds made by the release workflow (QUAKEC_RELEASE) look for updates. */
#include "host.h"

#define REPO "https://github.com/wowsha/quake.c"
#define RELEASES "https://api.github.com/repos/wowsha/quake.c/releases?per_page=20"

static enum { U_WAIT, U_CHECK, U_ASK, U_DOWNLOAD, U_UNPACK, U_TEST, U_DONE, U_FAILED, U_OFF } state;
static char tag[64], exe[1024], dir[1100], reply[1100], archive[1200], unpacked[1200], fresh[1300];

/* "v1.2.3-beta" style: numbers first; a suffix comes before the plain version */
int update_compare_versions(const char *a, const char *b)
{
    int i;
    if (*a == 'v') a++;
    if (*b == 'v') b++;
    for (i = 0; i < 3; i++) {
        long x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    if (!*a || !*b) return !*a == !*b ? 0 : !*a ? 1 : -1;
    return strcmp(a, b);
}

#ifdef QUAKEC_RELEASE
/* the newest release that has a download for this system */
static bool newest_release(const char *path)
{
    static const char prefix[] = REPO "/releases/download/";
    const char *asset = plat_update_asset(), *p;
    char *text;
    size_t got;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    text = xmalloc(1 << 20);
    got = fread(text, 1, (1 << 20) - 1, f);
    fclose(f);
    text[got] = 0;
    q_strlcpy(tag, ENGINE_VERSION, sizeof(tag));
    for (p = text; (p = strstr(p, prefix)) != NULL;) {
        char found[64];
        size_t n, len = strlen(asset);
        p += sizeof(prefix) - 1;
        n = strspn(p, "0123456789.-+_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ");
        if (!n || n >= sizeof(found) || p[n] != '/' || strncmp(p + n + 1, asset, len) || p[n + 1 + len] != '"')
            continue;
        memcpy(found, p, n);
        found[n] = 0;
        /* players on a finished version are not offered test versions */
        if (strchr(found, '-') && !strchr(ENGINE_VERSION, '-')) continue;
        if (update_compare_versions(found, tag) > 0) q_strlcpy(tag, found, sizeof(tag));
    }
    free(text);
    return strcmp(tag, ENGINE_VERSION) != 0;
}
#endif

static bool fetch(const char *url, const char *out, const char *seconds)
{
    const char *argv[] = { "curl", "-fsSL", "--proto", "=https", "--proto-redir", "=https", "--max-time", seconds,
                           "-A", ENGINE_NAME, "-o", out, url, NULL };
    return plat_run_start(argv);
}

static void start_check(void)
{
    state = U_OFF;
#ifdef QUAKEC_RELEASE
    if (!cvar_value("update_check") || !plat_update_asset() || !plat_exe_path(exe, sizeof(exe))) return;
    snprintf(reply, sizeof(reply), "%s.old", exe);
    remove(reply);          /* left behind by the last update on Windows */
    plat_make_dir(fs_write_dir());
    snprintf(reply, sizeof(reply), "%s/releases.json", fs_write_dir());
    if (fetch(RELEASES, reply, "20")) state = U_CHECK;
#endif
}

static void start_download(void)
{
    char url[512], *slash, *back;
    const char *asset = plat_update_asset();
    q_strlcpy(dir, exe, sizeof(dir));
    slash = strrchr(dir, '/');
    back = strrchr(dir, '\\');
    if (back > slash) slash = back;
    if (slash) *slash = 0;
    else q_strlcpy(dir, ".", sizeof(dir));
    q_strlcat(dir, "/update.tmp", sizeof(dir));
    plat_make_dir(dir);
    snprintf(archive, sizeof(archive), "%s/%s", dir, asset);
    /* the archives hold one folder, "quake.c" */
    snprintf(unpacked, sizeof(unpacked), "%s/quake.c", dir);
    snprintf(fresh, sizeof(fresh), "%s/%s", unpacked, strstr(asset, "windows") ? "quake.exe" : "quake");
    remove(fresh);
    snprintf(url, sizeof(url), REPO "/releases/download/%s/%s", tag, asset);
    state = fetch(url, archive, "600") ? U_DOWNLOAD : U_FAILED;
}

static void clean_up(void)
{
    static const char *const names[] = { "quake", "quake.exe", "README.md", "LICENSE",
                                         "id1/PUT_PAK_FILES_HERE.txt", "id1", "" };
    char path[1300];
    int i;
    for (i = 0; i < COUNTOF(names); i++) {
        snprintf(path, sizeof(path), "%s/%s", unpacked, names[i]);
        remove(path);
    }
    remove(archive);
    remove(dir);
}

void update_frame(void)
{
    int result;
    if (state == U_WAIT) {
        if (host.realtime > 1) start_check();   /* by now the settings are loaded */
        return;
    }
    if (state != U_CHECK && state != U_DOWNLOAD && state != U_UNPACK && state != U_TEST) return;
    if (!(result = plat_run_poll())) return;

    if (state == U_CHECK) {
        state = U_OFF;      /* offline or nothing newer: say nothing */
#ifdef QUAKEC_RELEASE
        if (result > 0 && newest_release(reply)) state = U_ASK;
#endif
        remove(reply);
        return;
    }
    if (result < 0) {
        state = U_FAILED;
    } else if (state == U_DOWNLOAD) {
        const char *argv[] = { "tar", "-xf", archive, "-C", dir, NULL };
        state = plat_run_start(argv) ? U_UNPACK : U_FAILED;
    } else if (state == U_UNPACK) {
        const char *argv[] = { fresh, "-version", NULL };   /* does it run here at all? */
        state = plat_run_start(argv) ? U_TEST : U_FAILED;
    } else {
        state = plat_replace_program(fresh, exe) ? U_DONE : U_FAILED;
    }
    if (state == U_DONE || state == U_FAILED) clean_up();
}

/* the question and the last word wait until no game is being played */
static bool box_showing(void)
{
    return (state == U_ASK || state == U_DONE || state == U_FAILED) && !(host_ingame() && host.dest == DEST_GAME);
}

bool update_key(int key)
{
    if (!box_showing()) return false;
    if (state == U_ASK) {
        if (key == 'y') start_download();
        else if (key == 'n' || key == K_ESCAPE) state = U_OFF;
    } else state = U_OFF;
    return true;
}

void update_draw(void)
{
    char a[96], b[96] = "";
    int w, x, y;
    if (state == U_DOWNLOAD || state == U_UNPACK || state == U_TEST) {
        ui_draw_string((ui.width - 21 * 8) / 2, 2, "Downloading update...");
        return;
    }
    if (!box_showing()) return;
    if (state == U_ASK) {
        snprintf(a, sizeof(a), "quake.c %s is available", tag);
        q_strlcpy(b, "Do you want to update? (y/n)", sizeof(b));
    } else if (state == U_DONE) {
        q_strlcpy(a, "Update installed", sizeof(a));
        q_strlcpy(b, "Restart the game to use it", sizeof(b));
    } else {
        q_strlcpy(a, "The update did not work", sizeof(a));
        q_strlcpy(b, "Get it from the releases page", sizeof(b));
    }
    w = (int)(strlen(a) > strlen(b) ? strlen(a) : strlen(b)) * 8 + 24;
    x = (ui.width - w) / 2;
    y = (ui.height - 48) / 2;
    ui_fill(x - 2, y - 2, w + 4, 52, 95);
    ui_fill(x, y, w, 48, 0);
    ui_draw_string((ui.width - (int)strlen(a) * 8) / 2, y + 12, a);
    ui_draw_string((ui.width - (int)strlen(b) * 8) / 2, y + 28, b);
}
