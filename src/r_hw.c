/* The hardware renderer: what to draw and in which order, for whichever graphics
 * API is behind gpu.h. It keeps the palette look of the software renderer:
 * textures stay as palette indices and the shaders light them through a table
 * of shaded colours. */
#include "platform.h"
#include "render.h"
#include "gpu.h"

static const gpu_t *gpu;

/* ---- state ---------------------------------------------------------------- */

typedef struct { int first, count; } frange_t;

typedef struct gbsp_s {
    const bsp_t *bsp;
    gpu_buf_t verts;
    gpu_tex_t lightmap;
    gpu_tex_t *textures;        /* one per map texture */
    frange_t *faces;            /* vertex range of each face */
    int num_textures;           /* the map itself may be gone by the time we are freed */
    struct gbsp_s *next;
} gbsp_t;

typedef struct {
    gpu_buf_t poses, texels;
    gpu_tex_t *skins;
    int num_verts;
} galias_t;

static gbsp_t *gbsps;
static int win_w, win_h;
static const uint32_t *frame_shades;
static rview_t rv;
static double rtime;
static gpu_uniforms_t uniforms;

/* models keep their GPU objects here so they can be released */
static alias_t **alias_owners;
static int num_alias_owners, cap_alias_owners;
static sprimage_t **sprite_owners;
static int num_sprite_owners, cap_sprite_owners;

static gpu_tex_t index_texture(int w, int h, const uint8_t *const *levels, int num_levels, int sampling)
{
    return gpu->texture_new(w, h, GPU_R8, levels, num_levels, sampling);
}

/* ---- map data ------------------------------------------------------------- */

static void free_bsps(void)
{
    gbsp_t *g = gbsps, *next;
    int i;
    for (; g; g = next) {
        next = g->next;
        gpu->buffer_free(g->verts);
        gpu->texture_free(g->lightmap);
        for (i = 0; i < g->num_textures; i++)
            if (g->textures[i]) gpu->texture_free(g->textures[i]);
        free(g->textures);
        free(g->faces);
        free(g);
    }
    gbsps = NULL;
}

/* Packs every face's lightmap into one atlas, one style per colour channel,
 * and turns the faces into triangles. */
static gbsp_t *upload_bsp(const bsp_t *b)
{
    enum { ATLAS = 1024 };
    gbsp_t *g;
    gpu_wvert_t *verts;
    uint8_t *atlas;
    int *at_x, *at_y, i, k, x = 3, y = 0, row = 2, height, total = 0, n = 0, max_size;
    const uint8_t *level;

    for (g = gbsps; g; g = g->next)
        if (g->bsp == b) return g;
    g = xcalloc(1, sizeof(*g));
    g->bsp = b;
    g->faces = xcalloc((size_t)b->num_faces, sizeof(*g->faces));
    g->num_textures = b->num_textures;
    g->textures = xcalloc((size_t)b->num_textures, sizeof(gpu_tex_t));
    at_x = xcalloc((size_t)b->num_faces, sizeof(int));
    at_y = xcalloc((size_t)b->num_faces, sizeof(int));

    /* shelves, with a black 2x2 patch at the origin for unlit faces */
    for (i = 0; i < b->num_faces; i++) {
        const face_t *f = &b->faces[i];
        total += f->num_verts >= 3 ? (f->num_verts - 2) * 3 : 0;
        if (f->info->special || f->light_offset < 0) continue;
        if (x + f->light_w > ATLAS) {
            x = 0;
            y += row + 1;
            row = 0;
        }
        at_x[i] = x;
        at_y[i] = y;
        x += f->light_w + 1;
        if (f->light_h > row) row = f->light_h;
    }
    for (height = 64; height < y + row + 1; height *= 2) {}
    max_size = gpu->max_texture_size();
    if (height > max_size) {
        con_printf("This map needs a larger lightmap texture than the graphics card allows\n");
        height = max_size;
    }
    atlas = xcalloc((size_t)ATLAS * (size_t)height, 4);
    for (i = 0; i < b->num_faces; i++) {
        const face_t *f = &b->faces[i];
        const uint8_t *lm;
        int s, t;
        if (f->info->special || f->light_offset < 0 || !b->light_size || at_y[i] + f->light_h > height) continue;
        lm = b->lighting + f->light_offset;
        for (k = 0; k < f->num_styles; k++)
            for (t = 0; t < f->light_h; t++)
                for (s = 0; s < f->light_w; s++)
                    atlas[((at_y[i] + t) * ATLAS + at_x[i] + s) * 4 + k] = *lm++;
    }
    level = atlas;
    g->lightmap = gpu->texture_new(ATLAS, height, GPU_RGBA8, &level, 1, GPU_LINEAR);
    free(atlas);

    verts = xmalloc((size_t)(total > 0 ? total : 1) * sizeof(*verts));
    for (i = 0; i < b->num_faces; i++) {
        const face_t *f = &b->faces[i];
        const texinfo_t *ti = f->info;
        int corner;
        g->faces[i].first = n;
        for (corner = 0; corner < (f->num_verts - 2) * 3; corner++) {
            int which = corner % 3 == 0 ? 0 : corner / 3 + corner % 3;
            const float *p = b->verts + b->face_verts[f->first_vert + which] * 3;
            gpu_wvert_t *v = &verts[n++];
            float s = dot3(p, ti->s) + ti->s[3], t = dot3(p, ti->t) + ti->t[3];
            copy3(v->pos, p);
            v->tex[0] = s / (float)ti->texture->width;
            v->tex[1] = t / (float)ti->texture->height;
            if (ti->special || f->light_offset < 0) {
                v->light[0] = 1.0f / ATLAS;
                v->light[1] = 1.0f / (float)height;
            } else {
                v->light[0] = ((float)at_x[i] + (s - (float)f->texmins[0]) / 16 + 0.5f) / ATLAS;
                v->light[1] = ((float)at_y[i] + (t - (float)f->texmins[1]) / 16 + 0.5f) / (float)height;
            }
            for (k = 0; k < 4; k++) v->styles[k] = k < f->num_styles && f->styles[k] < CL_STYLES ? f->styles[k] : 64;
        }
        g->faces[i].count = n - g->faces[i].first;
    }
    g->verts = gpu->buffer_new(verts, (size_t)(n > 0 ? n : 1) * sizeof(*verts));
    free(verts);
    free(at_x);
    free(at_y);

    for (i = 0; i < b->num_textures; i++) {
        const texture_t *t = b->textures[i];
        if (!t) continue;
        g->textures[i] = index_texture(t->width, t->height, t->pixels, t->sky || t->liquid ? 1 : 4, GPU_REPEAT);
    }
    g->next = gbsps;
    gbsps = g;
    return g;
}

/* ---- drawing the map and brush entities ----------------------------------- */

/* faces waiting to be drawn, chained by texture */
static int *chain_head, *chain_next, *chain_used;
static int cap_textures, cap_faces, num_used;
static uint32_t *indices;
static int cap_indices;

static void chain_begin(const bsp_t *b)
{
    int i;
    if (b->num_textures > cap_textures) {
        cap_textures = b->num_textures;
        chain_head = xrealloc(chain_head, (size_t)cap_textures * sizeof(int));
        chain_used = xrealloc(chain_used, (size_t)cap_textures * sizeof(int));
    }
    if (b->num_faces > cap_faces) {
        cap_faces = b->num_faces;
        chain_next = xrealloc(chain_next, (size_t)cap_faces * sizeof(int));
    }
    for (i = 0; i < b->num_textures; i++) chain_head[i] = -1;
    num_used = 0;
}

static void chain_add(int face, void *ctx)
{
    const bsp_t *b = ctx;
    int id = b->faces[face].info->texture->id;
    if (id < 0 || id >= b->num_textures) return;
    if (chain_head[id] < 0) chain_used[num_used++] = id;
    chain_next[face] = chain_head[id];
    chain_head[id] = face;
}

static void clip_matrix(float m[16], const float (*axis)[3], const float *origin)
{
    static const float identity[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    const float n = 4, f = 16384;
    int c;
    if (!axis) axis = identity;
    for (c = 0; c < 4; c++) {
        float d[3], x, y, z;
        if (c < 3) copy3(d, axis[c]);
        else if (origin) sub3(d, origin, rv.origin);
        else set3(d, -rv.origin[0], -rv.origin[1], -rv.origin[2]);
        x = dot3(d, rv.right);
        y = dot3(d, rv.up);
        z = dot3(d, rv.forward);
        m[c * 4 + 0] = x / rv.tan_x;
        m[c * 4 + 1] = y / rv.tan_y;
        m[c * 4 + 2] = z * (f + n) / (f - n) - (c == 3 ? 2 * f * n / (f - n) : 0);
        m[c * 4 + 3] = z;
    }
}

static int gather_lights(float *out, const float (*axis)[3], const float *origin)
{
    int i, n = 0;
    for (i = 0; i < MAX_DLIGHTS; i++) {
        const dlight_t *l = &cl.lights[i];
        if (l->die < cl.time || l->radius <= 0) continue;
        if (axis) {
            float d[3];
            sub3(d, l->origin, origin);
            r_to_local(axis, d, out + n * 4);
        } else {
            copy3(out + n * 4, l->origin);
        }
        out[n * 4 + 3] = l->radius - l->minlight;
        n++;
    }
    return n;
}

static void draw_chains(gbsp_t *g, const float *eye, int frame, int num_lights)
{
    const bsp_t *b = g->bsp;
    int i, k, special;
    for (i = 0; i < 64; i++) uniforms.styles[i] = cl.style_values[i] / 256;
    uniforms.styles[64] = 0;
    uniforms.nlights = num_lights;
    uniforms.fullbright = b->light_size ? 0.0f : 1.0f;
    copy3(uniforms.eye, eye);
    uniforms.time = (float)fmod(rtime, 4096);

    for (special = 0; special < 2; special++) {
        for (i = 0; i < num_used; i++) {
            int id = chain_used[i], face, count = 0;
            const texture_t *base = b->textures[id], *tex;
            if (!base) continue;
            tex = texture_frame((texture_t *)base, frame, (float)rtime);
            if ((tex->sky || tex->liquid) != special) continue;
            for (face = chain_head[id]; face >= 0; face = chain_next[face]) {
                const frange_t *r = &g->faces[face];
                if (count + r->count > cap_indices) {
                    cap_indices = (count + r->count) * 2;
                    indices = xrealloc(indices, (size_t)cap_indices * sizeof(*indices));
                }
                for (k = 0; k < r->count; k++) indices[count++] = (uint32_t)(r->first + k);
            }
            if (!count) continue;
            uniforms.key = tex->name[0] == '{' ? 1.0f : 0.0f;
            uniforms.sky = tex->sky;
            uniforms.size[0] = (float)tex->width;
            uniforms.size[1] = (float)tex->height;
            gpu->draw_world(&uniforms, special ? GPU_SPECIAL : GPU_WORLD, g->textures[tex->id], g->lightmap,
                            g->verts, indices, count);
        }
    }
}

static void draw_world(void)
{
    gbsp_t *g = upload_bsp(cl.world);
    int n = gather_lights(&uniforms.lights[0][0], NULL, NULL);
    chain_begin(cl.world);
    r_walk_world(&rv, chain_add, cl.world);
    clip_matrix(uniforms.clip, NULL, NULL);
    draw_chains(g, rv.origin, 0, n);
}

static void draw_brush_entity(const entity_t *e)
{
    const model_t *m = e->model;
    bsp_t *b = m->bsp;
    gbsp_t *g;
    float axis[3][3], d[3], eye[3];
    int i, n;
    if (!r_sphere_visible(&rv, e->origin, m->radius)) return;
    g = upload_bsp(b);
    r_entity_axes(e->angles, false, axis);
    sub3(d, rv.origin, e->origin);
    r_to_local((const float (*)[3])axis, d, eye);
    chain_begin(b);
    for (i = m->first_face; i < m->first_face + m->num_faces; i++) {
        const face_t *f = &b->faces[i];
        if ((dot3(eye, f->plane->normal) - f->plane->dist < 0) == f->back) chain_add(i, b);
    }
    n = gather_lights(&uniforms.lights[0][0], (const float (*)[3])axis, e->origin);
    clip_matrix(uniforms.clip, (const float (*)[3])axis, e->origin);
    draw_chains(g, eye, e->frame, n);
}

/* ---- vertex-animated models ----------------------------------------------- */

static galias_t *upload_alias(alias_t *a)
{
    galias_t *g = a->gpu;
    gpu_avert_t *verts;
    float *texels;
    int p, t, k, i, n = a->num_tris * 3;
    if (g) return g;
    g = xcalloc(1, sizeof(*g));
    g->num_verts = n;
    /* triangles are unrolled: seam vertices need different texture positions anyway */
    verts = xmalloc((size_t)n * (size_t)a->num_poses * sizeof(*verts));
    texels = xmalloc((size_t)n * 2 * sizeof(float));
    for (p = 0; p < a->num_poses; p++) {
        gpu_avert_t *out = verts + (size_t)p * (size_t)n;
        for (t = 0; t < a->num_tris; t++)
            for (k = 0; k < 3; k++, out++) {
                int v = a->tris[t].v[k];
                for (i = 0; i < 3; i++) out->pos[i] = (float)a->poses[p][v * 4 + i];
                copy3(out->normal, a->normals[p] + v * 3);
            }
    }
    for (t = 0; t < a->num_tris; t++)
        for (k = 0; k < 3; k++) {
            float s, v;
            r_skin_coord(a, &a->tris[t], k, &s, &v);
            texels[(t * 3 + k) * 2] = s / (float)a->skin_w;
            texels[(t * 3 + k) * 2 + 1] = v / (float)a->skin_h;
        }
    g->poses = gpu->buffer_new(verts, (size_t)n * (size_t)a->num_poses * sizeof(*verts));
    g->texels = gpu->buffer_new(texels, (size_t)n * 2 * sizeof(float));
    free(verts);
    free(texels);
    g->skins = xcalloc((size_t)a->num_skin_pixels, sizeof(gpu_tex_t));
    for (i = 0; i < a->num_skin_pixels; i++) {
        const uint8_t *level = a->skin_pixels[i];
        g->skins[i] = index_texture(a->skin_w, a->skin_h, &level, 1, GPU_CLAMP);
    }
    if (num_alias_owners >= cap_alias_owners) {
        cap_alias_owners = cap_alias_owners ? cap_alias_owners * 2 : 64;
        alias_owners = xrealloc(alias_owners, (size_t)cap_alias_owners * sizeof(*alias_owners));
    }
    alias_owners[num_alias_owners++] = a;
    a->gpu = g;
    return g;
}

static void draw_alias(entity_t *e, bool gun)
{
    alias_t *a = e->model->alias;
    galias_t *g;
    float axis[3][3], ambient, direct, dir[3];
    size_t pose;
    int from, to;
    if (!gun && !r_sphere_visible(&rv, e->origin, e->model->radius)) return;
    g = upload_alias(a);
    r_entity_axes(e->angles, true, axis);
    r_alias_light(e, (const float (*)[3])axis, &rv, gun, &ambient, &direct, dir);
    clip_matrix(uniforms.clip, (const float (*)[3])axis, e->origin);
    copy3(uniforms.scale, a->scale);
    copy3(uniforms.offset, a->offset);
    copy3(uniforms.dir, dir);
    uniforms.ambient = ambient;
    uniforms.direct = direct;
    uniforms.blend = r_alias_blend(e, rtime, &from, &to);
    uniforms.snap = gun ? R_SNAP_DISTANCE : 1e9f;
    pose = (size_t)g->num_verts * sizeof(gpu_avert_t);
    gpu->draw_alias(&uniforms, g->skins[r_alias_skin(e, rtime)], g->poses, (size_t)to * pose, (size_t)from * pose,
                    g->texels, g->num_verts);
}

/* ---- sprites and particles ------------------------------------------------ */

static gpu_vert_t *batch;
static int batch_len, batch_cap;

static void batch_quad(float corners[4][3], float u0, float v0, float u1, float v1)
{
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    int i;
    if (batch_len + 6 > batch_cap) {
        batch_cap = batch_cap ? batch_cap * 2 : 1024;
        batch = xrealloc(batch, (size_t)batch_cap * sizeof(*batch));
    }
    for (i = 0; i < 6; i++) {
        int c = order[i];
        gpu_vert_t *v = &batch[batch_len++];
        copy3(v->pos, corners[c]);
        v->tex[0] = c == 1 || c == 2 ? u1 : u0;
        v->tex[1] = c >= 2 ? v1 : v0;
    }
}

static void batch_draw(int program, gpu_tex_t tex)
{
    if (batch_len) gpu->draw(&uniforms, program, tex, batch, batch_len);
    batch_len = 0;
}

static void draw_sprite(const entity_t *e)
{
    sprimage_t *img = (sprimage_t *)r_sprite_image(e, rtime);
    float c[4][3];
    if (!img->gpu) {
        const uint8_t *level = img->pixels;
        img->gpu = index_texture(img->width, img->height, &level, 1, GPU_CLAMP);
        if (num_sprite_owners >= cap_sprite_owners) {
            cap_sprite_owners = cap_sprite_owners ? cap_sprite_owners * 2 : 64;
            sprite_owners = xrealloc(sprite_owners, (size_t)cap_sprite_owners * sizeof(*sprite_owners));
        }
        sprite_owners[num_sprite_owners++] = img;
    }
    r_sprite_corners(e, &rv, img, c);
    uniforms.color = -1;
    batch_quad(c, 0, 0, 1, 1);
    batch_draw(GPU_SPRITE, img->gpu);
}

/* one batch per palette colour, sized like the software renderer's squares */
static void draw_particles(int view_w)
{
    static int head[256], *next, cap;
    int i, k, color;
    float pixel = 2 * rv.tan_x / (float)view_w, unit = (float)view_w / 320;
    if (cl.num_particles > cap) {
        cap = MAX_PARTICLES;
        next = xrealloc(next, (size_t)cap * sizeof(int));
    }
    for (i = 0; i < 256; i++) head[i] = -1;
    for (i = 0; i < cl.num_particles; i++) {
        next[i] = head[cl.particles[i].color];
        head[cl.particles[i].color] = i;
    }
    for (color = 0; color < 256; color++) {
        if (head[color] < 0) continue;
        for (i = head[color]; i >= 0; i = next[i]) {
            const particle_t *p = &cl.particles[i];
            float d[3], z, half, c[4][3];
            sub3(d, p->origin, rv.origin);
            z = dot3(d, rv.forward);
            if (z < 8) continue;
            half = clampf(256 / z, 1, 4) * unit * pixel * z * 0.5f;
            for (k = 0; k < 3; k++) {
                c[0][k] = p->origin[k] + (-rv.right[k] + rv.up[k]) * half;
                c[1][k] = p->origin[k] + (rv.right[k] + rv.up[k]) * half;
                c[2][k] = p->origin[k] + (rv.right[k] - rv.up[k]) * half;
                c[3][k] = p->origin[k] + (-rv.right[k] - rv.up[k]) * half;
            }
            batch_quad(c, 0, 0, 0, 0);
        }
        uniforms.color = (float)color / 255;
        batch_draw(GPU_SPRITE, NULL);
    }
}

/* ---- 2D ------------------------------------------------------------------- */

/* quads that can share one draw call wait here */
static gpu_tex_t draw_texture;
static int draw_mode, draw_color, draw_key;

static void screen_matrix(void)
{
    float *m = uniforms.clip;
    memset(m, 0, sizeof(uniforms.clip));
    m[0] = 2.0f / (float)win_w;
    m[5] = -2.0f / (float)win_h;
    m[10] = 1;
    m[12] = -1;
    m[13] = 1;
    m[15] = 1;
}

static void flush_2d(void)
{
    if (!batch_len) return;
    gpu->overlay();
    screen_matrix();
    uniforms.mode = draw_mode;
    uniforms.color = (float)draw_color / 255;
    uniforms.key = (float)draw_key;
    batch_draw(GPU_DRAW, draw_mode == GPU_DRAW_PICTURE ? draw_texture : NULL);
}

static void rect_quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1)
{
    float c[4][3];
    set3(c[0], x, y, 0);
    set3(c[1], x + w, y, 0);
    set3(c[2], x + w, y + h, 0);
    set3(c[3], x, y + h, 0);
    batch_quad(c, u0, v0, u1, v1);
}

static void want_2d(int mode, gpu_tex_t tex, int color, int key)
{
    if (mode != draw_mode || tex != draw_texture || color != draw_color || key != draw_key) flush_2d();
    draw_mode = mode;
    draw_texture = tex;
    draw_color = color;
    draw_key = key;
}

static void hw_blit(pic_t *p, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh, int key)
{
    if (dw <= 0 || dh <= 0) return;
    if (!p->gpu) {
        const uint8_t *level = p->pixels;
        flush_2d();
        p->gpu = index_texture(p->width, p->height, &level, 1, GPU_CLAMP);
    }
    want_2d(GPU_DRAW_PICTURE, p->gpu, 0, key);
    rect_quad((float)dx, (float)dy, (float)dw, (float)dh, (float)sx / (float)p->width, (float)sy / (float)p->height,
              (float)(sx + sw) / (float)p->width, (float)(sy + sh) / (float)p->height);
}

static void hw_fill(int x, int y, int w, int h, int color)
{
    want_2d(GPU_DRAW_COLOR, NULL, color, 0);
    rect_quad((float)x, (float)y, (float)w, (float)h, 0, 0, 0, 0);
}

static void hw_dim(int x, int y, int w, int h)
{
    want_2d(GPU_DRAW_DIM, NULL, 0, 0);
    rect_quad((float)x, (float)y, (float)w, (float)h, 0, 0, 0, 0);
}

/* ---- the frame ------------------------------------------------------------ */

static void hw_begin_frame(int width, int height, const uint32_t *shades)
{
    static uint8_t rgba[R_SHADE_ROWS * 256 * 4];
    int i;
    win_w = width;
    win_h = height;
    frame_shades = shades;
    batch_len = 0;
    for (i = 0; i < R_SHADE_ROWS * 256; i++) {
        uint32_t c = frame_shades[i];
        rgba[i * 4] = (uint8_t)(c >> 16);
        rgba[i * 4 + 1] = (uint8_t)(c >> 8);
        rgba[i * 4 + 2] = (uint8_t)c;
        rgba[i * 4 + 3] = 255;
    }
    gpu->begin_frame(width, height, rgba);
}

static void hw_render_view(const refdef_t *rd)
{
    static entity_t *list[MAX_VISIBLE + MAX_STATICS];
    int i, n;
    if (!cl.world || rd->width < 8 || rd->height < 8) return;
    flush_2d();
    rtime = rd->time;
    r_setup_view(&rv, rd);
    gpu->view_begin(rd->x, rd->y, rd->width, rd->height);
    gpu->view_state(true, 1);

    draw_world();
    n = r_entity_list(list, COUNTOF(list));
    for (i = 0; i < n; i++)
        if (list[i]->model->type == MOD_BRUSH) draw_brush_entity(list[i]);
    for (i = 0; i < n; i++)
        if (list[i]->model->type == MOD_ALIAS) draw_alias(list[i], false);
    gpu->view_state(false, 1);
    clip_matrix(uniforms.clip, NULL, NULL);
    for (i = 0; i < n; i++)
        if (list[i]->model->type == MOD_SPRITE) draw_sprite(list[i]);
    draw_particles(rd->width);
    if (rd->draw_gun && cl.gun.model && cl.gun.model->type == MOD_ALIAS) {
        gpu->view_state(true, 0.3f);    /* so that walls never cut into it */
        draw_alias(&cl.gun, true);
        gpu->view_state(true, 1);
    }
    if (rd->underwater) {
        uniforms.time = (float)fmod(rtime, 4096);
        uniforms.grid[0] = 320;
        uniforms.grid[1] = 320.0f * (float)rd->height / (float)rd->width;
        gpu->warp(&uniforms);
    }
}

/* ---- life cycle ----------------------------------------------------------- */

static void free_models(void)
{
    int i, k;
    for (i = 0; i < num_alias_owners; i++) {
        alias_t *a = alias_owners[i];
        galias_t *g = a->gpu;
        gpu->buffer_free(g->poses);
        gpu->buffer_free(g->texels);
        for (k = 0; k < a->num_skin_pixels; k++) gpu->texture_free(g->skins[k]);
        free(g->skins);
        free(g);
        a->gpu = NULL;
    }
    num_alias_owners = 0;
    for (i = 0; i < num_sprite_owners; i++) {
        gpu->texture_free(sprite_owners[i]->gpu);
        sprite_owners[i]->gpu = NULL;
    }
    num_sprite_owners = 0;
}

/* Model objects stay cached between maps; only the maps themselves go. */
static void hw_new_map(void) { if (gpu) free_bsps(); }

static void hw_shutdown(void)
{
    if (!gpu) return;
    free_bsps();
    free_models();
    gpu->shutdown();
    gpu = NULL;
}

static bool start(const gpu_t *backend)
{
    if (!backend->init()) {
        backend->shutdown();
        return false;
    }
    gpu = backend;
    return true;
}

static void hw_end_frame(void)
{
    flush_2d();
    gpu->end_frame();
}

static void hw_present(void) { gpu->present(); }
static bool hw_read_pixels(uint32_t *out, int width, int height) { return gpu->read_pixels(out, width, height); }

static void hw_free_pic(pic_t *p)
{
    if (p->gpu && gpu) gpu->texture_free(p->gpu);
    p->gpu = NULL;
}

#define HARDWARE(name, video, init) \
    { name, video, init, hw_shutdown, hw_new_map, hw_begin_frame, hw_render_view, \
      hw_blit, hw_fill, hw_dim, hw_end_frame, hw_present, hw_read_pixels, hw_free_pic }

static bool gl_init(void) { return start(&gpu_gl); }
const renderer_t gl_renderer = HARDWARE("OpenGL", VIDEO_GL, gl_init);

#ifdef __APPLE__
static bool metal_init(void) { return start(&gpu_metal); }
const renderer_t metal_renderer = HARDWARE("Metal", VIDEO_METAL, metal_init);
#endif
