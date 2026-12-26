/* The OpenGL backend of the hardware renderer: OpenGL 2.1 with GLSL 1.20 on
 * desktops, OpenGL ES 3.0 on phones (and anywhere QUAKEC_GLES is defined). The
 * functions are loaded at run time, so no GL library or header is needed. */
#include "platform.h"
#include "gpu.h"

#if defined(__ANDROID__) && !defined(QUAKEC_GLES)
#define QUAKEC_GLES
#endif

#ifdef _WIN32
#define GLAPI __stdcall
#else
#define GLAPI
#endif

typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef unsigned char GLboolean, GLubyte;
typedef float GLfloat;
#ifdef QUAKEC_GLES
typedef float GLdepth;
#define DEPTH_RANGE DepthRangef
#else
typedef double GLdepth;
#define DEPTH_RANGE DepthRange
#endif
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
    X(void, DEPTH_RANGE, (GLdepth, GLdepth)) \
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

#define DECLARE_(ret, name, args) static ret (GLAPI *gl##name) args;
#define DECLARE(ret, name, args) DECLARE_(ret, name, args)
GL_FUNCTIONS(DECLARE)
#undef DECLARE
#undef DECLARE_

static bool load_functions(void)
{
    /* memcpy because C has no portable cast from an object pointer to a function pointer */
#define LOAD(ret, name, args) LOAD_(ret, name, args)
#define LOAD_(ret, name, args) \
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
#undef LOAD_
    return true;
}

/* ---- shaders -------------------------------------------------------------- */

#ifdef QUAKEC_GLES
#define HEADER \
    "#version 100\n" \
    "#extension GL_OES_standard_derivatives : enable\n" \
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
#else
#define HEADER "#version 120\n"
#endif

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

static struct {
    GLuint id;
    GLint clip, styles, lights, nlights, fullbright, eye, time, size, sky, scale, offset, dir,
        ambient, direct, color, key, mode, grid, blend, snap;
} prog[GPU_PROGRAMS];

static GLuint compile(GLenum type, const char *source)
{
    const char *parts[2] = { HEADER, source };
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

/* ---- textures and buffers ------------------------------------------------- */

static GLuint shade_tex, warp_tex;
static int warp_w, warp_h;
static int screen_w, screen_h;
static int view_x, view_y, view_w, view_h;      /* view_y from the bottom */

static GLuint tex_of(const void *p) { return (GLuint)(uintptr_t)p; }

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

static gpu_tex_t gl_texture_new(int w, int h, int format, const uint8_t *const *levels, int num_levels, int sampling)
{
    GLenum f = format == GPU_R8 ? GL_LUMINANCE : GL_RGBA;
    GLuint t = make_texture(w, h, f, levels[0], sampling == GPU_LINEAR ? GL_LINEAR : GL_NEAREST,
                            sampling == GPU_REPEAT ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    int i;
    for (i = 1; i < num_levels; i++) {
        int lw = w >> i > 0 ? w >> i : 1, lh = h >> i > 0 ? h >> i : 1;
        glTexImage2D(GL_TEXTURE_2D, i, (GLint)f, lw, lh, 0, f, GL_UNSIGNED_BYTE, levels[i]);
    }
    if (num_levels > 1) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, num_levels - 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    }
    return (gpu_tex_t)(uintptr_t)t;
}

static void gl_texture_free(gpu_tex_t p)
{
    GLuint t = tex_of(p);
    if (t) glDeleteTextures(1, &t);
}

static int gl_max_texture_size(void)
{
    GLint size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &size);
    return size;
}

static gpu_buf_t gl_buffer_new(const void *data, size_t size)
{
    GLuint b;
    glGenBuffers(1, &b);
    glBindBuffer(GL_ARRAY_BUFFER, b);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)size, data, GL_STATIC_DRAW);
    return (gpu_buf_t)(uintptr_t)b;
}

static void gl_buffer_free(gpu_buf_t p)
{
    GLuint b = tex_of(p);
    if (b) glDeleteBuffers(1, &b);
}

/* ---- drawing -------------------------------------------------------------- */

static void bind(int unit, GLuint t)
{
    glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
    glBindTexture(GL_TEXTURE_2D, t);
    glActiveTexture(GL_TEXTURE0);
}

static int enabled_attribs;

static void attribs(int mask)
{
    int i;
    for (i = 0; i < 7; i++) {
        if ((mask & 1 << i) && !(enabled_attribs & 1 << i)) glEnableVertexAttribArray((GLuint)i);
        if (!(mask & 1 << i) && (enabled_attribs & 1 << i)) glDisableVertexAttribArray((GLuint)i);
    }
    enabled_attribs = mask;
}

static void use(int p, const gpu_uniforms_t *u)
{
#define ONE(f) if (prog[p].f >= 0) glUniform1f(prog[p].f, u->f)
#define INT(f) if (prog[p].f >= 0) glUniform1i(prog[p].f, u->f)
#define TWO(f) if (prog[p].f >= 0) glUniform2f(prog[p].f, u->f[0], u->f[1])
#define THREE(f) if (prog[p].f >= 0) glUniform3f(prog[p].f, u->f[0], u->f[1], u->f[2])
    glUseProgram(prog[p].id);
    glUniformMatrix4fv(prog[p].clip, 1, 0, u->clip);
    THREE(eye); THREE(scale); THREE(offset); THREE(dir);
    TWO(size); TWO(grid);
    ONE(time); ONE(blend); ONE(snap); ONE(ambient); ONE(direct); ONE(color); ONE(key); ONE(fullbright);
    INT(nlights); INT(sky); INT(mode);
    if (prog[p].lights >= 0 && u->nlights) glUniform4fv(prog[p].lights, u->nlights, &u->lights[0][0]);
    if (prog[p].styles >= 0) glUniform1fv(prog[p].styles, 65, u->styles);
#undef ONE
#undef INT
#undef TWO
#undef THREE
}

#define OFFSET(type, field) ((const void *)offsetof(type, field))

static void gl_draw_world(const gpu_uniforms_t *u, int program, gpu_tex_t tex, gpu_tex_t lightmap,
                          gpu_buf_t verts, const uint32_t *indices, int count)
{
    use(program, u);
    glBindBuffer(GL_ARRAY_BUFFER, tex_of(verts));
    attribs(15);
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof(gpu_wvert_t), OFFSET(gpu_wvert_t, pos));
    glVertexAttribPointer(1, 2, GL_FLOAT, 0, sizeof(gpu_wvert_t), OFFSET(gpu_wvert_t, tex));
    glVertexAttribPointer(2, 2, GL_FLOAT, 0, sizeof(gpu_wvert_t), OFFSET(gpu_wvert_t, light));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, 0, sizeof(gpu_wvert_t), OFFSET(gpu_wvert_t, styles));
    bind(0, tex_of(tex));
    bind(3, tex_of(lightmap));
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, indices);
}

static void gl_draw_alias(const gpu_uniforms_t *u, gpu_tex_t skin, gpu_buf_t poses, size_t to, size_t from,
                          gpu_buf_t texels, int count)
{
    use(GPU_ALIAS, u);
    bind(0, tex_of(skin));
    attribs(1 | 2 | 16 | 32 | 64);
    glBindBuffer(GL_ARRAY_BUFFER, tex_of(poses));
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof(gpu_avert_t), (const void *)(to + offsetof(gpu_avert_t, pos)));
    glVertexAttribPointer(4, 3, GL_FLOAT, 0, sizeof(gpu_avert_t), (const void *)(to + offsetof(gpu_avert_t, normal)));
    glVertexAttribPointer(5, 3, GL_FLOAT, 0, sizeof(gpu_avert_t), (const void *)(from + offsetof(gpu_avert_t, pos)));
    glVertexAttribPointer(6, 3, GL_FLOAT, 0, sizeof(gpu_avert_t), (const void *)(from + offsetof(gpu_avert_t, normal)));
    glBindBuffer(GL_ARRAY_BUFFER, tex_of(texels));
    glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, NULL);
    glDrawArrays(GL_TRIANGLES, 0, count);
}

static void gl_draw(const gpu_uniforms_t *u, int program, gpu_tex_t tex, const gpu_vert_t *verts, int count)
{
    use(program, u);
    if (tex) bind(0, tex_of(tex));
    if (program == GPU_DRAW) {          /* only the darkening is see-through */
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    attribs(1 | 2);
    glVertexAttribPointer(0, 3, GL_FLOAT, 0, sizeof(gpu_vert_t), verts->pos);
    glVertexAttribPointer(1, 2, GL_FLOAT, 0, sizeof(gpu_vert_t), verts->tex);
    glDrawArrays(GL_TRIANGLES, 0, count);
    glDisable(GL_BLEND);
}

/* ---- the frame ------------------------------------------------------------ */

static void gl_begin_frame(int width, int height, const uint8_t *shades)
{
    screen_w = width;
    screen_h = height;
    glBindTexture(GL_TEXTURE_2D, shade_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, GPU_SHADE_ROWS, GL_RGBA, GL_UNSIGNED_BYTE, shades);
    bind(2, shade_tex);
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

static void gl_view_begin(int x, int y, int width, int height)
{
    view_x = x;
    view_y = screen_h - y - height;
    view_w = width;
    view_h = height;
    glViewport(view_x, view_y, view_w, view_h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(view_x, view_y, view_w, view_h);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glFrontFace(GL_CW);
    glCullFace(GL_BACK);
}

static void gl_view_state(bool cull, float far_depth)
{
    if (cull) glEnable(GL_CULL_FACE);
    else glDisable(GL_CULL_FACE);
#ifdef QUAKEC_GLES
    glDepthRangef(0, far_depth);
#else
    glDepthRange(0, far_depth);
#endif
}

static void gl_warp(const gpu_uniforms_t *u)
{
    static const gpu_vert_t quad[6] = {
        { { 0, 0, 0 }, { 0, 0 } }, { { 1, 0, 0 }, { 1, 0 } }, { { 1, 1, 0 }, { 1, 1 } },
        { { 0, 0, 0 }, { 0, 0 } }, { { 1, 1, 0 }, { 1, 1 } }, { { 0, 1, 0 }, { 0, 1 } },
    };
    gpu_uniforms_t w = *u;
    glActiveTexture(GL_TEXTURE0);
    if (!warp_tex || warp_w != view_w || warp_h != view_h) {
        if (warp_tex) glDeleteTextures(1, &warp_tex);
        warp_w = view_w;
        warp_h = view_h;
        warp_tex = make_texture(warp_w, warp_h, GL_RGB, NULL, GL_LINEAR, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, warp_tex);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, view_x, view_y, view_w, view_h);
    memset(w.clip, 0, sizeof(w.clip));
    w.clip[0] = w.clip[5] = 2;
    w.clip[12] = w.clip[13] = -1;
    w.clip[10] = w.clip[15] = 1;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    gl_draw(&w, GPU_WARP, (gpu_tex_t)(uintptr_t)warp_tex, quad, 6);
}

static void gl_overlay(void)
{
    glViewport(0, 0, screen_w, screen_h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

/* ---- life cycle ----------------------------------------------------------- */

static bool gl_init(void)
{
    static const uint8_t none[GPU_SHADE_ROWS * 256 * 4];
    if (!load_functions()) return false;
    enabled_attribs = 0;
    if (!build_program(GPU_WORLD, world_vs, world_fs) || !build_program(GPU_SPECIAL, special_vs, special_fs) ||
        !build_program(GPU_ALIAS, alias_vs, alias_fs) || !build_program(GPU_SPRITE, flat_vs, sprite_fs) ||
        !build_program(GPU_DRAW, flat_vs, draw_fs) || !build_program(GPU_WARP, flat_vs, warp_fs))
        return false;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glDisable(GL_DITHER);
    shade_tex = make_texture(256, GPU_SHADE_ROWS, GL_RGBA, none, GL_NEAREST, GL_CLAMP_TO_EDGE);
    return true;
}

static void gl_shutdown(void)
{
    int i;
    if (!glDeleteProgram) return;
    for (i = 0; i < GPU_PROGRAMS; i++)
        if (prog[i].id) {
            glDeleteProgram(prog[i].id);
            prog[i].id = 0;
        }
    if (shade_tex) glDeleteTextures(1, &shade_tex);
    if (warp_tex) glDeleteTextures(1, &warp_tex);
    shade_tex = warp_tex = 0;
}

static void gl_end_frame(void) {}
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

const gpu_t gpu_gl = {
    gl_init, gl_shutdown, gl_texture_new, gl_texture_free, gl_max_texture_size, gl_buffer_new, gl_buffer_free,
    gl_begin_frame, gl_view_begin, gl_view_state, gl_warp, gl_overlay, gl_draw_world, gl_draw_alias, gl_draw,
    gl_end_frame, gl_present, gl_read_pixels
};
