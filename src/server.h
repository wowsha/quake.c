/* The simulation. It knows nothing about drawing: each frame it takes the
 * player's command, advances the world and queues protocol messages for the
 * client, exactly as it would over a network. */
#ifndef SERVER_H
#define SERVER_H

#include "model.h"
#include "protocol.h"
#include "vm.h"

#define MAX_EDICTS 2048
#define PLAYER 1        /* the single local player always occupies slot 1 */
#define MAX_LIGHTSTYLES 64
#define NUM_PARMS 16
#define MAX_ENT_LEAFS 64
#define MAX_PRECACHE 256
#define STEP_HEIGHT 18

enum { MOVETYPE_NONE = 0, MOVETYPE_WALK = 3, MOVETYPE_STEP, MOVETYPE_FLY, MOVETYPE_TOSS, MOVETYPE_PUSH,
       MOVETYPE_NOCLIP, MOVETYPE_FLYMISSILE, MOVETYPE_BOUNCE };
enum { SOLID_NOT, SOLID_TRIGGER, SOLID_BBOX, SOLID_SLIDEBOX, SOLID_BSP };
enum { FL_FLY = 1, FL_SWIM = 2, FL_CLIENT = 8, FL_MONSTER = 32, FL_GODMODE = 64, FL_NOTARGET = 128,
       FL_ITEM = 256, FL_ONGROUND = 512, FL_PARTIALGROUND = 1024, FL_WATERJUMP = 2048 };

typedef struct areanode_s areanode_t;

typedef struct edict_s {
    int index;
    eval_t *v;              /* the game logic's view of this entity */
    bool free;
    float freetime;
    /* collision list this entity is linked into */
    areanode_t *area;
    bool area_trigger;
    struct edict_s *prev, *next;
    int num_leafs;          /* may exceed MAX_ENT_LEAFS: then always visible */
    int leafs[MAX_ENT_LEAFS];
    entity_state_t baseline;
} edict_t;

typedef struct {
    bool allsolid, startsolid, inopen, inwater;
    float fraction, end[3], normal[3], dist;
    edict_t *ent;
} trace_t;

enum { MOVE_NORMAL, MOVE_NOMONSTERS, MOVE_MISSILE };

typedef struct {
    float angles[3];
    float forward, side, up;
    int buttons;            /* bit 0 fire, bit 1 jump */
    int impulse;
} usercmd_t;

typedef struct {
    bool active, paused, change_requested, player_spawned;
    char mapname[64];
    double time;
    float frametime;
    usercmd_t cmd;

    /* carried between levels */
    float spawn_parms[NUM_PARMS];
    int serverflags;
    bool fresh_game;

    /* rebuilt for every level */
    progs_t *progs;
    vm_t *vm;
    int gravity_field;
    bsp_t *bsp;
    edict_t edicts[MAX_EDICTS];
    int num_edicts;
    char *model_names[MAX_PRECACHE];    int num_models;
    model_t *models[MAX_PRECACHE];
    char *sound_names[MAX_PRECACHE];    int num_sounds;
    char lightstyles[MAX_LIGHTSTYLES][64];
    int fn_startframe, fn_prethink, fn_postthink, fn_clientkill, fn_connect, fn_putinserver, fn_newparms, fn_changeparms;

    msg_t datagram;     /* this frame only: sounds, particles, impacts */
    msg_t reliable;     /* must arrive in order: text, level events */
    msg_t signon;       /* replayed to a joining client */
    msg_t out;          /* what the client reads */

    double check_time;
    uint8_t check_pvs[8192];
} server_t;

extern server_t sv;

#define EF(e, name) ((e)->v[sv.vm->f.name].f)
#define EI(e, name) ((e)->v[sv.vm->f.name].i)
#define GF(name) (sv.vm->g[sv.vm->gl.name].f)
#define GI(name) (sv.vm->g[sv.vm->gl.name].i)

static inline void ev_get(const eval_t *v, float *out) { out[0] = v[0].f; out[1] = v[1].f; out[2] = v[2].f; }
static inline void ev_set(eval_t *v, const float *in) { v[0].f = in[0]; v[1].f = in[1]; v[2].f = in[2]; }
#define EVGET(e, name, out) ev_get(&(e)->v[sv.vm->f.name], out)
#define EVSET(e, name, in) ev_set(&(e)->v[sv.vm->f.name], in)

/* sv_main.c */
void sv_init(void);
void sv_new_game(void);
void sv_shutdown(void);
bool sv_spawn(const char *map);
void sv_connect_player(bool restored);
void sv_frame(float frametime, const usercmd_t *cmd, bool running);
void sv_save_parms(void);
edict_t *sv_edict(int n);
edict_t *sv_alloc(void);
edict_t *sv_extend(void);
void sv_wipe(edict_t *e);
void sv_remove(edict_t *e);
void sv_precache_model(const char *name);
void sv_precache_sound(const char *name);
int sv_model_index(const char *name);
int sv_sound_index(const char *name);
void sv_start_sound(edict_t *e, int channel, const char *name, int volume, float attenuation);
void sv_set_lightstyle(int style, const char *pattern);
void sv_print_player(const char *text);
int sv_visible_player(edict_t *from);
void sv_toggle_flag(int flag, const char *what);
void sv_toggle_movetype(int type, const char *what);
void sv_kill_player(void);
void sv_give(const char *what, float amount);
bool sv_save(const char *path, const char *title);
bool sv_save_header(const char *path, char *title, size_t title_size, char *map, size_t map_size, int *skill);
bool sv_restore(const char *path);     /* call after sv_spawn */

/* sv_world.c */
void sv_world_init(void);
void sv_unlink(edict_t *e);
void sv_link(edict_t *e, bool touch);
int sv_contents(const float *p);
bool sv_is_stuck(edict_t *e);
trace_t sv_move(const float *start, const float *mins, const float *maxs, const float *end, int kind, edict_t *pass);
trace_t sv_trace_line(const float *start, const float *end, bool nomonsters, edict_t *pass);

/* sv_phys.c */
enum { BLOCKED_FLOOR = 1, BLOCKED_WALL = 2, BLOCKED_CORNER = 4 };
void sv_physics(void);
void sv_steer_player(void);
bool sv_step_move(edict_t *e, const float *delta, bool relink);
bool sv_has_footing(edict_t *e);
void sv_change_yaw(edict_t *e);
void sv_move_to_goal(edict_t *e, float dist);

/* sv_game.c: engine functions the game logic calls by number */
extern const builtin_t sv_builtins[];
extern const int sv_num_builtins;

/* services the host provides */
void host_queue_command(const char *text);

#endif
