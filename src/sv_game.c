/* The engine functions compiled game logic calls by number. */
#include "server.h"

#define DEG ((float)(180 / QPI))

static edict_t *arg_ent(vm_t *vm, int i) { return sv_edict(vm_arg_i(vm, i)); }
static edict_t *self_ent(void) { return sv_edict(GI(self)); }

/* Whole-degree heading of a vector, 0..359. */
static float yaw_of(float x, float y)
{
    int yaw;
    if (!x && !y) return 0;
    yaw = (int)(atan2f(y, x) * DEG);
    return (float)(yaw < 0 ? yaw + 360 : yaw);
}

/* Print builtins take their text in several pieces. */
static const char *arg_text(vm_t *vm, int first)
{
    static char text[2048];
    int i;
    text[0] = 0;
    for (i = first; i < vm->argc && i < 8; i++) q_strlcat(text, vm_arg_str(vm, i), sizeof(text));
    return text;
}

static void resize(edict_t *e, const float *mins, const float *maxs)
{
    float size[3];
    int i;
    for (i = 0; i < 3; i++)
        if (mins[i] > maxs[i]) vm_error(sv.vm, "setsize with mins greater than maxs");
    sub3(size, maxs, mins);
    EVSET(e, mins, mins);
    EVSET(e, maxs, maxs);
    EVSET(e, size, size);
    sv_link(e, false);
}

static void b_makevectors(vm_t *vm)
{
    float a[3], f[3], r[3], u[3];
    vm_arg_vec(vm, 0, a);
    angle_vectors(a, f, r, u);
    ev_set(&vm->g[vm->gl.v_forward], f);
    ev_set(&vm->g[vm->gl.v_right], r);
    ev_set(&vm->g[vm->gl.v_up], u);
}

static void b_setorigin(vm_t *vm)
{
    edict_t *e = arg_ent(vm, 0);
    float p[3];
    vm_arg_vec(vm, 1, p);
    EVSET(e, origin, p);
    sv_link(e, false);
}

static void b_setmodel(vm_t *vm)
{
    static const float zero[3];
    edict_t *e = arg_ent(vm, 0);
    const char *name = vm_arg_str(vm, 1);
    int index = sv_model_index(name);
    model_t *m;
    if (index < 0) vm_error(vm, "setmodel: \"%s\" was never precached", name);
    EI(e, model) = vm_arg_i(vm, 1);
    EF(e, modelindex) = (float)index;
    m = sv.models[index];
    if (m) resize(e, m->mins, m->maxs);
    else resize(e, zero, zero);
}

static void b_setsize(vm_t *vm)
{
    float a[3], b[3];
    vm_arg_vec(vm, 1, a);
    vm_arg_vec(vm, 2, b);
    resize(arg_ent(vm, 0), a, b);
}

static void b_break(vm_t *vm) { vm_error(vm, "breakpoint reached in game logic"); }
static void b_random(vm_t *vm) { vm_ret_f(vm, q_random()); }

static void b_sound(vm_t *vm)
{
    sv_start_sound(arg_ent(vm, 0), (int)vm_arg_f(vm, 1), vm_arg_str(vm, 2), (int)(vm_arg_f(vm, 3) * 255), vm_arg_f(vm, 4));
}

static void b_normalize(vm_t *vm)
{
    float v[3];
    vm_arg_vec(vm, 0, v);
    norm3(v);
    vm_ret_vec(vm, v[0], v[1], v[2]);
}

static void b_error(vm_t *vm) { vm_error(vm, "%s", arg_text(vm, 0)); }

static void b_objerror(vm_t *vm)
{
    edict_t *e = self_ent();
    con_printf("Game logic error on \"%s\" #%d: %s\n", vm_string(vm, EI(e, classname)), e->index, arg_text(vm, 0));
    sv_remove(e);
}

static void b_vlen(vm_t *vm)
{
    float v[3];
    vm_arg_vec(vm, 0, v);
    vm_ret_f(vm, len3(v));
}

static void b_vectoyaw(vm_t *vm)
{
    float v[3];
    vm_arg_vec(vm, 0, v);
    vm_ret_f(vm, yaw_of(v[0], v[1]));
}

static void b_spawn(vm_t *vm) { vm_ret_i(vm, sv_alloc()->index); }
static void b_remove(vm_t *vm) { sv_remove(arg_ent(vm, 0)); }

static void b_traceline(vm_t *vm)
{
    float a[3], b[3];
    trace_t t;
    vm_arg_vec(vm, 0, a);
    vm_arg_vec(vm, 1, b);
    t = sv_trace_line(a, b, vm_arg_f(vm, 2) != 0, arg_ent(vm, 3));
    GF(trace_allsolid) = t.allsolid;
    GF(trace_startsolid) = t.startsolid;
    GF(trace_fraction) = t.fraction;
    GF(trace_inwater) = t.inwater;
    GF(trace_inopen) = t.inopen;
    ev_set(&vm->g[vm->gl.trace_endpos], t.end);
    ev_set(&vm->g[vm->gl.trace_plane_normal], t.normal);
    GF(trace_plane_dist) = t.dist;
    GI(trace_ent) = t.ent ? t.ent->index : 0;
}

static void b_checkclient(vm_t *vm) { vm_ret_i(vm, sv_visible_player(self_ent())); }

static void b_find(vm_t *vm)
{
    int field = vm_arg_i(vm, 1), i;
    const char *wanted = vm_arg_str(vm, 2);
    if (field >= 0 && field < vm->words) {
        for (i = vm_arg_i(vm, 0) + 1; i > 0 && i < sv.num_edicts; i++) {
            edict_t *e = &sv.edicts[i];
            if (!e->free && e->v[field].i && !strcmp(vm_string(vm, e->v[field].i), wanted)) {
                vm_ret_i(vm, i);
                return;
            }
        }
    }
    vm_ret_i(vm, 0);
}

static void b_precache_sound(vm_t *vm)
{
    sv_precache_sound(vm_arg_str(vm, 0));
    vm_ret_i(vm, vm_arg_i(vm, 0));
}

static void b_precache_model(vm_t *vm)
{
    sv_precache_model(vm_arg_str(vm, 0));
    vm_ret_i(vm, vm_arg_i(vm, 0));
}

static void b_precache_file(vm_t *vm) { vm_ret_i(vm, vm_arg_i(vm, 0)); }

static void b_stuffcmd(vm_t *vm)
{
    if (vm_arg_i(vm, 0) != PLAYER) return;
    msg_byte(&sv.reliable, SVC_STUFFTEXT);
    msg_string(&sv.reliable, vm_arg_str(vm, 1));
}

/* Matches come back as a list threaded through the `chain` field. */
static void b_findradius(vm_t *vm)
{
    float org[3], radius = vm_arg_f(vm, 1);
    int i, k, chain = 0;
    vm_arg_vec(vm, 0, org);
    for (i = 1; i < sv.num_edicts; i++) {
        edict_t *e = &sv.edicts[i];
        float d[3];
        if (e->free || EF(e, solid) == SOLID_NOT) continue;
        for (k = 0; k < 3; k++)
            d[k] = org[k] - (e->v[vm->f.origin + k].f + (e->v[vm->f.mins + k].f + e->v[vm->f.maxs + k].f) * 0.5f);
        if (len3(d) > radius) continue;
        EI(e, chain) = chain;
        chain = i;
    }
    vm_ret_i(vm, chain);
}

static void b_bprint(vm_t *vm) { sv_print_player(arg_text(vm, 0)); }
static void b_sprint(vm_t *vm) { if (vm_arg_i(vm, 0) == PLAYER) sv_print_player(arg_text(vm, 1)); }
static void b_dprint(vm_t *vm) { con_dprintf("%s", arg_text(vm, 0)); }

static void b_ftos(vm_t *vm)
{
    float v = vm_arg_f(vm, 0);
    char text[64];
    if (v == (float)(int)v) snprintf(text, sizeof(text), "%d", (int)v);
    else snprintf(text, sizeof(text), "%5.1f", v);
    vm_ret_i(vm, vm_temp_string(vm, text));
}

static void b_vtos(vm_t *vm)
{
    float v[3];
    char text[128];
    vm_arg_vec(vm, 0, v);
    snprintf(text, sizeof(text), "'%5.1f %5.1f %5.1f'", v[0], v[1], v[2]);
    vm_ret_i(vm, vm_temp_string(vm, text));
}

static void b_ignore(vm_t *vm) { (void)vm; }

static void b_walkmove(vm_t *vm)
{
    edict_t *e = self_ent();
    float yaw, dist, delta[3];
    int saved;
    bool moved;
    if (!((int)EF(e, flags) & (FL_ONGROUND | FL_FLY | FL_SWIM))) {
        vm_ret_f(vm, 0);
        return;
    }
    yaw = vm_arg_f(vm, 0) / DEG;
    dist = vm_arg_f(vm, 1);
    set3(delta, cosf(yaw) * dist, sinf(yaw) * dist, 0);
    saved = GI(self);
    moved = sv_step_move(e, delta, true);
    GI(self) = saved;
    vm_ret_f(vm, moved);
}

static void b_droptofloor(vm_t *vm)
{
    edict_t *e = self_ent();
    float from[3], to[3], mins[3], maxs[3];
    trace_t t;
    EVGET(e, origin, from);
    set3(to, from[0], from[1], from[2] - 256);
    EVGET(e, mins, mins);
    EVGET(e, maxs, maxs);
    t = sv_move(from, mins, maxs, to, MOVE_NORMAL, e);
    if (t.fraction == 1 || t.allsolid) {
        vm_ret_f(vm, 0);
        return;
    }
    EVSET(e, origin, t.end);
    sv_link(e, false);
    EF(e, flags) = (float)((int)EF(e, flags) | FL_ONGROUND);
    EI(e, groundentity) = t.ent->index;
    vm_ret_f(vm, 1);
}

static void b_lightstyle(vm_t *vm) { sv_set_lightstyle((int)vm_arg_f(vm, 0), vm_arg_str(vm, 1)); }
static void b_rint(vm_t *vm) { float v = vm_arg_f(vm, 0); vm_ret_f(vm, (float)(int)(v > 0 ? v + 0.5f : v - 0.5f)); }
static void b_floor(vm_t *vm) { vm_ret_f(vm, floorf(vm_arg_f(vm, 0))); }
static void b_ceil(vm_t *vm) { vm_ret_f(vm, ceilf(vm_arg_f(vm, 0))); }
static void b_checkbottom(vm_t *vm) { vm_ret_f(vm, sv_has_footing(arg_ent(vm, 0))); }

static void b_pointcontents(vm_t *vm)
{
    float p[3];
    vm_arg_vec(vm, 0, p);
    vm_ret_f(vm, (float)sv_contents(p));
}

static void b_fabs(vm_t *vm) { vm_ret_f(vm, fabsf(vm_arg_f(vm, 0))); }

/* Vertical auto-aim: straight ahead if that hits something, otherwise the best target nearby. */
static void b_aim(vm_t *vm)
{
    edict_t *shooter = arg_ent(vm, 0), *best = NULL;
    float forward[3], start[3], far[3], best_dot = cvar_value("sv_aim"), to[3], out[3], reach;
    int i, k;
    trace_t t;
    ev_get(&vm->g[vm->gl.v_forward], forward);
    EVGET(shooter, origin, start);
    start[2] += 20;
    ma3(far, start, 2048, forward);
    t = sv_trace_line(start, far, false, shooter);
    if (t.ent && EF(t.ent, takedamage) == 2) {
        vm_ret_vec(vm, forward[0], forward[1], forward[2]);
        return;
    }
    for (i = 1; i < sv.num_edicts; i++) {
        edict_t *e = &sv.edicts[i];
        float middle[3], dir[3], d;
        if (e->free || e == shooter || EF(e, takedamage) != 2) continue;
        for (k = 0; k < 3; k++)
            middle[k] = e->v[vm->f.origin + k].f + 0.5f * (e->v[vm->f.mins + k].f + e->v[vm->f.maxs + k].f);
        sub3(dir, middle, start);
        norm3(dir);
        d = dot3(dir, forward);
        if (d < best_dot) continue;
        if (sv_trace_line(start, middle, false, shooter).ent == e) {
            best_dot = d;
            best = e;
        }
    }
    if (!best) {
        vm_ret_vec(vm, forward[0], forward[1], forward[2]);
        return;
    }
    for (k = 0; k < 3; k++) to[k] = best->v[vm->f.origin + k].f - shooter->v[vm->f.origin + k].f;
    reach = dot3(to, forward);
    set3(out, forward[0] * reach, forward[1] * reach, to[2]);
    norm3(out);
    vm_ret_vec(vm, out[0], out[1], out[2]);
}

static void b_cvar(vm_t *vm) { vm_ret_f(vm, cvar_value(vm_arg_str(vm, 0))); }
static void b_localcmd(vm_t *vm) { host_queue_command(vm_arg_str(vm, 0)); }

static void b_nextent(vm_t *vm)
{
    int i = vm_arg_i(vm, 0) + 1;
    while (i > 0 && i < sv.num_edicts && sv.edicts[i].free) i++;
    vm_ret_i(vm, i > 0 && i < sv.num_edicts ? i : 0);
}

static void b_particle(vm_t *vm)
{
    float org[3], dir[3];
    msg_t *m = &sv.datagram;
    int i;
    vm_arg_vec(vm, 0, org);
    vm_arg_vec(vm, 1, dir);
    msg_byte(m, SVC_PARTICLE);
    for (i = 0; i < 3; i++) msg_coord(m, org[i]);
    for (i = 0; i < 3; i++) msg_byte(m, clampi((int)(dir[i] * 16), -128, 127));
    msg_byte(m, (int)vm_arg_f(vm, 3));
    msg_byte(m, (int)vm_arg_f(vm, 2));
}

static void b_changeyaw(vm_t *vm) { (void)vm; sv_change_yaw(self_ent()); }

static void b_vectoangles(vm_t *vm)
{
    float v[3];
    int pitch;
    vm_arg_vec(vm, 0, v);
    if (!v[0] && !v[1]) {
        vm_ret_vec(vm, v[2] > 0 ? 90.0f : 270.0f, 0, 0);
        return;
    }
    pitch = (int)(atan2f(v[2], sqrtf(v[0] * v[0] + v[1] * v[1])) * DEG);
    vm_ret_vec(vm, (float)(pitch < 0 ? pitch + 360 : pitch), yaw_of(v[0], v[1]), 0);
}

static msg_t *write_target(vm_t *vm)
{
    switch ((int)vm_arg_f(vm, 0)) {
    case 0: return &sv.datagram;
    case 1: case 2: return &sv.reliable;
    case 3: return &sv.signon;
    default: vm_error(vm, "message written to an unknown destination");
    }
}

static void b_writebyte(vm_t *vm) { msg_byte(write_target(vm), (int)vm_arg_f(vm, 1)); }
static void b_writeshort(vm_t *vm) { msg_short(write_target(vm), (int)vm_arg_f(vm, 1)); }
static void b_writelong(vm_t *vm) { msg_long(write_target(vm), (int)vm_arg_f(vm, 1)); }
static void b_writecoord(vm_t *vm) { msg_coord(write_target(vm), vm_arg_f(vm, 1)); }
static void b_writeangle(vm_t *vm) { msg_angle(write_target(vm), vm_arg_f(vm, 1)); }
static void b_writestring(vm_t *vm) { msg_string(write_target(vm), vm_arg_str(vm, 1)); }
static void b_writeentity(vm_t *vm) { msg_short(write_target(vm), vm_arg_i(vm, 1)); }

static void b_movetogoal(vm_t *vm) { sv_move_to_goal(self_ent(), vm_arg_f(vm, 0)); }

/* Decoration that never changes: hand it to the client once and free the slot. */
static void b_makestatic(vm_t *vm)
{
    edict_t *e = arg_ent(vm, 0);
    msg_t *m = &sv.signon;
    int i, model = sv_model_index(vm_string(vm, EI(e, model)));
    if (model > 255) {
        msg_byte(m, SVC_SPAWNSTATIC2);
        msg_byte(m, B_LARGEMODEL);
        msg_short(m, model);
    } else {
        msg_byte(m, SVC_SPAWNSTATIC);
        msg_byte(m, model > 0 ? model : 0);
    }
    msg_byte(m, (int)EF(e, frame));
    msg_byte(m, (int)EF(e, colormap));
    msg_byte(m, (int)EF(e, skin));
    for (i = 0; i < 3; i++) {
        msg_coord(m, e->v[vm->f.origin + i].f);
        msg_angle(m, e->v[vm->f.angles + i].f);
    }
    sv_remove(e);
}

static void b_changelevel(vm_t *vm)
{
    char line[128];
    if (sv.change_requested) return;    /* several triggers can fire on the same frame */
    sv.change_requested = true;
    snprintf(line, sizeof(line), "changelevel \"%s\"\n", vm_arg_str(vm, 0));
    host_queue_command(line);
}

static void b_cvar_set(vm_t *vm) { cvar_set(vm_arg_str(vm, 0), vm_arg_str(vm, 1)); }

static void b_centerprint(vm_t *vm)
{
    if (vm_arg_i(vm, 0) != PLAYER) return;
    msg_byte(&sv.reliable, SVC_CENTERPRINT);
    msg_string(&sv.reliable, arg_text(vm, 1));
}

static void b_ambientsound(vm_t *vm)
{
    const char *name = vm_arg_str(vm, 1);
    int index = sv_sound_index(name), i;
    float org[3];
    msg_t *m = &sv.signon;
    if (index < 0) {
        con_dprintf("ambientsound: \"%s\" was never precached\n", name);
        return;
    }
    vm_arg_vec(vm, 0, org);
    msg_byte(m, index > 255 ? SVC_SPAWNSTATICSOUND2 : SVC_SPAWNSTATICSOUND);
    for (i = 0; i < 3; i++) msg_coord(m, org[i]);
    if (index > 255) msg_short(m, index);
    else msg_byte(m, index);
    msg_byte(m, (int)(vm_arg_f(vm, 2) * 255));
    msg_byte(m, (int)(vm_arg_f(vm, 3) * 64));
}

static void b_setspawnparms(vm_t *vm)
{
    int i;
    if (vm_arg_i(vm, 0) != PLAYER) vm_error(vm, "setspawnparms on something that is not a player");
    for (i = 0; i < NUM_PARMS; i++) vm->g[vm->gl.parm1 + i].f = sv.spawn_parms[i];
}

const builtin_t sv_builtins[] = {
    NULL, b_makevectors, b_setorigin, b_setmodel, b_setsize, NULL, b_break, b_random, b_sound, b_normalize,
    b_error, b_objerror, b_vlen, b_vectoyaw, b_spawn, b_remove, b_traceline, b_checkclient, b_find, b_precache_sound,
    b_precache_model, b_stuffcmd, b_findradius, b_bprint, b_sprint, b_dprint, b_ftos, b_vtos, b_ignore, b_ignore,
    b_ignore, b_ignore, b_walkmove, NULL, b_droptofloor, b_lightstyle, b_rint, b_floor, b_ceil, NULL,
    b_checkbottom, b_pointcontents, NULL, b_fabs, b_aim, b_cvar, b_localcmd, b_nextent, b_particle, b_changeyaw,
    NULL, b_vectoangles, b_writebyte, b_writebyte, b_writeshort, b_writelong, b_writecoord, b_writeangle,
    b_writestring, b_writeentity,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, b_movetogoal, b_precache_file, b_makestatic,
    b_changelevel, NULL, b_cvar_set, b_centerprint, b_ambientsound, b_precache_model, b_precache_sound,
    b_precache_file, b_setspawnparms
};
const int sv_num_builtins = COUNTOF(sv_builtins);
