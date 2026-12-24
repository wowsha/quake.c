/* Math, memory, messages, settings and the command buffer. */
#include "quake.h"
#include <ctype.h>

void angle_vectors(const float *angles, float *forward, float *right, float *up)
{
    float p = angles[PITCH] * (float)(QPI / 180), y = angles[YAW] * (float)(QPI / 180), r = angles[ROLL] * (float)(QPI / 180);
    float sp = sinf(p), cp = cosf(p), sy = sinf(y), cy = cosf(y), sr = sinf(r), cr = cosf(r);
    if (forward) set3(forward, cp * cy, cp * sy, -sp);
    if (right) set3(right, cr * sy - sr * sp * cy, -cr * cy - sr * sp * sy, -sr * cp);
    if (up) set3(up, cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp);
}

/* Wraps to [0, 360) on a 16-bit circle, the precision the game logic expects. */
float angle_mod(float a)
{
    return (360.0f / 65536) * (float)((int)((double)a * (65536 / 360.0)) & 65535);
}

static uint32_t rand_state = 0x5bd1e995;
void seed_random(uint32_t seed) { rand_state = seed ? seed : 1; }
int q_rand(void)
{
    rand_state ^= rand_state << 13;
    rand_state ^= rand_state >> 17;
    rand_state ^= rand_state << 5;
    return (int)((rand_state >> 9) & 0x7fff);
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) sys_error("out of memory (%zu bytes)", n);
    return p;
}

void *xcalloc(size_t count, size_t size)
{
    void *p = calloc(count ? count : 1, size ? size : 1);
    if (!p) sys_error("out of memory (%zu x %zu bytes)", count, size);
    return p;
}

void *xrealloc(void *old, size_t n)
{
    void *p = realloc(old, n ? n : 1);
    if (!p) sys_error("out of memory (%zu bytes)", n);
    return p;
}

char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    return (char *)memcpy(xmalloc(n), s, n);
}

void q_strlcpy(char *dst, const char *src, size_t size)
{
    size_t n;
    if (!size) return;
    n = strlen(src);
    if (n >= size) n = size - 1;
    memmove(dst, src, n);
    dst[n] = 0;
}

void q_strlcat(char *dst, const char *src, size_t size)
{
    size_t n = strlen(dst);
    if (n < size) q_strlcpy(dst + n, src, size - n);
}

int q_strcasecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
}

/* ---- messages ------------------------------------------------------------- */

static uint8_t *msg_reserve(msg_t *m, int n)
{
    if (m->len + n > m->cap) {
        m->cap = (m->len + n) * 2 + 256;
        m->data = xrealloc(m->data, (size_t)m->cap);
    }
    m->len += n;
    return m->data + m->len - n;
}

void msg_clear(msg_t *m) { m->len = 0; m->pos = 0; m->bad = false; }
void msg_free(msg_t *m) { free(m->data); memset(m, 0, sizeof(*m)); }
void msg_data(msg_t *m, const void *p, int n) { if (n > 0) memcpy(msg_reserve(m, n), p, (size_t)n); }
void msg_byte(msg_t *m, int v) { *msg_reserve(m, 1) = (uint8_t)v; }
void msg_short(msg_t *m, int v)
{
    uint8_t *p = msg_reserve(m, 2);
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
void msg_long(msg_t *m, int v)
{
    uint8_t *p = msg_reserve(m, 4);
    int i;
    for (i = 0; i < 4; i++) p[i] = (uint8_t)((uint32_t)v >> (8 * i));
}
void msg_float(msg_t *m, float v)
{
    union { float f; int32_t i; } u;
    u.f = v;
    msg_long(m, u.i);
}
void msg_string(msg_t *m, const char *s) { msg_data(m, s, (int)strlen(s) + 1); }
/* World coordinates travel in eighths of a unit, angles in 1/256ths of a turn. */
void msg_coord(msg_t *m, float v) { msg_short(m, (int)(v * 8)); }
void msg_angle(msg_t *m, float v) { msg_byte(m, ((int)v * 256) / 360); }

static const uint8_t *msg_take(msg_t *m, int n)
{
    static const uint8_t zero[4];
    if (m->pos + n > m->len) {
        m->bad = true;
        m->pos = m->len;
        return zero;
    }
    m->pos += n;
    return m->data + m->pos - n;
}

int msg_read_u8(msg_t *m) { return *msg_take(m, 1); }
int msg_read_i8(msg_t *m) { return (int8_t)*msg_take(m, 1); }
int msg_read_i16(msg_t *m) { return get_i16(msg_take(m, 2)); }
int msg_read_i32(msg_t *m) { return get_i32(msg_take(m, 4)); }
float msg_read_float(msg_t *m) { return get_f32(msg_take(m, 4)); }
float msg_read_coord(msg_t *m) { return (float)msg_read_i16(m) / 8.0f; }
float msg_read_angle(msg_t *m) { return (float)msg_read_i8(m) * (360.0f / 256); }
void msg_read_coords(msg_t *m, float *out)
{
    int i;
    for (i = 0; i < 3; i++) out[i] = msg_read_coord(m);
}

const char *msg_read_string(msg_t *m)
{
    const char *s = (const char *)m->data + m->pos;
    const void *end = m->pos < m->len ? memchr(s, 0, (size_t)(m->len - m->pos)) : NULL;
    if (!end) {
        m->bad = true;
        m->pos = m->len;
        return "";
    }
    m->pos += (int)((const char *)end - s) + 1;
    return s;
}

/* ---- settings ------------------------------------------------------------- */

static cvar_t *cvars;

cvar_t *cvar_find(const char *name)
{
    cvar_t *v;
    for (v = cvars; v; v = v->next)
        if (!q_strcasecmp(v->name, name)) return v;
    return NULL;
}

cvar_t *cvar_get(const char *name, const char *initial, bool saved)
{
    cvar_t *v = cvar_find(name), **at;
    if (v) return v;
    v = xcalloc(1, sizeof(*v));
    q_strlcpy(v->name, name, sizeof(v->name));
    v->string = xstrdup(initial);
    v->initial = xstrdup(initial);
    v->value = (float)atof(initial);
    v->saved = saved;
    for (at = &cvars; *at && strcmp((*at)->name, name) < 0; at = &(*at)->next) {}
    v->next = *at;
    *at = v;
    return v;
}

float cvar_value(const char *name)
{
    cvar_t *v = cvar_find(name);
    return v ? v->value : 0;
}

const char *cvar_string(const char *name)
{
    cvar_t *v = cvar_find(name);
    return v ? v->string : "";
}

void cvar_set(const char *name, const char *value)
{
    cvar_t *v = cvar_find(name);
    char *copy;
    if (!v) return;
    copy = xstrdup(value);
    free(v->string);
    v->string = copy;
    v->value = (float)atof(copy);
}

void cvar_setf(const char *name, float value)
{
    char text[32];
    char *dot;
    snprintf(text, sizeof(text), "%.4f", value);
    dot = strchr(text, '.');
    if (dot) {
        char *end = text + strlen(text);
        while (end > dot && (end[-1] == '0' || end[-1] == '.')) {
            bool was_dot = end[-1] == '.';
            *--end = 0;
            if (was_dot) break;
        }
    }
    cvar_set(name, text);
}

void cvar_reset_saved(void)
{
    cvar_t *v;
    for (v = cvars; v; v = v->next)
        if (v->saved) cvar_set(v->name, v->initial);
}

void cvar_write(FILE *f)
{
    cvar_t *v;
    for (v = cvars; v; v = v->next)
        if (v->saved && strcmp(v->string, v->initial)) fprintf(f, "%s \"%s\"\n", v->name, v->string);
}

/* ---- commands ------------------------------------------------------------- */

#define MAX_ARGS 80

typedef struct command_s {
    char name[32];
    cmd_fn fn;
    struct command_s *next;
} command_t;

typedef struct alias_s {
    char name[32];
    char *body;
    struct alias_s *next;
} alias_t;

static command_t *commands;
static alias_t *aliases;
static char *queue;
static size_t queue_len, queue_cap;
static bool waiting;

static command_t *cmd_find(const char *name)
{
    command_t *c;
    for (c = commands; c; c = c->next)
        if (!q_strcasecmp(c->name, name)) return c;
    return NULL;
}

void cmd_add(const char *name, cmd_fn fn)
{
    command_t *c = cmd_find(name);
    if (!c) {
        c = xcalloc(1, sizeof(*c));
        q_strlcpy(c->name, name, sizeof(c->name));
        c->next = commands;
        commands = c;
    }
    c->fn = fn;
}

static void queue_put(const char *text, size_t at)
{
    size_t n = strlen(text);
    if (queue_len + n + 1 > queue_cap) {
        queue_cap = (queue_len + n) * 2 + 1024;
        queue = xrealloc(queue, queue_cap);
    }
    memmove(queue + at + n, queue + at, queue_len - at);
    memcpy(queue + at, text, n);
    queue_len += n;
    queue[queue_len] = 0;
}

void cbuf_add(const char *text) { queue_put(text, queue_len); }
void cbuf_insert(const char *text)
{
    queue_put("\n", 0);
    queue_put(text, 0);
}
void cbuf_clear(void)
{
    queue_len = 0;
    if (queue) queue[0] = 0;
    waiting = false;
}

/* Splits on whitespace, honouring "quoted strings" and // comments. */
static int tokenize(const char *line, char *store, char **argv)
{
    int argc = 0;
    while (*line && argc < MAX_ARGS) {
        if ((unsigned char)*line <= 32) {
            line++;
        } else if (line[0] == '/' && line[1] == '/') {
            break;
        } else {
            argv[argc++] = store;
            if (*line == '"') {
                for (line++; *line && *line != '"';) *store++ = *line++;
                if (*line) line++;
            } else {
                *store++ = *line++;
                while ((unsigned char)*line > 32 && *line != '"') *store++ = *line++;
            }
            *store++ = 0;
        }
    }
    return argc;
}

void cmd_run(const char *line)
{
    size_t n = strlen(line);
    char *store = xmalloc(n * 2 + 2);
    char *argv[MAX_ARGS];
    int argc = tokenize(line, store, argv);
    command_t *c;
    alias_t *a;
    cvar_t *v;

    if (argc) {
        if ((c = cmd_find(argv[0])) != NULL) {
            c->fn(argc, argv);
        } else {
            for (a = aliases; a && q_strcasecmp(a->name, argv[0]); a = a->next) {}
            if (a) {
                cbuf_insert(a->body);
            } else if ((v = cvar_find(argv[0])) != NULL) {
                if (argc == 1) con_printf("\"%s\" is \"%s\"\n", v->name, v->string);
                else cvar_set(v->name, argv[1]);
            } else {
                con_printf("Unknown command \"%s\"\n", argv[0]);
            }
        }
    }
    free(store);
}

void cbuf_flush(void)
{
    int guard;
    for (guard = 0; queue_len; guard++) {
        size_t i;
        bool quoted = false, comment = false;
        char *line;
        if (guard > 20000) {
            cbuf_clear();
            con_printf("Command buffer overflow: an alias or config probably calls itself.\n");
            return;
        }
        for (i = 0; i < queue_len; i++) {
            char ch = queue[i];
            if (ch == '\n' || ch == '\r') break;
            if (comment) continue;
            if (ch == '"') quoted = !quoted;
            else if (!quoted && ch == ';') break;
            else if (!quoted && ch == '/' && queue[i + 1] == '/') comment = true;
        }
        line = xmalloc(i + 1);
        memcpy(line, queue, i);
        line[i] = 0;
        if (i < queue_len) i++;
        memmove(queue, queue + i, queue_len - i + 1);
        queue_len -= i;
        cmd_run(line);
        free(line);
        if (waiting) {
            waiting = false;
            return;
        }
    }
}

static void cmd_wait(int argc, char **argv)
{
    (void)argc; (void)argv;
    waiting = true;
}

static void cmd_echo(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++) con_printf("%s ", argv[i]);
    con_printf("\n");
}

static void cmd_alias(int argc, char **argv)
{
    alias_t *a;
    char body[1024] = "";
    int i;
    if (argc < 2) {
        for (a = aliases; a; a = a->next) con_printf("%s: %s", a->name, a->body);
        return;
    }
    for (i = 2; i < argc; i++) {
        q_strlcat(body, argv[i], sizeof(body));
        if (i + 1 < argc) q_strlcat(body, " ", sizeof(body));
    }
    q_strlcat(body, "\n", sizeof(body));
    for (a = aliases; a && q_strcasecmp(a->name, argv[1]); a = a->next) {}
    if (!a) {
        a = xcalloc(1, sizeof(*a));
        q_strlcpy(a->name, argv[1], sizeof(a->name));
        a->next = aliases;
        aliases = a;
    } else {
        free(a->body);
    }
    a->body = xstrdup(body);
}

static void cmd_cmdlist(int argc, char **argv)
{
    command_t *c;
    (void)argc; (void)argv;
    for (c = commands; c; c = c->next) con_printf("%s  ", c->name);
    con_printf("\n");
}

static void cmd_cvarlist(int argc, char **argv)
{
    cvar_t *v;
    (void)argc; (void)argv;
    for (v = cvars; v; v = v->next) con_printf("%s \"%s\"\n", v->name, v->string);
}

typedef struct {
    const char *prefix;
    char *common;
    size_t size;
    int count;
    bool list;
} completion_t;

static void consider(completion_t *c, const char *name)
{
    size_t n = strlen(c->prefix), i;
    if (name[0] == '+' || name[0] == '-') return;
    for (i = 0; i < n; i++)
        if (tolower((unsigned char)name[i]) != tolower((unsigned char)c->prefix[i])) return;
    if (c->list) con_printf("%s  ", name);
    if (!c->count++) {
        q_strlcpy(c->common, name, c->size);
    } else {
        for (i = 0; c->common[i] && c->common[i] == name[i]; i++) {}
        c->common[i] = 0;
    }
}

int cmd_complete(const char *prefix, char *common, size_t common_size, bool list)
{
    completion_t c = { prefix, common, common_size, 0, list };
    command_t *cm;
    cvar_t *v;
    alias_t *a;
    common[0] = 0;
    if (!*prefix) return 0;
    for (cm = commands; cm; cm = cm->next) consider(&c, cm->name);
    for (v = cvars; v; v = v->next) consider(&c, v->name);
    for (a = aliases; a; a = a->next) consider(&c, a->name);
    if (list) con_printf("\n");
    return c.count;
}

void cmd_init(void)
{
    cmd_add("wait", cmd_wait);
    cmd_add("echo", cmd_echo);
    cmd_add("alias", cmd_alias);
    cmd_add("cmdlist", cmd_cmdlist);
    cmd_add("cvarlist", cmd_cvarlist);
}
