/* Movement of every entity: the player, monsters, projectiles, doors and lifts. */
#include "server.h"

#define MAX_BUMPS 4
#define MAX_PLANES 5
#define STOP_EPSILON 0.1f

static trace_t wall_trace;      /* the last wall met by slide() */
static bool have_wall;

/* Removes the part of `v` heading into a surface. 1 slides along it, more bounces off. */
static void clip_velocity(const float *v, const float *normal, float *out, float bounce)
{
    float into = dot3(v, normal) * bounce;
    int i;
    for (i = 0; i < 3; i++) {
        float c = v[i] - normal[i] * into;
        out[i] = c > -STOP_EPSILON && c < STOP_EPSILON ? 0 : c;
    }
}

/* Runs the entity's think function if it falls due this frame. False if it removed itself. */
static bool think(edict_t *e)
{
    float due = EF(e, nextthink);
    if (due <= 0 || due > sv.time + sv.frametime) return true;
    if (due < sv.time) due = (float)sv.time;
    EF(e, nextthink) = 0;
    GF(time) = due;
    GI(self) = e->index;
    GI(other) = 0;
    vm_execute(sv.vm, EI(e, think));
    return !e->free;
}

/* Two solid things met: each one's touch function hears about the other. */
static void impact(edict_t *a, edict_t *b)
{
    int self = GI(self), other = GI(other);
    GF(time) = (float)sv.time;
    if (EI(a, touch) && EF(a, solid) != SOLID_NOT) {
        GI(self) = a->index;
        GI(other) = b->index;
        vm_execute(sv.vm, EI(a, touch));
    }
    if (EI(b, touch) && EF(b, solid) != SOLID_NOT) {
        GI(self) = b->index;
        GI(other) = a->index;
        vm_execute(sv.vm, EI(b, touch));
    }
    GI(self) = self;
    GI(other) = other;
}

static void limit_velocity(edict_t *e)
{
    float max = cvar_value("sv_maxvelocity");
    eval_t *vel = &e->v[sv.vm->f.velocity], *org = &e->v[sv.vm->f.origin];
    int i;
    for (i = 0; i < 3; i++) {
        if (vel[i].f != vel[i].f) vel[i].f = 0;
        if (org[i].f != org[i].f) org[i].f = 0;
        vel[i].f = clampf(vel[i].f, -max, max);
    }
}

static void add_gravity(edict_t *e)
{
    float scale = sv.gravity_field >= 0 ? e->v[sv.gravity_field].f : 0;
    if (!scale) scale = 1;
    e->v[sv.vm->f.velocity + 2].f -= scale * cvar_value("sv_gravity") * sv.frametime;
}

/* Velocity that satisfies every plane at once by sliding on one of them, if any does. */
static bool slide_along(const float *entering, float planes[][3], int n, float *out)
{
    int i, j;
    for (i = 0; i < n; i++) {
        clip_velocity(entering, planes[i], out, 1);
        for (j = 0; j < n; j++)
            if (j != i && dot3(out, planes[j]) < 0) break;
        if (j == n) return true;
    }
    return false;
}

/* Moves for `time` seconds, sliding along whatever is hit. Up to four surfaces
 * can be met in one move; in a crease the motion follows the crease. */
static int slide(edict_t *e, float time)
{
    static const float zero[3];
    float primal[3], entering[3], planes[MAX_PLANES][3], along[3];
    int num_planes = 0, bump, blocked = 0, i;
    float left = time;

    EVGET(e, velocity, primal);
    copy3(entering, primal);

    for (bump = 0; bump < MAX_BUMPS; bump++) {
        float v[3], from[3], to[3], mins[3], maxs[3];
        trace_t tr;
        edict_t *hit;
        EVGET(e, velocity, v);
        if (!v[0] && !v[1] && !v[2]) break;
        EVGET(e, origin, from);
        ma3(to, from, left, v);
        EVGET(e, mins, mins);
        EVGET(e, maxs, maxs);
        tr = sv_move(from, mins, maxs, to, MOVE_NORMAL, e);

        if (tr.allsolid) {
            EVSET(e, velocity, zero);
            return BLOCKED_FLOOR | BLOCKED_WALL;
        }
        if (tr.fraction > 0) {
            EVSET(e, origin, tr.end);
            EVGET(e, velocity, entering);
            num_planes = 0;
        }
        if (tr.fraction == 1) break;

        hit = tr.ent;
        if (tr.normal[2] > 0.7f) {
            blocked |= BLOCKED_FLOOR;
            if (EF(hit, solid) == SOLID_BSP) {
                EF(e, flags) = (float)((int)EF(e, flags) | FL_ONGROUND);
                EI(e, groundentity) = hit->index;
            }
        }
        if (tr.normal[2] == 0) {
            blocked |= BLOCKED_WALL;
            wall_trace = tr;
            have_wall = true;
        }

        impact(e, hit);
        if (e->free) break;

        left -= left * tr.fraction;
        if (num_planes >= MAX_PLANES) {
            EVSET(e, velocity, zero);
            return BLOCKED_FLOOR | BLOCKED_WALL;
        }
        copy3(planes[num_planes++], tr.normal);

        if (slide_along(entering, planes, num_planes, along)) {
            EVSET(e, velocity, along);
        } else {
            float *p, *q, crease[3], speed;
            if (num_planes != 2) {
                EVSET(e, velocity, zero);
                return BLOCKED_FLOOR | BLOCKED_WALL | BLOCKED_CORNER;
            }
            p = planes[0];
            q = planes[1];
            set3(crease, p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]);
            EVGET(e, velocity, v);
            speed = dot3(crease, v);
            for (i = 0; i < 3; i++) along[i] = crease[i] * speed;
            EVSET(e, velocity, along);
        }

        /* never let a chain of clips turn the mover around; that jitters in tight corners */
        EVGET(e, velocity, v);
        if (dot3(v, primal) <= 0) {
            EVSET(e, velocity, zero);
            return blocked;
        }
    }
    return blocked;
}

/* A straight move that stops at the first hit, then touches what it landed on or in. */
static trace_t push_entity(edict_t *e, const float *delta)
{
    float from[3], to[3], mins[3], maxs[3];
    int kind;
    trace_t tr;
    EVGET(e, origin, from);
    add3(to, from, delta);
    EVGET(e, mins, mins);
    EVGET(e, maxs, maxs);
    kind = EF(e, movetype) == MOVETYPE_FLYMISSILE ? MOVE_MISSILE
         : EF(e, solid) == SOLID_TRIGGER || EF(e, solid) == SOLID_NOT ? MOVE_NOMONSTERS : MOVE_NORMAL;
    tr = sv_move(from, mins, maxs, to, kind, e);
    EVSET(e, origin, tr.end);
    sv_link(e, true);
    if (tr.ent) impact(e, tr.ent);
    return tr;
}

/* Splash sounds and water flags for things crossing a liquid surface. */
static void check_splash(edict_t *e)
{
    float org[3];
    int now;
    EVGET(e, origin, org);
    now = sv_contents(org);
    if (!EF(e, watertype)) {    /* just spawned here */
        EF(e, watertype) = (float)now;
        EF(e, waterlevel) = 1;
        return;
    }
    if (now <= CONTENTS_WATER) {
        if (EF(e, watertype) == CONTENTS_EMPTY) sv_start_sound(e, 0, "misc/h2ohit1.wav", 255, 1);
        EF(e, watertype) = (float)now;
        EF(e, waterlevel) = 1;
    } else {
        if (EF(e, watertype) != CONTENTS_EMPTY) sv_start_sound(e, 0, "misc/h2ohit1.wav", 255, 1);
        EF(e, watertype) = CONTENTS_EMPTY;
        EF(e, waterlevel) = (float)now;
    }
}

static void spin(edict_t *e)
{
    int i;
    for (i = 0; i < 3; i++) e->v[sv.vm->f.angles + i].f += sv.frametime * e->v[sv.vm->f.avelocity + i].f;
}

static void move_noclip(edict_t *e)
{
    int i;
    if (!think(e)) return;
    spin(e);
    for (i = 0; i < 3; i++) e->v[sv.vm->f.origin + i].f += sv.frametime * e->v[sv.vm->f.velocity + i].f;
    sv_link(e, false);
}

/* Thrown, bouncing and flying things: gibs, grenades, rockets, dropped items. */
static void move_toss(edict_t *e)
{
    static const float zero[3];
    float v[3], delta[3], out[3];
    int type, i;
    bool bounces;
    trace_t tr;

    if (!think(e)) return;
    if ((int)EF(e, flags) & FL_ONGROUND) return;

    limit_velocity(e);
    type = (int)EF(e, movetype);
    if (type != MOVETYPE_FLY && type != MOVETYPE_FLYMISSILE) add_gravity(e);
    spin(e);

    EVGET(e, velocity, v);
    for (i = 0; i < 3; i++) delta[i] = v[i] * sv.frametime;
    tr = push_entity(e, delta);
    if (tr.fraction == 1 || e->free) return;

    bounces = type == MOVETYPE_BOUNCE;
    EVGET(e, velocity, v);
    clip_velocity(v, tr.normal, out, bounces ? 1.5f : 1.0f);
    EVSET(e, velocity, out);

    if (tr.normal[2] > 0.7f && (out[2] < 60 || !bounces)) {
        EF(e, flags) = (float)((int)EF(e, flags) | FL_ONGROUND);
        EI(e, groundentity) = tr.ent->index;
        EVSET(e, velocity, zero);
        EVSET(e, avelocity, zero);
    }
    check_splash(e);
}

/* Monsters. They only fall here; walking happens inside their think functions. */
static void move_step(edict_t *e)
{
    if (!((int)EF(e, flags) & (FL_ONGROUND | FL_FLY | FL_SWIM))) {
        bool falling_fast = e->v[sv.vm->f.velocity + 2].f < cvar_value("sv_gravity") * -0.1f;
        add_gravity(e);
        limit_velocity(e);
        slide(e, sv.frametime);
        sv_link(e, true);
        if (((int)EF(e, flags) & FL_ONGROUND) && falling_fast) sv_start_sound(e, 0, "demon/dland2.wav", 255, 1);
    }
    think(e);
    if (!e->free) check_splash(e);
}

/* Carries riders along and shoves whatever is in the way. */
static void push_move(edict_t *pusher, float time)
{
    float v[3], delta[3], lo[3], hi[3], home[3], org[3];
    struct { edict_t *ent; float from[3]; } *moved;
    int num_moved = 0, n, i, k;

    EVGET(pusher, velocity, v);
    if (!v[0] && !v[1] && !v[2]) {
        EF(pusher, ltime) += time;
        return;
    }
    for (k = 0; k < 3; k++) {
        delta[k] = v[k] * time;
        lo[k] = pusher->v[sv.vm->f.absmin + k].f + delta[k];
        hi[k] = pusher->v[sv.vm->f.absmax + k].f + delta[k];
    }
    EVGET(pusher, origin, home);
    add3(org, home, delta);
    EVSET(pusher, origin, org);
    EF(pusher, ltime) += time;
    sv_link(pusher, false);

    moved = xmalloc(MAX_EDICTS * sizeof(*moved));
    for (n = 1; n < sv.num_edicts; n++) {
        edict_t *e = &sv.edicts[n];
        int type, solid;
        bool riding;
        float from[3];
        if (e->free) continue;
        type = (int)EF(e, movetype);
        if (type == MOVETYPE_PUSH || type == MOVETYPE_NONE || type == MOVETYPE_NOCLIP) continue;

        riding = ((int)EF(e, flags) & FL_ONGROUND) && EI(e, groundentity) == pusher->index;
        if (!riding) {
            bool outside = false;
            for (k = 0; k < 3; k++)
                if (e->v[sv.vm->f.absmin + k].f >= hi[k] || e->v[sv.vm->f.absmax + k].f <= lo[k]) outside = true;
            if (outside || !sv_is_stuck(e)) continue;
        }

        /* a rider on a lift stays standing on it; letting go would leave it falling after the floor */
        if (type != MOVETYPE_WALK && !(riding && delta[0] == 0 && delta[1] == 0))
            EF(e, flags) = (float)((int)EF(e, flags) & ~FL_ONGROUND);
        EVGET(e, origin, from);
        moved[num_moved].ent = e;
        copy3(moved[num_moved].from, from);
        num_moved++;

        /* carry it along, with the pusher itself out of the way */
        EF(pusher, solid) = SOLID_NOT;
        push_entity(e, delta);
        EF(pusher, solid) = SOLID_BSP;

        if (!sv_is_stuck(e)) continue;
        if (EF(e, mins) == EF(e, maxs)) continue;
        solid = (int)EF(e, solid);
        if (solid == SOLID_NOT || solid == SOLID_TRIGGER) {
            /* a corpse: flatten it so it stops getting in the way */
            float mins[3];
            EVGET(e, mins, mins);
            mins[0] = mins[1] = 0;
            EVSET(e, mins, mins);
            EVSET(e, maxs, mins);
            continue;
        }

        /* something solid is wedged: undo the whole move and let the pusher react */
        EVSET(e, origin, from);
        sv_link(e, true);
        EVSET(pusher, origin, home);
        sv_link(pusher, false);
        EF(pusher, ltime) -= time;
        if (EI(pusher, blocked)) {
            GI(self) = pusher->index;
            GI(other) = e->index;
            vm_execute(sv.vm, EI(pusher, blocked));
        }
        for (i = 0; i < num_moved; i++) {
            EVSET(moved[i].ent, origin, moved[i].from);
            sv_link(moved[i].ent, false);
        }
        break;
    }
    free(moved);
}

/* Doors, lifts and trains. Their clock (`ltime`) only runs while they aren't
 * blocked, and thinks are timed against it so they stop exactly on their mark. */
static void move_pusher(edict_t *e)
{
    float before = EF(e, ltime), due = EF(e, nextthink);
    float move = due < before + sv.frametime ? (due - before > 0 ? due - before : 0) : sv.frametime;
    if (move > 0) push_move(e, move);
    if (due > before && due <= EF(e, ltime)) {
        EF(e, nextthink) = 0;
        GF(time) = (float)sv.time;
        GI(self) = e->index;
        GI(other) = 0;
        vm_execute(sv.vm, EI(e, think));
    }
}

/* ---- the player ----------------------------------------------------------- */

static float cap_speed(float *wish)
{
    float speed = len3(wish), max = cvar_value("sv_maxspeed");
    int i;
    if (speed <= max) return speed;
    for (i = 0; i < 3; i++) wish[i] *= max / speed;
    return max;
}

static void accelerate(edict_t *p, const float *dir, float target, float rate)
{
    float v[3], add, gain;
    EVGET(p, velocity, v);
    add = target - dot3(v, dir);
    if (add <= 0) return;
    gain = rate < add ? rate : add;
    ma3(v, v, gain, dir);
    EVSET(p, velocity, v);
}

static void ground_friction(edict_t *p)
{
    float v[3], start[3], stop[3], speed, friction, control, scale;
    int i;
    trace_t ground;
    EVGET(p, velocity, v);
    speed = sqrtf(v[0] * v[0] + v[1] * v[1]);
    if (!speed) return;

    /* brake harder when the leading edge hangs over a drop */
    set3(start, p->v[sv.vm->f.origin].f + v[0] / speed * 16, p->v[sv.vm->f.origin + 1].f + v[1] / speed * 16,
         p->v[sv.vm->f.origin + 2].f + p->v[sv.vm->f.mins + 2].f);
    set3(stop, start[0], start[1], start[2] - 34);
    ground = sv_trace_line(start, stop, true, p);
    friction = cvar_value("sv_friction") * (ground.fraction == 1 ? cvar_value("edgefriction") : 1);

    control = speed > cvar_value("sv_stopspeed") ? speed : cvar_value("sv_stopspeed");
    scale = speed - sv.frametime * control * friction;
    scale = (scale > 0 ? scale : 0) / speed;
    for (i = 0; i < 3; i++) v[i] *= scale;
    EVSET(p, velocity, v);
}

static void swim(edict_t *p)
{
    float va[3], forward[3], right[3], wish[3], v[3], speed, slowed = 0, wishspeed, add, gain;
    int i;
    EVGET(p, v_angle, va);
    angle_vectors(va, forward, right, NULL);
    for (i = 0; i < 3; i++) wish[i] = forward[i] * sv.cmd.forward + right[i] * sv.cmd.side;
    if (!sv.cmd.forward && !sv.cmd.side && !sv.cmd.up) wish[2] -= 60;   /* sink slowly */
    else wish[2] += sv.cmd.up;
    wishspeed = cap_speed(wish) * 0.7f;

    EVGET(p, velocity, v);
    speed = len3(v);
    if (speed > 0) {
        slowed = speed - sv.frametime * speed * cvar_value("sv_friction");
        if (slowed < 0) slowed = 0;
        for (i = 0; i < 3; i++) v[i] *= slowed / speed;
    }
    /* unlike on land, the target is compared with total speed, not speed along the wish */
    add = wishspeed - slowed;
    if (wishspeed > 0 && add > 0) {
        norm3(wish);
        gain = cvar_value("sv_accelerate") * wishspeed * sv.frametime;
        if (gain > add) gain = add;
        ma3(v, v, gain, wish);
    }
    EVSET(p, velocity, v);
}

static void walk_input(edict_t *p)
{
    float angles[3], forward[3], right[3], wish[3], dir[3], wishspeed, ahead, rate;
    int i, movetype = (int)EF(p, movetype);
    EVGET(p, angles, angles);
    angle_vectors(angles, forward, right, NULL);
    /* don't back straight into a teleporter just used */
    ahead = sv.time < EF(p, teleport_time) && sv.cmd.forward < 0 ? 0 : sv.cmd.forward;
    for (i = 0; i < 3; i++) wish[i] = forward[i] * ahead + right[i] * sv.cmd.side;
    wish[2] = movetype != MOVETYPE_WALK ? sv.cmd.up : 0;
    wishspeed = cap_speed(wish);

    if (movetype == MOVETYPE_NOCLIP) {
        EVSET(p, velocity, wish);
        return;
    }
    copy3(dir, wish);
    norm3(dir);
    rate = cvar_value("sv_accelerate") * sv.frametime * wishspeed;
    if ((int)EF(p, flags) & FL_ONGROUND) {
        ground_friction(p);
        accelerate(p, dir, wishspeed, rate);
    } else {
        /* airborne: little top speed is granted, but the full rate applies, which allows air control */
        accelerate(p, dir, wishspeed < 30 ? wishspeed : 30, rate);
    }
}

/* Sideways lean from strafing, shared by the player model and the camera. */
static float strafe_roll(const float *right, const float *velocity, float max_angle, float full_speed)
{
    float side = dot3(velocity, right);
    float amount = full_speed > 0 ? fabsf(side) / full_speed : 1;
    amount = (amount < 1 ? amount : 1) * max_angle;
    return side < 0 ? -amount : amount;
}

/* Applies the current command to the player's velocity; position changes in run_player. */
void sv_steer_player(void)
{
    edict_t *p = &sv.edicts[PLAYER];
    float punch[3], look[3], angles[3], right[3], v[3], kick;
    int i;
    if (EF(p, movetype) == MOVETYPE_NONE) return;

    /* view kick fades at a constant rate */
    EVGET(p, punchangle, punch);
    kick = norm3(punch) - 10 * sv.frametime;
    if (kick < 0) kick = 0;
    for (i = 0; i < 3; i++) punch[i] *= kick;
    EVSET(p, punchangle, punch);

    if (EF(p, health) <= 0) return;

    EVGET(p, v_angle, look);
    add3(look, look, punch);
    EVGET(p, angles, angles);
    angle_vectors(angles, NULL, right, NULL);
    EVGET(p, velocity, v);
    angles[ROLL] = strafe_roll(right, v, cvar_value("cl_rollangle"), cvar_value("cl_rollspeed")) * 4;
    if (!EF(p, fixangle)) {
        angles[PITCH] = -look[PITCH] / 3;
        angles[YAW] = look[YAW];
    }
    EVSET(p, angles, angles);

    if ((int)EF(p, flags) & FL_WATERJUMP) {
        /* climbing out of water: carried forward until clear or timed out */
        if (sv.time > EF(p, teleport_time) || !EF(p, waterlevel)) {
            EF(p, flags) = (float)((int)EF(p, flags) & ~FL_WATERJUMP);
            EF(p, teleport_time) = 0;
        }
        p->v[sv.vm->f.velocity].f = p->v[sv.vm->f.movedir].f;
        p->v[sv.vm->f.velocity + 1].f = p->v[sv.vm->f.movedir + 1].f;
        return;
    }
    if (EF(p, waterlevel) >= 2 && EF(p, movetype) != MOVETYPE_NOCLIP) swim(p);
    else walk_input(p);
}

/* Records how deep the player stands in liquid: feet, waist or eyes. True if swimming. */
static bool check_water(edict_t *e)
{
    float p[3];
    float minz = e->v[sv.vm->f.mins + 2].f, maxz = e->v[sv.vm->f.maxs + 2].f;
    int feet;
    EF(e, waterlevel) = 0;
    EF(e, watertype) = CONTENTS_EMPTY;
    EVGET(e, origin, p);
    p[2] += minz + 1;
    feet = sv_contents(p);
    if (feet <= CONTENTS_WATER) {
        EF(e, watertype) = (float)feet;
        EF(e, waterlevel) = 1;
        p[2] = e->v[sv.vm->f.origin + 2].f + (minz + maxz) / 2;
        if (sv_contents(p) <= CONTENTS_WATER) {
            EF(e, waterlevel) = 2;
            p[2] = e->v[sv.vm->f.origin + 2].f + e->v[sv.vm->f.view_ofs + 2].f;
            if (sv_contents(p) <= CONTENTS_WATER) EF(e, waterlevel) = 3;
        }
    }
    return EF(e, waterlevel) > 1;
}

/* If the player ended up inside something, go back to the last good spot or search nearby. */
static void unstick(edict_t *e)
{
    float org[3], old[3], p[3];
    int x, y, z;
    EVGET(e, origin, org);
    if (!sv_is_stuck(e)) {
        EVSET(e, oldorigin, org);
        return;
    }
    EVGET(e, oldorigin, old);
    EVSET(e, origin, old);
    if (!sv_is_stuck(e)) {
        sv_link(e, true);
        return;
    }
    for (z = 0; z < 18; z++)
        for (x = -1; x <= 1; x++)
            for (y = -1; y <= 1; y++) {
                set3(p, org[0] + x, org[1] + y, org[2] + z);
                EVSET(e, origin, p);
                if (!sv_is_stuck(e)) {
                    sv_link(e, true);
                    return;
                }
            }
    EVSET(e, origin, org);
}

/* Wedged by rounding in a corner: try small sidesteps until one lets the move through. */
static int nudge(edict_t *e, const float *velocity)
{
    static const float tries[8][2] = { {2, 0}, {0, 2}, {-2, 0}, {0, -2}, {2, 2}, {-2, 2}, {2, -2}, {-2, -2} };
    static const float zero[3];
    float origin[3], step[3], v[3];
    int i, blocked;
    EVGET(e, origin, origin);
    for (i = 0; i < 8; i++) {
        set3(step, tries[i][0], tries[i][1], 0);
        push_entity(e, step);
        set3(v, velocity[0], velocity[1], 0);
        EVSET(e, velocity, v);
        blocked = slide(e, 0.1f);
        if (fabsf(origin[1] - e->v[sv.vm->f.origin + 1].f) > 4 || fabsf(origin[0] - e->v[sv.vm->f.origin].f) > 4)
            return blocked;
        EVSET(e, origin, origin);
    }
    EVSET(e, velocity, zero);
    return BLOCKED_FLOOR | BLOCKED_WALL | BLOCKED_CORNER;
}

/* Rubbing along a wall while facing into it costs speed. */
static void wall_friction(edict_t *e, const trace_t *wall)
{
    float va[3], forward[3], v[3], facing, into;
    EVGET(e, v_angle, va);
    angle_vectors(va, forward, NULL, NULL);
    facing = dot3(wall->normal, forward) + 0.5f;
    if (facing >= 0) return;
    EVGET(e, velocity, v);
    into = dot3(wall->normal, v);
    v[0] = (v[0] - wall->normal[0] * into) * (1 + facing);
    v[1] = (v[1] - wall->normal[1] * into) * (1 + facing);
    EVSET(e, velocity, v);
}

/* Walking with stair climbing: slide; if a wall stopped us, retry from one step higher. */
static void walk_move(edict_t *e)
{
    float start_org[3], start_vel[3], flat_org[3], flat_vel[3], step[3], v[3];
    bool was_on_ground = ((int)EF(e, flags) & FL_ONGROUND) != 0;
    int blocked;
    trace_t landing;

    EF(e, flags) = (float)((int)EF(e, flags) & ~FL_ONGROUND);
    EVGET(e, origin, start_org);
    EVGET(e, velocity, start_vel);
    have_wall = false;
    if (!(slide(e, sv.frametime) & BLOCKED_WALL)) return;
    if (!was_on_ground && !EF(e, waterlevel)) return;   /* no climbing in mid-air */
    if (EF(e, movetype) != MOVETYPE_WALK) return;       /* a trigger changed us mid-move */
    if ((int)EF(e, flags) & FL_WATERJUMP) return;

    EVGET(e, origin, flat_org);
    EVGET(e, velocity, flat_vel);

    EVSET(e, origin, start_org);
    set3(step, 0, 0, STEP_HEIGHT);
    push_entity(e, step);
    set3(v, start_vel[0], start_vel[1], 0);
    EVSET(e, velocity, v);
    blocked = slide(e, sv.frametime);

    if (blocked) {
        bool stuck = fabsf(start_org[1] - e->v[sv.vm->f.origin + 1].f) < 0.03125f &&
                     fabsf(start_org[0] - e->v[sv.vm->f.origin].f) < 0.03125f;
        if (stuck) blocked = nudge(e, start_vel);
        if ((blocked & BLOCKED_WALL) && have_wall) wall_friction(e, &wall_trace);
    }

    set3(step, 0, 0, -STEP_HEIGHT + start_vel[2] * sv.frametime);
    landing = push_entity(e, step);
    if (landing.normal[2] > 0.7f) {
        if (EF(e, solid) == SOLID_BSP && landing.ent) {
            EF(e, flags) = (float)((int)EF(e, flags) | FL_ONGROUND);
            EI(e, groundentity) = landing.ent->index;
        }
    } else {
        /* came down on something too steep to stand on: the climb isn't valid */
        EVSET(e, origin, flat_org);
        EVSET(e, velocity, flat_vel);
    }
}

static void call_hook(edict_t *e, int fn)
{
    GF(time) = (float)sv.time;
    GI(self) = e->index;
    vm_execute(sv.vm, fn);
}

/* The player's turn in the physics loop, bracketed by the game's own pre/post hooks. */
static void run_player(edict_t *e)
{
    int i;
    call_hook(e, sv.fn_prethink);
    limit_velocity(e);

    switch ((int)EF(e, movetype)) {
    case MOVETYPE_NONE:
        if (!think(e)) return;
        break;
    case MOVETYPE_WALK:
        if (!think(e)) return;
        if (!check_water(e) && !((int)EF(e, flags) & FL_WATERJUMP)) add_gravity(e);
        unstick(e);
        walk_move(e);
        break;
    case MOVETYPE_TOSS:
    case MOVETYPE_BOUNCE:
        move_toss(e);
        break;
    case MOVETYPE_FLY:
        if (!think(e)) return;
        slide(e, sv.frametime);
        break;
    case MOVETYPE_NOCLIP:
        if (!think(e)) return;
        for (i = 0; i < 3; i++) e->v[sv.vm->f.origin + i].f += sv.frametime * e->v[sv.vm->f.velocity + i].f;
        break;
    default:
        vm_error(sv.vm, "the player has unknown movement type %d", (int)EF(e, movetype));
    }
    sv_link(e, true);
    call_hook(e, sv.fn_postthink);
}

void sv_physics(void)
{
    int i;
    GI(self) = 0;
    GI(other) = 0;
    GF(time) = (float)sv.time;
    vm_execute(sv.vm, sv.fn_startframe);

    /* the count is re-read because entities spawned this frame also move this frame */
    for (i = 0; i < sv.num_edicts; i++) {
        edict_t *e = &sv.edicts[i];
        if (e->free) continue;
        if (GF(force_retouch)) sv_link(e, true);
        if (i == PLAYER) {
            if (sv.player_spawned) run_player(e);
            continue;
        }
        switch ((int)EF(e, movetype)) {
        case MOVETYPE_PUSH: move_pusher(e); break;
        case MOVETYPE_NONE: think(e); break;
        case MOVETYPE_NOCLIP: move_noclip(e); break;
        case MOVETYPE_STEP: move_step(e); break;
        case MOVETYPE_TOSS:
        case MOVETYPE_BOUNCE:
        case MOVETYPE_FLY:
        case MOVETYPE_FLYMISSILE: move_toss(e); break;
        default: vm_error(sv.vm, "entity %d has unknown movement type %d", i, (int)EF(e, movetype));
        }
    }
    if (GF(force_retouch)) GF(force_retouch)--;
    sv.time += sv.frametime;
}

/* ---- monster movement ------------------------------------------------------ */

#define RAD ((float)(QPI / 180))

/* True if the ground under the entity's footprint is close enough at all four corners. */
bool sv_has_footing(edict_t *e)
{
    float x[2], y[2], base, a[3], b[3], mid;
    int i, k;
    trace_t tr;
    bool all_solid = true;
    for (k = 0; k < 2; k++) {
        const eval_t *m = &e->v[k ? sv.vm->f.maxs : sv.vm->f.mins];
        x[k] = e->v[sv.vm->f.origin].f + m[0].f;
        y[k] = e->v[sv.vm->f.origin + 1].f + m[1].f;
    }
    base = e->v[sv.vm->f.origin + 2].f + e->v[sv.vm->f.mins + 2].f;

    /* cheap test first: solid world directly under every corner */
    for (i = 0; i < 4; i++) {
        set3(a, x[i >> 1], y[i & 1], base - 1);
        if (sv_contents(a) != CONTENTS_SOLID) all_solid = false;
    }
    if (all_solid) return true;

    set3(a, (x[0] + x[1]) / 2, (y[0] + y[1]) / 2, base);
    set3(b, a[0], a[1], base - 2 * STEP_HEIGHT);
    tr = sv_trace_line(a, b, true, e);
    if (tr.fraction == 1) return false;
    mid = tr.end[2];
    for (i = 0; i < 4; i++) {
        set3(a, x[i >> 1], y[i & 1], base);
        set3(b, a[0], a[1], base - 2 * STEP_HEIGHT);
        tr = sv_trace_line(a, b, true, e);
        if (tr.fraction == 1 || mid - tr.end[2] > STEP_HEIGHT) return false;
    }
    return true;
}

/* Tries to move a monster, following the floor up and down steps and refusing to
 * walk off ledges. The entity is left where it was if the move isn't allowed. */
bool sv_step_move(edict_t *e, const float *delta, bool relink)
{
    float from[3], mins[3], maxs[3], to[3], high[3], low[3];
    trace_t tr;
    bool partial;
    int i;

    EVGET(e, origin, from);
    EVGET(e, mins, mins);
    EVGET(e, maxs, maxs);

    if ((int)EF(e, flags) & (FL_SWIM | FL_FLY)) {
        /* drift toward the enemy's height; if that way is blocked, try staying level */
        int enemy = EI(e, enemy);
        for (i = enemy ? 0 : 1; i < 2; i++) {
            add3(to, from, delta);
            if (i == 0) {
                float dz = from[2] - sv_edict(enemy)->v[sv.vm->f.origin + 2].f;
                if (dz > 40) to[2] -= 8;
                if (dz < 30) to[2] += 8;
            }
            tr = sv_move(from, mins, maxs, to, MOVE_NORMAL, e);
            if (tr.fraction != 1) continue;
            if (((int)EF(e, flags) & FL_SWIM) && sv_contents(tr.end) == CONTENTS_EMPTY) return false;  /* fish stay wet */
            EVSET(e, origin, tr.end);
            if (relink) sv_link(e, true);
            return true;
        }
        return false;
    }

    /* come down from one step above the destination onto whatever is there */
    add3(high, from, delta);
    high[2] += STEP_HEIGHT;
    set3(low, high[0], high[1], high[2] - 2 * STEP_HEIGHT);
    tr = sv_move(high, mins, maxs, low, MOVE_NORMAL, e);
    if (tr.allsolid) return false;
    if (tr.startsolid) {
        high[2] -= STEP_HEIGHT;
        tr = sv_move(high, mins, maxs, low, MOVE_NORMAL, e);
        if (tr.allsolid || tr.startsolid) return false;
    }
    partial = ((int)EF(e, flags) & FL_PARTIALGROUND) != 0;
    if (tr.fraction == 1) {
        if (!partial) return false;     /* would walk off an edge */
        /* the floor was pulled out from under it: let it go and fall */
        add3(to, from, delta);
        EVSET(e, origin, to);
        if (relink) sv_link(e, true);
        EF(e, flags) = (float)((int)EF(e, flags) & ~FL_ONGROUND);
        return true;
    }

    EVSET(e, origin, tr.end);
    if (!sv_has_footing(e)) {
        if (partial) {
            if (relink) sv_link(e, true);
            return true;
        }
        EVSET(e, origin, from);
        return false;
    }
    if (partial) EF(e, flags) = (float)((int)EF(e, flags) & ~FL_PARTIALGROUND);
    EI(e, groundentity) = tr.ent->index;
    if (relink) sv_link(e, true);
    return true;
}

/* Turns toward ideal_yaw, limited by the entity's turn rate. */
void sv_change_yaw(edict_t *e)
{
    float current = angle_mod(e->v[sv.vm->f.angles + 1].f), ideal = EF(e, ideal_yaw), turn, speed;
    if (current == ideal) return;
    turn = ideal - current;
    if (ideal > current) {
        if (turn >= 180) turn -= 360;
    } else if (turn <= -180) {
        turn += 360;
    }
    speed = EF(e, yaw_speed);
    turn = clampf(turn, -speed, speed);
    e->v[sv.vm->f.angles + 1].f = angle_mod(current + turn);
}

static bool step_toward(edict_t *e, float yaw, float dist)
{
    float from[3], delta[3], off;
    bool moved;
    EF(e, ideal_yaw) = yaw;
    sv_change_yaw(e);
    EVGET(e, origin, from);
    set3(delta, cosf(yaw * RAD) * dist, sinf(yaw * RAD) * dist, 0);
    moved = sv_step_move(e, delta, false);
    if (moved) {
        /* still facing well away from the direction of travel: turn on the spot instead */
        off = e->v[sv.vm->f.angles + 1].f - EF(e, ideal_yaw);
        if (off > 45 && off < 315) EVSET(e, origin, from);
    }
    sv_link(e, true);
    return moved;
}

/* Picks a new heading toward the goal, working outward from the direct route. */
static void choose_heading(edict_t *e, edict_t *goal, float dist)
{
    float old = angle_mod((float)((int)(EF(e, ideal_yaw) / 45) * 45));
    float reverse = angle_mod(old - 180);
    float dx = goal->v[sv.vm->f.origin].f - e->v[sv.vm->f.origin].f;
    float dy = goal->v[sv.vm->f.origin + 1].f - e->v[sv.vm->f.origin + 1].f;
    float first = dx > 10 ? 0 : dx < -10 ? 180 : -1;
    float second = dy < -10 ? 270 : dy > 10 ? 90 : -1;
    bool clockwise;
    int i;

    if (first != -1 && second != -1) {
        float diagonal = first == 0 ? (second == 90 ? 45 : 315) : second == 90 ? 135 : 215;
        if (diagonal != reverse && step_toward(e, diagonal, dist)) return;
    }
    if ((q_rand() & 1) || abs((int)dy) > abs((int)dx)) {
        float t = first;
        first = second;
        second = t;
    }
    if (first != -1 && first != reverse && step_toward(e, first, dist)) return;
    if (second != -1 && second != reverse && step_toward(e, second, dist)) return;

    /* no direct path: keep going, then sweep all directions, then turn back */
    if (step_toward(e, old, dist)) return;
    clockwise = (q_rand() & 1) != 0;
    for (i = 0; i < 8; i++) {
        float yaw = (float)(clockwise ? i * 45 : 315 - i * 45);
        if (yaw != reverse && step_toward(e, yaw, dist)) return;
    }
    if (step_toward(e, reverse, dist)) return;

    EF(e, ideal_yaw) = old;
    /* nowhere to go: if the floor has gone missing, allow standing on what's left of it */
    if (!sv_has_footing(e)) EF(e, flags) = (float)((int)EF(e, flags) | FL_PARTIALGROUND);
}

static bool within_reach(edict_t *e, edict_t *goal, float dist)
{
    int i;
    for (i = 0; i < 3; i++) {
        if (goal->v[sv.vm->f.absmin + i].f > e->v[sv.vm->f.absmax + i].f + dist) return false;
        if (goal->v[sv.vm->f.absmax + i].f < e->v[sv.vm->f.absmin + i].f - dist) return false;
    }
    return true;
}

/* One stride toward the current goal; returns quietly when airborne or already there. */
void sv_move_to_goal(edict_t *e, float dist)
{
    edict_t *goal;
    if (!((int)EF(e, flags) & (FL_ONGROUND | FL_FLY | FL_SWIM))) {
        vm_ret_f(sv.vm, 0);
        return;
    }
    goal = sv_edict(EI(e, goalentity));
    if (EI(e, enemy) && within_reach(e, goal, dist)) return;
    if ((q_rand() & 3) == 1 || !step_toward(e, EF(e, ideal_yaw), dist)) choose_heading(e, goal, dist);
}
