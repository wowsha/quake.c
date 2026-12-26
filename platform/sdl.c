/* Linux, macOS, Windows and anything else SDL2 runs on. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#endif
#include <SDL.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

#include "platform.h"
#if defined(__ANDROID__) && !defined(QUAKEC_GLES)
#define QUAKEC_GLES
#endif
#include "icon.h"

#define MAX_WORKERS 15

#ifdef __APPLE__
#include <SDL_metal.h>
#endif

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static SDL_GLContext context;
#ifdef __APPLE__
static SDL_MetalView metal_view;
static bool metal_vsync;
#endif
static int texture_w, texture_h;
static SDL_AudioDeviceID audio;

static struct {
    SDL_Thread *threads[MAX_WORKERS];
    SDL_sem *start, *done;
    SDL_atomic_t next;
    void (*fn)(int, int, void *);
    void *ctx;
    int count, workers;
    bool quit;
} pool;

/* a wheel notch is a press and release; typed text can be several characters */
static event_t queue[64];
static int queue_head, queue_len;

static void push(event_type_t type, int key, bool down)
{
    event_t *e;
    if (queue_len == 64) return;
    e = &queue[(queue_head + queue_len++) % 64];
    memset(e, 0, sizeof(*e));
    e->type = type;
    e->key = key;
    e->down = down;
}

/* ---- threads -------------------------------------------------------------- */

static void run_jobs(void)
{
    int i;
    while ((i = SDL_AtomicAdd(&pool.next, 1)) < pool.count) pool.fn(i, pool.count, pool.ctx);
}

static int worker(void *unused)
{
    (void)unused;
    for (;;) {
        SDL_SemWait(pool.start);
        if (pool.quit) return 0;
        run_jobs();
        SDL_SemPost(pool.done);
    }
}

static void start_threads(void)
{
    const char *asked = SDL_getenv("QUAKEC_THREADS");
    int n = asked ? SDL_atoi(asked) : SDL_GetCPUCount(), i;
    n = clampi(n, 1, MAX_WORKERS + 1) - 1;      /* this thread works too */
    pool.start = SDL_CreateSemaphore(0);
    pool.done = SDL_CreateSemaphore(0);
    if (!pool.start || !pool.done) return;
    for (i = 0; i < n; i++) {
        pool.threads[i] = SDL_CreateThread(worker, "raster", NULL);
        if (!pool.threads[i]) break;
        pool.workers++;
    }
}

int plat_threads(void) { return pool.workers + 1; }

void plat_parallel(void (*fn)(int, int, void *), void *ctx, int count)
{
    int i;
    pool.fn = fn;
    pool.ctx = ctx;
    pool.count = count;
    SDL_AtomicSet(&pool.next, 0);
    for (i = 0; i < pool.workers; i++) SDL_SemPost(pool.start);
    run_jobs();
    for (i = 0; i < pool.workers; i++) SDL_SemWait(pool.done);
}

/* ---- start and stop ------------------------------------------------------- */

bool plat_init(int argc, char **argv)
{
    SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "system");
#ifdef __ANDROID__
    /* fingers are reported as fingers, and the back button as a key */
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return false;
    }
    start_threads();
    SDL_StartTextInput();
    return true;
}

static void destroy_video(void)
{
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (context) SDL_GL_DeleteContext(context);
#ifdef __APPLE__
    if (metal_view) SDL_Metal_DestroyView(metal_view);
    metal_view = NULL;
#endif
    if (window) SDL_DestroyWindow(window);
    texture = NULL;
    renderer = NULL;
    context = NULL;
    window = NULL;
}

void plat_shutdown(void)
{
    int i;
    pool.quit = true;
    for (i = 0; i < pool.workers; i++) SDL_SemPost(pool.start);
    for (i = 0; i < pool.workers; i++) SDL_WaitThread(pool.threads[i], NULL);
    pool.workers = 0;
    if (audio) SDL_CloseAudioDevice(audio);
    audio = 0;
    destroy_video();
    SDL_Quit();
}

void plat_error_box(const char *text)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, ENGINE_NAME, text, window);
}

/* ---- video ---------------------------------------------------------------- */

bool plat_set_video(int width, int height, bool fullscreen, int video)
{
    bool gl = video == VIDEO_GL;
    Uint32 flags = SDL_WINDOW_RESIZABLE;
    destroy_video();
#ifdef __ANDROID__
    flags |= SDL_WINDOW_FULLSCREEN;
#endif
    if (fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (gl) {
        flags |= SDL_WINDOW_OPENGL;
#ifdef QUAKEC_GLES
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#endif
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    }
#ifdef __APPLE__
    if (video == VIDEO_METAL) flags |= SDL_WINDOW_METAL;
#else
    if (video == VIDEO_METAL) return false;
#endif
    window = SDL_CreateWindow(ENGINE_NAME, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, flags);
    if (!window) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return false;
    }
    SDL_Surface *icon = SDL_CreateRGBSurfaceFrom((void *)icon_pixels, ICON_SIZE, ICON_SIZE, 32, ICON_SIZE * 4,
                                                 0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
    if (icon) {
        SDL_SetWindowIcon(window, icon);
        SDL_FreeSurface(icon);
    }
    SDL_SetWindowMinimumSize(window, 320, 200);
    if (gl) {
        context = SDL_GL_CreateContext(window);
        if (!context) {
            fprintf(stderr, "SDL: %s\n", SDL_GetError());
            destroy_video();
            return false;
        }
#ifdef __APPLE__
    } else if (video == VIDEO_METAL) {
        metal_view = SDL_Metal_CreateView(window);
        if (!metal_view) {
            fprintf(stderr, "SDL: %s\n", SDL_GetError());
            destroy_video();
            return false;
        }
#endif
    } else {
        renderer = SDL_CreateRenderer(window, -1, 0);
        if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        if (!renderer) {
            fprintf(stderr, "SDL: %s\n", SDL_GetError());
            destroy_video();
            return false;
        }
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    }
    return true;
}

void plat_set_vsync(bool on)
{
#ifdef __APPLE__
    metal_vsync = on;
#endif
    if (context) SDL_GL_SetSwapInterval(on ? 1 : 0);
#if SDL_VERSION_ATLEAST(2, 0, 18)
    else if (renderer) SDL_RenderSetVSync(renderer, on ? 1 : 0);
#endif
}

void plat_set_title(const char *title)
{
    if (window) SDL_SetWindowTitle(window, title);
}

void plat_get_size(int *width, int *height)
{
    *width = *height = 0;
#ifdef __APPLE__
    if (metal_view) {
        SDL_Metal_GetDrawableSize(window, width, height);
        return;
    }
#endif
    if (context) SDL_GL_GetDrawableSize(window, width, height);
    else if (renderer) SDL_GetRendererOutputSize(renderer, width, height);
}

void plat_present(const uint32_t *pixels, int width, int height)
{
    if (!renderer) return;
    if (!texture || width != texture_w || height != texture_h) {
        if (texture) SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
        texture_w = width;
        texture_h = height;
        if (!texture) return;
    }
    SDL_UpdateTexture(texture, NULL, pixels, width * 4);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

void *plat_gl_proc(const char *name) { return SDL_GL_GetProcAddress(name); }

void plat_gl_swap(void)
{
#ifdef __ANDROID__
    static bool said;       /* for the test on the emulator */
    if (!said) SDL_Log("quake.c: drawing with OpenGL ES");
    said = true;
#endif
    SDL_GL_SwapWindow(window);
}

void *plat_metal_layer(bool *vsync)
{
#ifdef __APPLE__
    *vsync = metal_vsync;
    return metal_view ? SDL_Metal_GetLayer(metal_view) : NULL;
#else
    return NULL;
#endif
}

/* ---- input ---------------------------------------------------------------- */

static int key_of(const SDL_Keysym *k)
{
    SDL_Keycode c = k->sym;
    if (k->scancode == SDL_SCANCODE_GRAVE) return '`';
    switch (c) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return K_ENTER;
    case SDLK_ESCAPE:
    case SDLK_AC_BACK: return K_ESCAPE;
    case SDLK_BACKSPACE: return K_BACKSPACE;
    case SDLK_TAB: return K_TAB;
    case SDLK_UP: return K_UPARROW;
    case SDLK_DOWN: return K_DOWNARROW;
    case SDLK_LEFT: return K_LEFTARROW;
    case SDLK_RIGHT: return K_RIGHTARROW;
    case SDLK_LSHIFT:
    case SDLK_RSHIFT: return K_SHIFT;
    case SDLK_LCTRL:
    case SDLK_RCTRL: return K_CTRL;
    case SDLK_LALT:
    case SDLK_RALT: return K_ALT;
    case SDLK_F1: return K_F1;
    case SDLK_F2: return K_F2;
    case SDLK_F3: return K_F3;
    case SDLK_F4: return K_F4;
    case SDLK_F5: return K_F5;
    case SDLK_F6: return K_F6;
    case SDLK_F7: return K_F7;
    case SDLK_F8: return K_F8;
    case SDLK_F9: return K_F9;
    case SDLK_F10: return K_F10;
    case SDLK_F11: return K_F11;
    case SDLK_F12: return K_F12;
    case SDLK_INSERT: return K_INS;
    case SDLK_DELETE: return K_DEL;
    case SDLK_PAGEDOWN: return K_PGDN;
    case SDLK_PAGEUP: return K_PGUP;
    case SDLK_HOME: return K_HOME;
    case SDLK_END: return K_END;
    case SDLK_PAUSE: return K_PAUSE;
    case SDLK_KP_PLUS: return '+';
    case SDLK_KP_MINUS: return '-';
    default: return c >= 32 && c < 127 ? (int)c : 0;
    }
}

static void mouse_position(int x, int y)
{
    int ww, wh, fw, fh;
    if (queue_len == 64) return;
    SDL_GetWindowSize(window, &ww, &wh);
    plat_get_size(&fw, &fh);
    push(EV_MOUSEPOS, 0, false);
    queue[(queue_head + queue_len - 1) % 64].x = ww ? x * fw / ww : x;
    queue[(queue_head + queue_len - 1) % 64].y = wh ? y * fh / wh : y;
}

static void touch(event_type_t type, int finger, float x, float y)
{
    if (queue_len == 64) return;
    push(type, finger, false);
    queue[(queue_head + queue_len - 1) % 64].x = (int)x;
    queue[(queue_head + queue_len - 1) % 64].y = (int)y;
}

/* SDL's finger ids are arbitrary; the engine wants small numbers */
static void finger(const SDL_TouchFingerEvent *t)
{
    static SDL_FingerID ids[8];
    static bool down[8];
    int i, w, h;
    for (i = 0; i < 8; i++)
        if (down[i] && ids[i] == t->fingerId) break;
    if (t->type == SDL_FINGERDOWN && i == 8)
        for (i = 0; i < 8 && down[i]; i++) {}
    if (i == 8) return;
    plat_get_size(&w, &h);
    ids[i] = t->fingerId;
    down[i] = t->type != SDL_FINGERUP;
    touch(t->type == SDL_FINGERDOWN ? EV_TOUCHDOWN : t->type == SDL_FINGERUP ? EV_TOUCHUP : EV_TOUCHMOVE, i,
          t->x * (float)w, t->y * (float)h);
}

static void translate(const SDL_Event *e)
{
    static const int buttons[] = { 0, K_MOUSE1, K_MOUSE3, K_MOUSE2, K_MOUSE4, K_MOUSE5 };
    int k;
    /* QUAKEC_TOUCH=1 makes the mouse act as a finger, to try the controls */
    if (SDL_getenv("QUAKEC_TOUCH") && (e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEBUTTONUP ||
                                       (e->type == SDL_MOUSEMOTION && e->motion.state))) {
        int x = e->type == SDL_MOUSEMOTION ? e->motion.x : e->button.x;
        int y = e->type == SDL_MOUSEMOTION ? e->motion.y : e->button.y;
        touch(e->type == SDL_MOUSEBUTTONDOWN ? EV_TOUCHDOWN : e->type == SDL_MOUSEBUTTONUP ? EV_TOUCHUP
                                                             : EV_TOUCHMOVE, 0, (float)x, (float)y);
        return;
    }
    switch (e->type) {
    case SDL_FINGERDOWN:
    case SDL_FINGERMOTION:
    case SDL_FINGERUP: finger(&e->tfinger); break;
    case SDL_APP_WILLENTERBACKGROUND:
        push(EV_FOCUSLOST, 0, false);
        push(EV_SUSPEND, 0, false);
        break;
    case SDL_RENDER_TARGETS_RESET:
    case SDL_RENDER_DEVICE_RESET:       /* Android can throw textures away */
        if (texture) SDL_DestroyTexture(texture);
        texture = NULL;
        break;
    case SDL_QUIT: push(EV_QUIT, 0, false); break;
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        if (e->type == SDL_KEYDOWN && e->key.keysym.sym == SDLK_RETURN && (e->key.keysym.mod & KMOD_ALT)) {
            cvar_setf("vid_fullscreen", cvar_value("vid_fullscreen") ? 0 : 1);
            break;
        }
        if ((k = key_of(&e->key.keysym)) != 0) push(EV_KEY, k, e->type == SDL_KEYDOWN);
        break;
    case SDL_TEXTINPUT:
        for (k = 0; e->text.text[k]; k++)
            if ((unsigned char)e->text.text[k] >= 32 && (unsigned char)e->text.text[k] < 127)
                push(EV_CHAR, e->text.text[k], true);
        break;
    case SDL_MOUSEMOTION:
        if (SDL_GetRelativeMouseMode()) {
            push(EV_MOUSEMOVE, 0, false);
            if (queue_len) {
                queue[(queue_head + queue_len - 1) % 64].dx = (float)e->motion.xrel;
                queue[(queue_head + queue_len - 1) % 64].dy = (float)e->motion.yrel;
            }
        } else {
            mouse_position(e->motion.x, e->motion.y);
        }
        break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        if (e->button.button >= 1 && e->button.button <= 5)
            push(EV_KEY, buttons[e->button.button], e->type == SDL_MOUSEBUTTONDOWN);
        break;
    case SDL_MOUSEWHEEL:
        if (e->wheel.y) {
            k = e->wheel.y > 0 ? K_MWHEELUP : K_MWHEELDOWN;
            push(EV_KEY, k, true);
            push(EV_KEY, k, false);
        }
        break;
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) push(EV_FOCUSLOST, 0, false);
        else if (e->window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e->window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
            push(EV_RESIZE, 0, false);
        break;
    }
}

bool plat_poll(event_t *ev)
{
    SDL_Event e;
    while (queue_len < 32 && SDL_PollEvent(&e)) translate(&e);
    if (!queue_len) return false;
    *ev = queue[queue_head];
    queue_head = (queue_head + 1) % 64;
    queue_len--;
    return true;
}

void plat_mouse_capture(bool on)
{
    SDL_SetRelativeMouseMode(on && !SDL_getenv("QUAKEC_TOUCH") ? SDL_TRUE : SDL_FALSE);
}

/* ---- time, audio and files ------------------------------------------------ */

double plat_time(void)
{
    static Uint64 start;
    if (!start) start = SDL_GetPerformanceCounter();
    return (double)(SDL_GetPerformanceCounter() - start) / (double)SDL_GetPerformanceFrequency();
}

void plat_sleep(int ms) { SDL_Delay((Uint32)ms); }

bool plat_audio_open(int rate)
{
    SDL_AudioSpec want;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
    memset(&want, 0, sizeof(want));
    want.freq = rate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    audio = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (!audio) return false;
    SDL_PauseAudioDevice(audio, 0);
    return true;
}

int plat_audio_queued(void) { return (int)(SDL_GetQueuedAudioSize(audio) / 4); }

void plat_audio_push(const int16_t *samples, int frames) { SDL_QueueAudio(audio, samples, (Uint32)frames * 4); }

bool plat_user_dir(char *out, size_t size)
{
    const char *home = SDL_getenv("QUAKEC_HOME");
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

const char *plat_update_asset(void)
{
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "quake.c-windows-x86_64.zip";
#elif defined(__linux__) && defined(__x86_64__) && !defined(__ANDROID__)
    return "quake.c-linux-x86_64.tar.gz";
#elif defined(__APPLE__) && defined(__aarch64__)
    return "quake.c-macos-arm64.tar.gz";
#else
    return NULL;
#endif
}

bool plat_exe_path(char *out, size_t size)
{
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)size);
    return n > 0 && n < size;
#elif defined(__APPLE__)
    uint32_t n = (uint32_t)size;
    return _NSGetExecutablePath(out, &n) == 0;
#elif defined(__linux__)
    ssize_t n = readlink("/proc/self/exe", out, size - 1);
    if (n <= 0 || (size_t)n >= size - 1) return false;
    out[n] = 0;
    return true;
#else
    return false;
#endif
}

#ifdef _WIN32
static HANDLE child;

bool plat_run_start(const char *const *argv)
{
    char line[4096] = "", program[1400], system_dir[MAX_PATH];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    int i;
    /* file names cannot hold quotes on Windows, so quoting each argument is enough */
    for (i = 0; argv[i]; i++) {
        q_strlcat(line, i ? " \"" : "\"", sizeof(line));
        q_strlcat(line, argv[i], sizeof(line));
        q_strlcat(line, "\"", sizeof(line));
    }
    /* curl and tar are the copies that ship with Windows, not whatever is on the path */
    if (!strchr(argv[0], '/') && !strchr(argv[0], '\\') && GetSystemDirectoryA(system_dir, sizeof(system_dir)))
        snprintf(program, sizeof(program), "%s\\%s.exe", system_dir, argv[0]);
    else
        q_strlcpy(program, argv[0], sizeof(program));
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(program, line, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    child = pi.hProcess;
    return true;
}

int plat_run_poll(void)
{
    DWORD code = 1;
    if (!child) return -1;
    if (WaitForSingleObject(child, 0) == WAIT_TIMEOUT) return 0;
    GetExitCodeProcess(child, &code);
    CloseHandle(child);
    child = NULL;
    return code == 0 ? 1 : -1;
}

bool plat_replace_program(const char *fresh, const char *exe)
{
    char old[1100];
    /* a running program can't be overwritten here, but it can be renamed */
    snprintf(old, sizeof(old), "%s.old", exe);
    DeleteFileA(old);
    if (!MoveFileA(exe, old)) return false;
    if (MoveFileA(fresh, exe)) return true;
    MoveFileA(old, exe);
    return false;
}
#else
static pid_t child = -1;

bool plat_run_start(const char *const *argv)
{
    child = fork();
    if (child == 0) {
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    return child > 0;
}

int plat_run_poll(void)
{
    int status = 0;
    pid_t done;
    if (child <= 0) return -1;
    done = waitpid(child, &status, WNOHANG);
    if (!done) return 0;
    child = -1;
    return done > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 1 : -1;
}

bool plat_replace_program(const char *fresh, const char *exe)
{
    return chmod(fresh, 0755) == 0 && rename(fresh, exe) == 0;
}
#endif

int main(int argc, char **argv)
{
#ifdef __ANDROID__
    /* end the process: Android would otherwise run main again on leftover state */
    exit(quake_main(argc, argv));
#else
    return quake_main(argc, argv);
#endif
}
