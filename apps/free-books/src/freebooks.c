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
#endif
#define INDEX HOME_DIR "/catalog.txt"
#define ZIPPED HOME_DIR "/catalog.csv.gz"
#define CONF HOME_DIR "/settings.txt"
#define QUEUE HOME_DIR "/queue.txt"
#define FOLDER "Free Books" /* inside documents, until another is chosen */
#define SITE "https://www.gutenberg.org"
#define AGENT "inkwell-free-books/1.0.2 (+https://github.com/MitchellHayes/inkwell-apps)"

/* ---- downloading -------------------------------------------------------------- */

enum { GOT = 0, STOPPED = -1, NO_FILE = -2, BUSY = -3, NO_WIFI = -4, NOT_SAFE = -5, DRIVE_FULL = -6, NOT_RIGHT = -7, NO_FOLDER = -8, IN_THE_WAY = -9 };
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
    case IN_THE_WAY: return "That file is already there.";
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

#define COPIES_MAX 50
static char copies[COPIES_MAX][700];
static int ncopies;

/* Looks through documents for books this app saved, wherever they have been
 * moved. With b set, puts the path of that one in path and returns 1, or
 * with no path, adds every copy of it to copies. */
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
            if (b && b->id != id) continue;
            if (b && path) { snprintf(path, n, "%s", p); found = 1; }
            else if (b) { if (ncopies < COPIES_MAX) snprintf(copies[ncopies++], sizeof *copies, "%s", p); }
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

static int copy_cmp(const void *a, const void *b) { return strcmp(a, b); }
/* Every file with b's number, which may be copies the owner made. */
static int find_copies(const book *b) {
    ncopies = 0;
    look(DOCS, 0, b, 0, 0);
    qsort(copies, ncopies, sizeof *copies, copy_cmp);
    return ncopies;
}

/* What Inkwell's Books keeps about the file at path is in files named with a
 * hash of it (state_path and delete_book in its source). */
static void kept_path(const char *path, const char *ext, char *out, int n) {
    uint32_t h = 2166136261u;
    for (const char *c = path; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u;
    snprintf(out, n, READER_DIR "/%08lx%s", (unsigned long)h, ext);
}

/* Says what the reader would lose with the file at path, such as
 * "page 42 of 600, 3 highlights", or in full, "your place (page 42 of 600), 3
 * highlights and their notes". Returns 0, and "", when that is nothing. */
static int kept_in(const char *path, int full, char *out, int n) {
    char p[800], l[2048];
    int page = 0, pages = 0, marks = 0, lights = 0, noted = 0, k = 0, v;
    out[0] = 0;
    kept_path(path, ".txt", p, sizeof p);
    FILE *f = fopen(p, "r");
    while (f && fgets(l, sizeof l, f)) {
        if (sscanf(l, "page %d", &v) == 1) page = v; /* counted from 0 */
        else if (sscanf(l, "pages %d", &v) == 1) pages = v;
        else if (!strncmp(l, "mark ", 5)) marks++;
    }
    if (f) fclose(f);
    kept_path(path, ".notes", p, sizeof p);
    int notes = access(p, F_OK) == 0;
    if ((f = fopen(p, "r"))) {
        while (fgets(l, sizeof l, f)) { /* h, place, time, text and note, split by tabs */
            if (strncmp(l, "h\t", 2)) continue;
            const char *c = l;
            for (int i = 0; i < 4 && c; i++) if ((c = strchr(c, '\t'))) c++;
            lights++;
            noted += c && *c && *c != '\n';
        }
        fclose(f);
    }
    kept_path(path, ".finished", p, sizeof p);
    if (access(p, F_OK) == 0) k += snprintf(out + k, n - k, full ? "your finished mark" : "finished");
    if (page > 0) {
        char of[20] = "";
        if (pages > page) snprintf(of, sizeof of, " of %d", pages);
        k += snprintf(out + k, n - k, full ? "%syour place (page %d%s)" : "%spage %d%s", k ? ", " : "", page + 1, of);
    }
    if (marks) k += snprintf(out + k, n - k, "%s%d bookmark%s", k ? ", " : "", marks, marks == 1 ? "" : "s");
    if (lights) k += snprintf(out + k, n - k, "%s%d highlight%s", k ? ", " : "", lights, lights == 1 ? "" : "s");
    else if (notes) k += snprintf(out + k, n - k, "%shighlights", k ? ", " : ""); /* there, but not as expected */
    if (full && (noted || (notes && !lights))) k += snprintf(out + k, n - k, lights == 1 ? " and its note" : " and their notes");
    return k > 0;
}

/* Deletes the one file at path, and what Books kept about it: the place,
 * highlights, notes and cover. Other copies of the book and their notes are
 * left alone. 0 when it is gone. */
static int delete_file(const char *path) {
    static const char *const kept[] = {".txt", ".meta", ".notes", ".cover", ".finished"};
    char p[800];
    int bad = unlink(path);
    if (!bad) {
        for (int k = 0; k < 5; k++) { kept_path(path, kept[k], p, sizeof p); unlink(p); }
        sync();
    }
    find_owned();
    return bad;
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

/* Moves a finished download to path, unless something is there already. A FAT
 * drive can't refuse that in one step, so this first makes an empty file,
 * which fails if the name is taken, and then replaces only that. */
static int put_new(const char *part, const char *path) {
    int f = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (f < 0) return errno == EEXIST ? IN_THE_WAY : DRIVE_FULL;
    close(f);
    if (!rename(part, path)) return GOT;
    unlink(path);
    return DRIVE_FULL;
}

/* The path b is saved at, in the folder chosen. With nth over 1 the name has
 * that number in it, before the (pg1342) that the app knows its books by. */
static int book_path(const book *b, int nth, char *path, int n) {
    char name[300], num[20] = "";
    if (folder_make(folder, path, n)) return NO_FOLDER;
    cat_file_name(b, name, sizeof name);
    int l = (int)strlen(path), stem = (int)(strrchr(name, '(') - name);
    if (nth > 1) snprintf(num, sizeof num, "%d ", nth);
    snprintf(path + l, n - l, "/%.*s%s%s", stem, name, num, name + stem);
    return 0;
}
/* The first such number that no file has, or 0. */
static int free_nth(const book *b) {
    char path[700];
    struct stat st;
    for (int i = 2; i < 100; i++) if (!book_path(b, i, path, sizeof path) && lstat(path, &st) && errno == ENOENT) return i;
    return 0;
}

static int get_book_as(book *b, const char *what, int nth) {
    char path[700], part[200], url[200];
    struct stat st;
    static const char *const kinds[] = {"epub.images", "epub.noimages"}; /* EPUB 2, which they make for e-readers */
    if (book_path(b, nth, path, sizeof path)) return NO_FOLDER;
    if (!lstat(path, &st)) return IN_THE_WAY;
    make_folder(HOME_DIR);
    snprintf(part, sizeof part, HOME_DIR "/pg%d.part", b->id); /* the same drive, so it can be renamed into place */
    int rc = NO_FILE;
    for (int i = 0; i < 2 && rc == NO_FILE; i++) {
        snprintf(url, sizeof url, SITE "/ebooks/%d.%s", b->id, kinds[i]);
        rc = fetch(url, part, what);
    }
    if (rc) return rc;
    if (!is_epub(part)) { unlink(part); return NOT_RIGHT; }
    int f = open(part, O_RDONLY);
    if (f >= 0) { fsync(f); close(f); }
    if ((rc = put_new(part, path))) { unlink(part); return rc; }
    sync();
    b->owned = 1;
    queue_drop(b);
    return GOT;
}

static int get_book(book *b, const char *what) { return get_book_as(b, what, 1); }

/* Downloads what is queued, in order. A book with no EPUB, or with a file
 * in its way, is passed over and stays. Anything else that goes wrong would
 * go wrong for the next one too, so it stops there, and the rest stay for
 * another time. */
static int get_queue(int *got, int *none, int *blocked) {
    int ids[QUEUE_MAX], n = 0, rc = GOT, asked = 0;
    *got = *none = *blocked = 0;
    find_owned();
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
        if (rc == NO_FILE || rc == IN_THE_WAY) { ++*(rc == NO_FILE ? none : blocked); rc = GOT; continue; }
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

enum { HOME, LIST, BOOK, LANGS, JUMP, FOLDERS, COPIES };
enum { DO_BACK, DO_SEARCH, DO_SORT, DO_PREV, DO_NEXT, DO_JUMP, DO_ROW, DO_SHELF, DO_START, DO_NEWEST, DO_MINE, DO_LANGS, DO_LANG, DO_UPDATE, DO_LETTER, DO_DOWNLOAD, DO_MORE, DO_QUEUE, DO_QUEUED, DO_GET_ALL, DO_FOLDERS, DO_FOLDER, DO_NEW_FOLDER, DO_DELETE, DO_KEEP, DO_REALLY, DO_COPY, DO_SAVE_AS };

typedef struct {
    int asking; /* a BOOK page is asking whether to delete it */
    int nth; /* or, when not 0, whether to save it with this number in its name */
    int kind, from, arg, sort, top; /* from and arg: see cat_list. arg is the book on a BOOK page */
    char words[120];
    int *rows, n;
} page;
#define DEPTH 24
static page pages[DEPTH];
static int at;
#define now (&pages[at])

static char doomed[700]; /* the file an asking page is about */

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
    int question = now->asking || now->nth;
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
    if (now->asking) { /* in place of the rest, so the whole path fits */
        const char *in = strstr(doomed, "/documents/") + 1, *name = strrchr(in, '/') + 1;
        char kept[200], t[700];
        y = wrapped(&f_ui_bold, 40, y + 20, 54, 1, ncopies > 1 ? "Delete this copy?" : "Delete this book?", BLACK) + 14;
        y = wrapped(&f_serif_bold, 36, y, 44, 4, name, BLACK) + 4;
        snprintf(t, sizeof t, "in %.*s", (int)(name - 1 - in), in);
        y = wrapped(&f_ui, 30, y, 40, 3, t, 0x40) + 24;
        if (kept_in(doomed, 1, kept, sizeof kept)) {
            snprintf(t, sizeof t, "You'll also lose: %s.", kept);
            wrapped(&f_ui_bold, 32, y, 44, 3, t, BLACK);
        }
    }
    if (now->nth) {
        char path[700], t[400];
        y = wrapped(&f_ui_bold, 40, y + 20, 54, 1, "Save it under another name?", BLACK) + 14;
        snprintf(t, sizeof t, "There is already a file with this book's name in documents%s%s. That one stays as it is, and the download is saved as:", *folder ? "/" : "", folder);
        y = wrapped(&f_ui, 32, y, 44, 5, t, 0x20) + 20;
        if (!book_path(b, now->nth, path, sizeof path)) wrapped(&f_serif_bold, 36, y, 44, 4, strrchr(path, '/') + 1, BLACK);
    }
    if (l && !question) {
        text(&f_ui_bold, 28, MARGIN, y, "Shelves", 0x30);
        y = wrapped(&f_serif, 36, y + 40, 44, 4, s, BLACK) + 22;
    }
    int room = (H - 330 - y - 40) / 44;
    if (b->subjects[0] && room > 0 && !question) {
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
    if (has_author(b) && !question) {
        page a = {.from = FROM_AUTHOR, .arg = now->arg};
        char who[300];
        snprintf(s, sizeof s, "More by %s", list_name(&a, who, sizeof who));
        button((rect){MARGIN, H - 280, W - 2 * MARGIN, 100}, s, 0, DO_MORE, 0);
    }
    int half = (W - 2 * MARGIN - 24) / 2;
    if (now->asking) { /* Keep it is where Delete was, so a double tap is harmless */
        button((rect){MARGIN, H - 152, half, 108}, "Delete it", 1, DO_REALLY, 0);
        button((rect){MARGIN + half + 24, H - 152, half, 108}, "Keep it", 0, DO_KEEP, 0);
    } else if (now->nth) {
        button((rect){MARGIN, H - 152, half, 108}, "Save it", 1, DO_SAVE_AS, 0);
        button((rect){MARGIN + half + 24, H - 152, half, 108}, "Cancel", 0, DO_KEEP, 0);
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

/* Which copy to delete, when there are several. */
static void draw_copies(void) {
    int per = per_list(), w = W - 2 * MARGIN;
    char s[700], fit[700];
    header_fit("Delete a copy");
    wrapped(&f_ui, 34, 186, 46, 3, "There are several copies of this book. Pick the one to delete. The others stay, with their notes.", 0x30);
    for (int i = now->top; i < ncopies && i < now->top + per; i++) {
        int y = ROWS_Y + (i - now->top) * ROW_H;
        const char *in = strstr(copies[i], "/documents/") + 1, *name = strrchr(in, '/') + 1;
        text_fit(&f_serif_bold, 34, name, w, fit, sizeof fit);
        text(&f_serif_bold, 34, MARGIN, y + 16, fit, BLACK);
        char kept[200];
        if (!kept_in(copies[i], 0, kept, sizeof kept)) snprintf(kept, sizeof kept, "not started");
        text_right(&f_ui_bold, 26, W - MARGIN, y + 66, kept, 0x30);
        snprintf(s, sizeof s, "in %.*s", (int)(name - 1 - in), in);
        text_fit(&f_ui, 27, s, w - text_width(&f_ui_bold, 26, kept) - 24, fit, sizeof fit);
        text(&f_ui, 27, MARGIN, y + 66, fit, 0x40);
        fill(MARGIN, y + ROW_H - 2, w, 1, 0xA0);
        spot_add((rect){MARGIN - 16, y, w + 32, ROW_H - 4}, DO_COPY, i);
    }
    footer(now->top, per, ncopies, 0);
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

static void paint(void) { /* without showing it yet */
    nspots = 0;
    if (now->kind == HOME) draw_home();
    else if (now->kind == LIST) draw_list();
    else if (now->kind == BOOK) draw_book();
    else if (now->kind == LANGS) draw_langs();
    else if (now->kind == FOLDERS) draw_folders();
    else if (now->kind == COPIES) draw_copies();
    else draw_jump();
}
static void draw(void) { paint(); flip(); }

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

/* How something went. It stays until a tap, since one that goes by itself is
 * abrupt on an e-ink screen. Only progress is shown with toast. The page
 * behind it is drawn as it is now, in the same refresh. */
static void notice(const char *title, const char *more) {
    int h = *more ? 330 : 230, x = MARGIN - 28, w = W - 2 * x, y = H / 2 - h / 2;
    paint();
    rrect_fill(x, y, w, h, 28, WHITE);
    rrect_line(x + 2, y + 2, w - 4, h - 4, 26, 4, BLACK);
    wrapped(&f_ui_bold, 38, y + 44, 48, 1, title, BLACK);
    if (*more) wrapped(&f_ui, 32, y + 110, 44, 3, more, 0x20);
    text_right(&f_ui, 28, W - MARGIN, y + h - 62, "Tap to close", 0x50);
    flip();
    for (;;) {
        event e = WAIT(-1);
        if (e.type == EV_POWER) sleep_after = 1;
        if (e.type == EV_POWER || e.type == EV_TAP) return;
    }
}
static void tell(int rc) {
    char more[300] = "";
    if (rc == STOPPED) return;
    if (rc == IN_THE_WAY) snprintf(more, sizeof more, "It is in documents%s%s, and was left as it is. Nothing was downloaded.", *folder ? "/" : "", folder);
    notice(why(rc), more);
}

/* Books does the reading. This only puts the file where it looks. When a
 * file has the name already, the page then offers another (nth over 1). */
static void download(book *b, int nth) {
    char path[700];
    now->nth = 0;
    if (b->owned && look(DOCS, 0, b, path, sizeof path)) return;
    b->owned = 0;
    int rc = get_book_as(b, "Downloading", nth);
    if (rc == IN_THE_WAY && (now->nth = free_nth(b))) return;
    if (rc == NO_WIFI && nth == 1 && !queue_add(b)) notice("No answer. Is Wi-Fi on?", "The book is in your queue, to download later.");
    else if (rc) tell(rc);
}

static void download_all(void) {
    int got, none, blocked, k = 0;
    char s[100], more[300] = "";
    int rc = get_queue(&got, &none, &blocked);
    fill_list(now);
    if (rc && !got) { tell(rc); return; }
    if (rc) snprintf(more, sizeof more, "%s The rest are still queued.", why(rc));
    else {
        if (none) k = snprintf(more, sizeof more, "%d %s no EPUB. ", none, none == 1 ? "has" : "have");
        if (blocked) snprintf(more + k, sizeof more - k, "%d already %s a file with the same name. To save under another name, open the book and tap Download.", blocked, blocked == 1 ? "has" : "have");
    }
    if (*more) { snprintf(s, sizeof s, "Downloaded %d.", got); notice(s, more); return; }
    snprintf(s, sizeof s, got == 1 ? "Downloaded." : "Downloaded all %d.", got);
    notice(s, got == 1 ? "It's in My books." : "They're in My books.");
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
    snprintf(s, sizeof s, "New books go to %s.", label);
    notice("Save folder changed.", s);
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

static void ask_about(const char *path) {
    snprintf(doomed, sizeof doomed, "%s", path);
    now->asking = 1;
}
static void delete_asked(void) {
    char more[80] = "";
    now->asking = 0;
    if (delete_file(doomed)) { notice("Could not delete it.", ""); return; }
    if (find_copies(&books[now->arg]) == 1) snprintf(more, sizeof more, "Another copy is still here.");
    else if (ncopies) snprintf(more, sizeof more, "%d other copies are still here.", ncopies);
    notice("Deleted from this Kindle.", more);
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
        else if (queue_add(&books[now->arg])) notice(nqueue == QUEUE_MAX ? "The queue is full." : "Could not save the queue.", "");
        break;
    case DO_FOLDERS: folders_find(); page_push((page){.kind = FOLDERS}); break;
    case DO_FOLDER: { char f[FOLDER_LEN]; snprintf(f, sizeof f, "%s", folders[arg]); folder_choose(f); break; }
    case DO_NEW_FOLDER: folder_new(); break;
    case DO_DELETE:
        if (find_copies(&books[now->arg]) > 1) page_push((page){.kind = COPIES});
        else if (ncopies) ask_about(copies[0]);
        else find_owned(); /* it went some other way */
        break;
    case DO_COPY: page_pop(); ask_about(copies[arg]); break;
    case DO_KEEP: now->asking = now->nth = 0; break;
    case DO_REALLY: delete_asked(); break;
    case DO_GET_ALL: download_all(); break;
    case DO_DOWNLOAD: download(&books[now->arg], 1); break;
    case DO_SAVE_AS: download(&books[now->arg], now->nth); break;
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
        int got, none, blocked;
        rc = get_queue(&got, &none, &blocked);
        printf("%d downloaded, %d with no EPUB, %d with a file in the way, %d still queued\n", got, none, blocked, queue_count());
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
