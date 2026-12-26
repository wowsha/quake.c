/* The OpenGL renderer: OpenGL 2.1 and GLSL 1.20, loaded at run time so that no
 * GL library or header is needed to build. It keeps the palette look of the
 * software renderer: textures stay as palette indices and the shaders light
 * them through a table of shaded colours. */
#include "platform.h"
#include "render.h"

#ifdef _WIN32
#define GLAPI __stdcall
#else
#define GLAPI
#endif

typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef unsigned char GLboolean, GLubyte;
typedef float GLfloat;
typedef double GLdouble;
typedef ptrdiff_t GLsizeiptr;

#define GL_TRIANGLES 0x0004
#define GL_DEPTH_BUFFER_BIT 0x0100
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_LEQUAL 0x0203
#define GL_BACK 0x0405
#define GL_CW 0x0900
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_BLEND 0x0BE2
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_SCISSOR_TEST 0x0C11
#define GL_DITHER 0x0BD0
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_TEXTURE_2D 0x0DE1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_LUMINANCE 0x1909
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_TEXTURE_MAX_LEVEL 0x813D
#define GL_TEXTURE0 0x84C0
#define GL_ARRAY_BUFFER 0x8892
#define GL_STATIC_DRAW 0x88E4
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82

#define GL_FUNCTIONS(X) \
    X(void, Viewport, (GLint, GLint, GLsizei, GLsizei)) \
    X(void, Scissor, (GLint, GLint, GLsizei, GLsizei)) \
    X(void, Clear, (GLbitfield)) \
    X(void, ClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, Enable, (GLenum)) \
    X(void, Disable, (GLenum)) \
    X(void, CullFace, (GLenum)) \
    X(void, FrontFace, (GLenum)) \
    X(void, DepthFunc, (GLenum)) \
    X(void, DepthRange, (GLdouble, GLdouble)) \
    X(void, DrawArrays, (GLenum, GLint, GLsizei)) \
    X(void, DrawElements, (GLenum, GLsizei, GLenum, const void *)) \
    X(void, GenTextures, (GLsizei, GLuint *)) \
    X(void, BindTexture, (GLenum, GLuint)) \
    X(void, DeleteTextures, (GLsizei, const GLuint *)) \
    X(void, TexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(void, TexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
    X(void, CopyTexSubImage2D, (GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei)) \
    X(void, TexParameteri, (GLenum, GLenum, GLint)) \
    X(void, PixelStorei, (GLenum, GLint)) \
    X(void, ReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
    X(void, GetIntegerv, (GLenum, GLint *)) \
    X(void, ActiveTexture, (GLenum)) \
    X(GLuint, CreateShader, (GLenum)) \
    X(void, ShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) \
    X(void, CompileShader, (GLuint)) \
    X(void, GetShaderiv, (GLuint, GLenum, GLint *)) \
    X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei *, char *)) \
    X(void, DeleteShader, (GLuint)) \
    X(GLuint, CreateProgram, (void)) \
    X(void, AttachShader, (GLuint, GLuint)) \
    X(void, BindAttribLocation, (GLuint, GLuint, const char *)) \
    X(void, LinkProgram, (GLuint)) \
    X(void, GetProgramiv, (GLuint, GLenum, GLint *)) \
    X(void, GetProgramInfoLog, (GLuint, GLsizei, GLsizei *, char *)) \
    X(void, UseProgram, (GLuint)) \
    X(void, DeleteProgram, (GLuint)) \
    X(GLint, GetUniformLocation, (GLuint, const char *)) \
    X(void, Uniform1i, (GLint, GLint)) \
    X(void, Uniform1f, (GLint, GLfloat)) \
    X(void, Uniform2f, (GLint, GLfloat, GLfloat)) \
    X(void, Uniform3f, (GLint, GLfloat, GLfloat, GLfloat)) \
    X(void, Uniform1fv, (GLint, GLsizei, const GLfloat *)) \
    X(void, Uniform4fv, (GLint, GLsizei, const GLfloat *)) \
    X(void, UniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat *)) \
    X(void, GenBuffers, (GLsizei, GLuint *)) \
    X(void, BindBuffer, (GLenum, GLuint)) \
    X(void, BufferData, (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(void, DeleteBuffers, (GLsizei, const GLuint *)) \
    X(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) \
    X(void, EnableVertexAttribArray, (GLuint)) \
    X(void, DisableVertexAttribArray, (GLuint)) \
    X(void, BlendFunc, (GLenum, GLenum))

#define DECLARE(ret, name, args) static ret (GLAPI *gl##name) args;
GL_FUNCTIONS(DECLARE)
#undef DECLARE

static bool load_functions(void)
{
    /* memcpy because C has no portable cast from an object pointer to a function pointer */
#define LOAD(ret, name, args) \
    { \
        void *p = plat_gl_proc("gl" #name); \
        if (!p) { \
            con_printf("OpenGL: gl" #name " is missing\n"); \
            return false; \
        } \
        memcpy(&gl##name, &p, sizeof(p)); \
    }
    GL_FUNCTIONS(LOAD)
#undef LOAD
    return true;
}

/* ---- shaders -------------------------------------------------------------- */

#define LOOKUP \
    "uniform sampler2D u_tex, u_shades;\n" \
    "vec4 lookup(float i, float row) {\n" \
    "    return texture2D(u_shades, vec2((i * 255.0 + 0.5) / 256.0, (row + 0.5) / 65.0));\n" \
    "}\n" \
    "vec4 pal(float i) { return lookup(i, 64.0); }\n" \
    "vec4 shade(float i, float light) { return lookup(i, floor(clamp((1.0 - light) * 63.75, 0.0, 63.0))); }\n"

static const char *world_vs =
    "attribute vec3 a_pos; attribute vec2 a_tex; attribute vec2 a_light; attribute vec4 a_styles;\n"
    "uniform mat4 u_clip; uniform float u_styles[65];\n"
    "varying vec2 v_tex, v_light; varying vec4 v_scale; varying vec3 v_pos;\n"
    "void main() {\n"
    "    v_tex = a_tex; v_light = a_light; v_pos = a_pos;\n"
    "    v_scale = vec4(u_styles[int(a_styles.x)], u_styles[int(a_styles.y)],\n"
    "                   u_styles[int(a_styles.z)], u_styles[int(a_styles.w)]);\n"
    "    gl_Position = u_clip * vec4(a_pos, 1.0);\n"
    "}\n";

static const char *world_fs =
    LOOKUP
    "uniform sampler2D u_lightmap; uniform vec4 u_lights[32]; uniform int u_nlights; uniform float u_fullbright, u_key;\n"
    "varying vec2 v_tex, v_light; varying vec4 v_scale; varying vec3 v_pos;\n"
    "void main() {\n"
    /* The card picks a mip level from the axis that shrinks fastest, which smears
     * walls seen at an angle. Bias it back towards the other axis. */
    "    vec2 dx = dFdx(v_tex), dy = dFdy(v_tex);\n"
    "    float a = max(dot(dx, dx), 1e-12), b = max(dot(dy, dy), 1e-12);\n"
    "    float bias = max(0.5 * log2(min(a, b) / max(a, b)), -3.0) - 0.5;\n"
    "    float light = dot(texture2D(u_lightmap, v_light), v_scale) + u_fullbright;\n"
    "    for (int i = 0; i < 32; i++) {\n"
    "        if (i >= u_nlights) break;\n"
    "        light += max(0.0, u_lights[i].w - distance(u_lights[i].xyz, v_pos)) / 255.0;\n"
    "    }\n"
    "    float index = texture2D(u_tex, v_tex, bias).r;\n"
    "    if (u_key > 0.5 && index > 254.5 / 255.0) discard;\n"     /* holes in fences */
    "    gl_FragColor = shade(index, min(light, 1.0));\n"
    "}\n";

/* sky and liquids, which are drawn unlit */
static const char *special_fs =
    LOOKUP
    "uniform vec3 u_eye; uniform float u_time; uniform vec2 u_size; uniform int u_sky;\n"
    "varying vec2 v_tex; varying vec3 v_pos;\n"
    "void main() {\n"
    "    float index;\n"
    "    if (u_sky != 0) {\n"
    "        vec3 dir = v_pos - u_eye; dir.z *= 3.0;\n"
    "        vec2 at = dir.xy * (378.0 / length(dir));\n"
    "        vec2 front = mod(at + u_time * 16.0, 128.0), back = mod(at + u_time * 8.0, 128.0);\n"
    "        index = texture2D(u_tex, front / vec2(256.0, 128.0)).r;\n"
    "        if (index < 0.5 / 255.0) index = texture2D(u_tex, (back + vec2(128.0, 0.0)) / vec2(256.0, 128.0)).r;\n"
    "    } else {\n"
    "        vec2 st = v_tex * u_size;\n"
    "        vec2 wave = 8.0 + 8.0 * sin((floor(st.yx) + floor(u_time * 20.0)) * 6.2831853 / 128.0);\n"
    "        index = texture2D(u_tex, (st + wave) / u_size).r;\n"
    "    }\n"
    "    gl_FragColor = pal(index);\n"
    "}\n";

static const char *special_vs =
    "attribute vec3 a_pos; attribute vec2 a_tex; uniform mat4 u_clip;\n"
    "varying vec2 v_tex; varying vec3 v_pos;\n"
    "void main() { v_tex = a_tex; v_pos = a_pos; gl_Position = u_clip * vec4(a_pos, 1.0); }\n";

static const char *alias_vs =
    "attribute vec3 a_pos; attribute vec2 a_tex; attribute vec3 a_normal; attribute vec3 a_pos2, a_normal2;\n"
    "uniform float u_blend, u_snap;\n"
    "uniform mat4 u_clip; uniform vec3 u_scale, u_offset, u_dir; uniform float u_ambient, u_direct;\n"
    "varying vec2 v_tex; varying float v_light;\n"
    "void main() {\n"
    "    v_tex = a_tex;\n"
    "    float f = length((a_pos - a_pos2) * u_scale) > u_snap ? 1.0 : u_blend;\n"
    "    vec3 normal = mix(a_normal2, a_normal, f);\n"
    "    v_light = (u_ambient + u_direct * max(0.0, -dot(normal, u_dir))) / 255.0;\n"
    "    gl_Position = u_clip * vec4(mix(a_pos2, a_pos, f) * u_scale + u_offset, 1.0);\n"
    "}\n";

static const char *alias_fs =
    LOOKUP
    "varying vec2 v_tex; varying float v_light;\n"
    "void main() { gl_FragColor = shade(texture2D(u_tex, v_tex).r, min(v_light, 1.0)); }\n";

/* sprites and particles: u_color >= 0 draws a flat palette colour */
static const char *sprite_fs =
    LOOKUP
    "uniform float u_color; varying vec2 v_tex;\n"
    "void main() {\n"
    "    float index = u_color >= 0.0 ? u_color : texture2D(u_tex, v_tex).r;\n"
    "    if (u_color < 0.0 && index > 254.5 / 255.0) discard;\n"
    "    gl_FragColor = pal(index);\n"
    "}\n";

static const char *flat_vs =
    "attribute vec3 a_pos; attribute vec2 a_tex; uniform mat4 u_clip; varying vec2 v_tex;\n"
    "void main() { v_tex = a_tex; gl_Position = u_clip * vec4(a_pos, 1.0); }\n";

/* 2D: u_mode 0 picture, 1 solid colour, 2 darkening */
static const char *draw_fs =
    LOOKUP
    "uniform int u_mode; uniform float u_color, u_key; varying vec2 v_tex;\n"
    "void main() {\n"
    "    if (u_mode == 2) { gl_FragColor = vec4(0.0, 0.0, 0.0, 0.375); return; }\n"
    "    float index = u_mode == 1 ? u_color : texture2D(u_tex, v_tex).r;\n"
    "    if (u_mode == 0 && abs(index * 255.0 - u_key) < 0.5) discard;\n"
    "    gl_FragColor = pal(index);\n"
    "}\n";

static const char *warp_fs =
    "uniform sampler2D u_tex; uniform float u_time; uniform vec2 u_grid; varying vec2 v_tex;\n"
    "void main() {\n"
    "    vec2 p = vec2(v_tex.x, 1.0 - v_tex.y) * u_grid;\n"
    "    vec2 q = p * u_grid / (u_grid + 6.0) + 3.0 + 3.0 * sin((p.yx + u_time * 20.0) * 6.2831853 / 128.0);\n"
    "    vec2 uv = q / u_grid;\n"
    "    gl_FragColor = texture2D(u_tex, vec2(uv.x, 1.0 - uv.y));\n"
    "}\n";

enum { P_WORLD, P_SPECIAL, P_ALIAS, P_SPRITE, P_DRAW, P_WARP, P_COUNT };

static struct {
    GLuint id;
    GLint clip, styles, lights, nlights, fullbright, eye, time, size, sky, scale, offset, dir,
        ambient, direct, color, key, mode, grid, blend, snap;
} prog[P_COUNT];

static GLuint compile(GLenum type, const char *source)
{
    const char *parts[2] = { "#version 120\n", source };
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 2, parts, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetShaderInfoLog(s, (GLsizei)sizeof(log), NULL, log);
        con_printf("OpenGL: shader failed to compile:\n%s\n", log);
        return 0;
    }
    return s;
}

static bool build_program(int i, const char *vs, const char *fs)
{
    static const char *attribs[] = { "a_pos", "a_tex", "a_light", "a_styles", "a_normal", "a_pos2", "a_normal2" };
    GLuint v = compile(GL_VERTEX_SHADER, vs), f = compile(GL_FRAGMENT_SHADER, fs), p;
    GLint ok = 0, at;
    int k;
    if (!v || !f) return false;
    p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    for (k = 0; k < 7; k++) glBindAttribLocation(p, (GLuint)k, attribs[k]);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetProgramInfoLog(p, (GLsizei)sizeof(log), NULL, log);
        con_printf("OpenGL: program failed to link:\n%s\n", log);
        return false;
    }
    prog[i].id = p;
#define U(field, name) prog[i].field = glGetUniformLocation(p, name)
    U(clip, "u_clip"); U(styles, "u_styles"); U(lights, "u_lights"); U(nlights, "u_nlights");
    U(fullbright, "u_fullbright"); U(eye, "u_eye"); U(time, "u_time"); U(size, "u_size"); U(sky, "u_sky");
    U(scale, "u_scale"); U(offset, "u_offset"); U(dir, "u_dir"); U(ambient, "u_ambient"); U(direct, "u_direct");
    U(color, "u_color"); U(key, "u_key"); U(mode, "u_mode"); U(grid, "u_grid"); U(blend, "u_blend"); U(snap, "u_snap");
#undef U
    glUseProgram(p);
    {
        static const char *samplers[] = { "u_tex", "u_unused", "u_shades", "u_lightmap" };
        for (k = 0; k < 4; k++) {
            at = glGetUniformLocation(p, samplers[k]);
            if (at >= 0) glUniform1i(at, k);
        }
    }
    return true;
}

/* ---- state ---------------------------------------------------------------- */

typedef struct { float pos[3], tex[2], light[2]; uint8_t styles[4]; } wvert_t;

typedef struct { int first, count; } frange_t;

typedef struct gbsp_s {
    const bsp_t *bsp;
    GLuint vbo, lightmap;
    GLuint *textures;           /* one per map texture */
    frange_t *faces;            /* vertex range of each face */
    int num_textures;           /* the map itself may be gone by the time we are freed */
    struct gbsp_s *next;
} gbsp_t;

typedef struct {
    GLuint poses, texels;
    GLuint *skins;
    int num_verts;
} galias_t;

typedef struct { float pos[3], normal[3]; } avert_t;


static gbsp_t *gbsps;
static GLuint shade_tex, warp_tex;
static int warp_w, warp_h;
static int win_w, win_h;
static const uint32_t *frame_shades;
static rview_t rv;
static double rtime;

/* models keep their GL objects here so they can be released */
static alias_t **alias_owners;
static int num_alias_owners, cap_alias_owners;
static sprimage_t **sprite_owners;
static int num_sprite_owners, cap_sprite_owners;

static GLuint tex_of(const void *p) { return (GLuint)(uintptr_t)p; }
static void *tex_ptr(GLuint t) { return (void *)(uintptr_t)t; }

static GLuint make_texture(int w, int h, GLenum format, const void *pixels, GLint filter, GLint wrap)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)format, w, h, 0, format, GL_UNSIGNED_BYTE, pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    return t;
}

static GLuint index_texture(int w, int h, const uint8_t *const *levels, int num_levels, GLint wrap)
{
    GLuint t = make_texture(w, h, GL_LUMINANCE, levels[0], GL_NEAREST, wrap);
    int i;
    for (i = 1; i < num_levels; i++) {
        int lw = w >> i > 0 ? w >> i : 1, lh = h >> i > 0 ? h >> i : 1;
        glTexImage2D(GL_TEXTURE_2D, i, GL_LUMINANCE, lw, lh, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, levels[i]);
    }
    if (num_levels > 1) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, num_levels - 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    }
    return t;
}

static void bind(int unit, GLuint t)
{
    glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
    glBindTexture(GL_TEXTURE_2D, t);
    glActiveTexture(GL_TEXTURE0);
}

static void attribs(int mask)
{
    static int enabled;
    int i;
    for (i = 0; i < 7; i++) {
        if ((mask & 1 << i) && !(enabled & 1 << i)) glEnableVertexAttribArray((GLuint)i);
        if (!(mask & 1 << i) && (enabled & 1 << i)) glDisableVertexAttribArray((GLuint)i);
    }
    enabled = mask;
}

/* ---- map data ------------------------------------------------------------- */

static void free_bsps(void)
{
    gbsp_t *g = gbsps, *next;
    int i;
    for (; g; g = next) {
        next = g->next;
        glDeleteBuffers(1, &g->vbo);
        glDeleteTextures(1, &g->lightmap);
        for (i = 0; i < g->num_textures; i++)
            if (g->textures[i]) glDeleteTextures(1, &g->textures[i]);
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
    wvert_t *verts;
    uint8_t *atlas;
    int *at_x, *at_y, i, k, x = 3, y = 0, row = 2, height, total = 0, n = 0;
    GLint max_size = 0;

    for (g = gbsps; g; g = g->next)
        if (g->bsp == b) return g;
    g = xcalloc(1, sizeof(*g));
    g->bsp = b;
    g->faces = xcalloc((size_t)b->num_faces, sizeof(*g->faces));
    g->num_textures = b->num_textures;
    g->textures = xcalloc((size_t)b->num_textures, sizeof(GLuint));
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
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    if (height > max_size) {
        con_printf("OpenGL: this map needs a larger lightmap texture than the driver allows\n");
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
    g->lightmap = make_texture(ATLAS, height, GL_RGBA, atlas, GL_LINEAR, GL_CLAMP_TO_EDGE);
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
            wvert_t *v = &verts[n++];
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
    glGenBuffers(1, &g->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)n * sizeof(*verts)), verts, GL_STATIC_DRAW);
    free(verts);
    free(at_x);
    free(at_y);

    for (i = 0; i < b->num_textures; i++) {
        const texture_t *t = b->textures[i];
        if (!t) continue;
        g->textures[i] = index_texture(t->width, t->height, t->pixels, t->sky || t->liquid ? 1 : 4, GL_REPEAT);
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

#define OFFSET(type, field) ((const void *)offsetof(type, field))

static void draw_chains(gbsp_t *g, const float *matrix, const float *eye, int frame,
                        const float *lights, int num_lights)
{
    const bsp_t *b = g->bsp;
    float styles[65];
    int i, k, special;
    for (i = 0; i < 64; i++) styles[i] = cl.style_values[i] / 256;
    styles[64] = 0;

    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    attribs(15);
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof(wvert_t), OFFSET(wvert_t, pos));
    glVertexAttribPointer(1, 2, GL_FLOAT, 0, sizeof(wvert_t), OFFSET(wvert_t, tex));
    glVertexAttribPointer(2, 2, GL_FLOAT, 0, sizeof(wvert_t), OFFSET(wvert_t, light));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, 0, sizeof(wvert_t), OFFSET(wvert_t, styles));
    bind(3, g->lightmap);

    for (special = 0; special < 2; special++) {
        int p = special ? P_SPECIAL : P_WORLD;
        glUseProgram(prog[p].id);
        glUniformMatrix4fv(prog[p].clip, 1, 0, matrix);
        if (special) {
            glUniform3f(prog[p].eye, eye[0], eye[1], eye[2]);
            glUniform1f(prog[p].time, (float)fmod(rtime, 4096));
        } else {
            glUniform1fv(prog[p].styles, 65, styles);
            if (num_lights) glUniform4fv(prog[p].lights, num_lights, lights);
            glUniform1i(prog[p].nlights, num_lights);
            glUniform1f(prog[p].fullbright, b->light_size ? 0.0f : 1.0f);
        }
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
            bind(0, g->textures[tex->id]);
            if (!special) glUniform1f(prog[p].key, tex->name[0] == '{' ? 1.0f : 0.0f);
            if (special) {
                glUniform1i(prog[p].sky, tex->sky);
                glUniform2f(prog[p].size, (float)tex->width, (float)tex->height);
            }
            glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, indices);
        }
    }
}

static void draw_world(void)
{
    gbsp_t *g = upload_bsp(cl.world);
    float matrix[16], lights[MAX_DLIGHTS * 4];
    int n = gather_lights(lights, NULL, NULL);
    chain_begin(cl.world);
    r_walk_world(&rv, chain_add, cl.world);
    clip_matrix(matrix, NULL, NULL);
    draw_chains(g, matrix, rv.origin, 0, lights, n);
}

static void draw_brush_entity(const entity_t *e)
{
    const model_t *m = e->model;
    bsp_t *b = m->bsp;
    gbsp_t *g;
    float axis[3][3], d[3], eye[3], matrix[16], lights[MAX_DLIGHTS * 4];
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
    n = gather_lights(lights, (const float (*)[3])axis, e->origin);
    clip_matrix(matrix, (const float (*)[3])axis, e->origin);
    draw_chains(g, matrix, eye, e->frame, lights, n);
}

/* ---- vertex-animated models ----------------------------------------------- */

static galias_t *upload_alias(alias_t *a)
{
    galias_t *g = a->gpu;
    avert_t *verts;
    float *texels;
    int p, t, k, i, n = a->num_tris * 3;
    if (g) return g;
    g = xcalloc(1, sizeof(*g));
    g->num_verts = n;
    /* triangles are unrolled: seam vertices need different texture positions anyway */
    verts = xmalloc((size_t)n * (size_t)a->num_poses * sizeof(*verts));
    texels = xmalloc((size_t)n * 2 * sizeof(float));
    for (p = 0; p < a->num_poses; p++) {
        avert_t *out = verts + (size_t)p * (size_t)n;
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
    glGenBuffers(1, &g->poses);
    glBindBuffer(GL_ARRAY_BUFFER, g->poses);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)n * (size_t)a->num_poses * sizeof(*verts)), verts, GL_STATIC_DRAW);
    glGenBuffers(1, &g->texels);
    glBindBuffer(GL_ARRAY_BUFFER, g->texels);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)n * 2 * sizeof(float)), texels, GL_STATIC_DRAW);
    free(verts);
    free(texels);
    g->skins = xcalloc((size_t)a->num_skin_pixels, sizeof(GLuint));
    for (i = 0; i < a->num_skin_pixels; i++)
        g->skins[i] = index_texture(a->skin_w, a->skin_h, &a->skin_pixels[i], 1, GL_CLAMP_TO_EDGE);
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
    float axis[3][3], ambient, direct, dir[3], matrix[16];
    size_t base, old;
    float blend;
    int from, to;
    if (!gun && !r_sphere_visible(&rv, e->origin, e->model->radius)) return;
    g = upload_alias(a);
    r_entity_axes(e->angles, true, axis);
    r_alias_light(e, (const float (*)[3])axis, &rv, gun, &ambient, &direct, dir);
    clip_matrix(matrix, (const float (*)[3])axis, e->origin);
    glUseProgram(prog[P_ALIAS].id);
    glUniformMatrix4fv(prog[P_ALIAS].clip, 1, 0, matrix);
    glUniform3f(prog[P_ALIAS].scale, a->scale[0], a->scale[1], a->scale[2]);
    glUniform3f(prog[P_ALIAS].offset, a->offset[0], a->offset[1], a->offset[2]);
    glUniform3f(prog[P_ALIAS].dir, dir[0], dir[1], dir[2]);
    glUniform1f(prog[P_ALIAS].ambient, ambient);
    glUniform1f(prog[P_ALIAS].direct, direct);
    bind(0, g->skins[r_alias_skin(e, rtime)]);
    attribs(1 | 2 | 16 | 32 | 64);
    blend = r_alias_blend(e, rtime, &from, &to);
    glUniform1f(prog[P_ALIAS].blend, blend);
    glUniform1f(prog[P_ALIAS].snap, gun ? R_SNAP_DISTANCE : 1e9f);
    base = (size_t)to * (size_t)g->num_verts * sizeof(avert_t);
    old = (size_t)from * (size_t)g->num_verts * sizeof(avert_t);
    glBindBuffer(GL_ARRAY_BUFFER, g->poses);
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof(avert_t), (const void *)(base + offsetof(avert_t, pos)));
    glVertexAttribPointer(4, 3, GL_FLOAT, 0, sizeof(avert_t), (const void *)(base + offsetof(avert_t, normal)));
    glVertexAttribPointer(5, 3, GL_FLOAT, 0, sizeof(avert_t), (const void *)(old + offsetof(avert_t, pos)));
    glVertexAttribPointer(6, 3, GL_FLOAT, 0, sizeof(avert_t), (const void *)(old + offsetof(avert_t, normal)));
    glBindBuffer(GL_ARRAY_BUFFER, g->texels);
    glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, NULL);
    glDrawArrays(GL_TRIANGLES, 0, g->num_verts);
}

/* ---- sprites and particles ------------------------------------------------ */

typedef struct { float pos[3], tex[2]; } svert_t;

static svert_t *batch;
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
        svert_t *v = &batch[batch_len++];
        copy3(v->pos, corners[c]);
        v->tex[0] = c == 1 || c == 2 ? u1 : u0;
        v->tex[1] = c >= 2 ? v1 : v0;
    }
}

static void batch_draw(void)
{
    if (!batch_len) return;
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    attribs(1 | 2);
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof(svert_t), batch->pos);
    glVertexAttribPointer(1, 2, GL_FLOAT, 0, sizeof(svert_t), batch->tex);
    glDrawArrays(GL_TRIANGLES, 0, batch_len);
    batch_len = 0;
}

static void draw_sprite(const entity_t *e)
{
    sprimage_t *img = (sprimage_t *)r_sprite_image(e, rtime);
    float c[4][3];
    if (!img->gpu) {
        const uint8_t *levels[1];
        levels[0] = img->pixels;
        img->gpu = tex_ptr(index_texture(img->width, img->height, levels, 1, GL_CLAMP_TO_EDGE));
        if (num_sprite_owners >= cap_sprite_owners) {
            cap_sprite_owners = cap_sprite_owners ? cap_sprite_owners * 2 : 64;
            sprite_owners = xrealloc(sprite_owners, (size_t)cap_sprite_owners * sizeof(*sprite_owners));
        }
        sprite_owners[num_sprite_owners++] = img;
    }
    r_sprite_corners(e, &rv, img, c);
    bind(0, tex_of(img->gpu));
    glUniform1f(prog[P_SPRITE].color, -1);
    batch_quad(c, 0, 0, 1, 1);
    batch_draw();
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
        glUniform1f(prog[P_SPRITE].color, (float)color / 255);
        batch_draw();
    }
}

/* ---- 2D ------------------------------------------------------------------- */

static GLuint draw_texture;
static int draw_key;
static bool draw_pending;

static void screen_matrix(void)
{
    float m[16];
    memset(m, 0, sizeof(m));
    m[0] = 2.0f / (float)win_w;
    m[5] = -2.0f / (float)win_h;
    m[10] = 1;
    m[12] = -1;
    m[13] = 1;
    m[15] = 1;
    glUniformMatrix4fv(prog[P_DRAW].clip, 1, 0, m);
}

static void use_draw(int mode)
{
    glViewport(0, 0, win_w, win_h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glUseProgram(prog[P_DRAW].id);
    screen_matrix();
    glUniform1i(prog[P_DRAW].mode, mode);
    bind(2, shade_tex);
}

static void flush_2d(void)
{
    if (!draw_pending) return;
    use_draw(0);
    glUniform1f(prog[P_DRAW].key, (float)draw_key);
    bind(0, draw_texture);
    batch_draw();
    draw_pending = false;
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

static void gl_blit(pic_t *p, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh, int key)
{
    GLuint t = tex_of(p->gpu);
    if (dw <= 0 || dh <= 0) return;
    if (!t) {
        const uint8_t *levels[1];
        flush_2d();
        levels[0] = p->pixels;
        t = index_texture(p->width, p->height, levels, 1, GL_CLAMP_TO_EDGE);
        p->gpu = tex_ptr(t);
    }
    if (draw_pending && (t != draw_texture || key != draw_key)) flush_2d();
    draw_texture = t;
    draw_key = key;
    draw_pending = true;
    rect_quad((float)dx, (float)dy, (float)dw, (float)dh, (float)sx / (float)p->width, (float)sy / (float)p->height,
              (float)(sx + sw) / (float)p->width, (float)(sy + sh) / (float)p->height);
}

static void gl_fill(int x, int y, int w, int h, int color)
{
    flush_2d();
    use_draw(1);
    glUniform1f(prog[P_DRAW].color, (float)color / 255);
    rect_quad((float)x, (float)y, (float)w, (float)h, 0, 0, 0, 0);
    batch_draw();
}

static void gl_dim(int x, int y, int w, int h)
{
    flush_2d();
    use_draw(2);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    rect_quad((float)x, (float)y, (float)w, (float)h, 0, 0, 0, 0);
    batch_draw();
    glDisable(GL_BLEND);
}

/* ---- the frame ------------------------------------------------------------ */

static void upload_shades(void)
{
    static uint8_t rgba[R_SHADE_ROWS * 256 * 4];
    int i;
    for (i = 0; i < R_SHADE_ROWS * 256; i++) {
        uint32_t c = frame_shades[i];
        rgba[i * 4] = (uint8_t)(c >> 16);
        rgba[i * 4 + 1] = (uint8_t)(c >> 8);
        rgba[i * 4 + 2] = (uint8_t)c;
        rgba[i * 4 + 3] = 255;
    }
    glBindTexture(GL_TEXTURE_2D, shade_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, R_SHADE_ROWS, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

static void gl_begin_frame(int width, int height, const uint32_t *shades)
{
    win_w = width;
    win_h = height;
    frame_shades = shades;
    upload_shades();
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

static void warp_view(const refdef_t *rd, int gl_y)
{
    float m[16];
    glActiveTexture(GL_TEXTURE0);
    if (!warp_tex || warp_w != rd->width || warp_h != rd->height) {
        if (warp_tex) glDeleteTextures(1, &warp_tex);
        warp_w = rd->width;
        warp_h = rd->height;
        warp_tex = make_texture(warp_w, warp_h, GL_RGB, NULL, GL_LINEAR, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, warp_tex);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, rd->x, gl_y, rd->width, rd->height);
    glUseProgram(prog[P_WARP].id);
    memset(m, 0, sizeof(m));
    m[0] = m[5] = 2;
    m[12] = m[13] = -1;
    m[10] = m[15] = 1;
    glUniformMatrix4fv(prog[P_WARP].clip, 1, 0, m);
    glUniform1f(prog[P_WARP].time, (float)fmod(rtime, 4096));
    glUniform2f(prog[P_WARP].grid, 320, 320.0f * (float)rd->height / (float)rd->width);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    rect_quad(0, 0, 1, 1, 0, 0, 1, 1);
    batch_draw();
}

static void gl_render_view(const refdef_t *rd)
{
    static entity_t *list[MAX_VISIBLE + MAX_STATICS];
    int i, n, gl_y = win_h - rd->y - rd->height;
    if (!cl.world || rd->width < 8 || rd->height < 8) return;
    flush_2d();
    rtime = rd->time;
    r_setup_view(&rv, rd);
    glViewport(rd->x, gl_y, rd->width, rd->height);
    glEnable(GL_SCISSOR_TEST);
    glScissor(rd->x, gl_y, rd->width, rd->height);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CW);
    glCullFace(GL_BACK);
    bind(2, shade_tex);

    draw_world();
    n = r_entity_list(list, COUNTOF(list));
    for (i = 0; i < n; i++)
        if (list[i]->model->type == MOD_BRUSH) draw_brush_entity(list[i]);
    for (i = 0; i < n; i++)
        if (list[i]->model->type == MOD_ALIAS) draw_alias(list[i], false);
    glDisable(GL_CULL_FACE);
    glUseProgram(prog[P_SPRITE].id);
    {
        float matrix[16];
        clip_matrix(matrix, NULL, NULL);
        glUniformMatrix4fv(prog[P_SPRITE].clip, 1, 0, matrix);
    }
    for (i = 0; i < n; i++)
        if (list[i]->model->type == MOD_SPRITE) draw_sprite(list[i]);
    draw_particles(rd->width);
    if (rd->draw_gun && cl.gun.model && cl.gun.model->type == MOD_ALIAS) {
        glEnable(GL_CULL_FACE);
        glDepthRange(0, 0.3);       /* so that walls never cut into it */
        draw_alias(&cl.gun, true);
        glDepthRange(0, 1);
    }
    if (rd->underwater) warp_view(rd, gl_y);
    glDisable(GL_SCISSOR_TEST);
}

/* ---- life cycle ----------------------------------------------------------- */

static bool gl_init(void)
{
    static const uint8_t none[R_SHADE_ROWS * 256 * 4];
    if (!load_functions()) return false;
    attribs(0);
    if (!build_program(P_WORLD, world_vs, world_fs) || !build_program(P_SPECIAL, special_vs, special_fs) ||
        !build_program(P_ALIAS, alias_vs, alias_fs) || !build_program(P_SPRITE, flat_vs, sprite_fs) ||
        !build_program(P_DRAW, flat_vs, draw_fs) || !build_program(P_WARP, flat_vs, warp_fs))
        return false;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glDisable(GL_DITHER);
    shade_tex = make_texture(256, R_SHADE_ROWS, GL_RGBA, none, GL_NEAREST, GL_CLAMP_TO_EDGE);
    return true;
}

static void free_models(void)
{
    int i, k;
    for (i = 0; i < num_alias_owners; i++) {
        alias_t *a = alias_owners[i];
        galias_t *g = a->gpu;
        glDeleteBuffers(1, &g->poses);
        glDeleteBuffers(1, &g->texels);
        for (k = 0; k < a->num_skin_pixels; k++) glDeleteTextures(1, &g->skins[k]);
        free(g->skins);
        free(g);
        a->gpu = NULL;
    }
    num_alias_owners = 0;
    for (i = 0; i < num_sprite_owners; i++) {
        GLuint t = tex_of(sprite_owners[i]->gpu);
        glDeleteTextures(1, &t);
        sprite_owners[i]->gpu = NULL;
    }
    num_sprite_owners = 0;
}

/* Model objects stay cached between maps; only the maps themselves go. */
static void gl_new_map(void) { free_bsps(); }

static void gl_shutdown(void)
{
    int i;
    if (!glDeleteProgram) return;
    free_bsps();
    free_models();
    for (i = 0; i < P_COUNT; i++)
        if (prog[i].id) {
            glDeleteProgram(prog[i].id);
            prog[i].id = 0;
        }
    glDeleteTextures(1, &shade_tex);
    if (warp_tex) glDeleteTextures(1, &warp_tex);
    warp_tex = 0;
}

static void gl_end_frame(void) { flush_2d(); }
static void gl_present(void) { plat_gl_swap(); }

static bool gl_read_pixels(uint32_t *out, int width, int height)
{
    uint8_t *tmp = xmalloc((size_t)width * (size_t)height * 4);
    int x, y;
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
    for (y = 0; y < height; y++) {
        const uint8_t *src = tmp + (size_t)(height - 1 - y) * (size_t)width * 4;
        for (x = 0; x < width; x++)
            out[y * width + x] = 0xff000000u | (uint32_t)src[x * 4] << 16 | (uint32_t)src[x * 4 + 1] << 8 | src[x * 4 + 2];
    }
    free(tmp);
    return true;
}

static void gl_free_pic(pic_t *p)
{
    GLuint t = tex_of(p->gpu);
    if (t) glDeleteTextures(1, &t);
    p->gpu = NULL;
}

const renderer_t gl_renderer = {
    "OpenGL", true, gl_init, gl_shutdown, gl_new_map, gl_begin_frame, gl_render_view,
    gl_blit, gl_fill, gl_dim, gl_end_frame, gl_present, gl_read_pixels, gl_free_pic
};
