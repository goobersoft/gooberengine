/* The BBS server: gooberengine --bbs-server folder [port]. No window: it
 * answers callers (bbs.h has the protocol) until it is killed, and logs each
 * request on stdout.
 *
 * Everything it keeps is a plain file in its folder, so whoever runs it can
 * read, edit and delete things with a text editor, even while it runs:
 *
 *   bbs.txt                    name = ..., motd = ... (one line each; motd may repeat),
 *                              max_upload_kb = ... (read again on every HELLO)
 *   boards/NAME/about.txt      a board: what it's for (first line). A new folder is a new board
 *   boards/NAME/000001.txt     a post: author =, time =, subject = lines, a blank line, the text
 *   files/NAME.zip             an uploaded cart
 *   files/NAME.txt             who uploaded it and when, its title, author, version, downloads
 *   users/HANDLE.txt           a claimed handle: salt =, hash = (of its key), claimed = time.
 *                              Delete it to let someone who lost their password claim it again
 *
 * One thread, one select() loop: requests are small and the files are local,
 * so each is answered in full before the next is read. */
#include "engine.h"
#include "bbs.h"
#include "sha256.h"
#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

bool bbs_handle_ok(const char *h) {
    size_t n = strlen(h);
    if (n < 1 || n > BBS_HANDLE_MAX) return false;
    for (const char *p = h; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') return false;
    return true;
}

void bbs_clean_text(char *s, bool newlines) {
    char *o = s;
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '\r') continue;
        if (c == '\t') c = ' ';
        else if (c == '\n' && !newlines) c = ' ';
        else if ((c < 32 || c > 126) && c != '\n') c = '?';
        *o++ = (char)c;
    }
    *o = 0;
}

#ifdef BBS_NO_SOCKETS
int bbs_server_main(const char *dir, int port) {
    (void)dir; (void)port;
    fprintf(stderr, "the BBS server needs networking, which the browser doesn't have\n");
    return 1;
}
#else

#define MAX_CLIENTS 64
#define IDLE_SECS 600            /* a caller that says nothing for 10 minutes is hung up on */
#define MAX_LIST 500             /* posts LIST sends: the newest */
#define MAX_BOARDS 64
#define MAX_FILES 2000
#define SALT_LEN 16
#define MAX_TRIES 3              /* wrong passwords before a caller is hung up on */
#define MAX_FAILS 10             /* wrong passwords from one address before it waits... */
#define FAIL_SECS 600            /* ...this long since its first */

typedef struct { char *s; size_t n, cap; } Buf;

static void buf_put(Buf *b, const void *p, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->n + n + 1) cap *= 2;
        b->s = realloc(b->s, cap);
        b->cap = cap;
    }
    memcpy(b->s + b->n, p, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void buf_printf(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void buf_printf(Buf *b, const char *fmt, ...) {
    char tmp[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0) buf_put(b, tmp, (size_t)n < sizeof tmp ? (size_t)n : sizeof tmp - 1);
}

typedef struct {
    bool used;
    bbs_sock s;
    char addr[48];
    char handle[BBS_HANDLE_MAX + 1];      /* "" until HELLO */
    bool owner;                           /* HELLO gave the handle's key (or claimed it) */
    int tries;                            /* wrong passwords on this call */
    Buf in;                               /* received and not yet handled */
    size_t need;                          /* > 0: the request in `line` waits for this many body bytes */
    char line[BBS_LINE_MAX + 1];
    Buf out;
    size_t outpos;                        /* how much of out is sent */
    time_t last;
    bool closing;                         /* hang up once out is sent */
} Client;

static struct {
    char dir[PATH_MAX];
    char name[64];
    char motd[2048];
    size_t max_upload;
    Client c[MAX_CLIENTS];
    struct { char addr[48]; int n; time_t first; } fails[MAX_CLIENTS];   /* wrong passwords by address */
} S;

/* ---------------------------------------------------------------- files */

static char *slurp(const char *path, size_t *len, size_t max) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    Buf b = {0};
    char tmp[8192];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0 && b.n <= max) buf_put(&b, tmp, n);
    fclose(f);
    if (!b.s) buf_put(&b, "", 0);
    if (len) *len = b.n;
    return b.s;
}

/* write a file whole, or not at all */
static bool write_file(const char *path, const void *p, size_t n) {
    char tmp[PATH_MAX + 16];
    snprintf(tmp, sizeof tmp, "%s.saving", path);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(p, 1, n, f) == n;
    if (f) ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) remove(tmp);
    return ok;
}

/* "key = value" in a text: the value of the first such line (or every one, joined by \n, if all) */
static bool kv(const char *text, const char *key, char *out, size_t n, bool all) {
    size_t kl = strlen(key), o = 0;
    bool found = false;
    if (n) out[0] = 0;
    for (const char *p = text; p && *p;) {
        const char *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == 0 || (len == 1 && *p == '\r')) break;            /* a blank line ends the header */
        const char *q = p;
        while (q < p + len && (*q == ' ')) q++;
        if (*q != '#' && !strncasecmp(q, key, kl)) {
            const char *v = q + kl;
            while (v < p + len && *v == ' ') v++;
            if (v < p + len && *v == '=') {
                v++;
                while (v < p + len && *v == ' ') v++;
                size_t vl = (size_t)(p + len - v);
                while (vl && (v[vl - 1] == '\r' || v[vl - 1] == ' ')) vl--;
                if (found && o + 1 < n) out[o++] = '\n';
                if (o + vl >= n) vl = n - o - 1;
                memcpy(out + o, v, vl);
                o += vl;
                out[o] = 0;
                found = true;
                if (!all) return true;
            }
        }
        p = end ? end + 1 : NULL;
    }
    return found;
}

static void path_of(char *out, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void path_of(char *out, size_t n, const char *fmt, ...) {
    char rel[PATH_MAX];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(rel, sizeof rel, fmt, ap);
    va_end(ap);
    snprintf(out, n, "%s/%s", S.dir, rel);
}

static bool is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }

static void read_config(void) {
    char p[PATH_MAX + 32], v[64];
    path_of(p, sizeof p, "bbs.txt");
    char *t = slurp(p, NULL, 1 << 16);
    snprintf(S.name, sizeof S.name, "gooberengine bbs");
    snprintf(S.motd, sizeof S.motd, "welcome!");
    S.max_upload = BBS_UPLOAD_MAX;
    if (!t) return;
    if (kv(t, "name", v, sizeof v, false) && *v) snprintf(S.name, sizeof S.name, "%s", v);
    kv(t, "motd", S.motd, sizeof S.motd, true);
    if (kv(t, "max_upload_kb", v, sizeof v, false) && atoi(v) > 0) S.max_upload = (size_t)atoi(v) << 10;
    bbs_clean_text(S.name, false);
    bbs_clean_text(S.motd, true);
    free(t);
}

/* a new folder gets a bbs.txt and three boards to start from */
static bool setup_folder(void) {
    char p[PATH_MAX + 64];
    mkdir(S.dir, 0755);
    if (!is_dir(S.dir)) { fprintf(stderr, "cannot make the folder %s\n", S.dir); return false; }
    path_of(p, sizeof p, "bbs.txt");
    struct stat st;
    if (stat(p, &st) != 0) {
        const char *cfg =
            "# the BBS's settings: edit them while it runs (callers see them when they next call)\n"
            "name = gooberengine bbs\n"
            "motd = welcome! read the boards, grab a cart, share yours.\n"
            "motd = (each motd line is a line of the welcome)\n"
            "max_upload_kb = 4096\n";
        write_file(p, cfg, strlen(cfg));
    }
    path_of(p, sizeof p, "files");
    mkdir(p, 0755);
    path_of(p, sizeof p, "users");
    mkdir(p, 0755);
    path_of(p, sizeof p, "boards");
    if (!is_dir(p)) {
        mkdir(p, 0755);
        static const char *const boards[][2] = {
            {"general", "anything at all"},
            {"help", "questions about gooberengine and gooberbasic"},
            {"showcase", "show off what you made (upload it under files)"},
        };
        for (int i = 0; i < 3; i++) {
            path_of(p, sizeof p, "boards/%s", boards[i][0]);
            mkdir(p, 0755);
            path_of(p, sizeof p, "boards/%s/about.txt", boards[i][0]);
            write_file(p, boards[i][1], strlen(boards[i][1]));
        }
    }
    return true;
}

/* ---------------------------------------------------------------- replies */

static void reply_ok(Client *c, const void *body, size_t n) {
    char h[40];
    int hl = snprintf(h, sizeof h, "OK %zu\n", n);
    buf_put(&c->out, h, (size_t)hl);
    if (n) buf_put(&c->out, body, n);
}

static void reply_err(Client *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void reply_err(Client *c, const char *fmt, ...) {
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    bbs_clean_text(msg, false);
    buf_printf(&c->out, "ERR %s\n", msg);
}

static void logf_(Client *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void logf_(Client *c, const char *fmt, ...) {
    char when[32], msg[600];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", localtime(&now));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    printf("%s %s%s%s %s\n", when, c->addr, c->handle[0] ? " " : "", c->handle, msg);
    fflush(stdout);
}

/* ---------------------------------------------------------------- boards and posts */

typedef struct { int id; long long time; char author[BBS_HANDLE_MAX + 1], subject[BBS_SUBJECT_MAX + 1]; } PostHead;

static bool post_id(const char *fname, int *id) {
    size_t n = strlen(fname);
    if (n < 5 || strcmp(fname + n - 4, ".txt")) return false;
    for (size_t i = 0; i < n - 4; i++) if (!isdigit((unsigned char)fname[i])) return false;
    *id = atoi(fname);
    return *id > 0;
}

static bool read_post_head(const char *board, int id, PostHead *h, char **text) {
    char p[PATH_MAX + 128], v[128];
    path_of(p, sizeof p, "boards/%s/%06d.txt", board, id);
    char *t = slurp(p, NULL, BBS_POST_MAX + 1024);
    if (!t) return false;
    memset(h, 0, sizeof *h);
    h->id = id;
    if (kv(t, "author", v, sizeof v, false)) snprintf(h->author, sizeof h->author, "%s", v);
    if (kv(t, "time", v, sizeof v, false)) h->time = atoll(v);
    if (kv(t, "subject", v, sizeof v, false)) snprintf(h->subject, sizeof h->subject, "%s", v);
    bbs_clean_text(h->author, false);
    bbs_clean_text(h->subject, false);
    if (text) {
        char *body = strstr(t, "\n\n");
        if (!body) body = strstr(t, "\r\n\r\n");
        *text = strdup(body ? body + strspn(body, "\r\n") : "");
        bbs_clean_text(*text, true);
    }
    free(t);
    return true;
}

static int cmp_post_desc(const void *a, const void *b) { return ((const PostHead *)b)->id - ((const PostHead *)a)->id; }

/* a board's posts, newest first; *max_id: the highest id there (0: none) */
static int board_posts(const char *board, PostHead **out, int *max_id) {
    char p[PATH_MAX + 64];
    path_of(p, sizeof p, "boards/%s", board);
    DIR *d = opendir(p);
    int n = 0, cap = 0, top = 0;
    PostHead *list = NULL;
    struct dirent *e;
    while (d && (e = readdir(d))) {
        int id;
        if (!post_id(e->d_name, &id)) continue;
        if (id > top) top = id;
        if (!out) { n++; continue; }
        if (n == cap) list = realloc(list, sizeof *list * (size_t)(cap = cap ? cap * 2 : 64));
        if (read_post_head(board, id, &list[n], NULL)) n++;
    }
    if (d) closedir(d);
    if (out) {
        if (n) qsort(list, (size_t)n, sizeof *list, cmp_post_desc);
        *out = list;
    }
    if (max_id) *max_id = top;
    return n;
}

static bool board_ok(const char *b) {
    char p[PATH_MAX + 64];
    if (!cart_valid_name(b)) return false;
    path_of(p, sizeof p, "boards/%s", b);
    return is_dir(p);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void do_boards(Client *c) {
    char p[PATH_MAX + 64];
    path_of(p, sizeof p, "boards");
    DIR *d = opendir(p);
    char *names[MAX_BOARDS];
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d)) && n < MAX_BOARDS)
        if (e->d_name[0] != '.' && board_ok(e->d_name)) names[n++] = strdup(e->d_name);
    if (d) closedir(d);
    qsort(names, (size_t)n, sizeof *names, cmp_str);
    Buf b = {0};
    for (int i = 0; i < n; i++) {
        int top;
        int count = board_posts(names[i], NULL, &top);
        PostHead h = {0};
        if (top) read_post_head(names[i], top, &h, NULL);
        path_of(p, sizeof p, "boards/%s/about.txt", names[i]);
        char *about = slurp(p, NULL, 4096);
        char line[128] = "";
        if (about) { snprintf(line, sizeof line, "%.*s", (int)strcspn(about, "\r\n"), about); free(about); }
        bbs_clean_text(line, false);
        buf_printf(&b, "%s\t%d\t%lld\t%s\n", names[i], count, h.time, line);
        free(names[i]);
    }
    reply_ok(c, b.s, b.n);
    free(b.s);
}

static void do_list(Client *c, const char *board) {
    if (!board_ok(board)) { reply_err(c, "no board '%s'", board); return; }
    PostHead *list = NULL;
    int n = board_posts(board, &list, NULL);
    Buf b = {0};
    for (int i = 0; i < n && i < MAX_LIST; i++)
        buf_printf(&b, "%d\t%lld\t%s\t%s\n", list[i].id, list[i].time, list[i].author, list[i].subject);
    reply_ok(c, b.s, b.n);
    free(b.s);
    free(list);
}

static void do_read(Client *c, const char *board, int id) {
    PostHead h;
    char *text = NULL;
    if (!board_ok(board)) { reply_err(c, "no board '%s'", board); return; }
    if (id <= 0 || !read_post_head(board, id, &h, &text)) { reply_err(c, "no post %d on %s", id, board); return; }
    Buf b = {0};
    buf_printf(&b, "%s\t%lld\t%s\n", h.author, h.time, h.subject);
    buf_put(&b, text, strlen(text));
    reply_ok(c, b.s, b.n);
    free(b.s);
    free(text);
}

static void do_post(Client *c, const char *board, char *body) {
    if (!board_ok(board)) { reply_err(c, "no board '%s'", board); return; }
    char *nl = strchr(body, '\n');
    char *text = nl ? nl + 1 : (char *)"";
    if (nl) *nl = 0;
    char subject[BBS_SUBJECT_MAX + 1];
    snprintf(subject, sizeof subject, "%s", body);
    bbs_clean_text(subject, false);
    bbs_clean_text(text, true);
    while (*subject == ' ') memmove(subject, subject + 1, strlen(subject));
    if (!*subject) { reply_err(c, "a post needs a subject"); return; }
    size_t tl = strlen(text);
    while (tl && (text[tl - 1] == '\n' || text[tl - 1] == ' ')) text[--tl] = 0;
    if (!tl) { reply_err(c, "a post needs some text"); return; }
    int top;
    board_posts(board, NULL, &top);
    Buf f = {0};
    buf_printf(&f, "author = %s\ntime = %lld\nsubject = %s\n\n", c->handle, (long long)time(NULL), subject);
    buf_put(&f, text, tl);
    buf_put(&f, "\n", 1);
    char p[PATH_MAX + 128];
    path_of(p, sizeof p, "boards/%s/%06d.txt", board, top + 1);
    if (!write_file(p, f.s, f.n)) reply_err(c, "the server could not save it");
    else {
        char id[16];
        int n = snprintf(id, sizeof id, "%d", top + 1);
        reply_ok(c, id, (size_t)n);
        logf_(c, "posted %s/%d: %s", board, top + 1, subject);
    }
    free(f.s);
}

/* ---------------------------------------------------------------- files */

typedef struct { char uploader[BBS_HANDLE_MAX + 1], title[128], author[128], version[32]; long long time; long downloads; } Meta;

static bool read_meta(const char *name, Meta *m) {
    char p[PATH_MAX + 128], v[128];
    memset(m, 0, sizeof *m);
    path_of(p, sizeof p, "files/%s.txt", name);
    char *t = slurp(p, NULL, 1 << 16);
    if (!t) return false;
    kv(t, "uploader", m->uploader, sizeof m->uploader, false);
    kv(t, "title", m->title, sizeof m->title, false);
    kv(t, "author", m->author, sizeof m->author, false);
    kv(t, "version", m->version, sizeof m->version, false);
    if (kv(t, "time", v, sizeof v, false)) m->time = atoll(v);
    if (kv(t, "downloads", v, sizeof v, false)) m->downloads = atol(v);
    free(t);
    return true;
}

static void write_meta(const char *name, const Meta *m) {
    char p[PATH_MAX + 128];
    Buf b = {0};
    buf_printf(&b, "uploader = %s\ntime = %lld\ntitle = %s\nauthor = %s\nversion = %s\ndownloads = %ld\n",
               m->uploader, m->time, m->title, m->author, m->version, m->downloads);
    path_of(p, sizeof p, "files/%s.txt", name);
    write_file(p, b.s, b.n);
    free(b.s);
}

static bool file_name_ok(const char *n) { return strlen(n) <= BBS_NAME_MAX && cart_valid_name(n); }

static void do_files(Client *c) {
    char p[PATH_MAX + 64];
    path_of(p, sizeof p, "files");
    DIR *d = opendir(p);
    char *names[MAX_FILES];
    int n = 0;
    struct dirent *e;
    while (d && (e = readdir(d)) && n < MAX_FILES) {
        size_t l = strlen(e->d_name);
        if (l < 5 || e->d_name[0] == '.' || strcmp(e->d_name + l - 4, ".zip")) continue;
        names[n] = strdup(e->d_name);             /* (mingw has no strndup) */
        names[n][l - 4] = 0;
        if (file_name_ok(names[n])) n++;
        else free(names[n]);
    }
    if (d) closedir(d);
    qsort(names, (size_t)n, sizeof *names, cmp_str);
    Buf b = {0};
    for (int i = 0; i < n; i++) {
        Meta m;
        struct stat st;
        path_of(p, sizeof p, "files/%s.zip", names[i]);
        if (stat(p, &st) != 0) { free(names[i]); continue; }
        if (!read_meta(names[i], &m)) {               /* put there by hand: read what it is now */
            CartStub stub;
            archive_read_stub(p, &stub);
            snprintf(m.title, sizeof m.title, "%s", stub.title);
            snprintf(m.author, sizeof m.author, "%s", stub.author);
            snprintf(m.version, sizeof m.version, "%s", stub.version);
            m.time = (long long)st.st_mtime;
            write_meta(names[i], &m);
        }
        bbs_clean_text(m.title, false);
        bbs_clean_text(m.author, false);
        bbs_clean_text(m.version, false);
        buf_printf(&b, "%s\t%lld\t%lld\t%s\t%s\t%s\t%s\t%ld\n", names[i], (long long)st.st_size, m.time,
                   m.uploader, m.title[0] ? m.title : names[i], m.author, m.version, m.downloads);
        free(names[i]);
    }
    reply_ok(c, b.s, b.n);
    free(b.s);
}

static void do_get(Client *c, const char *name) {
    char p[PATH_MAX + 64];
    if (!file_name_ok(name)) { reply_err(c, "no cart '%s'", name); return; }
    path_of(p, sizeof p, "files/%s.zip", name);
    size_t len;
    char *zip = slurp(p, &len, 64u << 20);
    if (!zip) { reply_err(c, "no cart '%s'", name); return; }
    reply_ok(c, zip, len);
    free(zip);
    Meta m;
    read_meta(name, &m);
    m.downloads++;
    write_meta(name, &m);
    logf_(c, "downloaded %s", name);
}

static void do_put(Client *c, const char *name, const char *zip, size_t len) {
    Meta m;
    if (!file_name_ok(name)) { reply_err(c, "a cart's name is letters, digits, - and _ (at most %d)", BBS_NAME_MAX); return; }
    if (read_meta(name, &m) && m.uploader[0] && strcasecmp(m.uploader, c->handle)) {
        reply_err(c, "'%s' is %s's: rename your cart to upload it", name, m.uploader);
        return;
    }
    char tmp[PATH_MAX + 64], p[PATH_MAX + 64];
    path_of(tmp, sizeof tmp, "files/.%s.uploading.zip", name);
    if (!write_file(tmp, zip, len)) { reply_err(c, "the server could not save it"); return; }
    CartStub st;
    if (!archive_read_stub(tmp, &st)) { remove(tmp); reply_err(c, "that is not a cart (a .zip with main.gb)"); return; }
    path_of(p, sizeof p, "files/%s.zip", name);
    if (rename(tmp, p) != 0) { remove(tmp); reply_err(c, "the server could not save it"); return; }
    long downloads = m.downloads;
    memset(&m, 0, sizeof m);
    snprintf(m.uploader, sizeof m.uploader, "%s", c->handle);
    snprintf(m.title, sizeof m.title, "%s", st.title[0] ? st.title : name);
    snprintf(m.author, sizeof m.author, "%s", st.author);
    snprintf(m.version, sizeof m.version, "%s", st.version);
    bbs_clean_text(m.title, false);
    bbs_clean_text(m.author, false);
    bbs_clean_text(m.version, false);
    m.time = (long long)time(NULL);
    m.downloads = downloads;                    /* a new version keeps its count */
    write_meta(name, &m);
    reply_ok(c, NULL, 0);
    logf_(c, "uploaded %s (%lu bytes)", name, (unsigned long)len);
}

/* ---------------------------------------------------------------- handles and passwords */

static void key_hash(const uint8_t salt[SALT_LEN], const uint8_t key[SHA256_LEN], uint8_t out[SHA256_LEN]) {
    Sha256 h;
    sha256_init(&h);
    sha256_update(&h, salt, SALT_LEN);
    sha256_update(&h, key, SHA256_LEN);
    sha256_final(&h, out);
}

/* a claimed handle's salt and hash; false if nobody has claimed it */
static bool read_user(const char *handle, uint8_t salt[SALT_LEN], uint8_t hash[SHA256_LEN]) {
    char p[PATH_MAX + 64], v[2 * SHA256_LEN + 8];
    path_of(p, sizeof p, "users/%s.txt", handle);
    char *t = slurp(p, NULL, 1 << 12);
    if (!t) return false;
    bool ok = kv(t, "salt", v, sizeof v, false) && hex_to(v, salt, SALT_LEN) &&
              kv(t, "hash", v, sizeof v, false) && hex_to(v, hash, SHA256_LEN);
    if (!ok) memset(hash, 0xff, SHA256_LEN);    /* a damaged file still claims the handle: no key matches */
    free(t);
    return true;
}

static bool write_user(const char *handle, const uint8_t key[SHA256_LEN]) {
    uint8_t salt[SALT_LEN], hash[SHA256_LEN];
    char sh[2 * SALT_LEN + 1], hh[2 * SHA256_LEN + 1], p[PATH_MAX + 64];
    if (!random_bytes(salt, sizeof salt)) return false;
    key_hash(salt, key, hash);
    hex_of(salt, SALT_LEN, sh);
    hex_of(hash, SHA256_LEN, hh);
    Buf b = {0};
    buf_printf(&b, "salt = %s\nhash = %s\nclaimed = %lld\n", sh, hh, (long long)time(NULL));
    path_of(p, sizeof p, "users/%s.txt", handle);
    bool ok = write_file(p, b.s, b.n);
    free(b.s);
    return ok;
}

/* the address's slot in the wrong-password table (a stale or empty one if it has none) */
static int fail_slot(const char *addr, time_t now) {
    int free_i = -1;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (S.fails[i].n && now - S.fails[i].first > FAIL_SECS) S.fails[i].n = 0;
        if (S.fails[i].n && !strcmp(S.fails[i].addr, addr)) return i;
        if (!S.fails[i].n && free_i < 0) free_i = i;
    }
    if (free_i < 0) {                          /* full: forget the oldest */
        free_i = 0;
        for (int i = 1; i < MAX_CLIENTS; i++) if (S.fails[i].first < S.fails[free_i].first) free_i = i;
    }
    snprintf(S.fails[free_i].addr, sizeof S.fails[free_i].addr, "%s", addr);
    S.fails[free_i].n = 0;
    S.fails[free_i].first = now;
    return free_i;
}

static void do_hello(Client *c, char *line) {
    char cmd[16] = "", ver[16] = "", h[BBS_LINE_MAX] = "", k[BBS_LINE_MAX] = "";
    sscanf(line, "%15s %15s %511s %511s", cmd, ver, h, k);
    int proto = atoi(ver);
    if (proto != 1 && proto != BBS_PROTO) { reply_err(c, "this BBS speaks protocol %d: update gooberengine", BBS_PROTO); c->closing = true; return; }
    for (char *p = h; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (!bbs_handle_ok(h)) { reply_err(c, "a handle is 1-%d letters, digits, - and _", BBS_HANDLE_MAX); return; }
    uint8_t key[SHA256_LEN], salt[SALT_LEN], hash[SHA256_LEN], try_hash[SHA256_LEN];
    bool has_key = proto >= 2 && k[0];
    if (has_key && !hex_to(k, key, sizeof key)) { reply_err(c, "a key is %d hex digits", BBS_KEY_HEX); return; }
    const char *state = "open";
    if (read_user(h, salt, hash)) {
        if (!has_key) { reply_err(c, "%s is claimed: it needs its password%s", h, proto < 2 ? " (update gooberengine)" : ""); return; }
        time_t now = time(NULL);
        int f = fail_slot(c->addr, now);
        if (S.fails[f].n >= MAX_FAILS) { reply_err(c, "too many wrong passwords from here: call again later"); c->closing = true; return; }
        key_hash(salt, key, try_hash);
        if (!same_bytes(try_hash, hash, SHA256_LEN)) {
            S.fails[f].n++;
            logf_(c, "gave the wrong password for %s", h);
            reply_err(c, "wrong password for %s", h);
            if (++c->tries >= MAX_TRIES) c->closing = true;
            return;
        }
        state = "owner";
    } else if (has_key) {
        if (!write_user(h, key)) { reply_err(c, "the server could not save it"); return; }
        state = "claimed";
    }
    bool first = !c->handle[0], same = !strcmp(c->handle, h);
    snprintf(c->handle, sizeof c->handle, "%s", h);
    c->owner = has_key;
    read_config();
    Buf w = {0};
    if (proto >= 2) buf_printf(&w, "%s\n%s\n%s", S.name, state, S.motd);
    else buf_printf(&w, "%s\n%s", S.name, S.motd);
    reply_ok(c, w.s, w.n);
    free(w.s);
    bool claimed = !strcmp(state, "claimed");
    if (first) logf_(c, claimed ? "called, claiming the handle" : "called");
    else if (!same) logf_(c, claimed ? "changed handle, claiming it" : "changed handle");
    else if (claimed) logf_(c, "claimed the handle");
}

static void do_passwd(Client *c, const char *k) {
    uint8_t key[SHA256_LEN];
    if (!c->owner) { reply_err(c, "only %s's password can change it: HELLO with it first", c->handle); return; }
    if (!hex_to(k, key, sizeof key)) { reply_err(c, "a key is %d hex digits", BBS_KEY_HEX); return; }
    if (!write_user(c->handle, key)) { reply_err(c, "the server could not save it"); return; }
    reply_ok(c, NULL, 0);
    logf_(c, "changed the password");
}

/* ---------------------------------------------------------------- requests */

static void hang_up(Client *c) {
    if (c->handle[0] || c->addr[0]) logf_(c, "hung up");
    bbs_sock_close(c->s);
    free(c->in.s);
    free(c->out.s);
    memset(c, 0, sizeof *c);
}

/* a request whose body has all come */
static void handle_body(Client *c, char *body, size_t len) {
    char cmd[16] = "", a[BBS_LINE_MAX] = "";
    sscanf(c->line, "%15s %511s", cmd, a);
    if (!strcasecmp(cmd, "POST")) do_post(c, a, body);
    else do_put(c, a, body, len);
}

static void handle_line(Client *c, char *line) {
    char cmd[16] = "", a[BBS_LINE_MAX] = "", b[BBS_LINE_MAX] = "";
    int n = sscanf(line, "%15s %511s %511s", cmd, a, b);
    if (n < 1) return;
    c->last = time(NULL);
    if (!strcasecmp(cmd, "HELLO")) { do_hello(c, line); return; }
    if (!strcasecmp(cmd, "BYE")) { reply_ok(c, NULL, 0); c->closing = true; return; }
    if (!c->handle[0]) { reply_err(c, "say HELLO first"); return; }
    if (!strcasecmp(cmd, "POST") || !strcasecmp(cmd, "PUT")) {
        long long len = n >= 3 ? atoll(b) : -1;
        bool post = !strcasecmp(cmd, "POST");
        long long max = post ? BBS_SUBJECT_MAX + BBS_POST_MAX + 256 : (long long)S.max_upload;
        if (len < 0) { reply_err(c, "usage: %s name length", cmd); return; }
        if (len > max) {   /* the body would follow: hang up rather than read it */
            if (post) reply_err(c, "a post is at most %d characters", BBS_POST_MAX);
            else reply_err(c, "this BBS takes carts up to %lu KB zipped", (unsigned long)(S.max_upload >> 10));
            c->closing = true;
            return;
        }
        snprintf(c->line, sizeof c->line, "%s", line);
        c->need = (size_t)len;
        if (!len) { char empty[1] = ""; handle_body(c, empty, 0); }
        return;
    }
    if (!strcasecmp(cmd, "BOARDS")) do_boards(c);
    else if (!strcasecmp(cmd, "LIST")) do_list(c, a);
    else if (!strcasecmp(cmd, "READ")) do_read(c, a, atoi(b));
    else if (!strcasecmp(cmd, "FILES")) do_files(c);
    else if (!strcasecmp(cmd, "GET")) do_get(c, a);
    else if (!strcasecmp(cmd, "PASSWD")) do_passwd(c, a);
    else reply_err(c, "unknown request '%s'", cmd);
}

/* handle every whole request that has come in */
static void handle_input(Client *c) {
    size_t pos = 0;
    while (!c->closing) {
        char *s = c->in.s + pos;
        size_t have = c->in.n - pos;
        if (c->need) {
            if (have < c->need) break;
            size_t len = c->need;
            char save = s[len];
            s[len] = 0;                       /* a post's body is text: give it an end */
            c->need = 0;
            handle_body(c, s, len);
            s[len] = save;
            pos += len;
            continue;
        }
        char *nl = memchr(s, '\n', have);
        if (!nl) {
            if (have > BBS_LINE_MAX) { reply_err(c, "line too long"); c->closing = true; }
            break;
        }
        *nl = 0;
        if (nl > s && nl[-1] == '\r') nl[-1] = 0;
        pos += (size_t)(nl - s) + 1;
        if (strlen(s) > BBS_LINE_MAX) { reply_err(c, "line too long"); c->closing = true; break; }
        handle_line(c, s);
    }
    memmove(c->in.s, c->in.s + pos, c->in.n - pos);
    c->in.n -= pos;
}

int bbs_server_main(const char *dir, int port) {
    bbs_sock_init();
    snprintf(S.dir, sizeof S.dir, "%s", dir);
    size_t dl = strlen(S.dir);
    while (dl > 1 && S.dir[dl - 1] == '/') S.dir[--dl] = 0;
    if (!setup_folder()) return 1;
    read_config();
    bbs_sock ls = socket(AF_INET, SOCK_STREAM, 0);
    int on = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof on);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)port);
    if (ls == BBS_BAD_SOCK || bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 16) != 0) {
        fprintf(stderr, "cannot listen on port %d (is it in use?)\n", port);
        return 1;
    }
    bbs_nonblock(ls);
    printf("%s: answering on port %d, keeping its files in %s\n", S.name, port, S.dir);
    printf("callers type: BBS <this machine's address>%s (Ctrl+C stops it)\n", port == BBS_PORT ? "" : ":port");
    fflush(stdout);

    for (;;) {
        fd_set rd, wr;
        FD_ZERO(&rd);
        FD_ZERO(&wr);
        FD_SET(ls, &rd);
        bbs_sock top = ls;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            Client *c = &S.c[i];
            if (!c->used) continue;
            if (!c->closing) FD_SET(c->s, &rd);
            if (c->outpos < c->out.n) FD_SET(c->s, &wr);
            if (c->s > top) top = c->s;
        }
        struct timeval tv = {1, 0};
        if (select((int)top + 1, &rd, &wr, NULL, &tv) < 0 && !BBS_E_AGAIN(bbs_sock_err())) { perror("select"); return 1; }
        time_t now = time(NULL);

        if (FD_ISSET(ls, &rd)) {
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            bbs_sock s = accept(ls, (struct sockaddr *)&from, &fl);
            if (s != BBS_BAD_SOCK) {
                Client *c = NULL;
                for (int i = 0; i < MAX_CLIENTS && !c; i++) if (!S.c[i].used) c = &S.c[i];
                if (!c) {
                    const char *busy = "ERR the BBS is full: call again later\n";
                    send(s, busy, strlen(busy), MSG_NOSIGNAL);
                    bbs_sock_close(s);
                } else {
                    memset(c, 0, sizeof *c);
                    c->used = true;
                    c->s = s;
                    c->last = now;
                    bbs_nonblock(s);
                    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof on);
                    inet_ntop(AF_INET, &from.sin_addr, c->addr, sizeof c->addr);
                }
            }
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            Client *c = &S.c[i];
            if (!c->used) continue;
            if (FD_ISSET(c->s, &rd)) {
                char tmp[65536];
                long r = (long)recv(c->s, tmp, sizeof tmp, 0);
                if (r == 0 || (r < 0 && !BBS_E_AGAIN(bbs_sock_err()))) { hang_up(c); continue; }
                if (r > 0) {
                    c->last = now;
                    buf_put(&c->in, tmp, (size_t)r);
                    handle_input(c);
                }
            }
            if (c->outpos < c->out.n) {
                long w = (long)send(c->s, c->out.s + c->outpos, c->out.n - c->outpos, MSG_NOSIGNAL);
                if (w < 0 && !BBS_E_AGAIN(bbs_sock_err())) { hang_up(c); continue; }
                if (w > 0) { c->outpos += (size_t)w; c->last = now; }
                if (c->outpos == c->out.n) c->outpos = c->out.n = 0;
            }
            if ((c->closing && c->outpos == c->out.n) || now - c->last > IDLE_SECS) hang_up(c);
        }
    }
}
#endif
