/* The 2D layer and screen layout: pictures and text, the status bar, the
 * intermission screens and the order in which everything is drawn. */
#include <ctype.h>
#include "host.h"

ui_t ui = { 1, 320, 200 };

static pic_t *pics;
static uint8_t *wad;
static int wad_size;

static char center_text[1024];
static float center_start;

/* ---- pictures ------------------------------------------------------------- */

static pic_t *add_pic(const char *name, int w, int h, const uint8_t *data)
{
    pic_t *p = xcalloc(1, sizeof(*p));
    q_strlcpy(p->name, name, sizeof(p->name));
    p->width = w;
    p->height = h;
    if (data) {
        p->pixels = xmalloc((size_t)w * (size_t)h);
        memcpy(p->pixels, data, (size_t)w * (size_t)h);
    }
    p->next = pics;
    pics = p;
    return p;
}

static pic_t *lmp_pic(const char *name, const uint8_t *d, int size)
{
    int w, h;
    if (size < 8) return NULL;
    w = get_i32(d);
    h = get_i32(d + 4);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || (long)w * h > size - 8) return NULL;
    return add_pic(name, w, h, d + 8);
}

static pic_t *wad_pic(const char *name)
{
    int count, table, i;
    if (!wad) return NULL;
    count = get_i32(wad + 4);
    table = get_i32(wad + 8);
    if (table < 0 || table > wad_size || count < 0 || count > (wad_size - table) / 32) return NULL;
    for (i = 0; i < count; i++) {
        const uint8_t *e = wad + table + i * 32;
        char lump[17];
        int at = get_i32(e), size = get_i32(e + 4);
        memcpy(lump, e + 16, 16);
        lump[16] = 0;
        if (q_strcasecmp(lump, name)) continue;
        if (at < 0 || size < 0 || at > wad_size - size) return NULL;
        /* the font is bare pixels; everything else carries its size */
        if (!q_strcasecmp(name, "conchars")) return size >= 128 * 128 ? add_pic(name, 128, 128, wad + at) : NULL;
        return lmp_pic(name, wad + at, size);
    }
    return NULL;
}

pic_t *ui_pic(const char *name)
{
    pic_t *p;
    for (p = pics; p; p = p->next)
        if (!strcmp(p->name, name)) return p->pixels ? p : NULL;
    if (strchr(name, '/')) {
        int size;
        uint8_t *d = fs_load(name, &size);
        p = d ? lmp_pic(name, d, size) : NULL;
        free(d);
    } else {
        p = wad_pic(name);
    }
    if (!p) add_pic(name, 0, 0, NULL);      /* remember that it is missing */
    return p;
}

void ui_init(void)
{
    wad = fs_load("gfx.wad", &wad_size);
    if (!wad || wad_size < 12 || memcmp(wad, "WAD2", 4)) sys_error("gfx.wad is missing or damaged");
    cvar_get("fov", "90", true);
    cvar_get("r_pixelsize", "0", true);
    cvar_get("scr_hudscale", "0", true);
    cvar_get("crosshair", "0", true);
    cvar_get("r_drawviewmodel", "1", true);
    cvar_get("showfps", "0", true);
    cvar_get("scr_hudstyle", "1", true);     /* 1 modern, 0 classic */
}

void ui_free_textures(void)
{
    pic_t *p;
    for (p = pics; p; p = p->next) host.render->free_pic(p);
}

void ui_shutdown(void)
{
    pic_t *p = pics, *next;
    for (; p; p = next) {
        next = p->next;
        free(p->pixels);
        free(p);
    }
    pics = NULL;
    free(wad);
    wad = NULL;
}

void ui_begin(void)
{
    int scale = (int)cvar_value("scr_hudscale");
    int fit = host.width / 320 < host.height / 240 ? host.width / 320 : host.height / 240;
    if (scale < 1) scale = fit;
    if (scale > host.width / 320) scale = host.width / 320;
    ui.scale = scale > 1 ? scale : 1;
    ui.width = (host.width + ui.scale - 1) / ui.scale;
    ui.height = (host.height + ui.scale - 1) / ui.scale;
}

/* ---- primitives ----------------------------------------------------------- */

static void blit(pic_t *p, int sx, int sy, int sw, int sh, int x, int y, int w, int h, int key)
{
    int s = ui.scale;
    host.render->blit(p, sx, sy, sw, sh, x * s, y * s, w * s, h * s, key);
}

void ui_draw_pic(int x, int y, const char *name)
{
    pic_t *p = ui_pic(name);
    if (p) blit(p, 0, 0, p->width, p->height, x, y, p->width, p->height, 255);
}

void ui_draw_opaque(int x, int y, const char *name)
{
    pic_t *p = ui_pic(name);
    if (p) blit(p, 0, 0, p->width, p->height, x, y, p->width, p->height, -1);
}

void ui_draw_char(int x, int y, int ch)
{
    pic_t *font = ui_pic("conchars");
    ch &= 255;
    if (!font || (ch & 127) == 32) return;
    blit(font, (ch & 15) * 8, (ch >> 4) * 8, 8, 8, x, y, 8, 8, 0);
}

void ui_draw_string(int x, int y, const char *s)
{
    for (; *s; s++, x += 8) ui_draw_char(x, y, (unsigned char)*s);
}

void ui_draw_alt(int x, int y, const char *s)
{
    for (; *s; s++, x += 8) ui_draw_char(x, y, (unsigned char)*s | 128);
}

void ui_fill(int x, int y, int w, int h, int color)
{
    host.render->fill(x * ui.scale, y * ui.scale, w * ui.scale, h * ui.scale, color);
}

/* repeats a picture, aligned to the screen so that separate areas join up */
void ui_tile(int x, int y, int w, int h, const char *name)
{
    pic_t *p = ui_pic(name);
    int tx, ty;
    if (!p || w <= 0 || h <= 0) return;
    for (ty = y - y % p->height; ty < y + h; ty += p->height)
        for (tx = x - x % p->width; tx < x + w; tx += p->width) {
            int x0 = tx > x ? tx : x, y0 = ty > y ? ty : y;
            int x1 = tx + p->width < x + w ? tx + p->width : x + w, y1 = ty + p->height < y + h ? ty + p->height : y + h;
            if (x1 > x0 && y1 > y0) blit(p, x0 - tx, y0 - ty, x1 - x0, y1 - y0, x0, y0, x1 - x0, y1 - y0, -1);
        }
}

void ui_stretch(int x, int y, int w, int h, const char *name)
{
    pic_t *p = ui_pic(name);
    if (p) blit(p, 0, 0, p->width, p->height, x, y, w, h, -1);
}

/* ---- centred messages ----------------------------------------------------- */

void ui_center_print(const char *text)
{
    q_strlcpy(center_text, text, sizeof(center_text));
    center_start = (float)cl.time;
}

void ui_clear_center_print(void) { center_text[0] = 0; }

static void draw_center_print(void)
{
    bool story = cl.intermission > 1;
    const char *s = center_text;
    int lines = 1, y, budget = 100000;
    if (!*s) return;
    if (!story && (cl.time - center_start > 2 || cl.time < center_start)) return;
    if (story) budget = (int)((cl.time - center_start) * 8);
    for (; *s; s++) lines += *s == '\n';
    y = lines <= 4 ? (int)((float)ui.height * 0.35f) : 48;
    for (s = center_text; *s && budget > 0; y += 8) {
        int n = 0, i, x;
        while (s[n] && s[n] != '\n' && n < 40) n++;
        x = (ui.width - n * 8) / 2;
        for (i = 0; i < n && budget > 0; i++, budget--) ui_draw_char(x + i * 8, y, (unsigned char)s[i]);
        s += n;
        if (*s == '\n') s++;
    }
}

/* ---- status bar ----------------------------------------------------------- */

static void big_number(int x, int y, int value, int digits, bool red)
{
    char text[16], name[16];
    const char *s = text;
    int len;
    snprintf(text, sizeof(text), "%d", value);
    len = (int)strlen(text);
    if (len > digits) {
        s += len - digits;
        len = digits;
    }
    x += (digits - len) * 24;
    for (; *s; s++, x += 24) {
        if (*s == '-') snprintf(name, sizeof(name), "%snum_minus", red ? "a" : "");
        else snprintf(name, sizeof(name), "%snum_%c", red ? "a" : "", *s);
        ui_draw_pic(x, y, name);
    }
}

static void weapon_icons(int x, int y)
{
    static const char *names[7] = { "shotgun", "sshotgun", "nailgun", "snailgun", "rlaunch", "srlaunch", "lightng" };
    int i;
    for (i = 0; i < 7; i++) {
        char name[24];
        float since;
        if (!(cl.items & 1 << i)) continue;
        since = (float)cl.time - cl.item_time[i];
        if (cl.item_time[i] && since >= 0 && since < 1)
            snprintf(name, sizeof(name), "inva%d_%s", (int)floorf(since * 10) % 5 + 1, names[i]);
        else
            snprintf(name, sizeof(name), "%s_%s", cl.stats[STAT_ACTIVEWEAPON] == 1 << i ? "inv2" : "inv", names[i]);
        ui_draw_pic(x + i * 24, y + 8, name);
    }
}

static void inventory(int x, int y)
{
    static const char *keys[6] = { "sb_key1", "sb_key2", "sb_invis", "sb_invuln", "sb_suit", "sb_quad" };
    static const char *sigils[4] = { "sb_sigil1", "sb_sigil2", "sb_sigil3", "sb_sigil4" };
    int i, k;
    ui_draw_pic(x, y, "ibar");
    weapon_icons(x, y);
    for (i = 0; i < 4; i++) {
        char count[8];
        int len;
        snprintf(count, sizeof(count), "%d", cl.stats[STAT_SHELLS + i]);
        len = (int)strlen(count);
        if (len > 3) len = 3;
        for (k = 0; k < len; k++) ui_draw_char(x + (6 * i + 1 + k + 3 - len) * 8 - 2, y, 18 + count[k] - '0');
    }
    for (i = 0; i < 6; i++)
        if (cl.items & 1 << (17 + i)) ui_draw_pic(x + 192 + i * 16, y + 8, keys[i]);
    for (i = 0; i < 4; i++)
        if ((uint32_t)cl.items & 1u << (28 + i)) ui_draw_pic(x + 288 + i * 8, y + 8, sigils[i]);
}

static const char *face_name(void)
{
    static char name[12];
    bool invis = (cl.items & IT_INVISIBILITY) != 0, invul = (cl.items & IT_INVULNERABILITY) != 0;
    int step;
    if (invis && invul) return "face_inv2";
    if (cl.items & IT_QUAD) return "face_quad";
    if (invis) return "face_invis";
    if (invul) return "face_invul2";
    step = clampi(cl.stats[STAT_HEALTH] / 20, 0, 4);
    snprintf(name, sizeof(name), "%s%d", cl.time <= cl.pain_until ? "face_p" : "face", 5 - step);
    return name;
}

static void main_bar(int x, int y)
{
    ui_draw_pic(x, y, "sbar");
    if (cl.items & IT_INVULNERABILITY) {
        big_number(x + 24, y, 666, 3, true);
        ui_draw_pic(x, y, "disc");
    } else {
        big_number(x + 24, y, cl.stats[STAT_ARMOR], 3, cl.stats[STAT_ARMOR] <= 25);
        if (cl.items & IT_ARMOR3) ui_draw_pic(x, y, "sb_armor3");
        else if (cl.items & IT_ARMOR2) ui_draw_pic(x, y, "sb_armor2");
        else if (cl.items & IT_ARMOR1) ui_draw_pic(x, y, "sb_armor1");
    }
    ui_draw_pic(x + 112, y, face_name());
    big_number(x + 136, y, cl.stats[STAT_HEALTH], 3, cl.stats[STAT_HEALTH] <= 25);
    if (cl.items & IT_SHELLS) ui_draw_pic(x + 224, y, "sb_shells");
    else if (cl.items & IT_NAILS) ui_draw_pic(x + 224, y, "sb_nails");
    else if (cl.items & IT_ROCKETS) ui_draw_pic(x + 224, y, "sb_rocket");
    else if (cl.items & IT_CELLS) ui_draw_pic(x + 224, y, "sb_cells");
    big_number(x + 248, y, cl.stats[STAT_AMMO], 3, cl.stats[STAT_AMMO] <= 10);
}

static void tally(int x, int y)
{
    char line[64];
    int t = (int)cl.time, len;
    ui_draw_pic(x, y, "scorebar");
    snprintf(line, sizeof(line), "Monsters:%3d /%3d", cl.stats[STAT_MONSTERS], cl.stats[STAT_TOTALMONSTERS]);
    ui_draw_string(x + 8, y + 4, line);
    snprintf(line, sizeof(line), "Secrets :%3d /%3d", cl.stats[STAT_SECRETS], cl.stats[STAT_TOTALSECRETS]);
    ui_draw_string(x + 8, y + 12, line);
    snprintf(line, sizeof(line), "Time :%3d:%02d", t / 60, t % 60);
    ui_draw_string(x + 184, y + 4, line);
    len = (int)strlen(cl.levelname);
    ui_draw_string(x + 232 - len * 4, y + 12, cl.levelname);
}

/* `lines` is how much of the bar shows: 48, 24 or 0 */
static void status_bar(int lines, bool scores)
{
    int x = (ui.width - 320) / 2, y = ui.height - 24;
    if (scores || cl.stats[STAT_HEALTH] <= 0) {
        ui_tile(0, y, ui.width, 24, "backtile");
        tally(x, y);
        return;
    }
    if (!lines) return;
    ui_tile(0, ui.height - lines, x, lines, "backtile");
    ui_tile(x + 320, ui.height - lines, ui.width - x - 320, lines, "backtile");
    if (lines > 24) inventory(x, y - 24);
    main_bar(x, y);
}

static void intermission(void)
{
    int x = (ui.width - 320) / 2, y = (ui.height - 200) / 2, t = (int)cl.completed_at, s;
    if (cl.intermission == 2) {
        pic_t *p = ui_pic("gfx/finale.lmp");
        if (p) ui_draw_pic((ui.width - p->width) / 2, y + 16, "gfx/finale.lmp");
        return;
    }
    if (cl.intermission != 1) return;
    ui_draw_pic(x + 64, y + 24, "gfx/complete.lmp");
    ui_draw_pic(x, y + 56, "gfx/inter.lmp");
    s = t % 60;
    big_number(x + 160, y + 64, t / 60, 3, false);
    ui_draw_pic(x + 234, y + 64, "num_colon");
    big_number(x + 246, y + 64, s / 10, 1, false);
    big_number(x + 266, y + 64, s % 10, 1, false);
    big_number(x + 160, y + 104, cl.stats[STAT_SECRETS], 3, false);
    ui_draw_pic(x + 232, y + 104, "num_slash");
    big_number(x + 240, y + 104, cl.stats[STAT_TOTALSECRETS], 3, false);
    big_number(x + 160, y + 144, cl.stats[STAT_MONSTERS], 3, false);
    ui_draw_pic(x + 232, y + 144, "num_slash");
    big_number(x + 240, y + 144, cl.stats[STAT_TOTALMONSTERS], 3, false);
}

/* ---- the modern status display -------------------------------------------- */

static void number_at(int x, int y, int value, bool red, bool right_aligned)
{
    char text[16];
    int digits = snprintf(text, sizeof(text), "%d", value);
    if (digits > 3) digits = 3;
    big_number(right_aligned ? x - digits * 24 : x, y, value, digits, red);
}

/* Only the essentials, in the corners, drawn over a full-height view. */
static void modern_hud(void)
{
    static const char *extras[10] = { "sb_key1", "sb_key2", "sb_invis", "sb_invuln", "sb_suit", "sb_quad",
                                      "sb_sigil1", "sb_sigil2", "sb_sigil3", "sb_sigil4" };
    static int weapon;
    static double changed;
    ui_t old = ui;
    int scale = (int)cvar_value("scr_hudscale"), y, x, i, armor = cl.stats[STAT_ARMOR];
    bool invul = (cl.items & IT_INVULNERABILITY) != 0;
    const char *icon = NULL;

    /* smaller than the menus, so that it stays out of the way */
    if (scale < 1) scale = (host.height + 240) / 480;
    ui.scale = scale > 1 ? scale : 1;
    ui.width = host.width / ui.scale;
    ui.height = host.height / ui.scale;
    y = ui.height - 32;

    ui_draw_pic(12, y, face_name());
    number_at(44, y, cl.stats[STAT_HEALTH], cl.stats[STAT_HEALTH] <= 25, false);
    if (armor > 0 || invul) {
        if (invul) ui_draw_pic(12, y - 28, "disc");
        else if (cl.items & IT_ARMOR3) ui_draw_pic(12, y - 28, "sb_armor3");
        else if (cl.items & IT_ARMOR2) ui_draw_pic(12, y - 28, "sb_armor2");
        else if (cl.items & IT_ARMOR1) ui_draw_pic(12, y - 28, "sb_armor1");
        number_at(44, y - 28, invul ? 666 : armor, invul || armor <= 25, false);
    }

    if (cl.items & IT_SHELLS) icon = "sb_shells";
    else if (cl.items & IT_NAILS) icon = "sb_nails";
    else if (cl.items & IT_ROCKETS) icon = "sb_rocket";
    else if (cl.items & IT_CELLS) icon = "sb_cells";
    if (icon) {
        ui_draw_pic(ui.width - 36, y, icon);
        number_at(ui.width - 44, y, cl.stats[STAT_AMMO], cl.stats[STAT_AMMO] <= 10, true);
    }

    /* keys, powerups and runes, only the ones held */
    x = ui.width - 28;
    for (i = 0; i < 10; i++) {
        int bit = i < 6 ? 17 + i : 28 + i - 6;
        if (!((uint32_t)cl.items & 1u << bit)) continue;
        ui_draw_pic(x, y - 24, extras[i]);
        x -= i < 6 ? 18 : 10;
    }

    /* the weapons appear for a moment after switching */
    if (cl.stats[STAT_ACTIVEWEAPON] != weapon) {
        weapon = cl.stats[STAT_ACTIVEWEAPON];
        changed = host.realtime;
    }
    if (host.realtime - changed < 1.5) weapon_icons((ui.width - 168) / 2, ui.height - 32);
    ui = old;
}

/* ---- the whole screen ----------------------------------------------------- */

static void draw_game(void)
{
    int size = cl.intermission ? 120 : clampi((int)cvar_value("viewsize"), 30, 120);
    bool modern = cvar_value("scr_hudstyle") != 0;
    int bar = modern || size >= 120 ? 0 : size >= 110 ? 24 : 48;
    int area = host.height - bar * ui.scale;
    float share = (float)(size < 100 ? size : 100) / 100;
    int pixel = (int)cvar_value("r_pixelsize");
    refdef_t rd;

    memset(&rd, 0, sizeof(rd));
    rd.width = (int)((float)host.width * share);
    rd.height = (int)((float)area * share);
    rd.x = (host.width - rd.width) / 2;
    rd.y = (area - rd.height) / 2;
    copy3(rd.origin, view.origin);
    copy3(rd.angles, view.angles);
    rd.fov = cvar_value("fov");
    /* automatic: full detail on a monitor; about 540 lines on a phone, which has
     * small pixels and a slower processor */
    if (pixel < 1) pixel = touch_active() ? (host.height + 270) / 540 : (host.height + 600) / 1200;
    rd.pixel_size = clampi(pixel, 1, 8);
    rd.time = cl.time;
    rd.underwater = cl.world->leafs[bsp_leaf_at(cl.world, view.origin)].contents <= CONTENTS_WATER;
    rd.draw_gun = cvar_value("r_drawviewmodel") && !cl.intermission && cl.stats[STAT_HEALTH] > 0 &&
                  !(cl.items & IT_INVISIBILITY) && rd.fov <= 110;

    if (rd.width < host.width) {    /* border around a shrunken view */
        int s = ui.scale, h = ui.height - bar;
        int left = rd.x / s + 1, right = (rd.x + rd.width) / s, top = rd.y / s + 1, bottom = (rd.y + rd.height) / s;
        ui_tile(0, 0, ui.width, top, "backtile");
        ui_tile(0, bottom, ui.width, h - bottom, "backtile");
        ui_tile(0, top, left, bottom - top, "backtile");
        ui_tile(right, top, ui.width - right, bottom - top, "backtile");
    }
    host.render->render_view(&rd);

    if (cvar_value("crosshair") && !cl.intermission)
        ui_draw_char((rd.x + rd.width / 2) / ui.scale - 4, (rd.y + rd.height / 2) / ui.scale - 4, '+');
    if (cl.intermission) intermission();
    else if (modern && !input_showscores() && cl.stats[STAT_HEALTH] > 0) {
        if (size < 120) modern_hud();
    } else status_bar(bar, input_showscores());
    draw_center_print();
}

static void centered_pic(const char *name)
{
    pic_t *p = ui_pic(name);
    if (p) ui_draw_pic((ui.width - p->width) / 2, (ui.height - 48 - p->height) / 2, name);
}

void ui_draw_frame(void)
{
    bool playing = cl_playing();
    ui_begin();
    if (!playing && host.dest != DEST_CONSOLE) ui_stretch(0, 0, ui.width, ui.height, "gfx/conback.lmp");
    /* behind the menu only the scene darkens; the HUD and menu stay bright */
    if (host.dest == DEST_MENU) host.render->dim(0, 0, host.width, host.height);
    if (playing) draw_game();

    if (host.dest == DEST_CONSOLE) con_draw(playing ? ui.height / 2 : ui.height);
    else {
        if (playing && host.dest == DEST_GAME) con_draw_notify();
        if (playing && cl.paused) centered_pic("gfx/pause.lmp");
    }
    if (host.dest == DEST_MENU) menu_draw();
    if (host.loading) centered_pic("gfx/loading.lmp");
    touch_draw();
    update_draw();
    if (cvar_value("showfps")) {
        int corner = (int)cvar_value("showfps");    /* 1 2 top, 3 4 bottom */
        char text[32];
        snprintf(text, sizeof(text), "%.0f fps", (double)host.fps);
        ui_draw_string(corner == 2 || corner == 4 ? ui.width - (int)strlen(text) * 8 - 8 : 8,
                       corner >= 3 ? ui.height - 80 : 2, text);
    }
}
