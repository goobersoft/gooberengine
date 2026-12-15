/* The console shell: what GooberEngine boots into. A command line for
 * loading and running carts; the built-in editors will hang off it too. */
#include "engine.h"
#include <SDL2/SDL.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define VIEW_ROWS (SCREEN_H / FONT_H)
#define MAX_LINES 1024            /* the console's output kept for scrolling back (HISTORY is the commands) */
#define HISTORY 256             /* commands kept, in history.txt beside settings.txt */

bool shell_quit;

/* the console's output, a ring: line i (0 the oldest) is LINE(i); once full, a new line takes the oldest's place */
static struct { char text[TEXT_COLS + 1]; uint8_t color; } lines[MAX_LINES];
static int nlines, oldest;
#define LINE(i) lines[(oldest + (i)) % MAX_LINES]
static char input[TEXT_COLS - 1];
static int inlen;
static int cur;                 /* the cursor: 0..inlen, where typing goes in */
static long blink_from;         /* the cursor's blink starts again (shown) at a key, as in the code editor */
static char history[HISTORY][sizeof input];
static int nhistory, hpos;
static int scroll;              /* output rows scrolled back from the bottom (0: following it) */

static void push_line(const char *s, int len, int color) {
    if (nlines == MAX_LINES) {          /* full: the oldest goes, and its slot is the new line's */
        oldest = (oldest + 1) % MAX_LINES;
        nlines--;
    }
    if (len > TEXT_COLS) len = TEXT_COLS;
    memcpy(LINE(nlines).text, s, (size_t)len);
    LINE(nlines).text[len] = 0;
    LINE(nlines).color = (uint8_t)color;
    nlines++;
    if (scroll) scroll++;       /* scrolled back: what's on screen stays put */
}

/* prints text, wrapping long lines and splitting on \n */
char player_errors[2048];

void shell_print(const char *s, int color) {
    if (opt.headless) printf("%s\n", s);    /* lets tests see the shell */
    if (opt.player) {                       /* an exported game has no shell: keep errors for its error screen */
        size_t n = strlen(player_errors);
        snprintf(player_errors + n, sizeof player_errors - n, "%s\n", s);
    }
    shell_log(s, color);
}

/* just the console's lines: the cart's print() (which writes stdout itself) */
void shell_log(const char *s, int color) {
    do {
        const char *nl = strchr(s, '\n');
        int len = nl ? (int)(nl - s) : (int)strlen(s);
        int done = 0;
        do {
            int chunk = len - done > TEXT_COLS ? TEXT_COLS : len - done;
            push_line(s + done, chunk, color);
            done += chunk;
        } while (done < len);
        s = nl ? nl + 1 : NULL;
    } while (s && *s);
}

static void printf_line(int color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void printf_line(int color, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    shell_print(buf, color);
}

/* the command history lives in history.txt, one command a line, oldest first, so it's there next time */
static void history_path(char *out, size_t n) {
    char dir[PATH_MAX];
    settings_folder(dir, sizeof dir);
    snprintf(out, n, "%s/history.txt", dir);
}

static void history_load(void) {
    char path[PATH_MAX + 16], line[sizeof history[0] + 2];
    history_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        if (n && line[n - 1] != '\n' && !feof(f)) {     /* longer than a command can be: skip the rest */
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!n) continue;
        if (nhistory == HISTORY) { memmove(history, history + 1, sizeof history[0] * (HISTORY - 1)); nhistory--; }
        snprintf(history[nhistory++], sizeof history[0], "%s", line);
    }
    fclose(f);
    hpos = nhistory;
}

static void history_save(void) {     /* the whole file each time: it's small, and a crash can't leave half of it */
    if (opt.player) return;
    char dir[PATH_MAX], path[PATH_MAX + 16], tmp[PATH_MAX + 32];
    settings_folder(dir, sizeof dir);
    for (char *p = dir + 1; *p; p++)                 /* the folders on the way, as settings_save makes them */
        if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
    mkdir(dir, 0755);
    history_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.saving", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;                                  /* not kept: the history still works this session */
    for (int i = 0; i < nhistory; i++) fprintf(f, "%s\n", history[i]);
    if (fclose(f) != 0 || rename(tmp, path) != 0) remove(tmp);
}

void shell_init(void) {
    if (!opt.player) history_load();
    printf_line(COL_YELLOW, "GOOBERENGINE - VER: %s", ge_version());
    shell_print("HELP = COMMANDS, LS = CART LIST", COL_GREY);
    shell_print("", COL_WHITE);
}

static void cmd_help(void) {
    static const char *rows[][2] = {
        {"DIR", "list the carts (and folders) here"},
        {"CD folder", "go into a folder of carts (CD .. goes back)"},
        {"RM folder", "delete a folder (or zipped cart) here"},
        {"LOAD name", "load a cart (a folder with main.gb)"},
        {"RUN [name]", "save, then run the loaded cart (or load one)"},
        {"EDIT", "edit the cart's code (or Esc on an empty line)"},
        {"NEW [name]", "make a new cart (untitled without a name)"},
        {"TILES", "edit the cart's tiles"},
        {"MAP", "edit the cart's map"},
        {"SOUND", "edit the cart's sound effects"},
        {"MUSIC", "edit the cart's music"},
        {"FONT", "edit the cart's font"},
        {"F8", "in an editor: show or hide the cart's files"},
        {"SAVE [name]", "save everything; with a name, save as a new cart"},
        {"RENAME name", "rename the loaded cart (asks to save first)"},
        {"BROWSE", "pick a cart from a list"},
#ifndef __EMSCRIPTEN__
        {"BBS [address]", "call a BBS: boards, and carts to get and share"},
#endif
        {"EXPORT [file]", "zip the cart: carts/<name>.zip, or file"},
        {"EXPORT target", "make a standalone game: LINUX PI WINDOWS WEB ALL"},
        {"EXPORT FONT [file]", "the cart's font as a picture: carts/<name>-<font>.png"},
        {"IMPORT file", "unpack a .zip (or .tar.gz) into the carts folder"},
        {"IMPORT file.png", "turn a picture into a tileset (or drop one)"},
#ifdef __EMSCRIPTEN__
        {"UPLOAD", "open a .zip cart from your computer (or drop one)"},
        {"DOWNLOAD", "save the cart to your computer as a .zip"},
#endif
        {"INFO", "show the loaded cart's details"},
        {"TITLE [text]", "show or set the title (AUTHOR, VERSION too)"},
        {"HEADER", "edit the title, author and version on a screen"},
        {"THEME [name]", "editor colors: blue green orange grey"},
        {"SETTINGS", "theme, volume, fullscreen, window size (F10)"},
        {"FOLDER", "show where carts are read from"},
        {"CLS", "clear the screen"},
        {"Tab", "complete a command, cart or folder name"},
        {"QUIT", "leave GooberEngine"},
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++)
        printf_line(COL_WHITE, "  %-13s %s", rows[i][0], rows[i][1]);
    shell_print("in a cart: Esc returns, F9 GIF, F11 fullscreen, F12 shot", COL_GREY);
    shell_print("F1 or DOCS: the manual. HELP word: look a word up", COL_GREY);
}

int ui_mode = MODE_SHELL;

/* Commands that would throw away unsaved work ask "discard them? (Y/N)".
 * The command waits in `pending`: Y runs it with `discarding` set, N (or
 * Esc, or any other command) drops it.
 * QUIT asks "save changes? (Y/N)" instead (`pending_save`): Y saves and then
 * quits, N quits without saving, Esc (or any other command) stays. */
static char pending[1024];
static const char *pending_no = "kept your changes";   /* what N says */
static bool pending_save;
static bool discarding;
/* a restored untitled cart counts too: LOAD or NEW would throw it away (QUIT keeps it) */
bool ui_unsaved(void) { return editor_modified() || (cart.loaded && docs_dirty(-1)) || cart_untitled_restored(); }

/* a message in the editors' top bar, after the icons, for 4 seconds (the
 * editors each have their own status line, but save all is everyone's) */
static char note[128];
static int note_color, note_until;
static void top_note(int color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void top_note(int color, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(note, sizeof note, fmt, ap);
    va_end(ap);
    note_color = color;
    note_until = frame_count + 4 * FPS;
    if (opt.headless) printf("[top] %s\n", note);
}

/* save all from an editor: the code and every resource, said in the top bar */
void ui_save_all_note(void) {
    if (cart.untitled) { top_note(COL_ORANGE, "untitled: SAVE name in the shell"); return; }
    if (!ui_unsaved()) { top_note(UI_RGB(2, 3, 3), "nothing to save"); return; }
    bool code = editor_modified(), ok = !code || editor_save();
    char msg[1024] = "";
    if (ok && cart.loaded && docs_dirty(-1) && !docs_save_all(-1, msg, sizeof msg)) ok = false;
    if (ok) top_note(COL_GREEN, "saved all");
    else top_note(COL_RED, "%s", msg[0] ? msg : "couldn't save the code");
}

bool ui_save_all(void) {
    if (cart.untitled) { shell_print("untitled cart: SAVE name to keep it", COL_ORANGE); return false; }
    bool ok = true;
    if (editor_modified()) ok = editor_save() && ok;
    if (cart.loaded && docs_dirty(-1)) {
        char msg[1024];
        if (docs_save_all(-1, msg, sizeof msg)) shell_print(msg, COL_GREEN);
        else { shell_print(msg, COL_RED); ok = false; }
    }
    return ok;
}

static bool confirm_unsaved(const char *cmd, bool save) {
    if (!ui_unsaved() || discarding) { pending[0] = 0; pending_save = false; return true; }
    snprintf(pending, sizeof pending, "%s", cmd);
    pending_no = "kept your changes";
    pending_save = save;
    const char *parts[7];
    int n = 0;
    if (editor_modified()) parts[n++] = "code";
    if (docs_dirty(RES_TILES)) parts[n++] = "tiles";
    if (docs_dirty(RES_MAP)) parts[n++] = "map";
    if (docs_dirty(RES_SFX)) parts[n++] = "sound";
    if (docs_dirty(RES_MUSIC)) parts[n++] = "music";
    if (docs_dirty(RES_FONT)) parts[n++] = "font";
    if (docs_dirty(RES_PAL)) parts[n++] = "palettes";
    if (!n) parts[n++] = "untitled cart";             /* restored from the last launch, not changed since */
    char list[64] = "";
    for (int i = 0; i < n; i++) {     /* "code", "code and map", "code, tiles and map" */
        if (i) strcat(list, i == n - 1 ? " and " : ", ");
        strcat(list, parts[i]);
    }
    printf_line(COL_ORANGE, "unsaved changes in the %s:", list);
    shell_print(save ? "save changes? (Y/N)" : "discard them? (Y/N)", COL_ORANGE);
    return false;
}
static bool confirm_discard(const char *cmd) { return confirm_unsaved(cmd, false); }

/* runs a command as if Y had already been answered (the cart browser asks on its own screen) */
void shell_exec_discarding(const char *line) {
    discarding = true;
    shell_exec(line);
    discarding = false;
}

/* "carts/name": the cart's folder as the carts folder's own name plus the cart's,
 * short enough to read on one line (FOLDER and INFO still give the full path) */
static const char *short_dir(void) {
    static char out[512];
    const char *root = carts_root(), *base = strrchr(root, '/');
    snprintf(out, sizeof out, "%s/%s", base && base[1] ? base + 1 : root, cart.name);
    return out;
}

static void export_log(const char *line, bool error) { shell_print(line, error ? COL_RED : COL_GREEN); }

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void cmd_dir(void) {
    const char *root = carts_root();
    DIR *d = opendir(root);
    if (!d) { printf_line(COL_RED, "cannot read %s", root); return; }
    char *names[256], *folders[256], *archives[256];
    int n = 0, nf = 0, na = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 256) {
        if (e->d_name[0] == '.') continue;
        char p[4096];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s/main.gb", root, e->d_name);
        if (stat(p, &st) == 0) { names[n++] = strdup(e->d_name); continue; }
        if (na < 256 && archive_name(e->d_name)) {              /* a zipped cart, unless it's unpacked */
            char cname[128];
            archive_cart_name(e->d_name, cname, sizeof cname);
            snprintf(p, sizeof p, "%s/%s/main.gb", root, cname);
            if (stat(p, &st) != 0) archives[na++] = strdup(e->d_name);
            continue;
        }
        snprintf(p, sizeof p, "%s/%s", root, e->d_name);       /* a folder of carts: CD into it */
        if (nf < 256 && stat(p, &st) == 0 && S_ISDIR(st.st_mode)) folders[nf++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof names[0], cmp_str);
    qsort(folders, (size_t)nf, sizeof folders[0], cmp_str);
    if (carts_subdir()[0]) shell_print("  ../", ui_col(COL_GREY));
    for (int i = 0; i < nf; i++) {
        printf_line(COL_YELLOW, "  %s/", folders[i]);
        free(folders[i]);
    }
    if (!n && !nf && !na) shell_print("no carts here (try FOLDER)", COL_GREY);
    for (int i = 0; i < n; i++) {
        printf_line(ui_col(COL_SKY), "  %s", names[i]);
        free(names[i]);
    }
    qsort(archives, (size_t)na, sizeof archives[0], cmp_str);
    for (int i = 0; i < na; i++) {          /* LOAD unpacks them: title, version and author from the cache */
        char p[4096], about[400] = "";
        CartStub st;
        snprintf(p, sizeof p, "%s/%s", root, archives[i]);
        if (!archive_stub(p, &st)) snprintf(about, sizeof about, "(not a cart)");
        else {
            char cname[128];
            archive_cart_name(archives[i], cname, sizeof cname);
            int k = snprintf(about, sizeof about, "%s", st.title[0] ? st.title : cname);
            if (st.version[0]) k += snprintf(about + k, sizeof about - (size_t)k, " %s", st.version);
            if (st.author[0]) snprintf(about + k, sizeof about - (size_t)k, " by %s", st.author);
        }
        printf_line(st.ok ? COL_GREEN : COL_GREY, "  %s  %.40s", archives[i], about);
        free(archives[i]);
    }
}

/* ends in .png */
static bool png_name(const char *f) { size_t n = strlen(f); return n > 4 && !strcasecmp(f + n - 4, ".png"); }

/* ---- Tab: complete the word before the cursor ----
 * The first word against the commands; after it, against what that command
 * takes: carts, folders of carts (with a / to go on into them), zipped carts,
 * pictures, themes, export targets. One match is filled in whole; several go
 * as far as they agree, and a Tab that can't add anything lists them. */
static const char *const commands[] = {
    "author", "bbs", "browse", "carts", "cd", "clear", "cls", "dir", "docs", "download", "edit", "exit",
    "export", "folder", "font", "header", "help", "import", "info", "load", "ls", "manual", "map", "music",
    "new", "pal", "palette", "quit", "ren", "rename", "rm", "run", "save", "settings", "sfx", "shutdown",
    "sound", "theme", "tiles", "title", "upload", "version",
};
enum { C_CARTS = 1, C_FOLDERS = 2, C_ZIPS = 4, C_PNGS = 8 };     /* what an argument can be, in the carts folder */

typedef struct { char *name[256]; int n; } Matches;
static void match_add(Matches *m, const char *s) { if (m->n < 256) m->name[m->n++] = strdup(s); }

/* the entries of carts/<sub> that start with `pre` (case ignored), of the kinds in `kinds` */
static void match_files(Matches *m, const char *sub, const char *pre, int kinds) {
    char dir[PATH_MAX + 260];
    snprintf(dir, sizeof dir, "%s%s%s", carts_root(), *sub ? "/" : "", sub);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    size_t pl = strlen(pre);
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strncasecmp(e->d_name, pre, pl)) continue;
        char p[PATH_MAX + 600], show[300];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &st) != 0) continue;
        bool folder = S_ISDIR(st.st_mode);
        snprintf(p, sizeof p, "%s/%s/main.gb", dir, e->d_name);
        bool is_cart = folder && stat(p, &st) == 0;
        if (is_cart ? !(kinds & C_CARTS)
            : folder ? !(kinds & (C_FOLDERS | C_CARTS))     /* LOAD examples/cube: a folder leads to carts */
            : archive_name(e->d_name) ? !(kinds & C_ZIPS)
            : png_name(e->d_name) ? !(kinds & C_PNGS) : true) continue;
        snprintf(show, sizeof show, "%s%s", e->d_name, folder && !is_cart ? "/" : "");
        match_add(m, show);
    }
    closedir(d);
}

static void shell_complete(void) {
    int start = cur;
    while (start > 0 && input[start - 1] != ' ') start--;
    char word[sizeof input];
    snprintf(word, sizeof word, "%.*s", cur - start, input + start);
    int first = 0;
    while (first < start && input[first] == ' ') first++;
    Matches m = {{0}, 0};
    const char *base = word;                    /* the part of the word being matched (after the last /) */
    if (first == start) {                       /* the command itself */
        for (size_t i = 0; i < sizeof commands / sizeof commands[0]; i++)
            if (!strncasecmp(commands[i], word, strlen(word))) match_add(&m, commands[i]);
    } else {
        char cmd[16] = "";
        sscanf(input + first, "%15s", cmd);
        int kinds = 0;
        const char *const *words = NULL;
        int nwords = 0;
        static const char *const targets[] = {"all", "font", "linux", "pi", "web", "windows"};
        if (!strcasecmp(cmd, "cd")) kinds = C_FOLDERS;
        else if (!strcasecmp(cmd, "load") || !strcasecmp(cmd, "run")) kinds = C_CARTS | C_FOLDERS | C_ZIPS;
        else if (!strcasecmp(cmd, "rm")) kinds = C_CARTS | C_FOLDERS | C_ZIPS;
        else if (!strcasecmp(cmd, "save") || !strcasecmp(cmd, "rename") || !strcasecmp(cmd, "ren") || !strcasecmp(cmd, "new")) kinds = C_CARTS;
        else if (!strcasecmp(cmd, "import")) kinds = C_ZIPS | C_PNGS;
        else if (!strcasecmp(cmd, "theme")) words = theme_names, nwords = NTHEMES;
        else if (!strcasecmp(cmd, "export")) words = targets, nwords = (int)(sizeof targets / sizeof targets[0]);
        else if (!strcasecmp(cmd, "help") || !strcmp(cmd, "?") || !strcasecmp(cmd, "docs") || !strcasecmp(cmd, "manual"))
            words = commands, nwords = (int)(sizeof commands / sizeof commands[0]);
        for (int i = 0; i < nwords; i++) if (!strncasecmp(words[i], word, strlen(word))) match_add(&m, words[i]);
        if (kinds) {
            char sub[sizeof input] = "";
            const char *slash = strrchr(word, '/');
            if (slash) {                        /* examples/cu: inside carts/examples */
                snprintf(sub, sizeof sub, "%.*s", (int)(slash - word), word);
                base = slash + 1;
            }
            if (strstr(word, "..") || word[0] == '/') return;   /* only below the folder you're in */
            match_files(&m, sub, base, kinds);
        }
    }
    if (!m.n) return;
    qsort(m.name, (size_t)m.n, sizeof m.name[0], cmp_str);
    size_t common = strlen(m.name[0]);          /* how far they all agree */
    for (int i = 1; i < m.n; i++) {
        size_t k = 0;
        while (k < common && tolower((unsigned char)m.name[i][k]) == tolower((unsigned char)m.name[0][k])) k++;
        common = k;
    }
    size_t have = strlen(base);
    if (m.n == 1 || common > have) {            /* fill in what's agreed, and a space after a whole name */
        char add[300];
        snprintf(add, sizeof add, "%.*s", (int)common, m.name[0]);
        if (m.n == 1 && add[common ? common - 1 : 0] != '/') strcat(add, " ");
        int from = cur - (int)have, len = (int)strlen(add);
        if (m.n == 1 && cur < inlen && input[cur] == ' ' && add[len - 1] == ' ') add[--len] = 0;   /* a space is there already */
        if (inlen - (int)have + len < (int)sizeof input) {
            memmove(input + from + len, input + cur, (size_t)(inlen - cur + 1));
            memcpy(input + from, add, (size_t)len);
            inlen += len - (int)have;
            cur = from + len;
        }
    } else {                                    /* nothing to add: show what it could be */
        char line[TEXT_COLS * 8] = "";
        for (int i = 0; i < m.n; i++) {
            size_t l = strlen(line);
            snprintf(line + l, sizeof line - l, "%s%s", i ? "  " : "", m.name[i]);
        }
        char echo[sizeof input + 2];
        snprintf(echo, sizeof echo, "> %s", input);
        push_line(echo, (int)strlen(echo), COL_WHITE);
        shell_print(line, ui_col(COL_SKY));
    }
    for (int i = 0; i < m.n; i++) free(m.name[i]);
}

/* a cart folder: a path to one, or a name in the carts folder */
static bool is_cart_folder(const char *name) {
    char p[4096 + 160];
    struct stat st;
    snprintf(p, sizeof p, "%s/main.gb", name);
    if (stat(p, &st) == 0) return true;
    snprintf(p, sizeof p, "%s/%s/main.gb", carts_root(), name);
    return stat(p, &st) == 0;
}

static bool do_load(const char *name) {
    char err[512], dir[4096];
    char arc[4096];
    bool archive = archive_name(name);
    if ((archive || !is_cart_folder(name)) && archive_find(name, arc, sizeof arc)) {
        /* a zipped cart: unpack it into a folder beside it, once; then the folder is the cart */
        char cname[128];
        archive_cart_name(arc, cname, sizeof cname);
        snprintf(dir, sizeof dir, "%s/%s", carts_root(), cname);
        const char *base = strrchr(arc, '/');
        if (is_cart_folder(dir)) printf_line(COL_GREY, "%s is unpacked already: loading %s/", base ? base + 1 : arc, cname);
        else if (!archive_unpack(arc, cname, dir, sizeof dir, err, sizeof err)) { shell_print(err, COL_RED); return false; }
        else printf_line(COL_GREEN, "unpacked %s", dir);
        name = dir;
    } else if (archive) { printf_line(COL_RED, "no file '%s'", name); return false; }
    if (!cart_load(name, err, sizeof err)) { shell_print(err, COL_RED); return false; }
    editor_forget();
    cart_discard_scratch();                  /* the untitled cart was given up (confirmed if it had edits) */
    printf_line(COL_GREEN, "loaded %s", cart.title);
    return true;
}

/* running always saves the code being edited first, so what runs is what you see */
static int do_run(void) {
    if (editor_modified() && !(cart.untitled ? editor_flush() : editor_save())) return 1;
    int r;
    do {
        r = cart_run();       /* 3: Ctrl+R, so run it again from the top */
        input_consume();      /* the Esc that stopped the cart must not leak into the shell */
    } while (r == 3);
    draw_reset();
    if (r == 0) printf_line(COL_GREY, "%s ended", cart.title);
    return r;
}

/* run, then land where the STOP TO CONSOLE setting says. On: in the console,
 * which has printed the error, if any; an error in one of the cart's .gb
 * files is also marked at its line in the code editor, ready for the next Esc.
 * Off: back in `from`, the editor it was run from (the code editor when run
 * from the shell), or at the error's line in the code editor. An error with
 * no line to show stays in the console, where its message is. */
static void run_and_land(int from) {
    int r = do_run();
    ui_mode = MODE_SHELL;
    size_t fl = strlen(cart_err_file);
    bool cart_file = fl > 3 && !strcmp(cart_err_file + fl - 3, ".gb") && !strchr(cart_err_file, '/');
    bool marked = r == 1 && cart_err_line > 0 && cart_file && editor_open_file(cart_err_file);
    if (marked) editor_show_error(cart_err_line, cart_err_msg);
    if (settings.stop_to_console || !cart.loaded) return;
    if (marked) ui_mode = MODE_EDITOR;
    else if (r != 1) ui_switch(from == MODE_SHELL ? MODE_EDITOR : from);
}

void ui_run_from_editor(void) { run_and_land(ui_mode); }

void ui_switch(int mode) {
    if (mode != MODE_SHELL && !cart.loaded) {
        shell_print("no cart loaded: LOAD or NEW one first", COL_RED);
        ui_mode = MODE_SHELL;
        return;
    }
    if (mode == MODE_EDITOR && !editor_open()) return;
    ui_mode = mode;
}

static void open_editor(void) { ui_switch(MODE_EDITOR); }

/* IMPORT file.png [name], or a PNG dropped on the window: it becomes a tileset.
 * The file is looked for as given, then in the carts folder, then in the cart. */
void shell_import_png(const char *file, const char *name) {
    if (!cart.loaded) { shell_print("no cart loaded: LOAD or NEW one first", COL_RED); return; }
    char path[PATH_MAX + 300], msg[640];
    snprintf(path, sizeof path, "%s", file);
    FILE *f = fopen(path, "rb");
    if (!f && file[0] != '/') { snprintf(path, sizeof path, "%s/%s", carts_root(), file); f = fopen(path, "rb"); }
    if (!f && file[0] != '/') { snprintf(path, sizeof path, "%s/%s", cart.dir, file); f = fopen(path, "rb"); }
    if (!f) { printf_line(COL_RED, "no file '%s'", file); return; }
    fclose(f);
    if (tiles_import(path, name, msg, sizeof msg)) shell_print(msg, COL_GREEN);
    else { shell_print(msg, COL_RED); ui_mode = MODE_SHELL; }
}

bool ui_global_key(const KeyEvent *ev) {
    if (ev->type != EV_KEY) return false;
    if (ev->sc == SDL_SCANCODE_F1) {            /* help: the page for what's under the cursor; in the help, the index */
        if (ui_mode == MODE_HELP) help_index();
        else help_open_context();
        return true;
    }
    if (ev->sc == SDL_SCANCODE_F10) {           /* the settings screen: F10 again goes back */
        if (ui_mode == MODE_SETTINGS) settings_frame_close();
        else settings_open();
        return true;
    }
    if (ev->sc == SDL_SCANCODE_F8) { tree_open = !tree_open; return true; }
    if (ev->sc == SDL_SCANCODE_S && ev->mod == (MOD_CTRL | MOD_SHIFT) && ui_mode != MODE_SETTINGS && ui_mode != MODE_HELP) {
        ui_save_all_note();
        return true;
    }
    return false;
}

/* the x that closes a status message, at the right end of the bar at y: true if clicked */
bool ui_status_close(int y) {
    int x = UI_W - STATUS_CLOSE_W;
    bool over = in.mouse_y >= y && in.mouse_y < y + FONT_H && in.mouse_x >= x && in.mouse_x < UI_W;
    if (over) draw_rect(x, y, STATUS_CLOSE_W, FONT_H, UI_RGB(1, 2, 3), true);
    draw_char('x', x + 2, y, over ? COL_BLACK : UI_RGB(2, 3, 3));
    return over && in.mouse_hit[1];
}

/* the whole of s, wrapped to the screen, in a framed panel whose bottom edge is at bottom */
void ui_text_panel(const char *s, int bottom, int color) {
    enum { PANEL_LINES = 12 };
    int starts[PANEL_LINES], lens[PANEL_LINES], n = 0, i = 0, len = (int)strlen(s);
    int cols = (UI_W - 8) / FONT_W;
    while (i < len && n < PANEL_LINES) {
        int end = i + cols < len ? i + cols : len;
        const char *nl = memchr(s + i, '\n', (size_t)(end - i));
        if (nl) end = (int)(nl - s);
        else if (end < len) {                       /* break at a space if there is one */
            int b = end;
            while (b > i && s[b] != ' ') b--;
            if (b > i) end = b;
        }
        starts[n] = i; lens[n] = end - i; n++;
        i = end;
        while (i < len && (s[i] == ' ' || s[i] == '\n')) i++;
    }
    int ph = n * FONT_H + 4, py = bottom - ph;
    draw_rect(0, py, UI_W, ph, COL_BLACK, true);
    draw_rect(0, py, UI_W, ph, color, false);
    char buf[256];
    for (int k = 0; k < n; k++) {
        snprintf(buf, sizeof buf, "%.*s", lens[k], s + starts[k]);
        draw_text(buf, 4, py + 2 + k * FONT_H, color);
    }
}

/* one tab icon at x, y (ui_icons): pressed (the open editor) it is lit up without its
 * shadow, and, if sink, sits a pixel down and right; lit, it is hovered; dirty (unsaved),
 * its picture is red */
static void draw_icon_at(int n, int x, int y, bool pressed, bool sink, bool lit, bool dirty) {
    int body = pressed ? UI_RGB(1, 2, 3) : UI_RGB(0, 0, 1);
    int pic = dirty ? COL_RED : pressed ? COL_BLACK : lit ? COL_WHITE : UI_RGB(2, 3, 3);
    if (pressed && sink) x++, y++;
    for (int r = 0; r < 10; r++)
        for (int c = 0; c < 10; c++) {
            char p = ui_icons[n][r][c];
            if (p == '+') draw_plot(x + c, y + r, body);
            else if (p == '#') draw_plot(x + c, y + r, pic);
            else if (p == 'o' && !pressed) draw_plot(x + c, y + r, COL_BLACK);
        }
}

static void draw_icon(int n, int x, int y, bool pressed, bool lit, bool dirty) {
    draw_icon_at(n, x, y, pressed, true, lit, dirty);
}

/* s on the bar at y, from x to at most end: cut off, it ends in the "more" mark
 * (UI_ICON_MORE) and the mouse over it shows all of it in a panel just above the bar.
 * Returns the x after it. */
int ui_bar_text(const char *s, int x, int y, int end, int color) {
    if (x + text_width(s) <= end && !strchr(s, '\n')) return draw_text(s, x, y, color);
    int mark = 10;
    if (x > end - mark) x = end - mark;                 /* no room: just the mark */
    draw_clip(x, y, end - mark - x, FONT_H);
    draw_text(s, x, y, color);
    draw_clip_reset();
    draw_icon(UI_ICON_MORE, end - mark, y, false, true, false);
    if (in.mouse_y >= y && in.mouse_y < y + FONT_H && in.mouse_x >= x && in.mouse_x < end)
        ui_text_panel(s, y, color);
    return end;
}

/* the file tree's button (F8), at the top left of the view: the tree's header
 * draws it while the tree is open, the editors' top bar while it is shut */
void ui_tree_button(void) {
    bool over = in.mouse_y >= 0 && in.mouse_y < FONT_H && in.mouse_x >= 0 && in.mouse_x < 10;
    draw_icon_at(UI_ICON_TREE, 0, 0, tree_open, false, over, false);   /* lit while the tree is open, not sunk */
    if (in.mouse_hit[1] && over) tree_open = !tree_open;
}

/* the editors' top bar: the file tree's button, an icon per editor, red while
 * unsaved, the hovered icon's name (or a note: save all's), and at the right
 * the shell's icon and the cart browser's, then save, save all and run if
 * there is room, then fullscreen and quit */
int ui_draw_tabs(void) {
    static const struct { const char *word; int mode, kind; } tabs[] = {
        {"shell", MODE_SHELL, -2}, {"code", MODE_EDITOR, -1}, {"tiles", MODE_TILES, RES_TILES}, {"map", MODE_MAP, RES_MAP},
        {"sound", MODE_SOUND, RES_SFX}, {"music", MODE_MUSIC, RES_MUSIC}, {"font", MODE_FONT, RES_FONT},
        {"palette", MODE_PALETTE, RES_PAL}};
    draw_rect(0, 0, UI_W, FONT_H, UI_RGB(0, 1, 2), true);
    /* the tree button: the open tree's header holds it, so it stays at the screen's top left;
     * while the tree is open the icons start at the view's left edge, in its place */
    int x = 0;
    if (view_x == 0) ui_tree_button(), x = 10;
    const char *hovered = NULL;
    int ntabs = (int)(sizeof tabs / sizeof tabs[0]), here = -2;
    /* the shell (tabs[0]) and the browser sit at the right, before save, save all and run; the editors from here */
    int sx = UI_W - 7 * 10 - 1;
    for (int i = 0; i < ntabs; i++) {
        int ix = i == 0 ? sx : x;
        if (ui_mode == tabs[i].mode) here = tabs[i].kind;
        bool dirty = tabs[i].kind == -1 ? editor_modified() : tabs[i].kind >= 0 && docs_dirty(tabs[i].kind);
        bool hot = in.mouse_y >= 0 && in.mouse_y < FONT_H && in.mouse_x >= ix && in.mouse_x < ix + 10;
        draw_icon(i, ix, 0, ui_mode == tabs[i].mode, hot, dirty);
        if (hot) {
            hovered = tabs[i].word;
            if (in.mouse_hit[1]) ui_switch(tabs[i].mode);
        }
        if (i > 0) x += 10;
    }
    {   /* the cart browser (BROWSE), right of the shell: Esc there comes back here */
        int bx = sx + 10;
        bool hot = in.mouse_y >= 0 && in.mouse_y < FONT_H && in.mouse_x >= bx && in.mouse_x < bx + 10;
        draw_icon(UI_ICON_BROWSE, bx, 0, ui_mode == MODE_BROWSE, hot, false);
        if (hot) {
            hovered = "browse";
            if (in.mouse_hit[1]) {
                browse_open();
                if (ui_mode != MODE_BROWSE) ui_switch(MODE_SHELL);   /* no carts here: the shell says so */
            }
        }
    }
    /* save (Ctrl+S), save all (Ctrl+Shift+S), run (Ctrl+R): save and run send the editor its key,
     * so they do just what the key does; not on the settings screen, which has nothing to save.
     * Save is red while this editor's file is unsaved, save all while anything is. */
    static const struct { const char *word; int sc, mod; } keys[] = {
        {"save ^S", SDL_SCANCODE_S, MOD_CTRL}, {"save all shift ^S", SDL_SCANCODE_S, MOD_CTRL | MOD_SHIFT}, {"run ^R", SDL_SCANCODE_R, MOD_CTRL}};
    int kx = UI_W - 5 * 10 - 1;
    if (ui_mode != MODE_SETTINGS && x + 3 + text_width("music") + 3 <= sx) {
        bool here_dirty = here == -1 ? editor_modified() : here >= 0 && docs_dirty(here);
        bool dirty[3] = {here_dirty, ui_unsaved(), false};
        for (int i = 0; i < 3; i++, kx += 10) {
            bool hot = in.mouse_y >= 0 && in.mouse_y < FONT_H && in.mouse_x >= kx && in.mouse_x < kx + 10;
            draw_icon(ntabs + i, kx, 0, false, hot, dirty[i]);
            if (!hot) continue;
            hovered = keys[i].word;
            if (!in.mouse_hit[1]) continue;
            if (keys[i].mod & MOD_SHIFT) ui_save_all_note();
            else platform_queue_key(keys[i].sc, keys[i].mod);
        }
    }
    {   /* fullscreen (F11), lit while on; quit: EXIT in the shell, which asks about unsaved changes there */
        int fx = UI_W - 2 * 10 - 1;
        bool hot = in.mouse_y >= 0 && in.mouse_y < FONT_H && in.mouse_x >= fx && in.mouse_x < fx + 10;
        draw_icon_at(UI_ICON_FULLSCREEN, fx, 0, platform_fullscreen(), false, hot, false);
        if (hot) {
            hovered = "fullscreen F11";
            if (in.mouse_hit[1]) platform_toggle_fullscreen();
        }
        fx += 10;
        hot = in.mouse_y >= 0 && in.mouse_y < FONT_H && in.mouse_x >= fx && in.mouse_x < fx + 10;
        draw_icon(UI_ICON_QUIT, fx, 0, false, hot, false);
        if (hot) {
            hovered = "quit";
            if (in.mouse_hit[1]) {
                ui_switch(MODE_SHELL);
                push_line("> exit", 6, COL_WHITE);
                shell_exec("exit");
            }
        }
    }
    draw_clip(x, 0, sx - x, FONT_H);
    if (hovered) draw_text(hovered, x + 3, 0, UI_RGB(2, 3, 3));
    else if (frame_count < note_until) draw_text(note, x + 3, 0, note_color);
    draw_clip_reset();
    x += 3 + text_width("music") + 3;
    return x;
}

/* THEME: show the themes, THEME name: switch the editors' colors (and remember it) */
static void cmd_theme(const char *arg) {
    if (!*arg) {
        char line[128];
        int n = snprintf(line, sizeof line, "theme: %s  (", theme_names[ui_theme]);
        for (int i = 0; i < NTHEMES; i++) n += snprintf(line + n, sizeof line - (size_t)n, "%s%s", i ? " " : "", theme_names[i]);
        snprintf(line + n, sizeof line - (size_t)n, ")");
        shell_print(line, ui_col(COL_SKY));
        return;
    }
    int t = theme_find(arg);
    if (t < 0) { printf_line(COL_RED, "no theme '%s': try blue, green, orange or grey", arg); return; }
    char err[512];
    if (!theme_set(t, err, sizeof err)) shell_print(err, COL_RED);
    printf_line(ui_col(COL_SKY), "theme: %s", theme_names[t]);
}

/* TITLE, AUTHOR, VERSION: alone, the cart's; with text, set it in header.txt
 * at once (TITLE "" goes back to the folder's name, AUTHOR "" clears it) */
static void cmd_header_field(const char *key, const char *arg) {
    if (!cart.loaded) { shell_print("no cart loaded", COL_RED); return; }
    const char *now = !strcmp(key, "title") ? cart.title : !strcmp(key, "author") ? cart.author : cart.version;
    if (!*arg) {
        if (*now) printf_line(ui_col(COL_SKY), "%s: %s", key, now);
        else printf_line(COL_GREY, "no %s: %s text sets it", key, key);
        return;
    }
    if (!strcmp(arg, "\"\"")) arg = "";
    char err[512];
    if (!cart_header_set(key, arg, err, sizeof err)) { shell_print(err, COL_RED); return; }
    if (*arg) printf_line(COL_GREEN, "%s: %s", key, arg);
    else if (!strcmp(key, "title")) printf_line(COL_GREEN, "title: %s (the folder's name)", cart.title);
    else printf_line(COL_GREEN, "%s cleared", key);
}

void shell_exec(const char *raw) {
    char line[1024];          /* longer than the prompt: --exec and BROWSE send whole paths */
    snprintf(line, sizeof line, "%s", raw);
    char *cmd = line;
    while (isspace((unsigned char)*cmd)) cmd++;
    char *arg = cmd;
    while (*arg && !isspace((unsigned char)*arg)) arg++;
    if (*arg) *arg++ = 0;
    while (isspace((unsigned char)*arg)) arg++;
    for (char *e = arg + strlen(arg); e > arg && isspace((unsigned char)e[-1]);) *--e = 0;

    if (!*cmd) return;
    if (pending[0]) {                               /* answering "discard them? (Y/N)" */
        char waiting[sizeof pending];
        snprintf(waiting, sizeof waiting, "%s", pending);
        pending[0] = 0;
        bool save = pending_save;
        pending_save = false;
        bool yes = !*arg && (!strcasecmp(cmd, "y") || !strcasecmp(cmd, "yes"));
        bool no = !*arg && (!strcasecmp(cmd, "n") || !strcasecmp(cmd, "no"));
        if (save && yes) {                          /* "save changes?" Y: save, then go on only if it all saved */
            if (ui_save_all()) shell_exec_discarding(waiting);
            else shell_print("not saved: still here", COL_GREY);
            return;
        }
        if (save && no) { shell_exec_discarding(waiting); return; }   /* N throws the changes away */
        if (yes) { shell_exec_discarding(waiting); return; }
        if (!*arg && (!strcasecmp(cmd, "n") || !strcasecmp(cmd, "no"))) { shell_print(pending_no, COL_GREY); return; }
        /* anything else is a new command, and the question is dropped */
    }
    char again[1024];
    snprintf(again, sizeof again, "%s %s", cmd, arg);

    if ((!strcasecmp(cmd, "help") || !strcmp(cmd, "?")) && !*arg) cmd_help();
    else if (!strcasecmp(cmd, "help") || !strcmp(cmd, "?") || !strcasecmp(cmd, "docs") || !strcasecmp(cmd, "manual")) {
        if (!help_open_word(*arg ? arg : "contents", true)) printf_line(COL_RED, "no help for '%s'", arg);
    }
    else if (!strcasecmp(cmd, "dir") || !strcasecmp(cmd, "ls")) cmd_dir();
    else if (!strcasecmp(cmd, "cls") || !strcasecmp(cmd, "clear")) nlines = oldest = 0;
    else if (!strcasecmp(cmd, "folder")) shell_print(carts_root(), ui_col(COL_SKY));
    else if (!strcasecmp(cmd, "cd")) {
        char err[512];
        if (!carts_cd(arg, err, sizeof err)) shell_print(err, COL_RED);
        else printf_line(ui_col(COL_SKY), "in %s/", carts_subdir()[0] ? carts_subdir() : "carts");
    }
    else if (!strcasecmp(cmd, "rm")) {
        char err[512];
        if (!carts_can_remove(arg, err, sizeof err)) shell_print(err, COL_RED);
        else if (!discarding) {                     /* the same Y/N: Y reruns this RM as confirmed */
            snprintf(pending, sizeof pending, "%s", again);
            pending_no = "not deleted";
            pending_save = false;
            printf_line(COL_ORANGE, archive_name(arg) ? "delete %s?" : "delete %s and everything in it?", arg);
            shell_print("this can't be undone (Y/N)", COL_ORANGE);
        } else if (!carts_remove(arg, err, sizeof err)) shell_print(err, COL_RED);
        else printf_line(COL_GREEN, "deleted %s", arg);
    }
    else if (!strcasecmp(cmd, "theme")) cmd_theme(arg);
    else if (!strcasecmp(cmd, "load")) {
        if (!*arg) shell_print("usage: LOAD name", COL_RED);
        else if (confirm_discard(again)) do_load(arg);
    } else if (!strcasecmp(cmd, "run")) {
        if (*arg && (!confirm_discard(again) || !do_load(arg))) return;
        run_and_land(MODE_SHELL);
    } else if (!strcasecmp(cmd, "export") || !strcasecmp(cmd, "download")) {
        char err[512], out[4096], first[16] = "";
        sscanf(arg, "%15s", first);
        bool game = !strcasecmp(first, "linux") || !strcasecmp(first, "pi") || !strcasecmp(first, "arm64") ||
                    !strcasecmp(first, "windows") || !strcasecmp(first, "web") || !strcasecmp(first, "all");
        if (!cart.loaded) shell_print("no cart loaded", COL_RED);
        else if (!strcasecmp(first, "font")) {           /* EXPORT FONT [file.png]: the font editor's font, as it is now */
            const char *file = arg + 4;
            while (*file == ' ') file++;
            Doc *d = doc_active(RES_FONT);               /* the cart's (a copy of the built-in one if it has none) */
            if (*file) snprintf(out, sizeof out, "%s%s", file, png_name(file) ? "" : ".png");
            else snprintf(out, sizeof out, "%s/%s-%s.png", carts_root(), cart.name, d->name);
            if (font_export_png(d->data, out)) {
                printf_line(COL_GREEN, "wrote %s", out);
                web_offer_download(out);
            } else printf_line(COL_RED, "could not write %s", out);
        }
        else if (cart.untitled) shell_print("untitled cart: SAVE name first", COL_ORANGE);
        else if (ui_unsaved()) shell_print("SAVE first: EXPORT zips the files on disk", COL_ORANGE);
        else if (game && !strcasecmp(cmd, "export")) game_export(arg, NULL, export_log);
        else {
            char tmp[300];
#ifdef __EMSCRIPTEN__
            if (!*arg) { snprintf(tmp, sizeof tmp, "/tmp/%s.zip", cart.name); arg = tmp; }
#else
            (void)tmp;
            if (!strcasecmp(cmd, "download")) { shell_print("DOWNLOAD is for the web version: use EXPORT", COL_GREY); return; }
#endif
            if (cart_export(arg, out, sizeof out, err, sizeof err)) {
                printf_line(COL_GREEN, "wrote %s", out);
                web_offer_download(out);
            } else shell_print(err, COL_RED);
        }
    } else if (!strcasecmp(cmd, "upload")) {
#ifdef __EMSCRIPTEN__
        web_pick_file();
        shell_print("pick a .zip cart (or drop one on the screen)", COL_GREY);
#else
        shell_print("UPLOAD is for the web version: drop a .zip cart or cart folder on the window", COL_GREY);
#endif
    } else if (!strcasecmp(cmd, "import") && png_name(arg)) {   /* a picture: into a tileset */
        shell_import_png(arg, NULL);
    } else if (!strcasecmp(cmd, "import")) {
        char err[512], dir[4096], file[256], name[128] = "";
        if (sscanf(arg, "%255s %127s", file, name) == 2 && png_name(file)) { shell_import_png(file, name); return; }
        if (sscanf(arg, "%255s %127s", file, name) < 1) shell_print("usage: IMPORT file.zip [name] or IMPORT file.png [name]", COL_RED);
        else if (!confirm_discard(again)) return;
        else if (!archive_name(file)) shell_print("IMPORT takes a .zip, .tar.gz, .tgz or .tar", COL_RED);
        else {                                     /* unpack under the given name */
            char arc[4096];
            if (!archive_find(file, arc, sizeof arc)) printf_line(COL_RED, "no file '%s'", file);
            else if (!archive_unpack(arc, name, dir, sizeof dir, err, sizeof err)) shell_print(err, COL_RED);
            else { printf_line(COL_GREEN, "unpacked %s", dir); do_load(dir); }
        }
    } else if (!strcasecmp(cmd, "bbs")) {
        bbs_open(arg);
    } else if (!strcasecmp(cmd, "browse") || !strcasecmp(cmd, "carts")) {
        browse_open();
    } else if (!strcasecmp(cmd, "edit")) {
        open_editor();
    } else if (!strcasecmp(cmd, "new")) {
        char err[512];
        if (!confirm_discard(again)) return;
        else if (!*arg) {                          /* NEW alone: a fresh untitled cart */
            if (!cart_new_untitled(err, sizeof err)) { shell_print(err, COL_RED); return; }
            editor_forget();
            shell_print("new untitled cart: SAVE name to keep it", COL_GREEN);
            open_editor();
        } else if (!cart_create(arg, err, sizeof err)) shell_print(err, COL_RED);
        else {
            editor_forget();
            cart_discard_scratch();
            printf_line(COL_GREEN, "created %s", short_dir());
            open_editor();
        }
    } else if (!strcasecmp(cmd, "save")) {
        char err[512];
        if (!cart.loaded) shell_print("no cart loaded", COL_RED);
        else if (cart.untitled) {
            if (!*arg) arg = "untitled";            /* SAVE alone keeps it as carts/untitled */
            if (cart_exists(arg) && !discarding) {  /* same Y/N as discarding: Y reruns this SAVE as confirmed */
                snprintf(pending, sizeof pending, "%s", again);
                pending_no = "not saved: SAVE another name";
                pending_save = false;
                printf_line(COL_ORANGE, "cart '%s' already exists", arg);
                shell_print("overwrite it? (Y/N)", COL_ORANGE);
                return;
            }
            if (!cart_save_as(arg, discarding, err, sizeof err)) { shell_print(err, COL_RED); return; }
            editor_follow_cart();
            ui_save_all();                         /* the edits the scratch copy didn't have yet */
            printf_line(COL_GREEN, "saved as %s", short_dir());
        } else if (*arg && strcmp(arg, cart.name)) {   /* SAVE other: a copy, and the copy is the cart from now on */
            if (!cart_valid_name(arg)) { shell_print("a cart name uses letters, digits, - and _ only", COL_RED); return; }
            if (cart_exists(arg) && !discarding) {
                snprintf(pending, sizeof pending, "%s", again);
                pending_no = "not saved: SAVE another name";
                pending_save = false;
                printf_line(COL_ORANGE, "cart '%s' already exists", arg);
                shell_print("overwrite it? (Y/N)", COL_ORANGE);
                return;
            }
            char old[sizeof cart.name];
            snprintf(old, sizeof old, "%s", cart.name);
            if (!cart_copy_to(arg, discarding, err, sizeof err)) { shell_print(err, COL_RED); return; }
            editor_follow_cart();
            ui_save_all();                         /* the unsaved edits go to the copy; the old cart keeps its last save */
            printf_line(COL_GREEN, "saved as %s (%s is as last saved)", short_dir(), old);
        }
        else if (!ui_unsaved()) shell_print("nothing to save", COL_GREY);
        else {
            bool code = editor_modified();
            if (ui_save_all() && code) shell_print("saved the code", COL_GREEN);
        }
    } else if (!strcasecmp(cmd, "rename") || !strcasecmp(cmd, "ren")) {
        char err[512], old[sizeof cart.name];
        if (!*arg) shell_print("usage: RENAME name", COL_RED);
        else if (!cart.loaded) shell_print("no cart loaded", COL_RED);
        else if (cart.untitled) {                  /* naming the untitled cart is saving it */
            char line[sizeof again];
            snprintf(line, sizeof line, "save %s", arg);
            shell_exec(line);
        }
        else if (!cart_valid_name(arg)) shell_print("a cart name uses letters, digits, - and _ only", COL_RED);
        else if (!strcmp(arg, cart.name)) printf_line(COL_GREY, "the cart is already named %s", arg);
        else if (!confirm_unsaved(again, true)) return;   /* "save changes?" Y saves first; N renames, edits stay unsaved */
        else {
            snprintf(old, sizeof old, "%s", cart.name);
            if (!cart_rename(arg, err, sizeof err)) { shell_print(err, COL_RED); return; }
            editor_follow_cart();
            printf_line(COL_GREEN, "renamed %s to %s", old, cart.name);
        }
    } else if (!strcasecmp(cmd, "info")) {
        if (!cart.loaded) { shell_print("no cart loaded", COL_GREY); return; }
        printf_line(COL_WHITE, "title   %s", cart.title);
        if (cart.author[0]) printf_line(COL_WHITE, "author  %s", cart.author);
        if (cart.version[0]) printf_line(COL_WHITE, "version %s", cart.version);
        const Tileset *ts = doc_active(RES_TILES)->data;
        int used = 0;
        for (int t = 0; t < NTILES; t++)
            for (int i = 0; i < TILE * TILE; i++)
                if (ts->t[t][i] != CLEAR) { used++; break; }
        printf_line(COL_WHITE, "tiles   %d of %d used in %s", used, NTILES, doc_active(RES_TILES)->name);
        for (int k = 0; k < NRES; k++) {
            const char *names[MAX_DOCS * 2];
            int n = docs_list(k, names, MAX_DOCS * 2);
            char list[256] = "";
            for (int i = 0; i < n; i++) {
                size_t l = strlen(list);
                snprintf(list + l, sizeof list - l, "%s%s", i ? " " : "", names[i]);
            }
            printf_line(COL_WHITE, "%-7s %s", res_dir[k], n ? list : "-");
        }
        shell_print(cart.untitled ? "untitled: not saved (SAVE name to keep it)" : cart.dir, COL_GREY);
    } else if (!strcasecmp(cmd, "title") || !strcasecmp(cmd, "author") || !strcasecmp(cmd, "version")) {
        char key[8];
        snprintf(key, sizeof key, "%s", cmd);
        for (char *p = key; *p; p++) *p = (char)tolower((unsigned char)*p);
        cmd_header_field(key, arg);
    } else if (!strcasecmp(cmd, "header")) {
        header_open();
    } else if (!strcasecmp(cmd, "quit") || !strcasecmp(cmd, "exit") || !strcasecmp(cmd, "shutdown")) {
        if ((cart.untitled && opt.reopen) || confirm_unsaved(again, true)) shell_quit = true;   /* the untitled cart is kept for next time */
    } else if (!strcasecmp(cmd, "tiles")) {
        ui_switch(MODE_TILES);
    } else if (!strcasecmp(cmd, "map")) {
        ui_switch(MODE_MAP);
    } else if (!strcasecmp(cmd, "sound") || !strcasecmp(cmd, "sfx")) {
        ui_switch(MODE_SOUND);
    } else if (!strcasecmp(cmd, "music")) {
        ui_switch(MODE_MUSIC);
    } else if (!strcasecmp(cmd, "font")) {
        ui_switch(MODE_FONT);
    } else if (!strcasecmp(cmd, "palette") || !strcasecmp(cmd, "pal")) {
        ui_switch(MODE_PALETTE);
    } else if (!strcasecmp(cmd, "settings")) {
        settings_open();
    } else {
        printf_line(COL_RED, "unknown command '%s' (try HELP)", cmd);
    }
}

/* while "discard them? (Y/N)" is waiting, Y or N on an empty line answers at once, and Esc means N.
 * For "save changes?" N quits without saving, so there Esc stays put instead. */
static bool answer_key(void) {
    if (!pending[0] || inlen) return false;
    if (in.escape && pending_save) {
        pending[0] = 0;
        pending_save = false;
        push_line("> esc", 5, COL_WHITE);
        shell_print("still here: changes not saved", COL_GREY);
        return true;
    }
    const char *ans = NULL;
    if (in.escape) ans = "n";
    for (const char *p = in.text; *p && !ans; p++) {
        if (*p == 'y' || *p == 'Y') ans = "y";
        else if (*p == 'n' || *p == 'N') ans = "n";
    }
    if (!ans) return false;
    char echo[16];
    snprintf(echo, sizeof echo, "> %s", ans);
    push_line(echo, (int)strlen(echo), COL_WHITE);
    shell_exec(ans);
    return true;
}

void shell_frame(void) {
    /* keys */
    if (in.text[0]) blink_from = frame_count;
    for (int i = 0; i < in.nevents; i++)
        if (in.events[i].type == EV_KEY) blink_from = frame_count;
    if (answer_key()) { in.text[0] = 0; in.escape = false; }    /* the answer key is used up */
    if (cur > inlen) cur = inlen;
    for (const char *p = in.text; *p; p++)
        if (*p >= 32 && *p < 127 && inlen < (int)sizeof input - 1) {
            memmove(input + cur + 1, input + cur, (size_t)(inlen - cur));
            input[cur++] = (char)ui_input_case((unsigned char)*p);
            inlen++;
        }
    input[inlen] = 0;
    if (in.key_hit[SDL_SCANCODE_BACKSPACE] && cur > 0) {
        memmove(input + cur - 1, input + cur, (size_t)(inlen - cur + 1));
        cur--, inlen--;
    }
    if (in.key_hit[SDL_SCANCODE_DELETE] && cur < inlen) {
        memmove(input + cur, input + cur + 1, (size_t)(inlen - cur));
        inlen--;
    }
    for (int i = 0; i < in.nevents; i++) {  /* Left/Right move the cursor; with Ctrl, a word at a time */
        const KeyEvent *e = &in.events[i];
        if (e->type != EV_KEY || (e->sc != SDL_SCANCODE_LEFT && e->sc != SDL_SCANCODE_RIGHT)) continue;
        bool word = e->mod & MOD_CTRL;
        if (e->sc == SDL_SCANCODE_LEFT && cur > 0) {
            cur--;
            if (word) {
                while (cur > 0 && input[cur] == ' ') cur--;
                while (cur > 0 && input[cur - 1] != ' ') cur--;
            }
        } else if (e->sc == SDL_SCANCODE_RIGHT && cur < inlen) {
            cur++;
            if (word) {
                while (cur < inlen && input[cur] == ' ') cur++;
                while (cur < inlen && input[cur] != ' ') cur++;
            }
        }
    }
    if (in.key_hit[SDL_SCANCODE_HOME]) cur = 0;
    if (in.key_hit[SDL_SCANCODE_END]) cur = inlen;
    if (in.key_hit[SDL_SCANCODE_TAB]) { shell_complete(); scroll = 0; }   /* complete the name before the cursor */
    if (in.key_hit[SDL_SCANCODE_F1]) { help_open_shell(input); return; }   /* the command being typed, or the shell page */
    if (in.key_hit[SDL_SCANCODE_F10]) { settings_open(); return; }
    for (int i = 0; i < in.nevents; i++)    /* Ctrl+R: same as RUN, like in the editors */
        if (in.events[i].type == EV_KEY && in.events[i].sc == SDL_SCANCODE_R &&
            (in.events[i].mod & MOD_CTRL) && !(in.events[i].mod & MOD_ALT)) { run_and_land(MODE_SHELL); return; }
    if (in.escape) {
        if (inlen == 0 && cart.loaded) { open_editor(); return; }
        inlen = cur = 0;
        input[0] = 0;
    }
    /* scrolling back through the output: PgUp/PgDn a screen, Shift+Up/Down a line, the wheel 3 lines.
     * Up/Down alone go through the history; typing anything goes back to the bottom. */
    scroll += in.wheel * 3;
    if (in.text[0]) scroll = 0;
    for (int i = 0; i < in.nevents; i++) {
        const KeyEvent *e = &in.events[i];
        if (e->type != EV_KEY) continue;
        bool shift = e->mod & MOD_SHIFT;
        if (e->sc == SDL_SCANCODE_PAGEUP) scroll += VIEW_ROWS - 1;
        else if (e->sc == SDL_SCANCODE_PAGEDOWN) scroll -= VIEW_ROWS - 1;
        else if (e->sc == SDL_SCANCODE_UP && shift) scroll++;
        else if (e->sc == SDL_SCANCODE_DOWN && shift) scroll--;
        else if (e->sc == SDL_SCANCODE_UP && hpos > 0) {
            snprintf(input, sizeof input, "%s", history[--hpos]);
            inlen = cur = (int)strlen(input);
            scroll = 0;
        } else if (e->sc == SDL_SCANCODE_DOWN && hpos < nhistory) {
            hpos++;
            snprintf(input, sizeof input, "%s", hpos < nhistory ? history[hpos] : "");
            inlen = cur = (int)strlen(input);
            scroll = 0;
        } else if (e->sc == SDL_SCANCODE_BACKSPACE || e->sc == SDL_SCANCODE_DELETE) scroll = 0;
    }
    if (in.key_hit[SDL_SCANCODE_RETURN] || in.key_hit[SDL_SCANCODE_KP_ENTER]) {
        char cmd[sizeof input];
        snprintf(cmd, sizeof cmd, "%s", input);
        char echo[sizeof input + 2];
        snprintf(echo, sizeof echo, "> %s", cmd);
        push_line(echo, (int)strlen(echo), COL_WHITE);
        if (inlen && (nhistory == 0 || strcmp(history[nhistory - 1], cmd))) {
            if (nhistory == HISTORY) { memmove(history, history + 1, sizeof history[0] * (HISTORY - 1)); nhistory--; }
            snprintf(history[nhistory++], sizeof history[0], "%s", cmd);
            history_save();
        }
        hpos = nhistory;
        inlen = cur = 0;
        scroll = 0;
        input[0] = 0;
        shell_exec(cmd);
    }

    /* draw: scrollback, then the prompt on the line after the last output */
    draw_reset();
    draw_cls(COL_BLACK);
    int total = nlines + 1;     /* the prompt is the last row */
    int bottom = total > VIEW_ROWS ? total - VIEW_ROWS : 0;    /* the first row shown when following the output */
    if (scroll > bottom) scroll = bottom;
    if (scroll < 0) scroll = 0;
    int first = bottom - scroll;
    int y = 0;
    for (int i = first; i < nlines && y < VIEW_ROWS * FONT_H; i++, y += FONT_H) draw_text(LINE(i).text, 0, y, LINE(i).color);
    if (scroll) {               /* scrolled back: a scrollbar on the right edge, and no prompt until it's back in view */
        int h = VIEW_ROWS * FONT_H, th = h * VIEW_ROWS / total;
        if (th < 4) th = 4;
        int ty = (h - th) * first / bottom;
        draw_rect(SCREEN_W - 2, 0, 2, h, COL_DARK_GREY, true);
        draw_rect(SCREEN_W - 2, ty, 2, th, COL_GREY, true);
        if (y >= VIEW_ROWS * FONT_H) return;
    }
    char prompt[64] = "> ";
    const char *sd = carts_subdir(), *last = strrchr(sd, '/');
    if (*sd) snprintf(prompt, sizeof prompt, "%.40s> ", last ? last + 1 : sd);
    int x = draw_text(pending[0] && !inlen ? "(Y/N) > " : prompt, 0, y, pending[0] ? COL_ORANGE : COL_GREEN);
    draw_text(input, x, y, COL_WHITE);
    if (((frame_count - blink_from) / 30) % 2 == 0) {      /* the block on the character it's on, which shows through in black */
        int cx = x + cur * FONT_W;
        draw_char(127, cx, y, COL_GREEN);
        if (cur < inlen && input[cur] != ' ') draw_char((unsigned char)input[cur], cx, y, COL_BLACK);
    }
}
