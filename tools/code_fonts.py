#!/usr/bin/env python3
"""Makes src/code_fonts.c, the code editor's extra fonts, from media/mono-1.png.

    python3 tools/code_fonts.py          (needs Pillow; the result is kept in
                                          the repository, so building doesn't)

Each font is an ASCII grid in the sheet, 10 glyphs to a row, from the space
(32) to 127; a glyph's pixels are the opaque white ones. As in every font
(font.c), the a-z slots hold the capitals and the A-Z slots the lowercase
letters; the console shows one of the two (UI_CASE, engine.h).

    huge    8 x 8 letters in 10 x 10 cells, from tile (0,0)
    small   4 x 8 letters in 5 x 10 cells, from tile (0,10)
    tiny    3 x 5 letters, packed 5 x 5 in the sheet, given 4 x 6 cells
            (a column to the right, a row above), from tile (5,12)

One more is a .g64 font (res.c's format), made in the font editor:

    large   bold 5 x 6 letters in 6 x 10 cells, carts/font2/fonts/font-0.g64

It also takes the editors' top-bar icons (ui_icons, drawn by ui_draw_tabs in
shell.c): 10 x 10 each, in the order shell, code, tiles, map, sound, music,
font (tiles (14,4) to (20,4)), palette (tile (26,4)) -- the tabs -- then save,
save all, run, the "more" mark of cut-off bar text (ui_bar_text) and the file
tree's button (tiles (21,4) to (25,4)). Each pixel becomes a character: '.' clear,
'+' the button (grey), '#' the picture (white), 'o' its shadow (black).

Then the tile editor's tool and action buttons (tiles (14,5) to (22,5)): pencil,
fill, line, rect, oval, pick, flip across, flip up-down, turn. These have no
button drawn in, so there the picture is the grey: '#' the picture (grey),
'o' the shadow (black), '.' the rest (the button, drawn by the editor).
"""
import os
import sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHEET = os.path.join(ROOT, "media", "mono-1.png")
G64 = {"large": os.path.join(ROOT, "carts", "font2", "fonts", "font-0.g64")}
OUT = os.path.join(ROOT, "src", "code_fonts.c")

# name, sheet x, y, slot w, h (the stride in the sheet), ink w, h, cell w, h, ink offset in the cell
FONTS = [
    ("tiny", 50, 120, 5, 5, 3, 5, 4, 6, 0, 1),
    ("small", 0, 100, 5, 10, 5, 10, 5, 10, 0, 0),
    ("huge", 0, 0, 10, 10, 10, 10, 10, 10, 0, 0),
]
ORDER = ["tiny", "small", "large", "huge"]      # as written to code_fonts.c

B64 = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ+*"


def g64(path):
    """A .g64 font: a "WH" header (each a digit, the size less 1), then one line
    per glyph, 32-127 without A-Z (the new, one-case files), each row (w+5)/6
    base-64 characters, the top bit the leftmost pixel. Returns w, h, rows."""
    lines = open(path).read().split("\n")
    w, h = int(lines[0][0]) + 1, int(lines[0][1]) + 1
    per = (w + 5) // 6
    codes = [c for c in range(32, 128) if not ord("A") <= c <= ord("Z")]
    rows = [[0] * h for _ in range(96)]
    for c, line in zip(codes, lines[1:]):
        for y in range(h):
            v = 0
            for ch in line[y * per:(y + 1) * per]:
                v = v << 6 | B64.index(ch)
            bits = per * 6
            rows[c - 32][y] = sum(1 << x for x in range(w) if v >> (bits - 1 - x) & 1)
    for c in range(ord("A"), ord("Z") + 1):     # one case: both slots draw the letter at a-z
        rows[c - 32] = list(rows[c])
    return w, h, rows

ICONS = [(x, 4) for x in range(14, 21)] + [(26, 4)] + [(x, 4) for x in range(21, 26)]   # sheet tiles, in ui_icons order
ICON_CHARS = {(85, 85, 85, 255): "+", (255, 255, 255, 255): "#", (0, 0, 0, 255): "o"}
TOOL_ICONS = [(x, 5) for x in range(14, 23)]   # the tile editor's tools then actions, after those in ui_icons
TOOL_CHARS = {(85, 85, 85, 255): "#", (0, 0, 0, 255): "o"}


def icons(im):
    return [["".join(chars.get(im.getpixel((tx * 10 + x, ty * 10 + y)), ".") for x in range(10))
             for y in range(10)] for tiles, chars in ((ICONS, ICON_CHARS), (TOOL_ICONS, TOOL_CHARS))
            for tx, ty in tiles]


def glyphs(im, x0, y0, sw, sh, iw, ih, cw, ch, ox, oy):
    rows = []
    for i in range(96):
        sx, sy = x0 + (i % 10) * sw, y0 + (i // 10) * sh
        g = [0] * ch
        for y in range(ih):
            for x in range(iw):
                if im.getpixel((sx + x, sy + y)) == (255, 255, 255, 255):
                    g[y + oy] |= 1 << (x + ox)
        rows.append(g)
    if not any(rows[95]):                  # no block (127, the code editor's cursor) drawn: one over the letters' area
        box = [0] * ch
        for c in range(ord("a"), ord("z") + 1):
            box = [b | r for b, r in zip(box, rows[c - 32])]
        ys = [y for y in range(ch) if box[y]]
        xs = 0
        for b in box: xs |= b
        rows[95] = [xs if ys[0] <= y <= ys[-1] else 0 for y in range(ch)]
    return rows


def main():
    im = Image.open(SHEET).convert("RGBA")
    out = ["/* made from media/mono-1.png and carts/font2 by tools/code_fonts.py: edit those, not this */",
           '#include "engine.h"', ""]
    made = {name: (geo[6], geo[7], glyphs(im, *geo)) for name, *geo in FONTS}
    made.update({name: g64(path) for name, path in G64.items()})
    for name in ORDER:
        cw, ch, rows = made[name]
        out.append("const Font code_font_%s = {%d, %d, {" % (name, cw, ch))
        for i, g in enumerate(rows):
            out.append("    {%s},   /* %r */" % (", ".join("0x%x" % b for b in g), chr(32 + i)))
        out.append("}};")
        out.append("")
    out.append("const char *const ui_icons[UI_NICONS][10] = {")
    for rows in icons(im):
        out.append("    {%s}," % ", ".join('"%s"' % r for r in rows))
    out.append("};")
    out.append("")
    with open(OUT, "w") as f:
        f.write("\n".join(out))
    print("wrote", OUT)


if __name__ == "__main__":
    sys.exit(main())
