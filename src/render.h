/* What a renderer provides, and the parts the two renderers share. */
#ifndef RENDER_H
#define RENDER_H

#include "client.h"
#include "platform.h"

/* A 2D picture: palette indices, plus whatever the renderer caches for it. */
typedef struct pic_s {
    char name[64];
    int width, height;
    uint8_t *pixels;
    void *gpu;
    struct pic_s *next;
} pic_t;

typedef struct {
    float origin[3], angles[3];
    float fov;
    int x, y, width, height;    /* view rectangle in framebuffer pixels */
    int pixel_size;             /* software renderer: 1 is full resolution */
    double time;
    bool draw_gun;
    bool underwater;
} refdef_t;

typedef struct {
    const char *name;
    int video;                  /* the kind of window it needs, VIDEO_ in platform.h */
    bool (*init)(void);
    void (*shutdown)(void);
    void (*new_map)(void);
    /* `shades` is the table from view_palette() and must outlive the frame. */
    void (*begin_frame)(int width, int height, const uint32_t *shades);
    void (*render_view)(const refdef_t *rd);
    /* Copies part of a picture to the screen, scaled. `key` is the palette
     * index treated as transparent, or -1 for none. */
    void (*blit)(pic_t *p, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh, int key);
    void (*fill)(int x, int y, int w, int h, int color);
    void (*dim)(int x, int y, int w, int h);    /* darkens a rectangle */
    void (*end_frame)(void);        /* finishes the image */
    void (*present)(void);          /* and shows it */
    /* Between the two: the image, top row first, 0xAARRGGBB. */
    bool (*read_pixels)(uint32_t *out, int width, int height);
    void (*free_pic)(pic_t *p);
} renderer_t;

extern const renderer_t soft_renderer;
extern const renderer_t gl_renderer;
#ifdef __APPLE__
extern const renderer_t metal_renderer;
#endif

/* the game's 768-byte palette */
extern const uint8_t *r_basepal;

/* ---- shared by the renderers (render.c) ----------------------------------- */

typedef struct {
    float origin[3], forward[3], right[3], up[3];
    float tan_x, tan_y;
    float planes[4][4];             /* side planes, pointing inwards */
    int leaf;
} rview_t;

void r_setup_view(rview_t *v, const refdef_t *rd);
bool r_box_visible(const rview_t *v, const float *mins, const float *maxs);
bool r_sphere_visible(const rview_t *v, const float *center, float radius);
/* Visits potentially visible world faces from nearest to farthest. */
void r_walk_world(const rview_t *v, void (*face)(int index, void *ctx), void *ctx);
/* Entities to draw this frame; valid until the next r_walk_world. */
int r_entity_list(entity_t **out, int max);
/* Local axes of an entity; alias models pitch the opposite way to brushes. */
void r_entity_axes(const float *angles, bool alias, float axis[3][3]);
void r_to_local(const float axis[3][3], const float *in, float *out);
void r_to_world(const float axis[3][3], const float *origin, const float *in, float *out);
/* Shading for a vertex-animated model; `dir` comes back in model space. */
void r_alias_light(const entity_t *e, const float axis[3][3], const rview_t *v, bool gun,
                   float *ambient, float *direct, float *dir);
/* The two poses to draw and how far between them, 0 to 1. */
float r_alias_blend(entity_t *e, double time, int *from, int *to);
/* A held weapon hides its muzzle flash by moving it far away; such a jump is not blended. */
#define R_SNAP_DISTANCE 12.0f
int r_alias_skin(const entity_t *e, double time);
const sprimage_t *r_sprite_image(const entity_t *e, double time);
/* The corners of a sprite facing the way its type asks: top-left, top-right, bottom-right, bottom-left. */
void r_sprite_corners(const entity_t *e, const rview_t *v, const sprimage_t *img, float out[4][3]);
void r_skin_coord(const alias_t *a, const triangle_t *tri, int corner, float *s, float *t);

#endif
