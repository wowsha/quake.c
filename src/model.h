/* Maps (BSP 29), vertex-animated models (MDL 6) and sprites (SPR 1). */
#ifndef MODEL_H
#define MODEL_H

#include "quake.h"

enum {
    CONTENTS_EMPTY = -1, CONTENTS_SOLID = -2, CONTENTS_WATER = -3, CONTENTS_SLIME = -4,
    CONTENTS_LAVA = -5, CONTENTS_SKY = -6, CONTENTS_CURRENT_0 = -9, CONTENTS_CURRENT_DOWN = -14
};

typedef struct { float normal[3], dist; int type; } plane_t;

typedef struct texture_s {
    char name[17];
    int id, width, height;
    const uint8_t *pixels[4];       /* four prebuilt mip levels */
    bool sky, liquid;
    struct texture_s *anim[10];     /* animation cycle this belongs to */
    struct texture_s *alt[10];      /* shown while the entity's frame is non-zero */
    int anim_count, alt_count;
} texture_t;

typedef struct {
    float s[4], t[4];               /* texture axes plus offset */
    texture_t *texture;
    bool special;                   /* sky and liquid: no lightmap */
    float mip_adjust;
} texinfo_t;

typedef struct {
    const plane_t *plane;
    bool back;
    int first_vert, num_verts;      /* into bsp->face_verts */
    const texinfo_t *info;
    uint8_t styles[4];
    int num_styles;
    int light_offset;               /* -1: unlit */
    int texmins[2];
    int light_w, light_h;
} face_t;

typedef struct {
    int plane;
    int children[2];                /* negative: leaf ~child */
    float mins[3], maxs[3];
    int first_face, num_faces;
    int parent;
} node_t;

typedef struct {
    int contents, vis_offset, first_mark, num_marks, parent;
    uint8_t ambient[4];
} leaf_t;

typedef struct { int plane; int children[2]; } clipnode_t;

typedef struct {
    const clipnode_t *nodes;
    const plane_t *planes;
    int first;
    float clip_mins[3], clip_maxs[3];
} hull_t;

struct model_s;

typedef struct bsp_s {
    char name[64];
    uint8_t *data;                  /* the whole file */
    plane_t *planes;        int num_planes;
    float *verts;           int num_verts;
    texture_t **textures;   int num_textures;
    texinfo_t *texinfo;     int num_texinfo;
    face_t *faces;          int num_faces;
    int *face_verts;        int num_face_verts;
    node_t *nodes;          int num_nodes;
    leaf_t *leafs;          int num_leafs;
    int *marks;             int num_marks;
    clipnode_t *clipnodes;  int num_clipnodes;
    clipnode_t *pointnodes;         /* the drawing tree as a point-sized hull */
    const uint8_t *lighting;    int light_size;
    const uint8_t *visibility;  int vis_size;
    char *entities;
    struct model_s *models; int num_models;
    int vis_leafs;                  /* excludes the shared solid leaf 0 */
    uint8_t *pvs;                   /* scratch row */
} bsp_t;

typedef struct {
    int count;                      /* poses or skins in this group */
    float *times;                   /* cumulative end times, or NULL */
    int *items;
} group_t;

typedef struct { int on_seam, s, t; } texcoord_t;
typedef struct { int front, v[3]; } triangle_t;

typedef struct {
    float scale[3], offset[3];
    int skin_w, skin_h;
    int num_skins;          group_t *skins;
    const uint8_t **skin_pixels;    int num_skin_pixels;
    int num_verts;          texcoord_t *st;
    int num_tris;           triangle_t *tris;
    int num_poses;          const uint8_t **poses;  float **normals;
    int num_frames;         group_t *frames;
    bool random_phase;
    void *gpu;                      /* renderer's data */
} alias_t;

typedef struct {
    int left, top, width, height;
    const uint8_t *pixels;
    void *gpu;
} sprimage_t;

typedef struct {
    int facing;
    int num_frames;         group_t *frames;
    sprimage_t *images;     int num_images;
    bool random_phase;
} sprite_t;

enum { MOD_BRUSH, MOD_ALIAS, MOD_SPRITE };
enum { MF_ROCKET = 1, MF_GRENADE = 2, MF_GIB = 4, MF_ROTATE = 8, MF_TRACER = 16, MF_ZOMGIB = 32, MF_TRACER2 = 64, MF_TRACER3 = 128 };

typedef struct model_s {
    char name[64];
    int type;
    float mins[3], maxs[3], radius;
    int flags;
    /* brush models */
    bsp_t *bsp;
    int head_node, first_face, num_faces;
    hull_t hulls[3];
    /* others */
    alias_t *alias;
    sprite_t *sprite;
    uint8_t *data;
} model_t;

/* Only one full map is held at a time; other models are cached by name. */
bsp_t *mod_load_world(const char *name);
model_t *mod_load(const char *name);

int bsp_leaf_at(const bsp_t *bsp, const float *p);
/* Visibility row of a leaf: bit i covers leaf i + 1. Valid until the next call. */
const uint8_t *bsp_pvs(bsp_t *bsp, int leaf);
/* Non-solid leaves a box reaches, numbered as in visibility rows. */
int bsp_leafs_touching(const bsp_t *bsp, const float *mins, const float *maxs, int *out, int max);
/* Brightness of the floor under a point, which is how models are lit. */
float bsp_light_at(const bsp_t *bsp, const float *p, const float *style_values);
/* Picks the current item of a frame group. */
int group_item(const group_t *g, float time);
texture_t *texture_frame(texture_t *base, int entity_frame, float time);

#endif
