/* No window, no sound, no input: the smallest possible port. It is what the
 * tests use (with -frames and -screenshot), and the place to start from when
 * bringing quake.c to a new system. It needs only the C library and a clock. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#else
#include <direct.h>
#include <windows.h>
#endif

#include "platform.h"

static int width = 640, height = 480;

bool plat_init(int argc, char **argv) { return true; }
void plat_shutdown(void) {}
void plat_error_box(const char *text) {}

bool plat_set_video(int w, int h, bool fullscreen, int video)
{
    if (video != VIDEO_SOFT) return false;
    width = w;
    height = h;
    return true;
}

void plat_get_size(int *w, int *h)
{
    *w = width;
    *h = height;
}

void plat_set_vsync(bool on) {}
void plat_set_title(const char *title) {}
const char *plat_update_asset(void) { return NULL; }
bool plat_exe_path(char *out, size_t size) { return false; }
bool plat_run_start(const char *const *argv) { return false; }
int plat_run_poll(void) { return -1; }
bool plat_replace_program(const char *fresh, const char *exe) { return false; }
void plat_present(const uint32_t *pixels, int w, int h) {}
void *plat_gl_proc(const char *name) { return NULL; }
void plat_gl_swap(void) {}
void *plat_metal_layer(bool *vsync) { return NULL; }
bool plat_poll(event_t *ev) { return false; }
void plat_mouse_capture(bool on) {}

double plat_time(void)
{
#ifdef _WIN32
    LARGE_INTEGER now, rate;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&rate);
    return (double)now.QuadPart / (double)rate.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
#endif
}

void plat_sleep(int ms)
{
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec t;
    t.tv_sec = ms / 1000;
    t.tv_nsec = (long)(ms % 1000) * 1000000;
    nanosleep(&t, NULL);
#endif
}

bool plat_audio_open(int rate) { return false; }
int plat_audio_queued(void) { return 0; }
void plat_audio_push(const int16_t *samples, int frames) {}
int plat_threads(void) { return 1; }

void plat_parallel(void (*fn)(int, int, void *), void *ctx, int count)
{
    int i;
    for (i = 0; i < count; i++) fn(i, count, ctx);
}

bool plat_user_dir(char *out, size_t size)
{
    const char *home = getenv("QUAKEC_HOME");
    if (!home || !*home) return false;
    q_strlcpy(out, home, size);
    return true;
}

void plat_make_dir(const char *path)
{
#ifdef _WIN32
    _mkdir(path);
#else
    mkdir(path, 0755);
#endif
}

#ifndef QUAKEC_NO_MAIN      /* the unit tests bring their own */
int main(int argc, char **argv) { return quake_main(argc, argv); }
#endif
