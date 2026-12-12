/* F9: a GIF of the window, 30 frames a second, at most 30 seconds.
 *
 * The GIF is the picture the window shows (effects and dither included) at
 * the window's whole-number scale when the recording starts, like an F12
 * screenshot. Every other frame is captured: the main thread only copies the
 * small "source" picture (the one the renderer scales up by a whole number),
 * and a second thread does the rest, so a cart keeps its speed:
 *   - a frame that matches the last one is skipped (the last one lasts longer),
 *   - otherwise only the rectangle that changed is written,
 *   - its colors: exact when it has 256 or fewer (always so without effects:
 *     the console has 64), otherwise a median cut down to 256,
 *   - LZW, scaling up as it goes.
 * A frame is written once the next one arrives, since GIF puts a frame's
 * delay before its pixels. If the encoder falls behind, frames are dropped
 * and the ones kept last longer: the GIF still plays in real time. */
#include "engine.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GIF_FPS 30
#define GIF_MAX_MS 30000
#define QUEUE_BYTES (64u << 20)         /* frames waiting for the encoder: at most this much memory */

typedef struct { uint32_t *px; Uint32 ms; } QFrame;

static struct {
    bool on;
    FILE *f;
    char path[1100];
    int bw, bh, k;                      /* the source picture, and the whole-number scale up from it */
    Uint32 start;                       /* SDL_GetTicks() at the start */
    long next_frame;                    /* frame_count of the next capture */
    /* the queue (main thread -> encoder) */
    SDL_Thread *thread;
    SDL_mutex *lock;
    SDL_cond *cond;
    QFrame *q;
    int qcap, qhead, qn;
    bool stopping;
    /* the encoder's own */
    uint32_t *prev;                     /* the last frame written */
    uint8_t *idx;                       /* the changed rectangle, as palette indices */
    uint8_t *pend;                      /* the frame waiting for its delay, encoded */
    size_t pend_n, pend_cap;
    Uint32 pend_ms;
    int frames;
    bool failed;
} G;

/* ---- the output, a byte buffer ---- */
static void put(uint8_t b) {
    if (G.pend_n == G.pend_cap) {
        size_t cap = G.pend_cap ? G.pend_cap * 2 : 1 << 16;
        uint8_t *p = realloc(G.pend, cap);
        if (!p) { G.failed = true; return; }
        G.pend = p;
        G.pend_cap = cap;
    }
    G.pend[G.pend_n++] = b;
}
static void put16(int v) { put((uint8_t)v); put((uint8_t)(v >> 8)); }

/* ---- colors: up to 256 for a rectangle ---- */
typedef struct { uint32_t rgb[256]; int n; } Pal;

/* exactly the colors used, if there are 256 or fewer: a small open hash */
static bool exact_palette(const uint32_t *px, int x0, int y0, int w, int h, Pal *pal) {
    enum { HN = 1024 };
    uint32_t key[HN];
    int16_t val[HN];
    memset(val, -1, sizeof val);
    pal->n = 0;
    uint32_t last = 0xFFFFFFFFu;
    int lasti = 0;
    for (int y = 0; y < h; y++) {
        const uint32_t *row = px + (size_t)(y0 + y) * G.bw + x0;
        uint8_t *out = G.idx + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            uint32_t c = row[x] & 0xFFFFFF;
            if (c != last) {
                uint32_t h1 = (c * 2654435761u) >> 22;
                while (val[h1] >= 0 && key[h1] != c) h1 = (h1 + 1) & (HN - 1);
                if (val[h1] < 0) {
                    if (pal->n == 256) return false;
                    key[h1] = c;
                    val[h1] = (int16_t)pal->n;
                    pal->rgb[pal->n++] = c;
                }
                last = c;
                lasti = val[h1];
            }
            out[x] = (uint8_t)lasti;
        }
    }
    return true;
}

/* more than 256 colors (effects): median cut over a 5-bits-a-channel histogram */
typedef struct { int lo[3], hi[3]; uint32_t n; } Box;

static uint32_t box_count(const uint32_t *hist, Box *b) {
    uint32_t n = 0;
    for (int r = b->lo[0]; r <= b->hi[0]; r++)
        for (int g = b->lo[1]; g <= b->hi[1]; g++)
            for (int bl = b->lo[2]; bl <= b->hi[2]; bl++) n += hist[r << 10 | g << 5 | bl];
    return n;
}

static void box_shrink(const uint32_t *hist, Box *b) {   /* tight around the colors in it */
    int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
    for (int r = b->lo[0]; r <= b->hi[0]; r++)
        for (int g = b->lo[1]; g <= b->hi[1]; g++)
            for (int bl = b->lo[2]; bl <= b->hi[2]; bl++)
                if (hist[r << 10 | g << 5 | bl]) {
                    int v[3] = {r, g, bl};
                    for (int i = 0; i < 3; i++) { if (v[i] < lo[i]) lo[i] = v[i]; if (v[i] > hi[i]) hi[i] = v[i]; }
                }
    memcpy(b->lo, lo, sizeof lo);
    memcpy(b->hi, hi, sizeof hi);
}

static void median_cut(const uint32_t *px, int x0, int y0, int w, int h, Pal *pal) {
    static uint32_t hist[32768];
    static uint8_t near[32768];
    static Box box[256];
    memset(hist, 0, sizeof hist);
    for (int y = 0; y < h; y++) {
        const uint32_t *row = px + (size_t)(y0 + y) * G.bw + x0;
        for (int x = 0; x < w; x++) {
            uint32_t c = row[x];
            hist[(c >> 9 & 0x7C00) | (c >> 6 & 0x3E0) | (c >> 3 & 31)]++;
        }
    }
    int nb = 1;
    box[0] = (Box){{0, 0, 0}, {31, 31, 31}, (uint32_t)w * h};
    box_shrink(hist, &box[0]);
    while (nb < 256) {
        /* split the box with the most pixels times its longest side */
        int best = -1, axis = 0;
        uint64_t score = 0;
        for (int i = 0; i < nb; i++)
            for (int a = 0; a < 3; a++) {
                if (box[i].hi[a] <= box[i].lo[a]) continue;
                uint64_t s = (uint64_t)box[i].n * (uint64_t)(box[i].hi[a] - box[i].lo[a]);
                if (s > score) { score = s; best = i; axis = a; }
            }
        if (best < 0) break;                            /* every box is one color */
        Box *b = &box[best], nb2 = *b;
        /* the plane where half the pixels are below */
        uint32_t half = b->n / 2, run = 0;
        int cut = b->lo[axis];
        for (int v = b->lo[axis]; v < b->hi[axis]; v++) {
            Box s = *b;
            s.lo[axis] = s.hi[axis] = v;
            run += box_count(hist, &s);
            cut = v;
            if (run >= half) break;
        }
        b->hi[axis] = cut;
        nb2.lo[axis] = cut + 1;
        b->n = box_count(hist, b);
        nb2.n = box_count(hist, &nb2);
        box_shrink(hist, b);
        box_shrink(hist, &nb2);
        box[nb++] = nb2;
    }
    /* each box's color: the pixel-weighted mean */
    pal->n = nb;
    for (int i = 0; i < nb; i++) {
        uint64_t s[3] = {0, 0, 0}, n = 0;
        for (int r = box[i].lo[0]; r <= box[i].hi[0]; r++)
            for (int g = box[i].lo[1]; g <= box[i].hi[1]; g++)
                for (int bl = box[i].lo[2]; bl <= box[i].hi[2]; bl++) {
                    uint32_t c = hist[r << 10 | g << 5 | bl];
                    s[0] += (uint64_t)c * r; s[1] += (uint64_t)c * g; s[2] += (uint64_t)c * bl; n += c;
                    near[r << 10 | g << 5 | bl] = (uint8_t)i;
                }
        if (!n) n = 1;
        uint32_t rgb = 0;
        for (int a = 0; a < 3; a++) {
            uint32_t v = (uint32_t)((s[a] * 255 * 2 / 31 + n) / (2 * n));   /* 0..31 -> 0..255, rounded */
            rgb = rgb << 8 | (v > 255 ? 255 : v);
        }
        pal->rgb[i] = rgb;
    }
    for (int y = 0; y < h; y++) {
        const uint32_t *row = px + (size_t)(y0 + y) * G.bw + x0;
        uint8_t *out = G.idx + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            uint32_t c = row[x];
            out[x] = near[(c >> 9 & 0x7C00) | (c >> 6 & 0x3E0) | (c >> 3 & 31)];
        }
    }
}

/* ---- LZW, with the rectangle scaled up by G.k as it goes ---- */
static struct { uint32_t acc; int bits; uint8_t blk[255]; int bn; } W;

static void flush_block(void) {
    if (!W.bn) return;
    put((uint8_t)W.bn);
    for (int i = 0; i < W.bn; i++) put(W.blk[i]);
    W.bn = 0;
}
static void emit(int code, int size) {
    W.acc |= (uint32_t)code << W.bits;
    W.bits += size;
    while (W.bits >= 8) {
        W.blk[W.bn++] = (uint8_t)W.acc;
        W.acc >>= 8;
        W.bits -= 8;
        if (W.bn == 255) flush_block();
    }
}

static void lzw(int w, int h, int min_size) {
    enum { HSIZE = 8192 };                          /* > 4096 codes: a short probe */
    static int32_t hkey[HSIZE];
    static int16_t hval[HSIZE];
    int clear = 1 << min_size, eoi = clear + 1, next, size;
    W.acc = 0; W.bits = 0; W.bn = 0;
    put((uint8_t)min_size);
#define RESET() do { memset(hval, -1, sizeof hval); next = eoi + 1; size = min_size + 1; } while (0)
    RESET();
    emit(clear, size);
    int k = G.k, ow = w * k, oh = h * k, cur = -1;
    for (int oy = 0; oy < oh; oy++) {
        const uint8_t *row = G.idx + (size_t)(oy / k) * w;
        for (int ox = 0; ox < ow; ox++) {
            int c = row[ox / k];
            if (cur < 0) { cur = c; continue; }
            int32_t key = cur << 8 | c;
            uint32_t hh = ((uint32_t)key * 2654435761u) >> 19;
            while (hval[hh] >= 0 && hkey[hh] != key) hh = (hh + 1) & (HSIZE - 1);
            if (hval[hh] >= 0) { cur = hval[hh]; continue; }
            emit(cur, size);
            if (next < 4096) {
                hkey[hh] = key;
                hval[hh] = (int16_t)next;
                if (next == 1 << size) size++;
                next++;
            } else {                                /* the table is full: start a new one */
                emit(clear, size);
                RESET();
            }
            cur = c;
        }
    }
#undef RESET
    if (cur >= 0) emit(cur, size);
    emit(eoi, size);
    if (W.bits) emit(0, 8 - W.bits);
    flush_block();
    put(0);
}

/* ---- frames ---- */
static int cs(Uint32 ms) { return (int)((ms + 5) / 10); }   /* centiseconds since the start, rounded */

/* the waiting frame goes to the file, lasting until ms */
static void write_pending(Uint32 ms) {
    if (!G.pend_n) return;
    int d = cs(ms) - cs(G.pend_ms);
    if (d < 2) d = 2;                       /* players treat 0 and 1 as slow: 2 is the shortest that works */
    if (d > 65535) d = 65535;
    uint8_t gce[8] = {0x21, 0xF9, 4, 1 << 2, (uint8_t)d, (uint8_t)(d >> 8), 0, 0};   /* disposal: leave it */
    if (fwrite(gce, 1, 8, G.f) != 8 || fwrite(G.pend, 1, G.pend_n, G.f) != G.pend_n) G.failed = true;
    G.pend_n = 0;
}

static void encode(const uint32_t *px, Uint32 ms) {
    /* what changed since the last frame written */
    int x0 = G.bw, y0 = G.bh, x1 = -1, y1 = -1;
    if (!G.frames) { x0 = y0 = 0; x1 = G.bw - 1; y1 = G.bh - 1; }
    else
        for (int y = 0; y < G.bh; y++) {
            const uint32_t *a = px + (size_t)y * G.bw, *b = G.prev + (size_t)y * G.bw;
            if (!memcmp(a, b, (size_t)G.bw * 4)) continue;
            int l = 0, r = G.bw - 1;
            while (a[l] == b[l]) l++;
            while (a[r] == b[r]) r--;
            if (l < x0) x0 = l;
            if (r > x1) x1 = r;
            if (y < y0) y0 = y;
            y1 = y;
        }
    if (x1 < 0) return;                     /* the same picture: the last frame just lasts longer */
    write_pending(ms);
    memcpy(G.prev, px, (size_t)G.bw * G.bh * 4);
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    Pal pal;
    if (!exact_palette(px, x0, y0, w, h, &pal)) median_cut(px, x0, y0, w, h, &pal);
    int bits = 1;
    while ((1 << bits) < pal.n) bits++;
    put(0x2C);                              /* the image: its rectangle, then a local color table */
    put16(x0 * G.k); put16(y0 * G.k); put16(w * G.k); put16(h * G.k);
    put((uint8_t)(0x80 | (bits - 1)));
    for (int i = 0; i < 1 << bits; i++) {
        uint32_t c = i < pal.n ? pal.rgb[i] : 0;
        put((uint8_t)(c >> 16)); put((uint8_t)(c >> 8)); put((uint8_t)c);
    }
    lzw(w, h, bits < 2 ? 2 : bits);
    G.pend_ms = ms;
    G.frames++;
}

static int encoder(void *ud) {
    for (;;) {
        SDL_LockMutex(G.lock);
        while (!G.qn && !G.stopping) SDL_CondWait(G.cond, G.lock);
        if (!G.qn) { SDL_UnlockMutex(G.lock); break; }
        QFrame fr = G.q[G.qhead];
        SDL_UnlockMutex(G.lock);
        encode(fr.px, fr.ms);                   /* the frame stays in the queue until it's done */
        SDL_LockMutex(G.lock);
        G.qhead = (G.qhead + 1) % G.qcap;
        G.qn--;
        SDL_UnlockMutex(G.lock);
    }
    return 0;
}

/* ---- the main thread's side ---- */
bool gif_recording(void) { return G.on; }

/* the picture the window shows, before the renderer's whole-number scaling */
static void source_size(int *rw, int *rh, int *k) {
    int ws = platform_pixel_scale(), s = postfx_scale(ws), r = s ? s : 1;
    *rw = SCREEN_W * r;
    *rh = SCREEN_H * r;
    *k = ws / r;
}

/* the window's picture as present() just rendered it (sw x sh, rows pitch bytes
 * apart), into the GIF's source size: squeezed if the window's scale changed */
static void grab(uint32_t *out, const void *pixels, int pitch, int sw, int sh) {
    int w = G.bw, h = G.bh;
    if (sw == w && sh == h)
        for (int y = 0; y < h; y++) memcpy(out + (size_t)y * w, (const uint8_t *)pixels + (size_t)y * pitch, (size_t)w * 4);
    else
        for (int y = 0; y < h; y++) {
            const uint32_t *row = (const uint32_t *)((const uint8_t *)pixels + (size_t)(y * sh / h) * pitch);
            for (int x = 0; x < w; x++) out[(size_t)y * w + x] = row[x * sw / w];
        }
}

bool gif_start(const char *path) {
    if (G.on) return false;
    memset(&G, 0, sizeof G);
    snprintf(G.path, sizeof G.path, "%s", path);
    source_size(&G.bw, &G.bh, &G.k);
    size_t fb_bytes = (size_t)G.bw * G.bh * 4;
    G.qcap = (int)(QUEUE_BYTES / fb_bytes);
    if (G.qcap < 2) G.qcap = 2;
    if (G.qcap > 32) G.qcap = 32;
    G.q = calloc((size_t)G.qcap, sizeof *G.q);
    G.prev = malloc(fb_bytes);
    G.idx = malloc((size_t)G.bw * G.bh);
    bool ok = G.q && G.prev && G.idx;
    for (int i = 0; ok && i < G.qcap; i++) ok = (G.q[i].px = malloc(fb_bytes)) != NULL;
    if (ok) ok = (G.f = fopen(path, "wb")) != NULL;
    if (ok) {
        int w = G.bw * G.k, h = G.bh * G.k;
        uint8_t head[13] = {'G', 'I', 'F', '8', '9', 'a', (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)h, (uint8_t)(h >> 8),
                            0x70, 0, 0};    /* no global colors: every frame brings its own */
        static const uint8_t loop[19] = {0x21, 0xFF, 11, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
                                         3, 1, 0, 0, 0};      /* play it forever */
        ok = w <= 65535 && h <= 65535 && fwrite(head, 1, 13, G.f) == 13 && fwrite(loop, 1, 19, G.f) == 19;
    }
    if (ok) {
        G.lock = SDL_CreateMutex();
        G.cond = SDL_CreateCond();
        if (G.lock && G.cond) G.thread = SDL_CreateThread(encoder, "gif", NULL);
        /* no thread (the web build): frames are encoded as they come */
    }
    if (!ok) {
        if (G.f) { fclose(G.f); remove(path); }
        for (int i = 0; G.q && i < G.qcap; i++) free(G.q[i].px);
        free(G.q); free(G.prev); free(G.idx);
        memset(&G, 0, sizeof G);
        return false;
    }
    G.on = true;
    G.start = SDL_GetTicks();
    G.next_frame = frame_count;
    return true;
}

/* each frame, with the picture present() just rendered (copied from there,
 * so effects aren't drawn twice): every other one goes to the GIF.
 * False once it's 30 seconds long: the caller stops it. */
bool gif_frame(const void *pixels, int pitch, int sw, int sh) {
    if (!G.on) return false;
    Uint32 ms = SDL_GetTicks() - G.start;
    if (ms >= GIF_MAX_MS) return false;
    if (frame_count < G.next_frame) return true;
    G.next_frame = frame_count + FPS / GIF_FPS;
    if (!G.thread) {
        grab(G.q[0].px, pixels, pitch, sw, sh);
        encode(G.q[0].px, ms);
        return true;
    }
    SDL_LockMutex(G.lock);
    bool room = G.qn < G.qcap;
    int slot = (G.qhead + G.qn) % G.qcap;
    SDL_UnlockMutex(G.lock);
    if (!room) return true;                     /* the encoder is behind: drop this one */
    grab(G.q[slot].px, pixels, pitch, sw, sh);  /* the encoder doesn't touch a slot outside the queue */
    G.q[slot].ms = ms;
    SDL_LockMutex(G.lock);
    G.qn++;
    SDL_CondSignal(G.cond);
    SDL_UnlockMutex(G.lock);
    return true;
}

/* finish the file: the frames still queued, the last frame's delay, the trailer */
bool gif_stop(void) {
    if (!G.on) return false;
    Uint32 ms = SDL_GetTicks() - G.start;
    if (ms > GIF_MAX_MS) ms = GIF_MAX_MS;
    if (G.thread) {
        SDL_LockMutex(G.lock);
        G.stopping = true;
        SDL_CondSignal(G.cond);
        SDL_UnlockMutex(G.lock);
        SDL_WaitThread(G.thread, NULL);
    }
    if (G.pend_n && ms < G.pend_ms + 20) ms = G.pend_ms + 20;
    write_pending(ms);
    put(0x3B);                                  /* the trailer, through the buffer like the rest */
    bool ok = !G.failed && G.frames && fwrite(G.pend, 1, G.pend_n, G.f) == G.pend_n;
    ok = fclose(G.f) == 0 && ok;
    if (!ok) remove(G.path);
    if (G.lock) SDL_DestroyMutex(G.lock);
    if (G.cond) SDL_DestroyCond(G.cond);
    for (int i = 0; i < G.qcap; i++) free(G.q[i].px);
    free(G.q); free(G.prev); free(G.idx); free(G.pend);
    G.on = false;
    return ok;
}

const char *gif_path(void) { return G.path; }
