/* Spatial index and swept-box collision against the map and every solid entity. */
#include "server.h"

/* Impacts stop this far in front of a surface so the next move starts clear of it. */
#define CLEARANCE (1.0f / 32)
#define AREA_DEPTH 4

struct areanode_s {
    int axis;
    float dist;
    areanode_t *child[2];
    edict_t triggers, solids;   /* list heads */
};

static areanode_t areas[64];
static int num_areas;

static void list_init(edict_t *head) { head->prev = head->next = head; }

static areanode_t *build(int depth, const float *mins, const float *maxs)
{
    areanode_t *n = &areas[num_areas++];
    float front_mins[3], back_maxs[3];
    list_init(&n->triggers);
    list_init(&n->solids);
    if (depth == AREA_DEPTH) {
        n->axis = -1;
        n->child[0] = n->child[1] = NULL;
        return n;
    }
    n->axis = maxs[0] - mins[0] > maxs[1] - mins[1] ? 0 : 1;
    n->dist = (mins[n->axis] + maxs[n->axis]) / 2;
    copy3(front_mins, mins);
    copy3(back_maxs, maxs);
    front_mins[n->axis] = back_maxs[n->axis] = n->dist;
    n->child[0] = build(depth + 1, front_mins, maxs);
    n->child[1] = build(depth + 1, mins, back_maxs);
    return n;
}

void sv_world_init(void)
{
    num_areas = 0;
    build(0, sv.bsp->models[0].mins, sv.bsp->models[0].maxs);
}

/* ---- hulls ---------------------------------------------------------------- */

static float plane_side(const hull_t *h, int node, const float *p)
{
    const plane_t *pl = &h->planes[h->nodes[node].plane];
    if (pl->type >= 0 && pl->type < 3) return p[pl->type] - pl->dist;
    return dot3(pl->normal, p) - pl->dist;
}

static int hull_contents(const hull_t *h, int num, const float *p)
{
    while (num >= 0) num = h->nodes[num].children[plane_side(h, num, p) < 0];
    return num;
}

/* Walks the segment a->b front to back. Returns false once something solid has
 * been hit and `tr` is final, true if the segment passed through this subtree. */
static bool walk(const hull_t *h, int num, float fa, float fb, const float *a, const float *b, trace_t *tr)
{
    float da, db, t, fm, mid[3];
    int near, far, k;
    const plane_t *pl;

    for (;;) {
        if (num < 0) {
            if (num == CONTENTS_SOLID) {
                tr->startsolid = true;
            } else {
                tr->allsolid = false;
                if (num == CONTENTS_EMPTY) tr->inopen = true;
                else tr->inwater = true;
            }
            return true;
        }
        da = plane_side(h, num, a);
        db = plane_side(h, num, b);
        if (da >= 0 && db >= 0) num = h->nodes[num].children[0];
        else if (da < 0 && db < 0) num = h->nodes[num].children[1];
        else break;
    }

    /* the segment crosses this plane: split it a hair on the near side */
    near = da < 0;
    t = (da < 0 ? da + CLEARANCE : da - CLEARANCE) / (da - db);
    t = clampf(t, 0, 1);
    fm = fa + (fb - fa) * t;
    for (k = 0; k < 3; k++) mid[k] = a[k] + (b[k] - a[k]) * t;

    if (!walk(h, h->nodes[num].children[near], fa, fm, a, mid, tr)) return false;

    far = h->nodes[num].children[!near];
    if (hull_contents(h, far, mid) != CONTENTS_SOLID) return walk(h, far, fm, fb, mid, b, tr);
    if (tr->allsolid) return false;

    /* solid on the far side: this plane is the impact */
    pl = &h->planes[h->nodes[num].plane];
    for (k = 0; k < 3; k++) tr->normal[k] = near ? -pl->normal[k] : pl->normal[k];
    tr->dist = near ? -pl->dist : pl->dist;

    /* rounding can leave the split point just inside a neighbouring solid; back out */
    while (hull_contents(h, h->first, mid) == CONTENTS_SOLID) {
        t -= 0.1f;
        if (t < 0) break;
        fm = fa + (fb - fa) * t;
        for (k = 0; k < 3; k++) mid[k] = a[k] + (b[k] - a[k]) * t;
    }
    tr->fraction = fm;
    copy3(tr->end, mid);
    return false;
}

/* A six-plane hull for things that are just a bounding box. */
static const hull_t *box_hull(const float *mins, const float *maxs)
{
    static clipnode_t nodes[6];
    static plane_t planes[6];
    static hull_t hull;
    int i;
    for (i = 0; i < 6; i++) {
        int axis = i >> 1, outside = i & 1;
        nodes[i].plane = i;
        nodes[i].children[outside] = CONTENTS_EMPTY;
        nodes[i].children[!outside] = i < 5 ? i + 1 : CONTENTS_SOLID;
        set3(planes[i].normal, axis == 0, axis == 1, axis == 2);
        planes[i].type = axis;
        planes[i].dist = outside ? mins[axis] : maxs[axis];
    }
    hull.nodes = nodes;
    hull.planes = planes;
    hull.first = 0;
    return &hull;
}

static const hull_t *hull_for(edict_t *ent, const float *mins, const float *maxs, float *offset)
{
    float lo[3], hi[3], origin[3];
    int k;
    EVGET(ent, origin, origin);
    if (EF(ent, solid) == SOLID_BSP) {
        int index = (int)EF(ent, modelindex);
        model_t *m = index >= 0 && index < sv.num_models ? sv.models[index] : NULL;
        const hull_t *h;
        float width = maxs[0] - mins[0];
        if (EF(ent, movetype) != MOVETYPE_PUSH) vm_error(sv.vm, "a map piece is solid but has the wrong movement type");
        if (!m || m->type != MOD_BRUSH) vm_error(sv.vm, "a solid map piece has no map model");
        h = &m->hulls[width < 3 ? 0 : width <= 32 ? 1 : 2];
        for (k = 0; k < 3; k++) offset[k] = h->clip_mins[k] - mins[k] + origin[k];
        return h;
    }
    copy3(offset, origin);
    for (k = 0; k < 3; k++) {
        lo[k] = ent->v[sv.vm->f.mins + k].f - maxs[k];
        hi[k] = ent->v[sv.vm->f.maxs + k].f - mins[k];
    }
    return box_hull(lo, hi);
}

/* Sweep against a single entity, in its local space. */
static trace_t clip_to(edict_t *ent, const float *start, const float *mins, const float *maxs, const float *end)
{
    trace_t tr;
    float offset[3], a[3], b[3];
    const hull_t *h = hull_for(ent, mins, maxs, offset);
    memset(&tr, 0, sizeof(tr));
    tr.allsolid = true;
    tr.fraction = 1;
    copy3(tr.end, end);
    sub3(a, start, offset);
    sub3(b, end, offset);
    if (h->first >= 0 || h->first == CONTENTS_SOLID) walk(h, h->first, 0, 1, a, b, &tr);
    else tr.allsolid = false;
    if (tr.fraction != 1) add3(tr.end, tr.end, offset);
    if (tr.fraction < 1 || tr.startsolid) tr.ent = ent;
    return tr;
}

/* ---- linking -------------------------------------------------------------- */

void sv_unlink(edict_t *e)
{
    if (!e->area) return;
    e->prev->next = e->next;
    e->next->prev = e->prev;
    e->area = NULL;
}

static bool overlaps(edict_t *a, edict_t *b)
{
    int k;
    for (k = 0; k < 3; k++)
        if (a->v[sv.vm->f.absmin + k].f > b->v[sv.vm->f.absmax + k].f ||
            a->v[sv.vm->f.absmax + k].f < b->v[sv.vm->f.absmin + k].f)
            return false;
    return true;
}

static void gather(areanode_t *n, edict_t *ent, edict_t **out, int *count)
{
    edict_t *t;
    for (t = n->triggers.next; t != &n->triggers; t = t->next)
        if (t != ent && overlaps(ent, t) && *count < MAX_EDICTS) out[(*count)++] = t;
    if (n->axis < 0) return;
    if (ent->v[sv.vm->f.absmax + n->axis].f > n->dist) gather(n->child[0], ent, out, count);
    if (ent->v[sv.vm->f.absmin + n->axis].f < n->dist) gather(n->child[1], ent, out, count);
}

static void touch_triggers(edict_t *ent)
{
    edict_t **hits = xmalloc(MAX_EDICTS * sizeof(*hits));
    int count = 0, i;
    gather(&areas[0], ent, hits, &count);
    for (i = 0; i < count; i++) {
        edict_t *t = hits[i];
        int self, other;
        /* an earlier touch may have moved the toucher or removed the trigger */
        if (t->free || !EI(t, touch) || EF(t, solid) != SOLID_TRIGGER || !overlaps(ent, t)) continue;
        self = GI(self);
        other = GI(other);
        GI(self) = t->index;
        GI(other) = ent->index;
        GF(time) = (float)sv.time;
        vm_execute(sv.vm, EI(t, touch));
        GI(self) = self;
        GI(other) = other;
    }
    free(hits);
}

/* Must be called whenever an entity's position, size or solidity changes. */
void sv_link(edict_t *e, bool touch)
{
    areanode_t *n = &areas[0];
    edict_t *head;
    float absmin[3], absmax[3];
    bool item;
    int k;
    int solid;

    sv_unlink(e);
    if (e->index == 0 || e->free) return;

    /* pickups get a generous horizontal reach; everything else a one-unit skin, because
     * moves stop just short of surfaces and touching boxes might not quite overlap */
    item = ((int)EF(e, flags) & FL_ITEM) != 0;
    for (k = 0; k < 3; k++) {
        float pad = item ? (k < 2 ? 15.0f : 0.0f) : 1.0f;
        absmin[k] = e->v[sv.vm->f.origin + k].f + e->v[sv.vm->f.mins + k].f - pad;
        absmax[k] = e->v[sv.vm->f.origin + k].f + e->v[sv.vm->f.maxs + k].f + pad;
    }
    EVSET(e, absmin, absmin);
    EVSET(e, absmax, absmax);

    e->num_leafs = 0;
    if (EF(e, modelindex) != 0) e->num_leafs = bsp_leafs_touching(sv.bsp, absmin, absmax, e->leafs, MAX_ENT_LEAFS);

    solid = (int)EF(e, solid);
    if (solid == SOLID_NOT) return;
    while (n->axis >= 0) {
        if (absmin[n->axis] > n->dist) n = n->child[0];
        else if (absmax[n->axis] < n->dist) n = n->child[1];
        else break;
    }
    e->area = n;
    e->area_trigger = solid == SOLID_TRIGGER;
    head = e->area_trigger ? &n->triggers : &n->solids;
    e->prev = head->prev;
    e->next = head;
    head->prev->next = e;
    head->prev = e;

    if (touch) touch_triggers(e);
}

/* ---- queries -------------------------------------------------------------- */

int sv_contents(const float *p)
{
    const hull_t *h = &sv.bsp->models[0].hulls[0];
    int c = hull_contents(h, h->first, p);
    return c <= CONTENTS_CURRENT_0 && c >= CONTENTS_CURRENT_DOWN ? CONTENTS_WATER : c;
}

typedef struct {
    const float *start, *end, *mins, *maxs;
    float big_mins[3], big_maxs[3];
    float lo[3], hi[3];
    int kind;
    edict_t *pass;
    trace_t trace;
} sweep_t;

static void sweep_area(areanode_t *n, sweep_t *s)
{
    edict_t *t, *next;
    for (t = n->solids.next; t != &n->solids; t = next) {
        int solid, k;
        bool outside = false, monster;
        trace_t tr;
        next = t->next;
        solid = (int)EF(t, solid);
        /* solidity can change without a relink: an exploded rocket still sits in this list */
        if (t == s->pass || solid == SOLID_NOT || solid == SOLID_TRIGGER) continue;
        if (s->kind == MOVE_NOMONSTERS && solid != SOLID_BSP) continue;
        for (k = 0; k < 3; k++)
            if (s->lo[k] > t->v[sv.vm->f.absmax + k].f || s->hi[k] < t->v[sv.vm->f.absmin + k].f) outside = true;
        if (outside) continue;
        if (s->pass) {
            /* point-sized things never block each other, and projectiles ignore their shooter */
            if (s->pass->v[sv.vm->f.size].f != 0 && t->v[sv.vm->f.size].f == 0) continue;
            if (EI(t, owner) == s->pass->index && s->pass->index != 0) continue;
            if (EI(s->pass, owner) == t->index) continue;
        }
        if (s->trace.allsolid) return;

        monster = ((int)EF(t, flags) & FL_MONSTER) != 0;
        tr = clip_to(t, s->start, monster ? s->big_mins : s->mins, monster ? s->big_maxs : s->maxs, s->end);
        if (tr.allsolid || tr.startsolid || tr.fraction < s->trace.fraction) {
            tr.ent = t;
            if (s->trace.startsolid) tr.startsolid = true;
            s->trace = tr;
        }
    }
    if (n->axis < 0) return;
    if (s->hi[n->axis] > n->dist) sweep_area(n->child[0], s);
    if (s->lo[n->axis] < n->dist) sweep_area(n->child[1], s);
}

/* Sweeps a box from start to end and reports the first thing it hits. */
trace_t sv_move(const float *start, const float *mins, const float *maxs, const float *end, int kind, edict_t *pass)
{
    sweep_t s;
    float a[3], b[3];
    int k;
    copy3(a, start);    /* callers may pass entity fields that change during the move */
    copy3(b, end);
    s.start = a;
    s.end = b;
    s.mins = mins;
    s.maxs = maxs;
    s.kind = kind;
    s.pass = pass;
    for (k = 0; k < 3; k++) {
        /* a fatter box against monsters, so projectiles are easier to land */
        s.big_mins[k] = kind == MOVE_MISSILE ? -15 : mins[k];
        s.big_maxs[k] = kind == MOVE_MISSILE ? 15 : maxs[k];
        s.lo[k] = (a[k] < b[k] ? a[k] : b[k]) + s.big_mins[k] - 1;
        s.hi[k] = (a[k] > b[k] ? a[k] : b[k]) + s.big_maxs[k] + 1;
    }
    s.trace = clip_to(sv_edict(0), a, mins, maxs, b);
    sweep_area(&areas[0], &s);
    return s.trace;
}

bool sv_is_stuck(edict_t *e)
{
    float org[3], mins[3], maxs[3];
    EVGET(e, origin, org);
    EVGET(e, mins, mins);
    EVGET(e, maxs, maxs);
    return sv_move(org, mins, maxs, org, MOVE_NORMAL, e).startsolid;
}

trace_t sv_trace_line(const float *start, const float *end, bool nomonsters, edict_t *pass)
{
    static const float zero[3];
    return sv_move(start, zero, zero, end, nomonsters ? MOVE_NOMONSTERS : MOVE_NORMAL, pass);
}
