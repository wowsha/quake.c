/* The software renderer.
 *
 * The front end runs on one thread: it walks the map nearest first, keeps a
 * list of the still-empty runs of every scanline so that no map pixel is ever
 * drawn twice, builds lit surfaces into a cache and records what to draw. The
 * rasteriser then works through that record in horizontal bands, one per
 * worker, so it scales with the number of cores. Everything is 8-bit; the
 * palette (with its damage and water tints) is applied once at the end. */
#include "platform.h"
#include "render.h"

#define MAX_POLY 96
#define NEAR_PLANE 1.0f
#define SUBDIV 16

enum { S_NORMAL, S_SKY, S_LIQUID, S_SPRITE, S_FENCE };

/* v(x, y) = v[0]*x + v[1]*y + v[2], at pixel centres */
typedef struct {
    float zi[3], sz[3], tz[3];
    const uint8_t *tex;         /* palette indices: sky, liquid, sprite */
    const uint16_t *lit;        /* a cached surface: shade row and index */
    int w, h, type;
} surf_t;

typedef struct { int16_t x, y, n; int surf; } span_t;
typedef struct { int16_t x0, x1; } seg_t;

enum { IT_POLY, IT_TRI, IT_PARTICLE };
typedef struct {
    int type, first, count;     /* IT_POLY, IT_TRI: screen vertices */
    int surf;                   /* IT_POLY */
    float zi[3], s[3], t[3], l[3];  /* IT_TRI; s and t are divided by distance */
    float bias;                     /* IT_TRI: depth added to zi */
    const uint8_t *tex;
    int tw, th;
    int x, y, size, color;      /* IT_PARTICLE */
    float depth;
} item_t;

#define GROW(array, count, cap) \
    do { \
        if ((count) >= (cap)) { \
            (cap) = (cap) ? (cap) * 2 : 256; \
            (array) = xrealloc((array), (size_t)(cap) * sizeof(*(array))); \
        } \
    } while (0)

/* screen */
static uint16_t *fb;
static float *zbuf;
static uint32_t *rgba;
static int fb_w, fb_h;
static uint16_t *viewbuf;

/* the 3D target and projection */
static uint16_t *dst;
static int dst_stride, rw, rh;
static float cx, cy, xscale, yscale;
static rview_t rv;
static double rtime;

/* frame record */
static surf_t *surfs;
static int num_surfs, cap_surfs;
static span_t *spans;
static int num_spans, cap_spans;
static item_t *items;
static int num_items, cap_items;
static float (*sverts)[2];
static int num_sverts, cap_sverts;

static seg_t *free_segs;        /* (rw / 2 + 2) per row */
static int *free_count, seg_stride, free_pixels;

/* ---- surface cache -------------------------------------------------------- */

typedef struct {
    uint16_t *data;
    int w, h;
    float styles[4];
    const texture_t *tex;
    bool dynamic;
} cache_t;

typedef struct cacheset_s {
    const bsp_t *bsp;
    cache_t *faces;             /* four mip levels per face */
    int num_faces;
    struct cacheset_s *next;
} cacheset_t;

static cacheset_t *cachesets;

typedef struct { float origin[3], radius, minlight; } llight_t;

static void flush_cache(void)
{
    cacheset_t *c = cachesets, *next;
    int i;
    for (; c; c = next) {
        next = c->next;
        for (i = 0; i < c->num_faces * 4; i++) free(c->faces[i].data);
        free(c->faces);
        free(c);
    }
    cachesets = NULL;
}

static cacheset_t *cacheset(const bsp_t *b)
{
    cacheset_t *c;
    for (c = cachesets; c; c = c->next)
        if (c->bsp == b) return c;
    c = xcalloc(1, sizeof(*c));
    c->bsp = b;
    c->num_faces = b->num_faces;
    c->faces = xcalloc((size_t)b->num_faces * 4, sizeof(cache_t));
    c->next = cachesets;
    cachesets = c;
    return c;
}

/* Which of the moving lights (already in model space) reach a face. */
static uint32_t lights_on_face(const face_t *f, const llight_t *l, int n)
{
    uint32_t mask = 0;
    int i;
    for (i = 0; i < n; i++) {
        float d = dot3(l[i].origin, f->plane->normal) - f->plane->dist;
        if (l[i].radius - fabsf(d) > l[i].minlight) mask |= 1u << i;
    }
    return mask;
}

static void add_dynamic(int *block, const face_t *f, const llight_t *l, int n, uint32_t mask)
{
    const texinfo_t *ti = f->info;
    int i, x, y;
    for (i = 0; i < n; i++) {
        float d, radius, reach, hit[3], s, t;
        if (!(mask & 1u << i)) continue;
        d = dot3(l[i].origin, f->plane->normal) - f->plane->dist;
        radius = l[i].radius - fabsf(d);
        reach = radius - l[i].minlight;
        ma3(hit, l[i].origin, -d, f->plane->normal);
        s = dot3(hit, ti->s) + ti->s[3] - (float)f->texmins[0];
        t = dot3(hit, ti->t) + ti->t[3] - (float)f->texmins[1];
        for (y = 0; y < f->light_h; y++) {
            float td = fabsf(t - (float)(y * 16));
            for (x = 0; x < f->light_w; x++) {
                float sd = fabsf(s - (float)(x * 16));
                float dist = sd > td ? sd + td * 0.5f : td + sd * 0.5f;
                if (dist < reach) block[y * f->light_w + x] += (int)((radius - dist) * 256);
            }
        }
    }
}

static void build_surface(cache_t *c, const bsp_t *b, const face_t *f, const texture_t *tex, int mip,
                          const llight_t *l, int num_lights, uint32_t mask)
{
    static int *block;
    static int block_cap;
    int lw = f->light_w, lh = f->light_h, count = lw * lh, i, k, x, y;
    int size = 16 >> mip, shift = 4 - mip;
    int tw = tex->width >> mip, th = tex->height >> mip;
    const uint8_t *src = tex->pixels[mip];
    int u0, v0;

    if (count > block_cap) {
        block_cap = count;
        block = xrealloc(block, (size_t)count * sizeof(int));
    }
    /* light in 8.8 fixed point */
    if (!b->light_size) {
        for (i = 0; i < count; i++) block[i] = 255 << 8;
    } else {
        memset(block, 0, (size_t)count * sizeof(int));
        if (f->light_offset >= 0) {
            const uint8_t *lm = b->lighting + f->light_offset;
            for (k = 0; k < f->num_styles; k++, lm += count) {
                int scale = (int)cl.style_values[f->styles[k]];
                for (i = 0; i < count; i++) block[i] += lm[i] * scale;
            }
        }
        if (mask) add_dynamic(block, f, l, num_lights, mask);
    }
    /* now the distance below full brightness, which picks the shading row */
    for (i = 0; i < count; i++) block[i] = clampi((255 << 8) - block[i], 0, (63 << 10) + 1023);

    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    u0 = ((f->texmins[0] >> mip) % tw + tw) % tw;
    v0 = ((f->texmins[1] >> mip) % th + th) % th;
    for (y = 0; y < c->h; y++) {
        const uint8_t *row = src + ((v0 + y) % th) * tw;
        uint16_t *out = c->data + y * c->w;
        int by = y >> shift, fy = y & (size - 1), u = u0;
        const int *top = block + by * lw, *bottom = by + 1 < lh ? top + lw : top;
        for (x = 0; x < c->w; x += size) {
            int bx = x >> shift, bx1 = bx + 1 < lw ? bx + 1 : bx;
            int left = top[bx] + (((bottom[bx] - top[bx]) * fy) >> shift);
            int right = top[bx1] + (((bottom[bx1] - top[bx1]) * fy) >> shift);
            int light = left, step = (right - left) >> shift, n = c->w - x < size ? c->w - x : size;
            for (i = 0; i < n; i++) {
                out[x + i] = (uint16_t)(((light >> 2) & 0x3f00) | row[u]);
                light += step;
                if (++u == tw) u = 0;
            }
        }
    }
}

static const cache_t *surface(const bsp_t *b, cacheset_t *set, int index, const texture_t *tex, int mip,
                              const llight_t *l, int num_lights)
{
    const face_t *f = &b->faces[index];
    cache_t *c = &set->faces[index * 4 + mip];
    uint32_t mask = num_lights ? lights_on_face(f, l, num_lights) : 0;
    int w = ((f->light_w - 1) * 16) >> mip, h = ((f->light_h - 1) * 16) >> mip, k;
    bool stale = !c->data || c->tex != tex || mask || c->dynamic;
    for (k = 0; k < f->num_styles && !stale; k++)
        if (c->styles[k] != cl.style_values[f->styles[k]]) stale = true;
    if (!stale) return c;
    if (!c->data) {
        c->w = w > 0 ? w : 1;
        c->h = h > 0 ? h : 1;
        c->data = xmalloc((size_t)c->w * (size_t)c->h * sizeof(*c->data));
    }
    c->tex = tex;
    c->dynamic = mask != 0;
    for (k = 0; k < f->num_styles; k++) c->styles[k] = cl.style_values[f->styles[k]];
    build_surface(c, b, f, tex, mip, l, num_lights, mask);
    return c;
}

/* ---- projection ----------------------------------------------------------- */

typedef struct { float v[6]; } cvert_t;     /* camera x, y, z, then s, t, light */

static void to_camera(const float *world, float *out)
{
    float d[3];
    sub3(d, world, rv.origin);
    out[0] = dot3(d, rv.right);
    out[1] = dot3(d, rv.up);
    out[2] = dot3(d, rv.forward);
}

/* keeps the part where a*x + b*y + c*z >= d */
static int clip_plane(const cvert_t *in, int n, cvert_t *out, int attrs, float a, float b, float c, float d)
{
    int i, k, m = 0;
    for (i = 0; i < n; i++) {
        const cvert_t *p = &in[i], *q = &in[(i + 1) % n];
        float dp = a * p->v[0] + b * p->v[1] + c * p->v[2] - d;
        float dq = a * q->v[0] + b * q->v[1] + c * q->v[2] - d;
        if (dp >= 0) out[m++] = *p;
        if ((dp < 0) != (dq < 0)) {
            float f = dp / (dp - dq);
            for (k = 0; k < attrs; k++) out[m].v[k] = p->v[k] + f * (q->v[k] - p->v[k]);
            m++;
        }
    }
    return m;
}

/* Clips to the view and returns the vertex count, result left in `poly`. */
static int clip_view(cvert_t *poly, int n, int attrs, float near_z)
{
    cvert_t tmp[MAX_POLY + 8];
    float tx = rv.tan_x * 1.01f, ty = rv.tan_y * 1.01f;
    n = clip_plane(poly, n, tmp, attrs, 0, 0, 1, near_z);
    if (n < 3) return 0;
    n = clip_plane(tmp, n, poly, attrs, -1, 0, tx, 0);
    if (n < 3) return 0;
    n = clip_plane(poly, n, tmp, attrs, 1, 0, tx, 0);
    if (n < 3) return 0;
    n = clip_plane(tmp, n, poly, attrs, 0, -1, ty, 0);
    if (n < 3) return 0;
    n = clip_plane(poly, n, tmp, attrs, 0, 1, ty, 0);
    if (n < 3) return 0;
    memcpy(poly, tmp, (size_t)n * sizeof(*poly));
    return n;
}

static void project(const float *cam, float *out)
{
    float zi = 1 / cam[2];
    out[0] = cx + cam[0] * zi * xscale;
    out[1] = cy - cam[1] * zi * yscale;
}

/* The camera as seen from inside a model's own coordinate space. */
typedef struct { float eye[3], forward[3], right[3], up[3]; } lcam_t;

/* Screen-space gradients of 1/z, s/z and t/z over the plane n.p = dist. */
static bool gradients(surf_t *s, const lcam_t *c, const float *n, float dist,
                      const float *sv, float sofs, const float *tv, float tofs)
{
    float a[3], b[3], o[3], k = dist - dot3(n, c->eye), base_s, base_t;
    int i;
    if (fabsf(k) < 1e-3f) return false;
    for (i = 0; i < 3; i++) {
        a[i] = c->right[i] / xscale;
        b[i] = -c->up[i] / yscale;
        o[i] = c->forward[i] - c->right[i] * cx / xscale + c->up[i] * cy / yscale;
    }
    s->zi[0] = dot3(n, a) / k;
    s->zi[1] = dot3(n, b) / k;
    s->zi[2] = dot3(n, o) / k;
    base_s = dot3(sv, c->eye) + sofs;
    base_t = dot3(tv, c->eye) + tofs;
    for (i = 0; i < 3; i++) {
        const float *r = i == 0 ? a : i == 1 ? b : o;
        s->sz[i] = base_s * s->zi[i] + dot3(sv, r);
        s->tz[i] = base_t * s->zi[i] + dot3(tv, r);
    }
    return true;
}

static float eval(const float *g, float x, float y) { return g[0] * x + g[1] * y + g[2]; }

/* The pixels of row y inside a convex polygon. */
static bool row_extent(const float (*v)[2], int n, int y, int *x0, int *x1)
{
    float yc = (float)y + 0.5f, left = 1e9f, right = -1e9f;
    int i;
    for (i = 0; i < n; i++) {
        const float *p = v[i], *q = v[(i + 1) % n];
        float x;
        if (p[1] > q[1]) {      /* always the same way round, so shared edges agree */
            const float *swap = p;
            p = q;
            q = swap;
        }
        if (yc < p[1] || yc >= q[1]) continue;
        x = p[0] + (yc - p[1]) * (q[0] - p[0]) / (q[1] - p[1]);
        if (x < left) left = x;
        if (x > right) right = x;
    }
    if (right <= left) return false;
    *x0 = (int)ceilf(clampf(left, -1, (float)rw + 1) - 0.5f);
    *x1 = (int)ceilf(clampf(right, -1, (float)rw + 1) - 0.5f);
    if (*x0 < 0) *x0 = 0;
    if (*x1 > rw) *x1 = rw;
    return *x1 > *x0;
}

static void row_range(const float (*v)[2], int n, int lo, int hi, int *y0, int *y1)
{
    float top = v[0][1], bottom = v[0][1];
    int i;
    for (i = 1; i < n; i++) {
        if (v[i][1] < top) top = v[i][1];
        if (v[i][1] > bottom) bottom = v[i][1];
    }
    *y0 = (int)ceilf(clampf(top, -1, (float)rh + 1) - 0.5f);
    *y1 = (int)ceilf(clampf(bottom, -1, (float)rh + 1) - 0.5f);
    if (*y0 < lo) *y0 = lo;
    if (*y1 > hi) *y1 = hi;
}

/* ---- span drawing --------------------------------------------------------- */

static int warp_table[128];

static void draw_sky(const surf_t *s, int x, int y, int n)
{
    uint16_t *out = dst + y * dst_stride + x;
    float *z = zbuf + y * rw + x;
    float px = (float)x + 0.5f, py = (float)y + 0.5f;
    float ax = rv.right[0] / xscale, ay = rv.right[1] / xscale, az = rv.right[2] / xscale;
    float v = (py - cy) / yscale;
    float ox = rv.forward[0] - rv.up[0] * v, oy = rv.forward[1] - rv.up[1] * v, oz = rv.forward[2] - rv.up[2] * v;
    int scroll1 = (int)(fmod(rtime * 16, 128) * 65536), scroll2 = (int)(fmod(rtime * 8, 128) * 65536);
    float e, rx, ry, rz, k;
    int u, t, i;
    e = px - cx;
    rx = ox + ax * e;
    ry = oy + ay * e;
    rz = (oz + az * e) * 3;
    k = 378 * 65536 / sqrtf(rx * rx + ry * ry + rz * rz);
    u = (int)(rx * k);
    t = (int)(ry * k);
    for (i = 0; i < n;) {
        int run = n - i < 8 ? n - i : 8, j, u1, t1, du, dt;
        e = px - cx + (float)(i + run);
        rx = ox + ax * e;
        ry = oy + ay * e;
        rz = (oz + az * e) * 3;
        k = 378 * 65536 / sqrtf(rx * rx + ry * ry + rz * rz);
        u1 = (int)(rx * k);
        t1 = (int)(ry * k);
        du = (u1 - u) / run;
        dt = (t1 - t) / run;
        for (j = 0; j < run; j++, i++) {
            int p = s->tex[((((t + scroll1) >> 16) & 127) << 8) + (((u + scroll1) >> 16) & 127)];
            if (!p) p = s->tex[((((t + scroll2) >> 16) & 127) << 8) + 128 + (((u + scroll2) >> 16) & 127)];
            out[i] = (uint16_t)(R_UNLIT | p);
            z[i] = 0;
            u += du;
            t += dt;
        }
        u = u1;
        t = t1;
    }
}

static void fill_depth(float *QRESTRICT z, float zi, float step, int n)
{
    int i;
    for (i = 0; i < n; i++) z[i] = zi + step * (float)i;
}

/* One run of a perspective textured surface, affine over short steps. */
static void draw_span(const surf_t *s, int x, int y, int n, bool ztest)
{
    uint16_t *out = dst + y * dst_stride + x;
    float *z = zbuf + y * rw + x;
    float px = (float)x + 0.5f, py = (float)y + 0.5f;
    float zi = eval(s->zi, px, py), sz = eval(s->sz, px, py), tz = eval(s->tz, px, py);
    float umax, tmax, w, fu, ft;
    int u, t, phase = 0;

    if (s->type == S_SKY) {
        if (ztest) {
            int i;
            for (i = 0; i < n; i++)     /* sky behind nothing only */
                if (zi + s->zi[0] * (float)i > z[i]) draw_sky(s, x + i, y, 1);
        } else {
            draw_sky(s, x, y, n);
        }
        return;
    }
    if (!ztest) fill_depth(z, zi, s->zi[0], n);
    umax = (float)s->w * 65536 - 1;
    tmax = (float)s->h * 65536 - 1;
    if (s->type == S_LIQUID) {
        umax = tmax = 1e9f;
        phase = (int)(fmod(rtime * 20, 128));
    }
    w = 65536 / (zi > 1e-6f ? zi : 1e-6f);
    fu = sz * w;
    ft = tz * w;
    if (s->type == S_LIQUID) {
        u = (int)clampf(fu, -umax, umax);
        t = (int)clampf(ft, -tmax, tmax);
    } else {
        u = (int)clampf(fu, 0, umax);
        t = (int)clampf(ft, 0, tmax);
    }
    while (n > 0) {
        int run, steps, u1, t1, du, dt, i;
        float zi1;
        if (n > SUBDIV) run = steps = SUBDIV;
        else {
            run = n;
            steps = n - 1;
        }
        zi1 = zi + s->zi[0] * (float)steps;
        sz += s->sz[0] * (float)steps;
        tz += s->tz[0] * (float)steps;
        w = 65536 / (zi1 > 1e-6f ? zi1 : 1e-6f);
        fu = sz * w;
        ft = tz * w;
        if (s->type == S_LIQUID) {
            u1 = (int)clampf(fu, -umax, umax);
            t1 = (int)clampf(ft, -tmax, tmax);
        } else {
            u1 = (int)clampf(fu, 0, umax);
            t1 = (int)clampf(ft, 0, tmax);
        }
        du = steps ? (u1 - u) / steps : 0;
        dt = steps ? (t1 - t) / steps : 0;

        if (s->type == S_LIQUID) {
            int uu = u, tt = t;
            for (i = 0; i < run; i++, uu += du, tt += dt) {
                int a = uu >> 16, b = tt >> 16;
                int ws = a + warp_table[(b + phase) & 127], wt = b + warp_table[(a + phase) & 127];
                if (ztest) {
                    float d = zi + s->zi[0] * (float)i;
                    if (d <= z[i]) continue;
                    z[i] = d;
                }
                ws %= s->w;
                wt %= s->h;
                if (ws < 0) ws += s->w;
                if (wt < 0) wt += s->h;
                out[i] = (uint16_t)(R_UNLIT | s->tex[wt * s->w + ws]);
            }
        } else if (ztest) {
            int uu = u, tt = t;
            float d = zi;
            bool keyed = s->type == S_SPRITE;
            for (i = 0; i < run; i++, uu += du, tt += dt, d += s->zi[0]) {
                uint16_t p;
                int at;
                if (d <= z[i]) continue;
                at = (tt >> 16) * s->w + (uu >> 16);
                if (keyed) {
                    if (s->tex[at] == 255) continue;
                    p = (uint16_t)(R_UNLIT | s->tex[at]);
                } else {
                    p = s->lit[at];
                    if (s->type == S_FENCE && (p & 255) == 255) continue;
                }
                out[i] = p;
                z[i] = d;
            }
        } else {
            const uint16_t *tex = s->lit;
            int width = s->w, uu = u, tt = t;
            for (i = 0; i < run; i++, uu += du, tt += dt) out[i] = tex[(tt >> 16) * width + (uu >> 16)];
        }
        out += run;
        z += run;
        n -= run;
        if (n > 0) {
            u = u1;
            t = t1;
            zi = zi1;
        }
    }
}

/* ---- front end: the map --------------------------------------------------- */

static cacheset_t *world_cache;
static llight_t world_lights[MAX_DLIGHTS];
static int num_world_lights;

/* Claims the empty parts of [a, b) on row y, adding a span for each. */
static void claim(int y, int a, int b, int surf)
{
    seg_t *segs = free_segs + y * seg_stride;
    int n = free_count[y], i = 0;
    while (i < n && segs[i].x1 <= a) i++;
    while (i < n && segs[i].x0 < b) {
        int x0 = segs[i].x0 > a ? segs[i].x0 : a, x1 = segs[i].x1 < b ? segs[i].x1 : b;
        span_t *sp;
        GROW(spans, num_spans, cap_spans);
        sp = &spans[num_spans++];
        sp->x = (int16_t)x0;
        sp->y = (int16_t)y;
        sp->n = (int16_t)(x1 - x0);
        sp->surf = surf;
        free_pixels -= x1 - x0;
        if (segs[i].x0 < a && segs[i].x1 > b) {
            memmove(segs + i + 2, segs + i + 1, (size_t)(n - i - 1) * sizeof(*segs));
            segs[i + 1].x0 = (int16_t)b;
            segs[i + 1].x1 = segs[i].x1;
            segs[i].x1 = (int16_t)a;
            n++;
            break;
        }
        if (segs[i].x0 < a) {
            segs[i++].x1 = (int16_t)a;
        } else if (segs[i].x1 > b) {
            segs[i].x0 = (int16_t)b;
            break;
        } else {
            memmove(segs + i, segs + i + 1, (size_t)(n - i - 1) * sizeof(*segs));
            n--;
        }
    }
    free_count[y] = n;
}

static int face_camera_verts(const bsp_t *b, const face_t *f, const float (*axis)[3], const float *origin, cvert_t *out)
{
    int i, n = f->num_verts < MAX_POLY ? f->num_verts : MAX_POLY;
    for (i = 0; i < n; i++) {
        const float *p = b->verts + b->face_verts[f->first_vert + i] * 3;
        if (axis) {
            float w[3];
            r_to_world(axis, origin, p, w);
            to_camera(w, out[i].v);
        } else {
            to_camera(p, out[i].v);
        }
    }
    return n;
}

/* Chooses texture, mip level and gradients for a face that has pixels to fill. */
static bool setup_surface(surf_t *s, const bsp_t *b, cacheset_t *set, int index, const lcam_t *cam,
                          float nearest, int frame, const llight_t *lights, int num_lights)
{
    const face_t *f = &b->faces[index];
    const texinfo_t *ti = f->info;
    const texture_t *tex = texture_frame(ti->texture, frame, (float)rtime);
    int i;
    if (tex->sky || tex->liquid) {
        s->type = tex->sky ? S_SKY : S_LIQUID;
        s->tex = tex->pixels[0];
        s->w = tex->width;
        s->h = tex->height;
        return gradients(s, cam, f->plane->normal, f->plane->dist, ti->s, ti->s[3], ti->t, ti->t[3]);
    } else {
        static const float limit[3] = { 1.0f, 0.4f, 0.2f };
        float scale = xscale / (nearest > 1 ? nearest : 1) * ti->mip_adjust, sv[3], tv[3], k;
        const cache_t *c;
        int mip = 0;
        while (mip < 3 && scale < limit[mip]) mip++;
        c = surface(b, set, index, tex, mip, lights, num_lights);
        s->type = tex->name[0] == '{' ? S_FENCE : S_NORMAL;
        s->lit = c->data;
        s->w = c->w;
        s->h = c->h;
        k = 1.0f / (float)(1 << mip);
        for (i = 0; i < 3; i++) {
            sv[i] = ti->s[i] * k;
            tv[i] = ti->t[i] * k;
        }
        return gradients(s, cam, f->plane->normal, f->plane->dist,
                         sv, (ti->s[3] - (float)f->texmins[0]) * k, tv, (ti->t[3] - (float)f->texmins[1]) * k);
    }
}

static void add_poly(const cvert_t *poly, int n, int surf);

static void world_face(int index, void *ctx)
{
    const bsp_t *b = cl.world;
    const face_t *f = &b->faces[index];
    cvert_t poly[MAX_POLY + 8];
    float v[MAX_POLY + 8][2], nearest = 1e9f;
    int n, i, y, y0, y1, first_span = num_spans, surf = num_surfs;
    const lcam_t *cam = ctx;
    bool fence = f->info->texture->name[0] == '{';
    if (free_pixels <= 0 && !fence) return;
    n = face_camera_verts(b, f, NULL, NULL, poly);
    n = clip_view(poly, n, 3, NEAR_PLANE);
    if (!n) return;
    for (i = 0; i < n; i++) {
        project(poly[i].v, v[i]);
        if (poly[i].v[2] < nearest) nearest = poly[i].v[2];
    }
    /* a surface with holes hides nothing: it is drawn afterwards, against the depth buffer */
    if (fence) {
        GROW(surfs, num_surfs, cap_surfs);
        if (setup_surface(&surfs[num_surfs], b, world_cache, index, cam, nearest, 0, world_lights, num_world_lights))
            add_poly(poly, n, num_surfs++);
        return;
    }
    row_range((const float (*)[2])v, n, 0, rh, &y0, &y1);
    for (y = y0; y < y1; y++) {
        int x0, x1;
        if (free_count[y] && row_extent((const float (*)[2])v, n, y, &x0, &x1)) claim(y, x0, x1, surf);
    }
    if (num_spans == first_span) return;    /* wholly hidden: no need to light it */
    GROW(surfs, num_surfs, cap_surfs);
    if (!setup_surface(&surfs[num_surfs], b, world_cache, index, cam, nearest, 0, world_lights, num_world_lights)) {
        /* edge-on: give the pixels a harmless flat surface */
        static const uint16_t black;
        surf_t *s = &surfs[num_surfs];
        memset(s, 0, sizeof(*s));
        s->lit = &black;
        s->w = s->h = 1;
    }
    num_surfs++;
}

/* ---- front end: entities -------------------------------------------------- */

static int gather_lights(llight_t *out, const float (*axis)[3], const float *origin)
{
    int i, n = 0;
    for (i = 0; i < MAX_DLIGHTS; i++) {
        const dlight_t *l = &cl.lights[i];
        if (l->die < cl.time || l->radius <= 0) continue;
        if (axis) {
            float d[3];
            sub3(d, l->origin, origin);
            r_to_local(axis, d, out[n].origin);
        } else {
            copy3(out[n].origin, l->origin);
        }
        out[n].radius = l->radius;
        out[n].minlight = l->minlight;
        n++;
    }
    return n;
}

static item_t *add_item(int type)
{
    item_t *it;
    GROW(items, num_items, cap_items);
    it = &items[num_items++];
    it->type = type;
    it->first = num_sverts;
    it->count = 0;
    return it;
}

static void add_svert(float x, float y)
{
    GROW(sverts, num_sverts, cap_sverts);
    sverts[num_sverts][0] = x;
    sverts[num_sverts][1] = y;
    num_sverts++;
}

static void add_poly(const cvert_t *poly, int n, int surf)
{
    item_t *it = add_item(IT_POLY);
    int i;
    for (i = 0; i < n; i++) {
        float v[2];
        project(poly[i].v, v);
        add_svert(v[0], v[1]);
    }
    it->count = n;
    it->surf = surf;
}

static void brush_entity(const entity_t *e)
{
    const model_t *m = e->model;
    const bsp_t *b = m->bsp;
    cacheset_t *set;
    float axis[3][3], d[3], mins[3], maxs[3], center[3];
    llight_t lights[MAX_DLIGHTS];
    lcam_t cam;
    int i, k, num_lights;
    bool rotated = e->angles[0] || e->angles[1] || e->angles[2];

    if (rotated) {
        for (k = 0; k < 3; k++) center[k] = e->origin[k];
        if (!r_sphere_visible(&rv, center, m->radius)) return;
    } else {
        add3(mins, e->origin, m->mins);
        add3(maxs, e->origin, m->maxs);
        if (!r_box_visible(&rv, mins, maxs)) return;
    }
    r_entity_axes(e->angles, false, axis);
    sub3(d, rv.origin, e->origin);
    r_to_local((const float (*)[3])axis, d, cam.eye);
    r_to_local((const float (*)[3])axis, rv.forward, cam.forward);
    r_to_local((const float (*)[3])axis, rv.right, cam.right);
    r_to_local((const float (*)[3])axis, rv.up, cam.up);
    set = cacheset(b);
    num_lights = gather_lights(lights, (const float (*)[3])axis, e->origin);

    for (i = m->first_face; i < m->first_face + m->num_faces; i++) {
        const face_t *f = &b->faces[i];
        cvert_t poly[MAX_POLY + 8];
        float nearest = 1e9f;
        int n;
        if ((dot3(cam.eye, f->plane->normal) - f->plane->dist < 0) != f->back) continue;
        n = face_camera_verts(b, f, (const float (*)[3])axis, e->origin, poly);
        n = clip_view(poly, n, 3, NEAR_PLANE);
        if (!n) continue;
        for (k = 0; k < n; k++)
            if (poly[k].v[2] < nearest) nearest = poly[k].v[2];
        GROW(surfs, num_surfs, cap_surfs);
        if (!setup_surface(&surfs[num_surfs], b, set, i, &cam, nearest, e->frame, lights, num_lights)) continue;
        /* a hair forward, so a door flush with a wall wins */
        for (k = 0; k < 3; k++) surfs[num_surfs].zi[k] *= 1.0005f;
        for (k = 0; k < 3; k++) {
            surfs[num_surfs].sz[k] *= 1.0005f;
            surfs[num_surfs].tz[k] *= 1.0005f;
        }
        add_poly(poly, n, num_surfs++);
    }
}

static void sprite_entity(const entity_t *e)
{
    const sprimage_t *img = r_sprite_image(e, rtime);
    float c[4][3], right[3], down[3], normal[3];
    cvert_t poly[MAX_POLY + 8];
    lcam_t cam;
    surf_t *s;
    int i, n;
    r_sprite_corners(e, &rv, img, c);
    for (i = 0; i < 4; i++) to_camera(c[i], poly[i].v);
    n = clip_view(poly, 4, 3, NEAR_PLANE);
    if (!n) return;
    sub3(right, c[1], c[0]);
    sub3(down, c[3], c[0]);
    norm3(right);
    norm3(down);
    set3(normal, right[1] * down[2] - right[2] * down[1], right[2] * down[0] - right[0] * down[2],
         right[0] * down[1] - right[1] * down[0]);
    copy3(cam.eye, rv.origin);
    copy3(cam.forward, rv.forward);
    copy3(cam.right, rv.right);
    copy3(cam.up, rv.up);
    GROW(surfs, num_surfs, cap_surfs);
    s = &surfs[num_surfs];
    s->type = S_SPRITE;
    s->tex = img->pixels;
    s->w = img->width;
    s->h = img->height;
    if (!gradients(s, &cam, normal, dot3(normal, c[0]), right, -dot3(right, c[0]), down, -dot3(down, c[0]))) return;
    add_poly(poly, n, num_surfs++);
}

/* Solves for the affine function through three screen points. */
static void affine(float *g, float (*p)[2], float a, float b, float c, float inv)
{
    g[0] = ((b - a) * (p[2][1] - p[0][1]) - (c - a) * (p[1][1] - p[0][1])) * inv;
    g[1] = ((c - a) * (p[1][0] - p[0][0]) - (b - a) * (p[2][0] - p[0][0])) * inv;
    g[2] = a - g[0] * p[0][0] - g[1] * p[0][1];
}

static void alias_entity(entity_t *e, bool gun)
{
    static float (*verts)[4];       /* camera position and light */
    static int verts_cap;
    const alias_t *a = e->model->alias;
    const uint8_t *pose, *old, *skin;
    const float *normals, *old_normals;
    float blend;
    int q;
    float axis[3][3], ambient, direct, dir[3], bias = gun ? 2.0f : 0.0f, near_z = gun ? 0.5f : 4.0f;
    int i, k, p;

    if (!gun && !r_sphere_visible(&rv, e->origin, e->model->radius)) return;
    r_entity_axes(e->angles, true, axis);
    r_alias_light(e, (const float (*)[3])axis, &rv, gun, &ambient, &direct, dir);
    blend = r_alias_blend(e, rtime, &q, &p);
    pose = a->poses[p];
    normals = a->normals[p];
    old = a->poses[q];
    old_normals = a->normals[q];
    skin = a->skin_pixels[r_alias_skin(e, rtime)];

    if (a->num_verts > verts_cap) {
        verts_cap = a->num_verts;
        verts = xrealloc(verts, (size_t)verts_cap * sizeof(*verts));
    }
    for (i = 0; i < a->num_verts; i++) {
        float local[3], world[3], facing, normal[3], delta[3], f = blend;
        for (k = 0; k < 3; k++) delta[k] = (float)(pose[i * 4 + k] - old[i * 4 + k]) * a->scale[k];
        if (gun && dot3(delta, delta) > R_SNAP_DISTANCE * R_SNAP_DISTANCE) f = 1;
        for (k = 0; k < 3; k++) {
            local[k] = (float)pose[i * 4 + k] * a->scale[k] + a->offset[k] - (1 - f) * delta[k];
            normal[k] = old_normals[i * 3 + k] + f * (normals[i * 3 + k] - old_normals[i * 3 + k]);
        }
        facing = -dot3(normal, dir);
        r_to_world((const float (*)[3])axis, e->origin, local, world);
        to_camera(world, verts[i]);
        verts[i][3] = clampf(ambient + direct * (facing > 0 ? facing : 0), 0, 255);
    }
    for (i = 0; i < a->num_tris; i++) {
        const triangle_t *tri = &a->tris[i];
        cvert_t poly[8], clipped[8];
        float sp[8][2];
        int n, j, behind = 0;
        for (k = 0; k < 3; k++) {
            const float *v = verts[tri->v[k]];
            copy3(poly[k].v, v);
            r_skin_coord(a, tri, k, &poly[k].v[3], &poly[k].v[4]);
            poly[k].v[5] = v[3];
            behind += v[2] < near_z;
        }
        if (behind == 3) continue;
        n = 3;
        if (behind) {
            n = clip_plane(poly, 3, clipped, 6, 0, 0, 1, near_z);
            if (n < 3) continue;
            memcpy(poly, clipped, (size_t)n * sizeof(*poly));
        }
        for (k = 0; k < n; k++) project(poly[k].v, sp[k]);
        /* front faces run clockwise on screen */
        if ((sp[1][0] - sp[0][0]) * (sp[2][1] - sp[0][1]) - (sp[1][1] - sp[0][1]) * (sp[2][0] - sp[0][0]) <= 0) continue;
        for (j = 1; j + 1 < n; j++) {
            int at[3];
            float t[3][2], area, inv;
            item_t *it;
            at[0] = 0;
            at[1] = j;
            at[2] = j + 1;
            for (k = 0; k < 3; k++) {
                t[k][0] = sp[at[k]][0];
                t[k][1] = sp[at[k]][1];
            }
            area = (t[1][0] - t[0][0]) * (t[2][1] - t[0][1]) - (t[1][1] - t[0][1]) * (t[2][0] - t[0][0]);
            if (area < 1e-4f) continue;
            if ((t[0][0] < 0 && t[1][0] < 0 && t[2][0] < 0) || (t[0][1] < 0 && t[1][1] < 0 && t[2][1] < 0) ||
                (t[0][0] > rw && t[1][0] > rw && t[2][0] > rw) || (t[0][1] > rh && t[1][1] > rh && t[2][1] > rh))
                continue;
            inv = 1 / area;
            it = add_item(IT_TRI);
            for (k = 0; k < 3; k++) add_svert(t[k][0], t[k][1]);
            it->count = 3;
            affine(it->zi, t, bias + 1 / poly[at[0]].v[2], bias + 1 / poly[at[1]].v[2], bias + 1 / poly[at[2]].v[2], inv);
            affine(it->s, t, poly[at[0]].v[3] / poly[at[0]].v[2], poly[at[1]].v[3] / poly[at[1]].v[2],
                   poly[at[2]].v[3] / poly[at[2]].v[2], inv);
            affine(it->t, t, poly[at[0]].v[4] / poly[at[0]].v[2], poly[at[1]].v[4] / poly[at[1]].v[2],
                   poly[at[2]].v[4] / poly[at[2]].v[2], inv);
            affine(it->l, t, poly[at[0]].v[5], poly[at[1]].v[5], poly[at[2]].v[5], inv);
            it->bias = bias;
            it->tex = skin;
            it->tw = a->skin_w;
            it->th = a->skin_h;
        }
    }
}

static void particles(void)
{
    int i;
    float unit = (float)rw / 320;
    for (i = 0; i < cl.num_particles; i++) {
        const particle_t *p = &cl.particles[i];
        float cam[3], sp[2];
        item_t *it;
        int size;
        to_camera(p->origin, cam);
        if (cam[2] < 8 || fabsf(cam[0]) > cam[2] * rv.tan_x * 1.05f || fabsf(cam[1]) > cam[2] * rv.tan_y * 1.05f)
            continue;
        project(cam, sp);
        size = (int)(clampf(256 / cam[2], 1, 4) * unit + 0.5f);
        if (size < 1) size = 1;
        it = add_item(IT_PARTICLE);
        it->x = (int)(sp[0] - (float)size * 0.5f);
        it->y = (int)(sp[1] - (float)size * 0.5f);
        it->size = size;
        it->color = p->color;
        it->depth = 1 / cam[2];
    }
}

/* ---- rasteriser ----------------------------------------------------------- */

/* Texture position at a pixel, 16.16, from the values divided by distance. */
static void skin_at(const item_t *it, float x, float y, float umax, float tmax, int *u, int *t)
{
    float dist = 65536 / (eval(it->zi, x, y) - it->bias);
    *u = (int)clampf(eval(it->s, x, y) * dist, 0, umax);
    *t = (int)clampf(eval(it->t, x, y) * dist, 0, tmax);
}

static void draw_triangle(const item_t *it, int lo, int hi)
{
    const float (*v)[2] = (const float (*)[2])(sverts + it->first);
    float umax = (float)it->tw * 65536 - 1, tmax = (float)it->th * 65536 - 1;
    int y, y0, y1;
    row_range(v, 3, lo, hi, &y0, &y1);
    for (y = y0; y < y1; y++) {
        int x0, x1, i, n, run, u, t, l, dl;
        float px, py, zi;
        uint16_t *out;
        float *z;
        if (!row_extent(v, 3, y, &x0, &x1)) continue;
        n = x1 - x0;
        px = (float)x0 + 0.5f;
        py = (float)y + 0.5f;
        zi = eval(it->zi, px, py);
        skin_at(it, px, py, umax, tmax, &u, &t);
        l = (int)clampf(eval(it->l, px, py) * 256, 0, 65280);
        dl = 0;
        if (n > 1) dl = ((int)clampf(eval(it->l, px + (float)(n - 1), py) * 256, 0, 65280) - l) / (n - 1);
        out = dst + y * dst_stride + x0;
        z = zbuf + y * rw + x0;
        /* correct for perspective every 16 pixels, straight lines in between */
        for (i = 0; i < n; i += run) {
            int end_u = u, end_t = t, du = 0, dt = 0, j;
            run = n - i > 16 ? 16 : n - i;
            /* the last run stops on its last pixel so it never samples outside the triangle */
            j = i + run < n ? run : run - 1;
            if (j > 0) {
                skin_at(it, px + (float)(i + j), py, umax, tmax, &end_u, &end_t);
                du = (end_u - u) / j;
                dt = (end_t - t) / j;
            }
            for (j = 0; j < run; j++, u += du, t += dt, l += dl, zi += it->zi[0]) {
                if (zi <= z[i + j]) continue;
                z[i + j] = zi;
                out[i + j] = (uint16_t)((((65280 - l) >> 2) & 0x3f00) | it->tex[(t >> 16) * it->tw + (u >> 16)]);
            }
            u = end_u;
            t = end_t;
        }
    }
}

static void raster_band(int index, int count, void *ctx)
{
    int lo = rh * index / count, hi = rh * (index + 1) / count, i, y;
    (void)ctx;
    for (i = 0; i < num_spans; i++) {
        const span_t *sp = &spans[i];
        if (sp->y >= lo && sp->y < hi) draw_span(&surfs[sp->surf], sp->x, sp->y, sp->n, false);
    }
    /* anything the map left open, such as a crack: repeat the pixel beside it */
    for (y = lo; y < hi; y++) {
        const seg_t *segs = free_segs + y * seg_stride;
        for (i = 0; i < free_count[y]; i++) {
            uint16_t *row = dst + y * dst_stride;
            int x0 = segs[i].x0, x1 = segs[i].x1, x;
            uint16_t fill = x0 > 0 ? row[x0 - 1] : x1 < rw ? row[x1] : R_UNLIT;
            for (x = x0; x < x1; x++) {
                row[x] = fill;
                zbuf[y * rw + x] = 0;
            }
        }
    }
    for (i = 0; i < num_items; i++) {
        const item_t *it = &items[i];
        if (it->type == IT_TRI) {
            draw_triangle(it, lo, hi);
        } else if (it->type == IT_POLY) {
            const float (*v)[2] = (const float (*)[2])(sverts + it->first);
            int y0, y1;
            row_range(v, it->count, lo, hi, &y0, &y1);
            for (y = y0; y < y1; y++) {
                int x0, x1;
                if (row_extent(v, it->count, y, &x0, &x1)) draw_span(&surfs[it->surf], x0, y, x1 - x0, true);
            }
        } else {
            int x0 = it->x < 0 ? 0 : it->x, x1 = it->x + it->size, x;
            int y0 = it->y < lo ? lo : it->y, y1 = it->y + it->size;
            if (x1 > rw) x1 = rw;
            if (y1 > hi) y1 = hi;
            for (y = y0; y < y1; y++)
                for (x = x0; x < x1; x++)
                    if (it->depth > zbuf[y * rw + x]) {
                        zbuf[y * rw + x] = it->depth;
                        dst[y * dst_stride + x] = (uint16_t)(R_UNLIT | it->color);
                    }
        }
    }
}

/* ---- the frame ------------------------------------------------------------ */

static void set_target(int w, int h, uint16_t *color, int stride)
{
    static int cap_w, cap_h;
    int y;
    rw = w;
    rh = h;
    dst = color;
    dst_stride = stride;
    if (w > cap_w || h > cap_h) {
        cap_w = w > cap_w ? w : cap_w;
        cap_h = h > cap_h ? h : cap_h;
        free_segs = xrealloc(free_segs, (size_t)(cap_w / 2 + 2) * (size_t)cap_h * sizeof(seg_t));
        free_count = xrealloc(free_count, (size_t)cap_h * sizeof(int));
    }
    seg_stride = w / 2 + 2;
    for (y = 0; y < h; y++) {
        free_segs[y * seg_stride].x0 = 0;
        free_segs[y * seg_stride].x1 = (int16_t)w;
        free_count[y] = 1;
    }
    free_pixels = w * h;
}

/* copies the low resolution or underwater view into the screen */
static void resolve(const refdef_t *rd)
{
    static int *colx, *rowy;
    static float *colsin;
    static int cap;
    int w = rd->width, h = rd->height, x, y;
    float gx = 320, gy = 320.0f * (float)h / (float)w, phase = (float)fmod(rtime * 20, 128);
    const float k = (float)(QPI * 2 / 128);
    if (w > cap || h > cap) {
        cap = w > h ? w : h;
        colx = xrealloc(colx, (size_t)cap * sizeof(int));
        rowy = xrealloc(rowy, (size_t)cap * sizeof(int));
        colsin = xrealloc(colsin, (size_t)cap * sizeof(float));
    }
    if (!rd->underwater) {
        for (x = 0; x < w; x++) colx[x] = x * rw / w;
        for (y = 0; y < h; y++) {
            const uint16_t *src = viewbuf + (y * rh / h) * rw;
            uint16_t *out = fb + (rd->y + y) * fb_w + rd->x;
            for (x = 0; x < w; x++) out[x] = src[colx[x]];
        }
        return;
    }
    for (x = 0; x < w; x++) colsin[x] = 3 * sinf((((float)x + 0.5f) / (float)w * gx + phase) * k);
    for (y = 0; y < h; y++) {
        float py = ((float)y + 0.5f) / (float)h * gy, rowsin = 3 * sinf((py + phase) * k);
        float qy = py * gy / (gy + 6) + 3;
        uint16_t *out = fb + (rd->y + y) * fb_w + rd->x;
        for (x = 0; x < w; x++) {
            float px = ((float)x + 0.5f) / (float)w * gx;
            int sx = (int)((px * gx / (gx + 6) + 3 + rowsin) / gx * (float)rw);
            int sy = (int)((qy + colsin[x]) / gy * (float)rh);
            out[x] = viewbuf[clampi(sy, 0, rh - 1) * rw + clampi(sx, 0, rw - 1)];
        }
    }
}

static void soft_render_view(const refdef_t *rd)
{
    static entity_t *list[MAX_VISIBLE + MAX_STATICS];
    int ps = rd->pixel_size > 1 ? rd->pixel_size : 1;
    int w = rd->width / ps, h = rd->height / ps, i, n, bands;
    bool direct = ps == 1 && !rd->underwater;
    lcam_t cam;

    if (!cl.world || w < 8 || h < 8 || rd->x < 0 || rd->y < 0 || rd->x + rd->width > fb_w || rd->y + rd->height > fb_h)
        return;
    rtime = rd->time;
    set_target(w, h, direct ? fb + rd->y * fb_w + rd->x : viewbuf, direct ? fb_w : w);
    r_setup_view(&rv, rd);
    cx = (float)rw * 0.5f;
    cy = (float)rh * 0.5f;
    xscale = cx / rv.tan_x;
    yscale = cy / rv.tan_y;

    num_surfs = num_spans = num_items = num_sverts = 0;
    world_cache = cacheset(cl.world);
    num_world_lights = gather_lights(world_lights, NULL, NULL);
    copy3(cam.eye, rv.origin);
    copy3(cam.forward, rv.forward);
    copy3(cam.right, rv.right);
    copy3(cam.up, rv.up);
    r_walk_world(&rv, world_face, &cam);

    n = r_entity_list(list, COUNTOF(list));
    for (i = 0; i < n; i++) {
        entity_t *e = list[i];
        if (e->model->type == MOD_BRUSH) brush_entity(e);
        else if (e->model->type == MOD_ALIAS) alias_entity(e, false);
        else sprite_entity(e);
    }
    particles();
    if (rd->draw_gun && cl.gun.model && cl.gun.model->type == MOD_ALIAS) alias_entity(&cl.gun, true);

    bands = plat_threads() > 1 ? plat_threads() * 4 : 1;
    if (bands > rh) bands = rh;
    plat_parallel(raster_band, NULL, bands);
    if (!direct) resolve(rd);
}

/* ---- 2D ------------------------------------------------------------------- */

static void soft_blit(pic_t *p, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh, int key)
{
    int x0 = dx < 0 ? -dx : 0, y0 = dy < 0 ? -dy : 0, x1 = dw, y1 = dh, x, y;
    int stepx, stepy;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    if (dx + x1 > fb_w) x1 = fb_w - dx;
    if (dy + y1 > fb_h) y1 = fb_h - dy;
    stepx = (sw << 16) / dw;
    stepy = (sh << 16) / dh;
    for (y = y0; y < y1; y++) {
        const uint8_t *src = p->pixels + (sy + ((y * stepy) >> 16)) * p->width + sx;
        uint16_t *out = fb + (dy + y) * fb_w + dx;
        int u = x0 * stepx;
        for (x = x0; x < x1; x++, u += stepx) {
            int c = src[u >> 16];
            if (c != key) out[x] = (uint16_t)(R_UNLIT | c);
        }
    }
}

static void soft_fill(int x, int y, int w, int h, int color)
{
    int row;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb_w) w = fb_w - x;
    if (y + h > fb_h) h = fb_h - y;
    for (row = 0; row < h; row++) {
        int i;
        for (i = 0; i < w; i++) fb[(y + row) * fb_w + x + i] = (uint16_t)(R_UNLIT | color);
    }
}

static void soft_dim(int x, int y, int w, int h)
{
    int i, row;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb_w) w = fb_w - x;
    if (y + h > fb_h) h = fb_h - y;
    for (row = y; row < y + h; row++) {
        uint16_t *p = fb + row * fb_w + x;
        for (i = 0; i < w; i++)
            if (p[i] < R_SHADE_ROWS << 8) p[i] += R_SHADE_ROWS << 8;
    }
}

static bool soft_init(void)
{
    int i;
    for (i = 0; i < 128; i++) warp_table[i] = (int)floor(8 + 8 * sin(i * QPI * 2 / 128) + 0.5);
    return true;
}

static void soft_shutdown(void)
{
    flush_cache();
    free(fb);
    free(zbuf);
    free(rgba);
    free(viewbuf);
    fb = viewbuf = NULL;
    zbuf = NULL;
    rgba = NULL;
    fb_w = fb_h = 0;
}

static void soft_new_map(void) { flush_cache(); }

static const uint32_t *frame_palette;

static void soft_begin_frame(int width, int height, const uint32_t *palette)
{
    size_t n;
    frame_palette = palette;
    if (width == fb_w && height == fb_h) return;
    if (width > 32000) width = 32000;
    if (height > 32000) height = 32000;
    fb_w = width;
    fb_h = height;
    n = (size_t)width * (size_t)height;
    fb = xrealloc(fb, n * sizeof(*fb));
    viewbuf = xrealloc(viewbuf, n * sizeof(*viewbuf));
    zbuf = xrealloc(zbuf, n * sizeof(float));
    rgba = xrealloc(rgba, n * sizeof(uint32_t));
    memset(fb, 0, n * sizeof(*fb));
    memset(rgba, 0, n * sizeof(uint32_t));
}

static void convert(uint32_t *QRESTRICT out, const uint16_t *QRESTRICT in, const uint32_t *QRESTRICT pal, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) out[i] = pal[in[i]];
}

static void convert_band(int index, int count, void *ctx)
{
    size_t from = (size_t)fb_w * (size_t)(fb_h * index / count), to = (size_t)fb_w * (size_t)(fb_h * (index + 1) / count);
    convert(rgba + from, fb + from, frame_palette, to - from);
}

static void soft_end_frame(void)
{
    plat_parallel(convert_band, NULL, plat_threads() > 1 ? plat_threads() : 1);
}

static void soft_present(void) { plat_present(rgba, fb_w, fb_h); }

static bool soft_read_pixels(uint32_t *out, int width, int height)
{
    if (width != fb_w || height != fb_h) return false;
    memcpy(out, rgba, (size_t)width * (size_t)height * sizeof(uint32_t));
    return true;
}

static void soft_free_pic(pic_t *p) { (void)p; }

const renderer_t soft_renderer = {
    "software", VIDEO_SOFT, soft_init, soft_shutdown, soft_new_map, soft_begin_frame, soft_render_view,
    soft_blit, soft_fill, soft_dim, soft_end_frame, soft_present, soft_read_pixels, soft_free_pic
};
