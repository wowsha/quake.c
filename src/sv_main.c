/* Level lifecycle, the messages sent to the client, and saved games. */
#include "server.h"
#include <ctype.h>

server_t sv;

void sv_init(void)
{
    static const char *zero[] = { "deathmatch", "coop", "teamplay", "fraglimit", "timelimit", "samelevel",
                                  "noexit", "registered" };
    static const char *defaults[][2] = {
        { "sv_gravity", "800" }, { "sv_friction", "4" }, { "edgefriction", "2" }, { "sv_stopspeed", "100" },
        { "sv_maxspeed", "320" }, { "sv_accelerate", "10" }, { "sv_maxvelocity", "2000" },
        { "sv_idealpitchscale", "0.8" }, { "sv_aim", "0.93" }, { "cl_rollangle", "2" }, { "cl_rollspeed", "200" },
        { "skill", "1" }, { "temp1", "0" }, { "saved1", "0" }, { "saved2", "0" }, { "saved3", "0" },
        { "saved4", "0" }, { "scratch1", "0" }, { "scratch2", "0" }, { "scratch3", "0" }, { "scratch4", "0" },
        { "nomonsters", "0" }, { "gamecfg", "0" }, { "savedgamecfg", "0" }
    };
    int i;
    for (i = 0; i < COUNTOF(zero); i++) cvar_get(zero[i], "0", false);
    for (i = 0; i < COUNTOF(defaults); i++) cvar_get(defaults[i][0], defaults[i][1], false);
    sv.fresh_game = true;
}

/* Forget everything carried over; the next level starts a new game. */
void sv_new_game(void)
{
    sv.fresh_game = true;
    sv.serverflags = 0;
}

void sv_shutdown(void)
{
    sv.active = false;
    sv.player_spawned = false;
    msg_clear(&sv.out);
    if (sv.vm) vm_reset(sv.vm);
}

edict_t *sv_edict(int n)
{
    if (n < 0 || n >= MAX_EDICTS) vm_error(sv.vm, "bad entity number %d", n);
    return &sv.edicts[n];
}

/* Adds a slot at the end; loading a saved game rebuilds the list this way. */
edict_t *sv_extend(void)
{
    edict_t *e;
    if (sv.num_edicts >= MAX_EDICTS) host_error("the level ran out of entity slots");
    e = &sv.edicts[sv.num_edicts++];
    return e;
}

void sv_wipe(edict_t *e)
{
    memset(e->v, 0, (size_t)sv.vm->words * sizeof(eval_t));
    e->free = false;
}

edict_t *sv_alloc(void)
{
    edict_t *e;
    int i;
    for (i = PLAYER + 1; i < sv.num_edicts; i++) {
        e = &sv.edicts[i];
        /* a just-freed slot rests half a second so clients don't blend the old thing into the new */
        if (e->free && (e->freetime < 2 || sv.time - e->freetime > 0.5)) {
            sv_wipe(e);
            return e;
        }
    }
    e = sv_extend();
    sv_wipe(e);
    return e;
}

void sv_remove(edict_t *e)
{
    static const float zero[3];
    sv_unlink(e);
    e->free = true;
    e->freetime = (float)sv.time;
    EI(e, model) = 0;
    EF(e, takedamage) = 0;
    EF(e, modelindex) = 0;
    EF(e, colormap) = 0;
    EF(e, skin) = 0;
    EF(e, frame) = 0;
    EF(e, solid) = 0;
    EVSET(e, origin, zero);
    EVSET(e, angles, zero);
    EF(e, nextthink) = -1;
}

int sv_model_index(const char *name)
{
    int i;
    for (i = 0; i < sv.num_models; i++)
        if (!strcmp(sv.model_names[i], name)) return i;
    return -1;
}

int sv_sound_index(const char *name)
{
    int i;
    for (i = 0; i < sv.num_sounds; i++)
        if (!strcmp(sv.sound_names[i], name)) return i;
    return -1;
}

void sv_precache_model(const char *name)
{
    model_t *m;
    if (sv_model_index(name) >= 0) return;
    if (sv.num_models >= MAX_PRECACHE) host_error("too many models");
    m = mod_load(name);
    if (!m && *name) con_printf("Missing model: %s\n", name);
    sv.model_names[sv.num_models] = xstrdup(name);
    sv.models[sv.num_models++] = m;
}

void sv_precache_sound(const char *name)
{
    if (sv_sound_index(name) >= 0) return;
    if (sv.num_sounds >= MAX_PRECACHE) host_error("too many sounds");
    sv.sound_names[sv.num_sounds++] = xstrdup(name);
}

void sv_start_sound(edict_t *e, int channel, const char *name, int volume, float attenuation)
{
    int index = sv_sound_index(name), bits = 0, i;
    msg_t *m = &sv.datagram;
    if (index <= 0) {
        con_dprintf("sound \"%s\" was never precached\n", name);
        return;
    }
    if (volume != 255) bits |= SND_VOLUME;
    if (attenuation != 1) bits |= SND_ATTENUATION;
    if (index > 255) bits |= SND_LARGESOUND;
    msg_byte(m, SVC_SOUND);
    msg_byte(m, bits);
    if (bits & SND_VOLUME) msg_byte(m, volume);
    if (bits & SND_ATTENUATION) msg_byte(m, (int)(attenuation * 64));
    msg_short(m, (e->index << 3) | (channel & 7));
    if (bits & SND_LARGESOUND) msg_short(m, index);
    else msg_byte(m, index);
    for (i = 0; i < 3; i++)
        msg_coord(m, e->v[sv.vm->f.origin + i].f + 0.5f * (e->v[sv.vm->f.mins + i].f + e->v[sv.vm->f.maxs + i].f));
}

void sv_set_lightstyle(int style, const char *pattern)
{
    if (style < 0 || style >= MAX_LIGHTSTYLES) return;
    q_strlcpy(sv.lightstyles[style], pattern, sizeof(sv.lightstyles[style]));
    if (!sv.active) return;
    msg_byte(&sv.reliable, SVC_LIGHTSTYLE);
    msg_byte(&sv.reliable, style);
    msg_string(&sv.reliable, sv.lightstyles[style]);
}

void sv_print_player(const char *text)
{
    msg_byte(&sv.reliable, SVC_PRINT);
    msg_string(&sv.reliable, text);
}

static int eye_leaf(const edict_t *e)
{
    float p[3];
    int i;
    for (i = 0; i < 3; i++) p[i] = e->v[sv.vm->f.origin + i].f + e->v[sv.vm->f.view_ofs + i].f;
    return bsp_leaf_at(sv.bsp, p);
}

/* Entity number of the player if `from` might see them, else 0. Monsters poll this
 * constantly, so the player's visible set is refreshed only every 0.1 s. */
int sv_visible_player(edict_t *from)
{
    edict_t *p = &sv.edicts[PLAYER];
    int leaf;
    if (!sv.player_spawned) return 0;
    if (sv.check_time < 0 || sv.time - sv.check_time >= 0.1) {
        const uint8_t *row = bsp_pvs(sv.bsp, eye_leaf(p));
        int size = (sv.bsp->vis_leafs + 7) / 8;
        memcpy(sv.check_pvs, row, (size_t)(size < (int)sizeof(sv.check_pvs) ? size : (int)sizeof(sv.check_pvs)));
        sv.check_time = sv.time;
    }
    if (p->free || EF(p, health) <= 0) return 0;
    leaf = eye_leaf(from) - 1;
    return leaf >= 0 && leaf < sv.bsp->vis_leafs && leaf < 8 * (int)sizeof(sv.check_pvs) &&
                   (sv.check_pvs[leaf >> 3] & (1 << (leaf & 7)))
               ? PLAYER : 0;
}

/* ---- the entity list embedded in a map ------------------------------------ */

static const char *next_token(const char *p, char *out, size_t size, bool *quoted)
{
    size_t n = 0;
    *quoted = false;
    for (;;) {
        while (*p && (unsigned char)*p <= 32) p++;
        if (!*p) return NULL;
        if (p[0] != '/' || p[1] != '/') break;
        while (*p && *p != '\n') p++;
    }
    if (*p == '"') {
        *quoted = true;
        for (p++; *p && *p != '"'; p++)
            if (n + 1 < size) out[n++] = *p;
        if (*p) p++;
    } else if (*p == '{' || *p == '}') {
        out[n++] = *p++;
    } else {
        while ((unsigned char)*p > 32 && *p != '"') {
            if (n + 1 < size) out[n++] = *p;
            p++;
        }
    }
    out[n] = 0;
    return p;
}

/* Map text writes line breaks as the two characters `\n`. */
static void unescape(char *s)
{
    char *o = s;
    while (*s) {
        if (*s == '\\' && s[1]) {
            *o++ = s[1] == 'n' ? '\n' : '\\';
            s += 2;
        } else {
            *o++ = *s++;
        }
    }
    *o = 0;
}

/* Stores a text value into 32-bit memory according to its declared type. */
static void write_value(int type, const char *text, eval_t *mem)
{
    char *end;
    int k;
    const def_t *d;
    switch (type & ~DEF_SAVEGLOBAL) {
    case EV_STRING: mem->i = vm_new_string(sv.vm, text); break;
    case EV_FLOAT: mem->f = strtof(text, NULL); break;
    case EV_VECTOR:
        for (k = 0; k < 3; k++) {
            mem[k].f = strtof(text, &end);
            text = end;
        }
        break;
    case EV_ENTITY: mem->i = clampi(atoi(text), 0, MAX_EDICTS - 1); break;
    case EV_FIELD:
        d = progs_find_field(sv.progs, text);
        mem->i = d ? d->offset : 0;
        break;
    case EV_FUNCTION: mem->i = progs_find_function(sv.progs, text); break;
    }
}

static void apply_key(edict_t *e, char *key, char *value)
{
    char angles[96];
    const def_t *d;
    size_t n = strlen(key);
    while (n && key[n - 1] == ' ') key[--n] = 0;
    unescape(value);
    if (key[0] == '_') return;  /* notes for map tools */
    if (!strcmp(key, "angle")) {
        snprintf(angles, sizeof(angles), "0 %.64s 0", value);
        key = "angles";
        value = angles;
    } else if (!strcmp(key, "light")) {
        key = "light_lev";
    }
    d = progs_find_field(sv.progs, key);
    if (d && d->offset + ((d->type & ~DEF_SAVEGLOBAL) == EV_VECTOR ? 3 : 1) <= sv.vm->words)
        write_value(d->type, value, &e->v[d->offset]);
    else
        con_dprintf("map key \"%s\" isn't used by the game logic\n", key);
}

static void spawn_entities(int skill)
{
    const char *p = sv.bsp->entities;
    char key[256], value[4096];
    bool quoted;
    int n = 0;
    int hidden = cvar_value("deathmatch") ? 2048 : skill == 0 ? 256 : skill == 1 ? 512 : 1024;

    while ((p = next_token(p, key, sizeof(key), &quoted)) != NULL) {
        edict_t *e;
        const char *classname;
        int fn;
        if (quoted || strcmp(key, "{")) continue;
        e = n == 0 ? &sv.edicts[0] : sv_alloc();
        for (;;) {
            p = next_token(p, key, sizeof(key), &quoted);
            if (!p || (!quoted && !strcmp(key, "}"))) break;
            p = next_token(p, value, sizeof(value), &quoted);
            if (!p) break;
            apply_key(e, key, value);
        }
        if (n != 0 && ((int)EF(e, spawnflags) & hidden)) {
            sv_remove(e);
        } else {
            classname = vm_string(sv.vm, EI(e, classname));
            fn = progs_find_function(sv.progs, classname);
            if (!fn) {
                con_dprintf("nothing spawns \"%s\"\n", classname);
                if (n != 0) sv_remove(e);
            } else {
                GI(self) = e->index;
                vm_execute(sv.vm, fn);
            }
        }
        n++;
        if (!p) break;
    }
}

static void write_baselines(void)
{
    int i, k;
    msg_t *m = &sv.signon;
    for (i = 0; i < sv.num_edicts; i++) {
        edict_t *e = &sv.edicts[i];
        entity_state_t *b = &e->baseline;
        int model;
        if (e->free || (i > PLAYER && !EF(e, modelindex))) continue;
        EVGET(e, origin, b->origin);
        EVGET(e, angles, b->angles);
        b->frame = (int)EF(e, frame);
        b->skin = (int)EF(e, skin);
        b->colormap = i == PLAYER ? PLAYER : 0;
        model = sv_model_index(i == PLAYER ? "progs/player.mdl" : vm_string(sv.vm, EI(e, model)));
        b->model = model > 0 ? model : 0;
        b->effects = 0;

        if (b->model > 255) {
            msg_byte(m, SVC_SPAWNBASELINE2);
            msg_short(m, i);
            msg_byte(m, B_LARGEMODEL);
            msg_short(m, b->model);
        } else {
            msg_byte(m, SVC_SPAWNBASELINE);
            msg_short(m, i);
            msg_byte(m, b->model);
        }
        msg_byte(m, b->frame);
        msg_byte(m, b->colormap);
        msg_byte(m, b->skin);
        for (k = 0; k < 3; k++) {
            msg_coord(m, b->origin[k]);
            msg_angle(m, b->angles[k]);
        }
    }
}

static int hook(const char *name)
{
    int fn = progs_find_function(sv.progs, name);
    if (!fn) host_error("progs.dat has no %s function", name);
    return fn;
}

static void free_level(void)
{
    int i;
    for (i = 0; i < sv.num_models; i++) free(sv.model_names[i]);
    for (i = 0; i < sv.num_sounds; i++) free(sv.sound_names[i]);
    sv.num_models = sv.num_sounds = 0;
    vm_destroy(sv.vm);
    sv.vm = NULL;
}

/* Loads a map and runs its spawn functions. False if there is no such map. */
bool sv_spawn(const char *map)
{
    char file[128], name[64];
    bsp_t *bsp;
    const def_t *d;
    edict_t *world;
    int i, skill;

    q_strlcpy(name, map, sizeof(name));
    snprintf(file, sizeof(file), "maps/%s.bsp", name);
    sv_shutdown();
    bsp = mod_load_world(file);
    if (!bsp) {
        con_printf("There is no map called \"%s\".\n", name);
        return false;
    }
    if (!sv.progs) {
        sv.progs = progs_load();
        if (!sv.progs) host_error("progs.dat (the game logic) is missing");
    }

    free_level();
    sv.paused = false;
    sv.change_requested = false;
    q_strlcpy(sv.mapname, name, sizeof(sv.mapname));
    sv.time = 1;
    sv.frametime = 0.1f;
    sv.check_time = -1;
    memset(&sv.cmd, 0, sizeof(sv.cmd));
    msg_clear(&sv.datagram);
    msg_clear(&sv.reliable);
    msg_clear(&sv.signon);
    memset(sv.lightstyles, 0, sizeof(sv.lightstyles));

    skill = clampi((int)(cvar_value("skill") + 0.5f), 0, 3);
    cvar_setf("skill", (float)skill);

    sv.vm = vm_create(sv.progs, MAX_EDICTS);
    sv.vm->builtins = sv_builtins;
    sv.vm->num_builtins = sv_num_builtins;
    d = progs_find_field(sv.progs, "gravity");
    sv.gravity_field = d ? d->offset : -1;
    sv.fn_startframe = hook("StartFrame");
    sv.fn_prethink = hook("PlayerPreThink");
    sv.fn_postthink = hook("PlayerPostThink");
    sv.fn_clientkill = hook("ClientKill");
    sv.fn_connect = hook("ClientConnect");
    sv.fn_putinserver = hook("PutClientInServer");
    sv.fn_newparms = hook("SetNewParms");
    sv.fn_changeparms = hook("SetChangeParms");

    sv.bsp = bsp;
    memset(sv.edicts, 0, sizeof(sv.edicts));
    for (i = 0; i < MAX_EDICTS; i++) {
        sv.edicts[i].index = i;
        sv.edicts[i].v = sv.vm->edicts + (size_t)i * (size_t)sv.vm->words;
    }
    sv.num_edicts = PLAYER + 1;
    sv_world_init();

    /* slot 0 means "none"; the map and its movable pieces are always loaded */
    sv_precache_model("");
    sv_precache_sound("");
    for (i = 0; i < bsp->num_models; i++) sv_precache_model(bsp->models[i].name);

    world = &sv.edicts[0];
    EI(world, model) = vm_new_string(sv.vm, file);
    EF(world, modelindex) = 1;
    EF(world, solid) = SOLID_BSP;
    EF(world, movetype) = MOVETYPE_PUSH;
    GF(coop) = cvar_value("coop");
    GF(deathmatch) = cvar_value("deathmatch");
    GI(mapname) = vm_new_string(sv.vm, name);
    GF(serverflags) = (float)sv.serverflags;
    GF(time) = (float)sv.time;

    if (sv.fresh_game) {
        vm_execute(sv.vm, sv.fn_newparms);
        for (i = 0; i < NUM_PARMS; i++) sv.spawn_parms[i] = sv.vm->g[sv.vm->gl.parm1 + i].f;
        sv.fresh_game = false;
    }

    spawn_entities(skill);
    sv.active = true;

    /* two coarse steps let doors link up and items drop to the floor before anyone sees them */
    sv_physics();
    sv_physics();
    write_baselines();
    return true;
}

/* Remember the player's condition for the next level. */
void sv_save_parms(void)
{
    int i;
    sv.serverflags = (int)GF(serverflags);
    GI(self) = PLAYER;
    vm_execute(sv.vm, sv.fn_changeparms);
    for (i = 0; i < NUM_PARMS; i++) sv.spawn_parms[i] = sv.vm->g[sv.vm->gl.parm1 + i].f;
}

/* ---- per-frame messages --------------------------------------------------- */

/* Slope ahead of the player, for keyboard players who want the view to level itself. */
static void update_ideal_pitch(void)
{
    edict_t *p = &sv.edicts[PLAYER];
    float yaw, heights[6], org[3], slope = 0;
    int i, steps = 0;
    if (!((int)EF(p, flags) & FL_ONGROUND)) return;
    yaw = p->v[sv.vm->f.angles + 1].f * (float)(QPI / 180);
    EVGET(p, origin, org);
    for (i = 0; i < 6; i++) {
        float a[3], b[3];
        trace_t t;
        set3(a, org[0] + cosf(yaw) * (i + 3) * 12, org[1] + sinf(yaw) * (i + 3) * 12,
             org[2] + p->v[sv.vm->f.view_ofs + 2].f);
        set3(b, a[0], a[1], a[2] - 160);
        t = sv_trace_line(a, b, true, p);
        if (t.allsolid || t.fraction == 1) return;
        heights[i] = a[2] - t.fraction * 160;
    }
    for (i = 1; i < 6; i++) {
        float rise = heights[i] - heights[i - 1];
        if (fabsf(rise) < 0.1f) continue;
        if (slope && fabsf(rise - slope) > 0.1f) return;    /* uneven ground */
        steps++;
        slope = rise;
    }
    if (!slope) EF(p, idealpitch) = 0;
    else if (steps >= 2) EF(p, idealpitch) = -slope * cvar_value("sv_idealpitchscale");
}

/* The player's own numbers: health, ammo, view offsets, damage taken. */
static void write_status(msg_t *m)
{
    edict_t *p = &sv.edicts[PLAYER];
    int bits, k, weapon;

    if (EF(p, dmg_take) || EF(p, dmg_save)) {
        edict_t *from = sv_edict(EI(p, dmg_inflictor));
        msg_byte(m, SVC_DAMAGE);
        msg_byte(m, (int)EF(p, dmg_save));
        msg_byte(m, (int)EF(p, dmg_take));
        for (k = 0; k < 3; k++)
            msg_coord(m, from->v[sv.vm->f.origin + k].f +
                             0.5f * (from->v[sv.vm->f.mins + k].f + from->v[sv.vm->f.maxs + k].f));
        EF(p, dmg_take) = 0;
        EF(p, dmg_save) = 0;
    }
    update_ideal_pitch();
    if (EF(p, fixangle)) {
        msg_byte(m, SVC_SETANGLE);
        for (k = 0; k < 3; k++) msg_angle(m, p->v[sv.vm->f.angles + k].f);
        EF(p, fixangle) = 0;
    }

    bits = SU_ITEMS | SU_WEAPON;
    if (p->v[sv.vm->f.view_ofs + 2].f != DEFAULT_VIEWHEIGHT) bits |= SU_VIEWHEIGHT;
    if (EF(p, idealpitch)) bits |= SU_IDEALPITCH;
    if ((int)EF(p, flags) & FL_ONGROUND) bits |= SU_ONGROUND;
    if (EF(p, waterlevel) >= 2) bits |= SU_INWATER;
    for (k = 0; k < 3; k++) {
        if (p->v[sv.vm->f.punchangle + k].f) bits |= SU_PUNCH1 << k;
        if (p->v[sv.vm->f.velocity + k].f) bits |= SU_VELOCITY1 << k;
    }
    if (EF(p, weaponframe)) bits |= SU_WEAPONFRAME;
    if (EF(p, armorvalue)) bits |= SU_ARMOR;

    weapon = sv_model_index(vm_string(sv.vm, EI(p, weaponmodel)));
    if (weapon > 255) bits |= SU_WEAPON2 | SU_EXTEND1;
    msg_byte(m, SVC_CLIENTDATA);
    msg_short(m, bits);
    if (bits & SU_EXTEND1) msg_byte(m, bits >> 16);
    if (bits & SU_VIEWHEIGHT) msg_byte(m, (int)p->v[sv.vm->f.view_ofs + 2].f);
    if (bits & SU_IDEALPITCH) msg_byte(m, (int)EF(p, idealpitch));
    for (k = 0; k < 3; k++) {
        if (bits & (SU_PUNCH1 << k)) msg_byte(m, (int)p->v[sv.vm->f.punchangle + k].f);
        if (bits & (SU_VELOCITY1 << k)) msg_byte(m, (int)(p->v[sv.vm->f.velocity + k].f / 16));
    }
    /* finished-episode flags ride in the top four item bits */
    msg_long(m, (int)((uint32_t)(int)EF(p, items) | ((uint32_t)(int)GF(serverflags) << 28)));
    if (bits & SU_WEAPONFRAME) msg_byte(m, (int)EF(p, weaponframe));
    if (bits & SU_ARMOR) msg_byte(m, (int)EF(p, armorvalue));
    msg_byte(m, weapon > 0 ? weapon : 0);
    msg_short(m, (int)EF(p, health));
    msg_byte(m, (int)EF(p, currentammo));
    msg_byte(m, (int)EF(p, ammo_shells));
    msg_byte(m, (int)EF(p, ammo_nails));
    msg_byte(m, (int)EF(p, ammo_rockets));
    msg_byte(m, (int)EF(p, ammo_cells));
    msg_byte(m, (int)EF(p, weapon));
    if (bits & SU_WEAPON2) msg_byte(m, weapon >> 8);
}

/* Union of what can be seen from every leaf near the eye, since the view bobs. */
static void fat_pvs(int node, const float *eye, uint8_t *out, int size)
{
    const uint8_t *row;
    int i;
    while (node >= 0) {
        const node_t *n = &sv.bsp->nodes[node];
        const plane_t *pl = &sv.bsp->planes[n->plane];
        float d = dot3(pl->normal, eye) - pl->dist;
        if (d > 8) node = n->children[0];
        else if (d < -8) node = n->children[1];
        else {
            fat_pvs(n->children[0], eye, out, size);
            node = n->children[1];
        }
    }
    if (sv.bsp->leafs[~node].contents == CONTENTS_SOLID) return;
    row = bsp_pvs(sv.bsp, ~node);
    for (i = 0; i < size; i++) out[i] |= row[i];
}

/* Every entity that might be visible, as differences from its baseline. */
static void write_entities(msg_t *m)
{
    edict_t *p = &sv.edicts[PLAYER];
    float eye[3];
    int size = (sv.bsp->vis_leafs + 7) / 8, e, k, i;
    uint8_t *pvs = xcalloc((size_t)size + 1, 1);
    for (k = 0; k < 3; k++) eye[k] = p->v[sv.vm->f.origin + k].f + p->v[sv.vm->f.view_ofs + k].f;
    fat_pvs(0, eye, pvs, size);

    for (e = 1; e < sv.num_edicts; e++) {
        edict_t *ent = &sv.edicts[e];
        const entity_state_t *base = &ent->baseline;
        float org[3], ang[3];
        int bits = 0;
        if (ent->free) continue;
        if (e != PLAYER) {
            if (!EF(ent, modelindex) || !*vm_string(sv.vm, EI(ent, model))) continue;
            if (ent->num_leafs <= MAX_ENT_LEAFS) {
                for (i = 0; i < ent->num_leafs; i++)
                    if (pvs[ent->leafs[i] >> 3] & (1 << (ent->leafs[i] & 7))) break;
                if (i == ent->num_leafs) continue;
            }
        }
        EVGET(ent, origin, org);
        EVGET(ent, angles, ang);
        for (k = 0; k < 3; k++)
            if (fabsf(org[k] - base->origin[k]) > 0.1f) bits |= U_ORIGIN1 << k;
        if (ang[0] != base->angles[0]) bits |= U_ANGLE1;
        if (ang[1] != base->angles[1]) bits |= U_ANGLE2;
        if (ang[2] != base->angles[2]) bits |= U_ANGLE3;
        if (EF(ent, movetype) == MOVETYPE_STEP) bits |= U_NOLERP;
        if ((int)EF(ent, colormap) != base->colormap) bits |= U_COLORMAP;
        if ((int)EF(ent, skin) != base->skin) bits |= U_SKIN;
        if ((int)EF(ent, frame) != base->frame) bits |= U_FRAME;
        if ((int)EF(ent, effects) != base->effects) bits |= U_EFFECTS;
        if ((int)EF(ent, modelindex) != base->model) bits |= U_MODEL;
        if (e >= 256) bits |= U_LONGENTITY;
        if ((bits & U_MODEL) && (int)EF(ent, modelindex) > 255) bits |= U_MODEL2 | U_EXTEND1;
        if (bits >= 256) bits |= U_MOREBITS;

        msg_byte(m, bits | U_SIGNAL);
        if (bits & U_MOREBITS) msg_byte(m, bits >> 8);
        if (bits & U_EXTEND1) msg_byte(m, bits >> 16);
        if (bits & U_LONGENTITY) msg_short(m, e);
        else msg_byte(m, e);
        if (bits & U_MODEL) msg_byte(m, (int)EF(ent, modelindex));
        if (bits & U_FRAME) msg_byte(m, (int)EF(ent, frame));
        if (bits & U_COLORMAP) msg_byte(m, (int)EF(ent, colormap));
        if (bits & U_SKIN) msg_byte(m, (int)EF(ent, skin));
        if (bits & U_EFFECTS) msg_byte(m, (int)EF(ent, effects));
        if (bits & U_ORIGIN1) msg_coord(m, org[0]);
        if (bits & U_ANGLE1) msg_angle(m, ang[0]);
        if (bits & U_ORIGIN2) msg_coord(m, org[1]);
        if (bits & U_ANGLE2) msg_angle(m, ang[1]);
        if (bits & U_ORIGIN3) msg_coord(m, org[2]);
        if (bits & U_ANGLE3) msg_angle(m, ang[2]);
        if (bits & U_MODEL2) msg_byte(m, (int)EF(ent, modelindex) >> 8);
    }
    free(pvs);
}

/* Brings the local player in and queues everything a client needs to start.
 * A restored game already has its player, so the spawn functions are skipped. */
void sv_connect_player(bool restored)
{
    msg_t *m = &sv.out;
    edict_t *world = &sv.edicts[0], *p = &sv.edicts[PLAYER];
    int i, view;

    msg_clear(m);
    msg_byte(m, SVC_SERVERINFO);
    msg_long(m, sv.num_models > 256 || sv.num_sounds > 256 ? PROTOCOL_FITZ : PROTOCOL_VERSION);
    msg_byte(m, 1);
    msg_byte(m, GF(deathmatch) != 0);
    msg_string(m, vm_string(sv.vm, EI(world, message)));
    for (i = 1; i < sv.num_models; i++) msg_string(m, sv.model_names[i]);
    msg_byte(m, 0);
    for (i = 1; i < sv.num_sounds; i++) msg_string(m, sv.sound_names[i]);
    msg_byte(m, 0);
    msg_byte(m, SVC_CDTRACK);
    msg_byte(m, (int)EF(world, sounds));
    msg_byte(m, (int)EF(world, sounds));
    msg_byte(m, SVC_SETVIEW);
    msg_short(m, PLAYER);
    msg_byte(m, SVC_SIGNONNUM);
    msg_byte(m, 1);
    msg_data(m, sv.signon.data, sv.signon.len);
    msg_byte(m, SVC_SIGNONNUM);
    msg_byte(m, 2);

    if (!restored) {
        sv_wipe(p);
        EF(p, colormap) = PLAYER;
        EF(p, team) = 1;
        EI(p, netname) = vm_new_string(sv.vm, "player");
        for (i = 0; i < NUM_PARMS; i++) sv.vm->g[sv.vm->gl.parm1 + i].f = sv.spawn_parms[i];
        GF(time) = (float)sv.time;
        GI(self) = PLAYER;
        vm_execute(sv.vm, sv.fn_connect);
        GI(self) = PLAYER;
        vm_execute(sv.vm, sv.fn_putinserver);
    }

    msg_byte(m, SVC_TIME);
    msg_float(m, (float)sv.time);
    for (i = 0; i < MAX_LIGHTSTYLES; i++) {
        msg_byte(m, SVC_LIGHTSTYLE);
        msg_byte(m, i);
        msg_string(m, sv.lightstyles[i]);
    }
#define STAT(id, value) (msg_byte(m, SVC_UPDATESTAT), msg_byte(m, id), msg_long(m, (int)(value)))
    STAT(STAT_TOTALSECRETS, GF(total_secrets));
    STAT(STAT_TOTALMONSTERS, GF(total_monsters));
    STAT(STAT_SECRETS, GF(found_secrets));
    STAT(STAT_MONSTERS, GF(killed_monsters));
#undef STAT

    view = restored ? sv.vm->f.v_angle : sv.vm->f.angles;
    msg_byte(m, SVC_SETANGLE);
    msg_angle(m, p->v[view].f);
    msg_angle(m, p->v[view + 1].f);
    msg_angle(m, 0);
    set3(sv.cmd.angles, p->v[view].f, p->v[view + 1].f, 0);
    write_status(m);
    msg_byte(m, SVC_SIGNONNUM);
    msg_byte(m, 3);
    sv.player_spawned = true;
}

/* Advances the world. When `running` is false time stands still but state is still sent. */
void sv_frame(float frametime, const usercmd_t *cmd, bool running)
{
    edict_t *p = &sv.edicts[PLAYER];
    int i;
    sv.frametime = frametime;
    GF(frametime) = frametime;
    msg_clear(&sv.datagram);

    sv.cmd = *cmd;
    EVSET(p, v_angle, cmd->angles);
    EF(p, button0) = (float)(cmd->buttons & 1);
    EF(p, button2) = (float)((cmd->buttons >> 1) & 1);
    if (cmd->impulse) EF(p, impulse) = (float)cmd->impulse;

    if (running && !sv.paused) {
        sv_steer_player();
        sv_physics();
    }

    msg_clear(&sv.out);
    msg_data(&sv.out, sv.reliable.data, sv.reliable.len);
    msg_clear(&sv.reliable);
    msg_byte(&sv.out, SVC_TIME);
    msg_float(&sv.out, (float)sv.time);
    write_status(&sv.out);
    write_entities(&sv.out);
    msg_data(&sv.out, sv.datagram.data, sv.datagram.len);

    /* muzzle flashes last a single update */
    for (i = 1; i < sv.num_edicts; i++)
        EF(&sv.edicts[i], effects) = (float)((int)EF(&sv.edicts[i], effects) & ~EF_MUZZLEFLASH);
}

/* ---- console helpers ------------------------------------------------------ */

void sv_toggle_flag(int flag, const char *what)
{
    edict_t *p = &sv.edicts[PLAYER];
    EF(p, flags) = (float)((int)EF(p, flags) ^ flag);
    con_printf("%s %s\n", what, ((int)EF(p, flags) & flag) ? "on" : "off");
}

void sv_toggle_movetype(int type, const char *what)
{
    edict_t *p = &sv.edicts[PLAYER];
    bool on = (int)EF(p, movetype) != type;
    EF(p, movetype) = (float)(on ? type : MOVETYPE_WALK);
    con_printf("%s %s\n", what, on ? "on" : "off");
}

void sv_kill_player(void)
{
    if (EF(&sv.edicts[PLAYER], health) <= 0) return;
    GF(time) = (float)sv.time;
    GI(self) = PLAYER;
    vm_execute(sv.vm, sv.fn_clientkill);
}

/* `give 2`..`give 8` for weapons, `give h/s/n/r/c <amount>` for health and ammo. */
void sv_give(const char *what, float amount)
{
    edict_t *p = &sv.edicts[PLAYER];
    int digit = atoi(what);
    if (digit >= 2 && digit <= 8) EF(p, items) = (float)((int)EF(p, items) | (1 << (digit - 2)));
    else if (!strcmp(what, "h")) EF(p, health) = amount;
    else if (!strcmp(what, "s")) EF(p, ammo_shells) = amount;
    else if (!strcmp(what, "n")) EF(p, ammo_nails) = amount;
    else if (!strcmp(what, "r")) EF(p, ammo_rockets) = amount;
    else if (!strcmp(what, "c")) EF(p, ammo_cells) = amount;
}

/* ---- saved games ----------------------------------------------------------
 * Plain text: a header, then every global and entity value by name, so a save
 * survives a recompiled progs.dat that only adds things. */

static void put_escaped(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fprintf(f, "\\%c", *s);
        else if (*s == '\n') fputs("\\n", f);
        else fputc(*s, f);
    }
    fputc('"', f);
}

static void put_value(FILE *f, const char *name, int type, const eval_t *mem)
{
    char text[128];
    const char *s = text;
    int i;
    switch (type & ~DEF_SAVEGLOBAL) {
    case EV_STRING: s = vm_string(sv.vm, mem->i); break;
    case EV_FLOAT: snprintf(text, sizeof(text), "%.9g", mem->f); break;
    case EV_VECTOR: snprintf(text, sizeof(text), "%.9g %.9g %.9g", mem[0].f, mem[1].f, mem[2].f); break;
    case EV_ENTITY: snprintf(text, sizeof(text), "%d", mem->i); break;
    case EV_FIELD:
        s = NULL;
        for (i = 0; i < sv.progs->num_fielddefs; i++)
            if (sv.progs->fielddefs[i].offset == mem->i && mem->i) { s = sv.progs->fielddefs[i].name; break; }
        if (!s) return;
        break;
    case EV_FUNCTION:
        if (mem->i <= 0 || mem->i >= sv.progs->num_functions) return;
        s = sv.progs->functions[mem->i].name;
        break;
    default: return;
    }
    put_escaped(f, name);
    fputc(' ', f);
    put_escaped(f, s);
    fputc('\n', f);
}

static bool value_is_zero(int type, const eval_t *mem)
{
    if ((type & ~DEF_SAVEGLOBAL) == EV_VECTOR) return !mem[0].f && !mem[1].f && !mem[2].f;
    return !mem->i || ((type & ~DEF_SAVEGLOBAL) == EV_FLOAT && !mem->f);
}

bool sv_save(const char *path, const char *title)
{
    FILE *f = fopen(path, "w");
    int i, k;
    bool ok;
    if (!f) return false;
    fprintf(f, "quake.c-save 1\n");
    put_escaped(f, title);
    fputc('\n', f);
    put_escaped(f, sv.mapname);
    fprintf(f, "\n%d %.9g %d\n", (int)cvar_value("skill"), sv.time, sv.serverflags);
    for (i = 0; i < NUM_PARMS; i++) fprintf(f, "%.9g\n", sv.spawn_parms[i]);
    for (i = 0; i < MAX_LIGHTSTYLES; i++) {
        put_escaped(f, sv.lightstyles[i]);
        fputc('\n', f);
    }
    fprintf(f, "{\n");
    for (i = 0; i < sv.progs->num_globaldefs; i++) {
        const def_t *d = &sv.progs->globaldefs[i];
        int type = d->type & ~DEF_SAVEGLOBAL;
        if (!(d->type & DEF_SAVEGLOBAL) || (type != EV_STRING && type != EV_FLOAT && type != EV_ENTITY)) continue;
        put_value(f, d->name, d->type, &sv.vm->g[d->offset]);
    }
    fprintf(f, "}\n");
    for (i = 0; i < sv.num_edicts; i++) {
        edict_t *e = &sv.edicts[i];
        fprintf(f, "{\n");
        for (k = 0; !e->free && k < sv.progs->num_fielddefs; k++) {
            const def_t *d = &sv.progs->fielddefs[k];
            size_t n = strlen(d->name);
            /* vector fields also appear as _x/_y/_z floats; saving the vector covers them */
            if (!n || (n > 2 && d->name[n - 2] == '_' && strchr("xyz", d->name[n - 1]))) continue;
            if (!value_is_zero(d->type, &e->v[d->offset])) put_value(f, d->name, d->type, &e->v[d->offset]);
        }
        fprintf(f, e->free ? "free\n}\n" : "}\n");
    }
    ok = !ferror(f);
    return fclose(f) == 0 && ok;
}

/* Reads a quoted string or a bare word. */
static bool read_token(FILE *f, char *out, size_t size, bool *quoted)
{
    int c;
    size_t n = 0;
    *quoted = false;
    do c = fgetc(f); while (c != EOF && c <= 32);
    if (c == EOF) return false;
    if (c == '"') {
        *quoted = true;
        while ((c = fgetc(f)) != EOF && c != '"') {
            if (c == '\\') {
                c = fgetc(f);
                if (c == 'n') c = '\n';
            }
            if (n + 1 < size) out[n++] = (char)c;
        }
    } else {
        do {
            if (n + 1 < size) out[n++] = (char)c;
            c = fgetc(f);
        } while (c != EOF && c > 32);
    }
    out[n] = 0;
    return true;
}

static bool read_header(FILE *f, char *title, size_t title_size, char *map, size_t map_size, int *skill,
                        double *time, int *flags)
{
    char word[64];
    bool q;
    if (!read_token(f, word, sizeof(word), &q) || strcmp(word, "quake.c-save")) return false;
    if (!read_token(f, word, sizeof(word), &q) || strcmp(word, "1")) return false;
    if (!read_token(f, title, title_size, &q) || !read_token(f, map, map_size, &q)) return false;
    if (!read_token(f, word, sizeof(word), &q)) return false;
    *skill = atoi(word);
    if (!read_token(f, word, sizeof(word), &q)) return false;
    *time = atof(word);
    if (!read_token(f, word, sizeof(word), &q)) return false;
    *flags = atoi(word);
    return true;
}

bool sv_save_header(const char *path, char *title, size_t title_size, char *map, size_t map_size, int *skill)
{
    FILE *f = fopen(path, "r");
    double time;
    int flags;
    bool ok;
    if (!f) return false;
    ok = read_header(f, title, title_size, map, map_size, skill, &time, &flags);
    fclose(f);
    return ok;
}

/* Overwrites a freshly spawned copy of the same map with the saved state. */
bool sv_restore(const char *path)
{
    FILE *f = fopen(path, "r");
    char title[128], map[64], key[256], value[4096];
    int skill, flags, i, n = 0;
    double time;
    bool q;
    if (!f) return false;
    if (!read_header(f, title, sizeof(title), map, sizeof(map), &skill, &time, &flags)) goto fail;
    for (i = 0; i < NUM_PARMS; i++) {
        if (!read_token(f, value, sizeof(value), &q)) goto fail;
        sv.spawn_parms[i] = strtof(value, NULL);
    }
    for (i = 0; i < MAX_LIGHTSTYLES; i++) {
        if (!read_token(f, value, sizeof(value), &q)) goto fail;
        q_strlcpy(sv.lightstyles[i], value, sizeof(sv.lightstyles[i]));
    }
    if (!read_token(f, key, sizeof(key), &q) || strcmp(key, "{")) goto fail;
    while (read_token(f, key, sizeof(key), &q) && (q || strcmp(key, "}"))) {
        const def_t *d;
        if (!read_token(f, value, sizeof(value), &q)) goto fail;
        d = progs_find_global(sv.progs, key);
        if (d) write_value(d->type, value, &sv.vm->g[d->offset]);
    }
    for (i = 0; i < sv.num_edicts; i++) sv_unlink(&sv.edicts[i]);
    while (read_token(f, key, sizeof(key), &q) && !strcmp(key, "{")) {
        edict_t *e;
        bool is_free = false;
        while (n >= sv.num_edicts) sv_extend();
        e = &sv.edicts[n++];
        sv_wipe(e);
        while (read_token(f, key, sizeof(key), &q) && (q || strcmp(key, "}"))) {
            const def_t *d;
            if (!q && !strcmp(key, "free")) {
                is_free = true;
                continue;
            }
            if (!read_token(f, value, sizeof(value), &q)) goto fail;
            d = progs_find_field(sv.progs, key);
            if (d) write_value(d->type, value, &e->v[d->offset]);
        }
        if (is_free) {
            e->free = true;
            e->freetime = 0;
        } else {
            sv_link(e, false);
        }
    }
    sv.num_edicts = n > PLAYER + 1 ? n : PLAYER + 1;
    sv.serverflags = flags;
    sv.time = time;
    fclose(f);
    return true;
fail:
    fclose(f);
    return false;
}
