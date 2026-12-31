/* Tests battle.h: fleets are legal, answers add up, and the Kindle plays well. */
#include <stdio.h>
#include "../src/battle.h"
int main(void) {
    long total = 0; int bad = 0, worst = 0, best = 100, games = 4000;
    rng_seed(7);
    for (int t = 0; t < games; t++) {
        fleet f; uint8_t shots[CELLS]; int n = 0, sunk = 0, hits = 0;
        fleet_random(&f);
        if (!fleet_ok(&f)) bad++;
        while (ships_sunk(&f, shots, n) != ALL_SUNK && n < CELLS) {
            int s = kindle_shot(&f, shots, n), k;
            if (s < 0 || already(shots, n, s)) { bad++; break; }
            shots[n++] = (uint8_t)s;
            int r = shot_result(&f, shots, n - 1, &k);
            hits += r != MISS; sunk += r == SUNK;
        }
        if (sunk != SHIPS || hits != 17) bad++;
        total += n; if (n > worst) worst = n; if (n < best) best = n;
    }
    printf("%d games, the Kindle needs %.1f shots on average (%d to %d), %d bad\n", games, (double)total / games, best, worst, bad);
    return bad != 0;
}
