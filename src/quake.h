/* quake.c - a portable, from-scratch Quake-compatible engine. MIT licence.
 * Shared types and the interfaces between subsystems. The core is plain C99:
 * everything that touches the operating system goes through platform.h. */
#ifndef QUAKE_H
#define QUAKE_H

#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ENGINE_NAME "quake.c"
#ifndef ENGINE_VERSION
#define ENGINE_VERSION "0.1.0-alpha"
#endif

#if defined(__GNUC__)
#define PRINTF_LIKE(a, b) __attribute__((format(printf, a, b)))
#define NORETURN __attribute__((noreturn))
#elif defined(_MSC_VER)
#define PRINTF_LIKE(a, b)
#define NORETURN __declspec(noreturn)
#else
#define PRINTF_LIKE(a, b)
#define NORETURN
#endif

/* promises the compiler two pointers never overlap, so inner loops can be tightened */
#if defined(__GNUC__) || defined(_MSC_VER)
#define QRESTRICT __restrict
#else
#define QRESTRICT
#endif

/* Lit pixels are stored as `row << 8 | palette index`. Rows 0..63 run from twice
 * the texture's brightness down to black; the last row is for unlit pixels. */
#define R_UNLIT_ROW 64
#define R_SHADE_ROWS 65
#define R_TABLE_ROWS (R_SHADE_ROWS * 2)     /* the second half is the darkened copy */
#define R_UNLIT (R_UNLIT_ROW << 8)

#define COUNTOF(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define QPI 3.14159265358979323846

/* ---- math ----------------------------------------------------------------- */

typedef float vec3[3];
enum { PITCH, YAW, ROLL };

static inline float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline void set3(float *o, float x, float y, float z) { o[0] = x; o[1] = y; o[2] = z; }
static inline void copy3(float *o, const float *v) { o[0] = v[0]; o[1] = v[1]; o[2] = v[2]; }
static inline void add3(float *o, const float *a, const float *b) { set3(o, a[0] + b[0], a[1] + b[1], a[2] + b[2]); }
static inline void sub3(float *o, const float *a, const float *b) { set3(o, a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
static inline void ma3(float *o, const float *a, float s, const float *b) { set3(o, a[0] + s * b[0], a[1] + s * b[1], a[2] + s * b[2]); }
static inline float len3(const float *v) { return sqrtf(dot3(v, v)); }
static inline float norm3(float *v)
{
    float l = len3(v);
    if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; }
    return l;
}
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
void angle_vectors(const float *angles, float *forward, float *right, float *up);
float angle_mod(float a);

/* 15-bit random numbers, 0..32767 */
void seed_random(uint32_t seed);
int q_rand(void);
static inline float q_random(void) { return (float)q_rand() / 32767.0f; }

/* ---- memory, strings and errors ------------------------------------------ */

void *xmalloc(size_t n);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
void q_strlcpy(char *dst, const char *src, size_t size);
void q_strlcat(char *dst, const char *src, size_t size);
int q_strcasecmp(const char *a, const char *b);

/* Abandons the current frame and level but keeps the program running. */
NORETURN void host_error(const char *fmt, ...) PRINTF_LIKE(1, 2);
/* Unrecoverable. */
NORETURN void sys_error(const char *fmt, ...) PRINTF_LIKE(1, 2);
void con_printf(const char *fmt, ...) PRINTF_LIKE(1, 2);
void con_dprintf(const char *fmt, ...) PRINTF_LIKE(1, 2);

/* ---- little-endian data --------------------------------------------------- */

static inline uint16_t get_u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline int16_t get_i16(const uint8_t *p) { return (int16_t)get_u16(p); }
static inline uint32_t get_u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline int32_t get_i32(const uint8_t *p) { return (int32_t)get_u32(p); }
static inline float get_f32(const uint8_t *p)
{
    union { uint32_t u; float f; } v;
    v.u = get_u32(p);
    return v.f;
}

/* A growable message buffer, written by the server and read by the client. */
typedef struct {
    uint8_t *data;
    int len, cap;
    int pos;        /* read position */
    bool bad;       /* read past the end */
} msg_t;

void msg_clear(msg_t *m);
void msg_free(msg_t *m);
void msg_data(msg_t *m, const void *p, int n);
void msg_byte(msg_t *m, int v);
void msg_short(msg_t *m, int v);
void msg_long(msg_t *m, int v);
void msg_float(msg_t *m, float v);
void msg_string(msg_t *m, const char *s);
void msg_coord(msg_t *m, float v);
void msg_angle(msg_t *m, float v);
int msg_read_u8(msg_t *m);
int msg_read_i8(msg_t *m);
int msg_read_i16(msg_t *m);
int msg_read_i32(msg_t *m);
float msg_read_float(msg_t *m);
const char *msg_read_string(msg_t *m);
float msg_read_coord(msg_t *m);
float msg_read_angle(msg_t *m);
void msg_read_coords(msg_t *m, float *out);

/* ---- settings and commands ------------------------------------------------ */

typedef struct cvar_s {
    char name[32];
    char *string;
    char *initial;
    float value;
    bool saved;             /* written to config.cfg */
    struct cvar_s *next;
} cvar_t;

cvar_t *cvar_get(const char *name, const char *initial, bool saved);
cvar_t *cvar_find(const char *name);
float cvar_value(const char *name);
const char *cvar_string(const char *name);
void cvar_set(const char *name, const char *value);
void cvar_setf(const char *name, float value);
void cvar_reset_saved(void);
void cvar_write(FILE *f);

typedef void (*cmd_fn)(int argc, char **argv);
void cmd_add(const char *name, cmd_fn fn);
void cbuf_add(const char *text);       /* append */
void cbuf_insert(const char *text);    /* run before what is already queued */
void cbuf_clear(void);
void cbuf_flush(void);                 /* stops early at each `wait` */
void cmd_run(const char *line);
void cmd_init(void);
/* Tab completion: returns the number of matches and the longest common prefix. */
int cmd_complete(const char *prefix, char *common, size_t common_size, bool list);

/* ---- files ---------------------------------------------------------------- */

void fs_add_game_dir(const char *dir);
void fs_shutdown(void);
bool fs_exists(const char *name);
/* The whole file, NUL-terminated for convenience. The caller frees it. */
uint8_t *fs_load(const char *name, int *size);
/* Calls `fn` once for every file in the archives under prefix with suffix. */
void fs_list(const char *prefix, const char *suffix, void (*fn)(const char *name, void *ctx), void *ctx);
void fs_print_path(void);
const char *fs_write_dir(void);
void fs_set_write_dir(const char *dir);

/* ---- sound ---------------------------------------------------------------- */

void snd_init(int rate);
void snd_shutdown(void);
void snd_stop_all(void);
void snd_start(int ent, int channel, const char *name, const float *origin, float volume, float attenuation);
void snd_stop(int ent, int channel);
void snd_local(const char *name);
void snd_static(const char *name, const float *origin, float volume, float attenuation);
void snd_listener(const float *origin, const float *right, const uint8_t *ambient, float dt, int view_entity);
/* Writes `frames` stereo frames of signed 16-bit audio. */
void snd_mix(int16_t *out, int frames);

#endif
