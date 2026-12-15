/* The built-in fonts, drawn as pictures in media/fonts and built in as
 * font_pngs.c (the Makefile makes it with xxd, like the window icon):
 *
 *   system.png   sys_font, 6 x 10: the shell's and editors' letters, and a
 *                cart's until it has fonts/font-0.g64 of its own. Its size
 *                is fixed (FONT_W x FONT_H): the screen's text grid is built on it
 *   tiny.png, small.png, large.png, huge.png   the code editor's other fonts
 *                (code_font_*; large is also the bold UI font). Any cell
 *                size from 4 x 4 to 20 x 20
 *
 * Each picture is EXPORT FONT's layout: the 70 glyphs font_shown lists
 * (characters 32-127 with one case of letters), 16 to a row, each a cell of
 * the font's size, so a cell is the picture's width / 16 by its height / 5.
 * A pixel is lit if it is mostly opaque and light; everything else is blank.
 * So a font drawn in the font editor and exported drops straight in.
 *
 * GooberEngine keeps case out of text: every font is drawn with one case of
 * letters (UI_CASE, engine.h), the glyphs at a-z. font_init copies them to
 * A-Z too. */
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const unsigned char font_png_system[], font_png_tiny[], font_png_small[], font_png_large[], font_png_huge[];
extern const size_t font_png_system_len, font_png_tiny_len, font_png_small_len, font_png_large_len, font_png_huge_len;

Font sys_font, code_font_tiny, code_font_small, code_font_large, code_font_huge;

int ui_fold_case(int ch) {
    if (UI_CASE == 'a' && ch >= 'A' && ch <= 'Z') return ch + 32;
    if (UI_CASE == 'A' && ch >= 'a' && ch <= 'z') return ch - 32;
    return ch;
}

/* One font from its picture; a built-in one that won't decode is a broken
 * build, so this says which and stops rather than drawing nothing. */
static void font_from_png(Font *f, const unsigned char *png, size_t n, const char *name) {
    enum { COLS = 16, ROWS = (FONT_SHOWN + COLS - 1) / COLS };
    char err[160];
    int w, h;
    uint8_t *rgba = png_decode_rgba(png, n, name, &w, &h, err, sizeof err);
    if (!rgba) { fprintf(stderr, "font %s: %s\n", name, err); exit(1); }
    int cw = w / COLS, ch = h / ROWS;
    if (w % COLS || h % ROWS || cw < FONT_MIN || cw > FONT_MAX || ch < FONT_MIN || ch > FONT_MAX) {
        fprintf(stderr, "font %s: %d x %d isn't 16 x 5 cells of 4 x 4 to 20 x 20\n", name, w, h);
        exit(1);
    }
    memset(f, 0, sizeof *f);
    f->w = (uint8_t)cw;
    f->h = (uint8_t)ch;
    for (int i = 0; i < FONT_SHOWN; i++) {
        int gx = i % COLS * cw, gy = i / COLS * ch;
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++) {
                const uint8_t *p = rgba + ((size_t)(gy + y) * (size_t)w + (size_t)(gx + x)) * 4;
                bool exact;
                int shade = png_shade(p, &exact);
                if (shade != CLEAR && shade >= 128) f->g[font_shown(i)][y] |= 1u << x;
            }
    }
    free(rgba);
    for (int c = 'a'; c <= 'z'; c++)                /* one case of letters: both slots draw it */
        memcpy(f->g[c - 32 - FONT_FIRST], f->g[c - FONT_FIRST], sizeof f->g[0]);
}

void font_init(void) {
    font_from_png(&sys_font, font_png_system, font_png_system_len, "system");
    if (sys_font.w != FONT_W || sys_font.h != FONT_H) {
        fprintf(stderr, "font system: its cells must be %d x %d\n", FONT_W, FONT_H);
        exit(1);
    }
    font_from_png(&code_font_tiny, font_png_tiny, font_png_tiny_len, "tiny");
    font_from_png(&code_font_small, font_png_small, font_png_small_len, "small");
    font_from_png(&code_font_large, font_png_large, font_png_large_len, "large");
    font_from_png(&code_font_huge, font_png_huge, font_png_huge_len, "huge");
}

int font_shown(int i) {
    static int shown[FONT_SHOWN], n;
    if (!n)
        for (int c = FONT_FIRST; c < FONT_FIRST + NGLYPHS; c++)
            if (ui_fold_case(c) == c) shown[n++] = c - FONT_FIRST;
    return shown[i];
}

bool font_export_png(const Font *f, const char *path) {
    enum { COLS = 16 };
    int rows = (FONT_SHOWN + COLS - 1) / COLS, w = COLS * f->w, h = rows * f->h;
    uint8_t *rgba = calloc((size_t)w * (size_t)h, 4);
    if (!rgba) return false;
    for (int i = 0; i < FONT_SHOWN; i++) {
        int gx = i % COLS * f->w, gy = i / COLS * f->h;
        for (int y = 0; y < f->h; y++)
            for (int x = 0; x < f->w; x++)
                if (f->g[font_shown(i)][y] >> x & 1) memset(rgba + ((size_t)(gy + y) * (size_t)w + (size_t)(gx + x)) * 4, 255, 4);
    }
    bool ok = png_write_rgba(path, w, h, rgba);
    free(rgba);
    return ok;
}

void font_swap_case(Font *f) {
    for (int c = 'A'; c <= 'Z'; c++) {
        uint32_t t[FONT_MAX];
        memcpy(t, f->g[c - FONT_FIRST], sizeof t);
        memcpy(f->g[c - FONT_FIRST], f->g[c + 32 - FONT_FIRST], sizeof t);
        memcpy(f->g[c + 32 - FONT_FIRST], t, sizeof t);
    }
}
