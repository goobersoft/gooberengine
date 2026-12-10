/* BBS: call a BBS (bbs.h) from the console. Its boards to read and post on,
 * and its files: carts others uploaded, to get and load, and yours to put up.
 *
 *   handle    your handle, and its password: Tab between them, Enter calls (or changes them)
 *   home      the welcome, then the boards and "files": Enter opens one, H your handle, Esc hangs up
 *   posts     a board's posts, newest first: Enter reads, N writes a new one
 *   read      a post: Up/Down scroll, R replies
 *   compose   a subject and the text: Tab between them, Ctrl+S (or Ctrl+Enter) posts
 *   files     the carts: Enter gets one and loads it, D only gets it, U uploads the loaded cart
 *
 * The socket never blocks a frame: it is read and written once a frame, and
 * one request is out at a time. A cart that comes down is unpacked into the
 * carts folder like IMPORT does (only a cart's own files are written), next to
 * what is there: rocket, then rocket-2 if rocket is taken.
 *
 * A password never leaves this file as typed: it becomes a key (bbs_key_of),
 * which is what goes to the BBS and into settings.txt. The handle and key are
 * only saved once a BBS has taken them. */
#include "engine.h"
#include "bbs.h"
#include "sha256.h"
#include <SDL2/SDL_scancode.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

/* salted with the handle, so one password makes a different key for each handle */
void bbs_key_of(const char *handle, const char *password, char key[BBS_KEY_HEX + 1]) {
    char salt[64];
    int n = snprintf(salt, sizeof salt, "gooberengine-bbs:");
    for (const char *p = handle; *p && n < (int)sizeof salt - 1; p++) salt[n++] = (char)tolower((unsigned char)*p);
    uint8_t k[SHA256_LEN];
    pbkdf2_sha256(password, strlen(password), salt, (size_t)n, BBS_KEY_ROUNDS, k);
    hex_of(k, sizeof k, key);
}

#ifdef BBS_NO_SOCKETS
void bbs_open(const char *arg) { (void)arg; shell_print("the BBS needs networking, which the browser doesn't have", COL_ORANGE); }
void bbs_frame(void) { ui_mode = MODE_SHELL; }
#else

#define TOP_Y (FONT_H + 4)
#define BOT_Y (SCREEN_H - FONT_H)
#define ROW_H FONT_H
#define COLS (SCREEN_W / FONT_W - 2)            /* text wrapped to this many characters */
#define MAX_BOARDS 64
#define MAX_POSTS 500
#define MAX_FILES 1000
#define MAX_LINES 2000

enum { V_HANDLE, V_CALLING, V_HOME, V_POSTS, V_READ, V_COMPOSE, V_FILES };
enum { R_NONE, R_HELLO, R_BOARDS, R_LIST, R_READ, R_POST, R_FILES, R_GET, R_PUT, R_PASSWD, R_BYE };

typedef struct { char name[48], about[128]; int posts; long long time; } Board;
typedef struct { int id; long long time; char author[BBS_HANDLE_MAX + 1], subject[BBS_SUBJECT_MAX + 1]; } Post;
typedef struct { char name[BBS_NAME_MAX + 1], uploader[BBS_HANDLE_MAX + 1], title[128], author[128], version[32]; long long size, time; long downloads; } File;
typedef struct { uint8_t *s; size_t n, cap; } Bytes;

static struct {
    int view;
    char host[128];
    int port;
    bbs_sock s;
    bool open, connecting;
    Bytes in, out;
    size_t outpos;
    int req;                    /* the request waiting for its reply */
    size_t reply_len;           /* its body's length, once "OK n" is in (0 before) */
    bool reply_head;            /* "OK n" has come */
    char name[64];              /* the BBS's */
    char motd[2048];
    Board boards[MAX_BOARDS];
    int nboards, board;         /* board: the one open */
    Post *posts;
    int nposts;
    char *post_text;            /* the post being read */
    Post post;
    char *lines[MAX_LINES];     /* it, wrapped */
    int nlines, scroll;
    File *files;
    int nfiles;
    bool files_loaded;
    int sel[V_FILES + 1], top[V_FILES + 1];   /* each list's choice and first row shown */
    /* compose */
    char subject[BBS_SUBJECT_MAX + 1];
    char body[BBS_POST_MAX + 1];
    int field, cur_s, cur_b, body_top;
    bool discard;               /* Esc once with text written: Esc again throws it away */
    /* handle */
    char handle[BBS_HANDLE_MAX + 1];
    char password[BBS_PASSWORD_MAX + 1];
    int hfield;                 /* 0: the handle is being typed, 1: the password */
    int back;                   /* the view the handle screen goes back to */
    char try_handle[BBS_HANDLE_MAX + 1], try_key[BBS_KEY_HEX + 1];   /* what HELLO says: saved once it's taken */
    char new_key[BBS_KEY_HEX + 1];   /* PASSWD's, saved once it's taken */
    bool owner;                 /* the BBS knows the handle's password is ours */
    /* files */
    bool load_after;            /* the cart coming down is loaded once it's in (Enter, not D) */
    bool confirm_put;           /* U asks first */
    char status[200];
    int status_color;
    long status_until;
} B;

static void status(int color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void status(int color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(B.status, sizeof B.status, fmt, ap);
    va_end(ap);
    B.status_color = color;
    B.status_until = frame_count + 5 * FPS;
    if (opt.headless) printf("[bbs] %s\n", B.status);
}

static void bytes_put(Bytes *b, const void *p, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (cap < b->n + n + 1) cap *= 2;
        b->s = realloc(b->s, cap);
        b->cap = cap;
    }
    memcpy(b->s + b->n, p, n);
    b->n += n;
    b->s[b->n] = 0;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---------------------------------------------------------------- the line */

static void hang_up_quietly(void) {
    if (B.open) bbs_sock_close(B.s);
    B.open = B.connecting = false;
    B.in.n = B.out.n = B.outpos = 0;
    B.req = R_NONE;
    B.reply_head = false;
}

/* leave the BBS for the shell, saying why */
static void leave(const char *msg, int color) {
    if (B.open && !B.connecting) {
        const char *bye = "BYE\n";
        send(B.s, bye, strlen(bye), MSG_NOSIGNAL);          /* as a courtesy: never waited for */
    }
    hang_up_quietly();
    ui_mode = MODE_SHELL;
    if (msg) shell_print(msg, color);
}

static void request(int kind, const char *line, const void *body, size_t n) {
    if (!B.open || B.req != R_NONE) return;
    bytes_put(&B.out, line, strlen(line));
    bytes_put(&B.out, "\n", 1);
    if (n) bytes_put(&B.out, body, n);
    B.req = kind;
    B.reply_head = false;
    B.reply_len = 0;
}

static void requestf(int kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void requestf(int kind, const char *fmt, ...) {
    char line[BBS_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    request(kind, line, NULL, 0);
}

static void on_reply(int kind, bool ok, char *body, size_t len);

static void hello(void) {
    requestf(R_HELLO, "HELLO %d %s%s%s", BBS_PROTO, B.try_handle, B.try_key[0] ? " " : "", B.try_key);
}

static void call(void) {
    hang_up_quietly();
    bbs_sock_init();
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char port[16];
    snprintf(port, sizeof port, "%d", B.port);
    if (getaddrinfo(B.host, port, &hints, &res) != 0 || !res) {
        leave(NULL, 0);
        char msg[200];
        snprintf(msg, sizeof msg, "no such address: %s", B.host);
        shell_print(msg, COL_RED);
        return;
    }
    B.s = socket(AF_INET, SOCK_STREAM, 0);
    if (B.s == BBS_BAD_SOCK) { freeaddrinfo(res); leave("could not open a socket", COL_RED); return; }
    bbs_nonblock(B.s);
    int on = 1;
    setsockopt(B.s, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
    int r = connect(B.s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    if (r != 0 && !BBS_E_INPROGRESS(bbs_sock_err())) { bbs_sock_close(B.s); leave("the BBS did not answer", COL_RED); return; }
    B.open = B.connecting = true;
    B.view = V_CALLING;
    hello();                                       /* goes out once the call connects */
}

/* the reply to the request out, once it has all come */
static void take_reply(void) {
    while (B.req != R_NONE) {
        if (!B.reply_head) {
            if (!B.in.n) return;
            uint8_t *nl = memchr(B.in.s, '\n', B.in.n);
            if (!nl) return;
            *nl = 0;
            char *h = (char *)B.in.s;
            size_t used = (size_t)(nl - B.in.s) + 1;
            if (!strncmp(h, "OK ", 3)) {
                B.reply_len = (size_t)strtoull(h + 3, NULL, 10);
                B.reply_head = true;
                memmove(B.in.s, B.in.s + used, B.in.n - used);
                B.in.n -= used;
                continue;
            }
            char err[256];
            snprintf(err, sizeof err, "%s", !strncmp(h, "ERR ", 4) ? h + 4 : "the BBS said something odd");
            memmove(B.in.s, B.in.s + used, B.in.n - used);
            B.in.n -= used;
            int kind = B.req;
            B.req = R_NONE;
            on_reply(kind, false, err, strlen(err));
            return;
        }
        if (B.in.n < B.reply_len) return;
        if (!B.reply_len) {                   /* an empty body: nothing more to wait for */
            int kind = B.req;
            B.req = R_NONE;
            B.reply_head = false;
            char none[1] = "";
            on_reply(kind, true, none, 0);
            return;
        }
        char *body = malloc(B.reply_len + 1);
        memcpy(body, B.in.s, B.reply_len);
        body[B.reply_len] = 0;
        size_t len = B.reply_len;
        memmove(B.in.s, B.in.s + len, B.in.n - len);
        B.in.n -= len;
        int kind = B.req;
        B.req = R_NONE;
        B.reply_head = false;
        on_reply(kind, true, body, len);
        free(body);
        return;
    }
}

/* send and receive what can go without waiting (a test, with no window, waits a little for replies) */
static void poll_line(void) {
    if (!B.open) return;
    int wait_ms = opt.headless && B.req != R_NONE ? 200 : 0;
    fd_set rd, wr;
    FD_ZERO(&rd);
    FD_ZERO(&wr);
    FD_SET(B.s, &rd);
    if (B.connecting || B.outpos < B.out.n) FD_SET(B.s, &wr);
    struct timeval tv = {0, wait_ms * 1000};
    if (select((int)B.s + 1, &rd, &wr, NULL, &tv) <= 0) return;
    if (B.connecting) {
        if (!FD_ISSET(B.s, &wr) && !FD_ISSET(B.s, &rd)) return;
        int err = 0;
        socklen_t el = sizeof err;
        getsockopt(B.s, SOL_SOCKET, SO_ERROR, (char *)&err, &el);
        if (err) {
            char msg[200];
            snprintf(msg, sizeof msg, "%s:%d did not answer (is its server running?)", B.host, B.port);
            leave(msg, COL_RED);
            return;
        }
        B.connecting = false;
    }
    if (B.outpos < B.out.n && FD_ISSET(B.s, &wr)) {
        long w = (long)send(B.s, (const char *)B.out.s + B.outpos, B.out.n - B.outpos, MSG_NOSIGNAL);
        if (w < 0 && !BBS_E_AGAIN(bbs_sock_err())) { leave("lost the line to the BBS", COL_RED); return; }
        if (w > 0) B.outpos += (size_t)w;
        if (B.outpos == B.out.n) B.outpos = B.out.n = 0;
    }
    if (FD_ISSET(B.s, &rd)) {
        char tmp[65536];
        long r = (long)recv(B.s, tmp, sizeof tmp, 0);
        if (r > 0) bytes_put(&B.in, tmp, (size_t)r);
        take_reply();
        if (r == 0 || (r < 0 && !BBS_E_AGAIN(bbs_sock_err()))) {
            if (ui_mode == MODE_BBS) leave("the BBS hung up", COL_ORANGE);
            else hang_up_quietly();
        }
    }
}

/* ---------------------------------------------------------------- replies */

/* the next tab-separated field of *p (which moves past it) */
static char *field(char **p) {
    char *s = *p, *t = s;
    while (*t && *t != '\t' && *t != '\n') t++;
    if (*t == '\t') { *t = 0; *p = t + 1; }
    else { *t = 0; *p = t; }
    return s;
}

/* each line of a body, with *rest pointing past it */
static char *next_line(char **rest) {
    char *s = *rest;
    if (!*s) return NULL;
    char *nl = strchr(s, '\n');
    if (nl) { *nl = 0; *rest = nl + 1; }
    else *rest = s + strlen(s);
    return s;
}

static void free_lines(void) {
    for (int i = 0; i < B.nlines; i++) free(B.lines[i]);
    B.nlines = B.scroll = 0;
}

/* text cut into lines of at most `cols` characters, breaking at spaces where it can */
static void wrap(const char *text, int cols) {
    free_lines();
    const char *p = text;
    while (*p && B.nlines < MAX_LINES) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        do {
            size_t take = len;
            if ((int)take > cols) {
                take = (size_t)cols;
                while (take > 0 && p[take] != ' ') take--;
                if (take == 0) take = (size_t)cols;
            }
            char *l = malloc(take + 1);           /* (mingw has no strndup) */
            memcpy(l, p, take);
            l[take] = 0;
            B.lines[B.nlines++] = l;
            p += take;
            len -= take;
            if (len && *p == ' ') { p++; len--; }
        } while (len && B.nlines < MAX_LINES);
        if (nl) p = nl + 1;
        else break;
    }
}

static void got_get(const char *zip, size_t len);
static void open_handle(int back, int field);

/* HELLO was turned down: a wrong or missing password asks for it again */
static void hello_refused(const char *why) {
    bool password = strstr(why, "password") && !strstr(why, "too many");
    if (B.view == V_CALLING) {                    /* turned away at the door */
        if (password) {
            hang_up_quietly();                    /* Enter calls again */
            open_handle(V_CALLING, 1);
            status(COL_RED, "%s", why);
            return;
        }
        char msg[300];
        snprintf(msg, sizeof msg, "%s: %s", B.host, why);
        leave(msg, COL_RED);
        return;
    }
    /* a new handle, mid-call: the BBS still has the old one */
    char tried[BBS_HANDLE_MAX + 1];
    snprintf(tried, sizeof tried, "%s", B.try_handle);
    snprintf(B.try_handle, sizeof B.try_handle, "%s", settings.bbs_handle);
    snprintf(B.try_key, sizeof B.try_key, "%s", settings.bbs_key);
    if (password && ui_mode == MODE_BBS) {
        open_handle(B.view, 1);
        snprintf(B.handle, sizeof B.handle, "%s", tried);
    }
    status(COL_RED, "%s", why);
}

static void on_reply(int kind, bool ok, char *body, size_t len) {
    if (!ok) {
        if (kind == R_HELLO) { hello_refused(body); return; }
        status(COL_RED, "%s", body);
        return;
    }
    char *rest = body;
    switch (kind) {
        case R_HELLO: {
            char *name = next_line(&rest), *state = next_line(&rest);
            snprintf(B.name, sizeof B.name, "%s", name ? name : B.host);
            snprintf(B.motd, sizeof B.motd, "%s", rest);
            B.owner = state && (!strcmp(state, "owner") || !strcmp(state, "claimed"));
            /* the BBS took them: keep them */
            char err[256];
            if (strcmp(settings.bbs_handle, B.try_handle) || strcmp(settings.bbs_key, B.try_key)) {
                snprintf(settings.bbs_handle, sizeof settings.bbs_handle, "%s", B.try_handle);
                snprintf(settings.bbs_key, sizeof settings.bbs_key, "%s", B.try_key);
                settings_save(err, sizeof err);
            }
            const char *how = !state ? "" : !strcmp(state, "claimed") ? ": the handle is yours here now"
                            : !strcmp(state, "open") ? " (no password: H sets one)" : "";
            if (B.view == V_CALLING) {
                B.view = V_HOME;
                B.sel[V_HOME] = B.top[V_HOME] = 0;
                status(ui_col(COL_SKY), "connected to %s as %s%s", B.name, settings.bbs_handle, how);
            } else status(!strcmp(how, ": the handle is yours here now") ? COL_GREEN : ui_col(COL_SKY), "you are %s now%s", settings.bbs_handle, how);
            requestf(R_BOARDS, "BOARDS");
            break;
        }
        case R_PASSWD: {
            char err[256];
            snprintf(settings.bbs_key, sizeof settings.bbs_key, "%s", B.new_key);
            snprintf(B.try_key, sizeof B.try_key, "%s", B.new_key);
            settings_save(err, sizeof err);
            status(COL_GREEN, "password changed for %s", settings.bbs_handle);
            break;
        }
        case R_BOARDS: {
            B.nboards = 0;
            char *l;
            while ((l = next_line(&rest)) && B.nboards < MAX_BOARDS) {
                Board *b = &B.boards[B.nboards++];
                snprintf(b->name, sizeof b->name, "%s", field(&l));
                b->posts = atoi(field(&l));
                b->time = atoll(field(&l));
                snprintf(b->about, sizeof b->about, "%s", field(&l));
            }
            break;
        }
        case R_LIST: {
            free(B.posts);
            B.posts = calloc(MAX_POSTS, sizeof *B.posts);
            B.nposts = 0;
            char *l;
            while ((l = next_line(&rest)) && B.nposts < MAX_POSTS) {
                Post *p = &B.posts[B.nposts++];
                p->id = atoi(field(&l));
                p->time = atoll(field(&l));
                snprintf(p->author, sizeof p->author, "%s", field(&l));
                snprintf(p->subject, sizeof p->subject, "%s", field(&l));
            }
            B.sel[V_POSTS] = clampi(B.sel[V_POSTS], 0, B.nposts ? B.nposts - 1 : 0);
            B.boards[B.board].posts = B.nposts;
            break;
        }
        case R_READ: {
            char *head = next_line(&rest);
            if (!head) break;
            B.post.id = B.posts && B.sel[V_POSTS] < B.nposts ? B.posts[B.sel[V_POSTS]].id : 0;
            snprintf(B.post.author, sizeof B.post.author, "%s", field(&head));
            B.post.time = atoll(field(&head));
            snprintf(B.post.subject, sizeof B.post.subject, "%s", field(&head));
            free(B.post_text);
            B.post_text = strdup(rest);
            wrap(B.post_text, COLS);
            B.view = V_READ;
            break;
        }
        case R_POST:
            status(COL_GREEN, "posted on %s", B.boards[B.board].name);
            B.subject[0] = B.body[0] = 0;
            B.cur_s = B.cur_b = B.body_top = 0;
            B.view = V_POSTS;
            B.sel[V_POSTS] = B.top[V_POSTS] = 0;            /* the new post is the newest */
            requestf(R_LIST, "LIST %s", B.boards[B.board].name);
            break;
        case R_FILES: {
            free(B.files);
            B.files = calloc(MAX_FILES, sizeof *B.files);
            B.nfiles = 0;
            char *l;
            while ((l = next_line(&rest)) && B.nfiles < MAX_FILES) {
                File *f = &B.files[B.nfiles++];
                snprintf(f->name, sizeof f->name, "%s", field(&l));
                f->size = atoll(field(&l));
                f->time = atoll(field(&l));
                snprintf(f->uploader, sizeof f->uploader, "%s", field(&l));
                snprintf(f->title, sizeof f->title, "%s", field(&l));
                snprintf(f->author, sizeof f->author, "%s", field(&l));
                snprintf(f->version, sizeof f->version, "%s", field(&l));
                f->downloads = atol(field(&l));
            }
            B.files_loaded = true;
            B.sel[V_FILES] = clampi(B.sel[V_FILES], 0, B.nfiles ? B.nfiles - 1 : 0);
            break;
        }
        case R_GET: got_get(body, len); break;
        case R_PUT:
            status(COL_GREEN, "uploaded %s to %s", cart.name, B.name);
            requestf(R_FILES, "FILES");
            break;
        default: break;
    }
}

/* ---------------------------------------------------------------- carts */

/* a cart came down: unpack it beside the others (rocket, rocket-2 ...) */
static void got_get(const char *zip, size_t len) {
    const File *f = &B.files[B.sel[V_FILES]];
    const char *tmpdir = ge_temp_dir();
    char tmp[PATH_MAX + 64], name[BBS_NAME_MAX + 8], dir[4096], err[512];
    if (!tmpdir) { status(COL_RED, "could not make a temporary folder"); return; }
    snprintf(tmp, sizeof tmp, "%s/%s.zip", tmpdir, f->name);
    FILE *out = fopen(tmp, "wb");
    bool ok = out && fwrite(zip, 1, len, out) == len;
    if (out) ok = fclose(out) == 0 && ok;
    snprintf(name, sizeof name, "%s", f->name);
    for (int n = 2; ok && cart_exists(name) && n < 100; n++) snprintf(name, sizeof name, "%s-%d", f->name, n);
    if (!ok) snprintf(err, sizeof err, "could not write %s", tmp);
    else ok = archive_unpack(tmp, name, dir, sizeof dir, err, sizeof err);
    remove(tmp);
    rmdir(tmpdir);
    if (!ok) { status(COL_RED, "%s", err); return; }
    f = &B.files[B.sel[V_FILES]];
    if (!B.load_after) {
        status(COL_GREEN, "got %s: it's in the carts folder as %s", f->title, name);
        return;
    }
    char msg[300], cmd[4200];
    snprintf(msg, sizeof msg, "got %s from %s: carts/%s", f->title, B.name, name);
    leave(msg, COL_GREEN);
    snprintf(cmd, sizeof cmd, "load %s", dir);
    shell_exec(cmd);                     /* asks first if there are unsaved changes */
}

static void get_file(bool load) {
    if (!B.nfiles || B.req != R_NONE) return;
    B.load_after = load;
    status(ui_col(COL_SKY), "getting %s...", B.files[B.sel[V_FILES]].name);
    requestf(R_GET, "GET %s", B.files[B.sel[V_FILES]].name);
}

/* U: what's wrong with putting the loaded cart up, or NULL */
static const char *put_problem(void) {
    if (!cart.loaded) return "no cart loaded";
    if (cart.untitled) return "untitled cart: SAVE name first";
    if (ui_unsaved()) return "SAVE first: uploading sends the files on disk";
    if (strlen(cart.name) > BBS_NAME_MAX) return "the cart's folder name is too long for a BBS (40 at most)";
    return NULL;
}

static void put_cart(void) {
    char err[512], line[128];
    size_t len;
    uint8_t *zip = archive_pack(cart.dir, cart.name, false, &len, err, sizeof err);
    if (!zip) { status(COL_RED, "%s", err); return; }
    if (len > BBS_UPLOAD_MAX) status(COL_ORANGE, "%s is %lu KB zipped: the BBS may turn it away", cart.name, (unsigned long)(len >> 10));
    else status(ui_col(COL_SKY), "uploading %s...", cart.name);
    snprintf(line, sizeof line, "PUT %s %zu", cart.name, len);
    request(R_PUT, line, zip, len);
    free(zip);
}

/* ---------------------------------------------------------------- opening */

static void open_handle(int back, int field) {
    snprintf(B.handle, sizeof B.handle, "%s", B.try_handle);
    memset(B.password, 0, sizeof B.password);
    B.hfield = field;
    B.back = back;
    B.view = V_HANDLE;
}

void bbs_open(const char *arg) {
    char host[128] = "";
    int port = BBS_PORT;
    if (!arg || !*arg) {
        arg = BBS_DEFAULT;
        shell_print("calling " BBS_DEFAULT " (BBS address calls another)", ui_col(COL_SKY));
    }
    if (sscanf(arg, "%127s %d", host, &port) < 1) return;
    char *colon = strchr(host, ':');
    if (colon) { *colon = 0; port = atoi(colon + 1); }
    if (!*host || port < 1 || port > 65535) { shell_print("usage: BBS address[:port]", COL_RED); return; }
    hang_up_quietly();
    snprintf(B.host, sizeof B.host, "%s", host);
    B.port = port;
    B.nboards = B.nposts = B.nfiles = 0;
    B.files_loaded = false;
    B.name[0] = B.motd[0] = B.status[0] = 0;
    memset(B.sel, 0, sizeof B.sel);
    memset(B.top, 0, sizeof B.top);
    B.discard = B.confirm_put = B.owner = false;
    snprintf(B.try_handle, sizeof B.try_handle, "%s", settings.bbs_handle);
    snprintf(B.try_key, sizeof B.try_key, "%s", settings.bbs_key);
    ui_mode = MODE_BBS;
    if (!bbs_handle_ok(settings.bbs_handle)) open_handle(V_CALLING, 0);   /* who you are, before the first call */
    else call();
}

/* ---------------------------------------------------------------- lists */

static int list_rows(void) { return (BOT_Y - 2 - TOP_Y) / ROW_H; }

/* Up/Down/PgUp/PgDn/Home/End on a list of n; true if it was one of those */
static bool list_key(int v, int n, int rows, int sc) {
    int *sel = &B.sel[v];
    switch (sc) {
        case SDL_SCANCODE_UP: (*sel)--; break;
        case SDL_SCANCODE_DOWN: (*sel)++; break;
        case SDL_SCANCODE_PAGEUP: *sel -= rows; break;
        case SDL_SCANCODE_PAGEDOWN: *sel += rows; break;
        case SDL_SCANCODE_HOME: *sel = 0; break;
        case SDL_SCANCODE_END: *sel = n - 1; break;
        default: return false;
    }
    *sel = clampi(*sel, 0, n > 0 ? n - 1 : 0);
    if (*sel < B.top[v]) B.top[v] = *sel;
    if (*sel >= B.top[v] + rows) B.top[v] = *sel - rows + 1;
    return true;
}

/* the wheel scrolls, a click picks; returns the row clicked a second time (-1: none) */
static int list_mouse(int v, int n, int y0, int rows) {
    B.top[v] = clampi(B.top[v] - in.wheel * 3, 0, n > rows ? n - rows : 0);
    if (!in.mouse_hit[1] || in.mouse_y < y0 || in.mouse_y >= y0 + rows * ROW_H) return -1;
    int i = B.top[v] + (in.mouse_y - y0) / ROW_H;
    if (i >= n) return -1;
    if (B.sel[v] == i) return i;
    B.sel[v] = i;
    return -1;
}

static void when(long long t, char *out, size_t n) {
    if (t <= 0) { snprintf(out, n, "-"); return; }
    time_t tt = (time_t)t;
    struct tm *tm = localtime(&tt);
    if (tm) strftime(out, n, "%Y-%m-%d", tm);
    else snprintf(out, n, "-");
}

static void bar(const char *left, const char *right) {
    draw_rect(0, 0, SCREEN_W, FONT_H, UI_RGB(0, 1, 2), true);
    int rw = right ? text_width(right) : 0;
    ui_bar_text(left, 3, 0, SCREEN_W - rw - 10, COL_YELLOW);
    if (right) draw_text(right, SCREEN_W - 3 - rw, 0, UI_RGB(2, 3, 3));
}

static void footer(const char *hint) {
    draw_rect(0, BOT_Y, SCREEN_W, FONT_H, UI_RGB(0, 1, 2), true);
    if (B.req == R_GET || B.req == R_PUT) {
        char buf[120];
        if (B.req == R_PUT) snprintf(buf, sizeof buf, "uploading... %zu KB to go", (B.out.n - B.outpos) >> 10);
        else if (B.reply_head) snprintf(buf, sizeof buf, "getting... %zu of %zu KB", B.in.n >> 10, B.reply_len >> 10);
        else snprintf(buf, sizeof buf, "getting...");
        draw_text(buf, 3, BOT_Y, COL_YELLOW);
    } else if (B.status[0] && frame_count < B.status_until) {
        ui_bar_text(B.status, 3, BOT_Y, STATUS_BAR_END, B.status_color);
        if (ui_status_close(BOT_Y)) B.status[0] = 0;
    } else ui_bar_text(hint, 3, BOT_Y, BAR_END, UI_RGB(2, 3, 3));
}

static void row_bg(int y, bool on) { if (on) draw_rect(0, y, SCREEN_W, ROW_H, COL_YELLOW, true); }

/* text cut to fit `chars` characters */
static int cut_text(const char *s, int chars, int x, int y, int color) {
    char buf[256];
    snprintf(buf, sizeof buf, "%.*s", chars < 255 ? chars : 255, s);
    return draw_text(buf, x, y, color);
}

static const char *right_bar(void) {
    static char buf[200];
    snprintf(buf, sizeof buf, "%s@%s", settings.bbs_handle, B.host);
    return buf;
}

/* ---------------------------------------------------------------- views */

/* Enter on the handle screen: call with them, change them, or change the password */
static void handle_enter(void) {
    if (!bbs_handle_ok(B.handle)) { status(COL_RED, "a handle is 1-%d letters, digits, - and _", BBS_HANDLE_MAX); B.hfield = 0; return; }
    if (B.back != V_CALLING && B.req != R_NONE) return;
    bool same = !strcasecmp(B.handle, settings.bbs_handle);
    char key[BBS_KEY_HEX + 1] = "";
    if (B.password[0]) bbs_key_of(B.handle, B.password, key);
    else if (same) snprintf(key, sizeof key, "%s", settings.bbs_key);   /* empty: keep the one there is */
    memset(B.password, 0, sizeof B.password);
    if (B.back != V_CALLING && same && B.owner && key[0] && strcmp(key, settings.bbs_key)) {
        snprintf(B.new_key, sizeof B.new_key, "%s", key);
        B.view = B.back;
        status(ui_col(COL_SKY), "changing the password...");
        requestf(R_PASSWD, "PASSWD %s", key);
        return;
    }
    snprintf(B.try_handle, sizeof B.try_handle, "%s", B.handle);
    snprintf(B.try_key, sizeof B.try_key, "%s", key);
    if (B.back == V_CALLING) { call(); return; }
    B.view = B.back;
    hello();
}

static void view_handle(void) {
    for (int i = 0; i < in.nevents && B.view == V_HANDLE && ui_mode == MODE_BBS; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type == EV_TEXT && !(ev->mod & (MOD_CTRL | MOD_ALT))) {
            for (const char *p = ev->text; *p; p++) {
                if (B.hfield == 1) {               /* a password is taken as typed */
                    size_t n = strlen(B.password);
                    if (n < BBS_PASSWORD_MAX && *p >= 32 && *p <= 126) { B.password[n] = *p; B.password[n + 1] = 0; }
                    continue;
                }
                size_t n = strlen(B.handle);
                int c = ui_input_case((unsigned char)*p);
                if (n < BBS_HANDLE_MAX && (isalnum(c) || c == '-' || c == '_')) { B.handle[n] = (char)c; B.handle[n + 1] = 0; }
            }
            continue;
        }
        if (ev->type != EV_KEY) continue;
        char *s = B.hfield ? B.password : B.handle;
        switch (ev->sc) {
            case SDL_SCANCODE_BACKSPACE: if (s[0]) s[strlen(s) - 1] = 0; break;
            case SDL_SCANCODE_TAB: case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN: B.hfield = !B.hfield; break;
            case SDL_SCANCODE_ESCAPE:
                memset(B.password, 0, sizeof B.password);
                if (B.back == V_CALLING) { leave(NULL, 0); return; }
                B.view = B.back;
                break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: handle_enter(); break;
            default: break;
        }
    }
    if (B.view != V_HANDLE || ui_mode != MODE_BBS) return;
    int y = TOP_Y + 20, py = y + FONT_H + 10, w = 6 * BBS_PASSWORD_MAX / 2 + 8;
    if (in.mouse_hit[1] && in.mouse_x >= 90 && in.mouse_x < 90 + w) {
        if (in.mouse_y >= y - 2 && in.mouse_y < y + FONT_H + 2) B.hfield = 0;
        else if (in.mouse_y >= py - 2 && in.mouse_y < py + FONT_H + 2) B.hfield = 1;
    }
    draw_cls(UI_RGB(0, 0, 1));
    bar("BBS", B.host);
    bool blink = (frame_count / 30) % 2 == 0;
    const char *labels[2] = {"your handle", "password"};
    for (int f = 0; f < 2; f++) {
        int fy = f ? py : y;
        char shown[BBS_PASSWORD_MAX + 1];
        if (f) {                                   /* one * a character, as many as fit */
            size_t n = strlen(B.password), max = BBS_PASSWORD_MAX / 2;
            memset(shown, '*', n < max ? n : max);
            shown[n < max ? n : max] = 0;
        } else snprintf(shown, sizeof shown, "%s", B.handle);
        draw_text(labels[f], 10, fy, B.hfield == f ? COL_YELLOW : COL_WHITE);
        draw_rect(90, fy - 2, w, FONT_H + 4, COL_BLACK, true);
        draw_rect(90, fy - 2, w, FONT_H + 4, B.hfield == f ? COL_YELLOW : UI_RGB(1, 2, 2), false);
        int ex = draw_text(shown, 93, fy, COL_WHITE);
        if (B.hfield == f && blink) draw_char(127, ex, fy, COL_YELLOW);
    }
    bool mine = B.back != V_CALLING && B.owner && !strcasecmp(B.handle, settings.bbs_handle);
    const char *about[] = {
        "your handle is the name others see on your posts",
        "and uploads: letters, digits, - and _, up to 16.",
        "",
        mine ? "it's yours on this BBS: a password typed here" : "a password claims the handle on each BBS you",
        mine ? "becomes its new one." : "call: no one else can use it there after that.",
        settings.bbs_key[0] && !strcasecmp(B.handle, settings.bbs_handle) ? "left empty, the password you have is kept."
                                                                           : "left empty, anyone can use the handle.",
    };
    for (int i = 0; i < 6; i++) draw_text(about[i], 10, py + 24 + FONT_H * i, UI_RGB(1, 2, 2));
    footer("Tab: handle/password   Enter: use them   Esc: back");
}

static void view_calling(void) {
    for (int i = 0; i < in.nevents; i++)
        if (in.events[i].type == EV_KEY && in.events[i].sc == SDL_SCANCODE_ESCAPE) { leave("hung up", COL_GREY); return; }
    draw_cls(UI_RGB(0, 0, 1));
    bar("BBS", B.host);
    char buf[200];
    snprintf(buf, sizeof buf, "calling %s:%d %.*s", B.host, B.port, (int)(frame_count / 15 % 4), "...");
    draw_text(buf, 10, TOP_Y + 20, COL_WHITE);
    footer("Esc: hang up");
}

/* home: the welcome, then each board, then "files" */
static int motd_lines(void) {
    wrap(B.motd, COLS);
    return B.nlines < 8 ? B.nlines : 8;
}

static void open_home_row(int i) {
    if (B.req != R_NONE) return;
    if (i < B.nboards) {
        B.board = i;
        B.nposts = 0;
        B.sel[V_POSTS] = B.top[V_POSTS] = 0;
        B.view = V_POSTS;
        requestf(R_LIST, "LIST %s", B.boards[i].name);
    } else {
        B.view = V_FILES;
        requestf(R_FILES, "FILES");
    }
}

static void view_home(void) {
    int n = B.nboards + 1, ml = motd_lines();
    int y0 = TOP_Y + ml * FONT_H + 6 + FONT_H + 2;
    int rows = (BOT_Y - 2 - y0) / ROW_H;
    for (int i = 0; i < in.nevents && B.view == V_HOME && ui_mode == MODE_BBS; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type != EV_KEY) continue;
        if (list_key(V_HOME, n, rows, ev->sc)) continue;
        switch (ev->sc) {
            case SDL_SCANCODE_ESCAPE: {
                char msg[160];
                snprintf(msg, sizeof msg, "hung up on %s", B.name);
                leave(msg, COL_GREY);
                return;
            }
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: open_home_row(B.sel[V_HOME]); break;
            case SDL_SCANCODE_F: B.sel[V_HOME] = B.nboards; open_home_row(B.nboards); break;
            case SDL_SCANCODE_H: open_handle(V_HOME, 0); return;
            default: break;
        }
    }
    if (B.view != V_HOME || ui_mode != MODE_BBS) return;
    int hit = list_mouse(V_HOME, n, y0, rows);
    if (hit >= 0) { open_home_row(hit); return; }
    draw_cls(UI_RGB(0, 0, 1));
    bar(B.name, right_bar());
    for (int i = 0; i < ml; i++) draw_text(B.lines[i], 6, TOP_Y + i * FONT_H, COL_WHITE);
    int hy = y0 - FONT_H - 2;
    draw_text("board", 6, hy, UI_RGB(1, 2, 3));
    draw_text("posts", 108, hy, UI_RGB(1, 2, 3));
    draw_text("newest", 150, hy, UI_RGB(1, 2, 3));
    for (int r = 0; r < rows && B.top[V_HOME] + r < n; r++) {
        int i = B.top[V_HOME] + r, y = y0 + r * ROW_H;
        bool on = i == B.sel[V_HOME];
        row_bg(y, on);
        if (i == B.nboards) {
            draw_text("files", 6, y, on ? COL_BLACK : COL_LIME);
            draw_text("carts to get, and a place for yours", 222, y, on ? COL_BLACK : UI_RGB(1, 2, 2));
            continue;
        }
        const Board *b = &B.boards[i];
        char buf[64], day[16];
        cut_text(b->name, 16, 6, y, on ? COL_BLACK : COL_WHITE);
        when(b->time, day, sizeof day);
        snprintf(buf, sizeof buf, "%5d", b->posts);
        draw_text(buf, 108, y, on ? COL_BLACK : UI_RGB(2, 3, 3));
        if (b->posts) draw_text(day, 150, y, on ? COL_BLACK : UI_RGB(1, 2, 2));
        cut_text(b->about, 29, 222, y, on ? COL_BLACK : UI_RGB(1, 2, 2));
    }
    footer("Enter: open   F: files   H: handle   Esc: hang up");
}

static void compose_start(const char *subject) {
    snprintf(B.subject, sizeof B.subject, "%s", subject);
    B.body[0] = 0;
    B.cur_s = (int)strlen(B.subject);
    B.cur_b = B.body_top = 0;
    B.field = subject[0] ? 1 : 0;
    B.discard = false;
    B.view = V_COMPOSE;
}

static void view_posts(void) {
    int rows = list_rows() - 1, y0 = TOP_Y + ROW_H;
    const Board *b = &B.boards[B.board];
    for (int i = 0; i < in.nevents && B.view == V_POSTS; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type != EV_KEY) continue;
        if (list_key(V_POSTS, B.nposts, rows, ev->sc)) continue;
        switch (ev->sc) {
            case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: B.view = V_HOME; requestf(R_BOARDS, "BOARDS"); break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE:
                if (B.nposts && B.req == R_NONE) requestf(R_READ, "READ %s %d", b->name, B.posts[B.sel[V_POSTS]].id);
                break;
            case SDL_SCANCODE_N: compose_start(""); return;
            default: break;
        }
    }
    if (B.view != V_POSTS) return;
    int hit = list_mouse(V_POSTS, B.nposts, y0, rows);
    if (hit >= 0 && B.req == R_NONE) requestf(R_READ, "READ %s %d", b->name, B.posts[hit].id);
    draw_cls(UI_RGB(0, 0, 1));
    char title[120];
    snprintf(title, sizeof title, "%s / %s", B.name, b->name);
    bar(title, right_bar());
    draw_text("date", 6, TOP_Y, UI_RGB(1, 2, 3));
    draw_text("from", 72, TOP_Y, UI_RGB(1, 2, 3));
    draw_text("subject", 174, TOP_Y, UI_RGB(1, 2, 3));
    if (!B.nposts) draw_text(B.req == R_LIST ? "..." : "no posts yet: N writes the first", 6, y0, UI_RGB(1, 2, 2));
    for (int r = 0; r < rows && B.top[V_POSTS] + r < B.nposts; r++) {
        int i = B.top[V_POSTS] + r, y = y0 + r * ROW_H;
        const Post *p = &B.posts[i];
        bool on = i == B.sel[V_POSTS];
        char day[16];
        row_bg(y, on);
        when(p->time, day, sizeof day);
        draw_text(day, 6, y, on ? COL_BLACK : UI_RGB(1, 2, 2));
        cut_text(p->author, 16, 72, y, on ? COL_BLACK : UI_RGB(2, 3, 3));
        cut_text(p->subject, 37, 174, y, on ? COL_BLACK : COL_WHITE);
    }
    footer("Enter: read   N: new post   Esc: boards");
}

static void view_read(void) {
    int rows = list_rows() - 3, y0 = TOP_Y + 3 * ROW_H;
    int maxs = B.nlines > rows ? B.nlines - rows : 0;
    for (int i = 0; i < in.nevents && B.view == V_READ; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type != EV_KEY) continue;
        switch (ev->sc) {
            case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: B.view = V_POSTS; break;
            case SDL_SCANCODE_UP: B.scroll--; break;
            case SDL_SCANCODE_DOWN: B.scroll++; break;
            case SDL_SCANCODE_PAGEUP: B.scroll -= rows; break;
            case SDL_SCANCODE_PAGEDOWN: case SDL_SCANCODE_SPACE: B.scroll += rows; break;
            case SDL_SCANCODE_HOME: B.scroll = 0; break;
            case SDL_SCANCODE_END: B.scroll = maxs; break;
            case SDL_SCANCODE_R: {
                char re[BBS_SUBJECT_MAX + 8];
                if (!strncasecmp(B.post.subject, "re: ", 4)) snprintf(re, sizeof re, "%s", B.post.subject);
                else snprintf(re, sizeof re, "re: %s", B.post.subject);
                re[BBS_SUBJECT_MAX] = 0;
                compose_start(re);
                return;
            }
            default: break;
        }
    }
    if (B.view != V_READ) return;
    B.scroll = clampi(B.scroll - in.wheel * 3, 0, maxs);
    draw_cls(UI_RGB(0, 0, 1));
    char title[120], day[16], buf[200];
    snprintf(title, sizeof title, "%s / %s", B.name, B.boards[B.board].name);
    bar(title, right_bar());
    when(B.post.time, day, sizeof day);
    draw_text(B.post.subject, 6, TOP_Y, COL_YELLOW);
    snprintf(buf, sizeof buf, "from %s, %s", B.post.author, day);
    draw_text(buf, 6, TOP_Y + ROW_H, UI_RGB(2, 3, 3));
    draw_rect(6, TOP_Y + 2 * ROW_H + 4, SCREEN_W - 12, 1, UI_RGB(0, 1, 2), true);
    for (int r = 0; r < rows && B.scroll + r < B.nlines; r++) draw_text(B.lines[B.scroll + r], 6, y0 + r * ROW_H, COL_WHITE);
    if (B.scroll > 0) draw_text("^", SCREEN_W - 9, y0, UI_RGB(2, 3, 3));
    if (B.scroll < maxs) draw_text("v", SCREEN_W - 9, y0 + (rows - 1) * ROW_H, UI_RGB(2, 3, 3));
    footer("Up/Down: scroll   R: reply   Esc: posts");
}

/* ---- compose: the body is edited as a string, shown wrapped ---- */

/* where each wrapped row of the body starts; returns how many rows */
static int body_rows(int *starts, int max) {
    int n = 0, i = 0, len = (int)strlen(B.body);
    starts[n++] = 0;
    int line = 0;
    while (i < len && n < max) {
        if (B.body[i] == '\n') { starts[n++] = i + 1; line = i + 1; i++; continue; }
        if (i - line >= COLS) {          /* break at the last space, if the row has one */
            int b = i;
            while (b > line && B.body[b - 1] != ' ') b--;
            if (b == line) b = i;
            starts[n++] = b;
            line = b;
            i = b;
            continue;
        }
        i++;
    }
    return n;
}

static int row_of(const int *starts, int n, int pos) {
    int r = 0;
    while (r + 1 < n && starts[r + 1] <= pos) r++;
    return r;
}

static void insert(char *s, int max, int *cur, const char *t, bool newlines) {
    for (const char *p = t; *p; p++) {
        int n = (int)strlen(s), c = ui_input_case((unsigned char)*p);
        if (n >= max) break;
        if (c == '\n' ? !newlines : (c < 32 || c > 126)) continue;
        memmove(s + *cur + 1, s + *cur, (size_t)(n - *cur + 1));
        s[(*cur)++] = (char)c;
    }
}

static void compose_send(void) {
    const char *s = B.subject;
    while (*s == ' ') s++;
    if (!*s) { status(COL_ORANGE, "a post needs a subject"); B.field = 0; return; }
    const char *t = B.body;
    while (*t == ' ' || *t == '\n') t++;
    if (!*t) { status(COL_ORANGE, "a post needs some text"); B.field = 1; return; }
    if (B.req != R_NONE) return;
    char line[128];
    size_t sl = strlen(B.subject), bl = strlen(B.body);
    char *body = malloc(sl + bl + 2);
    memcpy(body, B.subject, sl);
    body[sl] = '\n';
    memcpy(body + sl + 1, B.body, bl);
    snprintf(line, sizeof line, "POST %s %zu", B.boards[B.board].name, sl + 1 + bl);
    request(R_POST, line, body, sl + 1 + bl);
    free(body);
    status(ui_col(COL_SKY), "posting...");
}

static void view_compose(void) {
    int starts[BBS_POST_MAX + 2];
    int nrows = body_rows(starts, BBS_POST_MAX + 2);
    int by = TOP_Y + 2 * ROW_H + 6, rows = (BOT_Y - 4 - by) / ROW_H;
    for (int i = 0; i < in.nevents && B.view == V_COMPOSE; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type == EV_TEXT) {
            if (ev->mod & (MOD_CTRL | MOD_ALT)) continue;
            if (B.field == 0) insert(B.subject, BBS_SUBJECT_MAX, &B.cur_s, ev->text, false);
            else insert(B.body, BBS_POST_MAX, &B.cur_b, ev->text, true);
            B.discard = false;
            nrows = body_rows(starts, BBS_POST_MAX + 2);
            continue;
        }
        if (ev->type != EV_KEY) continue;
        bool ctrl = ev->mod & MOD_CTRL;
        if (ev->sc == SDL_SCANCODE_ESCAPE) {
            if ((B.subject[0] || B.body[0]) && !B.discard) { B.discard = true; status(COL_ORANGE, "Esc again throws the post away"); }
            else { B.view = V_POSTS; B.status[0] = 0; }
            continue;
        }
        B.discard = false;
        if (ctrl && (ev->sc == SDL_SCANCODE_S || ev->sc == SDL_SCANCODE_RETURN || ev->sc == SDL_SCANCODE_KP_ENTER)) { compose_send(); continue; }
        if (ctrl && ev->sc == SDL_SCANCODE_V) {
            char *clip = clipboard_get();
            if (B.field == 0) insert(B.subject, BBS_SUBJECT_MAX, &B.cur_s, clip, false);
            else insert(B.body, BBS_POST_MAX, &B.cur_b, clip, true);
            free(clip);
            nrows = body_rows(starts, BBS_POST_MAX + 2);
            continue;
        }
        char *s = B.field ? B.body : B.subject;
        int *cur = B.field ? &B.cur_b : &B.cur_s, n = (int)strlen(s);
        int r = row_of(starts, nrows, *cur);
        switch (ev->sc) {
            case SDL_SCANCODE_TAB: B.field = !B.field; break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER:
                if (B.field == 0) B.field = 1;
                else insert(B.body, BBS_POST_MAX, &B.cur_b, "\n", true);
                break;
            case SDL_SCANCODE_LEFT: if (*cur > 0) (*cur)--; break;
            case SDL_SCANCODE_RIGHT: if (*cur < n) (*cur)++; break;
            case SDL_SCANCODE_HOME: *cur = B.field ? starts[r] : 0; break;
            case SDL_SCANCODE_END:
                if (!B.field) *cur = n;
                else {                    /* the row's end: before the newline or the space it broke at */
                    int e = r + 1 < nrows ? starts[r + 1] : n;
                    if (r + 1 < nrows && e > starts[r] && (s[e - 1] == '\n' || s[e - 1] == ' ')) e--;
                    *cur = e;
                }
                break;
            case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN: {
                if (!B.field) { if (ev->sc == SDL_SCANCODE_DOWN) B.field = 1; break; }
                int to = r + (ev->sc == SDL_SCANCODE_DOWN ? 1 : -1);
                if (to < 0) { B.field = 0; break; }
                if (to >= nrows) break;
                int col = *cur - starts[r], end = to + 1 < nrows ? starts[to + 1] - 1 : n;
                *cur = starts[to] + col < end ? starts[to] + col : end;
                break;
            }
            case SDL_SCANCODE_BACKSPACE:
                if (*cur > 0) { memmove(s + *cur - 1, s + *cur, (size_t)(n - *cur + 1)); (*cur)--; }
                break;
            case SDL_SCANCODE_DELETE:
                if (*cur < n) memmove(s + *cur, s + *cur + 1, (size_t)(n - *cur));
                break;
            default: break;
        }
        nrows = body_rows(starts, BBS_POST_MAX + 2);
    }
    if (B.view != V_COMPOSE) return;
    if (in.mouse_hit[1]) {
        if (in.mouse_y >= TOP_Y && in.mouse_y < TOP_Y + ROW_H + 2) B.field = 0;
        else if (in.mouse_y >= by) B.field = 1;
    }
    /* keep the cursor's row on screen */
    int cr = row_of(starts, nrows, B.cur_b);
    if (cr < B.body_top) B.body_top = cr;
    if (cr >= B.body_top + rows) B.body_top = cr - rows + 1;

    draw_cls(UI_RGB(0, 0, 1));
    char title[120];
    snprintf(title, sizeof title, "%s / %s: new post", B.name, B.boards[B.board].name);
    bar(title, right_bar());
    bool blink = (frame_count / 30) % 2 == 0;
    draw_text("subject", 6, TOP_Y + 1, B.field == 0 ? COL_YELLOW : UI_RGB(1, 2, 3));
    draw_rect(54, TOP_Y - 1, SCREEN_W - 60, FONT_H + 3, COL_BLACK, true);
    draw_text(B.subject, 57, TOP_Y + 1, COL_WHITE);
    if (B.field == 0 && blink) {
        char tmp[BBS_SUBJECT_MAX + 1];
        snprintf(tmp, sizeof tmp, "%.*s", B.cur_s, B.subject);
        draw_char(127, 57 + text_width(tmp), TOP_Y + 1, COL_YELLOW);
    }
    char count[48];
    snprintf(count, sizeof count, "%d/%d", (int)strlen(B.body), BBS_POST_MAX);
    draw_text(count, SCREEN_W - 6 - text_width(count), TOP_Y + ROW_H + 3, UI_RGB(1, 2, 2));
    draw_text("text", 6, TOP_Y + ROW_H + 3, B.field == 1 ? COL_YELLOW : UI_RGB(1, 2, 3));
    draw_rect(3, by - 2, SCREEN_W - 6, rows * ROW_H + 3, COL_BLACK, true);
    int len = (int)strlen(B.body);
    for (int r = 0; r < rows && B.body_top + r < nrows; r++) {
        int row = B.body_top + r, a = starts[row], e = row + 1 < nrows ? starts[row + 1] : len;
        char buf[COLS + 2];
        int k = 0;
        for (int i = a; i < e && k < COLS + 1; i++) if (B.body[i] != '\n') buf[k++] = B.body[i];
        buf[k] = 0;
        draw_text(buf, 6, by + r * ROW_H, COL_WHITE);
        if (B.field == 1 && blink && row == cr) {
            char tmp[COLS + 2];
            snprintf(tmp, sizeof tmp, "%.*s", B.cur_b - a, B.body + a);
            draw_char(127, 6 + text_width(tmp), by + r * ROW_H, COL_YELLOW);
        }
    }
    footer("Tab: subject/text   Ctrl+S: post   Esc: throw away");
}

static void view_files(void) {
    int rows = list_rows() - 2, y0 = TOP_Y + ROW_H;
    for (int i = 0; i < in.nevents && B.view == V_FILES && ui_mode == MODE_BBS; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type != EV_KEY) continue;
        if (B.confirm_put) {
            B.confirm_put = false;
            if (ev->sc == SDL_SCANCODE_Y || ev->sc == SDL_SCANCODE_RETURN) put_cart();
            else status(COL_GREY, "not uploaded");
            continue;
        }
        if (list_key(V_FILES, B.nfiles, rows, ev->sc)) continue;
        switch (ev->sc) {
            case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: B.view = V_HOME; break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: get_file(true); break;
            case SDL_SCANCODE_D: get_file(false); break;
            case SDL_SCANCODE_U: {
                const char *why = put_problem();
                if (why) status(COL_ORANGE, "%s", why);
                else if (B.req == R_NONE) B.confirm_put = true;
                break;
            }
            default: break;
        }
    }
    if (B.view != V_FILES || ui_mode != MODE_BBS) return;
    int hit = list_mouse(V_FILES, B.nfiles, y0, rows);
    if (hit >= 0) get_file(true);
    if (ui_mode != MODE_BBS) return;
    draw_cls(UI_RGB(0, 0, 1));
    char title[120];
    snprintf(title, sizeof title, "%s / files", B.name);
    bar(title, right_bar());
    draw_text("cart", 6, TOP_Y, UI_RGB(1, 2, 3));
    draw_text("ver", 186, TOP_Y, UI_RGB(1, 2, 3));
    draw_text("by", 228, TOP_Y, UI_RGB(1, 2, 3));
    draw_text("KB", SCREEN_W - 6 - text_width("KB"), TOP_Y, UI_RGB(1, 2, 3));
    if (!B.nfiles) draw_text(!B.files_loaded ? "..." : "no carts yet: U puts the loaded cart up", 6, y0, UI_RGB(1, 2, 2));
    for (int r = 0; r < rows && B.top[V_FILES] + r < B.nfiles; r++) {
        int i = B.top[V_FILES] + r, y = y0 + r * ROW_H;
        const File *f = &B.files[i];
        bool on = i == B.sel[V_FILES];
        char kb[24];
        row_bg(y, on);
        cut_text(f->title, 29, 6, y, on ? COL_BLACK : COL_WHITE);
        cut_text(f->version, 6, 186, y, on ? COL_BLACK : UI_RGB(1, 2, 2));
        cut_text(f->author[0] ? f->author : f->uploader, 20, 228, y, on ? COL_BLACK : UI_RGB(2, 3, 3));
        snprintf(kb, sizeof kb, "%lld", (f->size + 1023) >> 10);
        draw_text(kb, SCREEN_W - 6 - text_width(kb), y, on ? COL_BLACK : UI_RGB(1, 2, 2));
    }
    /* the chosen one's details, above the bottom bar */
    int dy = BOT_Y - FONT_H - 1;
    draw_rect(0, dy, SCREEN_W, FONT_H + 1, UI_RGB(0, 0, 0), true);
    if (B.nfiles) {
        const File *f = &B.files[B.sel[V_FILES]];
        char day[16], buf[200];
        when(f->time, day, sizeof day);
        snprintf(buf, sizeof buf, "%s  up by %s %s  %ld download%s", f->name, f->uploader[0] ? f->uploader : "?", day,
                 f->downloads, f->downloads == 1 ? "" : "s");
        ui_bar_text(buf, 6, dy, SCREEN_W - 6, UI_RGB(1, 2, 2));
    }
    if (B.confirm_put) {
        draw_rect(0, BOT_Y, SCREEN_W, FONT_H, UI_RGB(0, 1, 2), true);
        char buf[200];
        snprintf(buf, sizeof buf, "upload %s (%s) for everyone here? Y/N", cart.name, cart.title);
        ui_bar_text(buf, 3, BOT_Y, BAR_END, COL_ORANGE);
    } else footer("Enter: get and load   D: just get   U: upload your cart   Esc: back");
}

void bbs_frame(void) {
    poll_line();
    if (ui_mode != MODE_BBS) return;
    /* F1 help and F10 settings, as everywhere; the call stays up while they're open */
    for (int i = 0; i < in.nevents; i++) {
        const KeyEvent *ev = &in.events[i];
        if (ev->type == EV_KEY && (ev->sc == SDL_SCANCODE_F1 || ev->sc == SDL_SCANCODE_F10) && ui_global_key(ev)) return;
    }
    draw_reset();
    switch (B.view) {
        case V_HANDLE: view_handle(); break;
        case V_CALLING: view_calling(); break;
        case V_HOME: view_home(); break;
        case V_POSTS: view_posts(); break;
        case V_READ: view_read(); break;
        case V_COMPOSE: view_compose(); break;
        case V_FILES: view_files(); break;
    }
}
#endif
