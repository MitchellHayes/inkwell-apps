/* Two whole apps in two processes find each other over real sockets on this
 * computer, and keep the same counts while links are cut and apps restarted. */
#define _GNU_SOURCE
#define NO_MAIN
#define LINK_TEST /* uses the pretend firewall in testwall.h */
#define WIFI_IF "lo"
#define PING_MS 200
#define DEAD_MS 900
#define DIAL_MS 60
#define HELLO_MS 400
#define CALL_MS 80
#define TICK_MS 5
#define SAVE_DIR "save"
#include "../src/template-wifi.c"
#include "testscreen.h"
#include "testwall.h"
#define TAPS 150
static void run_for(int ms) {
    for (long end = mono_ms() + ms; mono_ms() < end;) {
        if (net.role != LINK_OFF) wait_any();
        net.checked -= 900; /* look at the address more often than once a second */
        app_step();
    }
}
static int tap_r(rect r) { return tap(r.x + r.w / 2, r.y + r.h / 2); }
static int player(int host, const char *folder) {
    if (mkdir(host ? "host" : "join", 0755) || chdir(host ? "host" : "join")) return 1;
    srand((unsigned)time(0) * 2 + (unsigned)host);
    if (screen_begin(folder)) return 1;
    app_start();
    if (host) picture("menu");
    tap_r(host ? host_btn : join_btn);
    int met = 0, cuts = 0, boots = 0;
    for (long end = mono_ms() + 60000; mono_ms() < end;) {
        run_for(3);
        if (page == JOINING && nshown && !net.addr[0]) { picture("join"); tap_r(row(0)); }
        if (page != PLAYING) continue;
        if (!met) { met = 1; picture("playing"); expect(fw_open(), "a game opens the firewall once"); }
        if (g.mine == TAPS && g.theirs == TAPS) break;
        if (g.mine < TAPS) tap_r(tap_btn);
        if (rand() % 10 == 0) { drop(); cuts++; }
        if (rand() % 25 == 0) { int m = g.mine; link_off(); app_start(); expect(g.have && g.mine == m, "the save comes back"); tap_r(again_btn); boots++; }
    }
    run_for(1000); /* the other may still need our last line */
    expect(g.mine == TAPS && g.theirs == TAPS, "both counts arrive");
    expect(tap_r(back_btn) == 0 && page_wanted < 0 && page == MENU, "back is the menu");
    expect(fw_shut(), "which closes the firewall");
    expect(tap_r(back_btn) == 1, "and then out");
    printf("%s: %d and %d taps, %d cuts, %d restarts, ", host ? "host" : "join", g.mine, g.theirs, cuts, boots);
    return screen_end();
}
int main(int argc, char **argv) {
    const char *folder = argc > 1 ? argv[1] : 0;
    int x = 1, y = 1;
    pid_t a = fork(); if (!a) exit(player(1, folder));
    pid_t b = fork(); if (!b) exit(player(0, folder));
    waitpid(a, &x, 0); waitpid(b, &y, 0);
    return x || y;
}
