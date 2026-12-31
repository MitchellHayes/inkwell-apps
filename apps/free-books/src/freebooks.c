/* freebooks: free books from Project Gutenberg, for Inkwell. Their weekly
 * catalog is fetched once and kept on the Kindle (see catalog.h), so
 * browsing and searching work without Wi-Fi and ask nothing of their site.
 * Only the book you tap is downloaded, into the folder you chose, for
 * Inkwell's Books to open. Books can also be queued without Wi-Fi and
 * downloaded together later.
 * Over SSH, "freebooks --update" fetches the catalog, "--check [words]"
 * searches it, "--get NUMBER" downloads a book and "--queue" the queued ones,
 * without the screen.
 * This app is not affiliated with Project Gutenberg. */
#include "ui.h"
#include "catalog.h"
#include <dirent.h>
#include <signal.h>
#include <sys/wait.h>

#ifndef HOME_DIR /* a host test points these at a scratch folder */
#define HOME_DIR "/mnt/us/free-books"
#define DOCS "/mnt/us/documents"
#define READER_DIR "/mnt/us/linux/reader"
#endif
#ifndef WAIT /* and gives its own events and typing */
#define WAIT input_wait
#define ASK text_entry
#define PAUSE sleep
#endif
#define INDEX HOME_DIR "/catalog.txt"
#define ZIPPED HOME_DIR "/catalog.csv.gz"
#define CONF HOME_DIR "/settings.txt"
#define QUEUE HOME_DIR "/queue.txt"
#define FOLDER "Free Books" /* inside documents, until another is chosen */
#define SITE "https://www.gutenberg.org"
#define AGENT "inkwell-free-books/0.5 (+https://github.com/MitchellHayes/inkwell-free-books)"

/* ---- downloading -------------------------------------------------------------- */

enum { GOT = 0, STOPPED = -1, NO_FILE = -2, BUSY = -3, NO_WIFI = -4, NOT_SAFE = -5, DRIVE_FULL = -6, NOT_RIGHT = -7, NO_FOLDER = -8 };
static int headless, sleep_after;

/* Fetches url into out with curl. On the screen, what and the size so far
 * are shown, and a tap or the power button stops it. */
static int fetch(const char *url, const char *out, const char *what) {
    int fd[2];
    if (pipe(fd)) return NO_WIFI;
    unlink(out);
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return NO_WIFI; }
    if (pid == 0) {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(fd[1], 1);
        dup2(null, 2);
        close(fd[0]);
        execlp("curl", "curl", "-sfL", "--globoff", "--proto", "=https", "--proto-redir", "=https", "--max-redirs", "5", "--connect-timeout", "20",
               "--speed-limit", "200", "--speed-time", "45", "-A", AGENT, "-w", "%{http_code}", "-o", out, "--", url, (char *)0);
        _exit(127);
    }
    close(fd[1]);
    int st = 0, stop = 0;
    long shown = -1, last = 0;
    char msg[120];
    for (;;) {
        pid_t done = waitpid(pid, &st, WNOHANG);
        if (done == pid) break;
        if (done < 0 && errno != EINTR) { st = 0x7F00; break; }
        if (headless) { usleep(200000); continue; }
        struct stat sb;
        long tenths = stat(out, &sb) == 0 ? (long)(sb.st_size * 10 / 1048576) : 0;
        if (shown < 0 || (tenths != shown && mono_ms() - last > 1500)) {
            if (tenths) snprintf(msg, sizeof msg, "%s, %ld.%ld MB. Tap to stop.", what, tenths / 10, tenths % 10);
            else snprintf(msg, sizeof msg, "%s. Tap to stop.", what);
            toast(msg);
            shown = tenths;
            last = mono_ms();
        }
        idle_touch(); /* sleeping would drop the Wi-Fi */
        event e = WAIT(300);
        if (e.type == EV_POWER) sleep_after = stop = 1;
        if (e.type == EV_TAP) stop = 1;
        if (stop) { kill(pid, SIGTERM); waitpid(pid, &st, 0); break; }
    }
    char code[16] = "";
    int n = (int)read(fd[0], code, sizeof code - 1), http = n > 0 ? atoi(code) : 0;
    close(fd[0]);
    int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    if (!stop && !rc) return GOT;
    unlink(out);
    if (stop) return STOPPED;
    if (rc == 22) return http == 404 || http == 410 ? NO_FILE : BUSY;
    if (rc == 23) return DRIVE_FULL;
    if (rc == 35 || rc == 60 || rc == 77) return NOT_SAFE;
    return NO_WIFI;
}

static const char *why(int rc) {
    switch (rc) {
    case STOPPED: return "Stopped.";
    case NO_FILE: return "There is no EPUB of this one.";
    case BUSY: return "Gutenberg said no for now. Try later.";
    case NOT_SAFE: return "No secure connection. Is the date right?";
    case DRIVE_FULL: return "The Kindle's drive is full.";
    case NO_FOLDER: return "Can't save there. Pick another folder.";
    case NOT_RIGHT: return "That wasn't the right file. Try later.";
    }
    return "No answer. Is Wi-Fi on?";
}

static void make_folder(const char *path) { mkdir(path, 0755); }

/* ---- where books are saved --------------------------------------------------------- */

#define FOLDER_LEN 160
static char folder[FOLDER_LEN] = FOLDER; /* inside documents. "" is documents itself */

/* A folder Books looks in: at most two deep, none hidden, and nothing that
 * leads out of documents. */
static int folder_ok(const char *f) {
    int deep = 0;
    if (strlen(f) >= FOLDER_LEN) return 0;
    if (!*f) return 1;
    for (const char *p = f;; p++) {
        size_t l = strcspn(p, "/");
        if (!l || *p == '.' || ++deep > 2 || (l > 4 && !strncasecmp(p + l - 4, ".sdr", 4))) return 0;
        for (size_t i = 0; i < l; i++) if ((unsigned char)p[i] < ' ' || strchr("\"*:<>?\\|", p[i])) return 0;
        p += l;
        if (!*p) return 1;
    }
}

/* The whole path of f, made if it isn't there. 0 when it is a folder. */
static int folder_make(const char *f, char *path, int n) {
    struct stat st;
    make_folder(DOCS);
    snprintf(path, n, DOCS "%s%s", *f ? "/" : "", f);
    char *slash = strchr(path + sizeof DOCS, '/');
    if (*f && slash) { *slash = 0; make_folder(path); *slash = '/'; }
    if (*f) make_folder(path);
    return stat(path, &st) || !S_ISDIR(st.st_mode) ? -1 : 0;
}

/* Fetches the catalog and makes the index from it. The old one stays until
 * the new one is whole. */
static int update_catalog(void) {
    make_folder(HOME_DIR);
    int rc = fetch(SITE "/cache/epub/feeds/pg_catalog.csv.gz", ZIPPED, "Getting the catalog");
    if (rc) return rc;
    if (!headless) toast("Sorting the shelves...");
    FILE *in = popen("gzip -dc '" ZIPPED "' 2>/dev/null", "r"), *out = save_begin(INDEX);
    int n = in && out ? cat_build(in, out) : -1, full = out && ferror(out);
    if (in && pclose(in)) n = -1;
    if (out && n < 0) { fclose(out); unlink(INDEX ".new"); }
    else if (out && save_end(out, INDEX, 1)) { n = -1; full = 1; }
    unlink(ZIPPED);
    return n >= 0 ? GOT : full || !out ? DRIVE_FULL : NOT_RIGHT;
}

/* ---- books on the Kindle -------------------------------------------------------- */

/* Looks through documents for books this app saved, wherever they have been
 * moved. With b set, puts the path of that one in path and returns 1. */
static int look(const char *dir, int depth, const book *b, char *path, int n) {
    DIR *d = opendir(dir);
    struct dirent *de;
    int found = 0;
    while (d && !found && (de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        char p[700];
        struct stat st;
        int id = cat_file_id(de->d_name);
        if (snprintf(p, sizeof p, "%s/%s", dir, de->d_name) >= (int)sizeof p || lstat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth < 3) found = look(p, depth + 1, b, path, n); }
        else if (S_ISREG(st.st_mode) && id && st.st_size > 0) {
            if (b) { if (b->id == id) { snprintf(path, n, "%s", p); found = 1; } }
            else { book *o = cat_find(id); if (o) o->owned = 1; }
        }
    }
    if (d) closedir(d);
    return found;
}
static void find_owned(void) {
    for (int i = 0; i < nbooks; i++) books[i].owned = 0;
    look(DOCS, 0, 0, 0, 0);
}

/* Deletes b, every copy of it, and what Inkwell's Books kept about each: the
 * place, highlights, notes and cover. Books files those under a hash of the
 * path (state_path and delete_book in its source). 0 when none is left. */
static int delete_book(book *b) {
    static const char *const kept[] = {".txt", ".meta", ".notes", ".cover", ".finished"};
    char path[700], p[800];
    int bad = 0;
    for (int i = 0; i < 50 && look(DOCS, 0, b, path, sizeof path); i++) {
        if (unlink(path)) { bad = 1; break; }
        uint32_t h = 2166136261u;
        for (const char *c = path; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
        for (int k = 0; k < 5; k++) {
            snprintf(p, sizeof p, READER_DIR "/%08lx%s", (unsigned long)h, kept[k]);
            unlink(p);
        }
    }
    sync();
    find_owned();
    return bad || b->owned ? -1 : 0;
}

/* An EPUB is a zip file. A login page from the Wi-Fi is not. */
static int is_epub(const char *path) {
    char m[4] = "";
    FILE *f = fopen(path, "rb");
    int ok = f && fread(m, 1, 4, f) == 4 && !memcmp(m, "PK\3\4", 4);
    if (f) fclose(f);
    return ok;
}

/* ---- the queue ------------------------------------------------------------------- */

/* Gutenberg's numbers, one a line, in the order they were added. A number
 * that a newer catalog doesn't have stays in the file and is not shown. */
#define QUEUE_MAX 500
static int queue[QUEUE_MAX], nqueue;

static void queue_load(void) {
    int id;
    FILE *f = fopen(QUEUE, "r");
    nqueue = 0;
    while (f && nqueue < QUEUE_MAX && fscanf(f, "%d", &id) == 1) {
        book *b = cat_find(id);
        if (b && b->queued) continue; /* twice */
        if (b) b->queued = 1;
        queue[nqueue++] = id;
    }
    if (f) fclose(f);
}
static int queue_save(void) {
    make_folder(HOME_DIR);
    FILE *f = save_begin(QUEUE);
    if (!f) return -1;
    for (int i = 0; i < nqueue; i++) fprintf(f, "%d\n", queue[i]);
    return save_end(f, QUEUE, 1);
}
static void queue_drop(book *b) {
    int n = 0;
    if (!b->queued) return;
    for (int i = 0; i < nqueue; i++) if (queue[i] != b->id) queue[n++] = queue[i];
    nqueue = n;
    b->queued = 0;
    queue_save();
}
/* 0 when it is in the queue and saved. */
static int queue_add(book *b) {
    if (b->queued) return 0;
    if (nqueue == QUEUE_MAX) return -1;
    queue[nqueue++] = b->id;
    b->queued = 1;
    if (!queue_save()) return 0;
    nqueue--;
    b->queued = 0;
    return -1;
}
static int queue_count(void) {
    int n = 0;
    for (int i = 0; i < nqueue; i++) n += cat_find(queue[i]) != 0;
    return n;
}

static int get_book(book *b, const char *what) {
    char name[300], path[700], part[720], url[200];
    static const char *const kinds[] = {"epub.images", "epub.noimages"}; /* EPUB 2, which they make for e-readers */
    if (folder_make(folder, path, sizeof path)) return NO_FOLDER;
    cat_file_name(b, name, sizeof name);
    size_t l = strlen(path);
    snprintf(path + l, sizeof path - l, "/%s", name);
    snprintf(part, sizeof part, "%s.part", path); /* Books doesn't show these */
    int rc = NO_FILE;
    for (int i = 0; i < 2 && rc == NO_FILE; i++) {
        snprintf(url, sizeof url, SITE "/ebooks/%d.%s", b->id, kinds[i]);
        rc = fetch(url, part, what);
    }
    if (rc) return rc;
    if (!is_epub(part)) { unlink(part); return NOT_RIGHT; }
    int f = open(part, O_RDONLY);
    if (f >= 0) { fsync(f); close(f); }
    if (rename(part, path)) { unlink(part); return DRIVE_FULL; }
    sync();
    b->owned = 1;
    queue_drop(b);
    return GOT;
}

/* Downloads what is queued, in order. A book with no EPUB is passed over and
 * stays. Anything else that goes wrong would go wrong for the next one too,
 * so it stops there, and the rest stay for another time. */
static int get_queue(int *got, int *none) {
    int ids[QUEUE_MAX], n = 0, rc = GOT, asked = 0;
    *got = *none = 0;
    for (int i = 0; i < nqueue; i++) if (cat_find(queue[i])) ids[n++] = queue[i];
    for (int i = 0; i < n; i++) {
        book *b = cat_find(ids[i]);
        char what[40];
        if (b->owned) { queue_drop(b); continue; }
        if (asked++) { /* Gutenberg asks for two seconds between files */
            if (headless) sleep(2);
            else {
                event e = WAIT(2000);
                if (e.type == EV_POWER) sleep_after = 1;
                if (e.type == EV_POWER || e.type == EV_TAP) return STOPPED;
            }
        }
        snprintf(what, sizeof what, "Book %d of %d", i + 1, n);
        rc = get_book(b, what);
        if (rc == NO_FILE) { (*none)++; rc = GOT; continue; }
        if (rc) return rc;
        (*got)++;
    }
    return rc;
}

/* ---- settings ---------------------------------------------------------------------- */

static void load_settings(void) {
    char l[FOLDER_LEN + 20];
    FILE *f = fopen(CONF, "r");
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        if (!strncmp(l, "language ", 9) && strlen(l + 9) < sizeof lang_now) snprintf(lang_now, sizeof lang_now, "%s", strcmp(l + 9, "all") ? l + 9 : "");
        if (!strncmp(l, "folder ", 7) && folder_ok(l + 7)) snprintf(folder, sizeof folder, "%s", l + 7);
    }
    if (f) fclose(f);
}
static int save_settings(void) {
    make_folder(HOME_DIR);
    FILE *f = save_begin(CONF);
    if (!f) return -1;
    fprintf(f, "language %s\nfolder %s\n", lang_now[0] ? lang_now : "all", folder);
    return save_end(f, CONF, 1);
}

static const char *lang_name(const char *code) {
    static const char *const known[][2] = {
        {"", "All languages"}, {"en", "English"}, {"fr", "French"}, {"fi", "Finnish"}, {"de", "German"}, {"nl", "Dutch"}, {"it", "Italian"}, {"es", "Spanish"},
        {"pt", "Portuguese"}, {"hu", "Hungarian"}, {"zh", "Chinese"}, {"sv", "Swedish"}, {"el", "Greek"}, {"eo", "Esperanto"}, {"la", "Latin"}, {"ca", "Catalan"},
        {"da", "Danish"}, {"tl", "Tagalog"}, {"pl", "Polish"}, {"no", "Norwegian"}, {"ja", "Japanese"}, {"fy", "Frisian"}, {"cy", "Welsh"}, {"cs", "Czech"},
        {"ru", "Russian"}, {"is", "Icelandic"}, {"ga", "Irish"}, {"af", "Afrikaans"}, {"grc", "Ancient Greek"}, {"enm", "Middle English"}, {"ang", "Old English"},
        {"he", "Hebrew"}, {"bg", "Bulgarian"}, {"ro", "Romanian"}, {"sr", "Serbian"}, {"fur", "Friulian"}, {"nah", "Nahuatl"}, {"ilo", "Iloko"}, {"ceb", "Cebuano"},
        {"gl", "Galician"}, {"mi", "Maori"}, {"br", "Breton"}, {"sco", "Scots"}, {"te", "Telugu"}, {"sa", "Sanskrit"}, {"oc", "Occitan"}, {"yi", "Yiddish"},
    };
    for (unsigned i = 0; i < sizeof known / sizeof *known; i++) if (!strcmp(known[i][0], code)) return known[i][1];
    return code;
}

/* ---- pages -------------------------------------------------------------------------- */

enum { HOME, LIST, BOOK, LANGS, JUMP, FOLDERS };
enum { DO_BACK, DO_SEARCH, DO_SORT, DO_PREV, DO_NEXT, DO_JUMP, DO_ROW, DO_SHELF, DO_START, DO_NEWEST, DO_MINE, DO_LANGS, DO_LANG, DO_UPDATE, DO_LETTER, DO_DOWNLOAD, DO_MORE, DO_QUEUE, DO_QUEUED, DO_GET_ALL, DO_FOLDERS, DO_FOLDER, DO_NEW_FOLDER, DO_DELETE, DO_KEEP, DO_REALLY };

typedef struct {
    int asking; /* a BOOK page is asking whether to delete it */
    int kind, from, arg, sort, top; /* from and arg: see cat_list. arg is the book on a BOOK page */
    char words[120];
    int *rows, n;
} page;
#define DEPTH 24
static page pages[DEPTH];
static int at;
#define now (&pages[at])

/* What can be tapped on the page as drawn. */
typedef struct { rect r; int what, arg; } spot;
static spot spots[80];
static int nspots;
static void spot_add(rect r, int what, int arg) { if (nspots < 80) spots[nspots++] = (spot){r, what, arg}; }
static void button(rect r, const char *label, int filled, int what, int arg) { pill(r, label, filled); spot_add(r, what, arg); }

static void commas(int n, char *out, int size) {
    if (n >= 1000) snprintf(out, size, "%d,%03d", n / 1000, n % 1000);
    else snprintf(out, size, "%d", n);
}
static void nice_date(int d, char *out, int n) {
    static const char *const m[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int mo = d / 100 % 100;
    if (mo < 1 || mo > 12) snprintf(out, n, "%s", "");
    else snprintf(out, n, "%s %d, %d", m[mo - 1], d % 100, d / 10000);
}

typedef struct { font *f; int px, x, y, lh, max, lines, ink; const char *end; } wrap_at;
static void wrap_line(const char *s, int n, void *v) {
    wrap_at *c = v;
    if (c->lines >= c->max) return;
    char b[700];
    n = n < 690 ? n : 690;
    snprintf(b, sizeof b, "%.*s%s", n, s, c->lines == c->max - 1 && s + n + 1 < c->end ? "..." : "");
    text(c->f, c->px, c->x, c->y + c->lines++ * c->lh, b, (unsigned char)c->ink);
}
/* Word-wrapped text, at most max lines. Returns the y below it. */
static int wrapped(font *f, int px, int y, int lh, int max, const char *t, int ink) {
    wrap_at c = {f, px, MARGIN, y, lh, max, 0, ink, t + strlen(t)};
    if (max > 0) text_wrap(f, px, t, W - 2 * MARGIN - 20, wrap_line, &c);
    return y + c.lines * lh;
}

static void search_box(int y, const char *words, const char *hint) {
    rect r = {MARGIN, y, W - 2 * MARGIN, 104};
    char fit[200];
    rrect_fill(r.x, r.y, r.w, r.h, 24, 0xF0);
    rrect_line(r.x + 1.5f, r.y + 1.5f, r.w - 3, r.h - 3, 23, 3, BLACK);
    icon_search(r.x + 58, r.y + r.h / 2.0f, 64);
    text_fit(&f_ui, 38, words[0] ? words : hint, r.w - 150, fit, sizeof fit);
    text(&f_ui, 38, r.x + 112, r.y + 30, fit, words[0] ? BLACK : 0x60);
    spot_add(r, DO_SEARCH, 0);
}

static void header_fit(const char *title) {
    char fit[200];
    text_fit(&f_serif_bold, 76, title, W - back_btn.x - 110 - MARGIN, fit, sizeof fit);
    header(fit);
    spot_add(back_btn, DO_BACK, 0);
}

static const char *list_name(const page *p, char *out, int n) {
    if (p->from == FROM_STARTERS) snprintf(out, n, "Good places to start");
    else if (p->from == FROM_MINE) snprintf(out, n, "My books");
    else if (p->from == FROM_QUEUE) snprintf(out, n, "Queue");
    else if (p->from == FROM_SHELF) snprintf(out, n, "%s", shelves[p->arg].name);
    else if (p->from == FROM_AUTHOR) { char who[300]; people(&books[p->arg], 0, who, sizeof who); who[strcspn(who, ",")] = 0; snprintf(out, n, "%s", who); }
    else snprintf(out, n, "%s", p->words[0] ? "Search" : "Newest");
    return out;
}

#define FOOT_Y (H - 116)
static void footer(int top, int per, int n, int jump) {
    char a[20], b[20], s[60];
    if (top > 0) button((rect){MARGIN, FOOT_Y, 250, 88}, "Previous", 0, DO_PREV, 0);
    if (top + per < n) button((rect){W - MARGIN - 250, FOOT_Y, 250, 88}, "Next", 0, DO_NEXT, 0);
    if (n <= per) return;
    commas((top + per - 1) / per + 1, a, sizeof a);
    commas((top + per - 1) / per + 1 + (n - top - 1) / per, b, sizeof b);
    snprintf(s, sizeof s, "%s of %s", a, b);
    if (jump) button((rect){W / 2 - 180, FOOT_Y, 360, 88}, s, 0, DO_JUMP, 0);
    else text_center(&f_ui, 32, W / 2, FOOT_Y + 26, s, 0x40);
}

#define GRID_Y 516
#define GRID_H 88
static int grid_rows(void) { return (FOOT_Y - 12 - GRID_Y) / GRID_H; }

static void draw_home(void) {
    header_fit("Free Books");
    char s[120], a[20];
    if (!nbooks) {
        int y = wrapped(&f_serif_bold, 52, 230, 62, 3, "Thousands of free books from Project Gutenberg", BLACK) + 30;
        y = wrapped(&f_ui, 36, y, 50, 9, "First, get the catalog. It's about 6 MB, and after that you can browse and search without Wi-Fi. Only downloading a book needs it.", 0x20) + 50;
        button((rect){MARGIN, y, 480, 104}, "Get the catalog", 1, DO_UPDATE, 0);
        wrapped(&f_ui, 28, H - 190, 40, 3, "This app is not affiliated with Project Gutenberg. Their books are in the public domain in the USA. Elsewhere, check your local law.", 0x60);
        return;
    }
    button((rect){W - MARGIN - 330, 38, 330, 84}, lang_name(lang_now), 0, DO_LANGS, 0);
    search_box(182, "", "Search title, author or subject");
    int w = (W - 2 * MARGIN - 48) / 4, q = queue_count();
    if (q) snprintf(s, sizeof s, "Queue: %d", q);
    else snprintf(s, sizeof s, "Queue");
    button((rect){MARGIN, 314, w, 90}, "Start here", 0, DO_START, 0);
    button((rect){MARGIN + w + 16, 314, w, 90}, "Newest", 0, DO_NEWEST, 0);
    button((rect){MARGIN + 2 * (w + 16), 314, w, 90}, s, q > 0, DO_QUEUED, 0);
    button((rect){MARGIN + 3 * (w + 16), 314, w, 90}, "My books", 0, DO_MINE, 0);
    text(&f_ui_bold, 32, MARGIN, 446, "Shelves", 0x30);
    /* how old the catalog is, and a way to a new one */
    struct stat sb;
    char date[40] = "";
    if (!stat(INDEX, &sb)) { struct tm *t = localtime(&sb.st_mtime); if (t) nice_date((t->tm_year + 1900) * 10000 + (t->tm_mon + 1) * 100 + t->tm_mday, date, sizeof date); }
    snprintf(s, sizeof s, "Catalog from %s", date);
    rect up = {W - MARGIN - 220, 428, 220, 72};
    button(up, "Update", 0, DO_UPDATE, 0);
    text_right(&f_ui, 28, up.x - 20, 448, s, 0x50);
    int per = grid_rows() * 2, cw = (W - 2 * MARGIN - 40) / 2;
    for (int i = now->top; i < nshelves && i < now->top + per; i++) {
        int k = i - now->top, x = MARGIN + k % 2 * (cw + 40), y = GRID_Y + k / 2 * GRID_H;
        char fit[120];
        commas(shelves[i].n, a, sizeof a);
        text_fit(&f_serif_bold, 36, shelves[i].name, cw - text_width(&f_ui, 26, a) - 24, fit, sizeof fit);
        text(&f_serif_bold, 36, x, y + 20, fit, BLACK);
        text_right(&f_ui, 26, x + cw, y + 30, a, 0x50);
        fill(x, y + GRID_H - 2, cw, 1, 0xA0);
        spot_add((rect){x - 8, y, cw + 16, GRID_H - 4}, DO_SHELF, i);
    }
    footer(now->top, per, nshelves, 0);
}

#define ROWS_Y 398
#define ROW_H 114
static int per_list(void) { return (FOOT_Y - 6 - ROWS_Y) / ROW_H; }

static void draw_list(void) {
    static const char *const sorts[] = {"Classics first", "By title", "By author", "Newest first"};
    page *p = now;
    char name[300], s[400], fit[400], a[20];
    header_fit(list_name(p, name, sizeof name));
    if (p->from == FROM_MINE) snprintf(s, sizeof s, "Search your books");
    else snprintf(s, sizeof s, "Search in %s", name);
    int fixed = p->from == FROM_STARTERS || p->from == FROM_QUEUE;
    if (!fixed) search_box(172, p->words, p->from == FROM_ALL ? "Search title, author or subject" : s);
    else if (p->from == FROM_QUEUE) {
        if (p->n) button((rect){MARGIN, 176, W - 2 * MARGIN, 104}, p->n == 1 ? "Download it now" : "Download them all", 1, DO_GET_ALL, 0);
    } else wrapped(&f_ui, 34, 190, 46, 3, "Well-known books people keep coming back to. A nice cure for scrolling through 60,000 titles.", 0x30);
    if (p->from == FROM_MINE) button((rect){W - MARGIN - 330, 38, 330, 84}, "Save folder", 0, DO_FOLDERS, 0);
    commas(p->n, a, sizeof a);
    snprintf(s, sizeof s, "%s %s", a, p->n == 1 ? "book" : "books");
    text(&f_ui_bold, 32, MARGIN, 320, s, 0x30);
    if (!fixed && p->n > 1) button((rect){W - MARGIN - 380, 300, 380, 80}, p->sort == SORT_BEST && p->words[0] ? "Best match" : sorts[p->sort], 0, DO_SORT, 0);
    if (!p->n) {
        const char *say = p->words[0] ? "Nothing matched. Try fewer words, or part of one, such as \"dosto\"."
            : p->from == FROM_MINE ? "Books you download show up here."
            : p->from == FROM_QUEUE ? "Tap Queue for later on any book, with or without Wi-Fi, then download them all from here." : "Nothing here in this language.";
        int y = wrapped(&f_serif, 42, 440, 54, 4, say, 0x20) + 20;
        if (lang_now[0] && p->from != FROM_MINE && p->from != FROM_QUEUE) { snprintf(s, sizeof s, "Only showing books in %s. Change that on the first page.", lang_name(lang_now)); wrapped(&f_ui, 30, y, 42, 2, s, 0x50); }
    }
    int per = per_list();
    for (int i = p->top; i < p->n && i < p->top + per; i++) {
        const book *b = &books[p->rows[i]];
        int y = ROWS_Y + (i - p->top) * ROW_H, w = W - 2 * MARGIN;
        char who[300], right[60] = "";
        if (b->owned && p->from != FROM_MINE) snprintf(right, sizeof right, "on this Kindle");
        else if (b->queued && p->from != FROM_QUEUE) snprintf(right, sizeof right, "queued");
        else if (p->sort == SORT_NEWEST) nice_date(b->date, right, sizeof right);
        int rw = right[0] ? text_width(&f_ui_bold, 26, right) + 24 : 0;
        text_fit(&f_serif_bold, 40, b->title, w, fit, sizeof fit);
        text(&f_serif_bold, 40, MARGIN, y + 12, fit, BLACK);
        people(b, 0, who, sizeof who);
        text_fit(&f_ui, 27, who[0] ? who : "Author not given", w - rw, fit, sizeof fit);
        text(&f_ui, 27, MARGIN, y + 66, fit, 0x40);
        if (right[0]) text_right(&f_ui_bold, 26, W - MARGIN, y + 66, right, 0x40);
        fill(MARGIN, y + ROW_H - 2, w, 1, 0xA0);
        spot_add((rect){MARGIN - 16, y, w + 32, ROW_H - 4}, DO_ROW, p->rows[i]);
    }
    footer(p->top, per, p->n, p->sort == SORT_TITLE || p->sort == SORT_AUTHOR);
}

static int has_author(const book *b) {
    static const char *const nobody[] = {"Various", "Unknown", "Anonymous"};
    for (int i = 0; i < 3; i++) if (!strncmp(b->author, nobody[i], strlen(nobody[i]))) return 0;
    return b->author[0] != 0;
}

static void draw_book(void) {
    const book *b = &books[now->arg];
    char s[700], d[40];
    header_fit("Free Books");
    int y = wrapped(&f_serif_bold, 58, 186, 66, 5, b->title, BLACK) + 16;
    people(b, 0, s, sizeof s);
    if (s[0]) y = wrapped(&f_ui, 36, y, 48, 3, s, 0x20);
    people(b, 1, s, sizeof s);
    if (s[0]) y = wrapped(&f_ui, 28, y + 6, 40, 2, s, 0x50);
    y += 20;
    fill(MARGIN, y, W - 2 * MARGIN, 2, 0xA0);
    y += 24;
    int l = 0;
    for (const char *c = b->lang; *c && l < 200; c += strcspn(c, ";"), c += strspn(c, "; ")) {
        char code[8];
        snprintf(code, sizeof code, "%.*s", (int)strcspn(c, "; "), c);
        l += snprintf(s + l, sizeof s - l, "%s%s", l ? ", " : "", lang_name(code));
    }
    nice_date(b->date, d, sizeof d);
    snprintf(s + l, sizeof s - l, "%s%s%s.  Gutenberg number %d.", l ? ".  " : "", d[0] ? "Added " : "", d, b->id);
    y = wrapped(&f_ui, 28, y, 40, 2, s, 0x40) + 26;
    l = 0;
    s[0] = 0;
    for (const char *c = b->shelves; *c && l < 500; c++) l += snprintf(s + l, sizeof s - l, "%s%s", l ? ", " : "", shelves[*c - SHELF_CHAR].name);
    if (l) {
        text(&f_ui_bold, 28, MARGIN, y, "Shelves", 0x30);
        y = wrapped(&f_serif, 36, y + 40, 44, 4, s, BLACK) + 22;
    }
    int room = (H - 330 - y - 40) / 44;
    if (b->subjects[0] && room > 0) {
        char subj[1000];
        int k = 0;
        for (const char *c = b->subjects; *c && k < (int)sizeof subj - 4; c++) { /* "Dogs -- Fiction" reads better with one dash */
            if (!strncmp(c, " -- ", 4)) { subj[k++] = ':'; c += 2; continue; }
            subj[k++] = *c;
        }
        subj[k] = 0;
        cat_tidy(subj, 0);
        text(&f_ui_bold, 28, MARGIN, y, "About", 0x30);
        wrapped(&f_serif, 36, y + 40, 44, room, subj, BLACK);
    }
    if (now->asking) wrapped(&f_ui_bold, 34, H - 270, 46, 2, "Delete this book, with your place, highlights and notes in it?", BLACK);
    else if (has_author(b)) {
        page a = {.from = FROM_AUTHOR, .arg = now->arg};
        char who[300];
        snprintf(s, sizeof s, "More by %s", list_name(&a, who, sizeof who));
        button((rect){MARGIN, H - 280, W - 2 * MARGIN, 100}, s, 0, DO_MORE, 0);
    }
    int half = (W - 2 * MARGIN - 24) / 2;
    if (now->asking) { /* Keep it is where Delete was, so a double tap is harmless */
        button((rect){MARGIN, H - 152, half, 108}, "Delete it", 1, DO_REALLY, 0);
        button((rect){MARGIN + half + 24, H - 152, half, 108}, "Keep it", 0, DO_KEEP, 0);
    } else if (b->owned) {
        text(&f_ui_bold, 34, MARGIN, H - 140, "Downloaded.", 0x20);
        text(&f_ui, 34, MARGIN, H - 96, "Open it in Books.", 0x20);
        button((rect){MARGIN + half + 24, H - 152, half, 108}, "Delete", 0, DO_DELETE, 0);
    }
    else {
        button((rect){MARGIN, H - 152, half, 108}, "Download", 1, DO_DOWNLOAD, 0);
        button((rect){MARGIN + half + 24, H - 152, half, 108}, b->queued ? "Take off the queue" : "Queue for later", 0, DO_QUEUE, 0);
    }
}

static void draw_langs(void) {
    header_fit("Language");
    text(&f_ui, 34, MARGIN, 190, "Which books to show", 0x40);
    int cw = (W - 2 * MARGIN - 40) / 2, rows = (H - 270 - 40) / 104;
    for (int i = 0; i < rows * 2 && i <= nlangs; i++) { /* the first is every language */
        const char *code = i ? langs[i - 1].code : "";
        char a[20], s[80];
        commas(i ? langs[i - 1].n : nbooks, a, sizeof a);
        snprintf(s, sizeof s, "%s  %s", lang_name(code), a);
        button((rect){MARGIN + i % 2 * (cw + 40), 262 + i / 2 * 104, cw, 88}, s, !strcmp(code, lang_now), DO_LANG, i);
    }
}

/* The folders in documents that Books looks in, for the picker. */
#define FOLDERS_MAX 300
static char folders[FOLDERS_MAX][FOLDER_LEN];
static int nfolders;
static int folder_cmp(const void *a, const void *b) { return strcasecmp(a, b); }
static void folders_scan(const char *in, int depth) {
    char p[700], f[600];
    snprintf(p, sizeof p, DOCS "%s%s", *in ? "/" : "", in);
    DIR *d = opendir(p);
    struct dirent *de;
    while (d && nfolders < FOLDERS_MAX && (de = readdir(d))) {
        struct stat st;
        snprintf(f, sizeof f, "%s%s%s", in, *in ? "/" : "", de->d_name);
        if (!folder_ok(f)) continue;
        snprintf(p, sizeof p, DOCS "/%s", f);
        if (lstat(p, &st) || !S_ISDIR(st.st_mode)) continue;
        snprintf(folders[nfolders++], FOLDER_LEN, "%s", f);
        if (depth < 1) folders_scan(f, depth + 1);
    }
    if (d) closedir(d);
}
static void folders_find(void) {
    int have = 0;
    nfolders = 1;
    folders[0][0] = 0; /* documents itself, which sorts first */
    folders_scan("", 0);
    for (int i = 0; i < nfolders; i++) have |= !strcasecmp(folders[i], FOLDER);
    if (!have && nfolders < FOLDERS_MAX) snprintf(folders[nfolders++], FOLDER_LEN, FOLDER);
    qsort(folders, nfolders, sizeof *folders, folder_cmp);
}
static void folder_label(const char *f, char *out, int n) {
    const char *slash = strchr(f, '/');
    if (!*f) snprintf(out, n, "documents");
    else if (slash) snprintf(out, n, "%.*s  >  %s", (int)(slash - f), f, slash + 1);
    else snprintf(out, n, "%s", f);
}

static void draw_folders(void) {
    int per = per_list(), w = W - 2 * MARGIN;
    char s[400], fit[400];
    header_fit("Save folder");
    button((rect){W - MARGIN - 330, 38, 330, 84}, "New folder", 0, DO_NEW_FOLDER, 0);
    wrapped(&f_ui, 34, 186, 46, 3, "Pick where new downloads go. Books you already have stay where they are.", 0x30);
    text(&f_ui_bold, 32, MARGIN, 320, "Folders in documents", 0x30);
    for (int i = now->top; i < nfolders && i < now->top + per; i++) {
        int y = ROWS_Y + (i - now->top) * ROW_H, on = !strcasecmp(folders[i], folder);
        folder_label(folders[i], s, sizeof s);
        text_fit(&f_serif_bold, 42, s, w - (on ? 240 : 0), fit, sizeof fit);
        text(&f_serif_bold, 42, MARGIN, y + 32, fit, BLACK);
        if (on) text_right(&f_ui_bold, 28, W - MARGIN, y + 40, "saving here", 0x30);
        fill(MARGIN, y + ROW_H - 2, w, 1, 0xA0);
        spot_add((rect){MARGIN - 16, y, w + 32, ROW_H - 4}, DO_FOLDER, i);
    }
    footer(now->top, per, nfolders, 0);
}

static void draw_jump(void) {
    header_fit("Jump to");
    int w = (W - 2 * MARGIN - 4 * 24) / 5;
    for (int i = 0; i < 27; i++) {
        char s[4] = {i ? (char)('A' + i - 1) : '0', 0};
        if (!i) snprintf(s, sizeof s, "%s", "0-9");
        rect r = {MARGIN + i % 5 * (w + 24), 210 + i / 5 * 190, w, 160};
        rrect_line(r.x + 1.5f, r.y + 1.5f, r.w - 3, r.h - 3, 26, 3, BLACK);
        text_center(&f_serif_bold, 72, r.x + r.w / 2, r.y + 36, s, BLACK);
        spot_add(r, DO_LETTER, i ? 'a' + i - 1 : '0');
    }
}

static void draw(void) {
    nspots = 0;
    if (now->kind == HOME) draw_home();
    else if (now->kind == LIST) draw_list();
    else if (now->kind == BOOK) draw_book();
    else if (now->kind == LANGS) draw_langs();
    else if (now->kind == FOLDERS) draw_folders();
    else draw_jump();
    flip();
}

/* ---- moving between them ------------------------------------------------------------ */

static void fill_list(page *p) {
    free(p->rows);
    if (p->from == FROM_QUEUE) {
        p->n = 0;
        if ((p->rows = malloc(sizeof *p->rows * (nqueue + 1))))
            for (int i = 0; i < nqueue; i++) { book *b = cat_find(queue[i]); if (b) p->rows[p->n++] = (int)(b - books); }
    } else p->n = cat_list(p->from, p->arg, p->words, p->sort, &p->rows);
    if (p->top >= p->n) p->top = 0;
}

static void page_push(page p) {
    if (at == DEPTH - 1) { /* forget the oldest after the first page */
        free(pages[1].rows);
        memmove(&pages[1], &pages[2], sizeof *pages * (DEPTH - 2));
        at--;
    }
    pages[++at] = p;
    if (p.kind == LIST) fill_list(now);
}
static void page_pop(void) {
    free(now->rows);
    memset(now, 0, sizeof *now);
    at--;
}

static void tell(int rc) {
    if (rc == STOPPED) return;
    toast(why(rc));
    PAUSE(2);
}

/* Books does the reading. This only puts the file where it looks. */
static void download(book *b) {
    char path[700];
    if (b->owned && look(DOCS, 0, b, path, sizeof path)) return;
    b->owned = 0;
    int rc = get_book(b, "Downloading");
    if (rc == NO_WIFI && !queue_add(b)) { toast("No answer, so it's in your queue."); PAUSE(2); }
    else if (rc) tell(rc);
}

static void download_all(void) {
    int got, none;
    char s[100];
    int rc = get_queue(&got, &none);
    fill_list(now);
    if (rc && !got) { tell(rc); return; }
    if (rc) snprintf(s, sizeof s, "Got %d. The rest are still queued.", got);
    else if (none) snprintf(s, sizeof s, "Got %d. %d had no EPUB.", got, none);
    else snprintf(s, sizeof s, got == 1 ? "Got it. It's in My books." : "Got all %d. They're in My books.", got);
    toast(s);
    PAUSE(2);
}

static void search(void) {
    char words[120], q[160];
    int in_list = now->kind == LIST;
    snprintf(words, sizeof words, "%s", in_list ? now->words : "");
    if (!ASK("Free Books", "Title, author or subject", words, sizeof words, 0)) return;
    fold(words, q, sizeof q);
    if (in_list) {
        if (!q[0] && now->from == FROM_ALL && now->words[0]) { page_pop(); return; } /* cleared a search from the first page */
        snprintf(now->words, sizeof now->words, "%s", q[0] ? words : "");
        if (q[0]) now->sort = SORT_BEST;
        now->top = 0;
        fill_list(now);
        return;
    }
    if (!q[0]) return;
    page p = {.kind = LIST, .from = FROM_ALL};
    snprintf(p.words, sizeof p.words, "%s", words);
    page_push(p);
}

/* Saves new books in f from now on. */
static void folder_choose(const char *f) {
    char was[FOLDER_LEN], path[700], s[300], label[200];
    snprintf(was, sizeof was, "%s", folder);
    if (!folder_ok(f) || folder_make(f, path, sizeof path)) { tell(NO_FOLDER); return; }
    snprintf(folder, sizeof folder, "%s", f);
    if (save_settings()) { snprintf(folder, sizeof folder, "%s", was); tell(DRIVE_FULL); return; }
    page_pop();
    folder_label(folder, label, sizeof label);
    snprintf(s, sizeof s, "Saving to %s", label);
    toast(s);
    PAUSE(1);
}

static void folder_new(void) {
    char typed[60] = "", name[60];
    int k = 0;
    if (!ASK("New folder", "Name, inside documents", typed, sizeof typed, 0)) return;
    for (const char *c = typed; *c; c++) { /* without what a FAT drive forbids */
        int no = (unsigned char)*c <= ' ' || strchr("\"*/:<>?\\|", *c) != 0;
        if (!no && (k || *c != '.')) name[k++] = *c;
        else if (no && k && name[k - 1] != ' ') name[k++] = ' ';
    }
    while (k && (name[k - 1] == ' ' || name[k - 1] == '.')) k--;
    name[k] = 0;
    if (k) folder_choose(name);
}

static void open_catalog(void) {
    if (cat_load(INDEX)) return;
    find_owned();
    queue_load();
}

/* Does what was tapped. 1 to leave the app. */
static int act(int what, int arg) {
    int per = now->kind == HOME ? grid_rows() * 2 : per_list();
    switch (what) {
    case DO_BACK:
        if (!at) return 1;
        page_pop();
        if (now->kind == LIST && (now->from == FROM_MINE || now->from == FROM_QUEUE)) fill_list(now);
        break;
    case DO_SEARCH: search(); break;
    case DO_SORT: now->sort = (now->sort + 1) % SORTS; now->top = 0; fill_list(now); break;
    case DO_PREV: now->top = now->top > per ? now->top - per : 0; break;
    case DO_NEXT: now->top += per; break;
    case DO_JUMP: page_push((page){.kind = JUMP}); break;
    case DO_LETTER: page_pop(); now->top = cat_jump(now->rows, now->n, now->sort, (char)arg); break;
    case DO_ROW: find_owned(); page_push((page){.kind = BOOK, .arg = arg}); break;
    case DO_SHELF: page_push((page){.kind = LIST, .from = FROM_SHELF, .arg = arg}); break;
    case DO_START: page_push((page){.kind = LIST, .from = FROM_STARTERS}); break;
    case DO_NEWEST: page_push((page){.kind = LIST, .from = FROM_ALL, .sort = SORT_NEWEST}); break;
    case DO_MINE: find_owned(); page_push((page){.kind = LIST, .from = FROM_MINE, .sort = SORT_TITLE}); break;
    case DO_MORE: page_push((page){.kind = LIST, .from = FROM_AUTHOR, .arg = now->arg}); break;
    case DO_LANGS: page_push((page){.kind = LANGS}); break;
    case DO_LANG: snprintf(lang_now, sizeof lang_now, "%s", arg ? langs[arg - 1].code : ""); save_settings(); cat_count(); page_pop(); break;
    case DO_QUEUED: page_push((page){.kind = LIST, .from = FROM_QUEUE}); break;
    case DO_QUEUE:
        if (books[now->arg].queued) queue_drop(&books[now->arg]);
        else if (queue_add(&books[now->arg])) { toast(nqueue == QUEUE_MAX ? "The queue is full." : "Could not save the queue."); PAUSE(2); }
        break;
    case DO_FOLDERS: folders_find(); page_push((page){.kind = FOLDERS}); break;
    case DO_FOLDER: { char f[FOLDER_LEN]; snprintf(f, sizeof f, "%s", folders[arg]); folder_choose(f); break; }
    case DO_NEW_FOLDER: folder_new(); break;
    case DO_DELETE: now->asking = 1; break;
    case DO_KEEP: now->asking = 0; break;
    case DO_REALLY:
        now->asking = 0;
        if (delete_book(&books[now->arg])) { toast("Could not delete it."); PAUSE(2); }
        break;
    case DO_GET_ALL: download_all(); break;
    case DO_DOWNLOAD: download(&books[now->arg]); break;
    case DO_UPDATE: { /* only on the first page, so no list points into the old catalog */
        int rc = update_catalog();
        if (rc) tell(rc);
        else { now->top = 0; open_catalog(); }
        break;
    }
    }
    return 0;
}

static int app_event(event e) {
    if (e.type == EV_POWER) { press_off(); sleep_now(); return 0; }
    if (e.type != EV_DOWN && e.type != EV_TAP) return 0;
    const spot *s = 0;
    for (int i = 0; i < nspots && !s; i++) if (hit(spots[i].r, e.x, e.y)) s = &spots[i];
    if (e.type == EV_DOWN) { if (s) press_on(s->r); return 0; }
    if (!s) { press_off(); return 0; }
    press_forget();
    if (act(s->what, s->arg)) return 1;
    draw();
    if (sleep_after) { sleep_after = 0; sleep_now(); }
    return 0;
}

static void app_start(void) {
    load_settings();
    if (access(INDEX, F_OK) == 0) toast("Opening the catalog...");
    open_catalog();
    draw();
}

/* ---- over SSH ---------------------------------------------------------------------- */

static int command(int argc, char **argv) {
    int rc = 0;
    headless = 1;
    load_settings();
    if (!strcmp(argv[1], "--update")) {
        if ((rc = update_catalog())) { fprintf(stderr, "%s\n", why(rc)); return 1; }
    }
    open_catalog();
    if (!nbooks) { fprintf(stderr, "No catalog yet. Run freebooks --update\n"); return 1; }
    if (!strcmp(argv[1], "--get") && argc > 2) {
        book *b = cat_find(atoi(argv[2]));
        if (!b) { fprintf(stderr, "No book has that number.\n"); return 1; }
        char path[700];
        if (!b->owned && (rc = get_book(b, ""))) { fprintf(stderr, "%s\n", why(rc)); return 1; }
        if (look(DOCS, 0, b, path, sizeof path)) puts(path);
        return 0;
    }
    if (!strcmp(argv[1], "--queue")) {
        int got, none;
        rc = get_queue(&got, &none);
        printf("%d downloaded, %d with no EPUB, %d still queued\n", got, none, queue_count());
        if (rc) fprintf(stderr, "%s\n", why(rc));
        return rc != 0;
    }
    printf("%d books, %d shelves, %d languages, showing %s\n", nbooks, nshelves, nlangs, lang_name(lang_now));
    if (!strcmp(argv[1], "--check") && argc > 2) {
        int *r, n = cat_list(FROM_ALL, 0, argv[2], SORT_BEST, &r);
        printf("%d found\n", n);
        for (int i = 0; i < n && i < 10; i++) { char who[300]; people(&books[r[i]], 0, who, sizeof who); printf("%6d  %s | %s%s\n", books[r[i]].id, books[r[i]].title, who, books[r[i]].owned ? " | on this Kindle" : ""); }
        free(r);
    }
    return 0;
}

#ifndef NO_MAIN
int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    if (argc > 1) return command(argc, argv);
    if (fb_open() || fonts_load()) return 1;
    input_open();
    app_start();
    while (!app_event(WAIT(-1))) {}
    return 0;
}
#endif
