/* Parsing of server messages, interpolation, temporary effects and particles. */
#include "client.h"

client_t cl;

void cl_reset(void)
{
    memset(&cl, 0, sizeof(cl));
    cl.viewheight = DEFAULT_VIEWHEIGHT;
    cl.viewentity = 1;
}

static entity_t *entity(int n)
{
    if (n < 0 || n >= MAX_CL_ENTITIES) host_error("bad entity number %d in server message", n);
    while (cl.num_entities <= n) cl.entities[cl.num_entities++].updated = -1;
    return &cl.entities[n];
}

/* ---- particles ------------------------------------------------------------ */

enum { P_STATIC, P_FALL, P_FIRE, P_BURST, P_BURST2, P_TAR, P_TARFLAT };

/* palette walks for cooling embers: bright yellow through red to smoke */
static const uint8_t ramp_fast[8] = { 0x6f, 0x6d, 0x6b, 0x69, 0x67, 0x65, 0x63, 0x61 };
static const uint8_t ramp_slow[8] = { 0x6f, 0x6e, 0x6d, 0x6c, 0x6b, 0x6a, 0x68, 0x66 };
static const uint8_t ramp_smoke[6] = { 0x6d, 0x6b, 6, 5, 4, 3 };

static particle_t *add_particle(int kind, int color, double die)
{
    particle_t *p;
    if (cl.num_particles >= MAX_PARTICLES) return NULL;
    p = &cl.particles[cl.num_particles++];
    memset(p, 0, sizeof(*p));
    p->kind = (uint8_t)kind;
    p->color = (uint8_t)color;
    p->die = (float)die;
    return p;
}

static void ramp_to(particle_t *p, float by, const uint8_t *colors, int n, float time)
{
    int step;
    p->ramp += by;
    step = (int)p->ramp;
    if (step >= n) p->die = time - 1;
    else p->color = colors[step];
}

void cl_update_effects(float time, float dt, float gravity)
{
    float fall = dt * gravity * 0.05f, drag = dt * 4;
    int i = 0, k;
    while (i < cl.num_particles) {
        particle_t *p = &cl.particles[i];
        float *v = p->velocity;
        if (p->die < time) {
            *p = cl.particles[--cl.num_particles];
            continue;
        }
        ma3(p->origin, p->origin, dt, v);
        switch (p->kind) {
        case P_FALL: v[2] -= fall; break;
        case P_FIRE:
            ramp_to(p, dt * 5, ramp_smoke, 6, time);
            v[2] += fall;
            break;
        case P_BURST:
            ramp_to(p, dt * 10, ramp_fast, 8, time);
            for (k = 0; k < 3; k++) v[k] += v[k] * drag;
            v[2] -= fall;
            break;
        case P_BURST2:
            ramp_to(p, dt * 15, ramp_slow, 8, time);
            for (k = 0; k < 3; k++) v[k] -= v[k] * dt;
            v[2] -= fall;
            break;
        case P_TAR:
            for (k = 0; k < 3; k++) v[k] += v[k] * drag;
            v[2] -= fall;
            break;
        case P_TARFLAT:
            for (k = 0; k < 2; k++) v[k] -= v[k] * drag;
            v[2] -= fall;
            break;
        }
        i++;
    }
    for (i = 0; i < MAX_DLIGHTS; i++) {
        dlight_t *l = &cl.lights[i];
        if (l->die >= time && l->radius > 0) {
            l->radius -= dt * l->decay;
            if (l->radius < 0) l->radius = 0;
        }
    }
}

/* generic puff used for bullet hits, blood and sparks */
static void puff(const float *org, const float *dir, int color, int count)
{
    int i, k;
    for (i = 0; i < count; i++) {
        particle_t *p = add_particle(P_FALL, (color & ~7) + (q_rand() & 7), cl.time + 0.1 * (q_rand() % 5));
        if (!p) return;
        for (k = 0; k < 3; k++) {
            p->origin[k] = org[k] + (float)((q_rand() & 15) - 8);
            p->velocity[k] = dir[k] * 15;
        }
    }
}

static void blast(particle_t *p, const float *org)
{
    int k;
    for (k = 0; k < 3; k++) {
        p->origin[k] = org[k] + (float)((q_rand() % 32) - 16);
        p->velocity[k] = (float)((q_rand() % 512) - 256);
    }
}

static void explosion(const float *org)
{
    int i;
    for (i = 0; i < 1024; i++) {
        particle_t *p = add_particle(i & 1 ? P_BURST : P_BURST2, ramp_fast[0], cl.time + 5);
        if (!p) return;
        p->ramp = (float)(q_rand() & 3);
        blast(p, org);
    }
}

static void colored_explosion(const float *org, int first, int colors)
{
    int i;
    for (i = 0; i < 512; i++) {
        particle_t *p = add_particle(P_TARFLAT, first + i % (colors > 0 ? colors : 1), cl.time + 0.3);
        if (!p) return;
        blast(p, org);
    }
}

static void tar_explosion(const float *org)
{
    int i;
    for (i = 0; i < 1024; i++) {
        double die = cl.time + 1 + (q_rand() & 8) * 0.05;
        particle_t *p = i & 1 ? add_particle(P_TAR, 66 + q_rand() % 6, die)
                              : add_particle(P_TARFLAT, 150 + q_rand() % 6, die);
        if (!p) return;
        blast(p, org);
    }
}

static void outward(float *dir, const float *at, int color, double die)
{
    particle_t *p = add_particle(P_FALL, color, die);
    float speed;
    int k;
    if (!p) return;
    norm3(dir);
    speed = (float)(50 + (q_rand() & 63));
    for (k = 0; k < 3; k++) {
        p->origin[k] = at[k];
        p->velocity[k] = dir[k] * speed;
    }
}

static void lava_splash(const float *org)
{
    int i, j;
    for (i = -16; i < 16; i++)
        for (j = -16; j < 16; j++) {
            float dir[3], at[3];
            set3(dir, (float)(j * 8 + (q_rand() & 7)), (float)(i * 8 + (q_rand() & 7)), 256);
            set3(at, org[0] + dir[0], org[1] + dir[1], org[2] + (float)(q_rand() & 63));
            outward(dir, at, 224 + (q_rand() & 7), cl.time + 2 + (q_rand() & 31) * 0.02);
        }
}

static void teleport_splash(const float *org)
{
    int i, j, k;
    for (i = -16; i < 16; i += 4)
        for (j = -16; j < 16; j += 4)
            for (k = -24; k < 32; k += 4) {
                float dir[3], at[3];
                set3(at, org[0] + i + (q_rand() & 3), org[1] + j + (q_rand() & 3), org[2] + k + (q_rand() & 3));
                set3(dir, (float)(j * 8), (float)(i * 8), (float)(k * 8));
                outward(dir, at, 7 + (q_rand() & 7), cl.time + 0.2 + (q_rand() & 7) * 0.02);
            }
}

/* cloud of orbiting sparks around an entity */
static void bright_field(const float *org)
{
    const float golden = (float)(QPI * (3 - 2.2360679775));
    int i;
    for (i = 0; i < 162; i++) {
        float z = 1 - 2 * (i + 0.5f) / 162, r = sqrtf(1 - z * z), a = i * golden + (float)cl.time;
        float reach = 64 + 16 * sinf((float)cl.time * 2 + i);
        particle_t *p = add_particle(P_STATIC, 0x6f, cl.time + 0.01);
        if (!p) return;
        set3(p->origin, org[0] + cosf(a) * r * reach, org[1] + sinf(a) * r * reach, org[2] + z * reach);
    }
}

enum { TRAIL_ROCKET, TRAIL_SMOKE, TRAIL_BLOOD, TRAIL_TRACER, TRAIL_LIGHTBLOOD, TRAIL_TRACER2, TRAIL_TRACER3 };

/* particles left behind by something that moved from `from` to `to` this frame */
static void trail(const float *from, const float *to, int type)
{
    float dir[3], at[3], left;
    float step = type == TRAIL_LIGHTBLOOD ? 6 : 3;
    int k;
    sub3(dir, to, from);
    copy3(at, from);
    for (left = norm3(dir); left > 0; left -= step) {
        particle_t *p = NULL;
        float jitter[3];
        for (k = 0; k < 3; k++) jitter[k] = at[k] + (float)(q_rand() % 6 - 3);
        switch (type) {
        case TRAIL_ROCKET:
        case TRAIL_SMOKE: {
            int ramp = (q_rand() & 3) + (type == TRAIL_SMOKE ? 2 : 0);
            p = add_particle(P_FIRE, ramp_smoke[ramp], cl.time + 2);
            if (p) { p->ramp = (float)ramp; copy3(p->origin, jitter); }
            break;
        }
        case TRAIL_BLOOD:
        case TRAIL_LIGHTBLOOD:
            p = add_particle(P_FALL, 67 + (q_rand() & 3), cl.time + 2);
            if (p) copy3(p->origin, jitter);
            break;
        case TRAIL_TRACER:
        case TRAIL_TRACER2: {
            int color = (type == TRAIL_TRACER ? 52 : 230) + ((cl.tracer_phase & 4) << 1);
            float side = cl.tracer_phase++ & 1 ? 30.0f : -30.0f;
            p = add_particle(P_STATIC, color, cl.time + 0.5);
            if (p) { copy3(p->origin, at); set3(p->velocity, side * dir[1], -side * dir[0], 0); }
            break;
        }
        case TRAIL_TRACER3:
            p = add_particle(P_STATIC, 9 * 16 + 8 + (q_rand() & 3), cl.time + 0.3);
            if (p) for (k = 0; k < 3; k++) p->origin[k] = at[k] + (float)((q_rand() & 15) - 8);
            break;
        }
        for (k = 0; k < 3; k++) at[k] += dir[k];
    }
}

/* ---- moving lights -------------------------------------------------------- */

/* one light per key, so an entity's flash replaces its previous one */
static dlight_t *alloc_light(int key, const float *origin)
{
    dlight_t *l = NULL;
    int i;
    for (i = 0; key && i < MAX_DLIGHTS; i++)
        if (cl.lights[i].key == key) { l = &cl.lights[i]; break; }
    for (i = 0; !l && i < MAX_DLIGHTS; i++)
        if (cl.lights[i].die < cl.time) l = &cl.lights[i];
    if (!l) l = &cl.lights[0];
    memset(l, 0, sizeof(*l));
    l->key = key;
    copy3(l->origin, origin);
    return l;
}

/* ---- messages ------------------------------------------------------------- */

/* large: the second form, which starts with a byte saying what is 16 bits wide */
static void read_baseline(msg_t *m, entity_state_t *s, bool large)
{
    int k, bits = large ? msg_read_u8(m) : 0;
    s->model = bits & B_LARGEMODEL ? msg_read_i16(m) & 0xffff : msg_read_u8(m);
    s->frame = bits & B_LARGEFRAME ? msg_read_i16(m) & 0xffff : msg_read_u8(m);
    s->colormap = msg_read_u8(m);
    s->skin = msg_read_u8(m);
    for (k = 0; k < 3; k++) {
        s->origin[k] = msg_read_coord(m);
        s->angles[k] = msg_read_angle(m);
    }
    if (bits & B_ALPHA) msg_read_u8(m);     /* transparency isn't drawn */
}

static model_t *model_at(int n) { return n > 0 && n < cl.num_models ? cl.models[n] : NULL; }

static bool set_model(entity_t *e, model_t *m)
{
    if (e->model == m) return false;
    e->model = m;
    e->phase = 0;
    if (m && ((m->type == MOD_ALIAS && m->alias->random_phase) || (m->type == MOD_SPRITE && m->sprite->random_phase)))
        e->phase = q_random();
    return true;
}

static void parse_server_info(msg_t *m)
{
    int version;
    snd_stop_all();
    cl_reset();
    version = msg_read_i32(m);
    if (version != PROTOCOL_VERSION && version != PROTOCOL_FITZ) {
        if (host_skip_demo(version)) {
            m->pos = m->len;    /* leave the rest unread */
            return;
        }
        host_error("message protocol %d isn't supported", version);
    }
    cl.protocol = version;
    msg_read_u8(m);     /* player slots */
    msg_read_u8(m);     /* game type */
    q_strlcpy(cl.levelname, msg_read_string(m), sizeof(cl.levelname));

    cl.num_models = 1;
    for (;;) {
        const char *s = msg_read_string(m);
        if (!*s) break;
        if (cl.num_models >= COUNTOF(cl.models)) host_error("too many models");
        if (cl.num_models == 1) {
            cl.world = mod_load_world(s);
            if (!cl.world) host_error("%s isn't available", s);
        }
        cl.models[cl.num_models++] = mod_load(s);
    }
    cl.num_sounds = 1;
    for (;;) {
        const char *s = msg_read_string(m);
        if (!*s) break;
        if (cl.num_sounds >= COUNTOF(cl.sounds)) host_error("too many sounds");
        q_strlcpy(cl.sounds[cl.num_sounds++], s, sizeof(cl.sounds[0]));
    }
    if (!cl.world) host_error("the server sent no map");
    host_level_started();
}

static const char *sound_name(int i) { return i > 0 && i < cl.num_sounds ? cl.sounds[i] : ""; }

static void parse_update(msg_t *m, int bits)
{
    entity_t *e;
    const entity_state_t *base;
    bool snap;
    int k, model;

    if (cl.signon == SIGNON_DONE - 1) cl.signon = SIGNON_DONE;  /* the first update ends the handshake */
    if (bits & U_MOREBITS) bits |= msg_read_u8(m) << 8;
    if (cl.protocol == PROTOCOL_FITZ) {
        if (bits & U_EXTEND1) bits |= msg_read_u8(m) << 16;
        if (bits & U_EXTEND2) bits |= (int)((uint32_t)msg_read_u8(m) << 24);
    }
    e = entity(bits & U_LONGENTITY ? msg_read_i16(m) : msg_read_u8(m));
    base = &e->baseline;
    snap = e->updated != cl.prevtime;
    e->updated = cl.newtime;

    model = bits & U_MODEL ? msg_read_u8(m) : base->model;
    if (!(cl.protocol == PROTOCOL_FITZ && (bits & U_MODEL2)) && set_model(e, model_at(model)) && !e->model) snap = true;
    e->frame = bits & U_FRAME ? msg_read_u8(m) : base->frame;
    if (bits & U_COLORMAP) msg_read_u8(m);
    e->skin = bits & U_SKIN ? msg_read_u8(m) : base->skin;
    e->effects = bits & U_EFFECTS ? msg_read_u8(m) : base->effects;

    copy3(e->old_origin, e->new_origin);
    copy3(e->old_angles, e->new_angles);
    for (k = 0; k < 3; k++) {
        static const int obit[3] = { U_ORIGIN1, U_ORIGIN2, U_ORIGIN3 }, abit[3] = { U_ANGLE1, U_ANGLE2, U_ANGLE3 };
        e->new_origin[k] = bits & obit[k] ? msg_read_coord(m) : base->origin[k];
        e->new_angles[k] = bits & abit[k] ? msg_read_angle(m) : base->angles[k];
    }
    if (cl.protocol == PROTOCOL_FITZ) {     /* the extra bytes follow the usual ones */
        if (bits & U_ALPHA) msg_read_u8(m);
        if (bits & U_FRAME2) e->frame = (e->frame & 255) | (msg_read_u8(m) << 8);
        if (bits & U_MODEL2) {
            model = (model & 255) | (msg_read_u8(m) << 8);
            if (set_model(e, model_at(model)) && !e->model) snap = true;
        }
        if (bits & U_LERPFINISH) msg_read_u8(m);
    }
    /* monsters move in jumps; unless told otherwise, glide between them */
    e->stepping = !snap && (bits & U_NOLERP) && cvar_value("r_smooth") != 0;
    /* straight up or down is a lift or a fall, not a footstep: move with it, no glide */
    bool vertical = !snap && e->new_origin[0] == e->old_origin[0] && e->new_origin[1] == e->old_origin[1] &&
                    e->new_origin[2] != e->old_origin[2];
    if (vertical) {
        e->stepping = false;
        copy3(e->step_to, e->new_origin);
    }
    if (e->stepping && !(e->step_to[0] || e->step_to[1] || e->step_to[2])) copy3(e->step_to, e->origin);
    if (snap) copy3(e->step_to, e->new_origin);
    if (snap || ((bits & U_NOLERP) && !e->stepping && !vertical)) {
        copy3(e->old_origin, e->new_origin);
        copy3(e->old_angles, e->new_angles);
        copy3(e->origin, e->new_origin);
        copy3(e->angles, e->new_angles);
        e->snap = true;
    }
}

static void parse_status(msg_t *m)
{
    int bits = msg_read_i16(m) & 0xffff, k, items, gained;
    if (cl.protocol == PROTOCOL_FITZ) {
        if (bits & SU_EXTEND1) bits |= msg_read_u8(m) << 16;
        if (bits & SU_EXTEND2) bits |= (int)((uint32_t)msg_read_u8(m) << 24);
    }
    cl.viewheight = bits & SU_VIEWHEIGHT ? (float)msg_read_i8(m) : DEFAULT_VIEWHEIGHT;
    cl.idealpitch = bits & SU_IDEALPITCH ? (float)msg_read_i8(m) : 0;
    copy3(cl.old_velocity, cl.new_velocity);
    for (k = 0; k < 3; k++) {
        cl.punch[k] = bits & (SU_PUNCH1 << k) ? (float)msg_read_i8(m) : 0;
        cl.new_velocity[k] = bits & (SU_VELOCITY1 << k) ? (float)msg_read_i8(m) * 16 : 0;
    }
    items = msg_read_i32(m);
    gained = items & ~cl.items;
    for (k = 0; k < 32; k++)
        if (gained & (int)(1u << k)) cl.item_time[k] = (float)cl.time;
    cl.items = items;
    cl.onground = (bits & SU_ONGROUND) != 0;

    cl.stats[STAT_WEAPONFRAME] = bits & SU_WEAPONFRAME ? msg_read_u8(m) : 0;
    cl.stats[STAT_ARMOR] = bits & SU_ARMOR ? msg_read_u8(m) : 0;
    cl.stats[STAT_WEAPON] = bits & SU_WEAPON ? msg_read_u8(m) : 0;
    cl.stats[STAT_HEALTH] = msg_read_i16(m);
    cl.stats[STAT_AMMO] = msg_read_u8(m);
    for (k = 0; k < 4; k++) cl.stats[STAT_SHELLS + k] = msg_read_u8(m);
    cl.stats[STAT_ACTIVEWEAPON] = msg_read_u8(m);
    if (cl.protocol != PROTOCOL_FITZ) return;
    if (bits & SU_WEAPON2) cl.stats[STAT_WEAPON] |= msg_read_u8(m) << 8;
    if (bits & SU_ARMOR2) cl.stats[STAT_ARMOR] |= msg_read_u8(m) << 8;
    if (bits & SU_AMMO2) cl.stats[STAT_AMMO] |= msg_read_u8(m) << 8;
    for (k = 0; k < 4; k++)
        if (bits & (SU_SHELLS2 << k)) cl.stats[STAT_SHELLS + k] |= msg_read_u8(m) << 8;
    if (bits & SU_WEAPONFRAME2) cl.stats[STAT_WEAPONFRAME] |= msg_read_u8(m) << 8;
    if (bits & SU_WEAPONALPHA) msg_read_u8(m);
}

static void parse_sound(msg_t *m)
{
    int bits = msg_read_u8(m);
    int volume = bits & SND_VOLUME ? msg_read_u8(m) : 255;
    float attenuation = bits & SND_ATTENUATION ? (float)msg_read_u8(m) / 64 : 1;
    int source = bits & SND_LARGEENTITY ? (msg_read_i16(m) & 0xffff) << 3 : msg_read_i16(m) & 0xffff;
    if (bits & SND_LARGEENTITY) source |= msg_read_u8(m) & 7;
    int index = bits & SND_LARGESOUND ? msg_read_i16(m) & 0xffff : msg_read_u8(m);
    float org[3];
    msg_read_coords(m, org);
    snd_start(source >> 3, source & 7, sound_name(index), org, volume / 255.0f, attenuation);
}

static void parse_beam(msg_t *m, const char *modelname)
{
    int ent = msg_read_i16(m), i;
    float from[3], to[3];
    beam_t *b = NULL;
    msg_read_coords(m, from);
    msg_read_coords(m, to);
    for (i = 0; i < MAX_BEAMS; i++)
        if (cl.beams[i].model && cl.beams[i].ent == ent) { b = &cl.beams[i]; break; }
    for (i = 0; !b && i < MAX_BEAMS; i++)
        if (!cl.beams[i].model || cl.beams[i].until < cl.time) b = &cl.beams[i];
    if (!b) return;
    b->ent = ent;
    b->model = mod_load(modelname);
    b->until = (float)cl.time + 0.2f;
    copy3(b->from, from);
    copy3(b->to, to);
}

static void flash(const float *at)
{
    dlight_t *l = alloc_light(0, at);
    l->radius = 350;
    l->die = (float)cl.time + 0.5f;
    l->decay = 300;
}

static void parse_temp_entity(msg_t *m)
{
    static const float none[3];
    float at[3];
    int type = msg_read_u8(m);

    switch (type) {
    case TE_LIGHTNING1: parse_beam(m, "progs/bolt.mdl"); return;
    case TE_LIGHTNING2: parse_beam(m, "progs/bolt2.mdl"); return;
    case TE_LIGHTNING3: parse_beam(m, "progs/bolt3.mdl"); return;
    case TE_BEAM: parse_beam(m, "progs/beam.mdl"); return;
    }
    msg_read_coords(m, at);
    switch (type) {
    case TE_SPIKE:
    case TE_SUPERSPIKE: {
        int roll;
        puff(at, none, 0, type == TE_SPIKE ? 10 : 20);
        roll = q_rand() & 3;
        if (q_rand() % 5) snd_start(-1, 0, "weapons/tink1.wav", at, 1, 1);
        else snd_start(-1, 0, roll == 1 ? "weapons/ric1.wav" : roll == 2 ? "weapons/ric2.wav" : "weapons/ric3.wav",
                       at, 1, 1);
        break;
    }
    case TE_GUNSHOT: puff(at, none, 0, 20); break;
    case TE_EXPLOSION:
        explosion(at);
        flash(at);
        snd_start(-1, 0, "weapons/r_exp3.wav", at, 1, 1);
        break;
    case TE_TAREXPLOSION:
        tar_explosion(at);
        snd_start(-1, 0, "weapons/r_exp3.wav", at, 1, 1);
        break;
    case TE_WIZSPIKE:
        puff(at, none, 20, 30);
        snd_start(-1, 0, "wizard/hit.wav", at, 1, 1);
        break;
    case TE_KNIGHTSPIKE:
        puff(at, none, 226, 20);
        snd_start(-1, 0, "hknight/hit.wav", at, 1, 1);
        break;
    case TE_LAVASPLASH: lava_splash(at); break;
    case TE_TELEPORT: teleport_splash(at); break;
    case TE_EXPLOSION2: {
        int first = msg_read_u8(m), count = msg_read_u8(m);
        colored_explosion(at, first, count);
        flash(at);
        snd_start(-1, 0, "weapons/r_exp3.wav", at, 1, 1);
        break;
    }
    default: host_error("unknown effect %d", type);
    }
}

static void parse_static(msg_t *m, bool large)
{
    entity_t tmp, *e = &tmp;
    float lo[3], hi[3];
    int count;
    memset(e, 0, sizeof(*e));
    read_baseline(m, &e->baseline, large);
    set_model(e, model_at(e->baseline.model));
    e->frame = e->baseline.frame;
    e->skin = e->baseline.skin;
    copy3(e->origin, e->baseline.origin);
    copy3(e->angles, e->baseline.angles);
    if (!e->model || cl.num_statics >= MAX_STATICS) return;
    add3(lo, e->origin, e->model->mins);
    add3(hi, e->origin, e->model->maxs);
    count = bsp_leafs_touching(cl.world, lo, hi, e->leafs, COUNTOF(e->leafs));
    e->num_leafs = count;
    cl.statics[cl.num_statics++] = tmp;
}

void cl_parse(msg_t *m)
{
    m->pos = 0;
    cl.onground = false;    /* until the message says otherwise */
    while (m->pos < m->len && !m->bad) {
        int cmd = msg_read_u8(m), i;
        if (cmd & U_SIGNAL) {
            parse_update(m, cmd & 127);
            continue;
        }
        switch (cmd) {
        case SVC_NOP: break;
        case SVC_TIME:
            cl.prevtime = cl.newtime;
            cl.newtime = msg_read_float(m);
            break;
        case SVC_CLIENTDATA: parse_status(m); break;
        case SVC_VERSION:
            i = msg_read_i32(m);
            if (i != PROTOCOL_VERSION) host_error("message protocol %d isn't supported", i);
            break;
        case SVC_DISCONNECT: host_server_closed(); return;
        case SVC_PRINT: con_printf("%s", msg_read_string(m)); break;
        case SVC_CENTERPRINT: host_center_print(msg_read_string(m)); break;
        case SVC_STUFFTEXT: cbuf_add(msg_read_string(m)); break;
        case SVC_DAMAGE: {
            int armor = msg_read_u8(m), blood = msg_read_u8(m);
            float from[3];
            msg_read_coords(m, from);
            cl.pain_until = (float)cl.time + 0.2f;
            view_hurt(armor, blood, from);
            break;
        }
        case SVC_SERVERINFO: parse_server_info(m); break;
        /* sky boxes and fog aren't drawn; their bytes still have to be read */
        case SVC_SKYBOX: msg_read_string(m); break;
        case SVC_BF: break;
        case SVC_FOG:
            for (i = 0; i < 4; i++) msg_read_u8(m);
            msg_read_i16(m);
            break;
        case SVC_SETANGLE:
            for (i = 0; i < 3; i++) cl.viewangles[i] = msg_read_angle(m);
            break;
        case SVC_SETVIEW:
            i = msg_read_i16(m);
            cl.viewentity = i;
            entity(i);
            break;
        case SVC_LIGHTSTYLE: {
            int style = msg_read_u8(m);
            const char *pattern = msg_read_string(m);
            if (style < CL_STYLES) q_strlcpy(cl.style_pattern[style], pattern, sizeof(cl.style_pattern[0]));
            break;
        }
        case SVC_SOUND: parse_sound(m); break;
        case SVC_STOPSOUND:
            i = msg_read_i16(m) & 0xffff;
            snd_stop(i >> 3, i & 7);
            break;
        case SVC_UPDATENAME: msg_read_u8(m); msg_read_string(m); break;
        case SVC_UPDATEFRAGS: msg_read_u8(m); msg_read_i16(m); break;
        case SVC_UPDATECOLORS: msg_read_u8(m); msg_read_u8(m); break;
        case SVC_PARTICLE: {
            float org[3], dir[3];
            int count, color, k;
            msg_read_coords(m, org);
            for (k = 0; k < 3; k++) dir[k] = (float)msg_read_i8(m) / 16;
            count = msg_read_u8(m);
            color = msg_read_u8(m);
            if (count == 255) explosion(org);
            else puff(org, dir, color, count);
            break;
        }
        case SVC_SPAWNBASELINE: {
            entity_t *e = entity(msg_read_i16(m));
            read_baseline(m, &e->baseline, false);
            break;
        }
        case SVC_SPAWNBASELINE2: {
            entity_t *e = entity(msg_read_i16(m));
            read_baseline(m, &e->baseline, true);
            break;
        }
        case SVC_SPAWNSTATIC: parse_static(m, false); break;
        case SVC_SPAWNSTATIC2: parse_static(m, true); break;
        case SVC_TEMPENTITY: parse_temp_entity(m); break;
        case SVC_SETPAUSE: cl.paused = msg_read_u8(m) != 0; break;
        case SVC_SIGNONNUM: cl.signon = msg_read_u8(m); break;
        case SVC_KILLEDMONSTER: cl.stats[STAT_MONSTERS]++; break;
        case SVC_FOUNDSECRET: cl.stats[STAT_SECRETS]++; break;
        case SVC_UPDATESTAT: {
            int stat = msg_read_u8(m), value = msg_read_i32(m);
            if (stat < STAT_COUNT) cl.stats[stat] = value;
            break;
        }
        case SVC_SPAWNSTATICSOUND:
        case SVC_SPAWNSTATICSOUND2: {
            float org[3];
            int index, volume;
            msg_read_coords(m, org);
            index = cmd == SVC_SPAWNSTATICSOUND2 ? msg_read_i16(m) & 0xffff : msg_read_u8(m);
            volume = msg_read_u8(m);
            snd_static(sound_name(index), org, (float)volume, (float)msg_read_u8(m) / 64);
            break;
        }
        case SVC_CDTRACK: msg_read_u8(m); msg_read_u8(m); break;
        case SVC_INTERMISSION:
            cl.intermission = 1;
            cl.completed_at = (float)cl.time;
            break;
        case SVC_FINALE:
        case SVC_CUTSCENE:
            cl.intermission = cmd == SVC_FINALE ? 2 : 3;
            cl.completed_at = (float)cl.time;
            host_center_print(msg_read_string(m));
            break;
        case SVC_SELLSCREEN: cbuf_add("help\n"); break;
        default: host_error("unreadable server message (code %d at byte %d)", cmd, m->pos - 1);
        }
    }
    if (m->bad) host_error("server message was cut short");
}

/* ---- per-frame ------------------------------------------------------------ */

/* Where drawing time sits between the last two updates. A local server is shown live. */
static float blend(bool live)
{
    float span = cl.newtime - cl.prevtime, f;
    if (span == 0 || live) {
        cl.time = cl.newtime;
        return 1;
    }
    if (span > 0.1f) {
        cl.prevtime = cl.newtime - 0.1f;
        span = 0.1f;
    }
    f = (float)(cl.time - cl.prevtime) / span;
    if (f < 0) {
        if (f < -0.01f) cl.time = cl.prevtime;
        return 0;
    }
    if (f > 1) {
        if (f > 1.01f) cl.time = cl.newtime;
        return 1;
    }
    return f;
}

static float short_turn(float d) { return d > 180 ? d - 360 : d < -180 ? d + 360 : d; }

static void entity_lights(entity_t *e, int key)
{
    float above[3], forward[3];
    dlight_t *l;
    set3(above, e->origin[0], e->origin[1], e->origin[2] + 16);
    if (e->effects & EF_BRIGHTFIELD) bright_field(e->origin);
    if (e->effects & EF_MUZZLEFLASH) {
        angle_vectors(e->angles, forward, NULL, NULL);
        l = alloc_light(key, above);
        ma3(l->origin, l->origin, 18, forward);
        l->radius = (float)(200 + (q_rand() & 31));
        l->minlight = 32;
        l->die = (float)cl.time + 0.1f;
    }
    if (e->effects & EF_BRIGHTLIGHT) {
        l = alloc_light(key, above);
        l->radius = (float)(400 + (q_rand() & 31));
        l->die = (float)cl.time + 0.001f;
    }
    if (e->effects & EF_DIMLIGHT) {
        l = alloc_light(key, e->origin);
        l->radius = (float)(200 + (q_rand() & 31));
        l->die = (float)cl.time + 0.001f;
    }
}

/* lightning is a chain of bolt segments, each given a random twist every frame */
static void add_beams(void)
{
    int i;
    cl.num_temps = 0;
    for (i = 0; i < MAX_BEAMS; i++) {
        beam_t *b = &cl.beams[i];
        float dir[3], flat, yaw, pitch, length, d;
        if (!b->model || b->until < cl.time) continue;
        if (b->ent == cl.viewentity && cl.viewentity < cl.num_entities)
            copy3(b->from, cl.entities[cl.viewentity].origin);
        sub3(dir, b->to, b->from);
        flat = sqrtf(dir[0] * dir[0] + dir[1] * dir[1]);
        yaw = flat == 0 ? 0 : atan2f(dir[1], dir[0]) * (float)(180 / QPI);
        pitch = atan2f(dir[2], flat) * (float)(180 / QPI);
        length = norm3(dir);
        for (d = 0; d < length; d += 30) {
            entity_t *e;
            if (cl.num_temps >= COUNTOF(cl.temps) || cl.num_visible >= MAX_VISIBLE) return;
            e = &cl.temps[cl.num_temps++];
            memset(e, 0, sizeof(*e));
            e->model = b->model;
            ma3(e->origin, b->from, d, dir);
            set3(e->angles, pitch, yaw, (float)(q_rand() % 360));
            cl.visible[cl.num_visible++] = e;
        }
    }
}

/* Works out positions for this frame, spawns trails and lights, lists what to draw. */
void cl_relink(bool live, bool demo)
{
    float f = blend(live), spin;
    int i, k;
    cl.num_visible = 0;
    for (k = 0; k < 3; k++) cl.velocity[k] = cl.old_velocity[k] + f * (cl.new_velocity[k] - cl.old_velocity[k]);
    if (demo)
        for (k = 0; k < 3; k++)
            cl.viewangles[k] = cl.demo_angles[1][k] + f * short_turn(cl.demo_angles[0][k] - cl.demo_angles[1][k]);

    spin = angle_mod((float)(100 * cl.time));
    for (i = 1; i < cl.num_entities; i++) {
        entity_t *e = &cl.entities[i];
        float from[3];
        int flags, type = -1;
        if (!e->model) continue;
        if (e->updated != cl.newtime) {
            e->model = NULL;    /* left the visible set */
            continue;
        }
        copy3(from, e->origin);
        if (e->stepping) {
            float g;
            if (e->new_origin[0] != e->step_to[0] || e->new_origin[1] != e->step_to[1] ||
                e->new_origin[2] != e->step_to[2] || cl.time < e->step_start) {
                copy3(e->step_from, e->origin);
                copy3(e->turn_from, e->angles);
                copy3(e->step_to, e->new_origin);
                e->step_start = (float)cl.time;
            }
            g = clampf((float)(cl.time - e->step_start) / 0.1f, 0, 1);
            for (k = 0; k < 3; k++)
                if (fabsf(e->step_to[k] - e->step_from[k]) > 100) g = 1;
            for (k = 0; k < 3; k++) {
                e->origin[k] = e->step_from[k] + g * (e->step_to[k] - e->step_from[k]);
                e->angles[k] = e->turn_from[k] + g * short_turn(e->new_angles[k] - e->turn_from[k]);
            }
        } else if (e->snap) {
            copy3(e->origin, e->new_origin);
            copy3(e->angles, e->new_angles);
        } else {
            float g = f;
            for (k = 0; k < 3; k++)     /* a big jump is a teleport, not motion */
                if (fabsf(e->new_origin[k] - e->old_origin[k]) > 100) g = 1;
            for (k = 0; k < 3; k++) {
                e->origin[k] = e->old_origin[k] + g * (e->new_origin[k] - e->old_origin[k]);
                e->angles[k] = e->old_angles[k] + g * short_turn(e->new_angles[k] - e->old_angles[k]);
            }
        }
        flags = e->model->flags;
        if (flags & MF_ROTATE) e->angles[1] = spin;
        if (e->effects) entity_lights(e, i);

        if (flags & MF_GIB) type = TRAIL_BLOOD;
        else if (flags & MF_ZOMGIB) type = TRAIL_LIGHTBLOOD;
        else if (flags & MF_TRACER) type = TRAIL_TRACER;
        else if (flags & MF_TRACER2) type = TRAIL_TRACER2;
        else if (flags & MF_ROCKET) {
            dlight_t *l;
            type = TRAIL_ROCKET;
            l = alloc_light(i, e->origin);
            l->radius = 200;
            l->die = (float)cl.time + 0.01f;
        } else if (flags & MF_GRENADE) type = TRAIL_SMOKE;
        else if (flags & MF_TRACER3) type = TRAIL_TRACER3;
        if (type >= 0 && !e->snap) trail(from, e->origin, type);

        e->snap = false;
        if (i != cl.viewentity && cl.num_visible < MAX_VISIBLE) cl.visible[cl.num_visible++] = e;
    }
    add_beams();
}

/* Light styles are strings of letters stepped ten times a second: 'a' dark, 'm' normal, 'z' double. */
void cl_animate_lights(void)
{
    int step = (int)(cl.time * 10), i;
    for (i = 0; i < CL_STYLES; i++) {
        const char *p = cl.style_pattern[i];
        size_t n = strlen(p);
        cl.style_values[i] = n ? (float)((p[(size_t)step % n] - 'a') * 22) : 256;
    }
}
