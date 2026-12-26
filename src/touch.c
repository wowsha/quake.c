/* On-screen controls for touch screens. The platform reports fingers; this
 * turns them into the same input the keyboard and mouse give. In a game the
 * left part of the screen is a movement stick, the rest turns the view, and
 * there are buttons for fire, jump, next weapon and the menu. */
#include "host.h"

enum { R_NONE, R_STICK, R_LOOK, R_FIRE, R_JUMP, R_MENU_DRAG };

typedef struct { int role; float x, y, start_x, start_y; } finger_t;

#define MAX_FINGERS 8
static finger_t fingers[MAX_FINGERS];
static bool used;                   /* a finger has been seen: draw the controls */

bool touch_active(void) { return used; }

/* buttons, in interface units */
typedef struct { int x, y, half; const char *label; } button_t;
enum { B_FIRE, B_JUMP, B_WEAPON, B_MENU, B_BACK, B_YES, B_NO };

static button_t button(int which)
{
    int w = ui.width, h = ui.height;
    switch (which) {
    case B_FIRE: return (button_t){ w - 40, h - 88, 26, "FIRE" };
    case B_JUMP: return (button_t){ w - 100, h - 56, 20, "JUMP" };
    case B_WEAPON: return (button_t){ w - 36, h - 146, 18, "WPN" };
    case B_MENU: return (button_t){ w - 24, 20, 16, "MENU" };
    case B_BACK: return (button_t){ 24, 20, 18, "BACK" };
    case B_YES: return (button_t){ w / 2 - 48, h - 32, 22, "YES" };
    default: return (button_t){ w / 2 + 48, h - 32, 22, "NO" };
    }
}

static bool hit(int which, float x, float y)
{
    button_t b = button(which);
    float ux = x / (float)ui.scale, uy = y / (float)ui.scale;
    return fabsf(ux - (float)b.x) <= (float)b.half && fabsf(uy - (float)b.y) <= (float)b.half;
}

static void tap_key(int key)
{
    input_key(key, true);
    input_key(key, false);
}

static bool in_game(void) { return host.dest == DEST_GAME && cl_playing() && !host.demo_playing; }

static void press(finger_t *f)
{
    int i;
    f->role = R_NONE;
    if (host.dest == DEST_CONSOLE) {
        if (hit(B_BACK, f->x, f->y)) tap_key(K_ESCAPE);
        return;
    }
    if (host.dest == DEST_MENU) {
        if (hit(B_BACK, f->x, f->y)) tap_key(K_ESCAPE);
        else if (menu_asking() && hit(B_YES, f->x, f->y)) tap_key('y');
        else if (menu_asking() && hit(B_NO, f->x, f->y)) tap_key('n');
        else {
            f->role = R_MENU_DRAG;
            menu_mouse((int)f->x / ui.scale, (int)f->y / ui.scale, false);
            input_key(K_MOUSE1, true);
        }
        return;
    }
    if (!in_game()) {           /* a demo or the title: any touch brings up the menu */
        menu_open("main");
        return;
    }
    if (hit(B_MENU, f->x, f->y)) {
        menu_open("main");
    } else if (hit(B_FIRE, f->x, f->y)) {
        f->role = R_FIRE;
        cbuf_add("+attack 1001\n");
    } else if (hit(B_JUMP, f->x, f->y)) {
        f->role = R_JUMP;
        cbuf_add("+jump 1002\n");
    } else if (hit(B_WEAPON, f->x, f->y)) {
        cbuf_add("impulse 10\n");
    } else {
        f->role = f->x < (float)host.width * 0.4f ? R_STICK : R_LOOK;
        for (i = 0; i < MAX_FINGERS; i++)       /* one stick only */
            if (&fingers[i] != f && fingers[i].role == R_STICK && f->role == R_STICK) f->role = R_LOOK;
    }
}

static void release(finger_t *f)
{
    if (f->role == R_FIRE) cbuf_add("-attack 1001\n");
    else if (f->role == R_JUMP) cbuf_add("-jump 1002\n");
    else if (f->role == R_MENU_DRAG) input_key(K_MOUSE1, false);
    f->role = R_NONE;
}

void touch_down(int finger, float x, float y)
{
    finger_t *f;
    if (finger < 0 || finger >= MAX_FINGERS) return;
    used = true;
    f = &fingers[finger];
    release(f);
    f->x = f->start_x = x;
    f->y = f->start_y = y;
    press(f);
}

void touch_move(int finger, float x, float y)
{
    finger_t *f;
    if (finger < 0 || finger >= MAX_FINGERS) return;
    f = &fingers[finger];
    /* the fire finger can aim while it holds the trigger */
    if ((f->role == R_LOOK || f->role == R_FIRE) && host.dest == DEST_GAME && host.height > 0) {
        float k = 2.2f * 1080 / (float)host.height;
        input_mouse((x - f->x) * k, (y - f->y) * k);
    } else if (f->role == R_MENU_DRAG) {
        menu_mouse((int)x / ui.scale, (int)y / ui.scale, false);
    }
    f->x = x;
    f->y = y;
}

void touch_up(int finger)
{
    if (finger >= 0 && finger < MAX_FINGERS) release(&fingers[finger]);
}

void touch_reset(void)
{
    int i;
    for (i = 0; i < MAX_FINGERS; i++) release(&fingers[i]);
}

/* -1..1 each way, from the movement stick */
void touch_axes(float *forward, float *side)
{
    float radius = (float)host.height * 0.12f;
    int i;
    *forward = *side = 0;
    if (radius <= 0) return;
    for (i = 0; i < MAX_FINGERS; i++) {
        const finger_t *f = &fingers[i];
        if (f->role != R_STICK) continue;
        *side = clampf((f->x - f->start_x) / radius, -1, 1);
        *forward = clampf((f->start_y - f->y) / radius, -1, 1);
        if (fabsf(*side) < 0.15f) *side = 0;
        if (fabsf(*forward) < 0.15f) *forward = 0;
    }
}

static void frame_box(int x, int y, int half, int color)
{
    ui_fill(x - half, y - half, half * 2, 1, color);
    ui_fill(x - half, y + half - 1, half * 2, 1, color);
    ui_fill(x - half, y - half, 1, half * 2, color);
    ui_fill(x + half - 1, y - half, 1, half * 2, color);
}

static void draw_button(int which)
{
    button_t b = button(which);
    frame_box(b.x, b.y, b.half, 8);
    ui_draw_string(b.x - (int)strlen(b.label) * 4, b.y - 4, b.label);
}

void touch_draw(void)
{
    int i;
    if (!used) return;
    if (host.dest == DEST_MENU) {
        draw_button(B_BACK);
        if (menu_asking()) {
            draw_button(B_YES);
            draw_button(B_NO);
        }
    } else if (host.dest == DEST_CONSOLE) {
        draw_button(B_BACK);
    } else if (in_game()) {
        for (i = B_FIRE; i <= B_MENU; i++) draw_button(i);
        for (i = 0; i < MAX_FINGERS; i++) {
            const finger_t *f = &fingers[i];
            if (f->role != R_STICK) continue;
            frame_box((int)f->start_x / ui.scale, (int)f->start_y / ui.scale, 28, 8);
            frame_box((int)f->x / ui.scale, (int)f->y / ui.scale, 8, 111);
        }
    }
}
