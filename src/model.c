/* Loading of maps, models and sprites. All file data is checked before use. */
#include "model.h"

#define BSP_VERSION 29

static model_t **cache;
static int num_cached;
static bsp_t *world;

typedef struct { const uint8_t *p; int size; int count; } lump_t;

static void check(bool ok, const char *name, const char *what)
{
    if (!ok) host_error("%s is damaged: bad %s", name, what);
}

static lump_t get_lump(const uint8_t *data, int size, int index, int stride, const char *name)
{
    lump_t l;
    int ofs = get_i32(data + 4 + index * 8), len = get_i32(data + 8 + index * 8);
    check(ofs >= 0 && len >= 0 && ofs <= size - len, name, "lump");
    l.p = data + ofs;
    l.size = len;
    l.count = len / stride;
    return l;
}

static void placeholder_texture(texture_t *t)
{
    static uint8_t px[4][256];
    int level, x, y;
    for (level = 0; level < 4; level++) {
        int n = 16 >> level;
        for (y = 0; y < n; y++)
            for (x = 0; x < n; x++) px[level][y * n + x] = (x < n / 2) != (y < n / 2) ? 0 : 15;
        t->pixels[level] = px[level];
    }
    strcpy(t->name, "(missing)");
    t->width = t->height = 16;
}

/* "+0name".."+9name" cycle in order; "+aname".."+jname" are the alternate cycle. */
static void link_animations(bsp_t *b)
{
    int i, j, k;
    for (i = 0; i < b->num_textures; i++) {
        texture_t *t = b->textures[i], *main_set[10] = { 0 }, *alt_set[10] = { 0 };
        int nm = 0, na = 0, slot;
        bool is_alt;
        if (t->name[0] != '+' || !t->name[1]) continue;
        for (j = 0; j < b->num_textures; j++) {
            texture_t *o = b->textures[j];
            if (o->name[0] != '+' || !o->name[1] || strcmp(o->name + 2, t->name + 2)) continue;
            slot = o->name[1];
            if (slot >= '0' && slot <= '9') main_set[slot - '0'] = o;
            else if (slot >= 'a' && slot <= 'j') alt_set[slot - 'a'] = o;
        }
        for (k = 0; k < 10; k++) {
            if (main_set[k]) main_set[nm++] = main_set[k];
        }
        for (k = 0; k < 10; k++) {
            if (alt_set[k]) alt_set[na++] = alt_set[k];
        }
        is_alt = t->name[1] >= 'a';
        t->anim_count = is_alt ? na : nm;
        t->alt_count = is_alt ? nm : na;
        memcpy(t->anim, is_alt ? alt_set : main_set, sizeof(t->anim));
        memcpy(t->alt, is_alt ? main_set : alt_set, sizeof(t->alt));
    }
}

texture_t *texture_frame(texture_t *base, int entity_frame, float time)
{
    int step = (int)(time * 10) / 2;
    if (step < 0) step = 0;
    if (entity_frame && base->alt_count) return base->alt[step % base->alt_count];
    if (base->anim_count) return base->anim[step % base->anim_count];
    return base;
}

static void load_textures(bsp_t *b, lump_t l)
{
    int count = 0, i, level;
    if (l.size >= 4) count = get_i32(l.p);
    check(count >= 0 && count <= (l.size - 4) / 4 + 1, b->name, "texture table");
    b->num_textures = count;
    b->textures = xcalloc((size_t)count + 1, sizeof(*b->textures));
    for (i = 0; i <= count; i++) {
        texture_t *t = b->textures[i] = xcalloc(1, sizeof(texture_t));
        int ofs = i < count ? get_i32(l.p + 4 + i * 4) : -1;
        const uint8_t *m;
        int k;
        t->id = i;
        if (ofs < 0 || ofs > l.size - 40) {
            placeholder_texture(t);
            continue;
        }
        m = l.p + ofs;
        for (k = 0; k < 16 && m[k]; k++) t->name[k] = (char)(m[k] >= 'A' && m[k] <= 'Z' ? m[k] + 32 : m[k]);
        t->width = get_i32(m + 16);
        t->height = get_i32(m + 20);
        check(t->width > 0 && t->height > 0 && t->width <= 4096 && t->height <= 4096, b->name, "texture size");
        for (level = 0; level < 4; level++) {
            int at = get_i32(m + 24 + level * 4);
            int bytes = (t->width >> level) * (t->height >> level);
            check(at >= 0 && ofs + at <= l.size - bytes, b->name, "texture data");
            t->pixels[level] = m + at;
        }
        t->sky = !strncmp(t->name, "sky", 3) && t->width >= 256 && t->height >= 128;
        t->liquid = t->name[0] == '*';
    }
    link_animations(b);
}

static void light_span(const bsp_t *b, const face_t *f, const float *axis, int *lo_out, int *hi_out)
{
    float lo = 1e30f, hi = -1e30f;
    int i;
    for (i = 0; i < f->num_verts; i++) {
        const float *v = b->verts + 3 * b->face_verts[f->first_vert + i];
        /* 32-bit rounding lands on the same cell boundaries the light compiler used */
        float d = (float)((double)v[0] * axis[0] + (double)v[1] * axis[1] + (double)v[2] * axis[2] + axis[3]);
        if (d < lo) lo = d;
        if (d > hi) hi = d;
    }
    /* a damaged file can hold any number: report an impossible size, don't overflow */
    if (!(lo >= -1e7f && hi <= 1e7f && lo <= hi)) {
        lo = 0;
        hi = 1e7f;
    }
    *lo_out = (int)floorf(lo / 16);
    *hi_out = (int)ceilf(hi / 16);
}

static int face_edges(const uint8_t *faces, int i, bool wide)
{
    int n = wide ? get_i32(faces + i * 28 + 12) : get_i16(faces + i * 20 + 8);
    return n > 0 && n <= 64 ? n : 0;    /* 0 fails the check below */
}

static void load_faces(bsp_t *b, lump_t faces, lump_t infos, lump_t edges, lump_t surfedges, bool wide)
{
    int i, k, total = 0;

    b->num_texinfo = infos.count;
    b->texinfo = xcalloc((size_t)infos.count, sizeof(texinfo_t));
    for (i = 0; i < infos.count; i++) {
        const uint8_t *p = infos.p + i * 40;
        texinfo_t *ti = &b->texinfo[i];
        float scale;
        int tex = get_i32(p + 32);
        for (k = 0; k < 4; k++) {
            ti->s[k] = get_f32(p + k * 4);
            ti->t[k] = get_f32(p + 16 + k * 4);
        }
        ti->texture = b->textures[tex >= 0 && tex < b->num_textures ? tex : b->num_textures];
        ti->special = (get_i32(p + 36) & 1) != 0;
        scale = (len3(ti->s) + len3(ti->t)) / 2;
        ti->mip_adjust = scale < 0.32f ? 4 : scale < 0.49f ? 3 : scale < 0.99f ? 2 : 1;
    }

    b->num_faces = faces.count;
    b->faces = xcalloc((size_t)faces.count, sizeof(face_t));
    for (i = 0; i < faces.count; i++) total += face_edges(faces.p, i, wide);
    b->num_face_verts = total;
    b->face_verts = xcalloc((size_t)total, sizeof(int));

    total = 0;
    for (i = 0; i < faces.count; i++) {
        const uint8_t *p = faces.p + i * (wide ? 28 : 20);
        face_t *f = &b->faces[i];
        int plane = wide ? get_i32(p) : get_u16(p), first = get_i32(p + (wide ? 8 : 4));
        int num = face_edges(faces.p, i, wide), info = wide ? get_i32(p + 16) : get_i16(p + 10);
        check(plane >= 0 && plane < b->num_planes, b->name, "face plane");
        check(num >= 3 && num <= 64 && first >= 0 && first <= surfedges.count - num, b->name, "face edges");
        check(info >= 0 && info < b->num_texinfo, b->name, "face texinfo");
        f->plane = &b->planes[plane];
        f->back = (wide ? get_i32(p + 4) : get_i16(p + 2)) != 0;
        f->info = &b->texinfo[info];
        f->first_vert = total;
        f->num_verts = num;
        for (k = 0; k < num; k++) {
            int e = get_i32(surfedges.p + (first + k) * 4);
            int ae = e < 0 ? -e : e;
            int v;
            check(ae >= 0 && ae < edges.count, b->name, "edge");
            v = wide ? get_i32(edges.p + ae * 8 + (e < 0 ? 4 : 0)) : get_u16(edges.p + ae * 4 + (e < 0 ? 2 : 0));
            check(v >= 0 && v < b->num_verts, b->name, "vertex");
            b->face_verts[total++] = v;
        }
        memcpy(f->styles, p + (wide ? 20 : 12), 4);
        while (f->num_styles < 4 && f->styles[f->num_styles] != 255) f->num_styles++;
        f->light_offset = get_i32(p + (wide ? 24 : 16));
        if (!f->info->special) {
            int s0, s1, t0, t1;
            light_span(b, f, f->info->s, &s0, &s1);
            light_span(b, f, f->info->t, &t0, &t1);
            f->texmins[0] = s0 * 16;
            f->texmins[1] = t0 * 16;
            f->light_w = s1 - s0 + 1;
            f->light_h = t1 - t0 + 1;
            check(f->light_w > 0 && f->light_h > 0 && f->light_w <= 256 && f->light_h <= 256, b->name, "surface extents");
            if (f->light_offset < 0 || f->light_offset > b->light_size - f->light_w * f->light_h * f->num_styles)
                f->light_offset = -1;
        } else {
            f->light_offset = -1;
        }
    }
}

static void link_parents(bsp_t *b)
{
    int i, side;
    for (i = 0; i < b->num_nodes; i++) b->nodes[i].parent = -1;
    for (i = 0; i < b->num_nodes; i++) {
        for (side = 0; side < 2; side++) {
            int c = b->nodes[i].children[side];
            if (c < 0) b->leafs[~c].parent = i;
            else b->nodes[c].parent = i;
        }
    }
}

static void free_bsp(bsp_t *b)
{
    int i;
    if (!b) return;
    for (i = 0; i <= b->num_textures; i++) free(b->textures ? b->textures[i] : NULL);
    free(b->textures); free(b->planes); free(b->verts); free(b->texinfo); free(b->faces);
    free(b->face_verts); free(b->nodes); free(b->leafs); free(b->marks); free(b->clipnodes);
    free(b->pointnodes); free(b->entities); free(b->models); free(b->pvs); free(b->data);
    free(b);
}

static void hull_setup(hull_t *h, const clipnode_t *nodes, const plane_t *planes, int first,
                       float mx, float my, float mz, float Mx, float My, float Mz)
{
    h->nodes = nodes;
    h->planes = planes;
    h->first = first;
    set3(h->clip_mins, mx, my, mz);
    set3(h->clip_maxs, Mx, My, Mz);
}

static bsp_t *load_bsp(const char *name)
{
    int size, i, k;
    uint8_t *data = fs_load(name, &size);
    bsp_t *b;
    bool wide;                  /* BSP2: 32-bit indices, for very large levels */
    lump_t ents, planes, textures, verts, vis, nodes, texinfo, faces, lighting, clips, leafs, marks, edges, surfedges, models;

    if (!data) return NULL;
    check(size >= 4 + 15 * 8 && (get_i32(data) == BSP_VERSION || !memcmp(data, "BSP2", 4)), name,
          "header (only BSP version 29 and BSP2 are supported)");
    wide = !memcmp(data, "BSP2", 4);
    b = xcalloc(1, sizeof(*b));
    q_strlcpy(b->name, name, sizeof(b->name));
    b->data = data;

    ents = get_lump(data, size, 0, 1, name);
    planes = get_lump(data, size, 1, 20, name);
    textures = get_lump(data, size, 2, 1, name);
    verts = get_lump(data, size, 3, 12, name);
    vis = get_lump(data, size, 4, 1, name);
    nodes = get_lump(data, size, 5, wide ? 44 : 24, name);
    texinfo = get_lump(data, size, 6, 40, name);
    faces = get_lump(data, size, 7, wide ? 28 : 20, name);
    lighting = get_lump(data, size, 8, 1, name);
    clips = get_lump(data, size, 9, wide ? 12 : 8, name);
    leafs = get_lump(data, size, 10, wide ? 44 : 28, name);
    marks = get_lump(data, size, 11, wide ? 4 : 2, name);
    edges = get_lump(data, size, 12, wide ? 8 : 4, name);
    surfedges = get_lump(data, size, 13, 4, name);
    models = get_lump(data, size, 14, 64, name);

    b->entities = xcalloc((size_t)ents.size + 1, 1);
    memcpy(b->entities, ents.p, (size_t)ents.size);
    b->lighting = lighting.p;
    b->light_size = lighting.size;
    b->visibility = vis.p;
    b->vis_size = vis.size;

    b->num_planes = planes.count;
    b->planes = xcalloc((size_t)planes.count, sizeof(plane_t));
    for (i = 0; i < planes.count; i++) {
        const uint8_t *p = planes.p + i * 20;
        for (k = 0; k < 3; k++) b->planes[i].normal[k] = get_f32(p + k * 4);
        b->planes[i].dist = get_f32(p + 12);
        b->planes[i].type = get_i32(p + 16);
    }

    b->num_verts = verts.count;
    b->verts = xcalloc((size_t)verts.count, 3 * sizeof(float));
    for (i = 0; i < verts.count * 3; i++) b->verts[i] = get_f32(verts.p + i * 4);

    check(nodes.count > 0 && leafs.count > 0 && models.count > 0, name, "tree");
    b->num_nodes = nodes.count;
    b->nodes = xcalloc((size_t)nodes.count, sizeof(node_t));
    b->num_leafs = leafs.count;
    b->leafs = xcalloc((size_t)leafs.count, sizeof(leaf_t));
    for (i = 0; i < nodes.count; i++) {
        const uint8_t *p = nodes.p + i * (wide ? 44 : 24);
        node_t *n = &b->nodes[i];
        n->plane = get_i32(p);
        check(n->plane >= 0 && n->plane < planes.count, name, "node plane");
        for (k = 0; k < 2; k++) {
            int c = wide ? get_i32(p + 4 + k * 4) : get_i16(p + 4 + k * 2);
            n->children[k] = c;
            /* children always come after their parent, which also rules out cycles */
            check(c >= 0 ? c < nodes.count && c > i : ~c < leafs.count, name, "node child");
        }
        for (k = 0; k < 3; k++) {
            n->mins[k] = wide ? get_f32(p + 12 + k * 4) : get_i16(p + 8 + k * 2);
            n->maxs[k] = wide ? get_f32(p + 24 + k * 4) : get_i16(p + 14 + k * 2);
        }
        n->first_face = wide ? get_i32(p + 36) : get_u16(p + 20);
        n->num_faces = wide ? get_i32(p + 40) : get_u16(p + 22);
        check(n->first_face >= 0 && n->num_faces >= 0 && n->first_face <= faces.count - n->num_faces, name, "node faces");
    }
    b->num_marks = marks.count;
    b->marks = xcalloc((size_t)marks.count, sizeof(int));
    for (i = 0; i < marks.count; i++) {
        b->marks[i] = wide ? get_i32(marks.p + i * 4) : get_u16(marks.p + i * 2);
        check(b->marks[i] >= 0 && b->marks[i] < faces.count, name, "mark");
    }
    for (i = 0; i < leafs.count; i++) {
        const uint8_t *p = leafs.p + i * (wide ? 44 : 28);
        leaf_t *l = &b->leafs[i];
        l->contents = get_i32(p);
        if (l->contents >= 0) l->contents = CONTENTS_EMPTY;
        l->vis_offset = get_i32(p + 4);
        l->first_mark = wide ? get_i32(p + 32) : get_u16(p + 20);
        l->num_marks = wide ? get_i32(p + 36) : get_u16(p + 22);
        check(l->first_mark >= 0 && l->num_marks >= 0 && l->first_mark <= marks.count - l->num_marks, name, "leaf marks");
        memcpy(l->ambient, p + (wide ? 40 : 24), 4);
        l->parent = -1;
    }

    load_textures(b, textures);
    load_faces(b, faces, texinfo, edges, surfedges, wide);
    link_parents(b);

    b->num_clipnodes = clips.count;
    b->clipnodes = xcalloc((size_t)clips.count, sizeof(clipnode_t));
    for (i = 0; i < clips.count; i++) {
        const uint8_t *p = clips.p + i * (wide ? 12 : 8);
        b->clipnodes[i].plane = get_i32(p);
        check(b->clipnodes[i].plane >= 0 && b->clipnodes[i].plane < planes.count, name, "clip plane");
        for (k = 0; k < 2; k++) {
            int c = wide ? get_i32(p + 4 + k * 4) : get_i16(p + 4 + k * 2);
            /* very large maps store node indices above 32767 as unsigned */
            if (!wide && c < -15) c += 65536;
            b->clipnodes[i].children[k] = c;
            check(c < 0 || (c < clips.count && c > i), name, "clip child");
        }
    }
    /* the drawing tree doubles as the point-sized hull once leaves become contents */
    b->pointnodes = xcalloc((size_t)nodes.count, sizeof(clipnode_t));
    for (i = 0; i < nodes.count; i++) {
        b->pointnodes[i].plane = b->nodes[i].plane;
        for (k = 0; k < 2; k++) {
            int c = b->nodes[i].children[k];
            b->pointnodes[i].children[k] = c >= 0 ? c : b->leafs[~c].contents;
        }
    }

    b->num_models = models.count;
    b->models = xcalloc((size_t)models.count, sizeof(model_t));
    for (i = 0; i < models.count; i++) {
        const uint8_t *p = models.p + i * 64;
        model_t *m = &b->models[i];
        int heads[4];
        if (i == 0) q_strlcpy(m->name, name, sizeof(m->name));
        else snprintf(m->name, sizeof(m->name), "*%d", i);
        m->type = MOD_BRUSH;
        m->bsp = b;
        for (k = 0; k < 3; k++) {
            float a, c;
            m->mins[k] = get_f32(p + k * 4) - 1;
            m->maxs[k] = get_f32(p + 12 + k * 4) + 1;
            a = fabsf(m->mins[k]);
            c = fabsf(m->maxs[k]);
            m->radius += (a > c ? a : c) * (a > c ? a : c);
        }
        m->radius = sqrtf(m->radius);
        for (k = 0; k < 4; k++) heads[k] = get_i32(p + 36 + k * 4);
        if (i == 0) b->vis_leafs = get_i32(p + 52);
        m->first_face = get_i32(p + 56);
        m->num_faces = get_i32(p + 60);
        check(m->first_face >= 0 && m->num_faces >= 0 && m->first_face <= faces.count - m->num_faces, name, "model faces");
        check(heads[0] >= 0 && heads[0] < nodes.count, name, "model head node");
        for (k = 1; k < 3; k++) check(heads[k] < clips.count, name, "model hull");
        m->head_node = heads[0];
        hull_setup(&m->hulls[0], b->pointnodes, b->planes, heads[0], 0, 0, 0, 0, 0, 0);
        hull_setup(&m->hulls[1], b->clipnodes, b->planes, heads[1], -16, -16, -24, 16, 16, 32);
        hull_setup(&m->hulls[2], b->clipnodes, b->planes, heads[2], -32, -32, -24, 32, 32, 64);
    }
    check(b->vis_leafs >= 0 && b->vis_leafs < leafs.count, name, "visible leaf count");
    b->pvs = xcalloc((size_t)(b->vis_leafs + 7) / 8 + 1, 1);
    return b;
}

bsp_t *mod_load_world(const char *name)
{
    bsp_t *b;
    if (world && !strcmp(world->name, name)) return world;
    b = load_bsp(name);
    if (!b) return NULL;
    free_bsp(world);
    world = b;
    return world;
}

int bsp_leaf_at(const bsp_t *b, const float *p)
{
    int num = 0;
    while (num >= 0) {
        const node_t *n = &b->nodes[num];
        const plane_t *pl = &b->planes[n->plane];
        num = n->children[dot3(pl->normal, p) - pl->dist > 0 ? 0 : 1];
    }
    return ~num;
}

/* Rows are stored with runs of zero bytes collapsed to a (0, count) pair. */
const uint8_t *bsp_pvs(bsp_t *b, int leaf)
{
    int size = (b->vis_leafs + 7) / 8;
    int i = b->leafs[leaf].vis_offset, o = 0;
    if (leaf == 0 || i < 0 || !b->vis_size) {
        memset(b->pvs, 255, (size_t)size);
        return b->pvs;
    }
    memset(b->pvs, 0, (size_t)size);
    while (o < size && i < b->vis_size) {
        int v = b->visibility[i++];
        if (v) b->pvs[o++] = (uint8_t)v;
        else if (i < b->vis_size) o += b->visibility[i++];
    }
    return b->pvs;
}

static void touching(const bsp_t *b, int node, const float *mins, const float *maxs, int *out, int max, int *count)
{
    while (node >= 0) {
        const node_t *n = &b->nodes[node];
        const plane_t *pl = &b->planes[n->plane];
        float lo = -pl->dist, hi = -pl->dist;
        int k;
        for (k = 0; k < 3; k++) {
            float a = mins[k] * pl->normal[k], c = maxs[k] * pl->normal[k];
            lo += a < c ? a : c;
            hi += a > c ? a : c;
        }
        if (hi >= 0 && lo < 0) {
            touching(b, n->children[0], mins, maxs, out, max, count);
            node = n->children[1];
        } else {
            node = n->children[hi >= 0 ? 0 : 1];
        }
    }
    if (b->leafs[~node].contents != CONTENTS_SOLID && ~node > 0) {
        if (*count < max) out[*count] = ~node - 1;
        (*count)++;
    }
}

int bsp_leafs_touching(const bsp_t *b, const float *mins, const float *maxs, int *out, int max)
{
    int count = 0;
    touching(b, 0, mins, maxs, out, max, &count);
    return count;
}

static float light_below(const bsp_t *b, int node, float x, float y, float top, float bottom, const float *styles)
{
    while (node >= 0) {
        const node_t *n = &b->nodes[node];
        const plane_t *pl = &b->planes[n->plane];
        float flat = pl->normal[0] * x + pl->normal[1] * y - pl->dist;
        float a = flat + pl->normal[2] * top, c = flat + pl->normal[2] * bottom;
        int side = a < 0, i, k;
        float z, above;
        if ((c < 0) == (a < 0)) {
            node = n->children[side];
            continue;
        }
        z = top + (bottom - top) * (a / (a - c));
        above = light_below(b, n->children[side], x, y, top, z, styles);
        if (above >= 0) return above;
        for (i = 0; i < n->num_faces; i++) {
            const face_t *f = &b->faces[n->first_face + i];
            const texinfo_t *ti = f->info;
            int s, t, at;
            float fs, ft, sum = 0;
            if (ti->special) continue;
            /* compared as floats: a damaged file can put these far outside an int */
            fs = floorf(x * ti->s[0] + y * ti->s[1] + z * ti->s[2] + ti->s[3]) - (float)f->texmins[0];
            ft = floorf(x * ti->t[0] + y * ti->t[1] + z * ti->t[2] + ti->t[3]) - (float)f->texmins[1];
            if (!(fs >= 0 && ft >= 0 && fs <= (float)((f->light_w - 1) * 16) && ft <= (float)((f->light_h - 1) * 16)))
                continue;
            s = (int)fs;
            t = (int)ft;
            if (f->light_offset < 0) return 0;
            at = f->light_offset + (t >> 4) * f->light_w + (s >> 4);
            for (k = 0; k < f->num_styles; k++) {
                sum += (float)b->lighting[at] * styles[f->styles[k] < 64 ? f->styles[k] : 64];
                at += f->light_w * f->light_h;
            }
            return sum / 256;
        }
        return light_below(b, n->children[!side], x, y, z, bottom, styles);
    }
    return -1;
}

float bsp_light_at(const bsp_t *b, const float *p, const float *style_values)
{
    float hit;
    if (!b->light_size) return 255;
    hit = light_below(b, 0, p[0], p[1], p[2], p[2] - 2048, style_values);
    return hit > 0 ? hit : 0;
}

int group_item(const group_t *g, float time)
{
    float total, t;
    int i = 0;
    if (!g->times || g->count == 1) return g->items[0];
    total = g->times[g->count - 1];
    t = total > 0 ? time - floorf(time / total) * total : 0;
    while (i < g->count - 1 && g->times[i] <= t) i++;
    return g->items[i];
}

/* ---- alias models and sprites -------------------------------------------- */

typedef struct { const uint8_t *p; int size, pos; const char *name; } reader_t;

static const uint8_t *take(reader_t *r, int n)
{
    check(n >= 0 && r->pos <= r->size - n, r->name, "length");
    r->pos += n;
    return r->p + r->pos - n;
}
static int rd_i32(reader_t *r) { return get_i32(take(r, 4)); }
static float rd_f32(reader_t *r) { return get_f32(take(r, 4)); }

static int rd_count(reader_t *r, int limit)
{
    int n = rd_i32(r);
    check(n > 0 && n <= limit, r->name, "count");
    return n;
}

/* Vertex normals as the average of the surrounding triangles' unit normals. */
static float *smooth_normals(const alias_t *a, const uint8_t *pose)
{
    float *out = xcalloc((size_t)a->num_verts, 3 * sizeof(float));
    int t, k;
    for (t = 0; t < a->num_tris; t++) {
        const int *v = a->tris[t].v;
        const uint8_t *p0 = pose + v[0] * 4, *p1 = pose + v[1] * 4, *p2 = pose + v[2] * 4;
        float u[3], w[3], n[3];
        for (k = 0; k < 3; k++) {
            u[k] = (float)(p2[k] - p0[k]) * a->scale[k];
            w[k] = (float)(p1[k] - p0[k]) * a->scale[k];
        }
        set3(n, u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]);
        norm3(n);
        for (k = 0; k < 3; k++) add3(out + v[k] * 3, out + v[k] * 3, n);
    }
    for (t = 0; t < a->num_verts; t++) norm3(out + t * 3);
    return out;
}

static void load_alias(model_t *m, reader_t *r)
{
    alias_t *a = m->alias = xcalloc(1, sizeof(*a));
    int i, k, skin_size, cap_skins = 0, cap_poses = 0;
    check(rd_i32(r) == 6, r->name, "model version");
    for (k = 0; k < 3; k++) a->scale[k] = rd_f32(r);
    for (k = 0; k < 3; k++) a->offset[k] = rd_f32(r);
    m->radius = rd_f32(r);
    take(r, 12);
    a->num_skins = rd_count(r, 256);
    a->skin_w = rd_count(r, 4096);
    a->skin_h = rd_count(r, 4096);
    a->num_verts = rd_count(r, 8192);
    a->num_tris = rd_count(r, 16384);
    a->num_frames = rd_count(r, 4096);
    a->random_phase = rd_i32(r) == 1;
    m->flags = rd_i32(r);
    take(r, 4);
    set3(m->mins, -16, -16, -16);
    set3(m->maxs, 16, 16, 16);

    skin_size = a->skin_w * a->skin_h;
    a->skins = xcalloc((size_t)a->num_skins, sizeof(group_t));
    for (i = 0; i < a->num_skins; i++) {
        group_t *g = &a->skins[i];
        int grouped = rd_i32(r);
        g->count = grouped ? rd_count(r, 256) : 1;
        if (grouped) {
            g->times = xcalloc((size_t)g->count, sizeof(float));
            for (k = 0; k < g->count; k++) g->times[k] = rd_f32(r);
        }
        g->items = xcalloc((size_t)g->count, sizeof(int));
        for (k = 0; k < g->count; k++) {
            if (a->num_skin_pixels == cap_skins) {
                cap_skins = cap_skins * 2 + 8;
                a->skin_pixels = xrealloc((void *)a->skin_pixels, (size_t)cap_skins * sizeof(*a->skin_pixels));
            }
            g->items[k] = a->num_skin_pixels;
            a->skin_pixels[a->num_skin_pixels++] = take(r, skin_size);
        }
    }

    a->st = xcalloc((size_t)a->num_verts, sizeof(texcoord_t));
    for (i = 0; i < a->num_verts; i++) {
        a->st[i].on_seam = rd_i32(r);
        a->st[i].s = rd_i32(r);
        a->st[i].t = rd_i32(r);
    }
    a->tris = xcalloc((size_t)a->num_tris, sizeof(triangle_t));
    for (i = 0; i < a->num_tris; i++) {
        a->tris[i].front = rd_i32(r);
        for (k = 0; k < 3; k++) {
            a->tris[i].v[k] = rd_i32(r);
            check(a->tris[i].v[k] >= 0 && a->tris[i].v[k] < a->num_verts, r->name, "triangle");
        }
    }

    a->frames = xcalloc((size_t)a->num_frames, sizeof(group_t));
    for (i = 0; i < a->num_frames; i++) {
        group_t *g = &a->frames[i];
        int grouped = rd_i32(r);
        g->count = grouped ? rd_count(r, 1024) : 1;
        if (grouped) {
            take(r, 8);
            g->times = xcalloc((size_t)g->count, sizeof(float));
            for (k = 0; k < g->count; k++) g->times[k] = rd_f32(r);
        }
        g->items = xcalloc((size_t)g->count, sizeof(int));
        for (k = 0; k < g->count; k++) {
            take(r, 8 + 16);    /* packed bounds and name */
            if (a->num_poses == cap_poses) {
                cap_poses = cap_poses * 2 + 32;
                a->poses = xrealloc((void *)a->poses, (size_t)cap_poses * sizeof(*a->poses));
            }
            g->items[k] = a->num_poses;
            a->poses[a->num_poses++] = take(r, a->num_verts * 4);
        }
    }
    a->normals = xcalloc((size_t)a->num_poses, sizeof(*a->normals));
    for (i = 0; i < a->num_poses; i++) a->normals[i] = smooth_normals(a, a->poses[i]);
}

static void load_sprite(model_t *m, reader_t *r)
{
    sprite_t *s = m->sprite = xcalloc(1, sizeof(*s));
    int width, height, i, k, cap = 0;
    check(rd_i32(r) == 1, r->name, "sprite version");
    s->facing = rd_i32(r);
    m->radius = rd_f32(r);
    width = rd_i32(r);
    height = rd_i32(r);
    s->num_frames = rd_count(r, 1024);
    take(r, 4);
    s->random_phase = rd_i32(r) == 1;
    set3(m->mins, -width / 2.0f, -width / 2.0f, -height / 2.0f);
    set3(m->maxs, width / 2.0f, width / 2.0f, height / 2.0f);
    s->frames = xcalloc((size_t)s->num_frames, sizeof(group_t));
    for (i = 0; i < s->num_frames; i++) {
        group_t *g = &s->frames[i];
        int grouped = rd_i32(r);
        g->count = grouped ? rd_count(r, 1024) : 1;
        if (grouped) {
            g->times = xcalloc((size_t)g->count, sizeof(float));
            for (k = 0; k < g->count; k++) g->times[k] = rd_f32(r);
        }
        g->items = xcalloc((size_t)g->count, sizeof(int));
        for (k = 0; k < g->count; k++) {
            sprimage_t *im;
            if (s->num_images == cap) {
                cap = cap * 2 + 8;
                s->images = xrealloc(s->images, (size_t)cap * sizeof(*s->images));
            }
            g->items[k] = s->num_images;
            im = &s->images[s->num_images++];
            im->gpu = NULL;
            im->left = rd_i32(r);
            im->top = rd_i32(r);
            im->width = rd_count(r, 4096);
            im->height = rd_count(r, 4096);
            im->pixels = take(r, im->width * im->height);
        }
    }
}

model_t *mod_load(const char *name)
{
    int i, size;
    size_t n = strlen(name);
    uint8_t *data;
    model_t *m;
    reader_t r;

    if (!*name) return NULL;
    if (name[0] == '*') {
        i = atoi(name + 1);
        return world && i > 0 && i < world->num_models ? &world->models[i] : NULL;
    }
    if (world && !strcmp(world->name, name)) return &world->models[0];
    for (i = 0; i < num_cached; i++)
        if (!strcmp(cache[i]->name, name)) return cache[i];

    if (n > 4 && !strcmp(name + n - 4, ".bsp")) {   /* small pickup maps: ammo boxes and such */
        bsp_t *b = load_bsp(name);
        if (!b) return NULL;
        m = &b->models[0];
    } else {
        data = fs_load(name, &size);
        if (!data) return NULL;
        check(size > 8, name, "length");
        m = xcalloc(1, sizeof(*m));
        q_strlcpy(m->name, name, sizeof(m->name));
        m->data = data;
        r.p = data;
        r.size = size;
        r.pos = 4;
        r.name = name;
        if (!memcmp(data, "IDPO", 4)) {
            m->type = MOD_ALIAS;
            load_alias(m, &r);
        } else {
            check(!memcmp(data, "IDSP", 4), name, "model signature");
            m->type = MOD_SPRITE;
            load_sprite(m, &r);
        }
    }
    cache = xrealloc(cache, (size_t)(num_cached + 1) * sizeof(*cache));
    cache[num_cached++] = m;
    return m;
}
