/* Visibility, lighting and placement rules common to both renderers. */
#include "render.h"

const uint8_t *r_basepal;
const uint8_t *r_colormap;

static uint8_t *leaf_vis, *node_vis;
static int *face_seen;
static int vis_frame;
static int leaf_cap, node_cap, face_cap;

void r_setup_view(rview_t *v, const refdef_t *rd)
{
    float base = tanf(clampf(rd->fov, 10, 170) * (float)QPI / 360);
    float aspect = (float)rd->width / (float)(rd->height > 0 ? rd->height : 1);
    int i, k;
    copy3(v->origin, rd->origin);
    angle_vectors(rd->angles, v->forward, v->right, v->up);
    /* the angle given is that of a 4:3 screen; wider screens see more */
    v->tan_y = aspect >= 4.0f / 3 ? base * 0.75f : base / aspect;
    v->tan_x = v->tan_y * aspect;
    for (i = 0; i < 4; i++) {
        const float *side = i < 2 ? v->right : v->up;
        float t = i < 2 ? v->tan_x : v->tan_y, sign = i & 1 ? -1.0f : 1.0f;
        for (k = 0; k < 3; k++) v->planes[i][k] = v->forward[k] * t + side[k] * sign;
        norm3(v->planes[i]);
        v->planes[i][3] = dot3(v->planes[i], v->origin);
    }
    v->leaf = cl.world ? bsp_leaf_at(cl.world, v->origin) : 0;
}

bool r_box_visible(const rview_t *v, const float *mins, const float *maxs)
{
    int i, k;
    for (i = 0; i < 4; i++) {
        const float *p = v->planes[i];
        float far_corner = 0;
        for (k = 0; k < 3; k++) far_corner += p[k] * (p[k] >= 0 ? maxs[k] : mins[k]);
        if (far_corner < p[3]) return false;
    }
    return true;
}

bool r_sphere_visible(const rview_t *v, const float *center, float radius)
{
    int i;
    for (i = 0; i < 4; i++)
        if (dot3(v->planes[i], center) - v->planes[i][3] < -radius) return false;
    return true;
}

typedef struct {
    const rview_t *v;
    const bsp_t *bsp;
    void (*face)(int index, void *ctx);
    void *ctx;
} walk_t;

static void walk(const walk_t *w, int child)
{
    while (child >= 0) {
        const node_t *n = &w->bsp->nodes[child];
        const plane_t *p;
        float d;
        int side, i;
        if (node_vis[child] != (uint8_t)vis_frame || !r_box_visible(w->v, n->mins, n->maxs)) return;
        p = &w->bsp->planes[n->plane];
        d = dot3(w->v->origin, p->normal) - p->dist;
        side = d < 0;
        walk(w, n->children[side]);
        for (i = n->first_face; i < n->first_face + n->num_faces; i++)
            if (face_seen[i] == vis_frame && w->bsp->faces[i].back == (d < 0)) w->face(i, w->ctx);
        child = n->children[!side];
    }
    {
        int leaf = ~child, i;
        const leaf_t *l = &w->bsp->leafs[leaf];
        if (!leaf || leaf_vis[leaf] != (uint8_t)vis_frame) return;
        for (i = 0; i < l->num_marks; i++) face_seen[w->bsp->marks[l->first_mark + i]] = vis_frame;
    }
}

void r_walk_world(const rview_t *v, void (*face)(int index, void *ctx), void *ctx)
{
    bsp_t *b = cl.world;
    const uint8_t *pvs = NULL;
    walk_t w;
    int i;
    if (b->num_leafs > leaf_cap) {
        leaf_cap = b->num_leafs;
        leaf_vis = xrealloc(leaf_vis, (size_t)leaf_cap);
        vis_frame = 0;
    }
    if (b->num_nodes > node_cap) {
        node_cap = b->num_nodes;
        node_vis = xrealloc(node_vis, (size_t)node_cap);
        vis_frame = 0;
    }
    if (b->num_faces > face_cap) {
        face_cap = b->num_faces;
        face_seen = xrealloc(face_seen, (size_t)face_cap * sizeof(int));
        vis_frame = 0;
    }
    /* leaf and node marks are bytes, so start over before they repeat */
    if (!vis_frame || (vis_frame & 255) == 255) {
        memset(leaf_vis, 0, (size_t)leaf_cap);
        memset(node_vis, 0, (size_t)node_cap);
        memset(face_seen, 0, (size_t)face_cap * sizeof(int));
        vis_frame = vis_frame ? vis_frame + 1 : 0;
    }
    vis_frame++;
    if (v->leaf > 0 && b->vis_size) pvs = bsp_pvs(b, v->leaf);
    for (i = 1; i < b->num_leafs; i++) {
        int node;
        if (pvs && i <= b->vis_leafs && !(pvs[(i - 1) >> 3] & (1 << ((i - 1) & 7)))) continue;
        leaf_vis[i] = (uint8_t)vis_frame;
        for (node = b->leafs[i].parent; node >= 0 && node_vis[node] != (uint8_t)vis_frame; node = b->nodes[node].parent)
            node_vis[node] = (uint8_t)vis_frame;
    }
    w.v = v;
    w.bsp = b;
    w.face = face;
    w.ctx = ctx;
    walk(&w, 0);
}

int r_entity_list(entity_t **out, int max)
{
    int n = 0, i, k;
    for (i = 0; i < cl.num_visible && n < max; i++) out[n++] = cl.visible[i];
    for (i = 0; i < cl.num_statics && n < max; i++) {
        entity_t *e = &cl.statics[i];
        if (!e->model) continue;
        for (k = 0; k < e->num_leafs && k < COUNTOF(e->leafs); k++) {
            int leaf = e->leafs[k] + 1;     /* stored as visibility bit numbers */
            if (leaf < leaf_cap && leaf_vis[leaf] == (uint8_t)vis_frame) break;
        }
        /* one reaching more leaves than we note is always drawn */
        if (k < e->num_leafs || !e->num_leafs) out[n++] = e;
    }
    return n;
}

void r_entity_axes(const float *angles, bool alias, float axis[3][3])
{
    float a[3], right[3];
    set3(a, alias ? -angles[0] : angles[0], angles[1], angles[2]);
    angle_vectors(a, axis[0], right, axis[2]);
    set3(axis[1], -right[0], -right[1], -right[2]);
}

void r_to_local(const float axis[3][3], const float *in, float *out)
{
    float x = dot3(in, axis[0]), y = dot3(in, axis[1]), z = dot3(in, axis[2]);
    set3(out, x, y, z);
}

void r_to_world(const float axis[3][3], const float *origin, const float *in, float *out)
{
    int k;
    float r[3];
    for (k = 0; k < 3; k++) r[k] = origin[k] + axis[0][k] * in[0] + axis[1][k] * in[1] + axis[2][k] * in[2];
    copy3(out, r);
}

void r_alias_light(const entity_t *e, const float axis[3][3], const rview_t *v, bool gun,
                   float *ambient, float *direct, float *dir)
{
    float light = bsp_light_at(cl.world, e->origin, cl.style_values), world_dir[3];
    float a, d;
    int i;
    for (i = 0; i < MAX_DLIGHTS; i++) {
        const dlight_t *l = &cl.lights[i];
        float delta[3], add;
        if (l->die < cl.time || l->radius <= 0) continue;
        sub3(delta, e->origin, l->origin);
        add = l->radius - len3(delta);
        if (add > 0) light += add;
    }
    if (gun && light < 24) light = 24;
    a = light < 128 ? light : 128;
    d = light < 192 - a ? light : 192 - a;
    if (a < 5) a = 5;
    *ambient = a;
    *direct = d > 0 ? d : 0;
    if (gun) set3(world_dir, -v->up[0], -v->up[1], -v->up[2]);
    else set3(world_dir, -1, 0, 0);
    r_to_local(axis, world_dir, dir);
}

float r_alias_blend(entity_t *e, double time, int *from, int *to)
{
    const alias_t *a = e->model->alias;
    int frame = e->frame >= 0 && e->frame < a->num_frames ? e->frame : 0;
    int pose = group_item(&a->frames[frame], (float)time + e->phase);
    float blend;
    if (e->pose_model != e->model || time < e->pose_start || !cvar_value("r_smooth")) {
        e->pose_model = e->model;
        e->pose_from = e->pose_to = pose;
        e->pose_start = (float)time;
    } else if (pose != e->pose_to) {
        e->pose_from = e->pose_to;
        e->pose_to = pose;
        e->pose_start = (float)time;
    }
    blend = clampf((float)(time - e->pose_start) / 0.1f, 0, 1);
    *from = e->pose_from;
    *to = e->pose_to;
    return blend;
}

int r_alias_skin(const entity_t *e, double time)
{
    const alias_t *a = e->model->alias;
    int skin = e->skin >= 0 && e->skin < a->num_skins ? e->skin : 0;
    return group_item(&a->skins[skin], (float)time + e->phase);
}

const sprimage_t *r_sprite_image(const entity_t *e, double time)
{
    const sprite_t *s = e->model->sprite;
    int frame = e->frame >= 0 && e->frame < s->num_frames ? e->frame : 0;
    return &s->images[group_item(&s->frames[frame], (float)time + e->phase)];
}

void r_sprite_corners(const entity_t *e, const rview_t *v, const sprimage_t *img, float out[4][3])
{
    float right[3], up[3], forward[3], dir[3];
    float x0 = (float)img->left, x1 = x0 + (float)img->width;
    float y1 = (float)img->top, y0 = y1 - (float)img->height;
    int i;
    switch (e->model->sprite->facing) {
    case 0:     /* upright, turned with the view */
        set3(right, v->forward[1], -v->forward[0], 0);
        norm3(right);
        set3(up, 0, 0, 1);
        break;
    case 1:     /* upright, turned towards the eye */
        sub3(dir, e->origin, v->origin);
        set3(right, dir[1], -dir[0], 0);
        norm3(right);
        set3(up, 0, 0, 1);
        break;
    case 3:     /* fixed in the world */
        angle_vectors(e->angles, forward, right, up);
        break;
    case 4: {   /* faces the view, rolled by the entity */
        float r = e->angles[ROLL] * (float)QPI / 180, c = cosf(r), s = sinf(r);
        for (i = 0; i < 3; i++) {
            right[i] = v->right[i] * c + v->up[i] * s;
            up[i] = v->right[i] * -s + v->up[i] * c;
        }
        break;
    }
    default:
        copy3(right, v->right);
        copy3(up, v->up);
    }
    for (i = 0; i < 3; i++) {
        float o = e->origin[i];
        out[0][i] = o + right[i] * x0 + up[i] * y1;
        out[1][i] = o + right[i] * x1 + up[i] * y1;
        out[2][i] = o + right[i] * x1 + up[i] * y0;
        out[3][i] = o + right[i] * x0 + up[i] * y0;
    }
}

void r_skin_coord(const alias_t *a, const triangle_t *tri, int corner, float *s, float *t)
{
    const texcoord_t *st = &a->st[tri->v[corner]];
    float u = (float)st->s;
    /* skins hold front and back side by side; seam vertices move to the back half */
    if (!tri->front && st->on_seam) u += (float)(a->skin_w / 2);
    *s = u + 0.5f;
    *t = (float)st->t + 0.5f;
}
