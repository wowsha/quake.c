/* What the host, the input layer and the user interface share. */
#ifndef HOST_H
#define HOST_H

#include "platform.h"
#include "render.h"
#include "server.h"

#define SAVE_SLOTS 12

typedef enum { DEST_GAME, DEST_CONSOLE, DEST_MENU } keydest_t;

typedef struct {
    keydest_t dest;
    bool quit;
    bool loading;               /* a level is about to load: show the loading sign */
    bool demo_playing;
    double realtime;
    float frametime;
    int width, height;          /* framebuffer */
    const renderer_t *render;
    float fps;
} host_t;

extern host_t host;

bool host_ingame(void);                 /* a single player game is under way */
bool host_can_save(void);
bool host_save_title(int slot, char *out, size_t size);
void host_shutdown_game(void);

/* update.c */
void update_frame(void);
bool update_key(int key);       /* true if the update question took the key */
void update_draw(void);
int update_compare_versions(const char *a, const char *b);

/* touch.c */
void touch_down(int finger, float x, float y);      /* framebuffer pixels */
void touch_move(int finger, float x, float y);
void touch_up(int finger);
void touch_reset(void);
void touch_axes(float *forward, float *side);       /* the movement stick, -1..1 */
void touch_draw(void);
bool touch_active(void);                            /* a touch screen is in use */

/* input.c */
void input_init(void);
void input_key(int key, bool down);
void input_mouse(float dx, float dy);
void input_command(usercmd_t *cmd, float dt);
bool input_held(int key);
void input_clear(void);             /* let go of everything held */
bool input_showscores(void);
void input_default_binds(void);
void input_bind(int key, const char *command);
const char *input_binding(int key);
int input_keys_for(const char *command, int *keys, int max);
void input_unbind_command(const char *command);
const char *input_key_name(int key);
void input_write_binds(FILE *f);

/* console.c */
void con_init(void);
void con_clear(void);
void con_key(int key);
void con_char(int ch);
void con_scroll(int lines);
void con_draw(int visible_height);      /* virtual units */
void con_draw_notify(void);

/* menu.c */
void menu_init(void);
void menu_open(const char *page);
void menu_close(void);
void menu_toggle(void);
void menu_key(int key);
void menu_mouse(int x, int y, bool click);  /* virtual units */
void menu_draw(void);
bool menu_grabbing_key(void);       /* waiting for a key to bind */
bool menu_asking(void);             /* a yes or no question is up */
bool menu_editing_touch(void);      /* the touch controls are being moved around */

/* ui.c: drawing in virtual units, one unit being `ui.scale` pixels */
typedef struct { int scale, width, height; } ui_t;
extern ui_t ui;

void ui_init(void);
void ui_shutdown(void);
void ui_free_textures(void);
void ui_begin(void);
pic_t *ui_pic(const char *name);        /* "gfx/x.lmp" or a lump of gfx.wad; may be NULL */
void ui_draw_pic(int x, int y, const char *name);
void ui_draw_opaque(int x, int y, const char *name);
void ui_draw_char(int x, int y, int ch);
void ui_draw_string(int x, int y, const char *s);
void ui_draw_alt(int x, int y, const char *s);     /* the coloured half of the font */
void ui_fill(int x, int y, int w, int h, int color);
void ui_tile(int x, int y, int w, int h, const char *name);
void ui_stretch(int x, int y, int w, int h, const char *name);
void ui_center_print(const char *text);
void ui_clear_center_print(void);
/* Everything on screen: the view, status bar, messages, console and menu. */
void ui_draw_frame(void);

#endif
