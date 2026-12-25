/* Places the camera and weapon, and works out full-screen colour shifts. */
#include "client.h"

view_t view;

#define KICK_TIME 0.5f

typedef struct { uint8_t color[3]; float strength; } tint_t;   /* strength out of 256 */

static tint_t damage;
static float bonus, kick_until, kick_roll, kick_pitch, stair_z, drift_rate, drift_held;
static bool drifting;
static char palette_key[128];

void view_init(void)
{
    cvar_get("gamma", "1", true);
    cvar_get("viewsize", "100", true);
    cvar_get("v_centermove", "0.15", false);
    cvar_get("v_centerspeed", "500", false);
}

void view_reset(void)
{
    damage.strength = bonus = kick_until = drift_rate = 0;
    stair_z = -1e9f;
    drifting = false;
}

void view_bonus(void) { bonus = 50; }

static float strafe_roll(const float *right)
{
    float side = dot3(cl.velocity, right), amount = fabsf(side) / 200;
    amount = (amount < 1 ? amount : 1) * 2;
    return side < 0 ? -amount : amount;
}

void view_hurt(int armor, int blood, const float *from)
{
    float count = blood * 0.5f + armor * 0.5f, dir[3], forward[3], right[3];
    const entity_t *p = &cl.entities[cl.viewentity > 0 && cl.viewentity < MAX_CL_ENTITIES ? cl.viewentity : 1];
    static const uint8_t mostly_armor[3] = { 200, 100, 100 }, some_armor[3] = { 220, 50, 50 }, none[3] = { 255, 0, 0 };
    if (count < 10) count = 10;
    damage.strength += 3 * count;
    if (damage.strength > 150) damage.strength = 150;
    memcpy(damage.color, armor > blood ? mostly_armor : armor > 0 ? some_armor : none, 3);

    /* knock the view away from the attacker */
    sub3(dir, from, p->origin);
    norm3(dir);
    angle_vectors(p->angles, forward, right, NULL);
    kick_roll = count * dot3(dir, right) * 0.6f;
    kick_pitch = count * dot3(dir, forward) * 0.6f;
    kick_until = (float)cl.time + KICK_TIME;
}

/* ---- keyboard-look recentring --------------------------------------------- */

void view_start_recentre(void)
{
    drifting = true;
    drift_rate = cvar_value("v_centerspeed");
    drift_held = 0;
}

void view_hold_pitch(void)
{
    drifting = false;
    drift_rate = drift_held = 0;
}

/* Levels the view with the slope ahead after walking a moment without looking around. */
void view_recentre(float dt, bool walking)
{
    float off, step;
    if (!cl.onground) {
        drift_held = drift_rate = 0;
        return;
    }
    if (!drifting) {
        drift_held = walking ? drift_held + dt : 0;
        if (drift_held > cvar_value("v_centermove")) view_start_recentre();
        return;
    }
    off = cl.idealpitch - cl.viewangles[PITCH];
    if (!off) {
        drift_rate = 0;
        return;
    }
    step = dt * drift_rate;
    if (step > fabsf(off)) step = fabsf(off);
    drift_rate += dt * cvar_value("v_centerspeed");
    cl.viewangles[PITCH] += off > 0 ? step : -step;
}

/* ---- camera --------------------------------------------------------------- */

static float bob(void)
{
    const float period = 0.6f;
    float phase = (float)fmod(cl.time, period) / period;
    float cycle = phase < 0.5f ? (float)QPI * (phase / 0.5f) : (float)QPI + (float)QPI * ((phase - 0.5f) / 0.5f);
    float amount = sqrtf(cl.velocity[0] * cl.velocity[0] + cl.velocity[1] * cl.velocity[1]) * 0.02f;
    return clampf(amount * 0.3f + amount * 0.7f * sinf(cycle), -7, 4);
}

/* raise the weapon a little when the status bar covers part of the view */
static float gun_lift(void)
{
    int size = (int)cvar_value("viewsize");
    if (cvar_value("scr_hudstyle")) return 0;    /* nothing covers the view */
    return size == 110 || size == 90 ? 1 : size == 100 ? 2 : size == 80 ? 0.5f : 0;
}

void view_place(void)
{
    entity_t *p = &cl.entities[cl.viewentity > 0 && cl.viewentity < MAX_CL_ENTITIES ? cl.viewentity : 1];
    entity_t *gun = &cl.gun;
    float b, forward[3], right[3], flipped[3], z;
    int k;

    if (cl.intermission) {
        float t = (float)cl.time;
        copy3(view.origin, p->origin);
        copy3(view.angles, p->angles);
        /* a slow sway so the still camera feels alive */
        view.angles[ROLL] += sinf(t * 0.5f) * 0.1f;
        view.angles[PITCH] += sinf(t) * 0.3f;
        view.angles[YAW] += sinf(t * 2) * 0.3f;
        gun->model = NULL;
        return;
    }
    /* the body turns with the view here so the camera never lags the mouse */
    p->angles[YAW] = cl.viewangles[YAW];
    p->angles[PITCH] = -cl.viewangles[PITCH];

    b = bob();
    copy3(view.origin, p->origin);
    view.origin[2] += cl.viewheight + b;
    /* kept off exact plane boundaries, where a water surface could vanish */
    for (k = 0; k < 3; k++) view.origin[k] += 1.0f / 32;
    copy3(view.angles, cl.viewangles);

    set3(flipped, -p->angles[PITCH], p->angles[YAW], p->angles[ROLL]);
    angle_vectors(flipped, forward, NULL, NULL);
    angle_vectors(p->angles, NULL, right, NULL);
    view.angles[ROLL] += strafe_roll(right);
    if (cl.time < kick_until) {
        float left = (float)(kick_until - cl.time) / KICK_TIME;
        view.angles[ROLL] += left * kick_roll;
        view.angles[PITCH] += left * kick_pitch;
    }
    if (cl.stats[STAT_HEALTH] <= 0) view.angles[ROLL] = 80;

    gun->model = cl.stats[STAT_WEAPON] > 0 && cl.stats[STAT_WEAPON] < cl.num_models
                     ? cl.models[cl.stats[STAT_WEAPON]] : NULL;
    gun->frame = cl.stats[STAT_WEAPONFRAME];
    copy3(gun->origin, p->origin);
    ma3(gun->origin, gun->origin, b * 0.4f, forward);
    gun->origin[2] += cl.viewheight + b + gun_lift();
    set3(gun->angles, -cl.viewangles[PITCH], cl.viewangles[YAW], cl.viewangles[ROLL]);
    add3(view.angles, view.angles, cl.punch);

    /* glide up stairs instead of popping up each step */
    z = p->origin[2];
    if (cl.onground && z > stair_z) {
        float dt = (float)(cl.time - cl.oldtime);
        stair_z += (dt > 0 ? dt : 0) * 80;
        if (stair_z > z) stair_z = z;
        if (stair_z < z - 12) stair_z = z - 12;
        view.origin[2] += stair_z - z;
        gun->origin[2] += stair_z - z;
    } else {
        stair_z = z;
    }
}

/* ---- palette -------------------------------------------------------------- */

void view_fade(float dt)
{
    damage.strength -= dt * 150;
    if (damage.strength < 0) damage.strength = 0;
    bonus -= dt * 100;
    if (bonus < 0) bonus = 0;
}

void view_palette_invalidate(void) { palette_key[0] = 0; }

static void add_tint(tint_t *list, int *n, int r, int g, int b, float strength)
{
    tint_t *t;
    if (strength < 1) return;
    t = &list[(*n)++];
    t->color[0] = (uint8_t)r;
    t->color[1] = (uint8_t)g;
    t->color[2] = (uint8_t)b;
    t->strength = strength;
}

bool view_palette(const uint8_t *base, const uint8_t *colormap, uint32_t *out)
{
    tint_t tints[4];
    int n = 0, i, k, t;
    char key[128];
    uint8_t curve[3][256];
    bool smooth = cvar_value("r_smoothlight") != 0;
    int row;
    float gamma = cvar_value("gamma");
    if (gamma < 0.3f) gamma = 0.3f;

    if (cl_playing()) {
        int contents = cl.world->leafs[bsp_leaf_at(cl.world, view.origin)].contents;
        if (contents == CONTENTS_LAVA) add_tint(tints, &n, 255, 80, 0, 150);
        else if (contents == CONTENTS_SLIME) add_tint(tints, &n, 0, 25, 5, 150);
        else if (contents < CONTENTS_SOLID) add_tint(tints, &n, 130, 80, 50, 128);
        add_tint(tints, &n, damage.color[0], damage.color[1], damage.color[2], damage.strength);
        add_tint(tints, &n, 215, 186, 69, bonus);
        if (cl.items & IT_QUAD) add_tint(tints, &n, 0, 0, 255, 30);
        else if (cl.items & IT_SUIT) add_tint(tints, &n, 0, 255, 0, 20);
        else if (cl.items & IT_INVISIBILITY) add_tint(tints, &n, 100, 100, 100, 100);
        else if (cl.items & IT_INVULNERABILITY) add_tint(tints, &n, 255, 255, 0, 30);
    }
    snprintf(key, sizeof(key), "%d %.3f", smooth, gamma);
    for (i = 0; i < n; i++) {
        size_t len = strlen(key);
        snprintf(key + len, sizeof(key) - len, "|%d%d%d:%d", tints[i].color[0], tints[i].color[1], tints[i].color[2],
                 (int)tints[i].strength);
    }
    if (!strcmp(key, palette_key)) return false;
    q_strlcpy(palette_key, key, sizeof(palette_key));

    /* what tinting and gamma do to each channel */
    for (i = 0; i < 256; i++)
        for (k = 0; k < 3; k++) {
            int c = i;
            for (t = 0; t < n; t++) c += ((int)tints[t].strength * (tints[t].color[k] - c)) >> 8;
            if (gamma != 1) {
                c = (int)(255 * powf((c + 0.5f) / 255.5f, gamma) + 0.5f);
                if (c > 255) c = 255;
            }
            curve[k][i] = (uint8_t)c;
        }
    /* Smooth lighting scales the texture's own colour. The original look picks the
     * nearest palette colour from the game's colormap, which speckles dim walls.
     * The last 32 colours glow and are never darkened. */
    for (row = 0; row < R_SHADE_ROWS; row++)
        for (i = 0; i < 256; i++) {
            uint32_t rgb = 0;
            int index = i, scale = 32;
            if (row != R_UNLIT_ROW) {
                if (!smooth) index = colormap[row * 256 + i];
                else if (i < 224) scale = 64 - row;
            }
            for (k = 0; k < 3; k++) {
                int c = base[index * 3 + k] * scale / 32;
                rgb = rgb << 8 | curve[k][c < 255 ? c : 255];
            }
            out[row * 256 + i] = 0xff000000u | rgb;
        }
    /* 5/8 as bright, for the scene behind the menu */
    for (i = 0; i < R_SHADE_ROWS * 256; i++)
        out[R_SHADE_ROWS * 256 + i] = 0xff000000u | (((out[i] >> 1) & 0x7f7f7f) + ((out[i] >> 3) & 0x1f1f1f));
    return true;
}
