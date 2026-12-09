/* The built-in palette editor.
 *
 *   +------------------------------------+------------------+
 *   | 0  [ ][ ][ ][ ]  ramp 0 .. 255     | the 64 colors    |
 *   | 1  [ ][ ][ ][ ]  ramp              | (2 x 4 by 8)     |
 *   | ...                                |                  |
 *   | 15 [ ][ ][ ][ ]  ramp              | the chosen color |
 *   +------------------------------------+------------------+
 *
 * A palette file holds 16 palettes of 4 colors, each one of the console's
 * 64. Shades 0, 85, 170 and 255 are a palette's 4 colors and the shades
 * between are dithered from the two either side: each palette's ramp shows
 * all 256 shades as a cart would draw them.
 *
 * Click one of a palette's 4 colors to choose it, then a color in the grid
 * (two columns of 4: red 0-1 left, 2-3 right, green down, blue across) to put there (or move with the arrows and set it with Enter on the
 * grid's highlighted color: Shift+arrows move that). The palette chosen is
 * also the one the tile and map editors show tiles in.
 *
 * A cart animates colors by drawing in another palette (pal(p)), not by
 * changing these: lava that flows is four palettes with the same 4 colors,
 * turned one step each. Shift+Ctrl+arrows turn a palette's colors, Ctrl+C /
 * Ctrl+V copy one palette onto another, Del puts one back to the default. */
#include "engine.h"
#include <SDL2/SDL_scancode.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TOP FONT_H
#define BOT (SCREEN_H - FONT_H)
#define ROW_H 13                      /* one palette's row */
#define LIST_Y (TOP + 3)
#define SW_W 16                       /* a palette color's swatch */
#define SW_H 12
#define SW_X 16
#define RAMP_X (SW_X + PAL_COLORS * (SW_W + 1) + 4)
#define CELL 13                       /* the 64 colors' grid */
#define GRID_N 8
#define GRID_W (GRID_N * CELL)
#define GRID_GAP 3                    /* between the grid's two columns of 4 */
#define GRID_WX (GRID_W + GRID_GAP)

/* Color c is r << 4 | g << 2 | b. The grid is two columns 4 colors wide:
 * red 0 and 1 down the left, 2 and 3 down the right, each red a 4 x 4 block
 * of green (down) by blue (across). Cell (x, y) is 0-7 each way. */
static int cell_color(int x, int y) { return ((x / 4) * 2 + y / 4) << 4 | (y % 4) << 2 | x % 4; }
static int color_cx(int c) { return ((c >> 4) / 2) * 4 + (c & 3); }
static int color_cy(int c) { return ((c >> 4) % 2) * 4 + ((c >> 2) & 3); }
static int cell_px(int x) { return x * CELL + (x >= 4 ? GRID_GAP : 0); }
#define MAX_UNDO 64

#define P (cur_pal)

static struct {
    int pal, idx;                     /* the color being edited: palette 0-15, color 0-3 */
    int pick;                         /* the grid's highlighted color (Shift+arrows, Enter) */
    Palette undo[MAX_UNDO], redo[MAX_UNDO];
    int nundo, nredo;
    uint8_t clip[PAL_COLORS];
    bool has_clip;
    char status[128];
    int status_color;
    long status_until;
    const char *hint;
} E;

static void status(int color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void status(int color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(E.status, sizeof E.status, fmt, ap);
    va_end(ap);
    E.status_color = color;
    E.status_until = frame_count + 4 * FPS;
    if (opt.headless) printf("[palette] %s\n", E.status);
}

/* where the grid of 64 colors is: at the right, or under the list if the editor is narrow */
static int grid_x(void) { return UI_W - GRID_WX - 4; }
static int grid_y(void) { return LIST_Y; }
static int ramp_w(void) {
    int w = grid_x() - 6 - RAMP_X;
    return w > 128 ? 128 : w < 8 ? 8 : w;
}

/* ---------------------------------------------------------------- undo */

static void before_change(void) {
    if (E.nundo == MAX_UNDO) { memmove(E.undo, E.undo + 1, sizeof E.undo[0] * (MAX_UNDO - 1)); E.nundo--; }
    E.undo[E.nundo++] = *P;
    E.nredo = 0;
    doc_touch(RES_PAL);
}

static void undo_redo(bool redo) {
    Palette *from = redo ? E.redo : E.undo, *to = redo ? E.undo : E.redo;
    int *nfrom = redo ? &E.nredo : &E.nundo, *nto = redo ? &E.nundo : &E.nredo;
    if (!*nfrom) { status(COL_GREY, "nothing to %s", redo ? "redo" : "undo"); return; }
    if (*nto == MAX_UNDO) { memmove(to, to + 1, sizeof to[0] * (MAX_UNDO - 1)); (*nto)--; }
    to[(*nto)++] = *P;
    *P = from[--*nfrom];
    doc_touch(RES_PAL);
}

/* the tree opened another palette file: its undo history doesn't apply */
void palette_doc_changed(void) { E.nundo = E.nredo = 0; }

/* ---------------------------------------------------------------- commands */

static void choose(int pal, int idx) {
    E.pal = (pal % NPALS + NPALS) % NPALS;
    E.idx = (idx % PAL_COLORS + PAL_COLORS) % PAL_COLORS;
    E.pick = P->c[E.pal][E.idx];
    edit_pal = E.pal;                 /* the tile and map editors show this palette too */
}

static void set_color(int c) {
    if (P->c[E.pal][E.idx] == c) return;
    before_change();
    P->c[E.pal][E.idx] = (uint8_t)c;
    E.pick = c;
}

static void save(void) {
    char err[256];
    Doc *d = doc_active(RES_PAL);
    if (doc_save(d, err, sizeof err)) status(COL_GREEN, "saved palettes/%s.g64", d->name);
    else status(COL_RED, "%s", err);
}

static void turn(int dir) {           /* the palette's colors one place along, round the end */
    before_change();
    uint8_t t[PAL_COLORS];
    for (int k = 0; k < PAL_COLORS; k++) t[(k + dir + PAL_COLORS) % PAL_COLORS] = P->c[E.pal][k];
    memcpy(P->c[E.pal], t, sizeof t);
    status(COL_GREY, "turned palette %d %s", E.pal, dir > 0 ? "right" : "left");
}

static void key(const KeyEvent *ev) {
    int sc = ev->sc;
    bool ctrl = ev->mod & MOD_CTRL, shift = ev->mod & MOD_SHIFT;
    if (ctrl) {
        switch (sc) {
            case SDL_SCANCODE_S: save(); return;
            case SDL_SCANCODE_R: ui_run_from_editor(); return;
            case SDL_SCANCODE_Z: undo_redo(shift); return;
            case SDL_SCANCODE_Y: undo_redo(true); return;
            case SDL_SCANCODE_C:
                memcpy(E.clip, P->c[E.pal], sizeof E.clip);
                E.has_clip = true;
                status(COL_GREY, "copied palette %d", E.pal);
                return;
            case SDL_SCANCODE_V:
                if (!E.has_clip) { status(COL_GREY, "nothing copied yet"); return; }
                before_change();
                memcpy(P->c[E.pal], E.clip, sizeof E.clip);
                status(COL_GREY, "pasted onto palette %d", E.pal);
                return;
            case SDL_SCANCODE_LEFT: if (shift) turn(-1); return;
            case SDL_SCANCODE_RIGHT: if (shift) turn(1); return;
            default: return;
        }
    }
    if (shift) {                      /* the grid's highlighted color */
        int x = color_cx(E.pick), y = color_cy(E.pick);
        switch (sc) {
            case SDL_SCANCODE_LEFT: x = (x + GRID_N - 1) % GRID_N; break;
            case SDL_SCANCODE_RIGHT: x = (x + 1) % GRID_N; break;
            case SDL_SCANCODE_UP: y = (y + GRID_N - 1) % GRID_N; break;
            case SDL_SCANCODE_DOWN: y = (y + 1) % GRID_N; break;
            default: return;
        }
        E.pick = cell_color(x, y);
        return;
    }
    switch (sc) {
        case SDL_SCANCODE_ESCAPE: ui_switch(MODE_SHELL); return;
        case SDL_SCANCODE_LEFT: choose(E.pal, E.idx - 1); return;
        case SDL_SCANCODE_RIGHT: choose(E.pal, E.idx + 1); return;
        case SDL_SCANCODE_UP: choose(E.pal - 1, E.idx); return;
        case SDL_SCANCODE_DOWN: choose(E.pal + 1, E.idx); return;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: set_color(E.pick); return;
        case SDL_SCANCODE_DELETE: case SDL_SCANCODE_BACKSPACE:
            before_change();
            memcpy(P->c[E.pal], default_palette.c[E.pal], sizeof P->c[0]);
            choose(E.pal, E.idx);
            status(COL_GREY, "palette %d is the default one again", E.pal);
            return;
        default: return;
    }
}

/* ---------------------------------------------------------------- mouse */

static bool inside(int x, int y, int w, int h) {
    return in.mouse_x >= x && in.mouse_x < x + w && in.mouse_y >= y && in.mouse_y < y + h;
}

static int row_y(int p) { return LIST_Y + p * ROW_H; }

/* the palette color under the mouse: true and its palette and index */
static bool swatch_at(int *p, int *k) {
    for (*p = 0; *p < NPALS; (*p)++)
        for (*k = 0; *k < PAL_COLORS; (*k)++)
            if (inside(SW_X + *k * (SW_W + 1), row_y(*p), SW_W, SW_H)) return true;
    return false;
}

static int grid_at(void) {            /* the color of the 64 under the mouse, -1 if none */
    int gx = grid_x(), gy = grid_y();
    if (!inside(gx, gy, GRID_WX, GRID_W)) return -1;
    int mx = in.mouse_x - gx;
    if (mx >= 4 * CELL) {                          /* right of the gap, or in it */
        if (mx < 4 * CELL + GRID_GAP) return -1;
        mx -= GRID_GAP;
    }
    return cell_color(mx / CELL, (in.mouse_y - gy) / CELL);
}

static void mouse(void) {
    if (!in.mouse_hit[1] && !in.mouse_hit[2]) return;
    int p, k, c = grid_at();
    if (swatch_at(&p, &k)) { choose(p, k); return; }
    if (c >= 0) { if (in.mouse_hit[1]) set_color(c); else E.pick = c; return; }
    for (p = 0; p < NPALS; p++)                    /* a click on a palette's number or ramp chooses the palette */
        if (inside(0, row_y(p), RAMP_X + ramp_w(), SW_H)) { choose(p, E.idx); return; }
}

/* ---------------------------------------------------------------- drawing */

static void color_name(int c, char *buf, size_t n) {
    snprintf(buf, n, "color %d (r%d g%d b%d)", c, c >> 4, (c >> 2) & 3, c & 3);
}

static void draw(void) {
    draw_reset();
    draw_cls(COL_BLACK);
    E.hint = NULL;
    int rw = ramp_w();
    static char hint[96];
    char buf[96];
    for (int p = 0; p < NPALS; p++) {
        int y = row_y(p);
        bool on = p == E.pal;
        if (on) draw_rect(0, y - 1, RAMP_X + rw + 2, SW_H + 2, UI_RGB(0, 1, 2), true);
        snprintf(buf, sizeof buf, "%d", p);
        draw_text(buf, 2, y + 1, on ? COL_WHITE : UI_RGB(2, 3, 3));
        for (int k = 0; k < PAL_COLORS; k++) {
            int x = SW_X + k * (SW_W + 1);
            draw_rect(x, y, SW_W, SW_H, P->c[p][k], true);
            if (on && k == E.idx) {
                draw_rect(x - 1, y - 1, SW_W + 2, SW_H + 2, COL_WHITE, false);
                draw_rect(x, y, SW_W, SW_H, COL_BLACK, false);
            }
        }
        /* the ramp: shades 0-255 across, dithered as a cart draws them */
        ds.pal = (uint8_t)p;
        for (int i = 0; i < rw; i++) {
            int s = rw > 1 ? i * SHADE_MAX / (rw - 1) : 0;
            draw_shade_rect(RAMP_X + i, y, 1, SW_H, s);
        }
        if (inside(0, y, RAMP_X + rw, SW_H)) {
            int k = (in.mouse_x - SW_X) / (SW_W + 1);
            if (in.mouse_x >= SW_X && k < PAL_COLORS) {
                color_name(P->c[p][k], buf, sizeof buf);
                snprintf(hint, sizeof hint, "palette %d shade %d: %s", p, k * PAL_STEP, buf);
            } else if (in.mouse_x >= RAMP_X) {
                int s = (in.mouse_x - RAMP_X) * SHADE_MAX / (rw > 1 ? rw - 1 : 1);
                snprintf(hint, sizeof hint, "palette %d shade %d", p, s > SHADE_MAX ? SHADE_MAX : s);
            } else snprintf(hint, sizeof hint, "palette %d: pal(%d) draws in it", p, p);
            E.hint = hint;
        }
    }
    ds.pal = (uint8_t)E.pal;

    /* the 64 colors */
    int gx = grid_x(), gy = grid_y();
    for (int h = 0; h < 2; h++)
        draw_rect(gx + cell_px(h * 4) - 2, gy - 2, 4 * CELL + 3, GRID_W + 3, UI_RGB(1, 1, 2), false);
    for (int c = 0; c < NCOLORS; c++) {
        int x = gx + cell_px(color_cx(c)), y = gy + color_cy(c) * CELL;
        draw_rect(x, y, CELL - 1, CELL - 1, c, true);
        bool used = false;                         /* a dot: the chosen palette has it */
        for (int k = 0; k < PAL_COLORS; k++) used |= P->c[E.pal][k] == c;
        if (used) draw_rect(x + CELL / 2 - 2, y + CELL / 2 - 2, 3, 3, color_shade(c) > 120 ? COL_BLACK : COL_WHITE, true);
    }
    int cur = P->c[E.pal][E.idx];
    draw_rect(gx + cell_px(color_cx(cur)) - 1, gy + color_cy(cur) * CELL - 1, CELL + 1, CELL + 1, COL_WHITE, false);
    if (E.pick != cur) draw_rect(gx + cell_px(color_cx(E.pick)) - 1, gy + color_cy(E.pick) * CELL - 1, CELL + 1, CELL + 1, COL_YELLOW, false);
    int hc = grid_at();
    if (hc >= 0) {
        color_name(hc, buf, sizeof buf);
        snprintf(hint, sizeof hint, "%s  click: put it in palette %d at shade %d", buf, E.pal, E.idx * PAL_STEP);
        E.hint = hint;
    }

    /* under the grid: the color being edited, big, and the keys */
    int iy = gy + GRID_W + 4;
    snprintf(buf, sizeof buf, "pal %d shade %d", E.pal, E.idx * PAL_STEP);
    draw_text(buf, gx, iy, UI_RGB(2, 3, 3));
    draw_rect(gx, iy + FONT_H + 1, GRID_WX, 16, cur, true);
    color_name(cur, buf, sizeof buf);
    draw_text(buf, gx, iy + FONT_H + 18, UI_RGB(1, 2, 3));
    static const char *const keys[] = {"arrows: choose", "shift+arrows, enter:", " pick a color", "^shift+</>: turn", "^C ^V del: copy"};
    for (int i = 0; i < 5; i++) {
        int y = iy + FONT_H * (i + 3) + 20;
        if (y + FONT_H <= BOT) draw_text(keys[i], gx, y, UI_RGB(1, 2, 2));
    }

    ui_draw_tabs();
    int by = BOT;
    draw_rect(0, by, UI_W, FONT_H, UI_RGB(0, 1, 2), true);
    Doc *d = doc_active(RES_PAL);
    char info[64];
    snprintf(info, sizeof info, "%s%s", d->name, d->dirty ? "*" : "");
    int x = draw_text(info, 3, by, UI_RGB(2, 3, 3)) + 8;
    if (E.status[0] && frame_count < E.status_until) {
        ui_bar_text(E.status, x, by, STATUS_BAR_END, E.status_color);
        if (ui_status_close(by)) E.status[0] = 0;
    } else if (E.hint) ui_bar_text(E.hint, x, by, BAR_END, UI_RGB(2, 3, 3));
    else ui_bar_text("click a palette's color, then one of the 64", x, by, BAR_END, UI_RGB(1, 2, 2));
}

void palette_frame(void) {
    if (!cart.loaded || !P) { ui_switch(MODE_SHELL); return; }
    if (E.pal != edit_pal) choose(edit_pal, E.idx);     /* the tile editor showed another one */
    for (int i = 0; i < in.nevents && ui_mode == MODE_PALETTE; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type != EV_KEY) continue;
        if (ui_global_key(ev)) continue;
        key(ev);
    }
    if (ui_mode != MODE_PALETTE) return;
    mouse();
    draw();
}
