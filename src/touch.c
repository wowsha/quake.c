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
typedef struct { int x, y, half; } button_t;    /* a circle's centre and radius */
enum { B_FIRE, B_JUMP, B_WEAPON, B_MENU, B_BACK, B_YES, B_NO };

static button_t button(int which)
{
    int w = ui.width, h = ui.height;
    switch (which) {
    case B_FIRE: return (button_t){ w - 40, h - 88, 26 };
    case B_JUMP: return (button_t){ w - 100, h - 56, 20 };
    case B_WEAPON: return (button_t){ w - 36, h - 146, 18 };
    case B_MENU: return (button_t){ w - 24, 20, 16 };
    case B_BACK: return (button_t){ 24, 20, 18 };
    case B_YES: return (button_t){ w / 2 - 48, h - 32, 22 };
    default: return (button_t){ w / 2 + 48, h - 32, 22 };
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

/* ---- drawing -------------------------------------------------------------- */

/* Icons are described in a square running from -100 to 100, y downwards, as
 * thick lines and filled polygons, and drawn at the screen's full resolution. */
typedef struct {
    int width;                  /* of a line; 0: a filled polygon */
    int count;
    signed char p[8][2];
} shape_t;

static const shape_t icon_fire[] = {       /* crosshair */
    { 13, 2, { { 0, -62 }, { 0, -24 } } }, { 13, 2, { { 0, 24 }, { 0, 62 } } },
    { 13, 2, { { -62, 0 }, { -24, 0 } } }, { 13, 2, { { 24, 0 }, { 62, 0 } } },
    { 16, 2, { { 0, 0 }, { 0, 0 } } },
};
static const shape_t icon_jump[] = {       /* up over the ground */
    { 15, 3, { { -38, -6 }, { 0, -46 }, { 38, -6 } } }, { 15, 3, { { -38, 30 }, { 0, -10 }, { 38, 30 } } },
    { 13, 2, { { -40, 54 }, { 40, 54 } } },
};
static const shape_t icon_weapon[] = {     /* a pistol between two arrows going round */
    { 0, 6, { { -44, -24 }, { 46, -24 }, { 46, -4 }, { 8, -4 }, { 4, 2 }, { -44, 2 } } },
    { 0, 4, { { -40, 0 }, { -14, 0 }, { -24, 30 }, { -48, 30 } } },
    { 6, 4, { { -16, 4 }, { -8, 14 }, { 2, 12 }, { 6, 2 } } },
    { 9, 4, { { -50, -44 }, { -24, -64 }, { 20, -66 }, { 46, -50 } } },
    { 0, 3, { { 60, -38 }, { 34, -40 }, { 52, -66 } } },
    { 9, 4, { { 50, 40 }, { 24, 60 }, { -20, 62 }, { -36, 54 } } },
    { 0, 3, { { -56, 40 }, { -28, 40 }, { -44, 66 } } },
};
static const shape_t icon_menu[] = {
    { 14, 2, { { -42, -30 }, { 42, -30 } } }, { 14, 2, { { -42, 0 }, { 42, 0 } } },
    { 14, 2, { { -42, 30 }, { 42, 30 } } },
};
static const shape_t icon_back[] = {
    { 15, 3, { { -6, -38 }, { -44, 0 }, { -6, 38 } } }, { 15, 2, { { -40, 0 }, { 46, 0 } } },
};
static const shape_t icon_yes[] = { { 17, 3, { { -44, 2 }, { -12, 34 }, { 46, -30 } } } };
static const shape_t icon_no[] = {
    { 17, 2, { { -32, -32 }, { 32, 32 } } }, { 17, 2, { { 32, -32 }, { -32, 32 } } },
};

#define ICON(a) { a, COUNTOF(a) }
static const struct { const shape_t *shapes; int count; } icons[] = {   /* in button order */
    ICON(icon_fire), ICON(icon_jump), ICON(icon_weapon), ICON(icon_menu),
    ICON(icon_back), ICON(icon_yes), ICON(icon_no),
};

/* palette entries */
enum { WHITE = 254, GREY = 11, ACCENT = 111 };

static bool inside(const shape_t *s, float x, float y)
{
    int i, j;
    if (!s->width) {            /* even-odd rule */
        bool in = false;
        for (i = 0, j = s->count - 1; i < s->count; j = i++) {
            float yi = s->p[i][1], yj = s->p[j][1];
            if ((yi > y) != (yj > y) && x < s->p[i][0] + (y - yi) / (yj - yi) * (float)(s->p[j][0] - s->p[i][0]))
                in = !in;
        }
        return in;
    }
    for (i = 0; i + 1 < s->count; i++) {        /* near one of the segments */
        float ax = s->p[i][0], ay = s->p[i][1], dx = (float)s->p[i + 1][0] - ax, dy = (float)s->p[i + 1][1] - ay;
        float len = dx * dx + dy * dy, t = len > 0 ? clampf(((x - ax) * dx + (y - ay) * dy) / len, 0, 1) : 0;
        float ex = x - ax - t * dx, ey = y - ay - t * dy, half = (float)s->width / 2;
        if (ex * ex + ey * ey <= half * half) return true;
    }
    return false;
}

/* cx, cy and radius are in framebuffer pixels */
static void draw_icon(int which, int cx, int cy, int radius, int color)
{
    int x, y, i, step = radius / 40 + 1, reach = radius * 3 / 4;
    float k = 100.0f / (float)radius;
    for (y = -reach; y < reach; y += step) {
        int from = 0;
        bool run = false;
        for (x = -reach; x <= reach; x += step) {
            bool on = false;
            for (i = 0; i < icons[which].count && !on && x < reach; i++)
                on = inside(&icons[which].shapes[i], ((float)x + (float)step / 2) * k, ((float)y + (float)step / 2) * k);
            if (on && !run) from = x;
            if (!on && run) host.render->fill(cx + from, cy + y, x - from, step, color);
            run = on;
        }
    }
}

/* half the width of a circle of radius r, on the row `y` from its middle */
static int chord(int r, float y)
{
    float d = (float)r * (float)r - y * y;
    return d > 0 ? (int)(sqrtf(d) + 0.5f) : 0;
}

/* a see-through disc: the scene behind it is darkened */
static void disc(int cx, int cy, int r)
{
    int y, step = r / 30 + 1;
    for (y = -r; y < r; y += step) {
        int w = chord(r, (float)y + (float)step / 2);
        if (w) host.render->dim(cx - w, cy + y, w * 2, step);
    }
}

static void ring(int cx, int cy, int r, int thick, int color)
{
    int y, step = r / 80 + 1;   /* fewer, taller rows for big circles */
    for (y = -r; y < r; y += step) {
        float middle = (float)y + (float)step / 2;
        int outer = chord(r, middle), hole = chord(r - thick, middle);
        if (!outer) continue;
        if (!hole) {
            host.render->fill(cx - outer, cy + y, outer * 2, step, color);
        } else {
            host.render->fill(cx - outer, cy + y, outer - hole, step, color);
            host.render->fill(cx + hole, cy + y, outer - hole, step, color);
        }
    }
}

static bool held_down(int which)
{
    int i, role = which == B_FIRE ? R_FIRE : which == B_JUMP ? R_JUMP : R_NONE;
    for (i = 0; role != R_NONE && i < MAX_FINGERS; i++)
        if (fingers[i].role == role) return true;
    return false;
}

static void draw_button(int which)
{
    button_t b = button(which);
    int cx = b.x * ui.scale, cy = b.y * ui.scale, r = b.half * ui.scale;
    bool down = held_down(which);
    disc(cx, cy, r);
    ring(cx, cy, r, down ? ui.scale * 2 : ui.scale, down ? ACCENT : GREY);
    draw_icon(which, cx, cy, r, down ? ACCENT : WHITE);
}

/* the movement stick: where the thumb went down, or where to put it */
static void draw_stick(void)
{
    int i, r = (int)((float)host.height * 0.12f), x = r + ui.scale * 24, y = host.height - r - ui.scale * 48;
    const finger_t *held = NULL;
    for (i = 0; i < MAX_FINGERS; i++)
        if (fingers[i].role == R_STICK) held = &fingers[i];
    if (held) {
        float dx = held->x - held->start_x, dy = held->y - held->start_y;
        float length = sqrtf(dx * dx + dy * dy), k = length > (float)r ? (float)r / length : 1;
        x = (int)held->start_x;
        y = (int)held->start_y;
        disc(x, y, r);
        ring(x, y, r, ui.scale, GREY);
        x += (int)(dx * k);         /* the knob stays on its base */
        y += (int)(dy * k);
    } else {
        ring(x, y, r, ui.scale, GREY);
    }
    disc(x, y, r * 2 / 5);
    ring(x, y, r * 2 / 5, ui.scale * 2, held ? ACCENT : GREY);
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
        draw_stick();
        for (i = B_FIRE; i <= B_MENU; i++) draw_button(i);
    }
}
