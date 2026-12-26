/* The porting interface. Everything the engine needs from an operating system
 * is declared here; a port is one file that implements it (see docs/PORTING.md).
 * platform/sdl.c and platform/headless.c are the two that ship with quake.c. */
#ifndef PLATFORM_H
#define PLATFORM_H

#include "quake.h"

/* Printable keys are their lower-case ASCII code. */
enum {
    K_TAB = 9, K_ENTER = 13, K_ESCAPE = 27, K_SPACE = 32, K_BACKSPACE = 127,
    K_UPARROW = 128, K_DOWNARROW, K_LEFTARROW, K_RIGHTARROW, K_ALT, K_CTRL, K_SHIFT,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12,
    K_INS, K_DEL, K_PGDN, K_PGUP, K_HOME, K_END, K_PAUSE,
    K_MOUSE1, K_MOUSE2, K_MOUSE3, K_MOUSE4, K_MOUSE5, K_MWHEELUP, K_MWHEELDOWN,
    K_COUNT
};

typedef enum {
    EV_KEY,         /* key, down */
    EV_CHAR,        /* key = typed character, for the console */
    EV_MOUSEMOVE,   /* dx, dy while captured */
    EV_MOUSEPOS,    /* x, y in framebuffer pixels while not captured */
    EV_FOCUSLOST,
    EV_RESIZE,
    EV_TOUCHDOWN,   /* key = finger number from 0, x, y in framebuffer pixels */
    EV_TOUCHMOVE,
    EV_TOUCHUP,
    EV_SUSPEND,     /* the system may stop the program without warning from here */
    EV_QUIT
} event_type_t;

typedef struct {
    event_type_t type;
    int key;
    bool down;
    float dx, dy;
    int x, y;
} event_t;

/* The engine. The port's main() simply calls this. */
int quake_main(int argc, char **argv);

bool plat_init(int argc, char **argv);
void plat_shutdown(void);
void plat_error_box(const char *text);      /* may simply do nothing */

/* Creates or changes the window, for the kind of drawing asked for. Returns
 * false if that cannot be had; a port only has to manage VIDEO_SOFT. */
enum {
    VIDEO_SOFT,         /* plat_present */
    VIDEO_GL,           /* an OpenGL 2.1 context, OpenGL ES 3.0 on Android */
    VIDEO_METAL         /* a CAMetalLayer (Apple) */
};
bool plat_set_video(int width, int height, bool fullscreen, int video);
void plat_get_size(int *width, int *height);        /* framebuffer pixels */
/* Wait for the display's refresh when showing a frame. Applies to the current window. */
void plat_set_vsync(bool on);
/* Text for the window's title bar, ASCII. Ports without one can ignore it. */
void plat_set_title(const char *title);
/* Software path: show a 0xAARRGGBB image of the framebuffer's size. */
void plat_present(const uint32_t *pixels, int width, int height);
/* OpenGL path. */
void *plat_gl_proc(const char *name);
void plat_gl_swap(void);
/* Metal path: the CAMetalLayer of the window, and whether to wait for refresh. */
void *plat_metal_layer(bool *vsync);

bool plat_poll(event_t *ev);
void plat_mouse_capture(bool on);

double plat_time(void);             /* seconds, monotonic */
void plat_sleep(int ms);

bool plat_audio_open(int rate);     /* signed 16-bit stereo */
int plat_audio_queued(void);        /* frames still waiting to be played */
void plat_audio_push(const int16_t *samples, int frames);

/* Runs fn(i, count, ctx) for i in [0, count) and returns when all are done.
 * A port without threads may just loop. */
int plat_threads(void);             /* how many are worth using */
void plat_parallel(void (*fn)(int index, int count, void *ctx), void *ctx, int count);

/* Where saves and config go when the game directory should not be written.
 * Returns false to use the game directory itself. */
bool plat_user_dir(char *out, size_t size);
void plat_make_dir(const char *path);

/* Self-update. A port without downloads of its own returns NULL from
 * plat_update_asset() and may leave the rest returning false. */
const char *plat_update_asset(void);        /* the release file for this system */
bool plat_exe_path(char *out, size_t size); /* the running program */
/* Starts a program found on the system (argv ends with NULL, no shell). */
bool plat_run_start(const char *const *argv);
int plat_run_poll(void);                    /* 0 still running, 1 succeeded, -1 failed */
bool plat_replace_program(const char *fresh, const char *exe);

#endif
