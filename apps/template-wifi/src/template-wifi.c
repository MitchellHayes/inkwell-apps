/* template-wifi: somewhere to start an app for two Kindles. It has the pages
 * to host, join and carry on, and saves enough to find the other Kindle again.
 * The "game" is only a button each: replace the play page and on_line. */
#define _GNU_SOURCE
#include "ui.h"
#define LINK_GAME "TEMPLATE"
#define LINK_PORT 2136
#define LINK_VERSION 1
#include "link.h"

#ifndef SAVE_DIR
#define SAVE_DIR "/mnt/us/template-wifi"
#endif

/* ---- the game, and saving it ----------------------------------------------------- */

static struct { int have, host, mine, theirs; char id[9], key[17], addr[16], foe[NAME_MAX_ + 1]; } g;

static void save_game(void) {
    mkdir(SAVE_DIR, 0755);
    FILE *f = save_begin(SAVE_DIR "/game.txt");
    if (!f) return;
    fprintf(f, "1 %d %d %d %s %s %s %s\n", g.host, g.mine, g.theirs, g.id, g.key, g.addr[0] ? g.addr : "-", g.foe);
    save_end(f, SAVE_DIR "/game.txt", 1); /* synced, since the other Kindle has seen it */
}
static void load_game(void) {
    int v = 0;
    char foe[64] = "";
    memset(&g, 0, sizeof g);
    FILE *f = fopen(SAVE_DIR "/game.txt", "r");
    if (!f) return;
    int ok = fscanf(f, "%d %d %d %d %8s %16s %15s %63[^\n]", &v, &g.host, &g.mine, &g.theirs, g.id, g.key, g.addr, foe) == 8;
    fclose(f);
    if (!ok || v != 1 || strlen(g.id) != 8 || strlen(g.key) != 16 || g.mine < 0 || g.theirs < 0) { memset(&g, 0, sizeof g); return; }
    if (g.addr[0] == '-') g.addr[0] = 0;
    clean_name(g.foe, foe);
    g.have = 1;
}

/* ---- the link ----------------------------------------------------------------------- */

enum { MENU, HOSTING, JOINING, PLAYING };
static int page, page_wanted = -1; /* a page to show once the finger is up */
static int asleep, busy;           /* the other Kindle went to sleep, or is in another game */

static void begin(int host, const char *id, const char *key, const char *name) {
    memset(&g, 0, sizeof g);
    g.have = 1;
    g.host = host;
    strcpy(g.id, id); strcpy(g.key, key); strcpy(g.foe, name);
    if (!host) snprintf(g.addr, sizeof g.addr, "%s", net.addr);
    save_game();
    page_wanted = PLAYING;
}
/* Someone joined. The answer, 1 or 0, reaches the joiner's on_welcome as
 * first, to settle who starts without another line. */
static int on_player(const char *name) { begin(1, net.id, net.key, name); return 0; }
static int on_welcome(const char *id, const char *key, const char *name, int first) { (void)first; begin(0, id, key, name); return 1; }
static void on_refused(void) { busy = 1; if (page == JOINING) net.addr[0] = 0; }

/* The whole count goes each time, not "one more", so a line that is lost or
 * comes twice does no harm. */
static void send_taps(void) { char b[40]; snprintf(b, sizeof b, "TAPS %d", g.mine); link_send(b); }
static void on_up(void) {
    asleep = busy = 0;
    if (!g.host && strcmp(g.addr, net.addr)) { snprintf(g.addr, sizeof g.addr, "%s", net.addr); save_game(); }
    send_taps();
}
static void on_line(const char *t) {
    int n, end = 0;
    if (!strcmp(t, "SLEEP")) { asleep = 1; return; }
    if (sscanf(t, "TAPS %d%n", &n, &end) == 1 && !t[end] && n > g.theirs) {
        g.theirs = n;
        save_game();
        idle_touch(); /* something happened: stay awake for it */
    }
}

static const char *my_name(void) { return "Player"; } /* ask with text_entry, and keep it */
static void random_hex(char *out, int n) {
    unsigned char b[16] = {0};
    FILE *f = fopen("/dev/urandom", "r");
    if (f) { if (fread(b, 1, sizeof b, f) != sizeof b) b[0] ^= (unsigned char)mono_ms(); fclose(f); }
    for (int i = 0; i < n; i++) out[i] = "0123456789abcdef"[b[i] & 15];
    out[n] = 0;
}
static void start_hosting(void) {
    link_start(LINK_HOST);
    random_hex(net.id, 8); random_hex(net.key, 16);
    strcpy(net.me, my_name());
    net.open = 1;
}
static void start_joining(void) {
    link_start(LINK_JOIN);
    net.id[0] = net.key[0] = net.addr[0] = 0; /* any game that is open */
    strcpy(net.me, my_name());
}
static void start_again(void) { /* the saved game */
    link_start(g.host ? LINK_HOST : LINK_JOIN);
    strcpy(net.id, g.id); strcpy(net.key, g.key); strcpy(net.addr, g.addr);
    strcpy(net.me, my_name());
}

/* ---- pages ---------------------------------------------------------------------------- */

static const rect again_btn = {MARGIN, 240, 960, 110}, host_btn = {MARGIN, 400, 960, 110}, join_btn = {MARGIN, 560, 960, 110};
static const rect tap_btn = {MARGIN, 640, 960, 120}, type_btn = {MARGIN, 1300, 960, 96};
static rect row(int i) { return (rect){MARGIN, 300 + i * 140, W - 2 * MARGIN, 110}; }
static caller shown[CALLERS];
static int nshown;
static char say_drawn[128];
#define SAY_Y 180

static void say_text(char *t, int n) {
    char ip[16];
    if (page != MENU && !net.online) snprintf(t, n, "No Wi-Fi yet. Join a network in the Wi-Fi app.");
    else if (page == HOSTING) { my_address(ip); snprintf(t, n, "Waiting for the other Kindle, at %s", ip); }
    else if (page == JOINING && net.addr[0]) snprintf(t, n, net.tried ? "No answer from %s yet, still trying..." : "Joining %s...", net.addr);
    else if (page == JOINING) snprintf(t, n, busy ? "That Kindle isn't free now." : ncallers ? "Tap one to join." : "Looking for a Kindle that's hosting...");
    else if (page == PLAYING) snprintf(t, n, net.up ? "Connected to %s" : asleep ? "%s's Kindle is asleep" : busy ? "%s is in another game" : "Reconnecting to %s...", g.foe);
    else snprintf(t, n, "For two Kindles on the same Wi-Fi");
}
static void draw_say(void) {
    char t[128];
    say_text(t, sizeof t);
    text_fit(&f_ui, 34, t, W - 2 * MARGIN, say_drawn, sizeof say_drawn);
    fill(0, SAY_Y, W, 46, WHITE);
    text(&f_ui, 34, MARGIN, SAY_Y + 2, say_drawn, BLACK);
}
static int counts_drawn[2];
static void draw_counts(void) {
    char t[80];
    fill(0, 300, W, 260, WHITE);
    snprintf(t, sizeof t, "You: %d", g.mine);
    text(&f_serif_bold, 80, MARGIN, 310, t, BLACK);
    snprintf(t, sizeof t, "%s: %d", g.foe, g.theirs);
    text(&f_serif_bold, 80, MARGIN, 430, t, BLACK);
    counts_drawn[0] = g.mine; counts_drawn[1] = g.theirs;
}
static void show(int p) {
    static const char *const title[] = {"Two Kindles", "Host", "Join", "Playing"};
    press_forget();
    page = p;
    page_wanted = -1;
    header(title[p]);
    draw_say();
    if (p == MENU) {
        if (g.have) pill(again_btn, "Continue", 1);
        pill(host_btn, "Host", 0);
        pill(join_btn, "Join", 0);
    } else if (p == JOINING) {
        nshown = ncallers;
        memcpy(shown, callers, sizeof shown);
        for (int i = 0; i < nshown; i++) pill(row(i), shown[i].name, 0);
        pill(type_btn, "Type an address", 0); /* for routers that block broadcasts */
    } else if (p == PLAYING) { draw_counts(); pill(tap_btn, "Tap me", 1); }
    flip_flash();
}
/* Shows whatever changed, a part at a time. */
static void settle(void) {
    char t[128], fit[128];
    if (page_wanted >= 0) { show(page_wanted); return; }
    press_off();
    if (page == JOINING) {
        int same = nshown == ncallers;
        for (int i = 0; same && i < nshown; i++) same = !strcmp(shown[i].id, callers[i].id) && !strcmp(shown[i].addr, callers[i].addr);
        if (!same) { show(JOINING); return; }
    }
    if (page == PLAYING && (counts_drawn[0] != g.mine || counts_drawn[1] != g.theirs)) { draw_counts(); refresh(0, 300, W, 260, WF_GC16, 1, 0); }
    say_text(t, sizeof t);
    text_fit(&f_ui, 34, t, W - 2 * MARGIN, fit, sizeof fit);
    if (strcmp(fit, say_drawn)) { draw_say(); refresh(0, SAY_Y, W, 46, WF_GC16, 1, 0); }
}

/* ---- running it --------------------------------------------------------------------------- */

static void sleep_with_link(void) {
    link_send("SLEEP");
    ports_close(); /* the other end sees it at once instead of after a silence */
    sleep_now();
    net.checked = net.dialled = net.called = 0;
}

/* 1 to leave the app. */
static int app_event(event e) {
    static const rect none = {0, 0, 0, 0};
    rect b[CALLERS + 2] = {back_btn, none, none, none, none, none, none};
    if (page == MENU) { b[1] = host_btn; b[2] = join_btn; if (g.have) b[3] = again_btn; }
    else if (page == JOINING) { b[1] = type_btn; for (int i = 0; i < nshown; i++) b[i + 2] = row(i); }
    else if (page == PLAYING) b[1] = tap_btn;
    if (e.type == EV_POWER) { press_off(); sleep_with_link(); return 0; }
    int k = -1;
    for (int i = 0; i < CALLERS + 2; i++) if (hit(b[i], e.x, e.y)) k = i;
    if (e.type == EV_DOWN && k >= 0) press_on(b[k]);
    if (e.type != EV_TAP) return 0;
    if (k == 0) {
        press_forget();
        if (page == MENU) return 1;
        link_off();
        page_wanted = MENU;
    } else if (page == MENU && k > 0) {
        asleep = busy = 0;
        if (k == 1) start_hosting(); else if (k == 2) start_joining(); else start_again();
        page_wanted = k == 1 ? HOSTING : k == 2 ? JOINING : PLAYING;
    } else if (page == JOINING && k == 1) {
        char t[40] = "";
        struct in_addr a;
        press_forget();
        if (text_entry("Address", "The address on the other Kindle:", t, sizeof t, 0) && inet_pton(AF_INET, t, &a) == 1) { busy = 0; link_dial(t); }
        page_wanted = JOINING;
    } else if (page == JOINING && k > 1) { busy = 0; link_dial(shown[k - 2].addr); }
    else if (page == PLAYING && k == 1) { g.mine++; save_game(); send_taps(); } /* saved before it is sent */
    settle();
    return 0;
}
/* What goes by the clock. A finger that is down holds up the drawing, so
 * nothing moves under it. */
static void app_step(void) { link_tick(); if (!pressed.px) settle(); }

/* input_wait, but the network can end it too. */
#ifndef TICK_MS
#define TICK_MS 1000
#endif
static event wait_any(void) {
    struct pollfd p[LINK_FDS + INPUT_FDS];
    if (net.role == LINK_OFF) return input_wait(-1);
    if (!events_waiting()) {
        int n = link_fds(p);
        n += input_fds(p + n);
        if (poll(p, (nfds_t)n, TICK_MS) > 0) link_ready(p);
    }
    return input_wait(0);
}

static void app_start(void) { idle_hook = sleep_with_link; load_game(); show(MENU); }

#ifndef NO_MAIN
int main(void) {
    if (fb_open() || fonts_load()) return 1;
    input_open();
    app_start();
    for (;;) {
        event e = wait_any();
        if (e.type != EV_NONE && app_event(e)) break;
        app_step();
    }
    link_quit(); /* closes the firewall again */
    return 0;
}
#endif
