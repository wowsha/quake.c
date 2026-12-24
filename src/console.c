/* The drop-down console and the notify lines at the top of the screen. */
#include <ctype.h>
#include "host.h"

#define CON_LINES 1000
#define CON_WIDTH 256
#define NOTIFY_LINES 4
#define NOTIFY_TIME 3.0
#define HISTORY 32

static char lines[CON_LINES][CON_WIDTH];
static double times[CON_LINES];
static int current, total = 1, scroll;
static char input[CON_WIDTH];
static char history[HISTORY][CON_WIDTH];
static int history_len, history_at;

static void new_line(void)
{
    current = (current + 1) % CON_LINES;
    lines[current][0] = 0;
    times[current] = 0;
    if (total < CON_LINES) total++;
}

static void add_text(const char *s)
{
    bool tint = *s == 1 || *s == 2;
    if (tint) s++;
    for (; *s; s++) {
        size_t n;
        if (*s == '\n') {
            new_line();
            continue;
        }
        if (*s == '\r') continue;
        n = strlen(lines[current]);
        if (n >= CON_WIDTH - 1) {
            new_line();
            n = 0;
        }
        lines[current][n] = tint ? (char)((unsigned char)*s | 128) : *s;
        lines[current][n + 1] = 0;
        times[current] = host.realtime;
    }
}

/* also goes to the terminal, with the coloured character set folded to plain */
static void terminal(const char *s)
{
    for (; *s; s++) {
        int c = (unsigned char)*s & 127;
        if (c >= 32 || c == '\n' || c == '\t') putchar(c);
    }
    fflush(stdout);
}

static void vprint(const char *fmt, va_list ap)
{
    char text[4096];
    vsnprintf(text, sizeof(text), fmt, ap);
    add_text(text);
    terminal(text);
}

void con_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprint(fmt, ap);
    va_end(ap);
}

void con_dprintf(const char *fmt, ...)
{
    va_list ap;
    if (!cvar_value("developer")) return;
    va_start(ap, fmt);
    vprint(fmt, ap);
    va_end(ap);
}

void con_clear(void)
{
    memset(lines, 0, sizeof(lines));
    memset(times, 0, sizeof(times));
    current = scroll = 0;
    total = 1;
}

static void cmd_clear(int argc, char **argv) { con_clear(); }

void con_init(void) { cmd_add("clear", cmd_clear); }

void con_scroll(int n)
{
    scroll = clampi(scroll + n, 0, total > 1 ? total - 1 : 0);
}

void con_char(int ch)
{
    size_t n = strlen(input);
    if (ch < 32 || ch > 126 || ch == '`' || ch == '~' || n >= sizeof(input) - 2) return;
    input[n] = (char)ch;
    input[n + 1] = 0;
}

static void complete(void)
{
    char common[128], *word = strrchr(input, ' ');
    int count;
    word = word ? word + 1 : input;
    count = cmd_complete(word, common, sizeof(common), false);
    if (!count) return;
    if (count > 1 && strlen(common) <= strlen(word)) {
        cmd_complete(word, common, sizeof(common), true);
        return;
    }
    q_strlcpy(word, common, sizeof(input) - (size_t)(word - input));
    if (count == 1) q_strlcat(input, " ", sizeof(input));
}

void con_key(int key)
{
    size_t n = strlen(input);
    switch (key) {
    case K_ENTER:
        con_printf("]%s\n", input);
        if (*input) {
            if (history_len == HISTORY) {
                memmove(history, history + 1, sizeof(history[0]) * (HISTORY - 1));
                history_len--;
            }
            q_strlcpy(history[history_len++], input, sizeof(history[0]));
            cbuf_add(input);
            cbuf_add("\n");
        }
        history_at = history_len;
        input[0] = 0;
        scroll = 0;
        break;
    case K_BACKSPACE:
        if (n) input[n - 1] = 0;
        break;
    case K_TAB: complete(); break;
    case K_UPARROW:
        if (history_at > 0) q_strlcpy(input, history[--history_at], sizeof(input));
        break;
    case K_DOWNARROW:
        if (history_at < history_len) history_at++;
        q_strlcpy(input, history_at < history_len ? history[history_at] : "", sizeof(input));
        break;
    case K_PGUP:
    case K_MWHEELUP: con_scroll(2); break;
    case K_PGDN:
    case K_MWHEELDOWN: con_scroll(-2); break;
    case K_HOME: con_scroll(CON_LINES); break;
    case K_END: scroll = 0; break;
    }
}

void con_draw(int visible)
{
    char version[64], shown[CON_WIDTH + 2];
    int columns = ui.width / 8 - 2, y, i, n;
    pic_t *back = ui_pic("gfx/conback.lmp");
    if (columns < 8) columns = 8;
    if (columns > CON_WIDTH - 1) columns = CON_WIDTH - 1;
    if (back) ui_stretch(0, visible - ui.height, ui.width, ui.height, "gfx/conback.lmp");
    else ui_fill(0, 0, ui.width, visible, 0);
    snprintf(version, sizeof(version), "%s %s", ENGINE_NAME, ENGINE_VERSION);
    ui_draw_alt(ui.width - (int)strlen(version) * 8 - 8, visible - 10, version);

    snprintf(shown, sizeof(shown), "]%s", input);
    n = (int)strlen(shown);
    ui_draw_string(8, visible - 22, shown + (n >= columns ? n - columns + 1 : 0));
    if ((int)(host.realtime * 4) & 1) ui_draw_char(8 + (n < columns ? n : columns - 1) * 8, visible - 22, 11);

    y = visible - 30;
    if (scroll) {
        for (i = 0; i < columns; i += 4) ui_draw_char(8 + i * 8, y, '^');
        y -= 8;
    }
    /* newest at the bottom; long lines wrap upwards */
    for (i = scroll; i < total && y > -8; i++) {
        const char *line = lines[(current - i + CON_LINES) % CON_LINES];
        int len = (int)strlen(line), rows, r, c;
        if (!len && i == 0) continue;       /* the line being written */
        rows = len ? (len + columns - 1) / columns : 1;
        for (r = rows - 1; r >= 0 && y > -8; r--, y -= 8)
            for (c = 0; c < columns && r * columns + c < len; c++)
                ui_draw_char(8 + c * 8, y, (unsigned char)line[r * columns + c]);
    }
}

void con_draw_notify(void)
{
    int shown[NOTIFY_LINES], n = 0, i;
    int y = (int)cvar_value("showfps") == 1 ? 12 : 0;       /* below the frame counter */
    for (i = 0; i < total && n < NOTIFY_LINES && i < 16; i++) {
        int at = (current - i + CON_LINES) % CON_LINES;
        if (!lines[at][0]) continue;
        if (host.realtime - times[at] > NOTIFY_TIME) break;
        shown[n++] = at;
    }
    while (n--) {
        ui_draw_string(8, y, lines[shown[n]]);
        y += 8;
    }
}
