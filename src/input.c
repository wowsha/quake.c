/* Key bindings, held movement buttons and mouse look. */
#include <ctype.h>
#include "host.h"

enum {
    B_ATTACK, B_JUMP, B_FORWARD, B_BACK, B_LEFT, B_RIGHT, B_MOVELEFT, B_MOVERIGHT, B_MOVEUP, B_MOVEDOWN,
    B_LOOKUP, B_LOOKDOWN, B_SPEED, B_STRAFE, B_MLOOK, B_KLOOK, B_SHOWSCORES, B_USE, B_COUNT
};

static const char *button_names[B_COUNT] = {
    "attack", "jump", "forward", "back", "left", "right", "moveleft", "moveright", "moveup", "movedown",
    "lookup", "lookdown", "speed", "strafe", "mlook", "klook", "showscores", "use"
};

/* two keys may hold one button; it stays down until both are up */
typedef struct {
    int keys[2];
    bool down, pressed, released;
} button_t;

static button_t buttons[B_COUNT];
static char *binds[K_COUNT];
static bool keydown[K_COUNT];
static float mouse_x, mouse_y;
static int pending_impulse;

static const struct { const char *name; int key; } key_names[] = {
    { "TAB", K_TAB }, { "ENTER", K_ENTER }, { "ESCAPE", K_ESCAPE }, { "SPACE", K_SPACE },
    { "BACKSPACE", K_BACKSPACE }, { "UPARROW", K_UPARROW }, { "DOWNARROW", K_DOWNARROW },
    { "LEFTARROW", K_LEFTARROW }, { "RIGHTARROW", K_RIGHTARROW }, { "ALT", K_ALT }, { "CTRL", K_CTRL },
    { "SHIFT", K_SHIFT }, { "F1", K_F1 }, { "F2", K_F2 }, { "F3", K_F3 }, { "F4", K_F4 }, { "F5", K_F5 },
    { "F6", K_F6 }, { "F7", K_F7 }, { "F8", K_F8 }, { "F9", K_F9 }, { "F10", K_F10 }, { "F11", K_F11 },
    { "F12", K_F12 }, { "INS", K_INS }, { "DEL", K_DEL }, { "PGDN", K_PGDN }, { "PGUP", K_PGUP },
    { "HOME", K_HOME }, { "END", K_END }, { "PAUSE", K_PAUSE }, { "MOUSE1", K_MOUSE1 },
    { "MOUSE2", K_MOUSE2 }, { "MOUSE3", K_MOUSE3 }, { "MOUSE4", K_MOUSE4 }, { "MOUSE5", K_MOUSE5 },
    { "MWHEELUP", K_MWHEELUP }, { "MWHEELDOWN", K_MWHEELDOWN }, { "SEMICOLON", ';' },
};

const char *input_key_name(int key)
{
    static char one[2];
    int i;
    for (i = 0; i < COUNTOF(key_names); i++)
        if (key_names[i].key == key) return key_names[i].name;
    if (key > 32 && key < 127) {
        one[0] = (char)key;
        return one;
    }
    return "???";
}

static int key_number(const char *name)
{
    int i;
    if (name[0] && !name[1]) return tolower((unsigned char)name[0]);
    for (i = 0; i < COUNTOF(key_names); i++)
        if (!q_strcasecmp(name, key_names[i].name)) return key_names[i].key;
    return -1;
}

void input_bind(int key, const char *command)
{
    if (key <= 0 || key >= K_COUNT) return;
    free(binds[key]);
    binds[key] = command && *command ? xstrdup(command) : NULL;
}

const char *input_binding(int key) { return key > 0 && key < K_COUNT && binds[key] ? binds[key] : ""; }

int input_keys_for(const char *command, int *keys, int max)
{
    int k, n = 0;
    for (k = 1; k < K_COUNT && n < max; k++)
        if (binds[k] && !q_strcasecmp(binds[k], command)) keys[n++] = k;
    return n;
}

void input_unbind_command(const char *command)
{
    int k;
    for (k = 1; k < K_COUNT; k++)
        if (binds[k] && !q_strcasecmp(binds[k], command)) input_bind(k, NULL);
}

void input_write_binds(FILE *f)
{
    int k;
    for (k = 1; k < K_COUNT; k++)
        if (binds[k]) fprintf(f, "bind \"%s\" \"%s\"\n", input_key_name(k), binds[k]);
}

void input_default_binds(void)
{
    static const struct { int key; const char *cmd; } defaults[] = {
        { 'w', "+forward" }, { 's', "+back" }, { 'a', "+moveleft" }, { 'd', "+moveright" }, { 'e', "+moveup" },
        { 'c', "+movedown" }, { 'q', "impulse 12" }, { K_SPACE, "+jump" }, { K_SHIFT, "+speed" },
        { K_CTRL, "+attack" }, { K_TAB, "+showscores" }, { K_MOUSE1, "+attack" }, { K_MOUSE2, "+jump" },
        { K_MWHEELUP, "impulse 12" }, { K_MWHEELDOWN, "impulse 10" }, { '1', "impulse 1" }, { '2', "impulse 2" },
        { '3', "impulse 3" }, { '4', "impulse 4" }, { '5', "impulse 5" }, { '6', "impulse 6" },
        { '7', "impulse 7" }, { '8', "impulse 8" }, { '0', "impulse 0" }, { '/', "impulse 10" },
        { K_UPARROW, "+forward" }, { K_DOWNARROW, "+back" }, { K_LEFTARROW, "+left" }, { K_RIGHTARROW, "+right" },
        { '=', "sizeup" }, { '+', "sizeup" }, { '-', "sizedown" }, { K_PAUSE, "pause" }, { K_F1, "help" },
        { K_F2, "menu_save" }, { K_F3, "menu_load" }, { K_F4, "menu_options" }, { K_F6, "save quick" },
        { K_F9, "load quick" }, { K_F10, "quit" }, { K_F12, "screenshot" },
    };
    int i;
    for (i = 1; i < K_COUNT; i++) input_bind(i, NULL);
    for (i = 0; i < COUNTOF(defaults); i++) input_bind(defaults[i].key, defaults[i].cmd);
}

/* ---- buttons -------------------------------------------------------------- */

static void button_down(button_t *b, int key)
{
    if (b->keys[0] == key || b->keys[1] == key) return;
    if (!b->keys[0]) b->keys[0] = key;
    else if (!b->keys[1]) b->keys[1] = key;
    else return;
    if (!b->down) {
        b->down = true;
        b->pressed = true;
    }
}

static void button_up(button_t *b, int key)
{
    if (key < 0) {      /* typed without a key: let go entirely */
        b->keys[0] = b->keys[1] = 0;
    } else {
        if (b->keys[0] == key) b->keys[0] = 0;
        else if (b->keys[1] == key) b->keys[1] = 0;
        else return;
        if (b->keys[0] || b->keys[1]) return;
    }
    if (b->down) {
        b->down = false;
        b->released = true;
    }
}

/* how much of this frame the button was held: a quick tap still counts */
static float held(int which)
{
    button_t *b = &buttons[which];
    float v = 0;
    if (b->pressed && !b->released) v = b->down ? 0.5f : 0;
    else if (b->released && !b->pressed) v = 0;
    else if (!b->pressed && !b->released) v = b->down ? 1 : 0;
    else v = b->down ? 0.75f : 0.25f;
    b->pressed = b->released = false;
    return v;
}

static bool active(int which)
{
    button_t *b = &buttons[which];
    bool on = b->down || b->pressed;
    b->pressed = b->released = false;
    return on;
}

bool input_showscores(void) { return buttons[B_SHOWSCORES].down; }

/* "+name key" and "-name key" */
static void cmd_button(int argc, char **argv)
{
    int i, key = argc > 1 ? atoi(argv[1]) : -1;
    for (i = 0; i < B_COUNT; i++)
        if (!q_strcasecmp(argv[0] + 1, button_names[i])) {
            if (argv[0][0] == '+') button_down(&buttons[i], key < 0 ? -1 : key);
            else button_up(&buttons[i], key);
        }
}

/* ---- events --------------------------------------------------------------- */

static void release(int key)
{
    const char *b = binds[key];
    if (b && b[0] == '+') {
        char line[128];
        snprintf(line, sizeof(line), "-%s %d\n", b + 1, key);
        cbuf_add(line);
    }
}

void input_key(int key, bool down)
{
    bool repeat;
    if (key <= 0 || key >= K_COUNT) return;
    repeat = down && keydown[key];
    keydown[key] = down;
    if (!down) {
        release(key);
        return;
    }
    if (!repeat && update_key(key)) return;

    if (host.dest == DEST_MENU && menu_grabbing_key()) {
        if (!repeat) menu_key(key);
        return;
    }
    if (key == '`' || key == '~') {
        if (!repeat) cbuf_add("toggleconsole\n");
        return;
    }
    if (key == K_ESCAPE) {
        if (repeat) return;
        if (host.dest == DEST_CONSOLE) cbuf_add("toggleconsole\n");
        else if (host.dest == DEST_MENU) menu_key(key);
        else menu_toggle();
        return;
    }
    if (host.dest == DEST_CONSOLE) {
        con_key(key);
        return;
    }
    if (host.dest == DEST_MENU) {
        menu_key(key);
        return;
    }
    if (repeat) return;
    if (host.demo_playing && (key < K_F1 || key > K_F12)) {
        menu_open("main");
        return;
    }
    if (binds[key]) {
        if (binds[key][0] == '+') {
            char line[128];
            snprintf(line, sizeof(line), "+%s %d\n", binds[key] + 1, key);
            cbuf_add(line);
        } else {
            cbuf_add(binds[key]);
            cbuf_add("\n");
        }
    }
}

bool input_held(int key) { return key > 0 && key < K_COUNT && keydown[key]; }

void input_clear(void)
{
    int k;
    for (k = 1; k < K_COUNT; k++)
        if (keydown[k]) {
            keydown[k] = false;
            release(k);
        }
    mouse_x = mouse_y = 0;
}

void input_mouse(float dx, float dy)
{
    mouse_x += dx;
    mouse_y += dy;
}

/* ---- the movement command ------------------------------------------------- */

void input_command(usercmd_t *cmd, float dt)
{
    bool speed = buttons[B_SPEED].down || buttons[B_SPEED].pressed;
    bool always = cvar_value("cl_alwaysrun") != 0;
    bool run = always != speed;     /* with always run on, the speed key walks */
    bool strafing = buttons[B_STRAFE].down, klook = buttons[B_KLOOK].down;
    bool looking;
    float forward = 0, side = 0, up = 0, fwd_speed, back_speed, side_speed = cvar_value("cl_sidespeed"), turn, mx, my, up_key, down_key;
    float *angles = cl.viewangles;

    held(B_SPEED);
    fwd_speed = cvar_value("cl_forwardspeed");
    back_speed = cvar_value("cl_backspeed");
    if (always && speed) {
        /* Walking has to be slow in every direction, whatever an old config set:
         * the server's speed limit would otherwise hide the difference. */
        if (fwd_speed > 200) fwd_speed = 200;
        if (back_speed > 200) back_speed = 200;
        if (side_speed > 200) side_speed = 200;
    }
    turn = dt * (speed && !always ? cvar_value("cl_anglespeedkey") : 1);

    if (strafing) {
        side += side_speed * (held(B_RIGHT) - held(B_LEFT));
    } else {
        angles[YAW] -= turn * cvar_value("cl_yawspeed") * (held(B_RIGHT) - held(B_LEFT));
        angles[YAW] = angle_mod(angles[YAW]);
    }
    if (klook) {
        view_hold_pitch();
        angles[PITCH] -= turn * cvar_value("cl_pitchspeed") * (held(B_FORWARD) - held(B_BACK));
    } else {
        forward += fwd_speed * held(B_FORWARD);
        forward -= back_speed * held(B_BACK);
    }
    up_key = held(B_LOOKUP);
    down_key = held(B_LOOKDOWN);
    angles[PITCH] += turn * cvar_value("cl_pitchspeed") * (down_key - up_key);
    if (up_key || down_key) view_hold_pitch();

    float stick_forward, stick_side;
    touch_axes(&stick_forward, &stick_side);
    forward += (stick_forward > 0 ? fwd_speed : back_speed) * stick_forward;
    side += side_speed * (stick_side + held(B_MOVERIGHT) - held(B_MOVELEFT));
    up += cvar_value("cl_upspeed") * (held(B_MOVEUP) - held(B_MOVEDOWN));
    if (run) {
        float k = cvar_value("cl_movespeedkey");
        forward *= k;
        side *= k;
        up *= k;
    }

    mx = mouse_x * cvar_value("sensitivity");
    my = mouse_y * cvar_value("sensitivity");
    mouse_x = mouse_y = 0;
    looking = cvar_value("freelook") || buttons[B_MLOOK].down;
    if (strafing || (cvar_value("lookstrafe") && looking)) side += cvar_value("m_side") * mx;
    else angles[YAW] = angle_mod(angles[YAW] - cvar_value("m_yaw") * mx);
    if (looking) view_hold_pitch();
    if (looking && !strafing) {
        angles[PITCH] += cvar_value("m_pitch") * my;
    } else {
        forward -= cvar_value("m_forward") * my;
        view_recentre(dt, fabsf(forward) >= cvar_value("cl_forwardspeed"));
    }
    angles[PITCH] = clampf(angles[PITCH], -70, 80);
    angles[ROLL] = clampf(angles[ROLL], -50, 50);

    copy3(cmd->angles, angles);
    cmd->forward = forward;
    cmd->side = side;
    cmd->up = up;
    cmd->buttons = (active(B_ATTACK) ? 1 : 0) | (active(B_JUMP) ? 2 : 0);
    cmd->impulse = pending_impulse;
    pending_impulse = 0;
}

/* ---- commands ------------------------------------------------------------- */

static void cmd_bind(int argc, char **argv)
{
    char command[512] = "";
    int key, i;
    if (argc < 2) {
        con_printf("bind <key> [command]\n");
        return;
    }
    if ((key = key_number(argv[1])) < 0) {
        con_printf("\"%s\" isn't a valid key\n", argv[1]);
        return;
    }
    if (argc == 2) {
        con_printf("\"%s\" = \"%s\"\n", argv[1], input_binding(key));
        return;
    }
    for (i = 2; i < argc; i++) {
        if (i > 2) q_strlcat(command, " ", sizeof(command));
        q_strlcat(command, argv[i], sizeof(command));
    }
    input_bind(key, command);
}

static void cmd_unbind(int argc, char **argv)
{
    if (argc == 2 && key_number(argv[1]) >= 0) input_bind(key_number(argv[1]), NULL);
}

static void cmd_unbindall(int argc, char **argv)
{
    int k;
    for (k = 1; k < K_COUNT; k++) input_bind(k, NULL);
}

static void cmd_bindlist(int argc, char **argv)
{
    int k;
    for (k = 1; k < K_COUNT; k++)
        if (binds[k]) con_printf("%-12s \"%s\"\n", input_key_name(k), binds[k]);
}

static void cmd_impulse(int argc, char **argv)
{
    if (argc > 1) pending_impulse = atoi(argv[1]);
}

static void cmd_centerview(int argc, char **argv) { view_start_recentre(); }

void input_init(void)
{
    int i;
    static const char *const defaults[][2] = {
        { "cl_alwaysrun", "1" }, { "cl_forwardspeed", "200" }, { "cl_backspeed", "200" }, { "cl_sidespeed", "350" },
        { "cl_upspeed", "200" }, { "cl_movespeedkey", "2" }, { "cl_yawspeed", "140" }, { "cl_pitchspeed", "150" },
        { "cl_anglespeedkey", "1.5" }, { "sensitivity", "3" }, { "m_yaw", "0.022" }, { "m_pitch", "0.022" },
        { "m_forward", "1" }, { "m_side", "0.8" }, { "freelook", "1" }, { "lookstrafe", "0" }, { "lookspring", "0" },
    };
    for (i = 0; i < COUNTOF(defaults); i++) cvar_get(defaults[i][0], defaults[i][1], true);
    for (i = 0; i < B_COUNT; i++) {
        char name[32];
        snprintf(name, sizeof(name), "+%s", button_names[i]);
        cmd_add(name, cmd_button);
        name[0] = '-';
        cmd_add(name, cmd_button);
    }
    cmd_add("bind", cmd_bind);
    cmd_add("unbind", cmd_unbind);
    cmd_add("unbindall", cmd_unbindall);
    cmd_add("bindlist", cmd_bindlist);
    cmd_add("impulse", cmd_impulse);
    cmd_add("centerview", cmd_centerview);
    cmd_add("force_centerview", cmd_centerview);
}
