/* The interpreter for compiled game logic (progs.dat, version 6). */
#ifndef VM_H
#define VM_H

#include "quake.h"

typedef union { float f; int32_t i; } eval_t;

enum { EV_VOID, EV_STRING, EV_FLOAT, EV_VECTOR, EV_ENTITY, EV_FIELD, EV_FUNCTION, EV_POINTER };
#define DEF_SAVEGLOBAL 0x8000

#define OFS_RETURN 1
#define OFS_PARM0 4

typedef struct { uint16_t type, offset; const char *name; } def_t;
typedef struct { uint16_t op, a, b, c; } statement_t;
typedef struct {
    int first_statement, parm_start, locals;
    const char *name, *file;
    int num_parms;
    uint8_t parm_size[8];
} function_t;

typedef struct {
    uint8_t *data;
    statement_t *statements;    int num_statements;
    def_t *globaldefs;          int num_globaldefs;
    def_t *fielddefs;           int num_fielddefs;
    function_t *functions;      int num_functions;
    const char *strings;        int num_strings;
    eval_t *initial_globals;    int num_globals;
    int entity_words;
} progs_t;

#define ENGINE_FIELDS(X) \
    X(modelindex) X(absmin) X(absmax) X(ltime) X(movetype) X(solid) X(origin) X(oldorigin) X(velocity) X(angles) \
    X(avelocity) X(punchangle) X(classname) X(model) X(frame) X(skin) X(effects) X(mins) X(maxs) X(size) X(touch) \
    X(think) X(blocked) X(nextthink) X(groundentity) X(health) X(frags) X(weapon) X(weaponmodel) X(weaponframe) \
    X(currentammo) X(ammo_shells) X(ammo_nails) X(ammo_rockets) X(ammo_cells) X(items) X(takedamage) X(chain) \
    X(view_ofs) X(button0) X(button2) X(impulse) X(fixangle) X(v_angle) X(idealpitch) X(netname) X(enemy) X(flags) \
    X(colormap) X(team) X(teleport_time) X(armorvalue) X(waterlevel) X(watertype) X(ideal_yaw) X(yaw_speed) \
    X(goalentity) X(spawnflags) X(dmg_take) X(dmg_save) X(dmg_inflictor) X(owner) X(movedir) X(message) X(sounds)

#define ENGINE_GLOBALS(X) \
    X(self) X(other) X(time) X(frametime) X(force_retouch) X(mapname) X(deathmatch) X(coop) X(serverflags) \
    X(total_secrets) X(total_monsters) X(found_secrets) X(killed_monsters) X(v_forward) X(v_up) X(v_right) \
    X(trace_allsolid) X(trace_startsolid) X(trace_fraction) X(trace_endpos) X(trace_plane_normal) X(trace_plane_dist) \
    X(trace_ent) X(trace_inopen) X(trace_inwater) X(msg_entity) X(parm1)

#define DECLARE(n) int n;
typedef struct { ENGINE_FIELDS(DECLARE) } fieldofs_t;
typedef struct { ENGINE_GLOBALS(DECLARE) } globalofs_t;
#undef DECLARE

typedef struct vm_s vm_t;
typedef void (*builtin_t)(vm_t *vm);

#define VM_MAX_DEPTH 64
#define VM_LOCALS 16384
#define VM_TEMP_STRINGS 512

struct vm_s {
    const progs_t *progs;
    eval_t *g;                  /* globals */
    eval_t *edicts;             /* every entity back to back, `words` apiece */
    int words, max_edicts;
    fieldofs_t f;
    globalofs_t gl;
    int argc;                   /* arguments given to the running builtin */
    const builtin_t *builtins;  int num_builtins;

    char **made;                /* strings created at run time; handle = -1 - index */
    int num_made, cap_made, temp_cursor;

    const function_t *frame_fn[VM_MAX_DEPTH];
    int frame_return[VM_MAX_DEPTH];
    int depth, local_top, pc;
    eval_t local_stack[VM_LOCALS];
};

/* NULL when the game directory has no progs.dat. */
progs_t *progs_load(void);
void progs_free(progs_t *p);
int progs_find_function(const progs_t *p, const char *name);    /* 0 if missing */
const def_t *progs_find_global(const progs_t *p, const char *name);
const def_t *progs_find_field(const progs_t *p, const char *name);

vm_t *vm_create(const progs_t *p, int max_edicts);
void vm_destroy(vm_t *vm);
void vm_reset(vm_t *vm);
void vm_execute(vm_t *vm, int function);
NORETURN void vm_error(vm_t *vm, const char *fmt, ...) PRINTF_LIKE(2, 3);

const char *vm_string(const vm_t *vm, int handle);
int vm_new_string(vm_t *vm, const char *text);   /* lives as long as the level */
int vm_temp_string(vm_t *vm, const char *text);

static inline float vm_arg_f(const vm_t *vm, int i) { return vm->g[OFS_PARM0 + i * 3].f; }
static inline int vm_arg_i(const vm_t *vm, int i) { return vm->g[OFS_PARM0 + i * 3].i; }
static inline const char *vm_arg_str(const vm_t *vm, int i) { return vm_string(vm, vm_arg_i(vm, i)); }
static inline void vm_arg_vec(const vm_t *vm, int i, float *v)
{
    int k;
    for (k = 0; k < 3; k++) v[k] = vm->g[OFS_PARM0 + i * 3 + k].f;
}
static inline void vm_ret_f(vm_t *vm, float v) { vm->g[OFS_RETURN].f = v; }
static inline void vm_ret_i(vm_t *vm, int v) { vm->g[OFS_RETURN].i = v; }
static inline void vm_ret_vec(vm_t *vm, float x, float y, float z)
{
    vm->g[OFS_RETURN].f = x;
    vm->g[OFS_RETURN + 1].f = y;
    vm->g[OFS_RETURN + 2].f = z;
}

#endif
