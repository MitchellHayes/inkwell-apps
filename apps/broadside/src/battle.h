/* battle.h: the rules of the game and the Kindle's own player. No screen, no
 * network. Squares are 0 to 99, row by row. */
#ifndef BATTLE_H
#define BATTLE_H
#include <stdint.h>
#include <string.h>

#define N 10
#define CELLS (N * N)
#define SHIPS 5
#define ALL_SUNK 31
static const int SIZE[SHIPS] = {5, 4, 3, 3, 2};
static const char *const SHIP[SHIPS] = {"Carrier", "Battleship", "Cruiser", "Submarine", "Destroyer"};
enum { MISS, HIT, SUNK };

typedef struct { uint8_t at[SHIPS], down[SHIPS]; } fleet; /* the top or left square, and 1 for upright */

static uint64_t rng_s = 88172645463325252ull;
static void rng_seed(uint64_t s) { rng_s = s ? s : 1; }
static uint64_t rng(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 7; rng_s ^= rng_s << 17; return rng_s; }
static int below(int n) { return (int)((rng() >> 11) % (unsigned)n); }

static int fits(int ship, int at, int down) {
    return at >= 0 && at < CELLS && (down ? at / N : at % N) + SIZE[ship] <= N;
}
static int square(int at, int down, int i) { return at + i * (down ? N : 1); }
static int covers(const fleet *f, int ship, int s) {
    for (int i = 0; i < SIZE[ship]; i++) if (square(f->at[ship], f->down[ship], i) == s) return 1;
    return 0;
}
/* The ship on a square, among those in mask, or -1. */
static int ship_at(const fleet *f, int mask, int s) {
    for (int k = 0; k < SHIPS; k++) if (mask >> k & 1 && covers(f, k, s)) return k;
    return -1;
}
/* Whether a ship may lie here: on the board, and clear of the others in mask. */
static int clear_for(const fleet *f, int mask, int ship, int at, int down) {
    if (!fits(ship, at, down)) return 0;
    for (int i = 0; i < SIZE[ship]; i++)
        if (ship_at(f, mask & ~(1 << ship), square(at, down, i)) >= 0) return 0;
    return 1;
}
static int fleet_ok(const fleet *f) {
    for (int k = 0; k < SHIPS; k++)
        if (f->down[k] > 1 || !clear_for(f, (1 << k) - 1, k, f->at[k], f->down[k])) return 0;
    return 1;
}
static void fleet_random(fleet *f) {
    for (int k = 0; k < SHIPS; k++) {
        int at, down;
        do { at = below(CELLS); down = below(2); } while (!clear_for(f, (1 << k) - 1, k, at, down));
        f->at[k] = (uint8_t)at;
        f->down[k] = (uint8_t)down;
    }
}

/* What shot n did, worked out from the shots up to it, so asking twice
 * always gives the same answer. *ship is set for a hit. */
static int shot_result(const fleet *f, const uint8_t *shots, int n, int *ship) {
    int k = ship_at(f, ALL_SUNK, shots[n]), hits = 0;
    if (ship) *ship = k;
    if (k < 0) return MISS;
    for (int i = 0; i <= n; i++) hits += covers(f, k, shots[i]);
    return hits == SIZE[k] ? SUNK : HIT;
}
static int ships_sunk(const fleet *f, const uint8_t *shots, int n) {
    int hits[SHIPS] = {0}, m = 0;
    for (int i = 0; i < n; i++) { int k = ship_at(f, ALL_SUNK, shots[i]); if (k >= 0) hits[k]++; }
    for (int k = 0; k < SHIPS; k++) if (hits[k] == SIZE[k]) m |= 1 << k;
    return m;
}
static int already(const uint8_t *shots, int n, int s) {
    for (int i = 0; i < n; i++) if (shots[i] == s) return 1;
    return 0;
}

/* The Kindle's next shot. It counts every way the ships still afloat could
 * lie, given only the answers so far, and takes the busiest square. Lines
 * through a fresh hit count far more, so it finishes what it finds. */
static int kindle_shot(const fleet *f, const uint8_t *shots, int n) {
    uint8_t seen[CELLS] = {0}; /* 1 can't hold a ship still afloat, 2 a hit on one that is */
    long heat[CELLS] = {0};
    int down = ships_sunk(f, shots, n);
    for (int i = 0; i < n; i++) {
        int k = ship_at(f, ALL_SUNK, shots[i]);
        seen[shots[i]] = k >= 0 && !(down >> k & 1) ? 2 : 1;
    }
    for (int k = 0; k < SHIPS; k++) {
        if (down >> k & 1) continue;
        for (int at = 0; at < CELLS; at++)
            for (int d = 0; d < 2; d++) {
                if (!fits(k, at, d)) continue;
                long w = 1;
                for (int i = 0; i < SIZE[k] && w; i++) {
                    int s = seen[square(at, d, i)];
                    if (s == 1) w = 0;
                    else if (s == 2) w *= 25;
                }
                for (int i = 0; i < SIZE[k] && w; i++) if (!seen[square(at, d, i)]) heat[square(at, d, i)] += w;
            }
    }
    int best = -1, ties = 0;
    for (int s = 0; s < CELLS; s++) {
        if (seen[s]) continue;
        if (best < 0 || heat[s] > heat[best]) { best = s; ties = 1; }
        else if (heat[s] == heat[best] && below(++ties) == 0) best = s;
    }
    return best;
}
#endif
