/* All values are 32-bit words in one global block, read as float or int as each
 * instruction requires. Entity references are entity numbers. String handles at
 * or above zero are offsets into the progs string table; negative ones were made
 * at run time. */
#include "vm.h"

#define VERSION 6
#define STATEMENT_LIMIT 2000000

static const char *progs_str(const progs_t *p, int ofs)
{
    return ofs >= 0 && ofs < p->num_strings ? p->strings + ofs : "";
}

void progs_free(progs_t *p)
{
    if (!p) return;
    free(p->data); free(p->statements); free(p->globaldefs); free(p->fielddefs);
    free(p->functions); free(p->initial_globals); free(p);
}

static def_t *read_defs(const progs_t *p, const uint8_t *at, int count, int limit)
{
    def_t *d = xcalloc((size_t)count, sizeof(*d));
    int i;
    for (i = 0; i < count; i++, at += 8) {
        d[i].type = get_u16(at);
        d[i].offset = get_u16(at + 2);
        d[i].name = progs_str(p, get_i32(at + 4));
        if (d[i].offset >= limit) d[i].offset = 0;
    }
    return d;
}

progs_t *progs_load(void)
{
    static const int stride[6] = { 8, 8, 8, 36, 1, 4 };
    int size, i, k, ofs[6], num[6];
    uint8_t *data = fs_load("progs.dat", &size);
    progs_t *p;
    if (!data) return NULL;
    if (size < 60 || get_i32(data) != VERSION) {
        free(data);
        host_error("progs.dat is not version %d", VERSION);
    }
    for (i = 0; i < 6; i++) {
        ofs[i] = get_i32(data + 8 + i * 8);
        num[i] = get_i32(data + 12 + i * 8);
        if (ofs[i] < 0 || num[i] < 0 || num[i] > 0x1000000 || ofs[i] > size - num[i] * stride[i]) {
            free(data);
            host_error("progs.dat is damaged");
        }
    }
    p = xcalloc(1, sizeof(*p));
    p->data = data;
    p->entity_words = get_i32(data + 56);
    p->num_statements = num[0];
    p->num_globaldefs = num[1];
    p->num_fielddefs = num[2];
    p->num_functions = num[3];
    p->num_strings = num[4];
    p->num_globals = num[5];
    p->strings = (const char *)data + ofs[4];
    if (p->entity_words <= 0 || p->entity_words > 4096 || p->num_globals < 64 || !p->num_strings ||
        p->strings[p->num_strings - 1]) {
        progs_free(p);
        host_error("progs.dat is damaged");
    }

    p->statements = xcalloc((size_t)num[0], sizeof(statement_t));
    for (i = 0; i < num[0]; i++) {
        const uint8_t *s = data + ofs[0] + i * 8;
        p->statements[i].op = get_u16(s);
        p->statements[i].a = get_u16(s + 2);
        p->statements[i].b = get_u16(s + 4);
        p->statements[i].c = get_u16(s + 6);
    }
    p->globaldefs = read_defs(p, data + ofs[1], num[1], p->num_globals);
    p->fielddefs = read_defs(p, data + ofs[2], num[2], p->entity_words);
    p->functions = xcalloc((size_t)num[3], sizeof(function_t));
    for (i = 0; i < num[3]; i++) {
        const uint8_t *s = data + ofs[3] + i * 36;
        function_t *f = &p->functions[i];
        int total = 0;
        f->first_statement = get_i32(s);
        f->parm_start = get_i32(s + 4);
        f->locals = get_i32(s + 8);
        f->name = progs_str(p, get_i32(s + 16));
        f->file = progs_str(p, get_i32(s + 20));
        f->num_parms = clampi(get_i32(s + 24), 0, 8);
        memcpy(f->parm_size, s + 28, 8);
        for (k = 0; k < f->num_parms; k++) {
            if (f->parm_size[k] > 3) f->parm_size[k] = 3;
            total += f->parm_size[k];
        }
        if (f->first_statement >= 0 &&
            (f->first_statement >= num[0] || f->parm_start < 0 || f->locals < 0 ||
             f->parm_start > p->num_globals - f->locals || f->parm_start > p->num_globals - total)) {
            f->first_statement = 0;
            f->parm_start = 0;
            f->locals = 0;
            f->num_parms = 0;
        }
    }
    /* two spare words so a vector operand at the very end stays in bounds */
    p->initial_globals = xcalloc((size_t)num[5] + 2, sizeof(eval_t));
    for (i = 0; i < num[5]; i++) p->initial_globals[i].i = get_i32(data + ofs[5] + i * 4);
    return p;
}

int progs_find_function(const progs_t *p, const char *name)
{
    int i;
    for (i = 1; i < p->num_functions; i++)
        if (!strcmp(p->functions[i].name, name)) return i;
    return 0;
}

const def_t *progs_find_global(const progs_t *p, const char *name)
{
    int i;
    for (i = 0; i < p->num_globaldefs; i++)
        if (!strcmp(p->globaldefs[i].name, name)) return &p->globaldefs[i];
    return NULL;
}

const def_t *progs_find_field(const progs_t *p, const char *name)
{
    int i;
    for (i = 0; i < p->num_fielddefs; i++)
        if (!strcmp(p->fielddefs[i].name, name)) return &p->fielddefs[i];
    return NULL;
}

/* Offsets are looked up by name, so recompiled game logic with extra fields still works. */
static void resolve(vm_t *vm)
{
    const def_t *d;
#define FIELD(n) \
    if (!(d = progs_find_field(vm->progs, #n))) host_error("progs.dat has no entity field \"%s\"", #n); \
    vm->f.n = d->offset;
    ENGINE_FIELDS(FIELD)
#undef FIELD
#define GLOBAL(n) \
    if (!(d = progs_find_global(vm->progs, #n))) host_error("progs.dat has no global \"%s\"", #n); \
    vm->gl.n = d->offset;
    ENGINE_GLOBALS(GLOBAL)
#undef GLOBAL
}

vm_t *vm_create(const progs_t *p, int max_edicts)
{
    vm_t *vm = xcalloc(1, sizeof(*vm));
    vm->progs = p;
    vm->words = p->entity_words;
    vm->max_edicts = max_edicts;
    vm->g = xcalloc((size_t)p->num_globals + 2, sizeof(eval_t));
    memcpy(vm->g, p->initial_globals, (size_t)p->num_globals * sizeof(eval_t));
    vm->edicts = xcalloc((size_t)max_edicts * (size_t)vm->words + 4, sizeof(eval_t));
    resolve(vm);
    return vm;
}

void vm_destroy(vm_t *vm)
{
    int i;
    if (!vm) return;
    for (i = 0; i < vm->num_made; i++) free(vm->made[i]);
    free(vm->made);
    free(vm->g);
    free(vm->edicts);
    free(vm);
}

void vm_reset(vm_t *vm) { vm->depth = vm->local_top = 0; }

const char *vm_string(const vm_t *vm, int handle)
{
    if (handle < 0) {
        int i = -1 - handle;
        return i < vm->num_made && vm->made[i] ? vm->made[i] : "";
    }
    return progs_str(vm->progs, handle);
}

static int push_string(vm_t *vm, char *s)
{
    if (vm->num_made == vm->cap_made) {
        vm->cap_made = vm->cap_made * 2 + 64;
        vm->made = xrealloc(vm->made, (size_t)vm->cap_made * sizeof(char *));
    }
    vm->made[vm->num_made] = s;
    return -1 - vm->num_made++;
}

static void reserve_temps(vm_t *vm)
{
    while (vm->num_made < VM_TEMP_STRINGS) push_string(vm, NULL);
}

int vm_new_string(vm_t *vm, const char *text)
{
    reserve_temps(vm);
    return push_string(vm, xstrdup(text));
}

int vm_temp_string(vm_t *vm, const char *text)
{
    char *copy = xstrdup(text);
    reserve_temps(vm);
    vm->temp_cursor = (vm->temp_cursor + 1) % VM_TEMP_STRINGS;
    free(vm->made[vm->temp_cursor]);
    vm->made[vm->temp_cursor] = copy;
    return -1 - vm->temp_cursor;
}

void vm_error(vm_t *vm, const char *fmt, ...)
{
    char text[512];
    va_list ap;
    int i;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    for (i = vm->depth - 1; i >= 0 && i >= vm->depth - 8; i--)
        con_printf("  in %s (%s)\n", vm->frame_fn[i]->name, vm->frame_fn[i]->file);
    vm_reset(vm);
    host_error("%s", text);
}

static int enter(vm_t *vm, const function_t *fn, int return_to)
{
    eval_t *g = vm->g;
    int i, k, out;
    if (vm->depth >= VM_MAX_DEPTH || vm->local_top + fn->locals > VM_LOCALS) vm_error(vm, "stack overflow");
    vm->frame_fn[vm->depth] = fn;
    vm->frame_return[vm->depth] = return_to;
    vm->depth++;
    /* locals live at fixed global addresses, so recursion has to stash the old values */
    for (i = 0; i < fn->locals; i++) vm->local_stack[vm->local_top + i] = g[fn->parm_start + i];
    vm->local_top += fn->locals;
    out = fn->parm_start;
    for (i = 0; i < fn->num_parms; i++)
        for (k = 0; k < fn->parm_size[i]; k++) g[out++] = g[OFS_PARM0 + i * 3 + k];
    return fn->first_statement;
}

static int leave(vm_t *vm)
{
    const function_t *fn = vm->frame_fn[--vm->depth];
    int i;
    vm->local_top -= fn->locals;
    for (i = 0; i < fn->locals; i++) vm->g[fn->parm_start + i] = vm->local_stack[vm->local_top + i];
    return vm->frame_return[vm->depth];
}

static void call_builtin(vm_t *vm, int number)
{
    if (number <= 0 || number >= vm->num_builtins || !vm->builtins[number])
        vm_error(vm, "game logic called engine function #%d, which isn't available", number);
    vm->builtins[number](vm);
}

/* Runs a function to completion. Builtins may re-enter this (touch, think...). */
void vm_execute(vm_t *vm, int index)
{
    const progs_t *p = vm->progs;
    const statement_t *s;
    const function_t *entry;
    eval_t *g = vm->g, *ent = vm->edicts;
    const uint32_t ent_words = (uint32_t)vm->max_edicts * (uint32_t)vm->words;
    const uint32_t ng = (uint32_t)p->num_globals;
    int base, pc, budget = STATEMENT_LIMIT;

    if (index <= 0 || index >= p->num_functions) vm_error(vm, "call to a function that does not exist");
    entry = &p->functions[index];
    if (entry->first_statement < 0) {
        call_builtin(vm, -entry->first_statement);
        return;
    }
    base = vm->depth;
    pc = enter(vm, entry, -1);

#define A g[s->a]
#define B g[s->b]
#define C g[s->c]
#define V(x, k) g[s->x + (k)]
#define FIELD_AT(n) \
    do { \
        uint32_t e_ = (uint32_t)A.i, fo_ = (uint32_t)B.i; \
        if (e_ >= (uint32_t)vm->max_edicts || fo_ + (n) > (uint32_t)vm->words) vm_error(vm, "bad entity field access"); \
        at = e_ * (uint32_t)vm->words + fo_; \
    } while (0)

    for (;;) {
        uint32_t at;
        if (--budget < 0) vm_error(vm, "game logic is stuck in a loop");
        if ((uint32_t)pc >= (uint32_t)p->num_statements) vm_error(vm, "ran off the end of the code");
        s = &p->statements[pc];
        /* jump instructions use `a`/`b` as signed offsets, so those are not addresses */
        if ((s->op != 61 && s->a >= ng) || (s->op != 49 && s->op != 50 && s->b >= ng) || s->c >= ng)
            vm_error(vm, "bad global address");
        switch (s->op) {
        case 0: case 43:    /* done, return */
            g[OFS_RETURN] = V(a, 0);
            g[OFS_RETURN + 1] = V(a, 1);
            g[OFS_RETURN + 2] = V(a, 2);
            pc = leave(vm);
            if (vm->depth == base) return;
            break;
        case 1: C.f = A.f * B.f; break;
        case 2: C.f = A.f * B.f + V(a, 1).f * V(b, 1).f + V(a, 2).f * V(b, 2).f; break;
        case 3: { float v = A.f; int k; for (k = 0; k < 3; k++) V(c, k).f = v * V(b, k).f; break; }
        case 4: { float v = B.f; int k; for (k = 0; k < 3; k++) V(c, k).f = V(a, k).f * v; break; }
        case 5: C.f = B.f != 0 ? A.f / B.f : 0; break;
        case 6: C.f = A.f + B.f; break;
        case 7: { int k; for (k = 0; k < 3; k++) V(c, k).f = V(a, k).f + V(b, k).f; break; }
        case 8: C.f = A.f - B.f; break;
        case 9: { int k; for (k = 0; k < 3; k++) V(c, k).f = V(a, k).f - V(b, k).f; break; }
        case 10: C.f = A.f == B.f; break;
        case 11: C.f = A.f == B.f && V(a, 1).f == V(b, 1).f && V(a, 2).f == V(b, 2).f; break;
        case 12: C.f = !strcmp(vm_string(vm, A.i), vm_string(vm, B.i)); break;
        case 13: case 14: C.f = A.i == B.i; break;
        case 15: C.f = A.f != B.f; break;
        case 16: C.f = A.f != B.f || V(a, 1).f != V(b, 1).f || V(a, 2).f != V(b, 2).f; break;
        case 17: C.f = strcmp(vm_string(vm, A.i), vm_string(vm, B.i)) != 0; break;
        case 18: case 19: C.f = A.i != B.i; break;
        case 20: C.f = A.f <= B.f; break;
        case 21: C.f = A.f >= B.f; break;
        case 22: C.f = A.f < B.f; break;
        case 23: C.f = A.f > B.f; break;
        case 24: case 26: case 27: case 28: case 29:    /* load a one-word field */
            FIELD_AT(1);
            C = ent[at];
            break;
        case 25:
            FIELD_AT(3);
            V(c, 0) = ent[at]; V(c, 1) = ent[at + 1]; V(c, 2) = ent[at + 2];
            break;
        case 30:    /* address of a field */
            FIELD_AT(1);
            C.i = (int32_t)at;
            break;
        case 31: case 33: case 34: case 35: case 36: B = A; break;
        case 32: V(b, 0) = V(a, 0); V(b, 1) = V(a, 1); V(b, 2) = V(a, 2); break;
        case 37: case 39: case 40: case 41: case 42:    /* store through a pointer */
            if ((uint32_t)B.i >= ent_words) vm_error(vm, "bad pointer");
            ent[B.i] = A;
            break;
        case 38:
            if ((uint32_t)B.i >= ent_words) vm_error(vm, "bad pointer");
            ent[B.i] = V(a, 0); ent[B.i + 1] = V(a, 1); ent[B.i + 2] = V(a, 2);
            break;
        case 44: C.f = A.f == 0; break;
        case 45: C.f = A.f == 0 && V(a, 1).f == 0 && V(a, 2).f == 0; break;
        case 46: C.f = A.i == 0 || !*vm_string(vm, A.i); break;
        case 47: case 48: C.f = A.i == 0; break;
        case 49: if (A.i != 0) { pc += (int16_t)s->b; continue; } break;
        case 50: if (A.i == 0) { pc += (int16_t)s->b; continue; } break;
        case 51: case 52: case 53: case 54: case 55: case 56: case 57: case 58: case 59: {
            int fn = A.i;
            vm->argc = s->op - 51;
            vm->pc = pc;
            if (fn <= 0 || fn >= p->num_functions) vm_error(vm, "call to an empty function");
            if (p->functions[fn].first_statement < 0) {
                call_builtin(vm, -p->functions[fn].first_statement);
                break;
            }
            pc = enter(vm, &p->functions[fn], pc);
            continue;
        }
        case 60: {  /* set the animation frame and schedule the next think */
            int e = g[vm->gl.self].i;
            eval_t *v;
            if ((uint32_t)e >= (uint32_t)vm->max_edicts) vm_error(vm, "bad self");
            v = ent + (size_t)e * (size_t)vm->words;
            v[vm->f.nextthink].f = g[vm->gl.time].f + 0.1f;
            v[vm->f.frame].f = A.f;
            v[vm->f.think].i = B.i;
            break;
        }
        case 61: pc += (int16_t)s->a; continue;
        case 62: C.f = A.f != 0 && B.f != 0; break;
        case 63: C.f = A.f != 0 || B.f != 0; break;
        case 64: C.f = (float)((int)A.f & (int)B.f); break;
        case 65: C.f = (float)((int)A.f | (int)B.f); break;
        default: vm_error(vm, "unknown instruction %d", s->op);
        }
        pc++;
    }
#undef A
#undef B
#undef C
#undef V
#undef FIELD_AT
}
