/* What a graphics API has to do for the hardware renderer (r_hw.c). The scene,
 * what to draw and in which order, is decided there; a backend only holds
 * textures and buffers and runs six small shaders. r_gl.c is the OpenGL and
 * OpenGL ES backend, r_metal.m the Metal one.
 * This header is also read by Objective-C, so it includes nothing of the engine. */
#ifndef GPU_H
#define GPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GPU_MAX_LIGHTS 32
#define GPU_SHADE_ROWS 65

typedef void *gpu_tex_t;
typedef void *gpu_buf_t;

enum { GPU_R8, GPU_RGBA8 };                                 /* texel formats */
enum { GPU_REPEAT, GPU_CLAMP, GPU_LINEAR };                 /* sampling; LINEAR also clamps */
enum { GPU_WORLD, GPU_SPECIAL, GPU_ALIAS, GPU_SPRITE, GPU_DRAW, GPU_WARP, GPU_PROGRAMS };
enum { GPU_DRAW_PICTURE, GPU_DRAW_COLOR, GPU_DRAW_DIM };    /* GPU_DRAW's modes */

/* Vertex layouts */
typedef struct { float pos[3], tex[2], light[2]; uint8_t styles[4]; } gpu_wvert_t;  /* the map */
typedef struct { float pos[3], normal[3]; } gpu_avert_t;                           /* one pose of a model */
typedef struct { float pos[3], tex[2]; } gpu_vert_t;                               /* everything else */

/* Everything a shader may be told. The layout is shared with the Metal shaders. */
typedef struct {
    float clip[16];
    float eye[4], scale[4], offset[4], dir[4];
    float size[2], grid[2];
    float time, blend, snap, ambient, direct, color, key, fullbright;
    int32_t nlights, sky, mode, unused;
    float lights[GPU_MAX_LIGHTS][4];
    float styles[68];               /* 65 are used */
} gpu_uniforms_t;

typedef struct {
    bool (*init)(void);
    void (*shutdown)(void);
    gpu_tex_t (*texture_new)(int width, int height, int format, const uint8_t *const *levels, int num_levels,
                             int sampling);
    void (*texture_free)(gpu_tex_t t);
    int (*max_texture_size)(void);
    gpu_buf_t (*buffer_new)(const void *data, size_t size);
    void (*buffer_free)(gpu_buf_t b);
    /* Clears the screen. `shades` is GPU_SHADE_ROWS rows of 256 RGBA colours. */
    void (*begin_frame)(int width, int height, const uint8_t *shades);
    /* 3D into a rectangle (from the top left), with a fresh depth buffer. */
    void (*view_begin)(int x, int y, int width, int height);
    /* Whether back faces are dropped, and how much of the depth range is used. */
    void (*view_state)(bool cull, float far_depth);
    /* Ripples the finished view, for being under water. */
    void (*warp)(const gpu_uniforms_t *u);
    void (*overlay)(void);          /* 2D over the whole screen follows */
    void (*draw_world)(const gpu_uniforms_t *u, int program, gpu_tex_t tex, gpu_tex_t lightmap,
                       gpu_buf_t verts, const uint32_t *indices, int count);
    /* `to` and `from` are the byte offsets of the two poses to blend between. */
    void (*draw_alias)(const gpu_uniforms_t *u, gpu_tex_t skin, gpu_buf_t poses, size_t to, size_t from,
                       gpu_buf_t texels, int count);
    void (*draw)(const gpu_uniforms_t *u, int program, gpu_tex_t tex, const gpu_vert_t *verts, int count);
    void (*end_frame)(void);
    void (*present)(void);
    bool (*read_pixels)(uint32_t *out, int width, int height);  /* top row first, 0xAARRGGBB */
} gpu_t;

extern const gpu_t gpu_gl;
#ifdef __APPLE__
extern const gpu_t gpu_metal;
#endif

#endif
