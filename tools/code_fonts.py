#!/usr/bin/env python3
"""Makes src/code_fonts.c, the editors' icons, from media/mono-1.png.

    python3 tools/code_fonts.py          (needs Pillow; the result is kept in
                                          the repository, so building doesn't)

The fonts used to be made here too; they are now pictures of their own,
media/fonts/*.png, which make builds in (font_pngs.c, decoded by font.c).
The old font glyphs still in the sheet are unused.

The editors' top-bar icons (ui_icons, drawn by ui_draw_tabs in shell.c):
10 x 10 each, in the order shell, code, tiles, map, sound, music, font
(tiles (14,4) to (20,4)), palette (tile (26,4)) -- the tabs -- then save,
save all, run, the "more" mark of cut-off bar text (ui_bar_text) and the file
tree's button (tiles (21,4) to (25,4)), then fullscreen (27,4), quit (27,5)
and the cart browser (26,5). Each pixel becomes a character: '.' clear,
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
OUT = os.path.join(ROOT, "src", "code_fonts.c")

ICONS = [(x, 4) for x in range(14, 21)] + [(26, 4)] + [(x, 4) for x in range(21, 26)] + [(27, 4), (27, 5), (26, 5)]   # sheet tiles, in ui_icons order
ICON_CHARS = {(85, 85, 85, 255): "+", (255, 255, 255, 255): "#", (0, 0, 0, 255): "o"}
TOOL_ICONS = [(x, 5) for x in range(14, 23)]   # the tile editor's tools then actions, after those in ui_icons
TOOL_CHARS = {(85, 85, 85, 255): "#", (0, 0, 0, 255): "o"}


def icons(im):
    return [["".join(chars.get(im.getpixel((tx * 10 + x, ty * 10 + y)), ".") for x in range(10))
             for y in range(10)] for tiles, chars in ((ICONS, ICON_CHARS), (TOOL_ICONS, TOOL_CHARS))
            for tx, ty in tiles]


def main():
    im = Image.open(SHEET).convert("RGBA")
    out = ["/* made from media/mono-1.png by tools/code_fonts.py: edit that, not this */",
           '#include "engine.h"', ""]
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
