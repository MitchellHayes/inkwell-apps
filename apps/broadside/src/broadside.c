/* broadside: sink the fleet, for Inkwell. Two Kindles play over Wi-Fi, each
 * with its own secret board, or one plays against itself. Every move is saved
 * in /mnt/us/broadside, so either Kindle can sleep, restart or leave and the
 * game carries on. The rules are in battle.h and the network in shared/link.h. */
#define _GNU_SOURCE
#include "ui.h"
#include "battle.h"
#define LINK_GAME "BROADSIDE"
#define LINK_PORT 2135
#define LINK_VERSION 1
#include "link.h"

#ifndef SAVE_DIR /* a host test points this at a scratch folder */
#define SAVE_DIR "/mnt/us/broadside"
#endif

/* ---- the game ------------------------------------------------------------------ */

typedef struct {
    int have, solo, host;
    int round, first;                 /* first: this Kindle fires first this round */
    int ready, their_ready, want, their_want; /* want: a rematch */
    int wins, losses;
    int nshots, nin, pending;         /* shots answered, shots taken, and one on its way or -1 */
    int known, shown;                 /* their ships that are sunk, and whether all are revealed */
    uint8_t shots[CELLS], res[CELLS], in[CELLS];
    fleet mine, theirs;
    char id[9], key[17], addr[16], foe[NAME_MAX_ + 1];
} match;

static match games[2], *g = &games[0]; /* over Wi-Fi, and against the Kindle */
static char my_name[NAME_MAX_ + 1];
static int their_sleep, their_busy;
static char message[96];

static int lost(const match *m) { return ships_sunk(&m->mine, m->in, m->nin) == ALL_SUNK; }
static int won(const match *m) { return m->known == ALL_SUNK && m->nshots > 0 && m->pending < 0; }
static int over(const match *m) { return won(m) || lost(m); }
static int playing(const match *m) { return m->ready && m->their_ready && !over(m); }
/* Turns alternate, so the number of shots each way says whose it is. */
static int my_turn(const match *m) { return playing(m) && m->pending < 0 && (m->first ? m->nshots == m->nin : m->nshots < m->nin); }
static int their_turn(const match *m) {
    return m->ready && m->their_ready && !over(m) && m->pending < 0 && (m->first ? m->nshots > m->nin : m->nshots == m->nin);
}

static void new_round(match *m, int first) {
    m->round++;
    m->first = first;
    m->ready = m->their_ready = m->want = m->their_want = 0;
    m->nshots = m->nin = m->known = m->shown = 0;
    m->pending = -1;
    memset(m->shots, 0, sizeof m->shots);
    memset(m->res, 0, sizeof m->res);
    memset(m->in, 0, sizeof m->in);
    memset(&m->theirs, 0, sizeof m->theirs);
    fleet_random(&m->mine);
}

/* ---- saving ---------------------------------------------------------------------- */

static const char *save_path(const match *m) { return m == &games[1] ? SAVE_DIR "/solo.txt" : SAVE_DIR "/game.txt"; }

static void put_cells(FILE *f, const char *k, const uint8_t *v, int n) {
    fprintf(f, "%s %d", k, n);
    for (int i = 0; i < n; i++) fprintf(f, " %d", v[i]);
    fputc('\n', f);
}
static void put_fleet(FILE *f, const char *k, const fleet *v) {
    fprintf(f, "%s", k);
    for (int i = 0; i < SHIPS; i++) fprintf(f, " %d %d", v->at[i], v->down[i]);
    fputc('\n', f);
}
static void save_game(const match *m) {
    mkdir(SAVE_DIR, 0755);
    if (!m->have) { unlink(save_path(m)); return; }
    FILE *f = save_begin(save_path(m));
    if (!f) return;
    fprintf(f, "broadside 1\nhost %d round %d first %d ready %d %d want %d %d score %d %d pending %d known %d shown %d\n",
            m->host, m->round, m->first, m->ready, m->their_ready, m->want, m->their_want, m->wins, m->losses, m->pending, m->known, m->shown);
    put_cells(f, "shots", m->shots, m->nshots);
    put_cells(f, "results", m->res, m->nshots);
    put_cells(f, "taken", m->in, m->nin);
    put_fleet(f, "mine", &m->mine);
    put_fleet(f, "theirs", &m->theirs);
    fprintf(f, "link %s %s %s\nfoe %s\n", m->id[0] ? m->id : "-", m->key[0] ? m->key : "-", m->addr[0] ? m->addr : "-", m->foe);
    save_end(f, save_path(m), 1); /* synced: a move the other Kindle has seen can't be unsaid */
}

static int get_cells(FILE *f, const char *k, uint8_t *v, int max, int *n) {
    char w[16];
    if (fscanf(f, " %15s %d", w, n) != 2 || strcmp(w, k) || *n < 0 || *n > CELLS) return 0;
    for (int i = 0, x; i < *n; i++) {
        if (fscanf(f, "%d", &x) != 1 || x < 0 || x >= max) return 0;
        v[i] = (uint8_t)x;
    }
    return 1;
}
static int no_repeats(const uint8_t *v, int n) { for (int i = 0; i < n; i++) if (already(v, i, v[i])) return 0; return 1; }
static int get_fleet(FILE *f, const char *k, fleet *v) {
    char w[16];
    if (fscanf(f, " %15s", w) != 1 || strcmp(w, k)) return 0;
    for (int i = 0, a, d; i < SHIPS; i++) {
        if (fscanf(f, "%d %d", &a, &d) != 2 || a < 0 || a >= CELLS || d < 0 || d > 1) return 0;
        v->at[i] = (uint8_t)a; v->down[i] = (uint8_t)d;
    }
    return 1;
}
/* Anything odd in the file means no saved game, never a broken one. */
static void load_game(match *m) {
    match t = {.pending = -1};
    int ver = 0, n = 0;
    char foe[64] = "";
    FILE *f = fopen(save_path(m), "r");
    memset(m, 0, sizeof *m);
    m->pending = -1;
    m->solo = m == &games[1];
    if (!f) return;
    int ok = fscanf(f, "broadside %d host %d round %d first %d ready %d %d want %d %d score %d %d pending %d known %d shown %d",
                    &ver, &t.host, &t.round, &t.first, &t.ready, &t.their_ready, &t.want, &t.their_want, &t.wins, &t.losses,
                    &t.pending, &t.known, &t.shown) == 13 && ver == 1 &&
             get_cells(f, "shots", t.shots, CELLS, &t.nshots) && get_cells(f, "results", t.res, 3, &n) && n == t.nshots &&
             get_cells(f, "taken", t.in, CELLS, &t.nin) && get_fleet(f, "mine", &t.mine) && get_fleet(f, "theirs", &t.theirs) &&
             fscanf(f, " link %8s %16s %15s foe %63[^\n]", t.id, t.key, t.addr, foe) == 4;
    fclose(f);
    if (!ok || !fleet_ok(&t.mine) || !no_repeats(t.shots, t.nshots) || !no_repeats(t.in, t.nin) || t.known < 0 || t.known > ALL_SUNK ||
        t.pending < -1 || t.pending >= CELLS || t.round < 1 || t.wins < 0 || t.losses < 0) return;
    if (t.pending >= 0 && already(t.shots, t.nshots, t.pending)) return;
    for (int k = 0; k < SHIPS; k++) if ((t.shown || t.known >> k & 1) && !fits(k, t.theirs.at[k], t.theirs.down[k])) return;
    if (m->solo && !fleet_ok(&t.theirs)) return;
    if (!m->solo && (strlen(t.id) != 8 || strlen(t.key) != 16)) return;
    if (t.addr[0] == '-') t.addr[0] = 0;
    if (m->solo) t.id[0] = t.key[0] = 0;
    clean_name(t.foe, foe);
    t.solo = m->solo;
    t.have = 1;
    *m = t;
}
static void save_name(void) {
    mkdir(SAVE_DIR, 0755);
    FILE *f = save_begin(SAVE_DIR "/name.txt");
    if (!f) return;
    fprintf(f, "%s\n", my_name);
    save_end(f, SAVE_DIR "/name.txt", 0);
}
static void load_name(void) {
    char t[64] = "";
    FILE *f = fopen(SAVE_DIR "/name.txt", "r");
    if (f) { if (!fgets(t, sizeof t, f)) t[0] = 0; fclose(f); }
    clean_name(my_name, t);
}

/* ---- moves --------------------------------------------------------------------------- */

static void count_result(match *m, int i_won) { if (i_won) m->wins++; else m->losses++; }

/* The answer to the shot on its way. The other Kindle is trusted to be fair
 * but not to be sound: an answer that can't be true is turned away. */
static int take_result(match *m, int code, int ship, int at, int down) {
    int s = m->pending;
    if (s < 0 || code < MISS || code > SUNK) return 0;
    if (code == SUNK) {
        if (ship < 0 || ship >= SHIPS || m->known >> ship & 1 || down < 0 || down > 1 ||
            !clear_for(&m->theirs, m->known, ship, at, down)) return 0;
        for (int i = 0, here = 0; i < SIZE[ship]; i++) {
            int q = square(at, down, i), k = 0;
            if (q == s) { here = 1; if (i == SIZE[ship] - 1) break; continue; }
            while (k < m->nshots && m->shots[k] != q) k++;
            if (k == m->nshots || m->res[k] != HIT) return 0;
            if (i == SIZE[ship] - 1 && !here) return 0;
        }
        m->theirs.at[ship] = (uint8_t)at;
        m->theirs.down[ship] = (uint8_t)down;
        m->known |= 1 << ship;
        for (int k = 0; k < m->nshots; k++) if (covers(&m->theirs, ship, m->shots[k])) m->res[k] = SUNK;
    }
    m->shots[m->nshots] = (uint8_t)s;
    m->res[m->nshots++] = (uint8_t)code;
    m->pending = -1;
    if (won(m)) count_result(m, 1);
    return 1;
}
static void take_shot(match *m, int s) {
    m->in[m->nin++] = (uint8_t)s;
    if (lost(m)) count_result(m, 0);
}

static void send_state(void) {
    char b[64];
    snprintf(b, sizeof b, "STATE %d %d %d", g->round, g->ready, g->want);
    link_send(b);
}
static void send_shot(void) {
    char b[64];
    if (g->pending < 0 || !g->their_ready) return;
    snprintf(b, sizeof b, "FIRE %d %d %d", g->round, g->nshots, g->pending);
    link_send(b);
}
static void send_result(int n) {
    char b[64];
    int k, r = shot_result(&g->mine, g->in, n, &k);
    if (r == SUNK) snprintf(b, sizeof b, "RESULT %d %d %d %d %d %d", g->round, n, r, k, g->mine.at[k], g->mine.down[k]);
    else snprintf(b, sizeof b, "RESULT %d %d %d", g->round, n, r);
    link_send(b);
}
static void send_reveal(void) {
    char b[80];
    int n = snprintf(b, sizeof b, "FLEET %d", g->round);
    for (int k = 0; k < SHIPS; k++) n += snprintf(b + n, sizeof b - (size_t)n, " %d %d", g->mine.at[k], g->mine.down[k]);
    link_send(b);
}

/* A rematch once both have asked. The loser of the last round goes first. */
static int page_wanted; /* a page to show once the finger is off the screen, or -1 */
enum { P_MENU, P_HOST, P_JOIN, P_PLACE, P_PLAY };
static int page = P_MENU;
static void rematch(void) {
    int first = lost(g);
    new_round(g, first);
    if (g->solo) { fleet_random(&g->theirs); g->their_ready = 1; }
    message[0] = 0;
    page_wanted = P_PLACE;
}

static void solo_reply(void) {
    if (!g->solo || !their_turn(g)) return;
    take_shot(g, kindle_shot(&g->mine, g->in, g->nin));
    if (over(g)) g->shown = 1;
    save_game(g);
}
static void fire(int s) {
    g->pending = s;
    save_game(g); /* before it is sent, so a restart sends the same shot again */
    if (!g->solo) { send_shot(); return; }
    int k, r;
    uint8_t all[CELLS];
    memcpy(all, g->shots, (size_t)g->nshots);
    all[g->nshots] = (uint8_t)s;
    r = shot_result(&g->theirs, all, g->nshots, &k);
    take_result(g, r, k, k < 0 ? 0 : g->theirs.at[k], k < 0 ? 0 : g->theirs.down[k]);
    if (over(g)) g->shown = 1;
    save_game(g);
}

/* ---- what the network brings --------------------------------------------------------------- */

static void new_id(char *out, int n) { for (int i = 0; i < n; i++) out[i] = "0123456789abcdef"[below(16)]; out[n] = 0; }

static void begin_net(int host, const char *id, const char *key, const char *name, int first) {
    match *m = &games[0];
    memset(m, 0, sizeof *m);
    m->have = 1;
    m->host = host;
    strcpy(m->id, id);
    strcpy(m->key, key);
    strcpy(m->foe, name);
    if (!host) snprintf(m->addr, sizeof m->addr, "%s", net.addr);
    g = m;
    their_sleep = their_busy = 0;
    message[0] = 0;
    new_round(m, first);
    save_game(m);
    page_wanted = P_PLACE;
}
static int on_player(const char *name) { int f = below(2); begin_net(1, net.id, net.key, name, !f); return f; }
static int on_welcome(const char *id, const char *key, const char *name, int first) { begin_net(0, id, key, name, first); return 1; }
static void on_refused(void) {
    if (page == P_JOIN) { snprintf(message, sizeof message, "That Kindle isn't looking for a player now."); net.addr[0] = 0; return; }
    their_busy = 1; /* another game, or another Kindle at that address. Keep the save and keep trying. */
}
static void on_up(void) {
    their_sleep = their_busy = 0;
    if (!g->host && strcmp(g->addr, net.addr)) { snprintf(g->addr, sizeof g->addr, "%s", net.addr); save_game(g); }
    send_state();
    if (over(g)) send_reveal();
    send_shot();
}

/* One line from the other Kindle. Every line can safely come twice: after a
 * dropped link both ends say again whatever may not have arrived. */
static int handle(const char *t) {
    int r = -1, n = -1, a = -1, b = 0, c = 0, d = 0, end = 0;
    if (!strcmp(t, "SLEEP")) { their_sleep = 1; return 1; }
    if (sscanf(t, "STATE %d %d %d%n", &r, &n, &a, &end) == 3 && !t[end]) {
        if (n < 0 || n > 1 || a < 0 || a > 1) return 0;
        if (r == g->round + 1 && over(g)) rematch(); /* they saw both asks first */
        else if (r == g->round - 1) return 1;                  /* they are about to see ours */
        else if (r != g->round) return 0;
        g->their_ready |= n;
        g->their_want |= a;
        int again = over(g) && g->want && g->their_want;
        if (again) rematch();
        save_game(g);
        if (again) send_state();
        return 1;
    }
    if (sscanf(t, "FIRE %d %d %d%n", &r, &n, &a, &end) == 3 && !t[end]) {
        if (r != g->round) return r < g->round;
        if (n < 0 || a < 0 || a >= CELLS || n > g->nin) return 0;
        if (n < g->nin) { 
            if (g->in[n] != a) return 0;
            send_result(n);
            if (over(g)) send_reveal();
            send_shot(); /* ours may have reached them before this answer did, and been passed over */
            return 1;
        }
        if (g->pending >= 0) return 1; /* our answer was lost: they'll give it again, then fire again */
        if (!their_turn(g) || already(g->in, g->nin, a)) return 0;
        take_shot(g, a);
        save_game(g);
        idle_touch(); /* a move just landed: stay awake to answer it */
        send_result(n);
        if (over(g)) send_reveal();
        return 1;
    }
    int got = sscanf(t, "RESULT %d %d %d %d %d %d", &r, &n, &a, &b, &c, &d);
    if (got == 3 || got == 6) {
        if (r != g->round || n < g->nshots) return 1;
        if (n != g->nshots || (a == SUNK) != (got == 6) || !take_result(g, a, b, c, d)) return 0;
        save_game(g);
        if (over(g)) send_reveal();
        return 1;
    }
    fleet f;
    int v[10];
    if (sscanf(t, "FLEET %d %d %d %d %d %d %d %d %d %d %d", &r, v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8, v + 9) == 11) {
        if (r != g->round || g->shown || !over(g)) return 1; /* not over here yet: it comes again after the last answer */
        for (int k = 0; k < SHIPS; k++) {
            if (v[2 * k] < 0 || v[2 * k] >= CELLS || v[2 * k + 1] < 0 || v[2 * k + 1] > 1) return 0;
            f.at[k] = (uint8_t)v[2 * k];
            f.down[k] = (uint8_t)v[2 * k + 1];
            if (g->known >> k & 1 && (f.at[k] != g->theirs.at[k] || f.down[k] != g->theirs.down[k])) return 0;
        }
        if (!fleet_ok(&f)) return 0;
        g->theirs = f;
        g->shown = 1;
        save_game(g);
        return 1;
    }
    return 1; /* something a later version says */
}
static void on_line(const char *t) {
    if (!g->have || g->solo) return;
    if (!handle(t)) { fprintf(stderr, "broadside: didn't expect \"%s\"\n", t); drop(); net.dialled = mono_ms(); }
}

/* Opens the link for the saved game. */
static void link_resume(void) {
    if (!g->have || g->solo) return;
    link_start(g->host ? LINK_HOST : LINK_JOIN);
    strcpy(net.id, g->id);
    strcpy(net.key, g->key);
    strcpy(net.me, my_name);
    snprintf(net.addr, sizeof net.addr, "%s", g->addr);
}
static void start_hosting(void) {
    link_start(LINK_HOST);
    new_id(net.id, 8);
    new_id(net.key, 16);
    strcpy(net.me, my_name);
    net.open = 1;
}
static void start_joining(void) {
    link_start(LINK_JOIN);
    net.id[0] = net.key[0] = net.addr[0] = 0;
    strcpy(net.me, my_name);
}

/* ---- the pages' shared pieces ----------------------------------------------------------------- */

static void say_line(char *drawn, int n, const char *t, int y, int bold) {
    text_fit(bold ? &f_ui_bold : &f_ui, 34, t, W - 2 * MARGIN, drawn, n);
    fill(0, y, W, 46, WHITE);
    text_center(bold ? &f_ui_bold : &f_ui, 34, W / 2, y + 2, drawn, BLACK);
}

#define CELL 88
#define BX 116
#define BY 256
#define SAY_Y 160
static rect cell_r(int s) { return (rect){BX + s % N * CELL + 2, BY + s / N * CELL + 2, CELL - 4, CELL - 4}; }
static int cell_at(int x, int y) {
    if (x < BX || y < BY || x >= BX + N * CELL || y >= BY + N * CELL) return -1;
    return (y - BY) / CELL * N + (x - BX) / CELL;
}
static const char *spot(int s) { static char t[2][16]; static int i; i ^= 1; snprintf(t[i], 16, "%c%d", 'A' + s % N, s / N + 1); return t[i]; }

/* How each square looks: what is on it, and which way a ship runs on. */
enum { L_WATER, L_MISS, L_HIT, L_SUNK, L_SHIP, L_PICKED, L_REVEALED };
static int aim = -1, picked = -1;
static unsigned joins(const fleet *f, int k, int s) {
    int step = f->down[k] ? N : 1;
    int before = s != f->at[k], after = s != square(f->at[k], f->down[k], SIZE[k] - 1);
    return (unsigned)(step == 1 ? before | after << 1 : before << 2 | after << 3);
}
static unsigned look(int s) {
    unsigned l = L_WATER, j = 0;
    if (page == P_PLACE) {
        int k = ship_at(&g->mine, ALL_SUNK, s);
        if (k >= 0) { l = k == picked ? L_PICKED : L_SHIP; j = joins(&g->mine, k, s); }
        return l | j << 4 | 1u << 31;
    }
    for (int i = 0; i < g->nshots; i++) if (g->shots[i] == s) l = L_MISS + g->res[i];
    int k = ship_at(&g->theirs, g->shown && over(g) ? ALL_SUNK : g->known, s);
    if (k >= 0 && l == L_SUNK) j = joins(&g->theirs, k, s);
    if (k >= 0 && l == L_WATER) { l = L_REVEALED; j = joins(&g->theirs, k, s); }
    int last = g->nshots && g->shots[g->nshots - 1] == s && !over(g);
    return l | j << 4 | (unsigned)(s == aim) << 8 | (unsigned)(s == g->pending) << 9 | (unsigned)last << 10 | 1u << 31;
}
static unsigned drawn[CELLS];

static void cross(rect r, int in, int t, unsigned char ink) {
    line(r.x + in, r.y + in, r.x + r.w - in, r.y + r.h - in, t, ink);
    line(r.x + r.w - in, r.y + in, r.x + in, r.y + r.h - in, t, ink);
}
static void draw_cell(int s) {
    rect r = cell_r(s);
    unsigned l = look(s), kind = l & 15, j = l >> 4 & 15;
    float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
    fill(r.x, r.y, r.w, r.h, kind == L_HIT ? 0xD0 : WHITE);
    if (kind >= L_SUNK) {
        unsigned char ink = kind == L_SHIP ? 0x80 : kind == L_REVEALED ? 0xB0 : BLACK;
        int x0 = j & 1 ? 0 : 10, x1 = j & 2 ? 0 : 10, y0 = j & 4 ? 0 : 10, y1 = j & 8 ? 0 : 10;
        fill(r.x + x0, r.y + y0, r.w - x0 - x1, r.h - y0 - y1, ink);
    }
    if (kind == L_MISS) disc(cx, cy, 11, 0x40);
    if (kind == L_HIT) cross(r, 18, 9, BLACK);
    if (kind == L_SUNK) cross(r, 24, 7, WHITE);
    if (l >> 10 & 1) frame(r.x, r.y, r.w, r.h, 4, BLACK); /* the last shot */
    if (l >> 9 & 1) { ring(cx, cy, 22, 5, BLACK); disc(cx, cy, 6, BLACK); } /* on its way */
    if (l >> 8 & 1) {
        ring(cx, cy, 26, 5, BLACK);
        fill(r.x + 4, (int)cy - 2, 26, 5, BLACK); fill(r.x + r.w - 30, (int)cy - 2, 26, 5, BLACK);
        fill((int)cx - 2, r.y + 4, 5, 26, BLACK); fill((int)cx - 2, r.y + r.h - 30, 5, 26, BLACK);
    }
    drawn[s] = l;
}
static void draw_board(void) {
    for (int i = 0; i <= N; i++) {
        int t = i % N ? 2 : 4;
        fill(BX - 2, BY + i * CELL - t / 2, N * CELL + 4, t, i % N ? 0x70 : BLACK);
        fill(BX + i * CELL - t / 2, BY - 2, t, N * CELL + 4, i % N ? 0x70 : BLACK);
    }
    for (int i = 0; i < N; i++) {
        char a[2] = {(char)('A' + i), 0}, b[4];
        snprintf(b, sizeof b, "%d", i + 1);
        text_center(&f_ui_bold, 32, BX + i * CELL + CELL / 2, BY - 42, a, 0x30);
        text_center(&f_ui_bold, 32, BX - 34, BY + i * CELL + CELL / 2 - 19, b, 0x30);
    }
    for (int s = 0; s < CELLS; s++) draw_cell(s);
}
/* Redraws the squares that changed. Each is sent by itself with a flash, so
 * nothing ghosts, unless there are so many that the board does better as one.
 * The PW4 can drop an update that lands on one still in flight, so the press
 * under the finger has to finish first. */
static void update_board(void) {
    int n = 0;
    for (int s = 0; s < CELLS; s++) n += look(s) != drawn[s];
    if (!n) return;
    wait_last_update();
    for (int s = 0; s < CELLS; s++) {
        if (look(s) == drawn[s]) continue;
        rect r = cell_r(s);
        draw_cell(s);
        if (n <= 12) refresh(r.x, r.y, r.w, r.h, WF_GC16, 1, 0);
    }
    if (n > 12) refresh(BX - 2, BY - 2, N * CELL + 4, N * CELL + 4, WF_GC16, 1, 0);
}

/* A wide button with a title and a line under it. */
static void row_draw(rect r, const char *title, const char *about) {
    char t[96];
    rrect_line(r.x + 2, r.y + 2, r.w - 4, r.h - 4, 28, 4, BLACK);
    text_fit(&f_serif_bold, 58, title, r.w - 80, t, sizeof t);
    text(&f_serif_bold, 58, r.x + 40, r.y + (about ? 18 : (r.h - 68) / 2), t, BLACK);
    if (!about) return;
    text_fit(&f_ui, 32, about, r.w - 80, t, sizeof t);
    text(&f_ui, 32, r.x + 42, r.y + r.h - 56, t, 0x30);
}

/* ---- the menu, hosting and joining --------------------------------------------------------------- */

enum { M_CONTINUE, M_HOST, M_JOIN, M_SOLO, M_NAME, MENU_ROWS };
static rect menu_r(int i) {
    int skip = !games[0].have;
    return i == M_CONTINUE && skip ? (rect){0, 0, 0, 0} : (rect){MARGIN, 196 + (i - skip) * 186, W - 2 * MARGIN, 156};
}
static void draw_menu(void) {
    char t[80], a[80];
    match *m = &games[0], *k = &games[1];
    header("Broadside");
    if (m->have) {
        snprintf(t, sizeof t, "Continue with %s", m->foe);
        snprintf(a, sizeof a, over(m) ? "Game over, %d to %d" : m->wins + m->losses ? "Round %d, %d to %d" : "Your game over Wi-Fi",
                 over(m) ? m->wins : m->round, over(m) ? m->losses : m->wins, m->losses);
        row_draw(menu_r(M_CONTINUE), t, a);
    }
    row_draw(menu_r(M_HOST), "Host a game", "This Kindle waits, the other one joins");
    row_draw(menu_r(M_JOIN), "Join a game", "Find a Kindle that's hosting on this Wi-Fi");
    row_draw(menu_r(M_SOLO), "Play the Kindle", k->have && !over(k) ? "Carry on your game" : "One player, no Wi-Fi needed");
    snprintf(t, sizeof t, "You're %s", my_name);
    row_draw(menu_r(M_NAME), t, "Tap to change your name");
    if (m->have) text_center(&f_ui, 30, W / 2, 1160, "Hosting or joining replaces your Wi-Fi game once someone's in.", 0x40);
}

static char say_drawn[128], host_drawn[24];
static void host_say(char *t, int n) {
    if (!net.online) snprintf(t, n, "No Wi-Fi yet. Join a network in the Wi-Fi app.");
    else snprintf(t, n, "Waiting for the other Kindle...");
}
static void draw_host(void) {
    char t[96];
    header("Host a game");
    text_center(&f_ui, 38, W / 2, 330, "On the other Kindle, open Broadside,", BLACK);
    text_center(&f_ui, 38, W / 2, 384, "tap Join a game and pick", BLACK);
    text_center(&f_serif_bold, 92, W / 2, 452, my_name, BLACK);
    ornament(640);
    text_center(&f_ui, 34, W / 2, 700, "If it doesn't show up there, type this address instead:", 0x30);
    if (net.online) my_address(host_drawn); else host_drawn[0] = 0;
    text_center(&f_ui_bold, 72, W / 2, 770, host_drawn[0] ? host_drawn : "-", BLACK);
    host_say(t, sizeof t);
    say_line(say_drawn, sizeof say_drawn, t, 960, 1);
    text_center(&f_ui, 30, W / 2, 1380, "Both Kindles need to be on the same Wi-Fi network.", 0x40);
}

static rect join_r(int i) { return (rect){MARGIN, 250 + i * 176, W - 2 * MARGIN, 150}; }
static const rect type_btn = {MARGIN, 1300, 1072 - 2 * MARGIN, 96};
static caller shown_callers[CALLERS];
static int nshown;
static void join_say(char *t, int n) {
    if (message[0]) snprintf(t, n, "%s", message);
    else if (!net.online) snprintf(t, n, "No Wi-Fi yet. Join a network in the Wi-Fi app.");
    else if (net.addr[0]) snprintf(t, n, net.tried ? "No answer from %s yet, still trying..." : "Joining %s...", net.addr);
    else snprintf(t, n, ncallers ? "Tap a player to join." : "Looking for a Kindle that's hosting...");
}
static void draw_join(void) {
    char t[96];
    header("Join a game");
    join_say(t, sizeof t);
    say_line(say_drawn, sizeof say_drawn, t, 176, 1);
    nshown = ncallers;
    memcpy(shown_callers, callers, sizeof callers);
    for (int i = 0; i < nshown; i++) row_draw(join_r(i), shown_callers[i].name, shown_callers[i].addr);
    pill(type_btn, "Type an address", 0);
}
static int callers_changed(void) {
    if (nshown != ncallers) return 1;
    for (int i = 0; i < nshown; i++) if (strcmp(callers[i].id, shown_callers[i].id) || strcmp(callers[i].addr, shown_callers[i].addr)) return 1;
    return 0;
}

/* ---- placing the ships --------------------------------------------------------------------------------- */

#define PLACE_Y 1172
enum { B_TURN, B_SHUFFLE, B_READY, PLACE_BUTTONS };
static rect place_r(int i) {
    if (i == B_READY) return (rect){BX, PLACE_Y + 126, N * CELL, 112};
    return (rect){BX + i * (N * CELL / 2 + 10), PLACE_Y, N * CELL / 2 - 10, 96};
}
static void place_say(char *t, int n) {
    if (message[0]) snprintf(t, n, "%s", message);
    else if (picked >= 0) snprintf(t, n, "Tap where the %s goes, or tap Turn.", SHIP[picked]);
    else if (g->solo) snprintf(t, n, "Tap a ship to move it.");
    else snprintf(t, n, g->their_ready ? "%s is ready. Tap a ship to move it." : "You're playing %s. Tap a ship to move it.", g->foe);
}
static void draw_place(void) {
    char t[96];
    header("Your fleet");
    place_say(t, sizeof t);
    say_line(say_drawn, sizeof say_drawn, t, SAY_Y, 1);
    draw_board();
    pill(place_r(B_TURN), "Turn", 0);
    pill(place_r(B_SHUFFLE), "Shuffle", 0);
    pill(place_r(B_READY), "Ready", 1);
}
/* Slides a ship back onto the board, then checks for others. */
static int move_ship(int k, int at, int down) {
    int x = at % N, y = at / N;
    if (down && y + SIZE[k] > N) y = N - SIZE[k];
    if (!down && x + SIZE[k] > N) x = N - SIZE[k];
    at = y * N + x;
    if (!clear_for(&g->mine, ALL_SUNK, k, at, down)) return 0;
    g->mine.at[k] = (uint8_t)at;
    g->mine.down[k] = (uint8_t)down;
    return 1;
}

/* ---- the battle ------------------------------------------------------------------------------------------- */

#define MINI 26
#define MX MARGIN
#define MY 1168
#define SIDE 356
static const rect fire_btn = {SIDE, 1336, 1072 - MARGIN - SIDE, 92};
static unsigned mini_drawn, side_drawn;
static char fire_drawn[32];

static unsigned mini_look(void) { return (unsigned)g->nin | (unsigned)g->round << 8 | 1u << 31; }
static unsigned side_look(void) { return (unsigned)g->known | 1u << 31; }

/* Your own water, small: ships, and where they fired. */
static void draw_mini(void) {
    fill(MX - 2, MY - 2, N * MINI + 5, N * MINI + 5, WHITE);
    for (int s = 0; s < CELLS; s++) {
        int x = MX + s % N * MINI, y = MY + s / N * MINI, k = ship_at(&g->mine, ALL_SUNK, s);
        int taken = already(g->in, g->nin, s);
        if (k >= 0) fill(x + 1, y + 1, MINI - 1, MINI - 1, taken ? BLACK : 0x90);
        if (taken && k >= 0) cross((rect){x + 1, y + 1, MINI - 1, MINI - 1}, 6, 3, WHITE);
        else if (taken) disc(x + MINI / 2.0f + 0.5f, y + MINI / 2.0f + 0.5f, 4.5f, BLACK);
    }
    for (int i = 0; i <= N; i++) {
        fill(MX, MY + i * MINI, N * MINI + 1, 1, i % N ? 0xA0 : BLACK);
        fill(MX + i * MINI, MY, 1, N * MINI + 1, i % N ? 0xA0 : BLACK);
    }
    if (g->nin) {
        int s = g->in[g->nin - 1];
        frame(MX + s % N * MINI - 1, MY + s / N * MINI - 1, MINI + 3, MINI + 3, 3, BLACK);
    }
    mini_drawn = mini_look();
}
/* Their ships, crossed out as they sink. */
#define SIDE_H 160
static void draw_side(void) {
    char t[64];
    fill(SIDE, MY - 4, W - SIDE, SIDE_H, WHITE);
    if (g->solo) snprintf(t, sizeof t, "The Kindle's ships");
    else snprintf(t, sizeof t, "%s's ships", g->foe);
    text(&f_ui_bold, 30, SIDE, MY - 4, t, BLACK);
    for (int k = 0; k < SHIPS; k++) {
        int x = SIDE + (k % 2) * 330, y = MY + 40 + k / 2 * 40, sunk = g->known >> k & 1;
        for (int i = 0; i < SIZE[k]; i++) fill(x + i * 22, y + 6, 20, 20, sunk ? 0xB8 : BLACK);
        text(&f_ui, 28, x + 122, y - 2, SHIP[k], sunk ? 0x90 : BLACK);
        if (sunk) fill(x, y + 15, 122 + text_width(&f_ui, 28, SHIP[k]), 3, BLACK);
    }
    side_drawn = side_look();
}
static void fire_label(char *t, int n) {
    if (over(g)) snprintf(t, n, g->want ? "Waiting..." : "Rematch");
    else if (aim >= 0) snprintf(t, n, "Fire at %s", spot(aim));
    else snprintf(t, n, "Fire");
}
static int fire_live(void) { return over(g) ? !g->want : aim >= 0 && my_turn(g); }
static void draw_fire(void) {
    char t[31];
    fire_label(t, sizeof t);
    fill(fire_btn.x, fire_btn.y, fire_btn.w, fire_btn.h, WHITE);
    if (fire_live()) pill(fire_btn, t, 1);
    else {
        rrect_line(fire_btn.x + 1.5f, fire_btn.y + 1.5f, fire_btn.w - 3, fire_btn.h - 3, fire_btn.h / 2.0f - 1.5f, 3, 0x90);
        text_center(&f_ui_bold, 38, fire_btn.x + fire_btn.w / 2, fire_btn.y + 24, t, 0x70);
    }
    snprintf(fire_drawn, sizeof fire_drawn, "%d%s", fire_live(), t);
}

static void play_say(char *t, int n) {
    char last[72] = "";
    const char *foe = g->solo ? "The Kindle" : g->foe;
    int away = !g->solo && !net.up, k;
    if (message[0]) { snprintf(t, n, "%s", message); return; }
    if (over(g)) {
        snprintf(t, n, g->their_want && !g->want ? "%s %d to %d. They want a rematch." : "%s %d to %d.", won(g) ? "You win!" : "Your fleet is sunk.", g->wins, g->losses);
        return;
    }
    const char *why = !net.online ? "No Wi-Fi" : their_sleep ? "Their Kindle's asleep" : their_busy ? "They're in another game" : "Reconnecting";
    if (!g->their_ready) {
        if (away) snprintf(t, n, "%s. Waiting for %s to get ready.", why, foe);
        else snprintf(t, n, "Waiting for %s to place their ships...", foe);
        return;
    }
    if (g->pending >= 0) {
        if (away) snprintf(t, n, "%s. Your shot lands when %s is back.", why, foe);
        else snprintf(t, n, "Shot fired at %s...", spot(g->pending));
        return;
    }
    if (my_turn(g)) {
        if (g->nin) {
            int s = g->in[g->nin - 1], r = shot_result(&g->mine, g->in, g->nin - 1, &k);
            if (r == MISS) snprintf(last, sizeof last, "%s missed at %s. ", foe, spot(s));
            else snprintf(last, sizeof last, "%s %s your %s! ", foe, r == SUNK ? "sank" : "hit", SHIP[k]);
        }
        snprintf(t, n, "%s%s", last, g->nin ? "Your turn." : "You go first. Tap a square to aim.");
        return;
    }
    if (g->nshots) {
        int s = g->shots[g->nshots - 1], r = g->res[g->nshots - 1];
        k = ship_at(&g->theirs, g->known, s);
        if (r == SUNK && k >= 0) snprintf(last, sizeof last, "You sank the %s! ", SHIP[k]);
        else snprintf(last, sizeof last, "%s at %s. ", r == MISS ? "Miss" : "Hit", spot(s));
    }
    if (away) snprintf(t, n, "%s%s.", last, why);
    else snprintf(t, n, "%s%s's turn%s", last, foe, g->nshots ? "." : " first.");
}
static void draw_play(void) {
    char t[128], title[40];
    if (g->solo) snprintf(title, sizeof title, "You vs the Kindle");
    else snprintf(title, sizeof title, "You vs %s", g->foe);
    header(title);
    play_say(t, sizeof t);
    say_line(say_drawn, sizeof say_drawn, t, SAY_Y, 1);
    draw_board();
    draw_mini();
    draw_side();
    draw_fire();
}

/* ---- keeping the page up to date ----------------------------------------------------------------------------- */

static void draw_page(void) {
    if (page == P_MENU) draw_menu();
    else if (page == P_HOST) draw_host();
    else if (page == P_JOIN) draw_join();
    else if (page == P_PLACE) draw_place();
    else draw_play();
}
static void show(int p) {
    press_forget();
    if (p != page) message[0] = 0;
    page = p;
    page_wanted = -1;
    aim = picked = -1;
    draw_page();
    flip_flash();
}
static void update_say(int y) {
    char t[128], fit[128];
    if (page == P_HOST) host_say(t, sizeof t);
    else if (page == P_JOIN) join_say(t, sizeof t);
    else if (page == P_PLACE) place_say(t, sizeof t);
    else play_say(t, sizeof t);
    text_fit(&f_ui_bold, 34, t, W - 2 * MARGIN, fit, sizeof fit);
    if (!strcmp(fit, say_drawn)) return;
    say_line(say_drawn, sizeof say_drawn, t, y, 1);
    refresh(0, y, W, 46, WF_GC16, 1, 0);
}
/* Brings the page up to date after a tap or a line from the network. Each
 * part that changed is sent once, so no two updates overlap. */
static void settle(void) {
    char t[31], now[34];
    if (page_wanted >= 0) { show(page_wanted); return; }
    if (page == P_MENU) { press_off(); return; }
    if (page == P_HOST) {
        char a[16] = "";
        press_off();
        if (net.online) my_address(a);
        if (strcmp(a, host_drawn)) { draw_host(); flip_flash(); return; }
        update_say(960);
        return;
    }
    if (page == P_JOIN) {
        press_off();
        if (callers_changed()) { draw_join(); flip_flash(); return; }
        update_say(176);
        return;
    }
    if (page == P_PLACE) { press_off(); update_board(); update_say(SAY_Y); return; }
    if (!my_turn(g)) aim = -1;
    fire_label(t, sizeof t);
    snprintf(now, sizeof now, "%d%s", fire_live(), t);
    int button = strcmp(now, fire_drawn);
    if (button && pressed.px && pressed_r.y == fire_btn.y) press_forget();
    else press_off();
    update_board();
    if (mini_look() != mini_drawn) { draw_mini(); refresh(MX - 2, MY - 2, N * MINI + 5, N * MINI + 5, WF_GC16, 1, 0); }
    if (side_look() != side_drawn) { draw_side(); refresh(SIDE, MY - 4, W - SIDE, SIDE_H, WF_GC16, 1, 0); }
    if (button) { wait_last_update(); draw_fire(); refresh(fire_btn.x, fire_btn.y, fire_btn.w, fire_btn.h, WF_GC16, 1, 0); }
    update_say(SAY_Y);
}

/* The Kindle takes a moment over its shot, so you see yours land first. */
static long reply_at;
#ifndef REPLY_MS
#define REPLY_MS 1200
#endif

/* ---- taps ------------------------------------------------------------------------------------------------------- */

static void open_game(match *m) {
    g = m;
    their_sleep = their_busy = 0;
    link_resume();
    show(g->ready ? P_PLAY : P_PLACE);
    reply_at = 0;
}
static void go_menu(void) { link_off(); show(P_MENU); }

static void menu_tap(int i) {
    if (i == M_CONTINUE) open_game(&games[0]);
    else if (i == M_HOST) { start_hosting(); show(P_HOST); }
    else if (i == M_JOIN) { start_joining(); show(P_JOIN); }
    else if (i == M_SOLO) {
        match *m = &games[1];
        if (!m->have) {
            m->have = 1;
            m->solo = 1;
            strcpy(m->foe, "The Kindle");
            new_round(m, below(2));
            fleet_random(&m->theirs);
            m->their_ready = 1;
            save_game(m);
        }
        open_game(m);
    } else if (i == M_NAME) {
        char t[NAME_MAX_ + 1];
        press_forget();
        snprintf(t, sizeof t, "%s", strcmp(my_name, "Player") ? my_name : "");
        if (text_entry("Your name", "What the other player sees:", t, sizeof t, 0)) { clean_name(my_name, t); save_name(); }
        show(P_MENU);
    }
}
static void place_tap(int i) {
    if (i == B_TURN) {
        if (picked < 0) { snprintf(message, sizeof message, "Tap a ship first."); return; }
        if (!move_ship(picked, g->mine.at[picked], !g->mine.down[picked])) snprintf(message, sizeof message, "No room to turn it there.");
    } else if (i == B_SHUFFLE) { fleet_random(&g->mine); picked = -1; }
    else {
        g->ready = 1;
        save_game(g);
        send_state();
        page_wanted = P_PLAY;
        return;
    }
    save_game(g);
}
static void place_cell(int s) {
    int k = ship_at(&g->mine, ALL_SUNK, s);
    if (k >= 0 && k != picked) { picked = k; return; }
    if (picked < 0) return;
    if (k == picked) { picked = -1; return; }
    if (!move_ship(picked, s, g->mine.down[picked])) snprintf(message, sizeof message, "Another ship is in the way.");
    else save_game(g);
}
static void fire_tap(void) {
    if (over(g)) {
        if (g->want) return;
        g->want = 1;
        if (g->solo) g->their_want = 1;
        save_game(g);
        send_state();
        if (g->their_want) { rematch(); save_game(g); send_state(); }
        return;
    }
    if (!my_turn(g) || aim < 0) return;
    int s = aim;
    aim = -1;
    fire(s);
}
static void play_cell(int s) {
    if (!my_turn(g)) return;
    if (already(g->shots, g->nshots, s)) { snprintf(message, sizeof message, "You've already fired at %s.", spot(s)); return; }
    if (s == aim) { fire_tap(); return; } /* a second tap fires */
    aim = s;
}

static void sleep_with_link(void) {
    int role = net.role;
    link_send("SLEEP");
    ports_close(); /* the other end sees it at once instead of after a silence */
    sleep_now();
    if (role != LINK_OFF) net.checked = net.dialled = net.called = 0;
}

/* One event. Returns 1 when it's time to leave. */
static int app_event(event e) {
    int s = page == P_PLACE || page == P_PLAY ? cell_at(e.x, e.y) : -1;
    if (e.type == EV_POWER) { press_off(); sleep_with_link(); return 0; }
    if (e.type == EV_DOWN) {
        if (hit(back_btn, e.x, e.y)) press_on(back_btn);
        else if (s >= 0 && (page == P_PLACE || my_turn(g))) press_on(cell_r(s));
        else if (page == P_MENU) { for (int i = 0; i < MENU_ROWS; i++) if (hit(menu_r(i), e.x, e.y)) press_on(menu_r(i)); }
        else if (page == P_JOIN) {
            for (int i = 0; i < nshown; i++) if (hit(join_r(i), e.x, e.y)) press_on(join_r(i));
            if (hit(type_btn, e.x, e.y)) press_on(type_btn);
        } else if (page == P_PLACE) { for (int i = 0; i < PLACE_BUTTONS; i++) if (hit(place_r(i), e.x, e.y)) press_on(place_r(i)); }
        else if (page == P_PLAY && hit(fire_btn, e.x, e.y) && fire_live()) press_on(fire_btn);
        return 0;
    }
    if (e.type != EV_TAP) return 0;
    message[0] = 0;
    if (hit(back_btn, e.x, e.y)) {
        if (page == P_MENU) { press_forget(); return 1; }
        go_menu();
        return 0;
    }
    if (page == P_MENU) {
        for (int i = 0; i < MENU_ROWS; i++) if (hit(menu_r(i), e.x, e.y)) { menu_tap(i); return 0; }
    } else if (page == P_JOIN) {
        for (int i = 0; i < nshown; i++) if (hit(join_r(i), e.x, e.y)) { link_dial(shown_callers[i].addr); break; }
        if (hit(type_btn, e.x, e.y)) {
            char t[40] = "";
            struct in_addr a;
            press_forget();
            if (text_entry("Address", "The address on the other Kindle:", t, sizeof t, 0)) {
                if (inet_pton(AF_INET, t, &a) == 1) link_dial(t);
                else snprintf(message, sizeof message, "That isn't an address, like 192.168.1.42.");
            }
            draw_join();
            flip_flash();
            return 0;
        }
    } else if (s >= 0) {
        if (pressed.px) drawn[s] = 0; /* it is still black from the press */
        press_forget();
        if (page == P_PLACE) place_cell(s);
        else play_cell(s);
    } else if (page == P_PLACE) {
        for (int i = 0; i < PLACE_BUTTONS; i++) if (hit(place_r(i), e.x, e.y)) { place_tap(i); break; }
    } else if (page == P_PLAY && hit(fire_btn, e.x, e.y)) fire_tap();
    settle();
    return 0;
}

/* Runs what goes by the clock, then shows whatever changed, unless a finger
 * is down: it waits for that to lift, so a button never moves under it. */
static void app_step(void) {
    link_tick();
    if (page == P_PLAY && g->solo && their_turn(g)) {
        if (!reply_at) reply_at = mono_ms() + REPLY_MS;
        else if (mono_ms() >= reply_at) { reply_at = 0; solo_reply(); }
    } else reply_at = 0;
    if (!pressed.px) settle();
}
#ifndef TICK_MS
#define TICK_MS 1000
#endif
static int app_timeout(void) {
    if (reply_at) { long left = reply_at - mono_ms(); return left < 20 ? 20 : (int)left; }
    return net.role != LINK_OFF ? TICK_MS : -1;
}

/* input_wait, but the network can end it too. */
static event wait_any(void) {
    struct pollfd p[LINK_FDS + INPUT_FDS];
    if (!events_waiting() && net.role != LINK_OFF) {
        int n = link_fds(p);
        n += input_fds(p + n);
        if (poll(p, (nfds_t)n, app_timeout()) > 0) link_ready(p);
        return input_wait(0);
    }
    return input_wait(app_timeout());
}

static void app_start(uint64_t seed) {
    rng_seed(seed);
    idle_hook = sleep_with_link;
    load_name();
    load_game(&games[0]);
    load_game(&games[1]);
    page_wanted = -1;
    page = P_MENU;
    draw_page();
    flip_flash();
}

#ifndef NO_MAIN
int main(void) {
    if (fb_open() || fonts_load()) return 1;
    input_open();
    uint64_t seed = 0;
    FILE *f = fopen("/dev/urandom", "r");
    if (!f || fread(&seed, sizeof seed, 1, f) != 1) seed = (uint64_t)time(0) << 20 ^ (uint64_t)getpid();
    if (f) fclose(f);
    app_start(seed);
    for (;;) {
        event e = wait_any();
        if (e.type != EV_NONE && app_event(e)) break;
        app_step();
    }
    link_quit(); /* closes the firewall again */
    return 0;
}
#endif
