/* The GooberEngine system font: 6 x 10 cells holding a 6 x 8 design (from
 * carts/default/fonts/font.g64, exported as carts/default-font.png), one row
 * down so it sits in the middle: letters are 5 x 6 at most, with a column
 * of space to the right and two rows above and below.
 *
 * Each glyph is up to 8 rows of 5 pixels, separated by spaces, from the
 * cell's second row; missing rows are blank. Character 127 is a block (the
 * shell's cursor).
 *
 * This is the built-in font, sys_font: the shell and editors draw with it,
 * and it's a cart's font until the cart has fonts/font-0.g64 of its own.
 *
 * GooberEngine keeps case out of text: every font is drawn with one case of
 * letters (UI_CASE, engine.h), and this one has only one: the capitals, at
 * a-z (as in every font: the code fonts' sheet and .g64 files). font_init
 * copies them to A-Z too. */
#include "engine.h"
#include <stdlib.h>
#include <string.h>

static const char *glyphs[96] = {
    /* ' '  */ "",
    /* '!'  */ "..... .#... .#... .#... .#... ..... .#...",
    /* '"'  */ "..... .#.#. .#.#.",
    /* '#'  */ "..... ..... .#.#. ##### .#.#. ##### .#.#.",
    /* '$'  */ "..#.. .#### #.#.. .###. ..#.# ####. ..#..",
    /* '%'  */ "..... ..... ##..# ##.#. ..#.. .#.## #..##",
    /* '&'  */ "..... .##.. #..#. .##.. #.#.# #..#. .##.#",
    /* "'"  */ "..... ..#.. ..#..",
    /* '('  */ "..... ...#. ..#.. .#... .#... ..#.. ...#.",
    /* ')'  */ "..... .#... ..#.. ...#. ...#. ..#.. .#...",
    /* '*'  */ "..... ..... #.#.# .###. .###. #.#.#",
    /* '+'  */ "..... ..... ..#.. ..#.. ##### ..#.. ..#..",
    /* ','  */ "..... ..... ..... ..... ..... ..#.. ..#..",
    /* '-'  */ "..... ..... ..... #####",
    /* '.'  */ "..... ..... ..... ..... ..... ..... ..#..",
    /* '/'  */ "..... ..... ....# ...#. ..#.. .#... #....",
    /* '0'  */ "..... .###. #...# #.#.# #.#.# #...# .###.",
    /* '1'  */ "..... .##.. ..#.. ..#.. ..#.. ..#.. .###.",
    /* '2'  */ "..... .###. #...# ...#. ..#.. .#... #####",
    /* '3'  */ "..... .###. #...# ..##. ....# #...# .###.",
    /* '4'  */ "..... #...# #...# #...# ##### ....# ....#",
    /* '5'  */ "..... ##### #.... ####. ....# ....# ####.",
    /* '6'  */ "..... .#### #.... ####. #...# #...# .###.",
    /* '7'  */ "..... ##### ....# ...#. ..#.. .#... #....",
    /* '8'  */ "..... .###. #...# .###. #...# #...# .###.",
    /* '9'  */ "..... .###. #...# .#### ....# ....# ....#",
    /* ':'  */ "..... ..... ..... ..#.. ..... ..#..",
    /* ';'  */ "..... ..... ..... ..#.. ..... ..#.. ..#..",
    /* '<'  */ "..... ..... ...#. ..#.. .#... ..#.. ...#.",
    /* '='  */ "..... ..... ..... ##### ..... #####",
    /* '>'  */ "..... ..... .#... ..#.. ...#. ..#.. .#...",
    /* '?'  */ "..... .###. #...# ....# ..##. ..... ..#..",
    /* '@'  */ "..... .###. #...# #.### #.### #.... .####",
    /* 'A'  */ "",                     /* one case: the letter is at a */
    /* 'B'  */ "",                     /* one case: the letter is at b */
    /* 'C'  */ "",                     /* one case: the letter is at c */
    /* 'D'  */ "",                     /* one case: the letter is at d */
    /* 'E'  */ "",                     /* one case: the letter is at e */
    /* 'F'  */ "",                     /* one case: the letter is at f */
    /* 'G'  */ "",                     /* one case: the letter is at g */
    /* 'H'  */ "",                     /* one case: the letter is at h */
    /* 'I'  */ "",                     /* one case: the letter is at i */
    /* 'J'  */ "",                     /* one case: the letter is at j */
    /* 'K'  */ "",                     /* one case: the letter is at k */
    /* 'L'  */ "",                     /* one case: the letter is at l */
    /* 'M'  */ "",                     /* one case: the letter is at m */
    /* 'N'  */ "",                     /* one case: the letter is at n */
    /* 'O'  */ "",                     /* one case: the letter is at o */
    /* 'P'  */ "",                     /* one case: the letter is at p */
    /* 'Q'  */ "",                     /* one case: the letter is at q */
    /* 'R'  */ "",                     /* one case: the letter is at r */
    /* 'S'  */ "",                     /* one case: the letter is at s */
    /* 'T'  */ "",                     /* one case: the letter is at t */
    /* 'U'  */ "",                     /* one case: the letter is at u */
    /* 'V'  */ "",                     /* one case: the letter is at v */
    /* 'W'  */ "",                     /* one case: the letter is at w */
    /* 'X'  */ "",                     /* one case: the letter is at x */
    /* 'Y'  */ "",                     /* one case: the letter is at y */
    /* 'Z'  */ "",                     /* one case: the letter is at z */
    /* '['  */ "..... .###. .#... .#... .#... .#... .###.",
    /* '\\' */ "..... ..... #.... .#... ..#.. ...#. ....#",
    /* ']'  */ "..... .###. ...#. ...#. ...#. ...#. .###.",
    /* '^'  */ "..... ..#.. .#.#. #...#",
    /* '_'  */ "..... ..... ..... ..... ..... ..... #####",
    /* '`'  */ "..... .#... ..#..",
    /* 'a'  */ "..... .###. #...# ##### #...# #...# #...#",
    /* 'b'  */ "..... ####. #...# ####. #...# #...# ####.",
    /* 'c'  */ "..... .###. #...# #.... #.... #...# .###.",
    /* 'd'  */ "..... ###.. #..#. #...# #...# #..#. ###..",
    /* 'e'  */ "..... ##### #.... ####. #.... #.... #####",
    /* 'f'  */ "..... ##### #.... ####. #.... #.... #....",
    /* 'g'  */ "..... .#### #.... #.### #...# #...# .###.",
    /* 'h'  */ "..... #...# #...# ##### #...# #...# #...#",
    /* 'i'  */ "..... .###. ..#.. ..#.. ..#.. ..#.. .###.",
    /* 'j'  */ "..... .#### ...#. ...#. ...#. #..#. .##..",
    /* 'k'  */ "..... #...# #..#. ###.. #..#. #...# #...#",
    /* 'l'  */ "..... #.... #.... #.... #.... #.... #####",
    /* 'm'  */ "..... #...# ##.## #.#.# #...# #...# #...#",
    /* 'n'  */ "..... #...# ##..# #.#.# #..## #...# #...#",
    /* 'o'  */ "..... .###. #...# #...# #...# #...# .###.",
    /* 'p'  */ "..... ####. #...# ####. #.... #.... #....",
    /* 'q'  */ "..... .###. #...# #...# #.#.# #..#. .##.#",
    /* 'r'  */ "..... ####. #...# ####. #...# #...# #...#",
    /* 's'  */ "..... .#### #.... .###. ....# ....# ####.",
    /* 't'  */ "..... ##### ..#.. ..#.. ..#.. ..#.. ..#..",
    /* 'u'  */ "..... #...# #...# #...# #...# #...# .###.",
    /* 'v'  */ "..... #...# #...# #...# #...# .#.#. ..#..",
    /* 'w'  */ "..... #...# #...# #.#.# #.#.# #.#.# .#.#.",
    /* 'x'  */ "..... #...# .#.#. ..#.. .#.#. #...# #...#",
    /* 'y'  */ "..... #...# .#.#. ..#.. ..#.. ..#.. ..#..",
    /* 'z'  */ "..... ##### ...#. ..#.. .#... #.... #####",
    /* '{'  */ "..... ..##. ..#.. .#... .#... ..#.. ..##.",
    /* '|'  */ "..... ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
    /* '}'  */ "..... .##.. ..#.. ...#. ...#. ..#.. .##..",
    /* '~'  */ "..... ..... ..... .#.#. #.#..",
    /* 127  */ "##### ##### ##### ##### ##### ##### ##### #####",
};

Font sys_font;

int ui_fold_case(int ch) {
    if (UI_CASE == 'a' && ch >= 'A' && ch <= 'Z') return ch + 32;
    if (UI_CASE == 'A' && ch >= 'a' && ch <= 'z') return ch - 32;
    return ch;
}

void font_init(void) {
    memset(&sys_font, 0, sizeof sys_font);
    sys_font.w = FONT_W;
    sys_font.h = FONT_H;
    for (int c = 0; c < NGLYPHS; c++) {
        const char *p = glyphs[c];
        int row = 1, col = 0;            /* the cell's row 0 is the space above */
        for (; *p && row < FONT_H; p++) {
            if (*p == ' ') { row++; col = 0; continue; }
            if (*p == '#') sys_font.g[c][row] |= 1u << col;
            col++;
        }
    }
    for (int c = 'a'; c <= 'z'; c++)                /* one case of letters: both slots draw it */
        memcpy(sys_font.g[c - 32 - FONT_FIRST], sys_font.g[c - FONT_FIRST], sizeof sys_font.g[0]);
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
