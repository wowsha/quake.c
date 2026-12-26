/* The menus. */
#include "host.h"

enum { M_NONE, M_MAIN, M_SINGLE, M_LOAD, M_SAVE, M_MULTI, M_OPTIONS, M_KEYS, M_VIDEO, M_HELP, M_QUIT, M_CONFIRM, M_TOUCH };

#ifdef __ANDROID__
#define GL_NAME "OpenGL ES"
#else
#define GL_NAME "OpenGL"
#endif

static int page, cursor[16], help_page, grabbing;
static int mouse_at, mouse_row = -1, dragging = -1;
static char slot_titles[SAVE_SLOTS + 1][48];      /* the last is the autosave */

typedef struct {
    const char *label, *cvar;
    enum { O_COMMAND, O_SLIDER, O_TOGGLE, O_CHOICE } kind;
    float min, max, step;
    const char *command;
    enum { ON_ANY, ON_KEYS, ON_TOUCH } on;     /* which kind of controls it is for */
} option_t;

static const option_t options[] = {
    { "Customize controls", NULL, O_COMMAND, 0, 0, 0, "menu_keys", ON_KEYS },
    { "Touch controls", NULL, O_COMMAND, 0, 0, 0, "menu_touch", ON_TOUCH },
    { "Open the console", NULL, O_COMMAND, 0, 0, 0, "toggleconsole", ON_ANY },
    { "Reset to defaults", NULL, O_COMMAND, 0, 0, 0, "resetconfig", ON_ANY },
    { "Screen size", "viewsize", O_SLIDER, 30, 120, 10, NULL, ON_ANY },
    { "Brightness", "gamma", O_SLIDER, 1, 0.5f, -0.05f, NULL, ON_ANY },
    { "Mouse speed", "sensitivity", O_SLIDER, 1, 11, 0.5f, NULL, ON_KEYS },
    { "Look speed", "sensitivity", O_SLIDER, 1, 11, 0.5f, NULL, ON_TOUCH },
    { "Sound volume", "volume", O_SLIDER, 0, 1, 0.1f, NULL, ON_ANY },
    { "Field of view", "fov", O_SLIDER, 70, 120, 5, NULL, ON_ANY },
    { "Always run", "cl_alwaysrun", O_TOGGLE, 0, 1, 1, NULL, ON_ANY },
    { "Mouse look", "freelook", O_TOGGLE, 0, 1, 1, NULL, ON_KEYS },
    { "Invert mouse", "m_pitch", O_CHOICE, 0, 0, 0, NULL, ON_KEYS },
    { "Invert look", "m_pitch", O_CHOICE, 0, 0, 0, NULL, ON_TOUCH },
    { "Lookspring", "lookspring", O_TOGGLE, 0, 1, 1, NULL, ON_KEYS },
    { "Lookstrafe", "lookstrafe", O_TOGGLE, 0, 1, 1, NULL, ON_KEYS },
    { "Autosave", "autosave", O_CHOICE, 0, 0, 0, NULL, ON_ANY },
    { "HUD style", "scr_hudstyle", O_CHOICE, 0, 0, 0, NULL, ON_ANY },
    { "Crosshair", "crosshair", O_TOGGLE, 0, 1, 1, NULL, ON_ANY },
    { "Renderer", "vid_renderer", O_CHOICE, 0, 0, 0, NULL, ON_ANY },
    { "Full screen", "vid_fullscreen", O_TOGGLE, 0, 1, 1, NULL, ON_KEYS },
    { "Max frame rate", "fps_max", O_CHOICE, 0, 0, 0, NULL, ON_ANY },
    { "Vertical sync", "vid_vsync", O_TOGGLE, 0, 1, 1, NULL, ON_ANY },
    { "Lighting", "r_smoothlight", O_CHOICE, 0, 0, 0, NULL, ON_ANY },
    { "Smooth animation", "r_smooth", O_TOGGLE, 0, 1, 1, NULL, ON_ANY },
    { "FPS counter", "showfps", O_CHOICE, 0, 0, 0, NULL, ON_ANY },
    { "Pixel size", "r_pixelsize", O_SLIDER, 0, 6, 1, NULL, ON_ANY },
#ifndef __ANDROID__     /* there the launcher asks, and has the switch */
    { "Check for updates", "update_check", O_TOGGLE, 0, 1, 1, NULL, ON_ANY },
#endif
};

/* the options for the controls in use */
static int shown[COUNTOF(options)], num_shown;

static void list_options(void)
{
    int i, skip = touch_active() ? ON_KEYS : ON_TOUCH;
    for (i = num_shown = 0; i < COUNTOF(options); i++)
        if ((int)options[i].on != skip) shown[num_shown++] = i;
}

static const struct { const char *command, *label; } actions[] = {
    { "+attack", "Fire" }, { "impulse 10", "Next weapon" }, { "impulse 12", "Previous weapon" },
    { "+jump", "Jump or swim up" }, { "+forward", "Walk forward" }, { "+back", "Backpedal" },
    { "+moveleft", "Step left" }, { "+moveright", "Step right" }, { "+speed", "Walk" },
    { "+left", "Turn left" }, { "+right", "Turn right" }, { "+lookup", "Look up" }, { "+lookdown", "Look down" },
    { "centerview", "Level the view" }, { "+moveup", "Swim up" }, { "+movedown", "Swim down" },
    { "+showscores", "Show progress" },
};

static void sound(const char *name) { snd_local(name); }

bool menu_grabbing_key(void) { return grabbing != 0; }

static void set_page(int p)
{
    int i;
    page = p;
    grabbing = 0;
    if (p == M_LOAD || p == M_SAVE)
        for (i = 0; i <= SAVE_SLOTS; i++)
            if (!host_save_title(i, slot_titles[i], sizeof(slot_titles[i])))
                q_strlcpy(slot_titles[i], i < SAVE_SLOTS ? "--- UNUSED SLOT ---" : "--- NO AUTOSAVE YET ---",
                          sizeof(slot_titles[i]));
    if (p == M_OPTIONS) {
        list_options();
        if (cursor[p] >= num_shown) cursor[p] = 0;
    }
}

static void enter(int p)
{
    sound("misc/menu2.wav");
    set_page(p);
}

void menu_open(const char *name)
{
    static const struct { const char *name; int page; } pages[] = {
        { "main", M_MAIN }, { "singleplayer", M_SINGLE }, { "load", M_LOAD }, { "save", M_SAVE },
        { "multiplayer", M_MULTI }, { "options", M_OPTIONS }, { "keys", M_KEYS }, { "video", M_VIDEO },
        { "quit", M_QUIT }, { "help", M_HELP }, { "touch", M_TOUCH },
    };
    int i, p = M_MAIN;
    for (i = 0; i < COUNTOF(pages); i++)
        if (!strcmp(name, pages[i].name)) p = pages[i].page;
    if (p == M_SAVE && !host_can_save()) return;
    if (p == M_VIDEO) p = M_OPTIONS;
    if (p == M_HELP) help_page = 0;
    input_clear();
    host.dest = DEST_MENU;
    enter(p);
}

void menu_close(void)
{
    host.dest = DEST_GAME;
    page = M_NONE;
    grabbing = 0;
}

void menu_toggle(void)
{
    if (host.dest == DEST_MENU) menu_close();
    else menu_open("main");
}

bool menu_editing_touch(void) { return host.dest == DEST_MENU && page == M_TOUCH; }

bool menu_asking(void) { return host.dest == DEST_MENU && (page == M_QUIT || page == M_CONFIRM); }

static int item_count(void)
{
    switch (page) {
    case M_MAIN: return 5;
    case M_SINGLE: return 3;
    case M_LOAD: return SAVE_SLOTS + 1;     /* and the autosave */
    case M_SAVE: return SAVE_SLOTS;
    case M_OPTIONS: return num_shown;
    case M_KEYS: return COUNTOF(actions);
    default: return 0;
    }
}

static const int frame_rates[] = { 60, 72, 120, 144, 165, 250, 500, 0 };

static void adjust(const option_t *o, int dir)
{
    float v;
    if (o->kind == O_COMMAND) return;
    sound("misc/menu3.wav");
    if (!strcmp(o->cvar, "m_pitch")) {
        cvar_setf("m_pitch", -cvar_value("m_pitch"));
        return;
    }
    if (!strcmp(o->cvar, "vid_renderer")) {
        const char *now = cvar_string("vid_renderer");
#ifdef __APPLE__
        cvar_set("vid_renderer", !strcmp(now, "software") ? "metal" : !strcmp(now, "metal") ? "gl" : "software");
#else
        cvar_set("vid_renderer", strcmp(now, "gl") ? "gl" : "software");
#endif
        return;
    }
    if (!strcmp(o->cvar, "scr_hudstyle") || !strcmp(o->cvar, "r_smoothlight")) {
        cvar_setf(o->cvar, cvar_value(o->cvar) ? 0 : 1);
        return;
    }
    if (!strcmp(o->cvar, "autosave")) {
        static const int minutes[] = { 0, 1, 2, 5, 10 };
        int i, at = 2;
        for (i = 0; i < 5; i++)
            if (minutes[i] == (int)cvar_value("autosave")) at = i;
        cvar_setf(o->cvar, (float)minutes[(at + dir + 5) % 5]);
        return;
    }
    if (!strcmp(o->cvar, "showfps")) {
        cvar_setf(o->cvar, (float)(((int)cvar_value(o->cvar) + dir + 5) % 5));
        return;
    }
    if (!strcmp(o->cvar, "fps_max")) {
        int i, n = COUNTOF(frame_rates), at = 5;
        for (i = 0; i < n; i++)
            if (frame_rates[i] == (int)cvar_value("fps_max")) at = i;
        cvar_setf(o->cvar, (float)frame_rates[(at + dir + n) % n]);
        return;
    }
    v = cvar_value(o->cvar);
    if (o->kind == O_TOGGLE) v = !v;
    else {
        float lo = o->min < o->max ? o->min : o->max, hi = o->min < o->max ? o->max : o->min;
        v = clampf(v + (float)dir * o->step, lo, hi);
    }
    cvar_setf(o->cvar, v);
}

static bool is_bar(const option_t *o) { return o->kind == O_SLIDER && strcmp(o->cvar, "r_pixelsize"); }

/* sets a slider to where the mouse is along its bar */
static void slide_to(const option_t *o, int x)
{
    float f = clampf((float)(x - ((ui.width - 320) / 2 + 224)) / 72, 0, 1);
    float v = o->min + floorf(f * (o->max - o->min) / o->step + 0.5f) * o->step;
    if (fabsf(v - cvar_value(o->cvar)) < 0.001f) return;
    cvar_setf(o->cvar, v);
    sound("misc/menu3.wav");
}

static void select_item(void)
{
    int at = cursor[page];
    char line[64];
    switch (page) {
    case M_MAIN:
        if (at == 0) enter(M_SINGLE);
        else if (at == 1) enter(M_MULTI);
        else if (at == 2) enter(M_OPTIONS);
        else if (at == 3) menu_open("help");
        else enter(M_QUIT);
        break;
    case M_SINGLE:
        if (at == 0) {
            if (host_ingame()) enter(M_CONFIRM);
            else {
                menu_close();
                cbuf_add("disconnect\nmaxplayers 1\nmap start\n");
            }
        } else if (at == 1) enter(M_LOAD);
        else if (host_can_save()) enter(M_SAVE);
        break;
    case M_LOAD:
    case M_SAVE:
        if (page == M_LOAD && !host_save_title(at, line, sizeof(line))) return;
        if (at == SAVE_SLOTS) q_strlcpy(line, "load auto\n", sizeof(line));
        else snprintf(line, sizeof(line), "%s s%d\n", page == M_LOAD ? "load" : "save", at);
        menu_close();
        cbuf_add(line);
        break;
    case M_OPTIONS: {
        const option_t *o = &options[shown[at]];
        if (o->kind == O_COMMAND) {
            if (strcmp(o->command, "resetconfig")) menu_close();
            if (!strcmp(o->command, "menu_keys")) menu_open("keys");
            else if (!strcmp(o->command, "menu_touch")) menu_open("touch");
            else {
                cbuf_add(o->command);
                cbuf_add("\n");
            }
        } else adjust(o, 1);
        break;
    }
    case M_KEYS: {
        int keys[2];
        if (input_keys_for(actions[at].command, keys, 2) == 2) input_unbind_command(actions[at].command);
        sound("misc/menu2.wav");
        grabbing = 1;
        break;
    }
    }
}

static void click_item(void)
{
    int at = cursor[page];
    if (mouse_row != at) return;        /* not on a row */
    if (page == M_OPTIONS && is_bar(&options[shown[at]])) {
        if (mouse_at >= (ui.width - 320) / 2 + 208) {
            dragging = shown[at];
            slide_to(&options[shown[at]], mouse_at);
        }
        return;
    }
    select_item();
}

static void back(void)
{
    if (page == M_MAIN) menu_close();
    else if (page == M_LOAD || page == M_SAVE || page == M_CONFIRM) enter(M_SINGLE);
    else if (page == M_KEYS || page == M_TOUCH) enter(M_OPTIONS);
    else enter(M_MAIN);
}

void menu_key(int key)
{
    int n = item_count();
    if (grabbing) {
        grabbing = 0;
        sound("misc/menu1.wav");
        if (key != K_ESCAPE && key != '`') input_bind(key, actions[cursor[M_KEYS]].command);
        return;
    }
    if (page == M_QUIT || page == M_CONFIRM) {
        if (key == 'y' || key == K_ENTER) {
            if (page == M_QUIT) cbuf_add("quit\n");
            else {
                menu_close();
                cbuf_add("disconnect\nmap start\n");
            }
        } else if (key == 'n' || key == K_ESCAPE || key == K_MOUSE2) back();
        return;
    }
    if (key == K_ESCAPE || key == K_MOUSE2) {
        back();
        return;
    }
    if (page == M_HELP) {
        if (key == K_RIGHTARROW || key == K_UPARROW || key == K_ENTER || key == K_MOUSE1) help_page = (help_page + 1) % 6;
        else if (key == K_LEFTARROW || key == K_DOWNARROW) help_page = (help_page + 5) % 6;
        else return;
        sound("misc/menu2.wav");
        return;
    }
    if (page == M_MULTI) {
        if (key == K_ENTER || key == K_MOUSE1) back();
        return;
    }
    if (!n) return;
    switch (key) {
    case K_UPARROW:
    case K_MWHEELUP:
        cursor[page] = (cursor[page] + n - 1) % n;
        sound("misc/menu1.wav");
        break;
    case K_DOWNARROW:
    case K_MWHEELDOWN:
        cursor[page] = (cursor[page] + 1) % n;
        sound("misc/menu1.wav");
        break;
    case K_LEFTARROW:
        if (page == M_OPTIONS) adjust(&options[shown[cursor[page]]], -1);
        break;
    case K_RIGHTARROW:
        if (page == M_OPTIONS) adjust(&options[shown[cursor[page]]], 1);
        break;
    case K_ENTER: select_item(); break;
    case K_MOUSE1: click_item(); break;
    case K_BACKSPACE:
    case K_DEL:
        if (page == M_KEYS) {
            sound("misc/menu2.wav");
            input_unbind_command(actions[cursor[page]].command);
        }
        break;
    }
}

/* rows of the current page: top of the first and their height */
static void layout(int *top, int *height)
{
    int y = (ui.height - 200) / 2;
    if (y < 0) y = 0;
    *height = 8;
    switch (page) {
    case M_MAIN:
    case M_SINGLE: *top = y + 32; *height = 20; break;
    case M_LOAD:
    case M_SAVE: *top = y + 32; break;
    case M_OPTIONS:     /* the list moves up in a window too short for it */
        *top = y + 10;
        if (*top > ui.height - num_shown * 8) *top = ui.height - num_shown * 8;
        break;
    case M_KEYS: *top = y + 48; break;
    default: *top = y;
    }
}

void menu_mouse(int x, int y, bool click)
{
    int top, height, row;
    mouse_at = x;
    if (grabbing || dragging >= 0) return;
    layout(&top, &height);
    row = y >= top ? (y - top) / height : -1;
    mouse_row = row >= 0 && row < item_count() ? row : -1;
    if (mouse_row >= 0) cursor[page] = mouse_row;
}

/* ---- drawing -------------------------------------------------------------- */

static void text_box(int x, int y, int cols, int rows)
{
    int i, j;
    ui_draw_pic(x, y, "gfx/box_tl.lmp");
    for (j = 0; j < rows; j++) ui_draw_pic(x, y + 8 + j * 8, "gfx/box_ml.lmp");
    ui_draw_pic(x, y + 8 + rows * 8, "gfx/box_bl.lmp");
    for (i = 0; i < cols; i += 2) {
        int cx = x + 8 + i * 8;
        ui_draw_pic(cx, y, "gfx/box_tm.lmp");
        for (j = 0; j < rows; j++) ui_draw_pic(cx, y + 8 + j * 8, j == 1 ? "gfx/box_mm2.lmp" : "gfx/box_mm.lmp");
        ui_draw_pic(cx, y + 8 + rows * 8, "gfx/box_bm.lmp");
    }
    ui_draw_pic(x + 8 + cols * 8, y, "gfx/box_tr.lmp");
    for (j = 0; j < rows; j++) ui_draw_pic(x + 8 + cols * 8, y + 8 + j * 8, "gfx/box_mr.lmp");
    ui_draw_pic(x + 8 + cols * 8, y + 8 + rows * 8, "gfx/box_br.lmp");
}

static void title(int y, const char *name)
{
    pic_t *p = ui_pic(name);
    if (p) ui_draw_pic((ui.width - p->width) / 2, y + 4, name);
}

static void arrow(int x, int y)
{
    ui_draw_char(x, y, 12 + ((int)(host.realtime * 4) & 1));
}

/* a page whose choices are baked into one picture, with a spinning cursor */
static void big_list(int x, int y, const char *heading, const char *art)
{
    char dot[32];
    ui_draw_pic(x + 16, y + 4, "gfx/qplaque.lmp");
    title(y, heading);
    ui_draw_pic(x + 72, y + 32, art);
    snprintf(dot, sizeof(dot), "gfx/menudot%d.lmp", (int)(host.realtime * 10) % 6 + 1);
    ui_draw_pic(x + 54, y + 32 + cursor[page] * 20, dot);
}

static void message(int y, const char *a, const char *b, const char *c)
{
    int x = (ui.width - 240) / 2;
    text_box(x, y + 60, 28, 6);
    ui_draw_string((ui.width - (int)strlen(a) * 8) / 2, y + 76, a);
    ui_draw_string((ui.width - (int)strlen(b) * 8) / 2, y + 88, b);
    ui_draw_string((ui.width - (int)strlen(c) * 8) / 2, y + 100, c);
}

static void draw_option(int x, int y, const option_t *o)
{
    char value[32] = "";
    int label_x = x + 200 - (int)strlen(o->label) * 8, i;
    ui_draw_string(label_x, y, o->label);
    if (o->kind == O_COMMAND) return;
    if (o->kind == O_SLIDER && strcmp(o->cvar, "r_pixelsize")) {
        float f = clampf((cvar_value(o->cvar) - o->min) / (o->max - o->min), 0, 1);
        ui_draw_char(x + 212, y, 128);
        for (i = 0; i < 10; i++) ui_draw_char(x + 220 + i * 8, y, 129);
        ui_draw_char(x + 300, y, 130);
        ui_draw_char(x + 220 + (int)floorf(f * 72 + 0.5f), y, 131);
        return;
    }
    if (!strcmp(o->cvar, "m_pitch")) q_strlcpy(value, cvar_value("m_pitch") < 0 ? "on" : "off", sizeof(value));
    else if (!strcmp(o->cvar, "scr_hudstyle"))
        q_strlcpy(value, cvar_value(o->cvar) ? "modern" : "classic", sizeof(value));
    else if (!strcmp(o->cvar, "r_smoothlight"))
        q_strlcpy(value, cvar_value(o->cvar) ? "smooth" : "classic", sizeof(value));
    else if (!strcmp(o->cvar, "vid_renderer"))
        q_strlcpy(value, !strcmp(cvar_string("vid_renderer"), "gl") ? GL_NAME :
                         !strcmp(cvar_string("vid_renderer"), "metal") ? "Metal" : "software", sizeof(value));
    else if (!strcmp(o->cvar, "fps_max")) {
        int v = (int)cvar_value("fps_max");
        if (v) snprintf(value, sizeof(value), "%d", v);
        else q_strlcpy(value, "no limit", sizeof(value));
    } else if (!strcmp(o->cvar, "autosave")) {
        int v = (int)cvar_value("autosave");
        if (v) snprintf(value, sizeof(value), "%d min", v);
        else q_strlcpy(value, "off", sizeof(value));
    } else if (!strcmp(o->cvar, "showfps")) {
        static const char *where[5] = { "off", "top left", "top right", "bottom left", "bottom right" };
        q_strlcpy(value, where[clampi((int)cvar_value("showfps"), 0, 4)], sizeof(value));
    } else if (!strcmp(o->cvar, "r_pixelsize")) {
        int v = (int)cvar_value("r_pixelsize");
        if (v) snprintf(value, sizeof(value), "%d", v);
        else q_strlcpy(value, "auto", sizeof(value));
    } else q_strlcpy(value, cvar_value(o->cvar) ? "on" : "off", sizeof(value));
    ui_draw_string(x + 220, y, value);
}

void menu_draw(void)
{
    int x = (ui.width - 320) / 2, y = (ui.height - 200) / 2, i, top, height;
    char name[64];
    if (y < 0) y = 0;
    if (dragging >= 0) {
        if (page == M_OPTIONS && input_held(K_MOUSE1)) slide_to(&options[dragging], mouse_at);
        else dragging = -1;
    }
    layout(&top, &height);
    switch (page) {
    case M_MAIN: big_list(x, y, "gfx/ttl_main.lmp", "gfx/mainmenu.lmp"); break;
    case M_SINGLE: big_list(x, y, "gfx/ttl_sgl.lmp", "gfx/sp_menu.lmp"); break;
    case M_LOAD:
    case M_SAVE:
        title(y, page == M_LOAD ? "gfx/p_load.lmp" : "gfx/p_save.lmp");
        for (i = 0; i < SAVE_SLOTS; i++) ui_draw_string(x + 16, top + i * 8, slot_titles[i]);
        if (page == M_LOAD) ui_draw_alt(x + 16, top + SAVE_SLOTS * 8, slot_titles[SAVE_SLOTS]);
        arrow(x + 8, top + cursor[page] * 8);
        break;
    case M_MULTI: message(y, "Network play is not", "part of this engine.", "Single player only."); break;
    case M_OPTIONS:
        if (top >= y + 8) ui_draw_string((ui.width - 56) / 2, y, "OPTIONS");
        for (i = 0; i < num_shown; i++) draw_option(x, top + i * 8, &options[shown[i]]);
        arrow(x + 208, top + cursor[page] * 8);
        break;
    case M_KEYS:
        title(y, "gfx/ttl_cstm.lmp");
        ui_draw_string(x + 8, y + 32, grabbing ? "Press a key or button for this action"
                                              : "Enter to change, backspace to clear");
        for (i = 0; i < COUNTOF(actions); i++) {
            int keys[2], n = input_keys_for(actions[i].command, keys, 2);
            ui_draw_string(x + 16, top + i * 8, actions[i].label);
            if (!n) ui_draw_string(x + 160, top + i * 8, "???");
            else {
                q_strlcpy(name, input_key_name(keys[0]), sizeof(name));
                if (n > 1) {
                    q_strlcat(name, " or ", sizeof(name));
                    q_strlcat(name, input_key_name(keys[1]), sizeof(name));
                }
                ui_draw_string(x + 160, top + i * 8, name);
            }
        }
        if (grabbing) ui_draw_char(x + 148, top + cursor[page] * 8, '=');
        else arrow(x + 148, top + cursor[page] * 8);
        break;
    case M_HELP:
        snprintf(name, sizeof(name), "gfx/help%d.lmp", help_page);
        ui_draw_opaque(x, y, name);
        break;
    case M_QUIT: message(y, "Are you sure you", "want to quit?", "(Y / N)"); break;
    case M_CONFIRM: message(y, "Start a new game?", "Unsaved progress is lost.", "(Y / N)"); break;
    }
}

static void cmd_menu(int argc, char **argv)
{
    if (!strcmp(argv[0], "help")) menu_open("help");
    else menu_open(argv[0] + 5);    /* after "menu_" */
}

static void cmd_togglemenu(int argc, char **argv) { menu_toggle(); }

void menu_init(void)
{
    static const char *names[] = { "menu_main", "menu_singleplayer", "menu_load", "menu_save", "menu_multiplayer",
                                   "menu_options", "menu_keys", "menu_video", "menu_quit", "help", "menu_touch" };
    int i;
    for (i = 0; i < COUNTOF(names); i++) cmd_add(names[i], cmd_menu);
    cmd_add("togglemenu", cmd_togglemenu);
}
