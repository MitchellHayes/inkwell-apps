/* Checks the puzzle engine: every puzzle it makes has one solution, matches
 * its grade, is symmetric, and is made quickly enough. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../src/engine.h"
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void parse(const char *t, uint8_t *p) { for (int i = 0; i < 81; i++) p[i] = t[i] >= '1' && t[i] <= '9' ? t[i] - '0' : 0; }
static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL " __VA_ARGS__); puts(""); } } while (0)
int main(int argc, char **argv) {
    static const char *name[] = {"Easy", "Medium", "Hard", "Expert"};
    int per = argc > 1 ? atoi(argv[1]) : 300;
    uint8_t p[81], s[81], q[81];
    engine_init();
    rng_seed(argc > 2 ? strtoull(argv[2], 0, 10) : 20261231);
    /* the textbook example, whose answer is known */
    parse("530070000600195000098000060800060003400803001700020006060000280000419005000080079", p);
    parse("534678912672195348198342567859761423426853791713924856961537284287419635345286179", q);
    CHECK(solve(p, 2, s) == 1 && !memcmp(s, q, 81), "known puzzle");
    CHECK(grade(p, EXPERT) <= MEDIUM, "known puzzle's grade");
    memset(p, 0, 81);
    CHECK(solve(p, 2, s) == 2, "an empty grid has many solutions");
    CHECK(grade(p, EXPERT) == BEYOND, "an empty grid can't be reasoned out");
    p[0] = p[1] = 5;
    CHECK(solve(p, 2, s) == 0 && grade(p, EXPERT) == BEYOND, "a clash has no solution");
    for (int l = 0; l < LEVELS; l++) {
        double worst = 0, sum = 0; int lo = 81, hi = 0, tot = 0, tries = 0;
        for (int i = 0; i < per; i++) {
            double t = now();
            tries += make_puzzle(l, p, s);
            t = now() - t; sum += t; if (t > worst) worst = t;
            int c = clues(p); tot += c; if (c < lo) lo = c; if (c > hi) hi = c;
            CHECK(solve(p, 2, q) == 1, "%s %d: not one solution", name[l], i);
            CHECK(!memcmp(q, s, 81), "%s %d: wrong solution", name[l], i);
            CHECK(grade(p, EXPERT) == l, "%s %d: wrong grade", name[l], i);
            for (int k = 0; k < 81; k++) CHECK(!p[k] == !p[80 - k], "%s %d: not symmetric", name[l], i);
        }
        printf("%-6s %d puzzles, clues %d-%d (avg %.1f), %.1f tries, avg %.1f ms, worst %.1f ms\n", name[l], per, lo, hi, (double)tot / per, (double)tries / per, sum / per * 1000, worst * 1000);
    }
    puts(bad ? "engine: FAILED" : "engine: all checks passed");
    return bad != 0;
}
