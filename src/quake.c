/* The host: start-up, the frame loop, levels, demos, saved games and the
 * console commands that tie the server, client and screen together. */
#include <ctype.h>
#include <locale.h>
#include "host.h"

#define AUDIO_RATE 44100

host_t host;

static jmp_buf abort_frame;
static bool in_frame, initialised;
static int argc_saved;
static char **argv_saved;

static uint8_t *palette_data, *colormap_data;
static uint32_t shades[R_TABLE_ROWS * 256];

/* a level change waits one frame so that the loading sign can be seen */
enum { LOAD_NONE, LOAD_NEW, LOAD_CHANGE, LOAD_RESTART, LOAD_SAVED };
static int pending, pending_frames;
static char pending_name[64], pending_path[1024];

static struct {
    uint8_t *data;
    int size, pos;
    bool timing;
    int frames;
    double started;
} demo;

static char demo_loop[8][64];
static int demo_count, demo_next = -1;

/* what the window currently is */
static char video_renderer[16];
static int video_width, video_height;
static int vsync_applied = -1;
static bool video_fullscreen, video_ready, audio_open, captured, focused = true;

static struct {
    bool level_start;           /* save as soon as the new level is playable */
    double since;               /* seconds of play since the last autosave */
    double calm;                /* seconds since the player was last hurt */
    int health;
} autosave;

static char screenshot_name[1024];
static bool screenshot_wanted;

/* ---- errors --------------------------------------------------------------- */

void sys_error(const char *fmt, ...)
{
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s: %s\n", ENGINE_NAME, text);
    plat_error_box(text);
    plat_shutdown();
    exit(1);
}

static void end_demo_playback(void)
{
    free(demo.data);
    demo.data = NULL;
    demo.timing = false;
    host.demo_playing = false;
}

/* Back to having no level at all. */
static void disconnect(void)
{
    end_demo_playback();
    sv_shutdown();
    cl_reset();
    view_reset();
    view_palette_invalidate();
    snd_stop_all();
    ui_clear_center_print();
    pending = LOAD_NONE;
    host.loading = false;
}

void host_shutdown_game(void) { disconnect(); }

void host_error(const char *fmt, ...)
{
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (!in_frame) sys_error("%s", text);
    con_printf("\nError: %s\n", text);
    longjmp(abort_frame, 1);
}

/* ---- host services -------------------------------------------------------- */

void host_queue_command(const char *text) { cbuf_add(text); }

void host_center_print(const char *text) { ui_center_print(text); }

void host_level_started(void)
{
    view_reset();
    view_palette_invalidate();
    ui_clear_center_print();
    if (video_ready) host.render->new_map();
}

void host_server_closed(void)
{
    if (host.demo_playing) return;      /* the demo reader notices the end itself */
    disconnect();
}

bool host_ingame(void) { return sv.active && !host.demo_playing; }

bool host_can_save(void)
{
    return host_ingame() && cl_playing() && !cl.intermission && cl.stats[STAT_HEALTH] > 0;
}

static bool safe_name(const char *name)
{
    return *name && !strstr(name, "..") && !strchr(name, '/') && !strchr(name, '\\') && !strchr(name, ':');
}

static void write_path(char *out, size_t size, const char *name, const char *extension)
{
    const char *dot = strrchr(name, '.');
    snprintf(out, size, "%s/%s%s", fs_write_dir(), name, dot ? "" : extension);
}

bool host_save_title(int slot, char *out, size_t size)
{
    char path[1024], name[16], map[64];
    int skill;
    if (slot == SAVE_SLOTS) q_strlcpy(name, "auto", sizeof(name));
    else snprintf(name, sizeof(name), "s%d", slot);
    write_path(path, sizeof(path), name, ".sav");
    return sv_save_header(path, out, size, map, sizeof(map), &skill);
}

/* ---- levels --------------------------------------------------------------- */

static void request_load(int kind, const char *map)
{
    if (!safe_name(map)) {
        con_printf("That isn't a map name.\n");
        return;
    }
    end_demo_playback();
    pending = kind;
    pending_frames = 0;
    q_strlcpy(pending_name, map, sizeof(pending_name));
    host.loading = true;
    host.dest = DEST_GAME;
    snd_stop_all();
    cbuf_insert("wait\n");      /* anything after this command expects the level */
}

static void load_level(void)
{
    int kind = pending;
    pending = LOAD_NONE;
    host.loading = false;
    if (kind == LOAD_NEW) sv_new_game();
    cl_reset();
    view_reset();
    if (!sv_spawn(pending_name)) {
        disconnect();
        host.dest = DEST_CONSOLE;
        return;
    }
    if (kind == LOAD_SAVED && !sv_restore(pending_path)) host_error("the saved game is damaged");
    sv_connect_player(kind == LOAD_SAVED);
    cl_parse(&sv.out);
    /* not after loading or dying: that would replace a save from further on */
    autosave.level_start = kind == LOAD_NEW || kind == LOAD_CHANGE;
    autosave.since = autosave.calm = 0;
    autosave.health = 0;
}

static void cmd_map(int argc, char **argv)
{
    if (argc < 2) {
        con_printf("map <name>\n");
        return;
    }
    request_load(LOAD_NEW, argv[1]);
}

static void cmd_changelevel(int argc, char **argv)
{
    if (argc < 2) return;
    if (!host_ingame()) {
        request_load(LOAD_NEW, argv[1]);
        return;
    }
    sv_save_parms();
    request_load(LOAD_CHANGE, argv[1]);
}

static void cmd_restart(int argc, char **argv)
{
    if (host_ingame() && !pending) request_load(LOAD_RESTART, sv.mapname);
}

static void cmd_disconnect(int argc, char **argv)
{
    disconnect();
    demo_next = -1;
}

/* Writes beside the file first: being stopped half way must not cost the old save. */
static bool save_game(const char *name, const char *level_prefix)
{
    char path[1024], part[1100], title[64], level[24], kills[16];
    write_path(path, sizeof(path), name, ".sav");
    snprintf(part, sizeof(part), "%s.part", path);
    snprintf(level, sizeof(level), "%s%.*s", level_prefix, 22 - (int)strlen(level_prefix), cl.levelname);
    snprintf(kills, sizeof(kills), "%d/%d", cl.stats[STAT_MONSTERS], cl.stats[STAT_TOTALMONSTERS]);
    snprintf(title, sizeof(title), "%-23skills:%7s", level, kills);
    plat_make_dir(fs_write_dir());
    if (!sv_save(part, title)) return false;
    if (rename(part, path)) {           /* Windows will not rename onto a file */
        remove(path);
        if (rename(part, path)) return false;
    }
    return true;
}

/* ---- autosaves ------------------------------------------------------------ */


/* not a moment that would be a trap to come back to */
static bool safe_to_autosave(void)
{
    return host_can_save() && cl.onground && autosave.calm > 3 && cl.stats[STAT_HEALTH] >= 30;
}

static void autosave_now(void)
{
    if (save_game("auto", "auto: ")) con_dprintf("Autosaved.\n");
    autosave.since = 0;
    autosave.level_start = false;
}

static void autosave_frame(float dt)
{
    double every = cvar_value("autosave") * 60.0;
    if (!host_ingame() || !cl_playing() || pending || host.dest != DEST_GAME) return;
    autosave.calm = cl.stats[STAT_HEALTH] < autosave.health ? 0 : autosave.calm + dt;
    autosave.health = cl.stats[STAT_HEALTH];
    autosave.since += dt;
    if (every <= 0) return;
    if (autosave.level_start ? autosave.since > 0.5 && host_can_save() : autosave.since >= every && safe_to_autosave())
        autosave_now();
}

static void cmd_save(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "quick";
    if (!host_can_save()) {
        con_printf("There is no game to save right now.\n");
        return;
    }
    if (!safe_name(name)) {
        con_printf("That isn't a usable file name.\n");
        return;
    }
    if (save_game(name, "")) con_printf("Saved %s.\n", name);
    else con_printf("Couldn't write %s.\n", name);
}

static void cmd_load(int argc, char **argv)
{
    char title[128], map[64];
    const char *name = argc > 1 ? argv[1] : "quick";
    int skill;
    if (!safe_name(name)) return;
    write_path(pending_path, sizeof(pending_path), name, ".sav");
    if (!sv_save_header(pending_path, title, sizeof(title), map, sizeof(map), &skill)) {
        con_printf("There is no saved game called %s.\n", name);
        return;
    }
    cvar_setf("skill", (float)skill);
    request_load(LOAD_SAVED, map);
}

/* ---- demos ---------------------------------------------------------------- */

static bool play_demo(const char *name, bool timing)
{
    char file[128];
    uint8_t *data;
    int size, i;
    snprintf(file, sizeof(file), "%s%s", name, strrchr(name, '.') ? "" : ".dem");
    data = fs_load(file, &size);
    if (!data) {
        con_printf("Couldn't find %s.\n", file);
        return false;
    }
    disconnect();
    for (i = 0; i < size && data[i] != '\n'; i++) {}    /* skip the music track line */
    demo.data = data;
    demo.size = size;
    demo.pos = i + 1;
    demo.timing = timing;
    demo.frames = 0;
    demo.started = 0;
    host.demo_playing = true;
    host.dest = DEST_GAME;
    return true;
}

static void next_demo(void)
{
    int tries;
    for (tries = 0; tries < demo_count; tries++) {
        demo_next = (demo_next + 1) % demo_count;
        if (play_demo(demo_loop[demo_next], false)) return;
    }
    demo_next = -1;
}

static bool has_arg(const char *flag);

static void finish_demo(void)
{
    bool timing = demo.timing;
    if (timing && demo.frames > 1) {
        double took = plat_time() - demo.started;
        con_printf("%d frames, %.2f seconds: %.1f fps\n", demo.frames, took, took > 0 ? demo.frames / took : 0);
    }
    if (timing && has_arg("-benchmark")) host.quit = true;
    disconnect();
    if (!timing && demo_next >= 0) next_demo();
    else host.dest = DEST_CONSOLE;
}

static bool demo_unsupported;

bool host_skip_demo(int protocol)
{
    if (!host.demo_playing) return false;
    con_printf("This demo uses protocol %d, which isn't supported.\n", protocol);
    demo_unsupported = true;
    return true;
}

static bool demo_packet(void)
{
    msg_t m;
    int length, k;
    if (demo.size - demo.pos < 16) return false;
    length = get_i32(demo.data + demo.pos);
    if (length < 0 || length > demo.size - demo.pos - 16) return false;
    copy3(cl.demo_angles[1], cl.demo_angles[0]);
    for (k = 0; k < 3; k++) cl.demo_angles[0][k] = get_f32(demo.data + demo.pos + 4 + k * 4);
    memset(&m, 0, sizeof(m));
    m.data = demo.data + demo.pos + 16;
    m.len = m.cap = length;
    demo.pos += 16 + length;
    cl_parse(&m);
    if (!demo_unsupported) return true;
    demo_unsupported = false;
    return false;       /* as if it had ended: on to the next one */
}

static void demo_frame(float dt)
{
    if (cl.paused || (host.dest != DEST_GAME && !demo.timing)) {
        cl.oldtime = cl.time;
        return;
    }
    cl.oldtime = cl.time;
    if (demo.timing) {
        /* one recorded update per frame, as fast as they can be drawn */
        do {
            if (!demo_packet()) {
                finish_demo();
                return;
            }
        } while (cl.signon < SIGNON_DONE);
        cl.time = cl.newtime;
        if (!demo.frames++) demo.started = plat_time();
    } else {
        cl.time += dt;
        while (cl.signon < SIGNON_DONE || cl.time > cl.newtime) {
            if (!demo_packet()) {
                finish_demo();
                return;
            }
        }
    }
    cl_relink(false, true);
}

static void cmd_playdemo(int argc, char **argv)
{
    if (argc < 2) return;
    demo_next = -1;
    play_demo(argv[1], !strcmp(argv[0], "timedemo"));
}

static void cmd_startdemos(int argc, char **argv)
{
    int i;
    demo_count = 0;
    for (i = 1; i < argc && demo_count < 8; i++) q_strlcpy(demo_loop[demo_count++], argv[i], sizeof(demo_loop[0]));
    if (!sv.active && !pending && !host.demo_playing && demo_count) {
        demo_next = -1;
        next_demo();
        if (host.demo_playing) menu_close();
        else host.dest = DEST_CONSOLE;
    }
}

static void cmd_demos(int argc, char **argv)
{
    if (demo_count) next_demo();
}

static void cmd_stopdemo(int argc, char **argv)
{
    if (!host.demo_playing) return;
    disconnect();
    demo_next = -1;
}

/* ---- other commands ------------------------------------------------------- */

static void exec_text(const char *text)
{
    cbuf_insert("\n");
    cbuf_insert(text);
}

static void cmd_exec(int argc, char **argv)
{
    char path[1024], *text = NULL;
    FILE *f;
    int size;
    if (argc != 2 || strstr(argv[1], "..")) return;
    /* what we wrote ourselves wins over what shipped with the game */
    snprintf(path, sizeof(path), "%s/%s", fs_write_dir(), argv[1]);
    if ((f = fopen(path, "rb")) != NULL) {
        size_t n;
        text = xmalloc(65536);
        n = fread(text, 1, 65535, f);
        text[n] = 0;
        fclose(f);
    } else {
        text = (char *)fs_load(argv[1], &size);
    }
    if (!text) {
        if (!q_strcasecmp(argv[1], "config.cfg")) input_default_binds();
        else con_dprintf("couldn't exec %s\n", argv[1]);
        return;
    }
    con_dprintf("execing %s\n", argv[1]);
    exec_text(text);
    free(text);
}

/* runs the "+command args" given on the command line */
static void cmd_stuffcmds(int argc, char **argv)
{
    char text[4096] = "";
    int i;
    bool in = false;
    for (i = 1; i < argc_saved; i++) {
        const char *a = argv_saved[i];
        if (a[0] == '+') {
            if (in) q_strlcat(text, "\n", sizeof(text));
            q_strlcat(text, a + 1, sizeof(text));
            in = true;
        } else if (a[0] == '-' && !(a[1] >= '0' && a[1] <= '9')) {
            if (in) q_strlcat(text, "\n", sizeof(text));
            in = false;
        } else if (in) {
            q_strlcat(text, " \"", sizeof(text));
            q_strlcat(text, a, sizeof(text));
            q_strlcat(text, "\"", sizeof(text));
        }
    }
    if (*text) exec_text(text);
}

static void write_config(void)
{
    char path[1024];
    FILE *f;
    if (!initialised) return;
    plat_make_dir(fs_write_dir());
    snprintf(path, sizeof(path), "%s/config.cfg", fs_write_dir());
    if (!(f = fopen(path, "w"))) {
        con_printf("Couldn't write %s\n", path);
        return;
    }
    fprintf(f, "// written by %s; put your own settings in autoexec.cfg\nunbindall\n", ENGINE_NAME);
    input_write_binds(f);
    cvar_write(f);
    fclose(f);
}

static void cmd_toggleconsole(int argc, char **argv)
{
    input_clear();
    if (host.dest == DEST_CONSOLE) host.dest = DEST_GAME;
    else host.dest = DEST_CONSOLE;
}

static void cmd_quit(int argc, char **argv) { host.quit = true; }

static void cmd_resetconfig(int argc, char **argv)
{
    cvar_reset_saved();
    input_default_binds();
}

static void list_map(const char *name, void *ctx)
{
    size_t n = strlen(name);
    if (n > 9 && !strncmp(name + 5, "b_", 2)) return;       /* ammo boxes and the like */
    con_printf("%.*s\n", (int)(n - 9), name + 5);
}

static void cmd_maps(int argc, char **argv) { fs_list("maps/", ".bsp", list_map, NULL); }

static bool cheating_allowed(void)
{
    if (host_ingame() && cl_playing()) return true;
    con_printf("That needs a game in progress.\n");
    return false;
}

static void cmd_god(int argc, char **argv)
{
    if (cheating_allowed()) sv_toggle_flag(FL_GODMODE, "godmode");
}
static void cmd_notarget(int argc, char **argv)
{
    if (cheating_allowed()) sv_toggle_flag(FL_NOTARGET, "notarget");
}
static void cmd_noclip(int argc, char **argv)
{
    if (cheating_allowed()) sv_toggle_movetype(MOVETYPE_NOCLIP, "noclip");
}
static void cmd_fly(int argc, char **argv)
{
    if (cheating_allowed()) sv_toggle_movetype(MOVETYPE_FLY, "flymode");
}
static void cmd_give(int argc, char **argv)
{
    if (argc > 1 && cheating_allowed()) sv_give(argv[1], argc > 2 ? (float)atof(argv[2]) : 0);
}
static void cmd_kill(int argc, char **argv)
{
    if (host_ingame() && cl_playing()) sv_kill_player();
}

static void cmd_pause(int argc, char **argv)
{
    if (!cl_playing()) return;
    cl.paused = !cl.paused;
    if (sv.active) sv.paused = cl.paused;
}

static void cmd_viewpos(int argc, char **argv)
{
    con_printf("(%d %d %d) yaw %d\n", (int)view.origin[0], (int)view.origin[1], (int)view.origin[2],
               (int)view.angles[YAW]);
}

static void cmd_bf(int argc, char **argv) { view_bonus(); }

static void cmd_size(int argc, char **argv)
{
    float step = !strcmp(argv[0], "sizeup") ? 10 : -10;
    cvar_setf("viewsize", clampf(cvar_value("viewsize") + step, 30, 120));
}

static void cmd_play(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++) {
        char name[80];
        snprintf(name, sizeof(name), "%s%s", argv[i], strrchr(argv[i], '.') ? "" : ".wav");
        snd_local(name);
    }
}

static void cmd_stopsound(int argc, char **argv) { snd_stop_all(); }

static void cmd_screenshot(int argc, char **argv)
{
    if (argc > 1) {
        q_strlcpy(screenshot_name, argv[1], sizeof(screenshot_name));
    } else {
        int i;
        for (i = 0; i < 1000; i++) {
            FILE *f;
            snprintf(screenshot_name, sizeof(screenshot_name), "%s/quake%03d.tga", fs_write_dir(), i);
            if (!(f = fopen(screenshot_name, "rb"))) break;
            fclose(f);
        }
    }
    screenshot_wanted = true;
}

static void cmd_vid_restart(int argc, char **argv) { video_renderer[0] = 0; }
static void cmd_path(int argc, char **argv) { fs_print_path(); }
static void cmd_version(int argc, char **argv) { con_printf("%s %s\n", ENGINE_NAME, ENGINE_VERSION); }
static void cmd_ignored(int argc, char **argv) {}

static void register_commands(void)
{
    static const struct { const char *name; cmd_fn fn; } list[] = {
        { "map", cmd_map }, { "changelevel", cmd_changelevel }, { "restart", cmd_restart },
        { "disconnect", cmd_disconnect }, { "save", cmd_save }, { "load", cmd_load },
        { "playdemo", cmd_playdemo }, { "timedemo", cmd_playdemo }, { "startdemos", cmd_startdemos },
        { "demos", cmd_demos }, { "stopdemo", cmd_stopdemo }, { "exec", cmd_exec }, { "stuffcmds", cmd_stuffcmds },
        { "toggleconsole", cmd_toggleconsole }, { "quit", cmd_quit }, { "resetconfig", cmd_resetconfig },
        { "maps", cmd_maps }, { "god", cmd_god }, { "notarget", cmd_notarget }, { "noclip", cmd_noclip },
        { "fly", cmd_fly }, { "give", cmd_give }, { "kill", cmd_kill }, { "pause", cmd_pause },
        { "viewpos", cmd_viewpos }, { "bf", cmd_bf }, { "sizeup", cmd_size }, { "sizedown", cmd_size },
        { "play", cmd_play }, { "stopsound", cmd_stopsound }, { "screenshot", cmd_screenshot },
        { "vid_restart", cmd_vid_restart }, { "path", cmd_path }, { "version", cmd_version },
        { "cd", cmd_ignored }, { "maxplayers", cmd_ignored }, { "name", cmd_ignored }, { "color", cmd_ignored },
        { "messagemode", cmd_ignored }, { "messagemode2", cmd_ignored }, { "say", cmd_ignored },
        { "v_cshift", cmd_ignored }, { "reconnect", cmd_ignored },
    };
    int i;
    for (i = 0; i < COUNTOF(list); i++) cmd_add(list[i].name, list[i].fn);
}

/* ---- video ---------------------------------------------------------------- */

static void video_close(void)
{
    if (!video_ready) return;
    ui_free_textures();
    host.render->shutdown();
    video_ready = false;
}

static bool video_open(const renderer_t *r, int w, int h, bool fullscreen)
{
    if (!plat_set_video(w, h, fullscreen, r->video)) return false;
    if (!r->init()) {
        r->shutdown();
        return false;
    }
    host.render = r;
    video_ready = true;
    vsync_applied = -1;
    r->new_map();
    return true;
}

/* (re)creates the window whenever a video setting no longer matches it */
static void check_video(void)
{
    const char *want = cvar_string("vid_renderer");
    int w = (int)cvar_value("vid_width"), h = (int)cvar_value("vid_height");
    bool fullscreen = cvar_value("vid_fullscreen") != 0;
    if (video_ready && !strcmp(want, video_renderer) && w == video_width && h == video_height &&
        fullscreen == video_fullscreen)
        return;
    video_close();
    w = clampi(w, 320, 16384);
    h = clampi(h, 200, 16384);
    {
        const renderer_t *chosen = !strcmp(want, "gl") ? &gl_renderer : &soft_renderer;
#ifdef __APPLE__
        if (!strcmp(want, "metal")) chosen = &metal_renderer;
#endif
        if (chosen == &soft_renderer || !video_open(chosen, w, h, fullscreen)) {
            if (chosen != &soft_renderer) {
                con_printf("%s isn't available; using the software renderer.\n", chosen->name);
                cvar_set("vid_renderer", "software");
            }
            if (!video_open(&soft_renderer, w, h, fullscreen)) sys_error("couldn't open a window");
        }
    }
    q_strlcpy(video_renderer, cvar_string("vid_renderer"), sizeof(video_renderer));
    video_width = (int)cvar_value("vid_width");
    video_height = (int)cvar_value("vid_height");
    video_fullscreen = fullscreen;
}

static void save_screenshot(void)
{
    uint32_t *pixels = xmalloc((size_t)host.width * (size_t)host.height * 4);
    FILE *f;
    screenshot_wanted = false;
    if (host.render->read_pixels(pixels, host.width, host.height) && (f = fopen(screenshot_name, "wb")) != NULL) {
        uint8_t header[18] = { 0 }, *row = xmalloc((size_t)host.width * 3);
        int x, y;
        header[2] = 2;          /* uncompressed true colour */
        header[12] = (uint8_t)host.width;
        header[13] = (uint8_t)(host.width >> 8);
        header[14] = (uint8_t)host.height;
        header[15] = (uint8_t)(host.height >> 8);
        header[16] = 24;
        header[17] = 0x20;      /* top row first */
        fwrite(header, 1, sizeof(header), f);
        for (y = 0; y < host.height; y++) {
            for (x = 0; x < host.width; x++) {
                uint32_t c = pixels[y * host.width + x];
                row[x * 3] = (uint8_t)c;
                row[x * 3 + 1] = (uint8_t)(c >> 8);
                row[x * 3 + 2] = (uint8_t)(c >> 16);
            }
            fwrite(row, 3, (size_t)host.width, f);
        }
        free(row);
        fclose(f);
        con_printf("Wrote %s\n", screenshot_name);
    } else {
        con_printf("Couldn't take a screenshot.\n");
    }
    free(pixels);
}

/* ---- the frame ------------------------------------------------------------ */

static void poll_events(void)
{
    event_t ev;
    while (plat_poll(&ev)) {
        switch (ev.type) {
        case EV_KEY: input_key(ev.key, ev.down); break;
        case EV_CHAR:
            if (host.dest == DEST_CONSOLE) con_char(ev.key);
            break;
        case EV_MOUSEMOVE:
            if (host.dest == DEST_GAME) input_mouse(ev.dx, ev.dy);
            break;
        case EV_MOUSEPOS:
            if (host.dest == DEST_MENU) menu_mouse(ev.x / ui.scale, ev.y / ui.scale, false);
            break;
        case EV_FOCUSLOST:
            focused = false;
            touch_reset();
            input_clear();
            break;
        case EV_RESIZE: focused = true; break;
        case EV_QUIT: host.quit = true; break;
        case EV_TOUCHDOWN: touch_down(ev.key, (float)ev.x, (float)ev.y); break;
        case EV_TOUCHMOVE: touch_move(ev.key, (float)ev.x, (float)ev.y); break;
        case EV_TOUCHUP: touch_up(ev.key); break;
        case EV_SUSPEND:
            if (cvar_value("autosave") > 0 && host.dest == DEST_GAME && safe_to_autosave()) autosave_now();
            write_config();
            break;
        }
        if (ev.type == EV_KEY && ev.down) focused = true;
    }
}

static void server_frame(float dt)
{
    usercmd_t cmd;
    bool running = host.dest == DEST_GAME;
    memset(&cmd, 0, sizeof(cmd));
    if (running && cl_playing()) input_command(&cmd, dt);
    else copy3(cmd.angles, cl.viewangles);
    sv_frame(dt, &cmd, running);
    cl.oldtime = cl.time;
    cl_parse(&sv.out);
    if (!sv.active) return;
    if (running && !sv.paused) cl.time += dt;
    cl_relink(true, false);
}

static void update_scene(float dt)
{
    float forward[3], right[3];
    float passed = (float)(cl.time - cl.oldtime);
    if (!cl_playing()) {
        snd_listener(view.origin, NULL, NULL, dt, 0);
        return;
    }
    cl_animate_lights();
    cl_update_effects((float)cl.time, passed > 0 ? passed : 0, cvar_value("sv_gravity"));
    view_place();
    view_fade(passed > 0 ? passed : 0);
    angle_vectors(view.angles, forward, right, NULL);
    snd_listener(view.origin, right, cl.world->leafs[bsp_leaf_at(cl.world, view.origin)].ambient, dt, cl.viewentity);
}

static bool has_arg(const char *flag);

/* The title bar shows how the level is going. */
static void update_title(void)
{
    static char shown[256];
    char title[256] = "quake.c", name[64];
    if (cl_playing()) {
        const char *s = cl.levelname;
        int i = 0, seconds = (int)(cl.intermission ? cl.completed_at : cl.time);
        /* level names may use the font's coloured upper half */
        for (; *s && i < (int)sizeof(name) - 1; s++) name[i++] = (*s & 127) < ' ' ? ' ' : (char)(*s & 127);
        name[i] = 0;
        snprintf(title, sizeof(title), "quake.c - %s - Monsters %d/%d - Secrets %d/%d - Time %d:%02d", name,
                 cl.stats[STAT_MONSTERS], cl.stats[STAT_TOTALMONSTERS], cl.stats[STAT_SECRETS],
                 cl.stats[STAT_TOTALSECRETS], seconds / 60, seconds % 60);
    }
    if (!strcmp(title, shown)) return;
    q_strlcpy(shown, title, sizeof(shown));
    plat_set_title(title);
}

static void pump_audio(void)
{
    static int16_t samples[2048 * 2];
    int need;
    if (!audio_open) return;
    need = AUDIO_RATE / 12 - plat_audio_queued();
    while (need > 0) {
        int n = need < 2048 ? need : 2048;
        snd_mix(samples, n);
        plat_audio_push(samples, n);
        need -= n;
    }
}

static void host_frame(float dt)
{
    bool want_capture;
    host.frametime = dt;
    check_video();
    if ((int)cvar_value("vid_vsync") != vsync_applied) {
        vsync_applied = (int)cvar_value("vid_vsync");
        plat_set_vsync(vsync_applied != 0);
    }
    plat_get_size(&host.width, &host.height);

    if (pending && pending_frames > 0) load_level();
    cbuf_flush();

    if (host.demo_playing) demo_frame(dt);
    else if (sv.active && !pending) server_frame(dt);
    autosave_frame(dt);
    update_scene(dt);
    update_title();
    if (!has_arg("-noupdate") && !has_arg("-frames")) update_frame();

    if (host.width >= 8 && host.height >= 8) {
        view_palette(palette_data, colormap_data, shades);
        host.render->begin_frame(host.width, host.height, shades);
        ui_draw_frame();
        host.render->end_frame();
        if (screenshot_wanted) save_screenshot();
        host.render->present();
    }
    if (pending) pending_frames++;

    want_capture = focused && host.dest == DEST_GAME && !host.demo_playing && cl_playing();
    if (want_capture != captured) plat_mouse_capture(captured = want_capture);
    pump_audio();
}

/* ---- start and stop ------------------------------------------------------- */

static const char *arg_value(const char *flag)
{
    int i;
    for (i = 1; i + 1 < argc_saved; i++)
        if (!strcmp(argv_saved[i], flag)) return argv_saved[i + 1];
    return NULL;
}

static bool has_arg(const char *flag)
{
    int i;
    for (i = 1; i < argc_saved; i++)
        if (!strcmp(argv_saved[i], flag)) return true;
    return false;
}

static uint8_t *required(const char *name, int minimum)
{
    int size;
    uint8_t *data = fs_load(name, &size);
    if (!data || size < minimum)
        sys_error("%s was not found.\n\nPut the game's pak0.pak (shareware), and pak1.pak if you own the full game, "
                  "in a folder called id1 next to the program, or point -basedir at the folder that holds id1.", name);
    return data;
}

static bool add_dir_if_present(const char *base, const char *name)
{
    char path[1100], probe[1200];
    static const char *probes[] = { "pak0.pak", "PAK0.PAK", "progs.dat", "config.cfg", "gfx.wad" };
    int i;
    snprintf(path, sizeof(path), "%s/%s", base, name);
    for (i = 0; i < COUNTOF(probes); i++) {
        FILE *f;
        snprintf(probe, sizeof(probe), "%s/%s", path, probes[i]);
        if ((f = fopen(probe, "rb")) != NULL) {
            fclose(f);
            fs_add_game_dir(path);
            return true;
        }
    }
    return false;
}

static void set_up_files(void)
{
    static const char *id1_names[] = { "id1", "Id1", "ID1" };
    char base[1024], user[1024], out[2100];
    const char *game = arg_value("-game"), *at = arg_value("-basedir");
    int i;
    bool found = false;

    q_strlcpy(base, at ? at : ".", sizeof(base));
    for (i = 0; i < 3 && !found; i++) found = add_dir_if_present(base, id1_names[i]);
    if (!found && !at) {    /* started from somewhere else: look beside the program */
        char *slash;
        q_strlcpy(base, argv_saved[0], sizeof(base));
        slash = strrchr(base, '/');
        if (!slash) slash = strrchr(base, '\\');
        if (slash) {
            *slash = 0;
            for (i = 0; i < 3 && !found; i++) found = add_dir_if_present(base, id1_names[i]);
        }
    }
    if (has_arg("-hipnotic")) add_dir_if_present(base, "hipnotic");
    if (has_arg("-rogue")) add_dir_if_present(base, "rogue");
    if (game && safe_name(game) && !add_dir_if_present(base, game)) {
        snprintf(out, sizeof(out), "%s/%s", base, game);
        fs_add_game_dir(out);
    }
    if (!game) game = has_arg("-rogue") ? "rogue" : has_arg("-hipnotic") ? "hipnotic" : "id1";
    if (plat_user_dir(user, sizeof(user))) {
        plat_make_dir(user);
        snprintf(out, sizeof(out), "%s/%s", user, game);
    } else {
        snprintf(out, sizeof(out), "%s/%s", base, game);
    }
    fs_set_write_dir(out);
}

static void host_init(void)
{
    const char *v;
    seed_random((uint32_t)(plat_time() * 1000));
    cmd_init();
    cvar_get("developer", "0", false);
    cvar_get("fps_max", "250", true);
    cvar_get("update_check", "1", true);
    cvar_get("autosave", "2", true);        /* minutes between them; 0 is off */
    /* where the touch buttons were moved to; empty for the usual places */
    cvar_get("touch_fire", "", true);
    cvar_get("touch_jump", "", true);
    cvar_get("touch_weapon", "", true);
    cvar_get("touch_menu", "", true);
    cvar_get("touch_stick", "", true);
    cvar_get("vid_vsync", "0", true);
    cvar_get("r_smooth", "1", true);
    cvar_get("r_smoothlight", "1", true);
#if defined(__APPLE__)
    cvar_get("vid_renderer", "metal", true);
#elif defined(__ANDROID__)
    cvar_get("vid_renderer", "gl", true);
#else
    cvar_get("vid_renderer", "software", true);
#endif
    cvar_get("vid_width", "1280", true);
    cvar_get("vid_height", "720", true);
    cvar_get("vid_fullscreen", "0", true);
    con_init();
    set_up_files();
    palette_data = required("gfx/palette.lmp", 768);
    colormap_data = required("gfx/colormap.lmp", 16384);
    r_basepal = palette_data;
    free(required("progs.dat", 60));
    free(required("maps/start.bsp", 124));
    register_commands();
    input_init();
    input_default_binds();
    view_init();
    sv_init();
    ui_init();
    menu_init();
    audio_open = !has_arg("-nosound") && plat_audio_open(AUDIO_RATE);
    snd_init(audio_open ? AUDIO_RATE : 0);
    cvar_set("registered", fs_exists("gfx/pop.lmp") ? "1" : "0");
    cl_reset();
    view_reset();
    con_printf("%s %s: %s game data\n", ENGINE_NAME, ENGINE_VERSION,
               fs_exists("gfx/pop.lmp") ? "registered" : "shareware");
    host.dest = DEST_CONSOLE;
    initialised = true;

    if (fs_exists("quake.rc")) {
        cbuf_add("exec quake.rc\n");
    } else {
        cbuf_add("exec default.cfg\nexec config.cfg\nexec autoexec.cfg\nstuffcmds\n");
    }
    /* settings from the files must be in place before the window is made */
    cbuf_flush();
    if ((v = arg_value("-width")) != NULL) cvar_set("vid_width", v);
    if ((v = arg_value("-height")) != NULL) cvar_set("vid_height", v);
    if (has_arg("-window")) cvar_set("vid_fullscreen", "0");
    if (has_arg("-fullscreen")) cvar_set("vid_fullscreen", "1");
    if (has_arg("-gl")) cvar_set("vid_renderer", "gl");
    if (has_arg("-metal")) cvar_set("vid_renderer", "metal");
    if (has_arg("-soft")) cvar_set("vid_renderer", "software");
    check_video();
}

int quake_main(int argc, char **argv)
{
    double last;
    long frames = 0, limit;
    bool fixed;
    const char *shot, *v;

    argc_saved = argc;
    argv_saved = argv;
    if (has_arg("-version")) {
        printf("%s %s\n", ENGINE_NAME, ENGINE_VERSION);
        return 0;
    }
    if (!plat_init(argc, argv)) {
        fprintf(stderr, "%s: couldn't start the platform layer\n", ENGINE_NAME);
        return 1;
    }
    setlocale(LC_NUMERIC, "C");
    in_frame = false;
    host_init();

    /* for scripted runs: stop after so many frames, each exactly 1/72 s */
    limit = (v = arg_value("-frames")) != NULL ? atol(v) : 0;
    fixed = limit > 0;
    shot = arg_value("-screenshot");

    last = plat_time();
    while (!host.quit) {
        double now = plat_time(), dt = now - last;
        float maxfps = cvar_value("fps_max");
        maxfps = maxfps <= 0 ? 1000 : clampf(maxfps, 30, 1000);
        if (!fixed && !demo.timing && dt < 1.0 / maxfps) {
            if (1.0 / maxfps - dt > 0.002) plat_sleep(1);
            continue;
        }
        last = now;
        host.realtime = fixed ? host.realtime + 1.0 / 72 : now;
        if (dt > 0) host.fps = host.fps * 0.95f + (float)(1.0 / dt) * 0.05f;

        in_frame = true;
        if (setjmp(abort_frame)) {
            disconnect();
            demo_next = -1;
            cbuf_clear();
            host.dest = DEST_CONSOLE;
        } else {
            poll_events();
            if (shot && frames == limit - 1) {
                q_strlcpy(screenshot_name, shot, sizeof(screenshot_name));
                screenshot_wanted = true;
            }
            host_frame(fixed ? 1.0f / 72 : clampf((float)dt, 0.001f, 0.1f));
        }
        in_frame = false;
        if (limit && ++frames >= limit) break;
    }

    if (!fixed) write_config();
    disconnect();
    video_close();
    ui_shutdown();
    snd_shutdown();
    fs_shutdown();
    free(palette_data);
    free(colormap_data);
    plat_shutdown();
    return 0;
}
