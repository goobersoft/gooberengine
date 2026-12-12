/* Post-processing: what happens to a finished frame on its way to the window.
 * Nothing here changes fb, so carts, tests and --shot see the real picture
 * (each pixel's nearest color); the window and F12 screenshots show the
 * effects (settings.fx_*, or a running cart's own) and the dithering.
 *
 * The frame goes through two stages:
 *   1. color, at the console's own size: each of the 64 palette colors is
 *      tinted (a hue rotation) and desaturated once, into a lookup table; then
 *      screen burn lets each lit pixel fade out instead of going dark at once.
 *      A pixel's ink (fb_ink) has two colors, and both go through this.
 *   2. shape, at s screen pixels per console pixel: the dither, the CRT bend
 *      and the scanlines. Each screen pixel shows one of its console pixel's
 *      two colors, by a 4 x 4 ordered pattern laid over the screen pixels: so
 *      at 4x a pixel holds the whole pattern, and a shade looks the same
 *      wherever it is drawn. The bend and scanlines depend only on s and the
 *      settings, so every screen pixel's source pixel and shade are worked out
 *      once into a map, and a frame is one lookup per screen pixel. Last
 *      comes the bleed: along each screen row, every pixel keeps some of the
 *      color before it, so a bright pixel trails off to the right the way a
 *      composite video signal smears (and dithered shades blend into one).
 * The renderer then scales the result to the window (by a whole number, when
 * s is a divisor of the window's scale). A frame with no mixed inks and no
 * effects skips all this. */
#include "engine.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---------------------------------------------------------------- what is on */

/* The effects come from settings.fx_*, the player's; a running cart can set
 * its own in header.txt (cart.c reads them, postfx_cart hands them here).
 * fx is what this frame uses: the player's, with the cart's on top, worked out
 * again at each entry point, so nothing here reads settings.fx_* directly. */
const struct PostfxKey postfx_keys[NPFX] = {
    {"fx_crt", 0, 100, false}, {"fx_tint", 0, 359, true}, {"fx_saturation", 0, 100, false},
    {"fx_scanlines", 0, 100, false}, {"fx_burn", 0, FX_BURN_MAX, false}, {"fx_bleed", 0, 100, false},
};

int postfx_key(const char *key) {
    for (int i = 0; i < NPFX; i++) if (!strcasecmp(key, postfx_keys[i].key)) return i;
    return -1;
}

int postfx_clamp(int which, int n) {
    const struct PostfxKey *k = &postfx_keys[which];
    if (k->wrap) return ((n % (k->hi + 1)) + k->hi + 1) % (k->hi + 1);
    return n < k->lo ? k->lo : n > k->hi ? k->hi : n;
}

static int cart_fx[NPFX];
static bool cart_fx_on;

static struct { int crt, tint, sat, scan, burn, bleed; } fx;

static void fx_update(void) {
    int v[NPFX] = {settings.fx_crt, settings.fx_tint, settings.fx_saturation,
                   settings.fx_scanlines, settings.fx_burn, settings.fx_bleed};
    if (cart_fx_on && settings.cart_fx)
        for (int i = 0; i < NPFX; i++) if (cart_fx[i] >= 0) v[i] = cart_fx[i];
    fx.crt = v[PFX_CRT];
    fx.tint = v[PFX_TINT];
    fx.sat = v[PFX_SAT];
    fx.scan = v[PFX_SCAN];
    fx.burn = v[PFX_BURN];
    fx.bleed = v[PFX_BLEED];
}

/* headless (the tests): what a run's look comes to, when a cart sets one */
static void fx_log(const char *when) {
    if (!opt.headless) return;
    fx_update();
    printf("[fx] %s: crt %d tint %d saturation %d scanlines %d burn %d bleed %d\n",
           when, fx.crt, fx.tint, fx.sat, fx.scan, fx.burn, fx.bleed);
}

void postfx_cart(const int *v) {
    bool any = false, was = cart_fx_on;
    for (int i = 0; i < NPFX; i++) any |= (cart_fx[i] = v ? v[i] : -1) >= 0;
    if (any || was) postfx_reset();            /* the burn-in of one look must not trail into the other */
    cart_fx_on = any;
    if (any) fx_log(settings.cart_fx ? "the cart's" : "the cart's, but cart_fx = no");
    else if (was) fx_log("the player's again");
}

/* ---------------------------------------------------------------- color */

static uint32_t lut[NCOLORS];
static int lut_tint = -1, lut_sat = -1;

static int clamp255(double v) { return v < 0 ? 0 : v > 255 ? 255 : (int)(v + 0.5); }

static void build_lut(void) {
    if (lut_tint == fx.tint && lut_sat == fx.sat) return;
    lut_tint = fx.tint;
    lut_sat = fx.sat;
    /* a hue rotation that keeps brightness (the matrix of SVG's feColorMatrix hueRotate) */
    double a = lut_tint * M_PI / 180.0, c = cos(a), s = sin(a);
    double m[3][3] = {
        {0.213 + c * 0.787 - s * 0.213, 0.715 - c * 0.715 - s * 0.715, 0.072 - c * 0.072 + s * 0.928},
        {0.213 - c * 0.213 + s * 0.143, 0.715 + c * 0.285 + s * 0.140, 0.072 - c * 0.072 - s * 0.283},
        {0.213 - c * 0.213 - s * 0.787, 0.715 - c * 0.715 + s * 0.715, 0.072 + c * 0.928 + s * 0.072},
    };
    double sat = lut_sat / 100.0;
    for (int i = 0; i < NCOLORS; i++) {
        double in[3] = {(palette[i] >> 16) & 255, (palette[i] >> 8) & 255, palette[i] & 255}, out[3];
        for (int k = 0; k < 3; k++) out[k] = m[k][0] * in[0] + m[k][1] * in[1] + m[k][2] * in[2];
        double luma = 0.2126 * out[0] + 0.7152 * out[1] + 0.0722 * out[2];
        for (int k = 0; k < 3; k++) out[k] = luma + (out[k] - luma) * sat;
        lut[i] = (uint32_t)clamp255(out[0]) << 16 | (uint32_t)clamp255(out[1]) << 8 | (uint32_t)clamp255(out[2]);
    }
}

/* the frame in color, after tint, saturation and burn: each pixel's two
 * colors (rgb[0] its first, rgb[1] its second) and how many 16ths show the second */
static uint32_t rgb[2][SCREEN_H * SCREEN_W];
static uint8_t level[SCREEN_H * SCREEN_W];
static bool burn_valid;

void postfx_reset(void) { burn_valid = false; }

/* phosphor: a channel lights up at once but fades by `keep`/256 each frame,
 * so a pixel that went dark leaves a fading trail */
static inline uint32_t burn_in(uint32_t now, uint32_t was, uint32_t keep) {
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        uint32_t n = (now >> sh) & 255, w = (((was >> sh) & 255) * keep) >> 8;
        out |= (n > w ? n : w) << sh;
    }
    return out;
}

static void color_stage(void) {
    build_lut();
    int burn = fx.burn;
    bool fade = burn > 0 && burn_valid;
    uint32_t keep = (uint32_t)(burn * 256 / 100);
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++) {
            int i = y * SCREEN_W + x;
            Ink k = fb_ink[y][x];
            uint32_t a = lut[INK_LO(k)], b = lut[INK_HI(k)];
            level[i] = (uint8_t)INK_LV(k);
            if (fade) { a = burn_in(a, rgb[0][i], keep); b = burn_in(b, rgb[1][i], keep); }
            rgb[0][i] = a;
            rgb[1][i] = b;
        }
    burn_valid = burn > 0;
}

/* the dither: a 4 x 4 ordered (Bayer) pattern over the screen pixels; a pixel
 * shows its second color where the pattern is below its level */
static const uint8_t bayer[DITHER][DITHER] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

static inline uint32_t dithered(int i, int ox, int oy) {
    return rgb[bayer[oy & (DITHER - 1)][ox & (DITHER - 1)] < level[i]][i];
}

/* does any pixel of this frame mix two colors? */
static bool frame_mixed(void) {
    const Ink *k = &fb_ink[0][0];
    Ink any = 0;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) any |= k[i];
    if (!(any >> 12)) return false;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) if (k[i] >> 12) return true;
    return false;
}

/* ---------------------------------------------------------------- shape */

/* the CRT bend: a point on the screen (-1..1 each way) to the point of the
 * picture shown there. The middle of each edge stays put and the corners pull
 * in, so the picture bulges like the glass of a tube. */
static void bend(double u, double v, double *su, double *sv) {
    double k = fx.crt / 100.0 * 0.22;
    *su = u * (1 + k * v * v);
    *sv = v * (1 + k * u * u);
}

static int32_t *map;            /* per screen pixel: the picture pixel it shows, or -1 (outside, black) */
static uint8_t *shade;          /* per screen pixel: 255 lit .. 0 black (the scanlines) */
static int map_s, map_crt = -1, map_scan = -1;

static bool build_map(int s) {
    if (s == map_s && fx.crt == map_crt && fx.scan == map_scan) return true;
    int w = SCREEN_W * s, h = SCREEN_H * s;
    int32_t *m = realloc(map, sizeof *m * (size_t)w * h);
    if (!m) return false;
    map = m;
    uint8_t *sh = realloc(shade, (size_t)w * h);
    if (!sh) return false;
    shade = sh;
    map_s = s;
    map_crt = fx.crt;
    map_scan = fx.scan;
    /* scanlines darken the last screen row of each console row; at 1x there is no such row */
    uint8_t gap = (uint8_t)(255 - (s >= 2 ? map_scan * 255 / 100 : 0));
    double edge = (s - 1) / (double)s;
    for (int oy = 0; oy < h; oy++) {
        double v = (oy + 0.5) / h * 2 - 1;
        for (int ox = 0; ox < w; ox++) {
            size_t i = (size_t)oy * w + ox;
            double u = (ox + 0.5) / w * 2 - 1, su = u, sv = v;
            if (map_crt) bend(u, v, &su, &sv);
            if (su < -1 || su >= 1 || sv < -1 || sv >= 1) { map[i] = -1; shade[i] = 0; continue; }
            double sx = (su + 1) / 2 * SCREEN_W, sy = (sv + 1) / 2 * SCREEN_H;
            int ix = (int)sx, iy = (int)sy;
            map[i] = iy * SCREEN_W + ix;
            shade[i] = sy - iy >= edge ? gap : 255;
        }
    }
    return true;
}

/* the bleed: how much of the color to its left a screen pixel keeps, in
 * 256ths. At 100% a console pixel keeps 80% of the one before it; at s screen
 * pixels per console pixel each one keeps a^(1/s), so the trail is as long in
 * console pixels at every window size. */
static int bleed_s = -1, bleed_v = -1;
static uint32_t bleed_keep;

static uint32_t bleed_weight(int s) {
    if (s != bleed_s || fx.bleed != bleed_v) {
        bleed_s = s;
        bleed_v = fx.bleed;
        double a = bleed_v / 100.0 * 0.8;
        bleed_keep = a <= 0 ? 0 : (uint32_t)(pow(a, 1.0 / s) * 256 + 0.5);
        if (bleed_keep > 255) bleed_keep = 255;
    }
    return bleed_keep;
}

/* one step of the bleed: c, keeping `keep`/256 of the color before it (was) */
static inline uint32_t bleed_in(uint32_t c, uint32_t was, uint32_t keep) {
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        uint32_t n = (c >> sh) & 255, w = (was >> sh) & 255;
        out |= ((n * (256 - keep) + w * keep) >> 8) << sh;
    }
    return out;
}

int postfx_scale(int k) {
    fx_update();
    bool mixed = frame_mixed();
    bool shape = fx.crt > 0 || ((fx.scan > 0 || mixed) && k >= 2);
    bool color = fx.tint != 0 || fx.sat != 100 || fx.burn > 0 || fx.bleed > 0;
    if (fx.tint == 0 && fx.sat == 100 && fx.burn == 0) burn_valid = false;
    if (!shape) return color || mixed ? 1 : 0;
    if (k <= 4) return k < 1 ? 1 : k;
    /* big windows: a divisor of k keeps the renderer's last step a whole number
     * and saves work (8x is drawn at 4x, then doubled); a prime is drawn as it is */
    for (int d = 4; d >= 2; d--) if (k % d == 0) return d;
    return k;
}

void postfx_render(uint32_t *out, int pitch, int s) {
    fx_update();
    color_stage();
    postfx_redraw(out, pitch, s);
}

/* the shape stage again, from the colors the last postfx_render worked out:
 * the frame on screen, drawn once more (for a screenshot) without moving the
 * burn on a frame */
void postfx_redraw(uint32_t *out, int pitch, int s) {
    fx_update();
    uint32_t keep = bleed_weight(s);
    if (s == 1 && !fx.crt) {           /* color only: no map needed */
        for (int y = 0; y < SCREEN_H; y++) {
            uint32_t *row = (uint32_t *)((uint8_t *)out + (size_t)y * pitch), was = 0;
            for (int x = 0; x < SCREEN_W; x++) {
                uint32_t c = dithered(y * SCREEN_W + x, x, y);
                if (keep) c = was = bleed_in(c, was, keep);
                row[x] = 0xFF000000u | c;
            }
        }
        return;
    }
    if (!build_map(s)) return;
    int w = SCREEN_W * s, h = SCREEN_H * s;
    for (int oy = 0; oy < h; oy++) {
        uint32_t *row = (uint32_t *)((uint8_t *)out + (size_t)oy * pitch);
        const int32_t *m = map + (size_t)oy * w;
        const uint8_t *sh = shade + (size_t)oy * w;
        uint32_t was = 0;
        for (int ox = 0; ox < w; ox++) {
            uint32_t c = m[ox] < 0 ? 0 : dithered(m[ox], ox, oy), f = sh[ox];
            if (keep) c = was = bleed_in(c, was, keep);    /* the signal smears before the scanline gap darkens it */
            if (f != 255)
                c = (((c >> 16 & 255) * f / 255) << 16) | (((c >> 8 & 255) * f / 255) << 8) | ((c & 255) * f / 255);
            row[ox] = 0xFF000000u | c;
        }
    }
}

/* the way back: where on the bent screen console pixel (x, y) is shown, in
 * console pixels. bend() has no closed inverse, but it barely moves a point,
 * so a few steps of "unbend by the bend at the last guess" settle on it. */
void postfx_unmap_mouse(double *x, double *y) {
    fx_update();
    if (!fx.crt) return;
    double k = fx.crt / 100.0 * 0.22;
    double tu = *x / SCREEN_W * 2 - 1, tv = *y / SCREEN_H * 2 - 1, u = tu, v = tv;
    for (int i = 0; i < 20; i++) {
        double nu = tu / (1 + k * v * v), nv = tv / (1 + k * u * u);
        bool done = fabs(nu - u) < 1e-9 && fabs(nv - v) < 1e-9;
        u = nu; v = nv;
        if (done) break;
    }
    *x = (u + 1) / 2 * SCREEN_W;
    *y = (v + 1) / 2 * SCREEN_H;
}

void postfx_map_mouse(int *x, int *y) {
    fx_update();
    if (!fx.crt) return;
    double su, sv;
    bend((*x + 0.5) / SCREEN_W * 2 - 1, (*y + 0.5) / SCREEN_H * 2 - 1, &su, &sv);
    double sx = floor((su + 1) / 2 * SCREEN_W), sy = floor((sv + 1) / 2 * SCREEN_H);
    *x = sx < -1 ? -1 : sx > SCREEN_W ? SCREEN_W : (int)sx;
    *y = sy < -1 ? -1 : sy > SCREEN_H ? SCREEN_H : (int)sy;
}
