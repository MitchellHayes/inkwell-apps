/* Tests the catalog engine. With the path of the real pg_catalog.csv it
 * checks that too; without one it uses a small made-up catalog. */
#include <time.h>
#define CAT_MIN_BOOKS 3
#include "../src/catalog.h"
static int bad, checks;
static void expect(int ok, const char *what) { checks++; if (!ok) { bad++; printf("FAIL %s\n", what); } }
static void is(const char *got, const char *want) { checks++; if (strcmp(got, want)) { bad++; printf("FAIL got \"%s\", wanted \"%s\"\n", got, want); } }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
#define IDX "/tmp/free-books-test.index"
static int build(const char *csv, size_t n) {
    FILE *in = fmemopen((void *)csv, n, "r"), *out = fopen(IDX, "w");
    int r = cat_build(in, out);
    fclose(in); fclose(out);
    return r;
}
#define HEAD "Text#,Type,Issued,Title,Language,Authors,Subjects,LoCC,Bookshelves\r\n"
static void name_is(const char *a, int others, const char *want) { book b = {.author = (char *)a}; char o[300]; people(&b, others, o, sizeof o); is(o, want); }
static void first(const char *words, const char *title) {
    int *r, n = cat_list(FROM_ALL, 0, words, SORT_BEST, &r);
    char got[300]; snprintf(got, sizeof got, "%.250s", n ? books[r[0]].title : "(nothing)");
    checks++;
    if (strncmp(got, title, strlen(title))) { bad++; printf("FAIL search \"%s\": %s, wanted %s\n", words, got, title); }
    free(r);
}

int main(int argc, char **argv) {
    static const char small[] = "\xEF\xBB\xBF" HEAD
        "3,Text,2001-02-03,\"A \"\"quoted\"\", title\",en,\"Brontë, Charlotte, 1816-1855\",Dogs -- Fiction,PR,Category: Novels; Category: Classics of Literature\r\n"
        "1,Text,1999-01-02,\"Main title\r\nAnd a subtitle\",en; fr,\"Wells, H. G. (Herbert George), 1866-1946; Smith, Ann [Translator]\",,PR,Odd shelf; Category: Novels\r\n"
        "2,Sound,1999-01-02,A recording,en,,,,Category: Music\r\n"
        "9,Text,2020-01-02,Un titre\tà part,fr,,,,\r\n"
        "10,Text,2020-01-02,,fr,no title,,,\r\n"
        "11,Text,2020-01-02,short row\r\n"
        "12,Text,bad-date,\"No last newline\",en,\"Homer, 751? BCE-651? BCE\",x,y,Category: Poetry";
    expect(build(small, sizeof small - 1) == 4, "four of the rows are books");
    expect(!cat_load(IDX) && nbooks == 4, "the index loads");
    if (nbooks == 4) {
        is(books[0].title, "Main title: And a subtitle"); is(books[1].title, "A \"quoted\", title"); is(books[2].title, "Un titre à part");
        expect(books[3].id == 12 && !books[3].date, "a last line with no line break");
        expect(nshelves == 3 && !strcmp(shelves[0].name, "Novels") && shelves[0].n == 2, "shelves are counted");
        expect(nlangs == 2 && !strcmp(langs[0].code, "en") && langs[0].n == 3 && langs[1].n == 2, "languages are counted");
        first("bronte", "A \"quoted\""); first("hg wells", "Main"); first("h.g. wells", "Main"); first("dog", "A \"quoted\""); first("zebra", "(nothing)"); first("?!", "(nothing)");
        int *r; expect(cat_list(FROM_ALL, 0, "", 0, &r) == 3, "French is left out"); free(r);
        strcpy(lang_now, "fr"); expect(cat_list(FROM_ALL, 0, "", 0, &r) == 2, "a book in two languages is in both"); free(r); strcpy(lang_now, "en");
    }
    /* damage */
    expect(build("<html>Sorry</html>", 18) < 0, "a web page is not a catalog");
    expect(build(HEAD, sizeof HEAD - 1) < 0, "an empty catalog is refused");
    build(small, sizeof small - 1);
    static char whole[4096]; FILE *f = fopen(IDX, "r"); int size = (int)fread(whole, 1, sizeof whole, f); fclose(f);
    for (int cut = 0; cut < size; cut++) {
        f = fopen(IDX, "w"); fwrite(whole, 1, cut, f); fclose(f);
        if (!cat_load(IDX)) { expect(0, "a cut index is refused"); break; }
    }
    srand(1);
    for (int i = 0; i < 20000; i++) { /* noise, for the memory checks */
        static const char set[] = "\",\n\r;= \t[]()1aZ\xC3\xA9\xE2\x80\x99$-:";
        static char junk[600]; int n = 1 + rand() % 599, h = (int)sizeof HEAD - 1;
        memcpy(junk, HEAD, h);
        for (int j = h; j < n; j++) junk[j] = set[rand() % (sizeof set - 1)];
        build(junk, n); cat_load(IDX);
        for (int j = 0; j < nbooks; j++) { char o[300]; people(&books[j], j & 1, o, sizeof o); cat_file_name(&books[j], o, sizeof o); }
        int *r; cat_list(FROM_ALL, 0, "a z", i % SORTS, &r); free(r);
    }
    name_is("Austen, Jane, 1775-1817; Townsend, F. H. (Frederick Henry), 1868-1920 [Illustrator]", 0, "Jane Austen");
    name_is("Austen, Jane, 1775-1817; Townsend, F. H. (Frederick Henry), 1868-1920 [Illustrator]", 1, "F. H. Townsend (illustrator)");
    name_is("Homer, 751? BCE-651? BCE", 0, "Homer"); name_is("Tolstoy, Leo, graf, 1828-1910", 0, "Leo Tolstoy");
    name_is("Marcus Aurelius, Emperor of Rome, 121-180", 0, "Marcus Aurelius"); name_is("Sunzi, active 6th century B.C.", 0, "Sunzi");
    name_is("Grimm, Jacob, 1785-1863; Grimm, Wilhelm, 1786-1859", 0, "Jacob Grimm, Wilhelm Grimm"); name_is("Doe, John, Jr., 1900-", 0, "John Doe Jr.");
    name_is("Smith, Ann [Editor]", 0, "Ann Smith"); name_is("", 0, "");
    book b = {.id = 7, .title = "What? A/B: \"C\" *", .author = "Doe, J."}; char o[300];
    cat_file_name(&b, o, sizeof o); is(o, "What A B C - J. Doe (pg7).epub"); expect(cat_file_id(o) == 7, "the number comes back");
    expect(!cat_file_id("a (pg7).epub.part") && !cat_file_id("a.epub") && !cat_file_id("(pgx).epub"), "other files are not ours");

    if (argc > 1) {
        FILE *in = fopen(argv[1], "r"), *out = fopen(IDX, "w");
        double t = ms(); int n = cat_build(in, out); fclose(in); fclose(out);
        printf("built %d books in %.0f ms\n", n, ms() - t);
        t = ms(); expect(!cat_load(IDX), "the real one loads"); printf("loaded in %.0f ms, %d shelves, %d languages\n", ms() - t, nshelves, nlangs);
        for (int i = 0; i < NSTARTERS; i++) { book *s = cat_find(starters[i]); if (!s) { printf("no starter %d\n", starters[i]); bad++; } for (int j = 0; j < i; j++) expect(starters[i] != starters[j], "a starter twice"); }
        static const char *const q[][2] = {{"dracula", "Dracula"}, {"alice", "Alice's Adventures in"}, {"sherlock holmes", "The Adventures of Sherlock"}, {"jane austen", "Persuasion"}, {"hg wells", "The "}, {"h. g. wells time", "The Time Machine"}, {"j r r", ""}, {"poe", "The "},
            {"frankenstein", "Frankenstein"}, {"bronte jane", "Jane Eyre"}, {"moby dick", "Moby"}, {"wizard of oz", "The Wonderful Wizard"}, {"time machine wells", "The Time Machine"}, {"count of monte", "The Count of Monte"},
            {"gatsby", "The Great Gatsby"}, {"war of the worlds", "The war of the worlds"}, {"emma", "Emma"}, {"grimm", "Grimm"}, {"yellow wallpaper", "The Yellow Wallpaper"}, {"lovecraft", ""}, {"dogs", ""}, {"jungle book", "The Jungle Book"}, {"a christmas carol", "A Christmas Carol"}, {"dostoyevsky", "Crime"}, {"montaigne", "Essays"}};
        for (unsigned i = 0; i < sizeof q / sizeof *q; i++) {
            int *r; t = ms(); int k = cat_list(FROM_ALL, 0, q[i][0], 0, &r); double took = ms() - t;
            printf("%-20s %5d %4.0f ms ", q[i][0], k, took); for (int j = 0; j < 4 && j < k; j++) printf(" | %.38s", books[r[j]].title); puts(""); free(r); first(q[i][0], q[i][1]);
        }
        t = ms(); int *r; int k = cat_list(FROM_SHELF, 0, "", SORT_TITLE, &r); printf("%s by title: %d in %.0f ms: %s ... %s\n", shelves[0].name, k, ms() - t, books[r[0]].title, books[r[k - 1]].title);
        printf("jump m: %s\n", books[r[cat_jump(r, k, SORT_TITLE, 'm')]].title); free(r);
        k = cat_list(FROM_AUTHOR, (int)(cat_find(1342) - books), "", SORT_BEST, &r); printf("more by Austen: %d\n", k); for (int i = 0; i < k; i++) printf("  %s\n", books[r[i]].title); free(r);
        k = cat_list(FROM_ALL, 0, "", SORT_NEWEST, &r); printf("newest: %d %s %d\n", k, books[r[0]].title, books[r[0]].date); free(r);
        int odd = 0; for (int i = 0; i < nbooks; i++) { cat_file_name(&books[i], o, sizeof o); if (cat_file_id(o) != books[i].id) odd++; if (i % 3500 == 0) { char p[300]; people(&books[i], 0, p, sizeof p); printf("  %s | %s | %s\n", books[i].title, p, o); } }
        expect(!odd, "every file name gives its number back");
    }
    cat_free();
    printf("%d checks, %d failed\n", checks, bad);
    return bad != 0;
}
