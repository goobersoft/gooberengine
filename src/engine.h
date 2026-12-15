/* GooberEngine - the fixed virtual machine every cartridge runs on.
 *
 * Hardware (v1):
 *   screen   400 x 240 pixels, one byte per pixel
 *   colors  64 fixed colors, 6-bit RGB (2 bits each of red, green, blue)
 *   palettes a palette file holds 16 palettes of 4 of those colors; pal(p) picks one
 *   shades   drawing is in shades 0-255: 0, 85, 170, 255 are a palette's 4 colors,
 *            the shades between mix the two colors either side, dithered when shown
 *   tiles    a tileset is a 400 x 240 sheet: 960 tiles of 10 x 10 pixels, 40 per row,
 *            each pixel a shade or transparent (tilesets are monochrome)
 *   maps     1-10 screens (40 x 24 cells) each way, a tile number and a palette per cell
 *   slots    10 slots each for tilesets, maps, sound banks and songs (load_*, swap_*)
 *   dots     at most dot_limit() pixels drawn per frame (default 100,000)
 *   text     6 x 10 font cells (66 x 24 characters on screen), 5-wide letters
 *   input    pad: d-pad + A B C + Start (keyboard or game controller), keyboard, mouse
 *   frame    60 frames per second
 */
#ifndef GE_ENGINE_H
#define GE_ENGINE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "compat.h"

const char *ge_version(void);      /* version.c: the compile date, YYYY-MM-DD */

#define SCREEN_W 400
#define SCREEN_H 240
#define NCOLORS 64
#define TILE 10
#define NTILES 960
#define SHEET_COLS 40
#define SHEET_ROWS 24
#define SHEET_W (SHEET_COLS * TILE)
#define SHEET_H (SHEET_ROWS * TILE)
#define SCREEN_CELLS_W (SCREEN_W / TILE)  /* a map screen: 40 x 24 cells */
#define SCREEN_CELLS_H (SCREEN_H / TILE)
#define MAP_MAX_SCREENS 10
#define MAP_MAX_W (SCREEN_CELLS_W * MAP_MAX_SCREENS)
#define MAP_MAX_H (SCREEN_CELLS_H * MAP_MAX_SCREENS)
#define MAP_EMPTY 0xFFFF      /* a map cell with no tile ('..' on disk); tile 0 is a real tile */
#define NSLOTS 10
#define DOT_LIMIT_DEFAULT 100000
#define DOT_LIMIT_MAX 1000000
#define FONT_W 6               /* a character of the built-in font: 6 x 10 */
#define FONT_H 10
#define FONT_INK_W 5           /* the built-in font's letters use 5 of its 6 columns (for centring) */
#define FONT_FIRST 32          /* a font has glyphs for characters 32-127 */
#define NGLYPHS 96
#define FONT_MIN 4             /* a font's cell: 4 x 4 to 20 x 20 pixels */
#define FONT_MAX 20
#define TEXT_COLS (SCREEN_W / FONT_W)
#define TEXT_ROWS (SCREEN_H / FONT_H)
#define NSHADES 256           /* a shade is 0-255 */
#define SHADE_MAX (NSHADES - 1)
#define CLEAR 0x100           /* transparent tile pixel (the others are shades 0-255) */
#define NPALS 16              /* a palette file: 16 palettes ... */
#define PAL_COLORS 4          /* ... of 4 colors each: shades 0, 85, 170 and 255 */
#define PAL_STEP (SHADE_MAX / (PAL_COLORS - 1))   /* 85: the shades that are a palette's own colors */
#define DITHER 4              /* shades are dithered in a 4 x 4 pattern of the window's own pixels: 17 steps between two colors */
#define FPS 60

/* a map cell holds its tile in the low 10 bits and its palette 0-15 above them.
 * The palette is counted from pal(): the cell is drawn in (pal() + its palette) mod 16,
 * so palette 0 (what older maps load as) draws as it always did */
#define CELL_PAL_SHIFT 10
#define CELL_TILE_MASK ((1 << CELL_PAL_SHIFT) - 1)
_Static_assert(NTILES <= CELL_TILE_MASK + 1, "a tile number must fit below a map cell's palette");
static inline int cell_tile(uint16_t c) { return c == MAP_EMPTY ? -1 : c & CELL_TILE_MASK; }
static inline int cell_pal(uint16_t c) { return c == MAP_EMPTY ? 0 : c >> CELL_PAL_SHIFT & (NPALS - 1); }
static inline uint16_t make_cell(int tile, int pal) {
    return tile < 0 || tile == MAP_EMPTY ? MAP_EMPTY : (uint16_t)((tile & CELL_TILE_MASK) | (pal & (NPALS - 1)) << CELL_PAL_SHIFT);
}

/* the pad: a d-pad, three buttons A B C, and Start */
enum { BTN_LEFT, BTN_RIGHT, BTN_UP, BTN_DOWN, BTN_A, BTN_B, BTN_C, BTN_START, NBUTTONS };

/* ---- sound (v1): 8 voices playing 32-sample waveforms ----
 * wave numbers: 0-7 are drawn waves, 8-15 play sfx 0-7 as instruments, 16 is noise */
#define NVOICES 8
#define NWAVES 8               /* drawn waves */
#define WAVE_LEN 32
#define WAVE_INSTR 8           /* waves WAVE_INSTR + n play sfx n as an instrument */
#define NINSTR 8
#define INSTR_PITCH 24         /* an instrument step at C-4 sounds at the note's own pitch */
#define WAVE_NOISE 16          /* the wave number that means "noise" */
#define OLD_NWAVES 16          /* sound banks used to hold 16 drawn waves: 8-15 are skipped when read */
static inline char wave_char(int w) { return w >= WAVE_NOISE ? 'n' : "0123456789abcdef"[w & 15]; }
#define NSFX 64
#define SFX_STEPS 32
#define NPITCH 64              /* pitch 0 = C2 (MIDI 36) ... 63 = D#7 */
#define TICK_HZ 720            /* sfx steps and music rows last `speed` ticks */
#define OLD_TICK_HZ 120        /* old sound and music files counted speeds in 120ths of a second */
#define SPEED_MAX 720          /* speeds are 1-720 ticks: up to a second a step */
#define NOTE_HZ 120            /* note()'s ticks are 120ths of a second, as they always were */
enum { FX_NONE, FX_SLIDE, FX_VIBRATO, FX_DROP, FX_FADE_IN, FX_FADE_OUT, FX_ARPEGGIO, NFX };
extern const char fx_chars[NFX + 1];   /* ". s v d < > a": how the editors (and the old .txt files) show effects */

typedef struct { uint8_t pitch, wave, vol, fx; } SfxStep;   /* vol 0-7, 0 = rest */
typedef struct {
    uint16_t speed;            /* ticks per step, 1-SPEED_MAX */
    uint8_t length;            /* steps used, 1-32 */
    uint8_t loop_start, loop_end;   /* loop_end > loop_start: repeat those steps */
    SfxStep steps[SFX_STEPS];
} Sfx;

/* ---- music: a song is an order list of patterns; a pattern is 64 rows x 8 tracks,
 * track t plays on voice t (a sound effect on that voice takes priority) ---- */
#define NPATTERNS 32
#define PATTERN_ROWS 64
#define OLD_PATTERN_ROWS 32        /* older files' patterns are 32 rows */
#define DEFAULT_PATTERN_ROWS 64    /* a new pattern plays all 64 of its rows (Ctrl+L makes it shorter) */
#define FILE_PATTERN_ROWS 32       /* a music file without a lengths line: each pattern plays 32 rows */
#define NTRACKS NVOICES
#define ORDER_LEN 64
/* empty: the last note carries on. A speed cell sets the speed (ticks a row) from its row
 * to the pattern's end or the next speed cell; for its track it is an empty cell */
enum { CELL_EMPTY, CELL_NOTE, CELL_OFF, CELL_SPEED };
typedef struct { uint8_t kind, pitch, wave, vol, fx; uint16_t speed; } Cell;
typedef struct {
    Cell cells[PATTERN_ROWS][NTRACKS];
    uint8_t length;                                /* rows played, 1-64: a pattern can end early (0 = all 64) */
    uint16_t speed;                                /* ticks a row, 1-SPEED_MAX; 0 = the song's speed */
} Pattern;
static inline int pattern_len(const Pattern *p) { return p->length < 1 || p->length > PATTERN_ROWS ? PATTERN_ROWS : p->length; }
enum { ORDER_PATTERN, ORDER_JUMP, ORDER_STOP };
typedef struct { uint8_t kind, value; } OrderEntry; /* play pattern `value` / jump to entry `value` / stop */

/* ---- resources: the data a cart keeps in RAM ----
 * Each kind lives in its own folder of the cart and can be loaded into one
 * of NSLOTS slots while the cart runs:
 *   tiles/NAME.g64   a tileset      load_tileset(slot, "NAME"), swap_tileset(slot)
 *   maps/NAME.g64    a map          load_map / swap_map
 *   sfx/NAME.g64     waves + sfx    load_sfx / swap_sfx
 *   music/NAME.g64   a song         load_music / swap_music
 *   fonts/NAME.g64   a font         load_font / swap_font
 *   palettes/NAME.g64 16 palettes  load_palette / swap_palette
 * Slot 0 starts out holding the file with the default name (tileset, map,
 * sfx, music, font) when the cart has one, and an empty one when it doesn't
 * (for a font: the built-in one). */
enum { RES_TILES, RES_MAP, RES_SFX, RES_MUSIC, RES_FONT, RES_PAL, NRES };

typedef uint16_t TilePx;                                      /* a shade 0-255, or CLEAR */
typedef struct { TilePx t[NTILES][TILE * TILE]; } Tileset;
typedef struct { uint8_t c[NPALS][PAL_COLORS]; } Palette;     /* each a color 0-63, darkest first by habit */
typedef struct { int w, h; uint16_t *cells; } TileMap;        /* w, h in cells; each make_cell(tile, pal), or MAP_EMPTY */
typedef struct {
    uint8_t waves[NWAVES][WAVE_LEN];      /* samples 0-15 (7.5 is silence) */
    Sfx sfx[NSFX];
} SoundBank;
typedef struct {
    Pattern patterns[NPATTERNS];
    OrderEntry order[ORDER_LEN];
    uint16_t song_speed;                  /* ticks per row, unless a pattern has its own */
} Song;
/* a font: every glyph fills a w x h cell, its spacing included (text steps w across, h down) */
typedef struct { uint8_t w, h; uint32_t g[NGLYPHS][FONT_MAX]; } Font;   /* a row of a glyph: bit x = pixel x */

/* a resource file open in the editors (possibly changed and not saved) */
typedef struct {
    int kind;
    char name[64];                        /* file name without folder or extension */
    bool dirty;
    char legacy[80];                      /* read from an old file (tiles.txt, sfx/NAME.txt ...): SAVE moves it */
    void *data;                           /* Tileset / TileMap / SoundBank / Song / Font */
} Doc;
#define MAX_DOCS 64

extern const char *const res_dir[NRES];      /* "tiles", "maps", "sfx", "music", "fonts", "palettes" */
extern const char *const res_ext[NRES];      /* ".g64" for every kind */
extern const char *const res_default[NRES];  /* "tile-0", "map-0", "sfx-0", "mus-0", "font-0", "pal-0" */
extern const char *const res_old_default[NRES];  /* "tileset", "map", "sfx", "music", "font": older carts' */
extern const char *const res_word[NRES];     /* "tileset", "map", "sound", "music", "font": for messages */

/* the current resource of each kind: what drawing, sprite(), map_tile(), sfx()
 * and music() use. While a cart runs: its swapped-in slot (NULL if that slot
 * is empty). Otherwise: the file each editor has open. */
extern Tileset *cur_tiles;
extern TileMap *cur_map;
extern SoundBank *cur_snd;
extern Song *cur_song;
extern Font *cur_font;                       /* what a cart's text() draws with (the shell and editors use sys_font) */
extern Palette *cur_pal;                     /* what shades are drawn in (NULL: default_palette) */
extern const Palette default_palette;        /* a new cart's palettes, and what an empty palette slot shows */

/* ---- the loaded cartridge ---- */
typedef struct {
    bool loaded;
    bool untitled;            /* the boot cart: in a scratch folder, saved only by SAVE name */
    char dir[4096];           /* the cart folder */
    char name[128];           /* folder name */
    char title[128];
    char author[128];
    char version[32];
    Doc *docs[MAX_DOCS];      /* resource files opened so far */
    int ndocs;
    Doc *active[NRES];        /* the file each editor works on */
    /* what loads into each slot when the game runs ("" = nothing): resources go
     * into their run-time slots before the first line runs. Kept in header.txt.
     * Code has no slots: main.gb runs, and it includes the rest. */
    char slot[NRES][NSLOTS][48];
    bool slots_set;           /* header.txt lists them; until then slot 0 of each resource kind is its default-named file */
} Cart;

extern Cart cart;

/* ---- video.c: framebuffer and drawing ---- */
/* An ink is what a pixel holds: two of the 64 colors and how much of the
 * second, in 16ths (level 0: the first alone). Shades between a palette's
 * colors are inks of the two either side; post-processing dithers them across
 * the window's pixels, so the mix is finer than a console pixel. */
typedef uint16_t Ink;
#define INK(lo, hi, lv) ((Ink)((lo) | (hi) << 6 | (lv) << 12))
#define INK_LO(k) ((k) & 63)
#define INK_HI(k) ((k) >> 6 & 63)
#define INK_LV(k) ((k) >> 12)
#define INK_NEAR(k) ((uint8_t)(INK_LV(k) * 2 >= DITHER * DITHER ? INK_HI(k) : INK_LO(k)))   /* the one color nearest it */
/* A pixel holds what a cart drew it with: a shade 0-255 and a palette 0-15
 * (blending works on the shade; the palette is replaced, never mixed). The
 * editors' chrome is in the 64 colors directly: PX_RAW, the low byte a color. */
typedef uint16_t Px;
#define PX(s, p) ((Px)((s) | (p) << 8))
#define PX_RAW 0x1000
#define PX_SHADE(v) ((v) & 255)
#define PX_PAL(v) ((v) >> 8 & 15)
extern Px fb_px[SCREEN_H][SCREEN_W];      /* each pixel's shade and palette: what shade_at() / pal_at() read */
extern uint8_t fb[SCREEN_H][SCREEN_W];    /* each pixel's nearest color: what --shot sees */
extern Ink fb_ink[SCREEN_H][SCREEN_W];    /* each pixel's ink, from its shade and palette: what the window shows */
extern const uint32_t palette[NCOLORS];   /* 0xRRGGBB: a pixel of fb is one of these 64 colors */
int color_shade(int c);              /* how bright color c is, as a shade 0-255 (old colored tiles become these) */
Ink shade_ink(int s, int p);         /* the ink shade s comes out as in palette p */
const uint8_t *pal_colors(int p);    /* palette p's 4 colors, from cur_pal (or the default palettes) */
extern int edit_pal;                 /* the palette the editors show tiles in (the palette editor's choice) */

typedef struct {
    int cam_x, cam_y;
    int clip_x0, clip_y0, clip_x1, clip_y1;   /* clip_x1/y1 exclusive */
    uint8_t pen;                 /* a shade, or for the editors' own drawing a color 0-63 */
    bool shades;                 /* colors are shades in palette `pal` (a cart); false: colors 0-63 (the editors) */
    int8_t pal;                  /* pal(): the palette shades and tiles are drawn in, 0-15; -1 keeps each pixel's own */
    bool count_dots;             /* a cart is drawing: pixels count against the dot limit */
    const Font *font;            /* what draw_char uses; NULL = sys_font */
    int16_t depth;               /* set_depth(): lower is nearer; a pixel is drawn if depth <= zbuf there */
    uint8_t blend;               /* blend(): BLEND_NORMAL ... */
    int16_t bright;              /* bright(): -100 to 100 %, tiles drawn darker / lighter; 0 as they are */
} DrawState;

/* blend modes: how a drawn shade combines with the shade already on screen
 * (ADD / SUB stop at 255 / 0). The pixel takes the palette drawn in, unless
 * that is -1 (pal(-1)), when it keeps its own. */
enum { BLEND_NORMAL, BLEND_ADD, BLEND_SUB, BLEND_MAX, BLEND_MIN, BLEND_XOR, BLEND_AVG, NBLENDS };
#define DEPTH_FAR INT16_MAX
void draw_set_bright(int b);
extern int16_t zbuf[SCREEN_H][SCREEN_W];   /* the depth buffer: cls() puts it back to DEPTH_FAR */
extern DrawState ds;
extern int dot_limit, dots_used;  /* pixels a cart may draw per frame / drawn since the last flip() */
/* the part of the screen the UI draws in: the editors sit to the right of the
 * file tree. draw_reset() puts (0, 0) at its top-left and clips to it. */
extern int view_x, view_w;
#define UI_W view_w

void draw_reset(void);
void draw_cls(int c);
void draw_plot(int x, int y, int c);
int draw_shade_at(int x, int y);     /* the shade on screen there (0 off it) */
int draw_pal_at(int x, int y);       /* the palette on screen there (0 off it) */
void draw_line(int x0, int y0, int x1, int y1, int c);
void draw_rect(int x, int y, int w, int h, int c, bool fill);
void draw_rect_fill_fast(int x, int y, int w, int h, int c);
void draw_shade_rect(int x, int y, int w, int h, int s);   /* a filled box of shade s in palette ds.pal, for the editors */
void draw_checker(int x, int y, int w, int h);   /* editors' transparent backdrop */
void draw_circle(int cx, int cy, int r, int c, bool fill);
int draw_char(int ch, int x, int y, int c);
void print_home(void);                    /* print() starts again at the top-left (cls does this too) */
int draw_text(const char *s, int x, int y, int c);   /* returns end x; handles \n */
int text_width(const char *s);       /* with ds.font, like draw_text */
void draw_sprite(int n, int x, int y, int w, int h, int flags);
void draw_sprite_ex(int n, int x, int y, int tw, int th, int dw, int dh, int flags);
void draw_map(int mx, int my, int sx, int sy, int w, int h);
void draw_clip(int x, int y, int w, int h);
void draw_clip_reset(void);
void draw_set_depth(int z);          /* clamped to int16 */
void draw_spray(int x, int y, int w, int h, int n, int c, double (*unit_rng)(void));
/* a w x h tile block from the sheet at tile n, mapped onto the quad
 * p0 (top-left) p1 (top-right) p2 (bottom-right) p3 (bottom-left).
 * z == NULL: drawn at the current depth; otherwise z[i] is p[i]'s depth,
 * interpolated across the quad (orthographic 3D) */
void draw_tex_quad(const int px[4], const int py[4], const int *z, int n, int w, int h);

/* ---- font.c ---- */
extern Font sys_font;                    /* the built-in font: the shell's and editors', and a cart's default */
void font_init(void);
/* GooberEngine keeps case out of text. Every font holds its capitals at a-z
 * and its lowercase at A-Z, and draw_char shows one case: UI_CASE 'a' draws
 * every letter from the a-z slots (capitals), 'A' from the A-Z slots
 * (lowercase). Carts' text, the console's and the code fonts' alike. The
 * built-in fonts (media/fonts) have only the a-z letters, copied to A-Z. */
#define UI_CASE 'a'
int ui_fold_case(int ch);                /* a letter -> the slot it's drawn from */
void font_swap_case(Font *f);            /* A-Z <-> a-z: an ASCII-ordered font (old .g64) into that layout */
#define FONT_SHOWN 70                    /* the glyphs a font has: characters 32-127 but one case of letters */
int font_shown(int i);                   /* the i-th of them (0-69), as a glyph number (character - 32) */
bool font_export_png(const Font *f, const char *path);   /* the 70 glyphs, 16 a row as the font editor shows them, white on clear */
/* ... and keeps it out of what is typed: text typed or pasted into the
 * console (the shell, the code editor, its prompts, the manual's search, file
 * names) becomes lowercase. A cart's own keyboard input is left as it is. */
static inline int ui_input_case(int ch) { return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch; }

/* ---- platform.c: window, timing, input ---- */
typedef struct {
    const char *script;   /* scripted input, one token per frame: text, {enter}, {ctrl+s}, ... */
    bool headless;        /* no window: run frames as fast as possible */
    int max_frames;       /* > 0: quit after this many frames */
    const char *shot;     /* screenshot file written on quit (with max_frames) */
    const char *wav;      /* headless: write everything the synth played to this WAV file */
    int scale;
    bool player;          /* an exported game: boots straight into its cart, no shell or editors */
    bool reopen;          /* the last project opens at launch, and this one is remembered at quit (main.c) */
} Options;
extern Options opt;

/* key presses and typed text, in the order they happened (editors want order) */
enum { EV_KEY = 1, EV_TEXT = 2 };
enum { MOD_CTRL = 1, MOD_SHIFT = 2, MOD_ALT = 4 };
typedef struct { uint8_t type; uint8_t mod; uint16_t sc; char text[8]; } KeyEvent;
#define MAX_EVENTS 64

typedef struct {
    KeyEvent events[MAX_EVENTS];
    int nevents;
    int wheel;                    /* mouse wheel steps this frame (+ = up) */
    bool btn[NBUTTONS], btn_prev[NBUTTONS];
    uint8_t key[512];             /* held, by SDL scancode */
    uint8_t key_hit[512];         /* pressed since the last frame */
    int mouse_x, mouse_y;
    int mouse_dx, mouse_dy;       /* pointer movement since the last frame, in screen pixels */
    bool mouse[4], mouse_hit[4];
    char text[64];                /* typed text since the last frame (shell) */
    bool quit;                    /* window closed */
    bool escape;                  /* Esc pressed this frame */
    bool restart;                 /* Ctrl+R pressed this frame, while a cart runs (not in a player) */
} Input;
extern Input in;
extern long frame_count;

bool platform_init(void);
void platform_shutdown(void);
void platform_frame(void);        /* present, wait for the next frame, read input */
bool platform_poll_stop(void);    /* Esc / window close, checked mid-frame (a cart stuck in a loop) */
void cart_poll_stop(void);        /* api.c: the VM's loop hook, stops the cart on platform_poll_stop() */
int platform_frame_load(void);    /* % of this frame's time used so far */
void input_consume(void);         /* forget this frame's key presses (after a cart returns) */
bool save_screenshot(const char *path);
bool save_window_shot(const char *path);   /* what the window shows: effects, dither, scale */
/* gif.c: F9 records what the window shows, 30 frames a second, up to 30 seconds */
bool gif_start(const char *path);
bool gif_frame(const void *pixels, int pitch, int w, int h);   /* the frame present() rendered: false once it's 30 s long */
bool gif_stop(void);                       /* false: nothing was written */
bool gif_recording(void);
const char *gif_path(void);
void platform_title(const char *title);
void platform_set_fullscreen(bool on);
bool platform_fullscreen(void);
void platform_toggle_fullscreen(void);   /* F11: and the engine remembers it */
void platform_mouse_hide(bool hide);  /* mouse_hide(): hide the pointer while the cart runs */
void platform_mouse_move(int x, int y);   /* mouse_move(): the pointer to screen pixel (x, y) */
void platform_set_scale(int scale);   /* the window's size: scale x the screen (not in fullscreen) */
bool platform_take_dropped(char *path, size_t n);   /* a file dropped on the window (or uploaded) */
void platform_queue_key(int sc, int mod);           /* deliver a key press next frame, as if typed */
uint32_t ge_crc32(const void *p, size_t n);
char *clipboard_get(void);            /* malloc'd, never NULL */
void clipboard_set(const char *text);
uint8_t *clipboard_get_png(size_t *n);   /* a picture another program copied: malloc'd PNG bytes, or NULL */

/* ---- cart.c ---- */
bool cart_load(const char *nameOrPath, char *err, int errlen);
const char *carts_root(void);
void carts_root_set(const char *dir);     /* the player unpacks its cart into a folder of its own */
bool carts_cd(const char *arg, char *err, size_t errn);   /* CD: move between folders inside the carts folder */
const char *carts_subdir(void);           /* where CD is, below the carts folder: "" at the top */
bool carts_can_remove(const char *name, char *err, size_t errn);   /* RM's checks, before it asks */
bool carts_remove(const char *name, char *err, size_t errn);       /* RM: a folder here and all in it, or a zipped cart */
int cart_check(const char *nameOrPath);   /* compile only; prints errors; returns exit code */
bool cart_valid_name(const char *s);      /* letters, digits, - and _ */
bool cart_header_set(const char *key, const char *value, char *err, int errlen);   /* "title", "author" or "version": header.txt's line, written now */
void cart_header_fx(int *fx);             /* header.txt's fx_ lines: NPFX values, -1 for one it doesn't set */
bool cart_header_set_fx(const int *fx, char *err, int errlen);   /* write all NPFX of them into header.txt now (NULL: take them all out) */
/* the slots a cart fills by itself when it runs (kind: RES_*) */
const char *cart_slot_name(int kind, int slot);       /* NULL: nothing goes there */
int cart_slot_of(int kind, const char *name);         /* -1: not in a slot */
int cart_slot_free(int kind);                         /* the lowest empty slot, -1 if all are taken */
bool cart_slot_set(int kind, const char *name, int slot, char *err, int errlen);  /* slot -1: out of its slot.
                                                         a file already in that slot moves to name's old one; writes header.txt */
void cart_slot_rename(int kind, const char *from, const char *to);   /* a file was renamed: its slot follows */
void cart_slot_forget(int kind, const char *name);    /* a file was deleted */

/* runs the loaded cart; returns 0 if it ended normally, 1 on error, 2 if stopped with Esc,
 * 3 if stopped with Ctrl+R (the caller runs it again).
 * Error text is appended to the shell through shell_print. */
int cart_run(void);
extern bool in_cart;

/* where the last failed run stopped, e.g. "main.gb", 12, "Array index out of bounds" */
extern char cart_err_file[256];
extern int cart_err_line;
extern char cart_err_msg[256];
bool cart_create(const char *name, char *err, int errlen);   /* NEW: a folder with a starter main.gb */
bool cart_new_untitled(char *err, int errlen);             /* a starter cart in a scratch folder */
bool cart_save_as(const char *name, bool overwrite, char *err, int errlen); /* SAVE name: the untitled cart joins the carts folder */
bool cart_copy_to(const char *name, bool overwrite, char *err, int errlen); /* SAVE name on a named cart: copy it there and switch to the copy */
bool cart_rename(const char *name, char *err, int errlen);  /* RENAME name: its folder (and save data) get the new name */
bool cart_exists(const char *name);                         /* a cart folder with this name is in the carts folder */
void cart_discard_scratch(void);                            /* remove the untitled cart's scratch folder */
const char *cart_scratch_dir(void);                         /* "" when there is none */
/* the untitled cart kept between launches: its files in <settings folder>/untitled */
bool cart_keep_untitled(char *err, int errlen);             /* at quit: copy the scratch folder there */
bool cart_restore_untitled(char *err, int errlen);          /* at launch: the kept one as the untitled cart */
bool cart_kept_untitled(void);                              /* there is one to restore */
void cart_forget_untitled(void);                            /* remove it */
bool cart_untitled_restored(void);                          /* the untitled cart came back from an earlier launch */

/* ---- res.c: resource files, documents and the run-time slots ---- */
bool res_parse_legacy_sound(const char *path, SoundBank *b, char *err, int errlen);   /* cart.c: the old sfx .txt */
bool res_parse_legacy_music(const char *path, Song *m, char *err, int errlen);        /* cart.c: the old music .txt */
bool res_parse_legacy_tiles(const char *path, Tileset *t, char *err, int errlen);
bool res_parse_legacy_map(const char *path, TileMap *m, char *err, int errlen);
void *res_new(int kind);                       /* an empty resource */
void *res_copy(int kind, const void *p);       /* a deep copy */
void res_free(int kind, void *p);
bool res_name_ok(const char *name);
void res_path(int kind, const char *name, char *out, size_t n);   /* cart.dir/tiles/NAME.g64 ... */
bool map_resize(TileMap *m, int w, int h);     /* in cells; keeps what still fits */
static inline uint16_t map_cell(const TileMap *m, int x, int y) {
    return m && x >= 0 && y >= 0 && x < m->w && y < m->h ? m->cells[y * m->w + x] : MAP_EMPTY;
}

void docs_reset(void);                          /* forget every document (a new cart is loading) */
bool docs_load_defaults(char *err, int errlen); /* open the default-named files, converting old ones */
Doc *doc_find(int kind, const char *name);      /* already open */
Doc *doc_open(int kind, const char *name, char *err, int errlen);   /* open, reading the file if needed */
Doc *doc_create(int kind, const char *name, char *err, int errlen); /* a new, empty, unsaved file */
Doc *doc_active(int kind);                      /* the editor's file (made empty with the default name if none) */
void doc_set_active(Doc *d);
void doc_touch(int kind);                       /* the editor changed its file */
bool doc_save(Doc *d, char *err, int errlen);
bool doc_rename(int kind, const char *name, const char *to, char *err, int errlen);
bool doc_delete(int kind, const char *name, char *err, int errlen);
bool docs_dirty(int kind);                      /* kind -1: any */
bool docs_save_all(int kind, char *msg, int msglen);   /* kind -1: all; msg lists what was saved or the error */
void docs_emergency_save(void);
void docs_flush(void);                          /* the untitled cart at quit: write changed files into its scratch folder */
void docs_bind(void);                           /* point cur_* at the editors' files */
int docs_list(int kind, const char **names, int max);   /* open and on-disk names, sorted */

void rt_begin(void);                            /* a cart starts: slot 0 gets the default files */
void rt_end(void);                              /* the cart stopped: free every slot */
bool rt_load(int kind, int slot, const char *name, char *err, int errlen);   /* name NULL: free the slot */
bool rt_swap(int kind, int slot, char *err, int errlen);
int rt_current(int kind);

/* ---- synth.c: the sound chip (no SDL here; platform.c feeds it to the device) ---- */
void synth_defaults(SoundBank *b);          /* default waves and empty sfx */
void synth_default_wave(int w, uint8_t *out);
void synth_default_sfx(Sfx *s);
void pitch_name(int pitch, char out[4]);    /* 24 -> "C-4" */
void synth_mix(int16_t *out, int n);        /* render n mono samples at SYNTH_RATE */
#define SYNTH_RATE 44100
int synth_sfx(int n, int voice);            /* voice -1 = any free one; returns the voice */
void synth_note(int voice, int pitch, int wave, int vol, int ticks);   /* ticks 0 = until stopped */
void synth_stop(int voice);                 /* -1 = all */
int synth_voice_sfx(int voice);             /* the sfx a voice plays, -1 none, -2 a note */
int synth_voice_step(int voice);            /* the step a voice's sfx is on */
void synth_music(int pos, int loop_pattern);  /* play from order entry pos; loop_pattern >= 0: just that pattern, forever */
void synth_music_stop(void);
void synth_set_volume(float all, float music, float sfx);   /* 0-1 each (callers hold audio_lock) */
int synth_music_pos(void);                  /* order entry playing, -1 = stopped */
int synth_music_pattern(void);              /* pattern playing, -1 = stopped */
int synth_music_row(void);
void music_defaults(Song *m);
void synth_forget(const void *bank);        /* a bank is being freed: stop what plays from it */
void audio_lock(void);                      /* platform.c: hold off the audio thread */
void audio_unlock(void);
extern const char ge_pixel_chars[];

/* ---- zlib.c: deflate and gzip, no library ---- */
uint8_t *ge_inflate(const uint8_t *in, size_t inlen, size_t limit, size_t *outlen, size_t *used, const char **err);
uint8_t *ge_deflate(const uint8_t *in, size_t n, size_t *outlen);
uint8_t *ge_gunzip(const uint8_t *in, size_t n, size_t limit, size_t *outlen, const char **err);
uint8_t *ge_gzip(const uint8_t *in, size_t n, size_t *outlen);
/* ---- archive.c: zipped carts (.zip, .tar.gz, .tgz, .tar), unpacked into a cart folder on LOAD ---- */
typedef struct { char title[128], author[128], version[32]; bool ok; } CartStub;   /* ok: it has a main.gb */
bool archive_name(const char *file);                    /* ends in .zip, .tar.gz, .tgz or .tar */
bool archive_find(const char *name, char *out, size_t n);   /* "rocket" or "rocket.zip" -> the archive in the carts folder */
void archive_cart_name(const char *file, char *out, size_t n);  /* "Rocket (1).zip" -> "Rocket" */
bool archive_stub(const char *file, CartStub *st);      /* its header.txt, from the cache when the archive is unchanged */
bool archive_read_stub(const char *file, CartStub *st); /* the same, always read from the file (the BBS server checks uploads) */
uint8_t *archive_member(const char *file, const char *name, size_t *len, char *err, int errlen);  /* one file of it, malloc'd */
bool archive_unpack(const char *file, const char *name, char *out_dir, int outlen, char *err, int errlen);
bool cart_bundled_name(const char *rel);                /* "main.gb", "tiles/x.g64": one of a cart's own files */
int cart_file_list(const char *dir, char **names, int max);  /* those files in a folder, sorted, strdup'd; -1 = unreadable */
/* a cart folder's own files, inside the folder `top`, as .zip (or tgz: .tar.gz) bytes, malloc'd */
uint8_t *archive_pack(const char *dir, const char *top, bool tgz, size_t *len, char *err, int errlen);
bool cart_export(const char *path, char *out_path, int outlen, char *err, int errlen);   /* EXPORT [file]: zip the cart */
/* ---- export.c: standalone games (a player runtime with the cart packed in) ---- */
typedef void (*ExportLog)(const char *line, bool error);
/* targets: "linux", "windows", "web" or "all" (several may be given, space separated);
 * outdir NULL = exports/<cart>. Returns false if any target failed. */
bool game_export(const char *targets, const char *outdir, ExportLog log);
int player_main(int argc, char **argv);
extern char player_errors[2048];   /* what the cart printed as errors (the player shows it) */

/* ---- web.c: the browser build (no-ops elsewhere) ---- */
void web_offer_download(const char *path);   /* hand a file to the browser as a download */
bool web_take_dropped(char *path, size_t n); /* a file the user dropped or uploaded, if any */
void web_pick_file(void);                    /* open the browser's file picker (UPLOAD) */

/* ---- save.c: each cart's save data, kept outside the cart ---- */
const char *save_dir(void);
bool save_key_ok(const char *key);
char *save_load(const char *key);                          /* malloc'd, NULL if not saved */
const char *save_store(const char *key, const char *value);   /* "" removes; returns an error or NULL */

/* ---- shell.c ---- */
enum { MODE_SHELL, MODE_EDITOR, MODE_TILES, MODE_MAP, MODE_SOUND, MODE_MUSIC, MODE_FONT, MODE_PALETTE, MODE_SETTINGS, MODE_BROWSE, MODE_HELP, MODE_HEADER, MODE_BBS };
extern int ui_mode;
void shell_init(void);
void shell_print(const char *s, int color);
void shell_log(const char *s, int color);     /* to the console's lines only: no stdout */
void shell_exec(const char *line);
void shell_exec_discarding(const char *line);  /* shell_exec, answering Y to "discard them?" */
void shell_import_png(const char *file, const char *name);   /* IMPORT file.png [name], or a dropped PNG */
void shell_frame(void);
void ui_run_from_editor(void);   /* save, run, then land in the console, or (stop_to_console off) back in this editor */
extern bool shell_quit;
bool ui_global_key(const KeyEvent *ev);   /* F1 help, F8 tree, F10 settings: true if used */
void ui_tree_button(void);                /* the file tree's toggle, at the view's top left */
int ui_draw_tabs(void);                   /* the editors' top bar; returns the x after the tabs */
#define UI_NICONS 25                      /* the top bar's icons, from media/mono-1.png: shell code tiles map sound music font palette, save, save all, run, then: */
#define UI_ICON_MORE 11                   /* cut-off bar text's mark (ui_bar_text) */
#define UI_ICON_TREE 12                   /* the file tree's button (ui_tree_button) */
#define UI_ICON_FULLSCREEN 13             /* the top bar's fullscreen toggle (F11) */
#define UI_ICON_QUIT 14                   /* the top bar's quit button (EXIT) */
#define UI_ICON_BROWSE 15                 /* the top bar's cart browser button (BROWSE), right of the shell's */
#define UI_ICON_TILE_TOOLS 16             /* the tile editor's 6 tools then 3 actions; '.' there is the button, no '+' */
extern const char *const ui_icons[UI_NICONS][10];   /* code_fonts.c; '.' clear '+' button '#' picture 'o' shadow */
#define STATUS_CLOSE_W (FONT_W + 4)       /* the status message's close button, at the bar's right end */
bool ui_status_close(int y);              /* draws it on the bar at y; true if clicked */
int ui_bar_text(const char *s, int x, int y, int end, int color);   /* bar text cut at end with "...", whole on hover */
void ui_text_panel(const char *s, int bottom, int color);           /* s wrapped in a panel ending at y = bottom */
#define BAR_END (UI_W - 2)                                     /* where bar text may run to */
#define STATUS_BAR_END (UI_W - STATUS_CLOSE_W - 2)             /* ... with a status's close button there */
void ui_switch(int mode);
bool ui_unsaved(void);                    /* code or any resource changed and not saved */
bool ui_save_all(void);
void ui_save_all_note(void);               /* the same, said in the editors' top bar (Ctrl+Shift+S, its button) */

/* ---- tree.c: the file tree left of the editors ---- */
extern bool tree_open;
#define TREE_W 72
void ui_editor_frame(void);               /* the tree and the editor of ui_mode */
void tiles_doc_changed(void);             /* the tile editor's file was switched */
void map_doc_changed(void);
void sound_doc_changed(void);
void music_doc_changed(void);
void font_doc_changed(void);
void palette_doc_changed(void);

/* ---- tiles_editor.c, map_editor.c ---- */
void tiles_frame(void);
void tiles_selection(int *tile, int *w, int *h); /* the tile editor's selected tile and block size in tiles */
void tiles_select(int tile, int w, int h);  /* select a picked w x h block in the tile editor */
bool tiles_import(const char *path, const char *name, char *msg, int msglen);   /* IMPORT file.png: a PNG into tiles/NAME */
/* ---- png.c: reading PNGs ---- */
uint8_t *png_read_rgba(const char *path, int *w, int *h, char *err, int errlen);   /* malloc'd w*h*4 RGBA, NULL on error */
uint8_t *png_decode_rgba(const uint8_t *png, size_t n, const char *name, int *w, int *h, char *err, int errlen);   /* the same, from bytes in memory */
int png_shade(const uint8_t *rgba, bool *exact);   /* an RGBA pixel's brightness as a shade 0-255 (exact: it was grey); CLEAR if it's mostly see-through */
bool png_to_tileset(const char *path, Tileset *ts, char *msg, int msglen);  /* msg: what came in, or the error */
bool png_write_rgba(const char *path, int w, int h, const uint8_t *rgba);   /* platform.c */
void map_frame(void);
void sound_frame(void);
void music_frame(void);
void font_frame(void);                    /* font_editor.c */
void palette_frame(void);                 /* palette_editor.c */
void browse_frame(void);
void browse_open(void);
void bbs_open(const char *arg);           /* bbs.c: BBS [address[:port]]: call a BBS */
void bbs_frame(void);

/* ---- editor.c ---- */
bool editor_open(void);          /* the editor shows a file of the cart (main.gb at first) */
bool editor_open_file(const char *name);  /* edit another .gb file of the cart (beside main.gb) */
const char *editor_file(void);            /* the .gb file being edited, "" if none */
const char *code_name(const char *file);  /* "main.gb" -> "main": code is always .gb, so the editors don't show it */
bool editor_file_modified(const char *name);
int editor_open_files(const char *names[], int max);         /* every .gb file with a buffer, saved or not */
bool editor_rename_file(const char *name, const char *to);   /* a buffer follows its file's new name */
void editor_close_file(const char *name);                    /* drop a buffer (its file was deleted) */
void editor_frame(void);
bool editor_save(void);
bool editor_modified(void);
bool editor_flush(void);                  /* write main.gb for a run, without counting it as saved */
void editor_follow_cart(void);            /* the cart moved folders (SAVE name) */
void editor_forget(void);
void editor_show_error(int line, const char *msg);
void editor_emergency_save(void);
bool editor_word_at_cursor(char *out, size_t n);   /* the token under the cursor (for F1): a name, or a kind like "numbers" */
void editor_color_code(const char *s, int n, uint8_t *col);   /* syntax colors for one line of code (help's examples) */

/* ---- help.c: the manual, in the console (F1) ---- */
void help_frame(void);
bool help_open_word(const char *word, bool exact_only);  /* open the page for a word; false if there is none */
void help_open_context(void);             /* F1: the page for what's under the cursor in the editor (or the editor's page) */
void help_open_shell(const char *line);   /* F1 in the shell: the index (narrowed to the command being typed) */
void help_close(void);                    /* back to where F1 was pressed */
void help_index(void);                    /* F1 in the help: every page's names, A to Z (F1 again: back to the page) */
int help_check(void);                     /* --help-check: prints what has no page; returns how many */

/* ---- named colors (indices into the 6-bit palette: r*16 + g*4 + b) ---- */
#define RGB6(r, g, b) ((r) * 16 + (g) * 4 + (b))
enum {
    COL_BLACK = RGB6(0, 0, 0), COL_WHITE = RGB6(3, 3, 3), COL_GREY = RGB6(2, 2, 2),
    COL_DARK_GREY = RGB6(1, 1, 1), COL_RED = RGB6(3, 0, 0), COL_GREEN = RGB6(0, 3, 0),
    COL_BLUE = RGB6(0, 0, 3), COL_YELLOW = RGB6(3, 3, 0), COL_CYAN = RGB6(0, 3, 3),
    COL_MAGENTA = RGB6(3, 0, 3), COL_ORANGE = RGB6(3, 2, 0), COL_BROWN = RGB6(2, 1, 0),
    COL_PINK = RGB6(3, 2, 2), COL_PURPLE = RGB6(2, 0, 3), COL_NAVY = RGB6(0, 0, 1),
    COL_DARK_GREEN = RGB6(0, 1, 0), COL_SKY = RGB6(1, 2, 3), COL_LIME = RGB6(2, 3, 0),
};

/* ---- settings.c: the console's settings (settings.txt) and the editors' color theme ----
 * The shell and editors are drawn in one family of blues: RGB6(0, 0, 1) for
 * backgrounds, (0, 1, 2) for bars, (1, 2, 3) for highlights, (2, 3, 3) for text.
 * UI_RGB is RGB6 for that chrome: a theme turns each of those blues into its
 * own shade of another color (swapping channels keeps every shade distinct).
 * Colors outside the family (yellow, red, the code editor's syntax colors)
 * and everything a cart draws are left alone. */
enum { THEME_BLUE, THEME_GREEN, THEME_ORANGE, THEME_GREY, NTHEMES };
extern int ui_theme;
extern const char *const theme_names[NTHEMES];
static inline int ui_rgb(int r, int g, int b) {
    if (!(b >= g && g >= r && b > r)) return RGB6(r, g, b);
    switch (ui_theme) {
        case THEME_GREEN: return RGB6(r, b, g);
        case THEME_ORANGE: return RGB6(b, g, r);
        case THEME_GREY: return RGB6(g, g, g);
        default: return RGB6(r, g, b);
    }
}
#define UI_RGB(r, g, b) ui_rgb(r, g, b)
static inline int ui_col(int c) { return ui_rgb(c >> 4, (c >> 2) & 3, c & 3); }   /* a palette index, themed */
int theme_find(const char *name);         /* -1 if not a theme ("white" and "gray" mean grey) */
bool theme_set(int theme, char *err, int errlen);   /* use it from now on, and keep it in settings.txt */
#define VOLUME_MAX 10
typedef struct {
    int volume, music_volume, sfx_volume;   /* 0-10: all sound, then music and sound effects on top */
    bool fullscreen;
    int scale;                              /* the window: 1-8 screen pixels per console pixel */
    int indent;                             /* the code editor's Enter: INDENT_SMART, _AUTO or _NONE */
    int tile_right;                         /* the tile editor's right button: RIGHT_EYEDROP or RIGHT_COLOR_B */
    int code_font;                          /* the code editor's font: CODE_FONT_TINY ... _HUGE */
    int ui_font;                            /* the shell's and editors' font: UI_FONT_NORMAL or _BOLD */
    /* post-processing effects (postfx.c): how the screen is shown, never what is drawn */
    int fx_crt;                             /* 0-100: CRT screen bending */
    int fx_tint;                            /* 0-359: hue shift, in degrees */
    int fx_saturation;                      /* 0-100: 0 is grey, 100 the console's own colors */
    int fx_scanlines;                       /* 0-100: 100 makes every scanline gap black (not at 1x) */
    int fx_burn;                            /* 0-FX_BURN_MAX: how slowly lit pixels fade out */
    int fx_bleed;                           /* 0-100: how far each color smears to the right */
    bool cart_fx;                           /* a running cart's header.txt fx_ lines take over these (postfx_cart) */
    bool stop_to_console;                   /* a stopped cart lands in the console; off: in the editor it ran from */
    char bbs_handle[17];                    /* the name the BBS shows on your posts and uploads */
    char bbs_key[65];                       /* the handle's password, as a key (bbs.h): "" if it has none */
    char last_cart[4096];                   /* the cart open at the last quit: its folder, "untitled", or "" */
} Settings;
#define FX_BURN_MAX 80
enum { INDENT_SMART, INDENT_AUTO, INDENT_NONE, NINDENTS };
extern const char *const indent_names[NINDENTS];
enum { RIGHT_EYEDROP, RIGHT_COLOR_B, NRIGHTS };
extern const char *const tile_right_names[NRIGHTS];   /* as settings.txt writes them */
/* the code editor's fonts, smallest first ("normal" is sys_font; all from media/fonts, font.c) */
enum { CODE_FONT_TINY, CODE_FONT_SMALL, CODE_FONT_NORMAL, CODE_FONT_LARGE, CODE_FONT_HUGE, NCODEFONTS };
extern const char *const code_font_names[NCODEFONTS];   /* "tiny", "small", "normal", "large", "huge" */
extern Font code_font_tiny, code_font_small, code_font_large, code_font_huge;   /* font.c, from media/fonts */
const Font *code_font(void);                            /* settings.code_font's */
/* the shell's and editors' font: normal is sys_font, bold code_font_large (both 6 x 10, so
 * nothing moves). It's what text is drawn in when ds.font is NULL; a game draws in its own
 * font or sys_font, never this (api.c), so it looks the same whatever the setting */
enum { UI_FONT_NORMAL, UI_FONT_BOLD, NUIFONTS };
extern const char *const ui_font_names[NUIFONTS];       /* "normal", "bold" */
const Font *ui_font(void);
extern Settings settings;
void settings_load(void);                 /* read settings.txt (before the window opens), and use its sound levels */
bool settings_save(char *err, int errlen);   /* write settings.txt, and use the sound levels from now on */
void settings_folder(char *out, size_t n);   /* the folder settings.txt is in */
void settings_frame(void);                /* settings_screen.c: the settings screen (F10) */
void settings_open(void);                 /* from wherever you are; settings_frame_close() goes back there */
void settings_frame_close(void);
void header_frame(void);                  /* header_screen.c: the cart's title, author and version (HEADER) */
void header_open(void);                   /* from wherever you are; Esc goes back there */
/* postfx.c: the post-processing effects, applied when the frame is shown (and in F12 screenshots) */
int postfx_scale(int k);                  /* at k screen pixels per console pixel: the size to render the
                                           * frame at (k or a divisor of it), or 0 if no effect is on */
void postfx_render(uint32_t *out, int pitch, int s);   /* the frame at s x the screen, ARGB, pitch in bytes */
void postfx_redraw(uint32_t *out, int pitch, int s);   /* the last frame again, without a new burn step */
void postfx_map_mouse(int *x, int *y);    /* the console pixel under a pointer on the bent screen */
void postfx_unmap_mouse(double *x, double *y);   /* the other way: where a console point is on the bent screen */
void postfx_reset(void);                  /* forget the burn-in (a new picture) */
/* the effects by number, as settings.txt and header.txt name them ("fx_crt" ...), with their ranges */
enum { PFX_CRT, PFX_TINT, PFX_SAT, PFX_SCAN, PFX_BURN, PFX_BLEED, NPFX };
extern const struct PostfxKey { const char *key; int lo, hi; bool wrap; } postfx_keys[NPFX];
int postfx_key(const char *key);          /* its PFX_ number, or -1 */
int postfx_clamp(int which, int n);       /* n into that effect's range (tint wraps around) */
/* a running cart's own look (header.txt's fx_ lines): for each effect a value, or -1 for the
 * player's. It's used over settings.fx_* until postfx_cart(NULL), unless settings.cart_fx is off;
 * settings themselves never change, so nothing of it reaches settings.txt */
void postfx_cart(const int *fx);
int platform_pixel_scale(void);           /* screen pixels per console pixel right now */

#endif
