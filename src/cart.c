/* Folder cartridges.
 *
 *   mycart/
 *     main.gb      the program (may `include` other .gb files next to it)
 *     header.txt   title = ..., author = ..., version = ...       (optional)
 *                  slot tiles 0 = tileset  ...  what the game loads by itself
 *                  fx_crt = 40  ...   the cart's own post-processing while it runs
 *     tiles/       tilesets, NAME.g64                              (optional)
 *     maps/        maps, NAME.g64                                  (optional)
 *     sfx/         sound banks, NAME.g64                           (optional)
 *     music/       songs, NAME.g64                                 (optional)
 *
 * The cart's code is compiled by the GooberBASIC compiler and run on its VM;
 * the console API it calls is the native table in api.c. */
#include "engine.h"
#include "common.h"
#include "lexer.h"
#include "compiler.h"
#include "vm.h"
#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <unistd.h>
#include <limits.h>
#include <strings.h>
#include <sys/stat.h>
#include <SDL2/SDL.h>

Cart cart;
bool in_cart;

/* default pixel alphabet: character i is palette index i; '.' is transparent */
const char ge_pixel_chars[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ+*";

static bool is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static bool is_file(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }

/* the carts folder is `top`; CD moves into folders below it (`sub`), and
 * carts_root() is where DIR, LOAD, NEW and the rest look: top/sub */
static char top[PATH_MAX], sub[PATH_MAX], root[PATH_MAX + PATH_MAX];

void carts_root_set(const char *dir) { snprintf(top, sizeof top, "%s", dir); sub[0] = 0; }

static const char *carts_top(void) {
    if (top[0]) return top;
    const char *env = getenv("GOOBERENGINE_CARTS");
    if (env && is_dir(env)) { snprintf(top, sizeof top, "%s", env); return top; }
    if (is_dir("carts") && realpath("carts", top)) return top;
    char *base = SDL_GetBasePath();     /* folder of the executable */
    if (base) {
        snprintf(top, sizeof top, "%scarts", base);
        SDL_free(base);
        if (is_dir(top)) return top;
    }
    snprintf(top, sizeof top, ".");
    return top;
}

const char *carts_root(void) {
    if (sub[0]) snprintf(root, sizeof root, "%s/%s", carts_top(), sub);
    else snprintf(root, sizeof root, "%s", carts_top());
    return root;
}

const char *carts_subdir(void) { return sub; }

/* CD: "name" or "a/b" goes down, ".." up, "/" (or nothing) back to the top.
 * Only folders inside the carts folder, and not into a cart itself. */
bool carts_cd(const char *arg, char *err, size_t errn) {
    char next[PATH_MAX], part[PATH_MAX];
    snprintf(next, sizeof next, "%s", (*arg == '/' || *arg == '~' || !*arg) ? "" : sub);
    const char *p = arg;
    while (*p) {
        while (*p == '/' || *p == '\\') p++;
        size_t n = strcspn(p, "/\\");
        if (!n) break;
        snprintf(part, sizeof part, "%.*s", (int)n, p);
        p += n;
        if (!strcmp(part, ".") || !strcmp(part, "~")) continue;
        if (!strcmp(part, "..")) {
            if (!next[0]) { snprintf(err, errn, "already at the top of the carts folder"); return false; }
            char *slash = strrchr(next, '/');
            if (slash) *slash = 0; else next[0] = 0;
            continue;
        }
        size_t l = strlen(next);
        snprintf(next + l, sizeof next - l, "%s%s", l ? "/" : "", part);
        char dir[PATH_MAX * 2], main_gb[PATH_MAX * 2 + 16];
        snprintf(dir, sizeof dir, "%s/%s", carts_top(), next);
        if (!is_dir(dir)) { snprintf(err, errn, "no folder '%s'", part); return false; }
        snprintf(main_gb, sizeof main_gb, "%s/main.gb", dir);
        if (is_file(main_gb)) { snprintf(err, errn, "'%s' is a cart: LOAD or RUN it", part); return false; }
    }
    snprintf(sub, sizeof sub, "%s", next);
    return true;
}

/* RM and the browser's D: a folder here (a cart, or a folder of carts) and
 * everything in it, or a zipped cart. Only a plain name in the folder CD is
 * in, and never the loaded cart or a folder holding it. */
static bool remove_all(const char *p) {
    struct stat st;
#ifdef _WIN32
    if (stat(p, &st) != 0) return false;
#else
    if (lstat(p, &st) != 0) return false;      /* a link goes, not what it points to */
#endif
    if (!S_ISDIR(st.st_mode)) return remove(p) == 0;
    bool ok = true;
    DIR *d = opendir(p);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char q[PATH_MAX + 260];
        snprintf(q, sizeof q, "%s/%s", p, e->d_name);
        ok = remove_all(q) && ok;
    }
    if (d) closedir(d);
    return rmdir(p) == 0 && ok;
}

bool carts_can_remove(const char *name, char *err, size_t errn) {
    if (!*name) { snprintf(err, errn, "usage: RM folder"); return false; }
    if (strpbrk(name, "/\\:") || !strcmp(name, ".") || !strcmp(name, "..")) {
        snprintf(err, errn, "RM takes a name in this folder, not a path"); return false;
    }
    char p[PATH_MAX * 2 + 2], real[PATH_MAX];
    snprintf(p, sizeof p, "%s/%s", carts_root(), name);
    if (!is_dir(p) && !(is_file(p) && archive_name(name))) {
        snprintf(err, errn, is_file(p) ? "'%s' is not a folder or a zipped cart" : "no folder '%s'", name);
        return false;
    }
    if (cart.loaded && !cart.untitled && realpath(p, real)) {
        size_t n = strlen(real);
        if (!strncmp(cart.dir, real, n) && (cart.dir[n] == 0 || cart.dir[n] == '/' || cart.dir[n] == '\\')) {
            snprintf(err, errn, "'%s' %s the loaded cart: LOAD or NEW another first", name, cart.dir[n] ? "holds" : "is");
            return false;
        }
    }
    return true;
}

bool carts_remove(const char *name, char *err, size_t errn) {
    if (!carts_can_remove(name, err, errn)) return false;
    char p[PATH_MAX * 2 + 2];
    snprintf(p, sizeof p, "%s/%s", carts_root(), name);
    if (!remove_all(p)) { snprintf(err, errn, "could not delete all of %s", p); return false; }
    return true;
}

/* "name" -> carts/name ; a path to a folder (or to its main.gb) is used as is */
static bool resolve(const char *arg, char *out, size_t n) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s", arg);
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = 0;
    if (len > 8 && !strcmp(tmp + len - 8, "/main.gb")) tmp[len - 8] = 0;
    char cand[PATH_MAX + 16];
    snprintf(cand, sizeof cand, "%s/main.gb", tmp);
    if (!is_file(cand)) {
        snprintf(tmp, sizeof tmp, "%s/%s", carts_root(), arg);
        snprintf(cand, sizeof cand, "%s/main.gb", tmp);
        if (!is_file(cand)) return false;
    }
    if (!realpath(tmp, out)) snprintf(out, n, "%s", tmp);
    return true;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static FILE *open_in(const char *dir, const char *file) {
    char p[PATH_MAX + 64];
    snprintf(p, sizeof p, "%s/%s", dir, file);
    return fopen(p, "r");
}

static int slot_kind(const char *word);

/* header.txt was called cart.txt once: a cart that still has one gets it renamed
 * on load, so everything after reads and writes header.txt. If the rename fails
 * (a read-only folder), the old file is read where it is. */
static FILE *open_header(const char *dir) {
    FILE *f = open_in(dir, "header.txt");
    if (f) return f;
    char from[PATH_MAX + 64], to[PATH_MAX + 64];
    snprintf(from, sizeof from, "%s/cart.txt", dir);
    snprintf(to, sizeof to, "%s/header.txt", dir);
    if (rename(from, to) == 0) return fopen(to, "r");
    return fopen(from, "r");
}

static void load_meta(void) {
    FILE *f = open_header(cart.dir);
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        if (!strcasecmp(k, "title")) { if (*v) snprintf(cart.title, sizeof cart.title, "%s", v); }   /* empty: the folder's name */
        else if (!strcasecmp(k, "author")) snprintf(cart.author, sizeof cart.author, "%s", v);
        else if (!strcasecmp(k, "version")) snprintf(cart.version, sizeof cart.version, "%s", v);
        else if (!strcasecmp(k, "slots")) cart.slots_set = true;          /* "slots = none": every slot empty */
        else {
            char word[16];
            int n, kind;
            if (sscanf(k, "slot %15s %d", word, &n) != 2 || (kind = slot_kind(word)) < 0 || n < 0 || n >= NSLOTS) continue;
            if (!cart_valid_name(v) || strlen(v) >= sizeof cart.slot[0][0]) continue;
            snprintf(cart.slot[kind][n], sizeof cart.slot[0][0], "%s", v);
            cart.slots_set = true;
        }
    }
    fclose(f);
}

/* header.txt's fx_ lines (fx_crt = 40, fx_scanlines = 60 ...): the look the
 * cart was made for, used while it runs (postfx_cart) unless the player turned
 * that off (settings.cart_fx). An effect it doesn't name stays the player's
 * (-1). Read at each run, so a header changed outside the console counts. */
void cart_header_fx(int *fx) {
    for (int i = 0; i < NPFX; i++) fx[i] = -1;
    FILE *f = open_header(cart.dir);
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line), *eq = strchr(s, '='), *end;
        if (*s == '#' || !eq) continue;
        *eq = 0;
        int i = postfx_key(trim(s));
        char *v = trim(eq + 1);
        long n = strtol(v, &end, 10);
        if (i >= 0 && *v && !*end) fx[i] = postfx_clamp(i, (int)(n < -100000 ? -100000 : n > 100000 ? 100000 : n));
    }
    fclose(f);
}

/* ---- the slots the cart fills by itself when it runs ----
 * header.txt lists them, a line each:
 *   slot tiles 0 = tile-0       tiles/tile-0.g64 in tileset slot 0
 * (Code has no slots: main.gb runs and includes the rest. An older cart's
 * "slot code" lines are skipped, and go the next time the slots are written.)
 * A header.txt without any (an older cart, or one nobody changed the slots of)
 * gets the old rule: slot 0 of each resource kind holds its default-named file.
 * The first change writes that rule out as lines, and from then on header.txt
 * says it all ("slots = none" when every slot is empty). */
static int slot_kind(const char *word) {
    for (int k = 0; k < NRES; k++)
        if (!strcasecmp(word, res_dir[k])) return k;
    return -1;
}

const char *cart_slot_name(int kind, int slot) {
    if (kind < 0 || kind >= NRES || slot < 0 || slot >= NSLOTS) return NULL;
    if (!cart.slots_set)
        return slot != 0 ? NULL : doc_find(kind, res_default[kind]) ? res_default[kind]
             : doc_find(kind, res_old_default[kind]) ? res_old_default[kind] : NULL;
    return cart.slot[kind][slot][0] ? cart.slot[kind][slot] : NULL;
}

int cart_slot_of(int kind, const char *name) {
    for (int s = 0; s < NSLOTS; s++) {
        const char *n = cart_slot_name(kind, s);
        if (n && !strcmp(n, name)) return s;
    }
    return -1;
}

int cart_slot_free(int kind) {
    for (int s = 0; s < NSLOTS; s++)
        if (!cart_slot_name(kind, s)) return s;
    return -1;
}

static void slots_settle(void) {      /* the old rule becomes lines of its own */
    if (cart.slots_set) return;
    for (int k = 0; k < NRES; k++) {
        const char *n = cart_slot_name(k, 0);
        if (n) snprintf(cart.slot[k][0], sizeof cart.slot[0][0], "%s", n);
    }
    cart.slots_set = true;
}

static void put_slots(FILE *f) {
    if (!cart.slots_set) return;
    bool any = false;
    for (int k = 0; k < NRES; k++)
        for (int s = 0; s < NSLOTS; s++)
            if (cart.slot[k][s][0]) { fprintf(f, "slot %s %d = %s\n", res_dir[k], s, cart.slot[k][s]); any = true; }
    if (!any) fputs("slots = none\n", f);
}

static bool is_slot_line(const char *line) {
    while (isspace((unsigned char)*line)) line++;
    return !strncasecmp(line, "slot ", 5) || !strncasecmp(line, "slot\t", 5)
        || (!strncasecmp(line, "slots", 5) && (isspace((unsigned char)line[5]) || line[5] == '='));
}

/* header.txt again: the lines it had (title, comments, anything else) and the slots, last */
static bool write_slots(char *err, int errlen) {
    char path[PATH_MAX + 64], tmp[PATH_MAX + 80];
    snprintf(path, sizeof path, "%s/header.txt", cart.dir);
    snprintf(tmp, sizeof tmp, "%s/.header.txt.tmp", cart.dir);
    FILE *in = fopen(path, "r"), *out = fopen(tmp, "w");
    if (!out) {
        if (in) fclose(in);
        snprintf(err, (size_t)errlen, "could not write %s", path);
        return false;
    }
    if (in) {
        char line[512];
        while (fgets(line, sizeof line, in))
            if (!is_slot_line(line)) {
                fputs(line, out);
                if (!strchr(line, '\n')) fputc('\n', out);
            }
        fclose(in);
    } else fprintf(out, "title = %s\nauthor = %s\nversion = %s\n", cart.title, cart.author, cart.version[0] ? cart.version : "1");
    put_slots(out);
    bool ok = fclose(out) == 0 && rename(tmp, path) == 0;
    if (!ok) { remove(tmp); snprintf(err, (size_t)errlen, "could not write %s", path); }
    return ok;
}

/* TITLE / AUTHOR / VERSION and the header screen: one of header.txt's fields.
 * Its line is rewritten where it is (comments, other keys and the slots stay
 * as they were); a header without that line gets it before the slots. An empty
 * title means the folder's name, as for a cart whose header has none. */
bool cart_header_set(const char *key, const char *value, char *err, int errlen) {
    char *field;
    size_t size;
    if (!strcasecmp(key, "title")) field = cart.title, size = sizeof cart.title;
    else if (!strcasecmp(key, "author")) field = cart.author, size = sizeof cart.author;
    else if (!strcasecmp(key, "version")) field = cart.version, size = sizeof cart.version;
    else { snprintf(err, (size_t)errlen, "no header field '%s'", key); return false; }
    if (!cart.loaded) { snprintf(err, (size_t)errlen, "no cart loaded"); return false; }
    char v[256];
    snprintf(v, sizeof v, "%s", value);
    char *val = trim(v);
    if (strchr(val, '\n') || strchr(val, '\r')) { snprintf(err, (size_t)errlen, "the %s is one line", key); return false; }
    if (strlen(val) >= size) { snprintf(err, (size_t)errlen, "a %s has at most %d characters", key, (int)size - 1); return false; }

    char path[PATH_MAX + 64], tmp[PATH_MAX + 80];
    snprintf(path, sizeof path, "%s/header.txt", cart.dir);
    snprintf(tmp, sizeof tmp, "%s/.header.txt.tmp", cart.dir);
    FILE *in = open_header(cart.dir), *out = fopen(tmp, "w");
    if (!out) {
        if (in) fclose(in);
        snprintf(err, (size_t)errlen, "could not write %s", path);
        return false;
    }
    bool done = false;
    if (in) {
        char line[512];
        while (fgets(line, sizeof line, in)) {
            if (!done && is_slot_line(line)) { fprintf(out, "%s =%s%s\n", key, *val ? " " : "", val); done = true; }
            char copy[512];
            snprintf(copy, sizeof copy, "%s", line);
            char *s = trim(copy), *eq = strchr(s, '=');
            if (*s != '#' && eq) {
                *eq = 0;
                if (!strcasecmp(trim(s), key)) {        /* the field's line (a second one goes: load_meta would read it last) */
                    if (!done) fprintf(out, "%s =%s%s\n", key, *val ? " " : "", val);
                    done = true;
                    continue;
                }
            }
            fputs(line, out);
            if (!strchr(line, '\n')) fputc('\n', out);
        }
        fclose(in);
        if (!done) fprintf(out, "%s =%s%s\n", key, *val ? " " : "", val);
    } else {                                            /* no header yet: the whole of it */
        snprintf(field, size, "%s", val);
        fprintf(out, "title = %s\nauthor = %s\nversion = %s\n", cart.title, cart.author, cart.version);
        put_slots(out);
    }
    bool ok = fclose(out) == 0 && rename(tmp, path) == 0;
    if (!ok) { remove(tmp); snprintf(err, (size_t)errlen, "could not write %s", path); return false; }
    if (field == cart.title && !*val) snprintf(cart.title, sizeof cart.title, "%s", cart.name);
    else snprintf(field, size, "%s", val);
    return true;
}

/* the header screen's "override": header.txt's fx_ lines become these, all six.
 * They go where the first fx_ line was (the others are dropped), or before the
 * slots, or last; every other line stays as it was. A commented-out one stays too.
 * fx NULL ("clear"): every fx_ line goes, and the cart uses the player's effects. */
bool cart_header_set_fx(const int *fx, char *err, int errlen) {
    if (!cart.loaded) { snprintf(err, (size_t)errlen, "no cart loaded"); return false; }
    char path[PATH_MAX + 64], tmp[PATH_MAX + 80];
    snprintf(path, sizeof path, "%s/header.txt", cart.dir);
    snprintf(tmp, sizeof tmp, "%s/.header.txt.tmp", cart.dir);
    FILE *in = open_header(cart.dir), *out = fopen(tmp, "w");
    if (!out) {
        if (in) fclose(in);
        snprintf(err, (size_t)errlen, "could not write %s", path);
        return false;
    }
    bool done = false;
#define PUT_FX() do { for (int i = 0; fx && i < NPFX; i++) fprintf(out, "%s = %d\n", postfx_keys[i].key, fx[i]); done = true; } while (0)
    if (in) {
        char line[512];
        while (fgets(line, sizeof line, in)) {
            char copy[512];
            snprintf(copy, sizeof copy, "%s", line);
            char *s = trim(copy), *eq = strchr(s, '=');
            if (*s != '#' && eq) {
                *eq = 0;
                if (postfx_key(trim(s)) >= 0) { if (!done) PUT_FX(); continue; }
            }
            if (!done && is_slot_line(line)) PUT_FX();
            fputs(line, out);
            if (!strchr(line, '\n')) fputc('\n', out);
        }
        fclose(in);
        if (!done) PUT_FX();
    } else if (!fx) {                                   /* no header: nothing to clear */
        fclose(out);
        remove(tmp);
        return true;
    } else {                                            /* no header yet: the whole of it */
        fprintf(out, "title = %s\nauthor = %s\nversion = %s\n", cart.title, cart.author, cart.version[0] ? cart.version : "1");
        PUT_FX();
        put_slots(out);
    }
#undef PUT_FX
    bool ok = fclose(out) == 0 && rename(tmp, path) == 0;
    if (!ok) { remove(tmp); snprintf(err, (size_t)errlen, "could not write %s", path); }
    return ok;
}

bool cart_slot_set(int kind, const char *name, int slot, char *err, int errlen) {
    if (kind < 0 || kind >= NRES || slot < -1 || slot >= NSLOTS) { snprintf(err, (size_t)errlen, "no such slot"); return false; }
    char me[sizeof cart.slot[0][0]], there[sizeof cart.slot[0][0]];   /* copies: name may be one of the table's own */
    snprintf(me, sizeof me, "%s", name);
    slots_settle();
    int old = cart_slot_of(kind, me);
    if (old == slot) return true;
    if (slot >= 0) {               /* whatever was there takes this file's old place (or none) */
        memcpy(there, cart.slot[kind][slot], sizeof there);
        if (old >= 0) memcpy(cart.slot[kind][old], there, sizeof there);
        memcpy(cart.slot[kind][slot], me, sizeof me);
    } else if (old >= 0) cart.slot[kind][old][0] = 0;
    return write_slots(err, errlen);
}

void cart_slot_rename(int kind, const char *from, const char *to) {
    if (cart_slot_of(kind, from) < 0) return;
    slots_settle();               /* a renamed default file keeps its slot */
    for (int s = 0; s < NSLOTS; s++)
        if (!strcmp(cart.slot[kind][s], from)) snprintf(cart.slot[kind][s], sizeof cart.slot[0][0], "%s", to);
    char err[256];
    write_slots(err, sizeof err);
}

void cart_slot_forget(int kind, const char *name) {
    if (!cart.slots_set || cart_slot_of(kind, name) < 0) return;
    for (int s = 0; s < NSLOTS; s++)
        if (!strcmp(cart.slot[kind][s], name)) cart.slot[kind][s][0] = 0;
    char err[256];
    write_slots(err, sizeof err);
}

/* ---- the old formats, read once and converted (SAVE writes the new files) ----
 * tiles.txt:
 *   key r 48        (optional: make 'r' mean palette index 48 in this file)
 *   tile 1
 *   ..rrrrrr..      (10 rows of 10 characters follow)
 * Tile numbers stay the same, so sprite(5, ...) still draws the same tile. */
bool res_parse_legacy_tiles(const char *path, Tileset *ts, char *err, int errlen) {
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, (size_t)errlen, "cannot read %s", path); return false; }
    int key[256];
    for (int i = 0; i < 256; i++) key[i] = -1;
    for (int i = 0; ge_pixel_chars[i]; i++) key[(unsigned char)ge_pixel_chars[i]] = i;
    key['.'] = CLEAR;            /* the old colors come in as their brightness: tilesets are shades now */
    char line[512];
    int lineno = 0, cur = -1, row = 0;
    bool ok = true;
    while (ok && fgets(line, sizeof line, f)) {
        lineno++;
        char *s = trim(line);
        if (cur >= 0) {
            if (!*s || *s == '#') continue;
            for (int i = 0; i < TILE; i++) {
                int c = i < (int)strlen(s) ? key[(unsigned char)s[i]] : CLEAR;
                if (c < 0) {
                    snprintf(err, (size_t)errlen, "tiles.txt:%d: '%c' is not a color (add a key line)", lineno, s[i]);
                    ok = false;
                    break;
                }
                ts->t[cur][row * TILE + i] = (TilePx)(c == CLEAR ? CLEAR : color_shade(c));
            }
            if (++row == TILE) cur = -1;
            continue;
        }
        if (!*s || *s == '#') continue;
        char ch;
        int n;
        if (sscanf(s, "tile %d", &n) == 1) {
            if (n < 0 || n >= 256) { snprintf(err, (size_t)errlen, "tiles.txt:%d: tile %d out of range 0-255", lineno, n); ok = false; }
            cur = n;
            row = 0;
        } else if (sscanf(s, "key %c %d", &ch, &n) == 2 && n >= 0 && n < NCOLORS && ch != '.') {
            key[(unsigned char)ch] = n;
        } else {
            snprintf(err, (size_t)errlen, "tiles.txt:%d: expected 'tile N' or 'key C N'", lineno);
            ok = false;
        }
    }
    fclose(f);
    return ok;
}

/* map.txt: "row Y" then hex tile numbers for x = 0, 1, 2 ... on a 160 x 96 map,
 * where tile 0 meant "nothing here" */
bool res_parse_legacy_map(const char *path, TileMap *m, char *err, int errlen) {
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, (size_t)errlen, "cannot read %s", path); return false; }
    map_resize(m, 160, 96);
    static char line[160 * 4 + 64];
    int lineno = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *s = trim(line);
        if (*s == '#' || !*s || !strncmp(s, "size", 4)) continue;
        int y, used;
        if (sscanf(s, "row %d%n", &y, &used) != 1 || y < 0 || y >= m->h) {
            snprintf(err, (size_t)errlen, "map.txt:%d: expected 'row Y ...' with Y in 0-%d", lineno, m->h - 1);
            fclose(f);
            return false;
        }
        char *p = s + used;
        for (int x = 0; x < m->w; x++) {
            char *end;
            long v = strtol(p, &end, 16);
            if (end == p) break;
            v &= 0xFF;
            m->cells[y * m->w + x] = v ? (uint16_t)v : MAP_EMPTY;
            p = end;
        }
    }
    fclose(f);
    return true;
}

static const char *base_name(const char *path) {
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

/* ---- the old sound and music text files: sfx/NAME.txt, music/NAME.txt and the
 * top-level sfx.txt, music.txt. Read once; SAVE writes them as .g64 (res.c).
 * Comment lines (#) are skipped. ----
 * sfx:
 *   wave 3 0123456789abcdeffedcba9876543210     32 samples, one hex digit each
 *   sfx 0 speed 8 length 4 loop 0 0
 *     C-4 0 7 .  E-4 0 7 .  G-4 3 5 v  --- 0 0 .
 * A step is: note (C-4, D#5 ...), wave (0-f, or n for noise), volume 0-7,
 * effect (. none, s slide, v vibrato, d drop, < fade in, > fade out, a arpeggio). */
static const char *const NOTE_NAMES[12] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};

void pitch_name(int pitch, char out[4]) {
    int m = pitch + 36;
    snprintf(out, 4, "%s%d", NOTE_NAMES[m % 12], m / 12 - 1);
}

static int parse_pitch(const char *t) {
    for (int i = 0; i < 12; i++)
        if (!strncasecmp(t, NOTE_NAMES[i], 2) && isdigit((unsigned char)t[2]) && !t[3]) {
            int p = (t[2] - '0' + 1) * 12 + i - 36;
            return p >= 0 && p < NPITCH ? p : -1;
        }
    return -1;
}

bool res_parse_legacy_sound(const char *path, SoundBank *bank, char *err, int errlen) {
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, (size_t)errlen, "cannot read %s", path); return false; }
    const char *fn = base_name(path);
    char line[1024];
    int lineno = 0, cur = -1, nstep = 0;
    bool ok = true;
#define FAIL(fmt, ...) do { snprintf(err, (size_t)errlen, "%s:%d: " fmt, fn, lineno, __VA_ARGS__); ok = false; goto done; } while (0)
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        int n, a, b, c, d;
        char hex[64];
        if (sscanf(s, "wave %d %63s", &n, hex) == 2) {
            if (n < 0 || n >= OLD_NWAVES || strlen(hex) != WAVE_LEN) FAIL("wave N then %d hex digits", WAVE_LEN);
            for (int i = 0; i < WAVE_LEN; i++) {
                if (!isxdigit((unsigned char)hex[i])) FAIL("'%c' is not a hex digit", hex[i]);
                if (n < NWAVES) bank->waves[n][i] = (uint8_t)(isdigit((unsigned char)hex[i]) ? hex[i] - '0' : tolower((unsigned char)hex[i]) - 'a' + 10);
            }
            cur = -1;
        } else if (sscanf(s, "sfx %d speed %d length %d loop %d %d", &n, &a, &b, &c, &d) == 5) {
            if (n < 0 || n >= NSFX) FAIL("sfx %d out of range 0-%d", n, NSFX - 1);
            if (a < 1 || a > 64 || b < 1 || b > SFX_STEPS || c < 0 || d < 0 || c > SFX_STEPS || d > SFX_STEPS)
                FAIL("speed is 1-64, length 1-%d, loop 0-%d", SFX_STEPS, SFX_STEPS);
            Sfx *x = &bank->sfx[n];
            x->speed = (uint16_t)(a * (TICK_HZ / OLD_TICK_HZ)); x->length = (uint8_t)b; x->loop_start = (uint8_t)c; x->loop_end = (uint8_t)d;
            cur = n;
            nstep = 0;
        } else if (cur >= 0) {               /* a line of steps */
            char *save, *tok = strtok_r(s, " \t", &save);
            while (tok) {
                char *tw = strtok_r(NULL, " \t", &save), *tv = tw ? strtok_r(NULL, " \t", &save) : NULL;
                char *tf = tv ? strtok_r(NULL, " \t", &save) : NULL;
                if (!tf) FAIL("%s", "a step is note, wave, volume, effect");
                if (nstep >= SFX_STEPS) FAIL("more than %d steps", SFX_STEPS);
                SfxStep *st = &bank->sfx[cur].steps[nstep++];
                int p = strcmp(tok, "---") ? parse_pitch(tok) : 24;
                const char *fx = strlen(tf) == 1 ? strchr(fx_chars, tf[0]) : NULL;
                int wv = (tw[0] == 'n' || tw[0] == 'N') && !tw[1] ? WAVE_NOISE
                         : isxdigit((unsigned char)tw[0]) && !tw[1] ? (int)strtol(tw, NULL, 16) : -1;
                if (p < 0) FAIL("'%s' is not a note (C-2 .. D#7)", tok);
                if (wv < 0) FAIL("wave '%s' is not 0-f or n", tw);
                if (strlen(tv) != 1 || tv[0] < '0' || tv[0] > '7') FAIL("volume '%s' is not 0-7", tv);
                if (!fx || !tf[0]) FAIL("effect '%s' is not one of %s", tf, fx_chars);
                st->pitch = (uint8_t)p;
                st->wave = (uint8_t)wv;
                st->vol = (uint8_t)(tv[0] - '0');
                st->fx = (uint8_t)(fx - fx_chars);
                tok = strtok_r(NULL, " \t", &save);
            }
        } else FAIL("%s", "expected 'wave N ...' or 'sfx N speed S length L loop A B'");
    }
done:
#undef FAIL
    fclose(f);
    return ok;
}

/* music:
 *   song speed 8                 ticks per row, 120 a second (old files all counted so)
 *   order 0 1 0 2 >1             patterns to play; >N jumps to entry N, . stops
 *   pattern 0 tracks 2           then 32 rows, one cell per track:
 *     C-5 1 4 .  C-3 3 6 >       note wave volume effect (as in sfx.txt)
 *     ... . . .  === . . .       ... = nothing new (the note carries on), === = note off */
static bool parse_cell(char **save, Cell *c) {
    char *tn = strtok_r(NULL, " \t", save), *tw = tn ? strtok_r(NULL, " \t", save) : NULL;
    char *tv = tw ? strtok_r(NULL, " \t", save) : NULL, *tf = tv ? strtok_r(NULL, " \t", save) : NULL;
    if (!tf) return false;
    memset(c, 0, sizeof *c);
    c->pitch = 24;
    if (!strcmp(tn, "...")) { c->kind = CELL_EMPTY; return true; }
    if (!strcmp(tn, "===")) { c->kind = CELL_OFF; return true; }
    int p = parse_pitch(tn);
    int wv = (tw[0] == 'n' || tw[0] == 'N') && !tw[1] ? WAVE_NOISE : isxdigit((unsigned char)tw[0]) && !tw[1] ? (int)strtol(tw, NULL, 16) : -1;
    const char *fx = strlen(tf) == 1 && tf[0] ? strchr(fx_chars, tf[0]) : NULL;
    if (p < 0 || wv < 0 || strlen(tv) != 1 || tv[0] < '0' || tv[0] > '7' || !fx) return false;
    c->kind = CELL_NOTE;
    c->pitch = (uint8_t)p;
    c->wave = (uint8_t)wv;
    c->vol = (uint8_t)(tv[0] - '0');
    c->fx = (uint8_t)(fx - fx_chars);
    return true;
}

bool res_parse_legacy_music(const char *path, Song *song, char *err, int errlen) {
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, (size_t)errlen, "cannot read %s", path); return false; }
    const char *fn = base_name(path);
    char line[1024];
    int lineno = 0, cur = -1, row = 0, tracks = 0;
    bool ok = true;
#define FAIL(fmt, ...) do { snprintf(err, (size_t)errlen, "%s:%d: " fmt, fn, lineno, __VA_ARGS__); ok = false; goto done; } while (0)
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        int n, t;
        if (cur >= 0) {                              /* a row of the pattern */
            char *save = s;                          /* parse_cell tokenises from here */
            for (int k = 0; k < tracks; k++)
                if (!parse_cell(&save, &song->patterns[cur].cells[row][k]))
                    FAIL("%s", "a cell is note wave volume effect, or ... . . . or === . . .");
            if (++row == OLD_PATTERN_ROWS) cur = -1;
        } else if (sscanf(s, "song speed %d", &n) == 1) {
            if (n < 1 || n > 64) FAIL("%s", "speed is 1-64");
            song->song_speed = (uint16_t)(n * (TICK_HZ / OLD_TICK_HZ));
        } else if (!strncmp(s, "order", 5) && (!s[5] || isspace((unsigned char)s[5]))) {
            char *save, *tok = strtok_r(s + 5, " \t", &save);
            for (int i = 0; i < ORDER_LEN; i++) { song->order[i].kind = ORDER_STOP; song->order[i].value = 0; }
            for (int i = 0; tok; i++, tok = strtok_r(NULL, " \t", &save)) {
                if (i >= ORDER_LEN) FAIL("more than %d order entries", ORDER_LEN);
                OrderEntry *e = &song->order[i];
                char *end;
                if (!strcmp(tok, ".")) e->kind = ORDER_STOP;
                else if (tok[0] == '>' && (n = (int)strtol(tok + 1, &end, 10), end != tok + 1 && !*end) && n >= 0 && n < ORDER_LEN) {
                    e->kind = ORDER_JUMP;
                    e->value = (uint8_t)n;
                } else if ((n = (int)strtol(tok, &end, 10), end != tok && !*end) && n >= 0 && n < NPATTERNS) {
                    e->kind = ORDER_PATTERN;
                    e->value = (uint8_t)n;
                } else FAIL("'%s' is not a pattern (0-%d), >entry or .", tok, NPATTERNS - 1);
            }
        } else if (sscanf(s, "pattern %d tracks %d", &n, &t) == 2) {
            if (n < 0 || n >= NPATTERNS) FAIL("pattern %d out of range 0-%d", n, NPATTERNS - 1);
            if (t < 1 || t > NTRACKS) FAIL("tracks is 1-%d", NTRACKS);
            cur = n;
            row = 0;
            tracks = t;
            for (int k = 0; k <= n; k++) song->patterns[k].length = OLD_PATTERN_ROWS;   /* old patterns played 32 rows; those after the last stay new */
        } else FAIL("%s", "expected 'song speed', 'order' or 'pattern N tracks T'");
    }
    if (cur >= 0) FAIL("pattern %d has %d of its %d rows", cur, row, OLD_PATTERN_ROWS);
done:
#undef FAIL
    fclose(f);
    return ok;
}

bool cart_load(const char *arg, char *err, int errlen) {
    char dir[PATH_MAX];
    if (!resolve(arg, dir, sizeof dir)) {
        snprintf(err, (size_t)errlen, "no cart '%s' (a folder with main.gb)", arg);
        return false;
    }
    docs_reset();
    memset(&cart, 0, sizeof cart);
    snprintf(cart.dir, sizeof cart.dir, "%s", dir);
    const char *slash = strrchr(dir, '/');
    snprintf(cart.name, sizeof cart.name, "%s", slash ? slash + 1 : dir);
    snprintf(cart.title, sizeof cart.title, "%s", cart.name);
    load_meta();
    if (!docs_load_defaults(err, errlen)) { docs_reset(); return false; }
    cart.loaded = true;
    return true;
}

/* ---- compile and run ---- */

static char diag[4096];
static void collect_diag(const char *text) {
    size_t n = strlen(diag);
    snprintf(diag + n, sizeof diag - n, "%s", text);
}

char cart_err_file[256];
int cart_err_line;
char cart_err_msg[256];

/* "main.gb:12: runtime error: something" -> file, line and message */
static void parse_error(const char *s) {
    const char *c1 = strchr(s, ':');
    if (!c1) return;
    char *end;
    long line = strtol(c1 + 1, &end, 10);
    if (end == c1 + 1 || *end != ':') return;
    snprintf(cart_err_file, sizeof cart_err_file, "%.*s", (int)(c1 - s), s);
    cart_err_line = (int)line;
    const char *msg = end + 1;
    while (*msg == ' ') msg++;
    if (!strncmp(msg, "runtime error: ", 15)) msg += 15;
    else if (!strncmp(msg, "error: ", 7)) msg += 7;
    snprintf(cart_err_msg, sizeof cart_err_msg, "%s", msg);
}

static void report_diag(void) {
    /* drop the cart folder from file names: "/home/x/carts/foo/main.gb:3:" -> "main.gb:3:" */
    char *line = strtok(diag, "\n");
    size_t dl = strlen(cart.dir);
    bool first = true;
    while (line) {
        char out[1024], *o = out;
        for (const char *p = line; *p && o < out + sizeof out - 1;) {
            if (!strncmp(p, cart.dir, dl) && p[dl] == '/') { p += dl + 1; continue; }
            *o++ = *p++;
        }
        *o = 0;
        if (first) parse_error(out);
        first = false;
        shell_print(out, COL_RED);
        line = strtok(NULL, "\n");
    }
    diag[0] = 0;
}

bool cart_valid_name(const char *s) {
    if (!*s || strlen(s) > 64) return false;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && *s != '_' && *s != '-') return false;
    return true;
}

/* writes a starter header.txt and main.gb into dir */
static bool write_starter(const char *dir, const char *name, bool untitled, char *err, int errlen) {
    char path[PATH_MAX + 100];
    snprintf(path, sizeof path, "%s/header.txt", dir);
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "title = %s\nauthor =\nversion = 1\n", name); fclose(f); }
    snprintf(path, sizeof path, "%s/main.gb", dir);
    f = fopen(path, "w");
    if (!f) { snprintf(err, (size_t)errlen, "could not write %s", path); return false; }
    if (untitled)                          /* the untitled cart: a bare loop to start from */
        fputs("strict\n"
              "\n"
              "global running:int = true\n"
              "\n"
              "while running\n"
              "  cls()\n"
              "  if btn(BTN_A)\n"
              "    running = false\n"
              "  endif\n"
              "  flip()\n"
              "wend\n", f);
    else fprintf(f,
            "' %s - a new GooberEngine cart\n"
            "strict\n"
            "\n"
            "local x:fixed = SCREEN_W / 2, y:fixed = SCREEN_H / 2\n"
            "\n"
            "repeat\n"
            "  if btn(BTN_LEFT) then x :- 2 endif\n"
            "  if btn(BTN_RIGHT) then x :+ 2 endif\n"
            "  if btn(BTN_UP) then y :- 2 endif\n"
            "  if btn(BTN_DOWN) then y :+ 2 endif\n"
            "\n"
            "  pal(8)                          ' the blues\n"
            "  cls(SHADE_1)\n"
            "  text(\"hello from %s\", 8, 8, SHADE_3)\n"
            "  pal(3)                          ' the yellows\n"
            "  circle_fill(x, y, 8, SHADE_2)\n"
            "  flip()\n"
            "forever\n",
            name, name);
    fclose(f);
    /* the palettes it draws in: the default ones, ready to change in the palette editor */
    snprintf(path, sizeof path, "%s/%s", dir, res_dir[RES_PAL]);
    mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/%s/%s%s", dir, res_dir[RES_PAL], res_default[RES_PAL], res_ext[RES_PAL]);
    if ((f = fopen(path, "w"))) {
        for (int i = 0; i < NPALS; i++) {
            for (int k = 0; k < PAL_COLORS; k++) fputc(ge_pixel_chars[default_palette.c[i][k]], f);
            fputc('\n', f);
        }
        fclose(f);
    }
    return true;
}

bool cart_create(const char *name, char *err, int errlen) {
    if (!cart_valid_name(name)) {
        snprintf(err, (size_t)errlen, "a cart name uses letters, digits, - and _ only");
        return false;
    }
    char dir[PATH_MAX + 80];
    snprintf(dir, sizeof dir, "%s/%s", carts_root(), name);
    if (is_dir(dir)) { snprintf(err, (size_t)errlen, "cart '%s' already exists (LOAD it)", name); return false; }
    if (mkdir(dir, 0755) != 0) { snprintf(err, (size_t)errlen, "could not create %s", dir); return false; }
    if (!write_starter(dir, name, false, err, errlen)) return false;
    return cart_load(dir, err, errlen);
}

/* ---- the untitled cart ----
 * GooberEngine boots into a cart with no name. It lives in a scratch folder
 * outside the carts folder (running needs main.gb on disk), nothing in it
 * counts as saved, and SAVE name copies it into the carts folder. */

static char scratch[PATH_MAX];
static bool restored;                         /* the untitled cart came back from the last launch */

static void remove_tree(const char *dir, int depth) {   /* a cart folder and its resource subfolders */
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue;
        char p[PATH_MAX + 260];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (depth > 0 && is_dir(p)) remove_tree(p, depth - 1);
        else remove(p);
    }
    closedir(d);
    rmdir(dir);
}

static void remove_dir(const char *dir) { remove_tree(dir, 1); }   /* the scratch folder: files, and palettes/ */

void cart_discard_scratch(void) {
    if (!scratch[0]) return;
    remove_dir(scratch);
    scratch[0] = 0;
    restored = false;
}

const char *cart_scratch_dir(void) { return scratch; }

bool cart_new_untitled(char *err, int errlen) {
    cart_discard_scratch();
    const char *tmp = getenv("TMPDIR");
    snprintf(scratch, sizeof scratch, "%s/gooberengine-untitled-%ld", tmp && *tmp ? tmp : "/tmp", (long)getpid());
    remove_dir(scratch);                       /* a leftover from an earlier run with the same pid */
    if (mkdir(scratch, 0700) != 0) {
        snprintf(err, (size_t)errlen, "could not create %s", scratch);
        scratch[0] = 0;
        return false;
    }
    if (!write_starter(scratch, "untitled", true, err, errlen) || !cart_load(scratch, err, errlen)) return false;
    snprintf(cart.name, sizeof cart.name, "untitled");
    cart.untitled = true;
    return true;
}

static bool copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb"), *out = in ? fopen(to, "wb") : NULL;
    bool ok = in && out;
    char buf[8192];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = false;
    return ok;
}

static bool copy_folder(const char *from, const char *to) {     /* its plain files */
    if (mkdir(to, 0755) != 0 && !is_dir(to)) return false;
    DIR *d = opendir(from);
    if (!d) return false;
    bool ok = true;
    struct dirent *e;
    while (ok && (e = readdir(d))) {
        char a[PATH_MAX + 260], b[PATH_MAX + 340];
        snprintf(a, sizeof a, "%s/%s", from, e->d_name);
        if (e->d_name[0] == '.' || !is_file(a)) continue;
        snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        ok = copy_file(a, b);
    }
    closedir(d);
    return ok;
}

/* ---- the untitled cart between launches ----
 * At quit, an untitled cart with work in it is copied to <settings folder>/untitled
 * (settings.txt's last_cart says "untitled"); the next launch copies it back into
 * a scratch folder and goes on with it. Still untitled: SAVE name keeps it for good. */

static void kept_dir(char *out, size_t n) {
    char dir[PATH_MAX];
    settings_folder(dir, sizeof dir);
    snprintf(out, n, "%s/untitled", dir);
}

static bool copy_cart(const char *from, const char *to) {   /* its files, and its resource folders' */
    if (mkdir(to, 0700) != 0 && !is_dir(to)) return false;
    DIR *d = opendir(from);
    if (!d) return false;
    bool ok = true;
    struct dirent *e;
    while (ok && (e = readdir(d))) {
        char a[PATH_MAX + 260], b[PATH_MAX + 340];
        if (e->d_name[0] == '.') continue;
        snprintf(a, sizeof a, "%s/%s", from, e->d_name);
        snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        if (is_dir(a)) ok = copy_folder(a, b);
        else if (is_file(a)) ok = copy_file(a, b);
    }
    closedir(d);
    return ok;
}

bool cart_kept_untitled(void) {
    char dir[PATH_MAX + 16], main_gb[PATH_MAX + 32];
    kept_dir(dir, sizeof dir);
    snprintf(main_gb, sizeof main_gb, "%s/main.gb", dir);
    return is_file(main_gb);
}

void cart_forget_untitled(void) {
    char dir[PATH_MAX + 16];
    kept_dir(dir, sizeof dir);
    remove_dir(dir);
}

bool cart_untitled_restored(void) { return cart.untitled && restored; }

bool cart_keep_untitled(char *err, int errlen) {
    char dir[PATH_MAX + 16], settings_dir[PATH_MAX];
    if (!cart.untitled || !scratch[0]) { snprintf(err, (size_t)errlen, "no untitled cart"); return false; }
    settings_folder(settings_dir, sizeof settings_dir);
    for (char *p = settings_dir + 1; *p; p++)           /* the folders on the way, as settings_save makes them */
        if (*p == '/') { *p = 0; mkdir(settings_dir, 0755); *p = '/'; }
    mkdir(settings_dir, 0755);
    kept_dir(dir, sizeof dir);
    remove_dir(dir);                                     /* the copy from an earlier quit: none of its files linger */
    if (!copy_cart(scratch, dir)) { snprintf(err, (size_t)errlen, "could not write %s", dir); return false; }
    return true;
}

bool cart_restore_untitled(char *err, int errlen) {
    char dir[PATH_MAX + 16];
    kept_dir(dir, sizeof dir);
    if (!cart_new_untitled(err, errlen)) return false;  /* a scratch folder, and a starter for anything the copy lacks */
    if (!copy_cart(dir, scratch) || !cart_load(scratch, err, errlen)) {
        char e2[512];
        cart_new_untitled(e2, sizeof e2);               /* a fresh one instead, so there is still a cart */
        snprintf(err, (size_t)errlen, "could not restore the untitled cart from %s", dir);
        return false;
    }
    snprintf(cart.name, sizeof cart.name, "untitled");
    cart.untitled = true;
    restored = true;
    return true;
}

/* SAVE name on the untitled cart: give it a folder in the carts folder. The
 * caller then saves the edits into it (the scratch copy may be behind). */
bool cart_exists(const char *name) {
    char dir[PATH_MAX + 80];
    snprintf(dir, sizeof dir, "%s/%s", carts_root(), name);
    return cart_valid_name(name) && is_dir(dir);
}

bool cart_save_as(const char *name, bool overwrite, char *err, int errlen) {
    if (!cart.untitled) { snprintf(err, (size_t)errlen, "this cart already has a name"); return false; }
    if (!cart_valid_name(name)) {
        snprintf(err, (size_t)errlen, "a cart name uses letters, digits, - and _ only");
        return false;
    }
    char dir[PATH_MAX + 80];
    snprintf(dir, sizeof dir, "%s/%s", carts_root(), name);
    if (is_dir(dir)) {
        if (!overwrite) { snprintf(err, (size_t)errlen, "cart '%s' already exists: pick another name", name); return false; }
        remove_tree(dir, 2);                    /* the old cart goes, so none of its files linger in the new one */
        if (is_dir(dir)) { snprintf(err, (size_t)errlen, "could not remove the old %s", dir); return false; }
    }
    if (mkdir(dir, 0755) != 0) { snprintf(err, (size_t)errlen, "could not create %s", dir); return false; }
    DIR *d = opendir(cart.dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char from[PATH_MAX + 260], to[PATH_MAX + 340];
        snprintf(from, sizeof from, "%s/%s", cart.dir, e->d_name);
        if (e->d_name[0] == '.') continue;
        if (is_dir(from)) {                     /* a resource folder (the starter's palettes/): its files */
            snprintf(to, sizeof to, "%s/%s", dir, e->d_name);
            if (!copy_folder(from, to)) {
                closedir(d);
                snprintf(err, (size_t)errlen, "could not write %s", to);
                return false;
            }
            continue;
        }
        if (!is_file(from)) continue;
        if (!strcmp(e->d_name, "header.txt") || !strcmp(e->d_name, "cart.txt")) continue;   /* written fresh below, with the new title */
        snprintf(to, sizeof to, "%s/%s", dir, e->d_name);
        if (!copy_file(from, to)) {
            closedir(d);
            snprintf(err, (size_t)errlen, "could not write %s", to);
            return false;
        }
    }
    if (d) closedir(d);
    if (!strcmp(cart.title, "untitled")) snprintf(cart.title, sizeof cart.title, "%s", name);
    char path[PATH_MAX + 100];
    snprintf(path, sizeof path, "%s/header.txt", dir);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "title = %s\nauthor = %s\nversion = %s\n", cart.title, cart.author, cart.version[0] ? cart.version : "1");
        put_slots(f);
        fclose(f);
    }
    char *real = realpath(dir, NULL);
    snprintf(cart.dir, sizeof cart.dir, "%s", real ? real : dir);
    free(real);
    snprintf(cart.name, sizeof cart.name, "%s", name);
    cart.untitled = false;
    cart_discard_scratch();
    return true;
}

/* the cart is now called `name` (its folder already is): a title that was the
 * old name follows it, as NEW gives a cart its name for a title */
static void follow_name(const char *name) {
    char old[sizeof cart.name], err[256];
    snprintf(old, sizeof old, "%s", cart.name);
    snprintf(cart.name, sizeof cart.name, "%s", name);
    if (!strcmp(cart.title, old) && !cart_header_set("title", name, err, sizeof err))
        snprintf(cart.title, sizeof cart.title, "%s", name);   /* header not rewritten: at least what's shown */
}

/* is `dir` the loaded cart's folder, or a folder holding it? */
static bool holds_cart(const char *dir) {
    char real[PATH_MAX];
    if (!realpath(dir, real)) return false;
    size_t n = strlen(real);
    return !strncmp(cart.dir, real, n) && (cart.dir[n] == 0 || cart.dir[n] == '/' || cart.dir[n] == '\\');
}

/* SAVE name on a named cart: a copy of its folder (as it is on disk) in the
 * carts folder, and the copy becomes the loaded cart. The caller then saves the
 * edits into it, so the old cart keeps what it had when it was last saved. */
bool cart_copy_to(const char *name, bool overwrite, char *err, int errlen) {
    if (cart.untitled) return cart_save_as(name, overwrite, err, errlen);
    if (!cart_valid_name(name)) {
        snprintf(err, (size_t)errlen, "a cart name uses letters, digits, - and _ only");
        return false;
    }
    char dir[PATH_MAX + 80];
    snprintf(dir, sizeof dir, "%s/%s", carts_root(), name);
    if (holds_cart(dir)) { snprintf(err, (size_t)errlen, "'%s' %s the loaded cart", name, cart.name[0] && !strcmp(name, cart.name) ? "is" : "holds"); return false; }
    if (is_dir(dir) || is_file(dir)) {
        if (!overwrite || !is_dir(dir)) { snprintf(err, (size_t)errlen, "'%s' already exists: pick another name", name); return false; }
        remove_tree(dir, 2);                    /* the old cart goes, so none of its files linger in the copy */
        if (is_dir(dir)) { snprintf(err, (size_t)errlen, "could not remove the old %s", dir); return false; }
    }
    if (mkdir(dir, 0755) != 0 || !copy_cart(cart.dir, dir)) {
        remove_tree(dir, 2);
        snprintf(err, (size_t)errlen, "could not write %s", dir);
        return false;
    }
    char *real = realpath(dir, NULL);
    snprintf(cart.dir, sizeof cart.dir, "%s", real ? real : dir);
    free(real);
    follow_name(name);
    return true;
}

/* RENAME name: the cart's folder gets the new name, in the folder it is in,
 * and its save data (save.c's <saves>/<name>.txt) goes with it */
bool cart_rename(const char *name, char *err, int errlen) {
    if (cart.untitled) { snprintf(err, (size_t)errlen, "the untitled cart has no folder: SAVE name"); return false; }
    if (!cart_valid_name(name)) {
        snprintf(err, (size_t)errlen, "a cart name uses letters, digits, - and _ only");
        return false;
    }
    if (!strcmp(name, cart.name)) { snprintf(err, (size_t)errlen, "the cart is already named %s", name); return false; }
    char dir[PATH_MAX + 80], parent[sizeof cart.dir];
    snprintf(parent, sizeof parent, "%s", cart.dir);
    char *slash = strrchr(parent, '/');
#ifdef _WIN32
    char *bs = strrchr(parent, '\\');
    if (bs > slash) slash = bs;
#endif
    if (!slash) { snprintf(err, (size_t)errlen, "could not tell which folder %s is in", cart.dir); return false; }
    *slash = 0;
    snprintf(dir, sizeof dir, "%s/%s", parent[0] ? parent : "/", name);
    if (is_dir(dir) || is_file(dir)) { snprintf(err, (size_t)errlen, "'%s' already exists: pick another name", name); return false; }
    if (rename(cart.dir, dir) != 0) { snprintf(err, (size_t)errlen, "could not rename %s", cart.dir); return false; }
    char from[PATH_MAX + 140], to[PATH_MAX + 140];
    snprintf(from, sizeof from, "%s/%s.txt", save_dir(), cart.name);
    snprintf(to, sizeof to, "%s/%s.txt", save_dir(), name);
    if (is_file(from) && !is_file(to)) rename(from, to);
    snprintf(cart.dir, sizeof cart.dir, "%s", dir);
    follow_name(name);
    return true;
}

static jmp_buf compile_jmp;

static bool compile_cart(Program *prog) {
    static TokenList toks;
    memset(&toks, 0, sizeof toks);
    memset(prog, 0, sizeof *prog);
    char path[PATH_MAX + 16];
    snprintf(path, sizeof path, "%s/main.gb", cart.dir);
    gb_error_jmp = &compile_jmp;
    if (setjmp(compile_jmp)) {
        gb_error_jmp = NULL;
        return false;
    }
    lex_file(path, &toks, prog);
    compile_program(&toks, prog);
    gb_error_jmp = NULL;
    return true;
}

int cart_check(const char *arg) {
    char err[512];
    if (!cart_load(arg, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
    static Program prog;
    if (!compile_cart(&prog)) return 1;    /* errors already went to stderr */
    printf("%s: OK\n", cart.name);
    return 0;
}

bool cart_flipped;      /* set by flip(): the cart drew at least one frame */
bool cart_stopped;      /* Esc, Ctrl+R or window close */

int cart_run(void) {
    if (!cart.loaded) { shell_print("no cart loaded: try LOAD name", COL_RED); return 1; }
    static Program prog;    /* static: setjmp/longjmp inside */
    diag[0] = 0;
    cart_err_file[0] = 0;
    cart_err_line = 0;
    cart_err_msg[0] = 0;
    gb_diag_hook = collect_diag;
    if (!compile_cart(&prog)) {
        report_diag();
        gb_diag_hook = NULL;
        return 1;
    }
    static VM vm;
    vm_init(&vm, &prog);
    int vx = view_x, vw = view_w;      /* the cart has the whole screen, file tree or not */
    view_x = 0;
    view_w = SCREEN_W;
    draw_reset();
    ds.shades = true;           /* a cart draws in shades, in palette 0 */
    ds.pal = 0;
    ds.pen = SHADE_MAX;
    draw_cls(0);
    print_home();
    cart_flipped = cart_stopped = false;
    /* the cart runs on copies of its files in slots (slot 0: the default ones),
     * so what it changes (map_plot, tile_plot) lasts only for the run and the
     * editors never save what the game did */
    rt_begin();
    dot_limit = DOT_LIMIT_DEFAULT;
    dots_used = 0;
    ds.count_dots = true;
    int fx[NPFX];
    cart_header_fx(fx);
    postfx_cart(fx);            /* until the cart (and its "press any key") is over */
    platform_mouse_hide(false);  /* each run starts with the pointer showing */
    in_cart = true;
    gb_poll_hook = cart_poll_stop;      /* Esc gets out of a loop that never flips */
    int code = vm_run(&vm);
    gb_poll_hook = NULL;
    in_cart = false;
    ds.count_dots = false;
    audio_lock();
    synth_stop(-1);             /* a cart's sounds end with it */
    synth_music_stop();
    audio_unlock();
    rt_end();
    net_shutdown();             /* and so does its network game */
    vm_free(&vm);
    gb_diag_hook = NULL;
    view_x = vx;
    view_w = vw;
    if (code != 0 && !cart_stopped) { postfx_cart(NULL); report_diag(); return 1; }
    diag[0] = 0;
    if (cart_stopped) { postfx_cart(NULL); return in.restart && !in.quit ? 3 : 2; }
    /* a cart that drew once and ended: keep its picture up until a key is pressed */
    if (!cart_flipped && !in.quit) {
        view_x = 0;
        view_w = SCREEN_W;
        draw_reset();
        draw_rect(0, SCREEN_H - FONT_H, SCREEN_W, FONT_H, COL_BLACK, true);
        draw_text("cart ended - press any key", 2, SCREEN_H - FONT_H, COL_GREY);
        for (;;) {
            platform_frame();
            if (in.quit || opt.headless || in.escape || in.text[0] || in.key_hit[SDL_SCANCODE_RETURN]) break;
        }
        view_x = vx;
        view_w = vw;
    }
    postfx_cart(NULL);
    return 0;
}
