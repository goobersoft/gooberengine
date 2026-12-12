/* The header screen (HEADER in the shell, or the "header" button at the
 * bottom of the file tree): the cart's title, author and version, the fields
 * of header.txt that aren't slots.
 *
 *   header
 *   title      [my cave game            ]
 *   author     [goober                  ]
 *   version    [1                       ]
 *
 *   folder     carts/cave
 *   effects    [override] [clear]  crt 40  scan 60 ...
 *
 * Like the settings screen, every change is used at once: each key typed
 * writes that field's line of header.txt (cart_header_set), so there is
 * nothing to save and nothing to lose. Up / Down / Tab pick a field, Left /
 * Right / Home / End move in it, Esc goes back to where you were.
 *
 * "override" writes the effects you have on (settings > effects) into
 * header.txt as the cart's own, all six, so it runs with that look anywhere
 * (postfx_cart); "clear" takes them all out again, so it runs with the
 * player's. Beside them, what the header sets now. */
#include "engine.h"
#include <SDL2/SDL_scancode.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TOP FONT_H
#define BOT (SCREEN_H - FONT_H)
#define ROWS_Y (TOP + 16)
#define ROW_H 18
#define LABEL_X 10
#define CTRL_X 70

enum { H_TITLE, H_AUTHOR, H_VERSION, NFIELDS };
static const char *const keys[NFIELDS] = {"title", "author", "version"};
static const char *const hints[NFIELDS] = {
    "the cart's name in BROWSE, INFO and cart_title() (empty: the folder's)",
    "who made the cart",
    "any text: 1, 1.2, beta ...",
};

static struct {
    int row;
    char text[NFIELDS][128];
    int cur[NFIELDS];           /* the cursor: the character it's before */
    int off[NFIELDS];           /* the first character shown, for a long field */
    int back;                   /* the mode to go back to */
    char status[160];
    int status_color;
    long status_until;
    int fx[NPFX];               /* header.txt's fx_ lines, -1 where it has none */
} H = {.back = MODE_SHELL};

static void status(int color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void status(int color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(H.status, sizeof H.status, fmt, ap);
    va_end(ap);
    H.status_color = color;
    H.status_until = frame_count + 4 * FPS;
    if (opt.headless) printf("[header] %s\n", H.status);
}

static int field_max(int f) {      /* the characters a field holds: the cart's own sizes */
    return f == H_VERSION ? (int)sizeof cart.version - 1 : (int)sizeof cart.title - 1;
}

static const char *cart_field(int f) {
    return f == H_TITLE ? cart.title : f == H_AUTHOR ? cart.author : cart.version;
}

/* the fields as the cart has them; an empty title shows empty, not as the folder's name */
static void read_fields(void) {
    for (int f = 0; f < NFIELDS; f++) {
        const char *v = f == H_TITLE && !strcmp(cart.title, cart.name) ? "" : cart_field(f);
        snprintf(H.text[f], sizeof H.text[f], "%s", v);
        H.cur[f] = (int)strlen(H.text[f]);
        H.off[f] = 0;
    }
}

void header_open(void) {
    if (!cart.loaded) { ui_switch(MODE_HEADER); return; }      /* says "no cart loaded" */
    if (ui_mode != MODE_HEADER) H.back = ui_mode;
    read_fields();
    cart_header_fx(H.fx);
    ui_mode = MODE_HEADER;
}

static void close_screen(void) {
    ui_mode = H.back == MODE_HEADER || H.back == MODE_HELP || H.back == MODE_BROWSE ? MODE_SHELL : H.back;
}

/* the field changed: write its line of header.txt */
static void write_field(int f) {
    char err[512];
    if (!cart_header_set(keys[f], H.text[f], err, sizeof err)) status(COL_RED, "%s", err);
    else status(ui_col(COL_SKY), "%s: %s", keys[f], *H.text[f] ? H.text[f] : f == H_TITLE ? "(the folder's name)" : "(none)");
}

static const char *const fx_short[NPFX] = {"crt", "tint", "sat", "scan", "burn", "bleed"};

/* the effects a header sets, short: "crt 40  scan 60", or "none: the player's" */
static void fx_summary(const int *fx, char *out, size_t n) {
    size_t at = 0;
    out[0] = 0;
    for (int i = 0; i < NPFX && at < n; i++)
        if (fx[i] >= 0) at += (size_t)snprintf(out + at, n - at, "%s%s %d", at ? "  " : "", fx_short[i], fx[i]);
    if (!out[0]) snprintf(out, n, "none: the player's own");
}

/* "override": the player's effects become the cart's */
static void override_fx(void) {
    int fx[NPFX] = {settings.fx_crt, settings.fx_tint, settings.fx_saturation,
                    settings.fx_scanlines, settings.fx_burn, settings.fx_bleed};
    char err[512], sum[128];
    if (!cart_header_set_fx(fx, err, sizeof err)) { status(COL_RED, "%s", err); return; }
    cart_header_fx(H.fx);
    fx_summary(H.fx, sum, sizeof sum);
    status(ui_col(COL_SKY), "effects: yours are the cart's now (%s)", sum);
}

/* "clear": the cart sets no effects; the player's are used */
static void clear_fx(void) {
    char err[512];
    if (!cart_header_set_fx(NULL, err, sizeof err)) { status(COL_RED, "%s", err); return; }
    cart_header_fx(H.fx);
    status(ui_col(COL_SKY), "effects: cleared (the cart runs with the player's own)");
}

static void type_text(const char *t) {
    int f = H.row, n = (int)strlen(H.text[f]);
    bool changed = false;
    for (const char *p = t; *p; p++) {
        unsigned char c = (unsigned char)ui_input_case((unsigned char)*p);
        if (c < 32 || c > 126 || n >= field_max(f)) continue;
        memmove(H.text[f] + H.cur[f] + 1, H.text[f] + H.cur[f], (size_t)(n - H.cur[f] + 1));
        H.text[f][H.cur[f]++] = (char)c;
        n++;
        changed = true;
    }
    if (changed) write_field(f);
}

static void key(const KeyEvent *ev) {
    int f = H.row, n = (int)strlen(H.text[f]);
    bool shift = ev->mod & MOD_SHIFT;
    if ((ev->mod & MOD_CTRL) && !(ev->mod & MOD_ALT)) {
        if (ev->sc == SDL_SCANCODE_R) ui_run_from_editor();
        else if (ev->sc == SDL_SCANCODE_S && !shift) status(ui_col(COL_SKY), "the header is saved as you type");
        return;
    }
    switch (ev->sc) {
        case SDL_SCANCODE_ESCAPE: close_screen(); return;
        case SDL_SCANCODE_UP: H.row = (H.row + NFIELDS - 1) % NFIELDS; return;
        case SDL_SCANCODE_DOWN: case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER:
            H.row = (H.row + 1) % NFIELDS; return;
        case SDL_SCANCODE_TAB: H.row = (H.row + (shift ? NFIELDS - 1 : 1)) % NFIELDS; return;
        case SDL_SCANCODE_LEFT: if (H.cur[f] > 0) H.cur[f]--; return;
        case SDL_SCANCODE_RIGHT: if (H.cur[f] < n) H.cur[f]++; return;
        case SDL_SCANCODE_HOME: H.cur[f] = 0; return;
        case SDL_SCANCODE_END: H.cur[f] = n; return;
        case SDL_SCANCODE_BACKSPACE:
            if (H.cur[f] == 0) return;
            memmove(H.text[f] + H.cur[f] - 1, H.text[f] + H.cur[f], (size_t)(n - H.cur[f] + 1));
            H.cur[f]--;
            write_field(f);
            return;
        case SDL_SCANCODE_DELETE:
            if (H.cur[f] >= n) return;
            memmove(H.text[f] + H.cur[f], H.text[f] + H.cur[f] + 1, (size_t)(n - H.cur[f]));
            write_field(f);
            return;
        default: return;
    }
}

/* ---------------------------------------------------------------- drawing */

static bool inside(int x, int y, int w, int h) {
    return in.mouse_x >= x && in.mouse_x < x + w && in.mouse_y >= y && in.mouse_y < y + h;
}

static int row_y(int row) { return ROWS_Y + row * ROW_H; }

/* the width of the first n characters of s */
static int width_n(const char *s, int n) {
    char buf[160];
    snprintf(buf, sizeof buf, "%.*s", n, s);
    return text_width(buf);
}

static void draw_field(int f, bool click) {
    int y = row_y(f), cy = y + 3;
    bool on = H.row == f;
    if (on) draw_rect(4, y, UI_W - 8, ROW_H - 2, UI_RGB(0, 0, 1), true);
    draw_text(keys[f], LABEL_X, cy, on ? COL_YELLOW : UI_RGB(2, 3, 3));

    int bx = CTRL_X, bw = UI_W - CTRL_X - 10, inner = bw - 6;
    if (inner < FONT_W * 4) inner = FONT_W * 4;
    const char *t = H.text[f];
    /* scroll so the cursor stays inside the box */
    if (H.cur[f] < H.off[f]) H.off[f] = H.cur[f];
    while (H.off[f] < H.cur[f] && width_n(t + H.off[f], H.cur[f] - H.off[f]) > inner - 2) H.off[f]++;
    bool over = inside(bx - 2, cy - 2, bw, FONT_H + 4);
    draw_rect(bx - 2, cy - 2, bw, FONT_H + 4, UI_RGB(0, 0, 0), true);
    draw_rect(bx - 2, cy - 2, bw, FONT_H + 4, on ? COL_YELLOW : over ? UI_RGB(1, 2, 3) : UI_RGB(0, 1, 2), false);
    draw_clip(bx + 1, cy, inner, FONT_H);
    if (*t) draw_text(t + H.off[f], bx + 1, cy, COL_WHITE);
    else if (f == H_TITLE && !on) draw_text(cart.name, bx + 1, cy, UI_RGB(1, 1, 2));    /* what an empty title means */
    if (on && (frame_count / 30) % 2 == 0)
        draw_char(127, bx + 1 + width_n(t + H.off[f], H.cur[f] - H.off[f]), cy, COL_YELLOW);
    draw_clip_reset();
    if (H.off[f] > 0) draw_char('<', bx - 8, cy, COL_YELLOW);

    if (click && inside(4, y, UI_W - 8, ROW_H - 2)) {
        H.row = f;
        if (over) {                       /* the cursor goes to the character clicked */
            int n = (int)strlen(t), c = H.off[f];
            while (c < n && bx + 1 + width_n(t + H.off[f], c - H.off[f] + 1) - FONT_W / 2 <= in.mouse_x) c++;
            H.cur[f] = c;
        }
    }
}

/* a button at *x (moved past it); true if the mouse is over it */
static bool button(const char *t, int *x, int y) {
    int w = text_width(t) + 6;
    bool over = inside(*x - 2, y - 1, w, FONT_H + 2);
    draw_rect(*x - 2, y - 1, w, FONT_H + 2, over ? UI_RGB(1, 2, 3) : UI_RGB(0, 1, 2), true);
    if (over) draw_rect(*x - 3, y - 2, w + 2, FONT_H + 4, COL_YELLOW, false);
    draw_text(t, *x + 1, y, over ? COL_BLACK : UI_RGB(2, 3, 3));
    *x += w + 6;
    return over;
}

static void draw(void) {
    draw_reset();
    draw_cls(COL_BLACK);
    bool click = in.mouse_hit[1];
    draw_text("header", LABEL_X, TOP + 3, COL_WHITE);
    for (int f = 0; f < NFIELDS; f++) draw_field(f, click);

    int y = row_y(NFIELDS) + 6;
    draw_text("folder", LABEL_X, y, UI_RGB(1, 2, 2));
    ui_bar_text(cart.untitled ? "untitled: SAVE name to give it one" : cart.dir, CTRL_X, y, UI_W - 4, UI_RGB(1, 2, 2));

    /* the cart's own effects, and the buttons that set and clear them */
    y += ROW_H;
    draw_text("effects", LABEL_X, y, UI_RGB(2, 3, 3));
    int x = CTRL_X;
    bool over_set = button("override", &x, y), over_clear = button("clear", &x, y);
    if (over_set && click) override_fx();
    if (over_clear && click) clear_fx();
    char sum[128];
    fx_summary(H.fx, sum, sizeof sum);
    ui_bar_text(sum, x, y, UI_W - 4, UI_RGB(1, 2, 2));

    draw_text("type to change: header.txt is written as you go", LABEL_X, y + ROW_H, UI_RGB(1, 2, 2));
    draw_text("up/down/tab: choose   Esc: back", LABEL_X, y + ROW_H + FONT_H, UI_RGB(1, 2, 2));

    ui_draw_tabs();
    draw_rect(0, BOT, UI_W, FONT_H, UI_RGB(0, 1, 2), true);
    if (H.status[0] && frame_count < H.status_until) {
        ui_bar_text(H.status, 3, BOT, STATUS_BAR_END, H.status_color);
        if (ui_status_close(BOT)) H.status[0] = 0;
    } else ui_bar_text(over_set ? "your effects (settings > effects) become the cart's: it runs with this look"
                       : over_clear ? "the cart sets no effects: it runs with the player's own"
                       : hints[H.row], 3, BOT, BAR_END, UI_RGB(2, 3, 3));
}

void header_frame(void) {
    if (!cart.loaded) { ui_mode = MODE_SHELL; return; }
    for (int i = 0; i < in.nevents && ui_mode == MODE_HEADER; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type == EV_TEXT) { if (!(ev->mod & (MOD_CTRL | MOD_ALT))) type_text(ev->text); continue; }
        if (ev->type != EV_KEY) continue;
        if (ui_global_key(ev)) continue;
        key(ev);
    }
    if (ui_mode != MODE_HEADER) return;
    draw();
}
