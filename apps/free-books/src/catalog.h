/* catalog.h: Project Gutenberg's catalog, kept on the Kindle. cat_build
 * turns their weekly CSV into a smaller index, cat_load reads that into
 * memory, and cat_list browses and searches it. No screen or network here.
 *
 * The index is text: a line per book (id, date, languages, shelves, title,
 * authors, subjects, with tabs between), a line per shelf, and an "end" line
 * with the number of books, so a file cut short is never used. */
#ifndef CATALOG_H
#define CATALOG_H
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAT_MAGIC "free-books 1\n"
#define MAX_SHELVES 90 /* each is one printable character in the index */
#define SHELF_CHAR 33
#define MAX_LANGS 160
#ifndef CAT_MIN_BOOKS /* fewer than this is not the real catalog */
#define CAT_MIN_BOOKS 10000
#endif

typedef struct { char *title, *author, *lang, *shelves, *subjects; int id, date; unsigned char rank, owned, queued; } book;
typedef struct { char name[90]; int n; } shelf;
typedef struct { char code[8]; int n; } language;

static char *cat_mem;
static book *books;
static int nbooks, nshelves, nlangs;
static shelf shelves[MAX_SHELVES];
static language langs[MAX_LANGS];
static char lang_now[8] = "en"; /* "" is every language */

/* Well-known books to begin with, in the order they are shown. */
static const int starters[] = {
    1342, 84, 1661, 11, 64317, 345, 2701, 98, 174, 1260, 120, 35, 768, 1184, 5200, 76, 43, 514, 2554, 36,
    1513, 46, 2852, 113, 164, 55, 1400, 215, 1727, 2680, 16, 1952, 45, 103, 158, 132, 1257, 244, 219, 74,
    1524, 28054, 236, 209, 1232, 996, 161, 2591, 41, 1399, 829, 844, 105, 2600, 23, 145, 205, 541, 25344, 19942,
    8800, 1533, 766, 10007, 2148, 20203, 6130, 4300, 8492, 1998, 4517, 100,
};
#define NSTARTERS (int)(sizeof starters / sizeof *starters)

/* ---- building the index ----------------------------------------------------- */

typedef struct { FILE *f; unsigned char b[65536]; size_t n, at; } reader;
static int rd(reader *r) {
    if (r->at == r->n) {
        r->n = fread(r->b, 1, sizeof r->b, r->f);
        r->at = 0;
        if (!r->n) return EOF;
    }
    return r->b[r->at++];
}
static int rd_peek(reader *r) {
    int c = rd(r);
    if (c != EOF) r->at--;
    return c;
}

#define CSV_FIELDS 16
#define CSV_FIELD 6000
typedef struct { char f[CSV_FIELDS][CSV_FIELD]; int n; } csv_row;

/* One row, with quotes, doubled quotes and line breaks inside quotes. What
 * is too long is cut. 0 at the end of the file. */
static int csv_read(reader *r, csv_row *row) {
    int c = rd(r), k = 0, quoted = 0;
    row->n = 0;
    if (c == EOF) return 0;
    for (;; c = rd(r)) {
        int end = c == EOF || (!quoted && (c == ',' || c == '\n'));
        if (end) {
            if (row->n < CSV_FIELDS) row->f[row->n++][k] = 0;
            k = 0;
            if (c != ',') return 1;
            continue;
        }
        if (c == '"') {
            if (!quoted) { quoted = 1; continue; }
            if (rd_peek(r) != '"') { quoted = 0; continue; }
            rd(r);
        }
        if (c && row->n < CSV_FIELDS && k < CSV_FIELD - 1) row->f[row->n][k++] = (char)c;
    }
}

/* Tidies a field in place: white space and control characters become single
 * spaces, and in a title a line break becomes a colon. */
static void cat_tidy(char *s, int title) {
    char *o = s, *start = s;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (title && c == '$' && s[1] >= 'a' && s[1] <= 'z' && (!s[2] || s[2] == ' ')) { s++; continue; } /* a library subfield mark */
        if (title && c == '\n' && o > start) {
            while (o > start && o[-1] == ' ') o--;
            if (o > start && (isalnum((unsigned char)o[-1]) || (o[-1] & 0x80))) *o++ = ':';
        }
        if (c <= ' ' || c == 127) { if (o > start && o[-1] != ' ') *o++ = ' '; continue; }
        if (title && c == ':' && o > start + 1 && o[-1] == ' ') { o--; if (o[-1] == ':') continue; }
        *o++ = (char)c;
    }
    while (o > start && o[-1] == ' ') o--;
    /* a character cut in two by the length limit */
    char *p = o;
    while (p > start && (p[-1] & 0xC0) == 0x80) p--;
    if (p > start && (p[-1] & 0x80)) {
        unsigned char l = (unsigned char)p[-1];
        int want = l >= 0xF0 ? 3 : l >= 0xE0 ? 2 : 1;
        if (o - p < want) o = p - 1;
    }
    *o = 0;
}

/* Reads the CSV in in, writes the index to out. The number of books, or -1. */
static int cat_build(FILE *in, FILE *out) {
    static const char *const want[] = {"Text#", "Type", "Issued", "Title", "Language", "Authors", "Subjects", "Bookshelves"};
    enum { ID, TYPE, ISSUED, TITLE, LANG, AUTHORS, SUBJECTS, SHELVES, NWANT };
    static reader r;
    static csv_row row;
    static char names[MAX_SHELVES][90];
    int col[NWANT], nnames = 0, n = 0;
    memset(&r, 0, sizeof r);
    r.f = in;
    if (!csv_read(&r, &row)) return -1;
    for (int w = 0; w < NWANT; w++) {
        col[w] = -1;
        for (int i = 0; i < row.n; i++) {
            char *h = row.f[i];
            if (!strncmp(h, "\xEF\xBB\xBF", 3)) h += 3;
            cat_tidy(h, 0);
            if (!strcmp(h, want[w])) col[w] = i;
        }
        if (col[w] < 0) return -1;
    }
    fputs(CAT_MAGIC, out);
    while (csv_read(&r, &row)) {
        char *f[NWANT], marks[MAX_SHELVES + 1];
        int nm = 0, bad = 0;
        for (int w = 0; w < NWANT; w++) {
            if (col[w] >= row.n) { bad = 1; break; }
            f[w] = row.f[col[w]];
            cat_tidy(f[w], w == TITLE);
        }
        if (bad || strcmp(f[TYPE], "Text")) continue; /* recordings, pictures and data have no EPUB */
        int id = atoi(f[ID]), y = 0, m = 0, d = 0;
        if (id <= 0 || !f[TITLE][0]) continue;
        sscanf(f[ISSUED], "%d-%d-%d", &y, &m, &d);
        for (char *s = f[SHELVES]; (s = strstr(s, "Category: "));) {
            s += 10;
            int l = (int)strcspn(s, ";"), i = 0;
            if (l > 0 && l < (int)sizeof names[0]) {
                while (i < nnames && (strncmp(names[i], s, l) || names[i][l])) i++;
                if (i == nnames && nnames < MAX_SHELVES) snprintf(names[nnames++], sizeof names[0], "%.*s", l, s);
                if (i < nnames && nm < MAX_SHELVES) marks[nm++] = (char)(SHELF_CHAR + i);
            }
            s += l;
        }
        marks[nm] = 0;
        fprintf(out, "%d\t%d\t%s\t%s\t%s\t%s\t%s\n", id, y * 10000 + m * 100 + d, f[LANG], marks, f[TITLE], f[AUTHORS], f[SUBJECTS]);
        n++;
    }
    for (int i = 0; i < nnames; i++) fprintf(out, "=\t%s\n", names[i]);
    fprintf(out, "end\t%d\n", n);
    return ferror(in) || ferror(out) || n < CAT_MIN_BOOKS ? -1 : n;
}

/* ---- loading it --------------------------------------------------------------- */

static void cat_free(void) {
    free(cat_mem);
    free(books);
    cat_mem = 0;
    books = 0;
    nbooks = nshelves = nlangs = 0;
}

static int shelf_more(const void *a, const void *b) { return ((const shelf *)b)->n - ((const shelf *)a)->n; }
static int lang_more(const void *a, const void *b) {
    const language *x = a, *y = b;
    return x->n != y->n ? y->n - x->n : strcmp(x->code, y->code);
}
static int by_id(const void *a, const void *b) { return ((const book *)a)->id - ((const book *)b)->id; }

static book *cat_find(int id) {
    int lo = 0, hi = nbooks - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (books[mid].id == id) return &books[mid];
        if (books[mid].id < id) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

/* Whether the "en; fr" kind of list s has code in it. */
static int lang_has(const char *s, const char *code) {
    size_t l = strlen(code);
    if (!l) return 1;
    for (; *s; s += strcspn(s, ";"), s += strspn(s, "; ")) if (!strncmp(s, code, l) && (!s[l] || s[l] == ';')) return 1;
    return 0;
}

/* How many books each shelf has in the language chosen. */
static void cat_count(void) {
    for (int i = 0; i < nshelves; i++) shelves[i].n = 0;
    for (int i = 0; i < nbooks; i++) if (lang_has(books[i].lang, lang_now)) for (const char *c = books[i].shelves; *c; c++) shelves[*c - SHELF_CHAR].n++;
}

/* 0, or -1 when there is no whole index at path. */
static int cat_load(const char *path) {
    cat_free();
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    size_t head = strlen(CAT_MAGIC);
    if (size <= (long)head || size > 100L << 20 || !(cat_mem = malloc(size + 1)) || fread(cat_mem, 1, size, f) != (size_t)size) { fclose(f); cat_free(); return -1; }
    fclose(f);
    cat_mem[size] = 0;
    int lines = 0, ended = -1;
    for (char *p = cat_mem; (p = memchr(p, '\n', cat_mem + size - p)); p++) lines++;
    if (strncmp(cat_mem, CAT_MAGIC, head) || !(books = calloc(lines + 1, sizeof *books))) { cat_free(); return -1; }
    for (char *p = cat_mem + head, *next; p < cat_mem + size; p = next) {
        char *nl = memchr(p, '\n', cat_mem + size - p);
        if (!nl) break;
        *nl = 0;
        next = nl + 1;
        if (p[0] == '=' && p[1] == '\t') { if (nshelves < MAX_SHELVES) snprintf(shelves[nshelves++].name, sizeof shelves[0].name, "%s", p + 2); continue; }
        if (!strncmp(p, "end\t", 4)) { ended = atoi(p + 4); break; }
        char *fl[7];
        int k = 0;
        for (char *s = p; k < 7; s++) {
            fl[k++] = s;
            s += strcspn(s, "\t");
            if (!*s) break;
            *s = 0;
        }
        if (k < 7) continue;
        books[nbooks++] = (book){.id = atoi(fl[0]), .date = atoi(fl[1]), .lang = fl[2], .shelves = fl[3], .title = fl[4], .author = fl[5], .subjects = fl[6]};
    }
    if (ended != nbooks || !nbooks) { cat_free(); return -1; }
    for (int i = 1; i < nbooks; i++) if (books[i].id < books[i - 1].id) { qsort(books, nbooks, sizeof *books, by_id); break; }

    /* shelves with the most books first, and the marks changed to match */
    int count[MAX_SHELVES] = {0}, map[MAX_SHELVES] = {0};
    shelf was[MAX_SHELVES];
    for (int i = 0; i < nbooks; i++) for (char *c = books[i].shelves; *c; c++) { int s = (unsigned char)*c - SHELF_CHAR; if (s >= 0 && s < nshelves) count[s]++; }
    for (int i = 0; i < nshelves; i++) shelves[i].n = count[i];
    memcpy(was, shelves, sizeof was);
    qsort(shelves, nshelves, sizeof *shelves, shelf_more);
    int classics = -1;
    for (int i = 0; i < nshelves; i++) {
        for (int j = 0; j < nshelves; j++) if (!strcmp(was[i].name, shelves[j].name)) map[i] = j;
        if (!strcmp(shelves[i].name, "Classics of Literature")) classics = i;
    }
    for (int i = 0; i < nbooks; i++) {
        for (char *c = books[i].shelves; *c; c++) {
            int s = (unsigned char)*c - SHELF_CHAR;
            *c = (char)(SHELF_CHAR + (s >= 0 && s < nshelves ? map[s] : 0));
            if (*c - SHELF_CHAR == classics) books[i].rank = 1;
        }
        for (const char *s = books[i].lang; *s; s += strcspn(s, ";"), s += strspn(s, "; ")) {
            char code[8];
            int j = 0;
            snprintf(code, sizeof code, "%.*s", (int)strcspn(s, "; "), s);
            while (j < nlangs && strcmp(langs[j].code, code)) j++;
            if (j == nlangs && nlangs < MAX_LANGS) { langs[nlangs].n = 0; snprintf(langs[nlangs++].code, 8, "%s", code); }
            if (j < nlangs) langs[j].n++;
        }
    }
    qsort(langs, nlangs, sizeof *langs, lang_more);
    for (int i = 0; i < NSTARTERS; i++) { book *b = cat_find(starters[i]); if (b) b->rank = 2; }
    cat_count();
    return 0;
}

/* ---- names -------------------------------------------------------------------- */

/* "Wells, H. G. (Herbert George), 1866-1946" from s up to e, as "H. G. Wells". */
static void person(const char *s, const char *e, char *out, int n) {
    char t[400], *part[8], last[160];
    int k = 0, np = 0, depth = 0;
    for (; s < e && k < (int)sizeof t - 1; s++) { /* without what is in brackets */
        if (*s == '(' || *s == '[') depth++;
        else if ((*s == ')' || *s == ']') && depth) depth--;
        else if (!depth && !(*s == ' ' && k && t[k - 1] == ' ')) t[k++] = *s;
    }
    t[k] = 0;
    for (char *p = t; p && np < 8;) {
        char *c = strchr(p, ',');
        if (c) *c = 0;
        while (*p == ' ') p++;
        for (char *z = p + strlen(p); z > p && z[-1] == ' ';) *--z = 0;
        int digits = 0;
        for (char *z = p; *z; z++) digits |= isdigit((unsigned char)*z);
        if (*p && !(np && digits) && strncmp(p, "active ", 7)) part[np++] = p;
        p = c ? c + 1 : 0;
    }
    if (!np) { snprintf(out, n, "%s", ""); return; }
    snprintf(last, sizeof last, "%s", part[0]);
    if (np > 1 && !strstr(part[1], " of ") && !islower((unsigned char)part[1][0])) snprintf(out, n, "%s %s", part[1], last);
    else snprintf(out, n, "%s", last);
    for (int i = 2; i < np; i++) if (!strcmp(part[i], "Jr.") || !strcmp(part[i], "Sr.")) { size_t l = strlen(out); snprintf(out + l, n - l, " %s", part[i]); }
}

/* Who wrote it. With others set, the people with another part in it, such
 * as "George Makepeace Towle (translator)". */
static void people(const book *b, int others, char *out, int n) {
    const char *s = b->author;
    int found = 0;
    *out = 0;
    for (; *s; s += strcspn(s, ";"), s += strspn(s, "; ")) {
        const char *e = s + strcspn(s, ";"), *role = memchr(s, '[', e - s);
        if (!role != !others) continue;
        char name[200], bit[260];
        person(s, e, name, sizeof name);
        if (!name[0]) continue;
        if (role) {
            int l = (int)strcspn(role + 1, "];");
            snprintf(bit, sizeof bit, "%s (%c%.*s)", name, tolower((unsigned char)role[1]), l > 1 ? l - 1 : 0, role + 2);
        } else snprintf(bit, sizeof bit, "%s", name);
        size_t l = strlen(out);
        if (l + strlen(bit) + 3 > (size_t)n) break;
        snprintf(out + l, n - l, "%s%s", l ? ", " : "", bit);
        found++;
    }
    if (!found && !others && b->author[0]) person(b->author, b->author + strcspn(b->author, ";"), out, n);
}

/* ---- searching and sorting ----------------------------------------------------- */

/* Latin letters without their accents, from U+00C0 to U+017F. */
static const char fold_1[] = "aaaaaaaceeeeiiiidnooooo ouuuuytsaaaaaaaceeeeiiiidnooooo ouuuuyty";
static const char fold_2[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
                             "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

/* s for comparing: lower case, no accents or apostrophes, and one space for
 * anything else that isn't a letter or digit. Returns the length. */
static int fold(const char *s, char *out, int n) {
    int k = 0;
    for (; *s && k < n - 2; s++) {
        unsigned char c = (unsigned char)*s, d = (unsigned char)s[1];
        if (c >= 'A' && c <= 'Z') out[k++] = (char)(c + 32);
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[k++] = (char)c;
        else if (c == '\'') continue;
        else if (c == 0xC2 && (d & 0xC0) == 0x80) { if (k && out[k - 1] != ' ') out[k++] = ' '; s++; } /* signs such as £ */
        else if (c == 0xC3 && (d & 0xC0) == 0x80) { out[k++] = fold_1[d & 63]; s++; }
        else if ((c == 0xC4 || c == 0xC5) && (d & 0xC0) == 0x80) { out[k++] = fold_2[(c - 0xC4) * 64 + (d & 63)]; s++; }
        else if (c == 0xE2 && d == 0x80) { /* quotes and dashes */
            if ((unsigned char)s[2] != 0x99 && (unsigned char)s[2] != 0x98 && k && out[k - 1] != ' ') out[k++] = ' ';
            if (!s[2]) break;
            s += 2;
        } else if (c >= 0x80) out[k++] = (char)c;
        else if (k && out[k - 1] != ' ') out[k++] = ' ';
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    return k;
}

/* fold for names, with initials joined on the end: "wells h g herbert
 * george hg", so both "h g wells" and "hg wells" find him. */
static void fold_names(const char *s, char *out, int n) {
    char joined[200];
    int k = fold(s, out, n), j = 0, run = 0;
    for (char *p = out; *p;) {
        int l = (int)strcspn(p, " ");
        if (l == 1 && isalpha((unsigned char)*p) && j < (int)sizeof joined - 3) { if (!run) joined[j++] = ' '; joined[j++] = *p; run = 1; }
        else run = 0;
        p += l;
        while (*p == ' ') p++;
    }
    joined[j] = 0;
    if (k + j < n) memcpy(out + k, joined, j + 1);
}

/* Whether a word in s starts with w. With whole set, or for a single letter,
 * whether one is w. */
static int word_in(const char *s, const char *w, int whole) {
    size_t l = strlen(w);
    whole |= l == 1; /* an initial, or "a" */
    for (const char *p = s; (p = strstr(p, w)); p++) if ((p == s || p[-1] == ' ') && (!whole || !p[l] || p[l] == ' ')) return 1;
    return 0;
}

#define WORDS 8
typedef struct { char all[160], w[WORDS][40]; int n; } query;
static void query_read(const char *s, query *q) {
    memset(q, 0, sizeof *q);
    fold(s, q->all, sizeof q->all);
    for (const char *p = q->all; *p && q->n < WORDS;) {
        int l = (int)strcspn(p, " ");
        snprintf(q->w[q->n++], sizeof q->w[0], "%.*s", l, p);
        p += l;
        while (*p == ' ') p++;
    }
}

/* How well a book fits: 0 not at all, up to 7 for its exact title. */
static int query_score(const query *q, const book *b) {
    char t[900], a[3000], s[1200];
    int in_t = 0, in_a = 0, in_s = 0, surname = 0;
    fold(b->title, t, sizeof t);
    fold_names(b->author, a, sizeof a);
    unsigned missing = 0;
    for (int i = 0; i < q->n; i++) {
        int x = word_in(t, q->w[i], 0), y = word_in(a, q->w[i], 0);
        in_t += x;
        in_a += y;
        if (!x && !y) missing |= 1u << i;
    }
    if (missing) {
        fold(b->subjects, s, sizeof s);
        for (int i = 0; i < q->n; i++) if (missing >> i & 1) { if (!word_in(s, q->w[i], 0)) return 0; in_s++; }
        return 1;
    }
    if (!strcmp(t, q->all)) return 7;
    if (in_a) {
        char l[200];
        size_t c = strcspn(b->author, ",;");
        snprintf(s, sizeof s, "%.*s", (int)(c < 190 ? c : 190), b->author);
        fold(s, l, sizeof l);
        for (int i = 0; i < q->n; i++) surname |= word_in(l, q->w[i], 1);
    }
    if (surname && in_a == q->n) return 5;
    if (surname && in_t < q->n) return 6; /* some words from the title and some from the author's name */
    size_t ql = strlen(q->all);
    const char *tt = !strncmp(t, "the ", 4) ? t + 4 : !strncmp(t, "a ", 2) ? t + 2 : !strncmp(t, "an ", 3) ? t + 3 : t;
    if (in_t == q->n && (!strncmp(t, q->all, ql) || !strncmp(tt, q->all, ql))) return b->rank == 2 ? 6 : 4;
    if (in_t == q->n) return strstr(t, q->all) ? 3 : 2;
    return 2;
}

enum { FROM_ALL, FROM_STARTERS, FROM_MINE, FROM_SHELF, FROM_AUTHOR, FROM_QUEUE /* the app lists that one */ };
enum { SORT_BEST, SORT_TITLE, SORT_AUTHOR, SORT_NEWEST, SORTS };

typedef struct { int book; unsigned score; char key[24]; } sort_row;

static int row_cmp(const void *a, const void *b) {
    const sort_row *x = a, *y = b;
    int c = x->key[0] || y->key[0] ? strncmp(x->key, y->key, sizeof x->key) : 0;
    if (!c && x->score != y->score) c = x->score < y->score ? 1 : -1;
    return c ? c : x->book - y->book;
}

/* What a title or name is filed under: no leading article. */
static void file_key(const char *s, char *out, int n) {
    char t[80];
    fold(s, t, sizeof t);
    const char *p = !strncmp(t, "the ", 4) ? t + 4 : !strncmp(t, "a ", 2) ? t + 2 : !strncmp(t, "an ", 3) ? t + 3 : t;
    snprintf(out, n, "%s", *p ? p : "~");
}

static int same_author(const book *a, const book *b) {
    size_t l = strcspn(a->author, ";[");
    while (l && a->author[l - 1] == ' ') l--;
    return l && !strncmp(a->author, b->author, l) && (!b->author[l] || b->author[l] == ';' || b->author[l] == ' ');
}

/* The books from one place, in the language chosen, that fit words, in
 * order. Makes *rows, which the caller frees, and returns how many. */
static int cat_list(int from, int arg, const char *words, int sort, int **rows) {
    query q;
    query_read(words ? words : "", &q);
    *rows = 0;
    if (words && words[0] && !q.n) return 0;
    if (from == FROM_STARTERS) {
        if (!(*rows = malloc(sizeof **rows * NSTARTERS))) return 0;
        int n = 0;
        for (int i = 0; i < NSTARTERS; i++) { book *b = cat_find(starters[i]); if (b) (*rows)[n++] = (int)(b - books); }
        return n;
    }
    sort_row *r = malloc(sizeof *r * (nbooks ? nbooks : 1));
    if (!r) return 0;
    int n = 0;
    for (int i = 0; i < nbooks; i++) {
        const book *b = &books[i];
        if (from == FROM_MINE ? !b->owned : !lang_has(b->lang, lang_now)) continue;
        if (from == FROM_SHELF && !strchr(b->shelves, SHELF_CHAR + arg)) continue;
        if (from == FROM_AUTHOR && !same_author(&books[arg], b)) continue;
        int fit = q.n ? query_score(&q, b) : 0;
        if (q.n && !fit) continue;
        r[n].book = i;
        r[n].key[0] = 0;
        r[n].score = sort == SORT_NEWEST ? (unsigned)b->date : (unsigned)(fit * 4 + b->rank);
        if (sort == SORT_TITLE) file_key(b->title, r[n].key, sizeof r[n].key);
        if (sort == SORT_AUTHOR) file_key(b->author, r[n].key, sizeof r[n].key);
        n++;
    }
    qsort(r, n, sizeof *r, row_cmp);
    if ((*rows = malloc(sizeof **rows * (n ? n : 1)))) for (int i = 0; i < n; i++) (*rows)[i] = r[i].book;
    else n = 0;
    free(r);
    return n;
}

/* The first row filed under letter or later, for a list by title or author. */
static int cat_jump(const int *rows, int n, int sort, char letter) {
    for (int i = 0; i < n; i++) {
        char k[24];
        file_key(sort == SORT_AUTHOR ? books[rows[i]].author : books[rows[i]].title, k, sizeof k);
        if (strncmp(k, &letter, 1) >= 0) return i;
    }
    return n ? n - 1 : 0;
}

/* ---- files -------------------------------------------------------------------- */

/* "Pride and Prejudice - Jane Austen (pg1342).epub", without what a FAT
 * drive forbids. The number is how the app knows the book again. */
static void cat_file_name(const book *b, char *out, int n) {
    char who[300], raw[1200], name[100];
    people(b, 0, who, sizeof who);
    who[strcspn(who, ",")] = 0;
    char title[72];
    snprintf(title, sizeof title, "%s", b->title);
    cat_tidy(title, 0);
    snprintf(raw, sizeof raw, "%s%s%s", title, who[0] ? " - " : "", who);
    int k = 0;
    for (const char *c = raw; *c && k < (int)sizeof name - 1; c++) {
        if ((unsigned char)*c < ' ' || strchr("\"*/:<>?\\|", *c)) { if (k && name[k - 1] != ' ') name[k++] = ' '; }
        else if (!(*c == ' ' && k && name[k - 1] == ' ') && (k || *c != '.')) name[k++] = *c;
    }
    name[k] = 0;
    cat_tidy(name, 0);
    snprintf(out, n, "%s (pg%d).epub", name[0] ? name : "Book", b->id);
}

/* The number in such a file name, or 0. */
static int cat_file_id(const char *name) {
    const char *p = strrchr(name, '(');
    int id = 0, used = 0;
    return p && sscanf(p, "(pg%d).epub%n", &id, &used) == 1 && used && !p[used] ? id : 0;
}
#endif
