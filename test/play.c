/* Plays the real app without a Kindle: taps go in as events, curl is
 * a stand-in, and each screen update is copied onto a pretend panel, so
 * anything drawn but not sent shows up. Usage: play FOLDER [PICTURES] */
#include <stdarg.h>
#define NO_MAIN
#ifdef __arm__
#define VA_START(a) va_start(a, request)
#else
#define VA_START(a) va_start(a, req)
#endif
#define T "/tmp/free-books-play"
#define HOME_DIR T "/free-books"
#define DOCS T "/documents"
#define READER_DIR T "/reader"
#ifndef CAT_MIN_BOOKS
#define CAT_MIN_BOOKS 3
#endif
#include "ui.h"
static event test_wait(int ms);
static int test_ask(const char *title, const char *prompt, char *buf, int n, int secret);
#define WAIT test_wait
#define ASK test_ask
#define PAUSE(s) (void)0
#include "../src/freebooks.c"
static unsigned char *panel;
static int bad, checks, stop_after = -1;
static const char *typed; /* 0 is going back */
static event test_wait(int ms) {
    usleep(ms > 0 ? 3000 : 0);
    if (stop_after >= 0 && stop_after-- == 0) return (event){EV_TAP, 5, 5, 5, 5};
    return (event){EV_NONE, 0, 0, 0, 0};
}
static int test_ask(const char *title, const char *prompt, char *buf, int n, int secret) {
    (void)title; (void)prompt; (void)secret;
    if (!typed) return 0;
    snprintf(buf, n, "%s", typed);
    return 1;
}
#ifdef __GLIBC__
int ioctl(int fd, unsigned long req, ...) {
#else
int ioctl(int fd, int request, ...) {
    unsigned req = (unsigned)request;
#endif
    va_list a; VA_START(a); void *p = va_arg(a, void *); va_end(a);
    (void)fd;
    if (req == MXCFB_SEND_UPDATE_PW4) {
        struct mxcfb_update_data_pw4 *u = p;
        for (unsigned y = u->region.top; y < u->region.top + u->region.height; y++) memcpy(panel + y * W + u->region.left, fb + y * PITCH + u->region.left, u->region.width);
        return 0;
    }
    if (req == MXCFB_WAIT_FOR_UPDATE_COMPLETE) return 0;
    errno = ENOTTY;
    return -1;
}
static void expect(int ok, const char *what) { checks++; if (!ok) { bad++; printf("FAIL %s\n", what); } }
static const char *dir;
static void picture(const char *name) {
    if (!dir) return;
    char p[300]; snprintf(p, sizeof p, "%s/%s.pgm", dir, name);
    FILE *f = fopen(p, "wb"); fprintf(f, "P5 %d %d 255\n", W, H); fwrite(panel, 1, (size_t)W * H, f); fclose(f);
}
static int tap(int x, int y) {
    app_event((event){EV_DOWN, x, y, x, y});
    int r = app_event((event){EV_TAP, x, y, x, y});
    expect(!pressed.px, "nothing stays pressed");
    if (!r) expect(!memcmp(panel, fb, (size_t)W * H), "the panel shows what was drawn");
    return r;
}
static int go(int what, int arg) { /* taps the button that does this */
    for (int i = 0; i < nspots; i++) if (spots[i].what == what && (arg < 0 || spots[i].arg == arg)) return tap(spots[i].r.x + spots[i].r.w / 2, spots[i].r.y + spots[i].r.h / 2);
    expect(0, "the button is there"); printf("  (%d %d on page %d)\n", what, arg, now->kind);
    return 0;
}
static int have(int what) { for (int i = 0; i < nspots; i++) if (spots[i].what == what) return 1; return 0; }
static int files(void) { FILE *f = popen("find " DOCS " -type f | wc -l", "r"); int n = -1; if (fscanf(f, "%d", &n) != 1) n = -1; pclose(f); return n; }
static void fake(const char *how) { setenv("FAKE", how, 1); }
static void sane(void) {
    expect(at >= 0 && at < DEPTH, "the page is one we have");
    if (now->kind == LIST) { expect(now->top >= 0 && (now->top < now->n || !now->n), "the list is somewhere real"); for (int i = 0; i < now->n; i++) if (now->rows[i] < 0 || now->rows[i] >= nbooks) { expect(0, "a row is a book"); break; } }
    for (int i = 0; i < nspots; i++) {
        rect a = spots[i].r;
        if (a.x < 0 || a.y < 0 || a.x + a.w > W || a.y + a.h > H) { expect(0, "buttons are on the page"); printf("  %d on page %d\n", spots[i].what, now->kind); }
        for (int j = 0; j < i; j++) { rect b = spots[j].r; if (a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h) { expect(0, "buttons don't overlap"); printf("  %d and %d on page %d\n", spots[i].what, spots[j].what, now->kind); } }
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    dir = argc > 2 ? argv[2] : 0;
    char cmd[900];
    snprintf(cmd, sizeof cmd, "rm -rf " T " && mkdir -p " T "/bin && cp '%s/curl' " T "/bin/ && gzip -c '%s' > " T "/catalog.gz", argv[1], getenv("CATALOG"));
    if (system(cmd)) return 1;
    snprintf(cmd, sizeof cmd, T "/bin:%s", getenv("PATH"));
    setenv("PATH", cmd, 1); setenv("T", T, 1); setenv("TZ", "UTC", 1);
    W = 1072; H = 1448; PITCH = W;
    fb = malloc((size_t)PITCH * H); panel = malloc((size_t)W * H);
    memset(fb, 255, (size_t)PITCH * H); memset(panel, 255, (size_t)W * H);
    fbfd = 0; board_is_pw4 = 1; pw4_release = 1;
    if (fonts_load()) return 1;
    app_start();
    expect(!nbooks && have(DO_UPDATE), "it starts by asking for the catalog"); picture("1-first");
    static const char *const trouble[] = {"404", "403", "offline", "cert", "full", "portal"};
    static const int rcs[] = {NO_FILE, BUSY, NO_WIFI, NOT_SAFE, DRIVE_FULL, NOT_RIGHT};
    for (int i = 0; i < 6; i++) { fake(trouble[i]); go(DO_UPDATE, -1); expect(!nbooks, "no catalog when it fails"); fake(trouble[i]); expect(update_catalog() == rcs[i], trouble[i]); }
    draw();
    fake("slow"); stop_after = 3; go(DO_UPDATE, -1); expect(!nbooks, "a tap stops it");
    fake("ok"); go(DO_UPDATE, -1); expect(nbooks > 3, "the catalog arrives"); picture("2-home"); sane();
    expect(access(ZIPPED, F_OK) != 0, "the zipped one is thrown away");
    int had = nbooks;
    fake("portal"); go(DO_UPDATE, -1); expect(nbooks == had, "a failed update keeps the old catalog"); fake("ok");
    go(DO_START, -1); sane(); picture("3-start");
    int first = now->rows[0];
    go(DO_ROW, first); sane(); picture("4-book");
    for (int i = 0; i < 6; i++) { fake(trouble[i]); go(DO_DOWNLOAD, -1); expect(!books[first].owned && !files(), "a failed download leaves nothing"); }
    fake("slow"); stop_after = 2; go(DO_DOWNLOAD, -1); expect(!files(), "nor does a stopped one");
    fake("first404"); go(DO_DOWNLOAD, -1); expect(books[first].owned && files() == 1, "the one without pictures will do");
    picture("5-owned");
    expect(now->kind == BOOK && !have(DO_DOWNLOAD) && !have(DO_QUEUE), "it stays on the page, with nothing left to download");
    if (system("rm -f " T "/asked")) return 1;
    download(&books[first]); expect(access(T "/asked", F_OK) != 0, "a second time fetches nothing");
    if (system("mkdir -p '" DOCS "/a/b' && mv '" DOCS "/" FOLDER "'/*.epub " DOCS "/a/b/")) return 1;
    download(&books[first]); expect(access(T "/asked", F_OK) != 0, "or after it was moved");
    go(DO_BACK, -1); go(DO_BACK, -1); go(DO_MINE, -1); expect(now->n == 1 && now->rows[0] == first, "it's listed as on this Kindle"); picture("6-mine");
    if (system("rm " DOCS "/a/b/*")) return 1;
    go(DO_ROW, first); expect(have(DO_DOWNLOAD), "a deleted one can be had again");
    fake("offline"); go(DO_DOWNLOAD, -1); expect(!books[first].owned, "a deleted book is noticed"); go(DO_BACK, -1); expect(!now->n, "and leaves the list"); fake("ok");
    go(DO_BACK, -1); expect(now->kind == HOME, "back home");
    typed = "wells"; go(DO_SEARCH, -1); expect(now->kind == LIST && now->n > 0, "search finds something"); sane(); picture("7-search");
    typed = 0; int n = now->n; go(DO_SEARCH, -1); expect(now->n == n, "going back from typing changes nothing");
    typed = "zzzzqq"; go(DO_SEARCH, -1); expect(!now->n, "nothing found"); picture("8-nothing");
    typed = ""; go(DO_SEARCH, -1); expect(now->kind == HOME, "clearing the search goes home");
    go(DO_SHELF, 0); sane(); picture("9-shelf"); n = now->n;
    typed = "love"; go(DO_SEARCH, -1); expect(now->n <= n, "searching a shelf"); typed = ""; go(DO_SEARCH, -1); expect(now->n == n, "and clearing that");
    go(DO_SORT, -1); expect(now->sort == SORT_TITLE, "by title");
    if (have(DO_JUMP)) { go(DO_JUMP, -1); sane(); picture("10-jump"); go(DO_LETTER, 'm'); sane(); picture("11-by-title"); }
    while (at) go(DO_BACK, -1);
    go(DO_LANGS, -1); sane(); picture("12-language"); go(DO_LANG, 2); picture("13-second-language"); go(DO_SHELF, 0); for (int i = 0; i < now->n; i++) if (!lang_has(books[now->rows[i]].lang, lang_now)) { expect(0, "only that language"); break; }
    char was[8]; strcpy(was, lang_now); strcpy(lang_now, "en"); load_settings(); expect(!strcmp(was, lang_now), "the language is kept");
    go(DO_BACK, -1); go(DO_LANGS, -1); go(DO_LANG, 1);
    go(DO_NEWEST, -1); sane(); picture("14-newest"); go(DO_ROW, -1); picture("15-new-book"); go(DO_BACK, -1); go(DO_BACK, -1);
    /* the queue */
    if (system("find " DOCS " -name '*.epub' -delete; rm -f " T "/asked")) return 1;
    expect(nqueue == 1 && books[first].queued, "the download that found no Wi-Fi was queued"); queue_drop(&books[first]);
    find_owned(); fake("offline"); int three[3];
    go(DO_START, -1);
    for (int i = 0; i < 3; i++) { three[i] = now->rows[i]; go(DO_ROW, three[i]); if (i < 2) go(DO_QUEUE, -1); else go(DO_DOWNLOAD, -1); expect(books[three[i]].queued, "queued, or put there when there's no Wi-Fi"); if (!i) picture("17-queued-book"); go(DO_BACK, -1); }
    picture("18-queued-list");
    go(DO_ROW, three[0]); go(DO_QUEUE, -1); expect(!books[three[0]].queued && nqueue == 2, "and off again"); go(DO_QUEUE, -1); go(DO_BACK, -1); go(DO_BACK, -1);
    picture("19-home-queue"); sane();
    for (int i = 0; i < nbooks; i++) books[i].queued = 0;
    nqueue = 0; queue_load(); expect(nqueue == 3 && queue[2] == books[three[0]].id, "the queue is kept, in order");
    go(DO_QUEUED, -1); sane(); expect(now->n == 3, "three in the queue"); picture("20-queue");
    go(DO_GET_ALL, -1); expect(nqueue == 3 && !files(), "without Wi-Fi they all stay");
    fake("portal"); go(DO_GET_ALL, -1); expect(nqueue == 3 && !files(), "and on a login page");
    fake("404"); go(DO_GET_ALL, -1); expect(nqueue == 3 && !files(), "and with no EPUB");
    fake("slow"); stop_after = 2; go(DO_GET_ALL, -1); expect(nqueue == 3 && !files(), "and when stopped");
    fake("third"); go(DO_GET_ALL, -1); expect(nqueue == 1 && files() == 2 && now->n == 1, "the Wi-Fi going away keeps the last");
    fake("ok"); go(DO_GET_ALL, -1); expect(!nqueue && files() == 3 && !now->n && books[three[0]].owned, "then it's done"); picture("21-queue-empty");
    go(DO_BACK, -1);
    FILE *qf = fopen(QUEUE, "w"); fprintf(qf, "%d\n999999999\n%d\n%d\nrubbish 5\n", books[three[1]].id, books[three[1]].id, books[three[2]].id); fclose(qf);
    for (int i = 0; i < nbooks; i++) books[i].queued = 0;
    queue_load(); expect(nqueue == 3 && queue_count() == 2, "a damaged queue"); go(DO_QUEUED, -1); expect(now->n == 2, "shows what it can"); go(DO_GET_ALL, -1); expect(!queue_count(), "books already here leave it"); go(DO_BACK, -1);
    /* the save folder */
    if (system("find " DOCS " -name '*.epub' -delete; mkdir -p " DOCS "/Fiction/Old/TooDeep " DOCS "/.hidden " DOCS "/x.sdr; touch " DOCS "/Afile")) return 1;
    find_owned(); fake("ok");
    go(DO_MINE, -1); picture("22-my-books"); go(DO_FOLDERS, -1); sane(); picture("23-folders");
    int fi = -1, old = -1;
    for (int i = 0; i < nfolders; i++) { if (!strcmp(folders[i], "Fiction")) fi = i; if (!strcmp(folders[i], "Fiction/Old")) old = i; expect(!strstr(folders[i], "TooDeep") && !strstr(folders[i], "hidden") && !strstr(folders[i], "sdr") && !strstr(folders[i], "Afile"), "only folders Books looks in"); }
    expect(fi > 0 && old > 0 && !folders[0][0], "both folders are offered, and documents");
    go(DO_FOLDER, old); expect(!strcmp(folder, "Fiction/Old") && now->kind == LIST, "picking one goes back");
    strcpy(folder, "x"); load_settings(); expect(!strcmp(folder, "Fiction/Old"), "and is kept");
    char where[700]; book *one = &books[three[0]];
    expect(get_book(one, "") == GOT && look(DOCS "/Fiction/Old", 0, one, where, sizeof where), "a book goes there");
    go(DO_FOLDERS, -1); go(DO_FOLDER, 0); expect(!folder[0], "documents itself");
    load_settings(); expect(!folder[0], "is kept too");
    book *two = &books[three[1]]; char base[300]; cat_file_name(two, base, sizeof base); snprintf(where, sizeof where, DOCS "/%s", base);
    expect(get_book(two, "") == GOT && access(where, F_OK) == 0, "and used"); find_owned(); expect(one->owned && two->owned, "the earlier one is still found");
    go(DO_FOLDERS, -1); typed = "  ..My: new/shelf. "; go(DO_NEW_FOLDER, -1); expect(!strcmp(folder, "My new shelf") && !access(DOCS "/My new shelf", F_OK), "a new folder"); 
    go(DO_FOLDERS, -1); picture("24-folder-chosen"); typed = "../"; go(DO_NEW_FOLDER, -1); expect(!strcmp(folder, "My new shelf") && now->kind == FOLDERS, "a name with nothing in it");
    typed = "Afile"; go(DO_NEW_FOLDER, -1); expect(!strcmp(folder, "My new shelf"), "a file is not a folder"); typed = 0; go(DO_NEW_FOLDER, -1); go(DO_BACK, -1);
    if (system("rmdir '" DOCS "/My new shelf'")) return 1;
    expect(get_book(&books[three[2]], "") == GOT && !access(DOCS "/My new shelf", F_OK), "a folder deleted since is made again");
    if (system("rm -r '" DOCS "/My new shelf'; touch '" DOCS "/My new shelf'")) return 1;
    find_owned(); expect(get_book(&books[three[2]], "") == NO_FOLDER, "or says it can't");
    static const char *const nasty[] = {"../up", "/etc", "a/../..", "a/b/c", ".x", "a//b", "a/", "x.sdr", "a:b"};
    for (int i = 0; i < 9; i++) { FILE *c = fopen(CONF, "w"); fprintf(c, "language en\nfolder %s\n", nasty[i]); fclose(c); strcpy(folder, FOLDER); load_settings(); expect(!strcmp(folder, FOLDER), nasty[i]); }
    { FILE *c = fopen(CONF, "w"); fprintf(c, "language en\n"); fclose(c); load_settings(); expect(!strcmp(folder, FOLDER), "settings from before this"); }
    go(DO_BACK, -1);
    /* deleting */
    if (system("find " DOCS " -name '*.epub' -delete; mkdir -p " READER_DIR)) return 1;
    find_owned(); strcpy(folder, FOLDER); fake("ok");
    expect(get_book(one, "") == GOT && get_book(two, "") == GOT, "two books");
    if (system("cd '" DOCS "/Free Books' && f=$(ls | grep -F '(pg1342)') && mkdir -p ../Copy && cp \"$f\" ../Copy/ && touch " READER_DIR "/deadbeef.txt " DOCS "/mine.epub")) return 1;
    look(DOCS "/Free Books", 0, one, where, sizeof where);
    uint32_t hash = 2166136261u; for (char *c = where; *c; c++) hash = (hash ^ (unsigned char)*c) * 16777619u;
    char st1[300], st2[300]; snprintf(st1, sizeof st1, READER_DIR "/%08x.txt", hash); snprintf(st2, sizeof st2, READER_DIR "/%08x.notes", hash);
    fclose(fopen(st1, "w")); fclose(fopen(st2, "w"));
    go(DO_MINE, -1); expect(now->n == 2, "both are in My books"); go(DO_ROW, three[0]); picture("25-delete"); sane();
    int all = files(); spot del = {{0}}; for (int i = 0; i < nspots; i++) if (spots[i].what == DO_DELETE) del = spots[i];
    tap(del.r.x + 50, del.r.y + 50); expect(now->asking && one->owned, "it asks first"); picture("26-asking"); sane();
    tap(del.r.x + 50, del.r.y + 50); expect(!now->asking && one->owned && files() == all, "a double tap keeps it");
    go(DO_DELETE, -1); go(DO_BACK, -1); expect(now->n == 2, "so does going back"); go(DO_ROW, three[0]); expect(!now->asking, "and the question is gone");
    go(DO_DELETE, -1); go(DO_REALLY, -1); picture("27-deleted");
    expect(!one->owned && have(DO_DOWNLOAD) && !look(DOCS, 0, one, where, sizeof where), "deleted, with its copy");
    expect(access(st1, F_OK) && access(st2, F_OK), "and what Books kept about it"); expect(!access(READER_DIR "/deadbeef.txt", F_OK) && !access(DOCS "/mine.epub", F_OK) && two->owned, "and nothing else");
    go(DO_BACK, -1); expect(now->n == 1, "it leaves My books"); go(DO_BACK, -1);
    /* the books with the most to say about themselves */
    int longest[3] = {0};
    for (int i = 0; i < nbooks; i++) { if (strlen(books[i].title) > strlen(books[longest[0]].title)) longest[0] = i; if (strlen(books[i].author) > strlen(books[longest[1]].author)) longest[1] = i; if (strlen(books[i].subjects) > strlen(books[longest[2]].subjects)) longest[2] = i; }
    for (int i = 0; i < 3; i++) { char nm[20]; snprintf(nm, sizeof nm, "16-long-%d", i); page_push((page){.kind = BOOK, .arg = longest[i]}); draw(); sane(); picture(nm); page_pop(); }
    draw();
    /* anything, in any order */
    static const char *const words[] = {"dog", "wells", "a", "the love of", "", "?", "zzz", "austen", "h g", "o'"};
    static const char *const nets[] = {"ok", "ok", "ok", "404", "first404", "offline", "portal"};
    srand(7);
    int left = 0, many = getenv("TAPS") ? atoi(getenv("TAPS")) : 4000;
    for (int i = 0; i < many; i++) {
        int k = rand() % 25;
        typed = k ? words[rand() % 10] : 0;
        fake(nets[rand() % 7]);
        spot s = spots[rand() % nspots];
        if (s.what == DO_BACK && rand() % 3) continue;
        if (s.what == DO_UPDATE && rand() % 20) continue;
        if (s.what == DO_DOWNLOAD && rand() % 4) continue;
        if (tap(s.r.x + rand() % s.r.w, s.r.y + rand() % s.r.h)) left++;
        sane();
    }
    printf("%d random taps, left %d times, %d books saved; %d checks, %d failed\n", many, left, files(), checks, bad);
    return bad != 0;
}
