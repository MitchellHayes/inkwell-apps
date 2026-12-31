/* engine.h: makes, solves and grades Sudoku puzzles. No drawing, no files and
 * no allocation, so the tests and the app share it as it is.
 *
 * A puzzle's level is the hardest step a person needs to finish it, not how
 * many clues it has:
 *   Easy    a digit has only one place left in a box, row or column
 *   Medium  also squares with only one digit left
 *   Hard    also locked candidates and pairs
 *   Expert  also triples, X-wings and Y-wings
 * Every puzzle can be finished by those steps alone. Each of them is sound,
 * so finishing by them also proves the puzzle has a single solution. */
#ifndef ENGINE_H
#define ENGINE_H
#include <stdint.h>
#include <string.h>

enum { EASY, MEDIUM, HARD, EXPERT, LEVELS, BEYOND = LEVELS };
#define ALL 0x1FF

static uint8_t unit[27][9];     /* rows, columns, boxes */
static uint8_t sees[81][20];    /* the squares that share a unit with each */

static int bits(int m) { return __builtin_popcount((unsigned)m); }
static int low(int m) { return __builtin_ctz((unsigned)m); }
static int box_of(int s) { return s / 27 * 3 + s % 9 / 3; }
static int related(int a, int b) { return a != b && (a / 9 == b / 9 || a % 9 == b % 9 || box_of(a) == box_of(b)); }

static void engine_init(void) {
    for (int i = 0; i < 9; i++)
        for (int k = 0; k < 9; k++) {
            unit[i][k] = (uint8_t)(i * 9 + k);
            unit[9 + i][k] = (uint8_t)(k * 9 + i);
            unit[18 + i][k] = (uint8_t)(i / 3 * 27 + i % 3 * 3 + k / 3 * 9 + k % 3);
        }
    for (int a = 0; a < 81; a++)
        for (int b = 0, n = 0; b < 81; b++) if (related(a, b)) sees[a][n++] = (uint8_t)b;
}

static uint64_t rng_state = 0x9E3779B97F4A7C15ull;
static void rng_seed(uint64_t s) { rng_state = s ? s : 1; }
static unsigned rng_below(unsigned n) {
    rng_state ^= rng_state << 13; rng_state ^= rng_state >> 7; rng_state ^= rng_state << 17;
    return (unsigned)((rng_state * 0x2545F4914F6CDD1Dull) >> 33) % n;
}
static void shuffle(uint8_t *a, int n) {
    for (int i = n - 1; i > 0; i--) { int j = (int)rng_below((unsigned)i + 1); uint8_t t = a[i]; a[i] = a[j]; a[j] = t; }
}

/* ---- by search: any solution, and whether there is only one ---------------- */

static int search_steps;
static int search(uint8_t *v, int limit, uint8_t *out, int found) {
    int best = -1, best_m = 0, best_n = 10;
    search_steps++;
    for (int s = 0; s < 81 && best_n > 1; s++) {
        if (v[s]) continue;
        int m = ALL;
        for (int i = 0; i < 20; i++) if (v[sees[s][i]]) m &= ~(1 << (v[sees[s][i]] - 1));
        int n = bits(m);
        if (n < best_n) { best = s; best_m = m; best_n = n; }
        if (!n) return found;
    }
    if (best < 0) { if (out && !found) memcpy(out, v, 81); return found + 1; }
    uint8_t d[9];
    int n = 0;
    for (int m = best_m; m; m &= m - 1) d[n++] = (uint8_t)(low(m) + 1);
    shuffle(d, n);
    for (int i = 0; i < n && found < limit; i++) { v[best] = d[i]; found = search(v, limit, out, found); }
    v[best] = 0;
    return found;
}
/* How many solutions a puzzle has, counting no further than limit. The first
 * goes to out. */
static int solve(const uint8_t *puzzle, int limit, uint8_t *out) {
    uint8_t v[81];
    memcpy(v, puzzle, 81);
    for (int s = 0; s < 81; s++)
        for (int i = 0; v[s] && i < 20; i++) if (v[sees[s][i]] == v[s]) return 0;
    return search(v, limit, out, 0);
}

/* ---- by reasoning, as a person would ------------------------------------------ */

typedef struct { uint8_t v[81]; uint16_t c[81]; int left; } work; /* c: the digits still possible */

static void put(work *w, int s, int d) {
    w->v[s] = (uint8_t)(d + 1);
    w->c[s] = 0;
    w->left--;
    for (int i = 0; i < 20; i++) w->c[sees[s][i]] &= (uint16_t)~(1 << d);
}
static int drop(work *w, int s, int m) {
    if (!(w->c[s] & m)) return 0;
    w->c[s] &= (uint16_t)~m;
    return 1;
}
/* Which of a unit's nine places can still take digit d. */
static int places(const work *w, int u, int d) {
    int m = 0;
    for (int k = 0; k < 9; k++) m |= (w->c[unit[u][k]] >> d & 1) << k;
    return m;
}

static int hidden_single(work *w) {
    int did = 0;
    for (int u = 26; u >= 0; u--)
        for (int d = 0; d < 9; d++) {
            int m = places(w, u, d);
            if (bits(m) == 1) { put(w, unit[u][low(m)], d); did = 1; }
        }
    return did;
}
static int naked_single(work *w) {
    int did = 0;
    for (int s = 0; s < 81; s++) if (bits(w->c[s]) == 1) { put(w, s, low(w->c[s])); did = 1; }
    return did;
}
/* A digit's places in one unit that all lie in a second unit rule it out of
 * the rest of the second. */
static int locked(work *w) {
    int did = 0;
    for (int d = 0; d < 9; d++)
        for (int u = 0; u < 27; u++) {
            int m = places(w, u, d);
            if (bits(m) < 2 || bits(m) > 3) continue;
            int a = unit[u][low(m)], row = 1, col = 1, box = 1;
            for (int r = m; r; r &= r - 1) {
                int s = unit[u][low(r)];
                row &= s / 9 == a / 9; col &= s % 9 == a % 9; box &= box_of(s) == box_of(a);
            }
            int other = u >= 18 ? (row ? a / 9 : col ? 9 + a % 9 : -1) : box ? 18 + box_of(a) : -1;
            for (int k = 0; other >= 0 && k < 9; k++) {
                int s = unit[other][k], in = 0;
                for (int j = 0; j < 9; j++) in |= unit[u][j] == s;
                if (!in) did |= drop(w, s, 1 << d);
            }
        }
    return did;
}
/* n squares of a unit that hold only n digits between them (naked), or n
 * digits with only n places between them (hidden). */
static int subsets(work *w, int n) {
    int did = 0;
    for (int u = 0; u < 27; u++) {
        int open = 0, digits = 0, at[9];
        for (int k = 0; k < 9; k++) if (w->c[unit[u][k]]) { open |= 1 << k; digits |= w->c[unit[u][k]]; }
        for (int d = 0; d < 9; d++) at[d] = places(w, u, d);
        for (int m = 1; m < 512; m++) {
            if (bits(m) != n) continue;
            if ((m & open) == m && bits(open) > n) {
                int have = 0;
                for (int r = m; r; r &= r - 1) have |= w->c[unit[u][low(r)]];
                if (bits(have) == n)
                    for (int k = 0; k < 9; k++) if (!(m >> k & 1)) did |= drop(w, unit[u][k], have);
            }
            if ((m & digits) == m && bits(digits) > n) {
                int where = 0;
                for (int r = m; r; r &= r - 1) where |= at[low(r)];
                if (bits(where) == n)
                    for (int r = where; r; r &= r - 1) did |= drop(w, unit[u][low(r)], ALL & ~m);
            }
            if (did) return 1; /* the tables above are out of date now */
        }
    }
    return did;
}
static int x_wing(work *w) {
    int did = 0;
    for (int d = 0; d < 9; d++)
        for (int way = 0; way < 2; way++)
            for (int a = 0; a < 9; a++) {
                int m = places(w, way * 9 + a, d);
                if (bits(m) != 2) continue;
                for (int b = a + 1; b < 9; b++) {
                    if (places(w, way * 9 + b, d) != m) continue;
                    for (int r = m; r; r &= r - 1)
                        for (int k = 0; k < 9; k++)
                            if (k != a && k != b) did |= drop(w, unit[(1 - way) * 9 + low(r)][k], 1 << d);
                    if (did) return 1;
                }
            }
    return 0;
}
/* A square with digits xy that sees one with xz and one with yz: whatever it
 * holds, z is in one of the other two. */
static int y_wing(work *w) {
    for (int p = 0; p < 81; p++) {
        if (bits(w->c[p]) != 2) continue;
        for (int i = 0; i < 20; i++) {
            int a = sees[p][i];
            if (bits(w->c[a]) != 2 || bits(w->c[a] & w->c[p]) != 1) continue;
            for (int j = i + 1; j < 20; j++) {
                int b = sees[p][j], z = w->c[a] & w->c[b];
                if (bits(w->c[b]) != 2 || bits(z) != 1 || (z & w->c[p]) || (w->c[a] ^ w->c[b]) != w->c[p]) continue;
                int did = 0;
                for (int k = 0; k < 20; k++) { int s = sees[a][k]; if (s != b && related(s, b)) did |= drop(w, s, z); }
                if (did) return 1;
            }
        }
    }
    return 0;
}

/* The hardest level of step the puzzle needs, trying nothing harder than
 * most. BEYOND if those steps don't finish it. */
static int grade(const uint8_t *puzzle, int most) {
    work w = {{0}, {0}, 81};
    int need = EASY;
    for (int s = 0; s < 81; s++) w.c[s] = ALL;
    for (int s = 0; s < 81; s++)
        if (puzzle[s]) {
            if (!(w.c[s] >> (puzzle[s] - 1) & 1)) return BEYOND;
            put(&w, s, puzzle[s] - 1);
        }
    while (w.left) {
        if (hidden_single(&w)) continue;
        int l = MEDIUM;
        if (most < l) return BEYOND;
        if (naked_single(&w)) { if (need < l) need = l; continue; }
        if (most < ++l) return BEYOND;
        if (locked(&w) || subsets(&w, 2)) { if (need < l) need = l; continue; }
        if (most < ++l) return BEYOND;
        if (subsets(&w, 3) || x_wing(&w) || y_wing(&w)) { need = l; continue; }
        return BEYOND;
    }
    return need;
}

static int clues(const uint8_t *p) { int n = 0; for (int s = 0; s < 81; s++) n += p[s] != 0; return n; }

/* One try at a puzzle: a full grid, then clues taken away two at a time,
 * opposite each other, for as long as the steps of this level finish it.
 * Returns the level it came out as. */
static int attempt(int level, uint8_t *puzzle, uint8_t *solution) {
    static const int stop[LEVELS] = {38, 30, 25, 17};
    uint8_t order[41];
    memset(puzzle, 0, 81);
    solve(puzzle, 1, solution);
    memcpy(puzzle, solution, 81);
    for (int i = 0; i < 41; i++) order[i] = (uint8_t)i;
    shuffle(order, 41);
    for (int i = 0, n = 81; i < 41 && n > stop[level]; i++) {
        int a = order[i], b = 80 - a;
        puzzle[a] = puzzle[b] = 0;
        if (grade(puzzle, level) == BEYOND) { puzzle[a] = solution[a]; puzzle[b] = solution[b]; }
        else n -= a == b ? 1 : 2;
    }
    return grade(puzzle, level);
}

/* Makes a puzzle that needs exactly this level. Returns the tries it took. */
static int make_puzzle(int level, uint8_t *puzzle, uint8_t *solution) {
    int tries = 1;
    while (attempt(level, puzzle, solution) != level) tries++;
    return tries;
}
#endif
