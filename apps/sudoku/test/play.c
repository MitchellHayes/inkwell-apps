/* Plays the real app without a Kindle: taps go in as events, and the screen
 * driver is a stand-in that copies each update onto a pretend panel, the way
 * the real one does. If a change is ever drawn but not sent, the panel and
 * the page differ and the test says so. Writes PGM pictures on request. */
#include <stdarg.h>
#define NO_MAIN
#ifdef __arm__
#define VA_START(a) va_start(a, request)
#else
#define VA_START(a) va_start(a, req)
#endif
#define SAVE_DIR "/tmp/sudoku-test"
#include "../src/sudoku.c"
static unsigned char *panel;
static int bad, updates, flashes, checks;
/* updates on the board that nothing has waited for yet, and the outline ghosts */
static struct mxcfb_rect flight[256];
static int nflight, overlaps;
static unsigned char *ghost, *quick; /* 1 where black went to white without a flash, and where the ink was only a press (A2) */
#ifdef __GLIBC__
int ioctl(int fd, unsigned long req, ...) {
#else /* musl's takes an int */
int ioctl(int fd, int request, ...) {
    unsigned req = (unsigned)request;
#endif
    va_list a; VA_START(a); void *p = va_arg(a, void *); va_end(a);
    (void)fd;
    if (req == MXCFB_SEND_UPDATE_PW4) {
        struct mxcfb_update_data_pw4 *u = p;
        updates++;
        if (u->waveform == WF_GC16 && u->mode) flashes++;
        if (!choosing && u->region.top >= GY - 3 && u->region.top + u->region.height <= GY + 9 * CELL + 3) {
            struct mxcfb_rect n = u->region;
            for (int i = 0; i < nflight; i++)
                if (n.left < flight[i].left + flight[i].width && flight[i].left < n.left + n.width &&
                    n.top < flight[i].top + flight[i].height && flight[i].top < n.top + n.height && u->waveform != 6) overlaps++;
            if (nflight < 256) flight[nflight++] = n;
        }
        for (unsigned y = u->region.top; y < u->region.top + u->region.height; y++)
            for (unsigned x = u->region.left; x < u->region.left + u->region.width; x++) {
                size_t k = (size_t)y * W + x;
                if (u->waveform == 6) { if (panel[k] != fb[(size_t)y * PITCH + x]) quick[k] ^= 1; continue; }
                if (u->waveform == WF_GC16 && u->mode) ghost[k] = 0;
                else if (!quick[k] && panel[k] < 0x40 && fb[(size_t)y * PITCH + x] > 0xC0) ghost[k] = 1;
                quick[k] = 0;
            }
        for (unsigned y = u->region.top; y < u->region.top + u->region.height; y++)
            memcpy(panel + y * W + u->region.left, fb + y * PITCH + u->region.left, u->region.width);
        return 0;
    }
    if (req == MXCFB_WAIT_FOR_UPDATE_COMPLETE) { nflight = 0; return 0; }
    errno = ENOTTY;
    return -1;
}
static void expect(int ok, const char *what) { checks++; if (!ok) { bad++; printf("FAIL %s\n", what); } }
static void same_panel(const char *what) { expect(!memcmp(panel, fb, (size_t)W * H), what); }
static int tap(int x, int y) {
    app_event((event){EV_DOWN, x, y, x, y});
    int r = app_event((event){EV_TAP, x, y, x, y});
    same_panel("the panel shows what was drawn");
    expect(!pressed.px, "nothing stays pressed");
    int g = 0;
    for (int py = GY; !choosing && py < H; py++) for (int px = 0; px < W && (py < SAY_Y || py >= SAY_Y + SAY_H); px++) g += ghost[py * W + px];
    expect(!g, "no ghost is left on the board, the keys or the buttons");
    expect(!overlaps, "no board update lands on another");
    overlaps = 0;
    return r;
}
static int tap_r(rect r) { return tap(r.x + r.w / 2, r.y + r.h / 2); }
static const char *dir;
static void picture(const char *name) {
    if (!dir) return;
    char p[300]; snprintf(p, sizeof p, "%s/%s.pgm", dir, name);
    FILE *f = fopen(p, "wb"); fprintf(f, "P5 %d %d 255\n", W, H); fwrite(panel, 1, (size_t)W * H, f); fclose(f);
}
static void pick(int s) { if (sel != s) tap_r(cell_r(s)); }
static void restart(void) { have_game = undo_n = 0; sel = -1; memset(&now, 0, sizeof now); memset(solved, 0, sizeof solved); memset(given, 0, 81); app_start(5); }

int main(int argc, char **argv) {
    dir = argc > 1 ? argv[1] : 0;
    W = 1072; H = 1448;
    PITCH = W;
    fb = malloc((size_t)PITCH * H); panel = malloc((size_t)W * H); ghost = calloc(W, H); quick = calloc(W, H);
    memset(fb, 255, (size_t)PITCH * H); memset(panel, 255, (size_t)W * H);
    fbfd = 0; board_is_pw4 = 1; pw4_release = 1;
    if (fonts_load()) return 1;
    if (system("rm -rf " SAVE_DIR)) return 1;
    app_start(20261231);
    expect(choosing && !have_game, "the first run asks for a level");
    same_panel("first page"); picture("1-new");
    tap_r(level_r(HARD));
    expect(have_game && !choosing && level == HARD, "a level starts a game");
    /* notes, a clash, highlighting */
    int open[81], n = 0;
    for (int s = 0; s < 81; s++) if (!given[s]) open[n++] = s;
    tap_r(pad_r(5)); expect(!strcmp(message, "Tap a square first."), "a digit needs a square");
    for (int s = 0; s < 81; s++) if (given[s]) { pick(s); tap_r(pad_r(1)); expect(now.v[s] == given[s], "a clue can't change"); break; }
    pick(open[0]); tap_r(button_r(B_NOTES)); expect(notes_on, "notes on");
    tap_r(pad_r(answer[open[1]])); tap_r(pad_r(3)); tap_r(pad_r(7));
    marks before = now;
    expect(now.note[open[0]], "notes are pencilled in");
    tap_r(button_r(B_NOTES));
    pick(open[1]); tap_r(pad_r(answer[open[1]]));
    expect(now.v[open[1]] == answer[open[1]], "a digit goes in");
    if (related(open[0], open[1])) expect(!(now.note[open[0]] >> (answer[open[1]] - 1) & 1), "its note is rubbed out nearby");
    tap_r(button_r(B_UNDO)); expect(!memcmp(&before, &now, sizeof now), "undo brings the notes back too");
    for (int i = 1; i < 14; i++) { pick(open[i]); tap_r(pad_r(answer[open[i]])); }
    pick(open[20]); tap_r(pad_r(answer[open[20]] % 9 + 1));
    tap_r(button_r(B_CHECK)); expect(wrong[open[20]] && !strcmp(message, "1 square is wrong."), "check finds the mistake");
    picture("2-check");
    tap_r(button_r(B_ERASE)); expect(!now.v[open[20]] && !wrong[open[20]], "erase");
    tap_r(button_r(B_CHECK)); expect(!strcmp(message, "No mistakes so far."), "check finds none");
    pick(open[25]); tap_r(button_r(B_NOTES)); tap_r(pad_r(2)); tap_r(pad_r(4)); tap_r(pad_r(9));
    pick(open[27]); tap_r(pad_r(1)); tap_r(pad_r(4)); tap_r(pad_r(6)); tap_r(pad_r(8));
    int h = -1; for (int s = 0; s < 81 && h < 0; s++) if (now.v[s] == 4) h = s;
    if (h >= 0) pick(h);
    picture("3-notes");
    /* leaving and coming back */
    marks kept = now; int lv = level; uint8_t g[81]; memcpy(g, given, 81);
    expect(tap_r(back_btn) == 1, "back leaves");
    restart();
    expect(have_game && !choosing && !memcmp(&kept, &now, sizeof now) && !memcmp(g, given, 81) && level == lv && notes_on, "the saved game comes back");
    tap_r(button_r(B_NOTES));
    /* finish it */
    for (int s = 0; s < 81; s++) if (!now.v[s]) { pick(s); tap_r(pad_r(answer[s])); }
    expect(won && solved[HARD] == 1, "finishing it wins");
    picture("4-won");
    tap_r(cell_r(40)); tap_r(pad_r(3)); tap_r(button_r(B_ERASE)); tap_r(button_r(B_UNDO));
    expect(!memcmp(now.v, answer, 81), "a finished board stays put");
    restart(); expect(won && solved[HARD] == 1, "a win is counted once");
    /* a damaged save */
    static const char *const junk[] = {"", "sudoku", "sudoku 2\n", "sudoku 1\nsolved 1 2 3 4\nlevel 9 won 0 notes 0\ngiven 1\n",
        "sudoku 1\nsolved 1 2 3 4\nlevel 1 won 0 notes 0\ngiven 000000000000000000000000000000000000000000000000000000000000000000000000000000000\nboard 000000000000000000000000000000000000000000000000000000000000000000000000000000000\npencil 0\n"};
    for (unsigned i = 0; i < sizeof junk / sizeof *junk; i++) {
        FILE *f = fopen(SAVE_FILE, "w"); fputs(junk[i], f); fclose(f);
        restart(); expect(!have_game && choosing, "a damaged save is ignored");
    }
    expect(solved[HARD] == 3, "but the counts survive");
    expect(tap_r(back_btn) == 1, "back with no game leaves");
    /* random taps */
    restart(); tap_r(level_r(EASY));
    int games = 0;
    for (int i = 0; i < 20000; i++) {
        int r = rand() % 12;
        rect at = r < 6 ? cell_r(rand() % 81) : r < 10 ? pad_r(1 + rand() % 9) : button_r(rand() % 100 ? 1 + rand() % 4 : 0);
        if (choosing) at = level_r(rand() % 4), games++;
        tap_r(at);
        if (app_timeout() > 0 && rand() % 4 == 0) app_idle();
        if (rand() % 500 == 0) {
            marks k = now; int c = choosing, hg = have_game;
            if (!c && hg) { restart(); expect(!memcmp(&k, &now, sizeof now), "a random game survives a restart"); }
        }
        for (int s = 0; s < 81; s++) if (given[s] && now.v[s] != given[s]) { expect(0, "a clue changed"); break; }
    }
    /* how often an ordinary solve flashes */
    choosing = 1; draw_choice(); flip(); tap_r(level_r(EASY));
    updates = flashes = 0;
    int moves = 0;
    for (int s = 0; s < 81; s++) if (!now.v[s]) { pick(s); tap_r(pad_r(answer[s])); moves++; if (app_timeout() > 0 && moves % 8 == 0) app_idle(); }
    printf("an Easy solve: %d digits, %d updates, %d flashes\n", moves, updates, flashes);
    printf("%d random games, %d checks, %d failed\n", games, checks, bad);
    return bad != 0;
}
