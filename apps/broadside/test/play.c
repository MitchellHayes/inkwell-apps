/* Plays the real app without a Kindle. Taps go in as events, and the screen
 * driver is a stand-in that copies each update onto a pretend panel, ghosts
 * included. With "net" it runs two whole apps in two processes, which find
 * each other and play rounds over real sockets on this computer, while links
 * are cut and apps restarted at random. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <signal.h>
#define NO_MAIN
#define LINK_TEST
static const char *wifi_if = "lo"; /* a test can lose the Wi-Fi */
#define WIFI_IF wifi_if
#define PING_MS 200
#define DEAD_MS 900
#define DIAL_MS 60
#define HELLO_MS 400
#define CALL_MS 80
#define REPLY_MS 0
#define TICK_MS 5
#ifdef __arm__
#define VA_START(a) va_start(a, request)
#else
#define VA_START(a) va_start(a, req)
#endif
#define SAVE_DIR "save"
#include "../src/broadside.c"
#include "testwall.h"
static unsigned char *panel, *ghost, *quick;
static int bad, checks, updates;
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
        updates++;
        for (unsigned y = u->region.top; y < u->region.top + u->region.height; y++)
            for (unsigned x = u->region.left; x < u->region.left + u->region.width; x++) {
                size_t k = (size_t)y * W + x;
                unsigned char is = fb[(size_t)y * PITCH + x];
                if (u->waveform == 6) { if (panel[k] != is) quick[k] ^= 1; panel[k] = is; continue; }
                if (u->waveform == WF_GC16 && u->mode) ghost[k] = 0;
                else if (!quick[k] && panel[k] < 0x40 && is > 0xC0) ghost[k] = 1;
                quick[k] = 0;
                panel[k] = is;
            }
        return 0;
    }
    if (req == MXCFB_WAIT_FOR_UPDATE_COMPLETE) return 0;
    errno = ENOTTY;
    return -1;
}
static const char *who = "";
static void expect(int ok, const char *what) { checks++; if (!ok) { bad++; if (bad < 20) printf("FAIL %s%s (page %d, \"%s\")\n", who, what, page, say_drawn); } }
static void check_panel(void) {
    expect(!memcmp(panel, fb, (size_t)W * H), "the panel shows what was drawn");
    int n = 0; for (int i = 0; i < W * H; i++) n += ghost[i];
    expect(!n, "no ghosts");
}
static int tap(int x, int y) {
    app_event((event){EV_DOWN, x, y, x, y});
    int r = app_event((event){EV_TAP, x, y, x, y});
    expect(!pressed.px, "nothing stays pressed");
    return r;
}
static int tap_r(rect r) { int x = tap(r.x + r.w / 2, r.y + r.h / 2); check_panel(); return x; }
static const char *dir;
static void picture(const char *name) {
    if (!dir) return;
    char p[400]; snprintf(p, sizeof p, "%s/%s%s.pgm", dir, who, name);
    FILE *f = fopen(p, "wb"); if (!f) return;
    fprintf(f, "P5 %d %d 255\n", W, H); fwrite(panel, 1, (size_t)W * H, f); fclose(f);
}
static void screen(void) {
    W = 1072; H = 1448; PITCH = W;
    fb = malloc((size_t)W * H); panel = malloc((size_t)W * H); ghost = calloc(W, H); quick = calloc(W, H);
    memset(fb, 255, (size_t)W * H); memset(panel, 255, (size_t)W * H);
    fbfd = 0; board_is_pw4 = 1; pw4_release = 1;
}
static void pump(int ms) { /* the main loop, without touches */
    long end = mono_ms() + ms;
    do {
        if (net.role != LINK_OFF) wait_any();
        net.checked -= 900; /* look at the address and ports more often than once a second */
        app_step();
    } while (mono_ms() < end);
}

static void solo(void) {
    who = "";
    if (system("rm -rf save")) exit(1);
    app_start(3); check_panel(); picture("menu");
    expect(!games[0].have && !strcmp(my_name, "Player"), "a fresh start");
    tap_r(menu_r(M_SOLO)); expect(page == P_PLACE && g->solo, "solo starts by placing ships");
    for (int i = 0; i < 3000; i++) {
        int z = rand() % 10;
        if (z < 8) tap_r(cell_r(rand() % CELLS)); else tap_r(place_r(rand() % 2));
        expect(fleet_ok(&g->mine), "the fleet stays legal");
    }
    picked = -1; tap_r(cell_r(g->mine.at[0])); picture("place");
    tap_r(place_r(B_READY)); expect(page == P_PLAY, "ready starts the battle");
    int rounds = 0, pic = 0;
    for (int i = 0; i < 60000 && rounds < 60; i++) {
        app_step();
        if (page == P_PLACE) { tap_r(place_r(B_READY)); continue; }
        if (over(g)) {
            if (rounds == 0) picture("over");
            expect(g->shown && fleet_ok(&g->theirs), "the end shows everything");
            app_start(i + 5); expect(over(&games[1]), "a finished game is still finished");
            tap_r(menu_r(M_SOLO)); int r = g->round;
            tap_r(cell_r(rand() % CELLS)); tap_r(fire_btn); expect(g->round == r + 1, "a rematch"); rounds++; continue;
        }
        if (!my_turn(g)) { int n = g->nin; tap_r(cell_r(rand() % CELLS)); expect(g->nin >= n, "taps wait their turn"); continue; }
        int s = rand() % CELLS, was = g->nshots, dup = already(g->shots, g->nshots, s);
        tap_r(cell_r(s));
        if (!pic && g->nshots > 24 && g->known && !dup) { pic = 1; picture("aim"); }
        if (dup) { expect(g->nshots == was, "no square is fired at twice"); continue; }
        expect(aim == s, "the first tap aims");
        if (rand() % 2) tap_r(fire_btn); else tap_r(cell_r(s));
        expect(g->nshots == was + 1, "the second fires");
        check_panel();
        if (rand() % 40 == 0) {
            match k = *g; app_start(i); expect(!memcmp(&k, &games[1], sizeof k), "a restart brings the same game back"); tap_r(menu_r(M_SOLO));
        }
    }
    expect(rounds == 60, "sixty rounds end"); 
    expect(g->wins + g->losses == 60, "and are counted once each");
    /* damaged saves */
    char buf[4000]; FILE *f = fopen("save/solo.txt", "r"); size_t n = fread(buf, 1, sizeof buf, f); fclose(f);
    for (int i = 0; i < 4000; i++) {
        char b[4000]; memcpy(b, buf, n);
        size_t len = rand() % 3 ? n : (size_t)rand() % n;
        for (int k = rand() % 4; k >= 0; k--) b[(size_t)rand() % n] = "0123456789 -x\n"[rand() % 14];
        f = fopen("save/solo.txt", "w"); fwrite(b, 1, len, f); fclose(f);
        load_game(&games[1]);
        if (i % 40 == 0 && games[1].have) { g = &games[1]; show(g->ready ? P_PLAY : P_PLACE); for (int k = 0; k < 5; k++) tap(rand() % W, 150 + rand() % (H - 150)), app_step(); }
    }
    printf("solo: %d rounds, %d checks, %d failed\n", rounds, checks, bad);
}

/* One of the two players. Each round's outcome goes to a file for the parent to compare. */
static int player(int host, int rounds, int chaos, const char *home) {
    char p[300];
    srand((unsigned)time(0) * 2 + (unsigned)host);
    snprintf(p, sizeof p, "%s/%s", home, host ? "host" : "join");
    mkdir(p, 0755); if (chdir(p) || system("rm -rf save")) return 1;
    who = host ? "host-" : "join-";
    screen(); fonts_load();
    mkdir("save", 0755); FILE *nf = fopen("save/name.txt", "w"); fprintf(nf, "%s\n", host ? "Shim" : "Player 2"); fclose(nf);
    app_start(host ? 100 : 200);
    FILE *log = fopen("log", "w");
    fw.chain = 1; fw.rules = 2; fw.jumps = 1; /* left by a crash */
    tap_r(menu_r(host ? M_HOST : M_JOIN));
    pump(50); expect(fw_open(), "a game opens the firewall once");
    if (host) picture("hosting");
    long end = mono_ms() + 150000;
    int logged = 0, cuts = 0, boots = 0, pics = 0;
    while (mono_ms() < end) {
        pump(2);
        if (!pressed.px) check_panel();
        if (page == P_JOIN) { if (nshown && !net.addr[0]) { picture("found"); tap_r(join_r(0)); } continue; }
        if (page == P_HOST) continue;
        if (page == P_PLACE) { if (rand() % 3 == 0) tap_r(place_r(B_SHUFFLE)); else if (rand() % 2) tap_r(place_r(B_READY)); }
        else if (page == P_PLAY && over(g)) {
            if (g->round > logged && g->shown) {
                logged = g->round;
                expect(g->round == g->wins + g->losses, "each round is counted once");
                fprintf(log, "%d %s %d %d |", g->round, won(g) ? "won" : "lost", g->nshots, g->nin);
                for (int i = 0; i < g->nshots; i++) fprintf(log, " %d:%d", g->shots[i], g->res[i]);
                fprintf(log, " |"); for (int i = 0; i < g->nin; i++) fprintf(log, " %d", g->in[i]);
                fprintf(log, " |"); for (int k = 0; k < SHIPS; k++) fprintf(log, " %d/%d", g->mine.at[k], g->mine.down[k]);
                fprintf(log, " |"); for (int k = 0; k < SHIPS; k++) fprintf(log, " %d/%d", g->theirs.at[k], g->theirs.down[k]);
                fprintf(log, "\n"); fflush(log);
                if (logged == 1) picture("over");
            }
            if (logged >= rounds) { pump(1500); break; }
            if (logged == g->round && !g->want) tap_r(fire_btn);
        } else if (my_turn(g)) {
            int s;
            s = rand() % CELLS; while (already(g->shots, g->nshots, s)) s = (s + 7) % CELLS;
            tap_r(cell_r(s)); if (!pics && g->nin > 20) { pics = 1; picture("battle"); } tap_r(fire_btn);
        }
        if (chaos && rand() % 25 == 0) { drop(); wire_close(&net.cand); cuts++; }
        if (chaos && rand() % 60 == 0) { link_send("SLEEP"); ports_close(); expect(fw_shut(), "sleep closes the firewall"); long t = mono_ms() + rand() % 60; while (mono_ms() < t) usleep(1000); net.checked = 0; cuts++; }
        if (chaos && rand() % 60 == 0) { match k = games[0]; link_off(); expect(fw_shut(), "leaving closes the firewall"); app_start(rand()); boots++; expect(!memcmp(&k, &games[0], sizeof k), "the saved game matches"); tap_r(menu_r(M_CONTINUE)); }
        if (chaos && rand() % 80 == 0) {
            wifi_if = "none0"; pump(60); expect(fw_shut() && net.listener < 0 && net.udp < 0, "losing Wi-Fi closes everything");
            wifi_if = "lo"; pump(60); expect(fw_open(), "and its return opens it again"); cuts++;
        }
        if (chaos && net.up && rand() % 80 == 0) { send(net.w.fd, "garb\x01ge\nFIRE 9 9 9\nRESULT", 24, MSG_NOSIGNAL); drop(); cuts++; }
    }
    expect(logged >= rounds, "every round finished");
    tap_r(back_btn); expect(page == P_MENU && fw_shut(), "the menu closes the firewall");
    tap_r(menu_r(M_SOLO)); pump(60); expect(g->solo && fw_shut(), "a game against the Kindle leaves it shut");
    printf("%s: %d rounds, %d cuts, %d restarts, %d checks, %d failed\n", host ? "host" : "join", logged, cuts, boots, checks, bad);
    fclose(log); fflush(stdout);
    return bad != 0;
}
int main(int argc, char **argv) {
    char home[200];
    if (argc > 2 && argv[2][0]) dir = argv[2];
    if (!getcwd(home, sizeof home)) return 1;
    if (argc > 1 && !strcmp(argv[1], "solo")) { screen(); if (fonts_load()) return 1; solo(); return bad != 0; }
    int rounds = argc > 3 ? atoi(argv[3]) : 3, chaos = argc > 4;
    pid_t a = fork(); if (!a) _exit(player(1, rounds, chaos, home));
    pid_t b = fork(); if (!b) _exit(player(0, rounds, chaos, home));
    int x = 1, y = 1; waitpid(a, &x, 0); waitpid(b, &y, 0);
    return x || y;
}
