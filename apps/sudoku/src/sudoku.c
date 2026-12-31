/* sudoku: number puzzles made on the Kindle, for Inkwell. Tap a square, then
 * a digit. Notes pencils small digits in, Check marks what's wrong, and the
 * game is saved to /mnt/us/sudoku after every move. The engine that makes and
 * grades the puzzles is in engine.h. Clues are printed and your own digits
 * are handwritten, so the two are easy to tell apart without colour. */
#include "ui.h"
#include "engine.h"

#ifndef SAVE_DIR /* a host test points this at a scratch folder */
#define SAVE_DIR "/mnt/us/sudoku"
#endif
#define SAVE_FILE SAVE_DIR "/game.txt"

typedef struct { const char *name, *about; } level_info;
static const level_info INFO[LEVELS] = {
    {"Easy", "One place left for a digit at a time"},
    {"Medium", "Fewer clues, a little more looking"},
    {"Hard", "Pairs, and digits boxed into a line"},
    {"Expert", "Triples, X-wings and Y-wings"},
};

/* ---- the game ------------------------------------------------------------------ */

typedef struct { uint8_t v[81]; uint16_t note[81]; } marks;

static uint8_t given[81], answer[81], wrong[81];
static marks now;
static int have_game, level, won, notes_on, sel = -1;
static int solved[LEVELS];
static char message[96]; /* shown instead of the squares left, until the next tap */

#define UNDOS 256
static marks undos[UNDOS];
static int undo_top, undo_n;

static void undo_push(void) {
    undos[undo_top] = now;
    undo_top = (undo_top + 1) % UNDOS;
    if (undo_n < UNDOS) undo_n++;
}
static int undo_pop(void) {
    if (!undo_n) return 0;
    undo_top = (undo_top + UNDOS - 1) % UNDOS;
    undo_n--;
    now = undos[undo_top];
    return 1;
}

static int squares_left(void) { int n = 0; for (int s = 0; s < 81; s++) n += !now.v[s]; return n; }
static int placed(int d) { int n = 0; for (int s = 0; s < 81; s++) n += now.v[s] == d; return n; }

static void begin_puzzle(int lv) {
    make_puzzle(lv, given, answer);
    memset(&now, 0, sizeof now);
    memcpy(now.v, given, 81);
    memset(wrong, 0, sizeof wrong);
    level = lv;
    have_game = 1;
    won = notes_on = undo_n = 0;
    sel = -1;
    message[0] = 0;
}

static void save_game(void) {
    mkdir(SAVE_DIR, 0755);
    FILE *f = save_begin(SAVE_FILE);
    if (!f) return;
    fprintf(f, "sudoku 1\nsolved %d %d %d %d\n", solved[0], solved[1], solved[2], solved[3]);
    if (have_game) {
        fprintf(f, "level %d won %d notes %d\ngiven ", level, won, notes_on);
        for (int s = 0; s < 81; s++) fputc('0' + given[s], f);
        fprintf(f, "\nboard ");
        for (int s = 0; s < 81; s++) fputc('0' + now.v[s], f);
        fprintf(f, "\npencil ");
        for (int s = 0; s < 81; s++) fprintf(f, "%03x", now.note[s]);
        fputc('\n', f);
    }
    save_end(f, SAVE_FILE, 0);
}

static int read_digits(const char *t, uint8_t *out) {
    for (int s = 0; s < 81; s++) {
        if (t[s] < '0' || t[s] > '9') return 0;
        out[s] = (uint8_t)(t[s] - '0');
    }
    return 1;
}
/* Anything odd in the file means no saved game, never a broken one. */
static void load_game(void) {
    FILE *f = fopen(SAVE_FILE, "r");
    if (!f) return;
    char g[82] = "", b[82] = "", p[244] = "";
    int ver = 0, n[LEVELS] = {0}, lv = -1, w = 0, no = 0;
    int ok = fscanf(f, "sudoku %d solved %d %d %d %d", &ver, &n[0], &n[1], &n[2], &n[3]) == 5 && ver == 1;
    if (ok) for (int i = 0; i < LEVELS; i++) solved[i] = n[i] > 0 ? n[i] : 0;
    ok = ok && fscanf(f, " level %d won %d notes %d given %81s board %81s pencil %243s", &lv, &w, &no, g, b, p) == 6;
    fclose(f);
    marks m = {{0}, {0}};
    uint8_t cl[81];
    if (!ok || lv < 0 || lv >= LEVELS || strlen(p) != 243 || !read_digits(g, cl) || !read_digits(b, m.v)) return;
    if (clues(cl) < 17 || solve(cl, 2, answer) != 1) return;
    for (int s = 0; s < 81; s++) {
        char h[4] = {p[s * 3], p[s * 3 + 1], p[s * 3 + 2], 0}, *end;
        m.note[s] = (uint16_t)(strtol(h, &end, 16) & ALL);
        if (*end) return;
        if (cl[s]) m.v[s] = cl[s];
        if (m.v[s]) m.note[s] = 0;
    }
    memcpy(given, cl, 81);
    now = m;
    level = lv;
    notes_on = no != 0;
    won = !memcmp(now.v, answer, 81);
    have_game = 1;
}

/* ---- the page ------------------------------------------------------------------- */

#define CELL 106
#define GX ((W - 9 * CELL) / 2)
#define GY 172
#define PAD_Y (GY + 9 * CELL + 28)
#define PAD_H 104
#define SAY_Y (PAD_Y + PAD_H + 14)
#define SAY_H 48
#define BUTTONS_Y 1328
#define BUTTONS_H 92

enum { B_NEW, B_UNDO, B_ERASE, B_NOTES, B_CHECK, NBUTTONS };
static const char *const BUTTON[NBUTTONS] = {"New", "Undo", "Erase", "Notes", "Check"};

static rect button_r(int i) {
    int gap = 14, w = (9 * CELL - (NBUTTONS - 1) * gap) / NBUTTONS;
    return (rect){GX + i * (w + gap), BUTTONS_Y, w, BUTTONS_H};
}
static rect pad_r(int d) { return (rect){GX + (d - 1) * CELL + 6, PAD_Y, CELL - 12, PAD_H}; }

/* Lines are 6 pixels between boxes and 2 between squares. A square's own
 * area stops at its lines, so drawing one never touches them. */
static int line_t(int i) { return i % 3 ? 2 : 6; }
static rect cell_r(int s) {
    int c = s % 9, r = s / 9;
    int x0 = GX + c * CELL + line_t(c) / 2, x1 = GX + (c + 1) * CELL - line_t(c + 1) / 2;
    int y0 = GY + r * CELL + line_t(r) / 2, y1 = GY + (r + 1) * CELL - line_t(r + 1) / 2;
    return (rect){x0, y0, x1 - x0, y1 - y0};
}
static int cell_at(int x, int y) {
    if (x < GX || y < GY || x >= GX + 9 * CELL || y >= GY + 9 * CELL) return -1;
    return (y - GY) / CELL * 9 + (x - GX) / CELL;
}

/* Everything that decides how a square looks, in one number, so a redraw
 * can tell which squares changed. */
static unsigned look(int s) {
    int hl = sel >= 0 ? now.v[sel] : 0;
    unsigned same = hl && now.v[s] == hl, mark = hl && !now.v[s] && (now.note[s] >> (hl - 1) & 1) ? (unsigned)hl : 0;
    return now.v[s] | (unsigned)now.note[s] << 4 | (unsigned)(given[s] != 0) << 13 | (unsigned)(wrong[s] != 0) << 14 |
           (unsigned)(s == sel) << 15 | same << 16 | mark << 17 | 1u << 31;
}
static unsigned drawn[81];

static void draw_cell(int s) {
    rect r = cell_r(s);
    unsigned l = look(s);
    int same = l >> 16 & 1, mark = l >> 17 & 15;
    float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
    fill(r.x, r.y, r.w, r.h, same ? 0xD0 : WHITE);
    if (s == sel) frame(r.x, r.y, r.w, r.h, 8, BLACK);
    if (given[s]) glyph_center(&f_ui_bold, 74, '0' + given[s], cx, cy, BLACK);
    else if (now.v[s]) glyph_center(&f_hand, 100, '0' + now.v[s], cx, cy, BLACK);
    else
        for (int d = 1; d <= 9; d++) {
            if (!(now.note[s] >> (d - 1) & 1)) continue;
            float nx = cx + ((d - 1) % 3 - 1) * 31, ny = cy + ((d - 1) / 3 - 1) * 31;
            if (d == mark) disc(nx, ny, 16, BLACK);
            glyph_center(&f_ui_bold, 32, '0' + d, nx, ny, d == mark ? WHITE : 0x30);
        }
    if (wrong[s]) line(r.x + 18, r.y + r.h - 18, r.x + r.w - 18, r.y + 18, 5, BLACK);
    drawn[s] = l;
}

static void draw_board(void) {
    fill(GX - 3, GY - 3, 9 * CELL + 6, 9 * CELL + 6, WHITE);
    for (int thick = 0; thick < 2; thick++)
        for (int i = 0; i <= 9; i++) {
            int t = line_t(i);
            if ((t == 6) != thick) continue;
            unsigned char ink = thick ? BLACK : 0x70;
            fill(GX - 3, GY + i * CELL - t / 2, 9 * CELL + 6, t, ink);
            fill(GX + i * CELL - t / 2, GY - 3, t, 9 * CELL + 6, ink);
        }
    for (int s = 0; s < 81; s++) draw_cell(s);
}

/* Whether a square is about to lose ink. The gentle grey refresh (REAGL on
 * the PW4) leaves a ghost where black goes back to white, and an old outline
 * then looks like a second selected square. */
static int loses_ink(unsigned was, unsigned is) {
    if (!(was >> 31)) return 1; /* it was black under a finger */
    if ((was >> 15 & 1) > (is >> 15 & 1) || (was >> 14 & 1) > (is >> 14 & 1)) return 1; /* the outline, the strike */
    if ((was & 15) && (was & 15) != (is & 15)) return 1; /* the digit */
    return ((was >> 4 & ALL) & ~(is >> 4 & ALL)) != 0 || (was >> 17 & 15) != (is >> 17 & 15); /* a note, or its mark */
}

/* Redraws the squares that changed and sends each one by itself, so a square
 * that loses ink can flash clean alone and no two updates overlap. Sending
 * the board as one would count as a page and flash it all every few taps.
 * The press under the finger has to finish first: the PW4's driver can drop
 * an update that lands on one still in flight. */
static int cells_since_clean;
static void update_board(void) {
    int waited = 0;
    for (int s = 0; s < 81; s++) {
        unsigned was = drawn[s], is = look(s);
        if (is == was) continue;
        if (!waited) { waited = 1; wait_last_update(); }
        rect r = cell_r(s);
        draw_cell(s);
        cells_since_clean++;
        refresh(r.x, r.y, r.w, r.h, WF_GC16, loses_ink(was, is), 0);
    }
}
static void clean_board(void) {
    wait_last_update();
    refresh(GX - 3, GY - 3, 9 * CELL + 6, 9 * CELL + 6, WF_GC16, 1, 0);
    cells_since_clean = 0;
}

/* What the digit keys look like: which are used up, and the notes mode. */
static int pad_look(void) {
    int m = 1 << 12 | notes_on << 10 | won << 9;
    for (int d = 1; d <= 9; d++) m |= (placed(d) >= 9) << (d - 1);
    return m;
}
static int pad_drawn;
static void draw_key(int d) {
    rect r = pad_r(d);
    int done = won || placed(d) >= 9;
    fill(r.x - 2, r.y - 2, r.w + 4, r.h + 4, WHITE);
    if (!done) rrect_line(r.x + 1.5f, r.y + 1.5f, r.w - 3, r.h - 3, 18, 3, BLACK);
    glyph_center(&f_ui_bold, notes_on ? 38 : 62, '0' + d, r.x + r.w / 2.0f, r.y + r.h / 2.0f, done ? 0xB0 : BLACK);
}
static void draw_pad(void) {
    pad_drawn = pad_look();
    for (int d = 1; d <= 9; d++) draw_key(d);
}
/* Redraws the keys that changed. Each flashes by itself, since a key that is
 * used up loses its box and the box would stay as a ghost. */
static void update_pad(void) {
    int was = pad_drawn, all;
    pad_drawn = pad_look();
    all = (was ^ pad_drawn) >> 9;
    for (int d = 1; d <= 9; d++) {
        if (!all && !((was ^ pad_drawn) >> (d - 1) & 1)) continue;
        rect r = pad_r(d);
        if (pressed.px && pressed_r.x == r.x && pressed_r.y == r.y) press_forget();
        draw_key(d);
        refresh(r.x - 2, r.y - 2, r.w + 4, r.h + 4, WF_GC16, 1, 0);
    }
}
static char say_drawn[96];
static void say_text(char *t, int n) {
    if (message[0]) snprintf(t, n, "%s", message);
    else if (won) snprintf(t, n, "Solved! %d %s puzzle%s done.", solved[level], INFO[level].name, solved[level] == 1 ? "" : "s");
    else snprintf(t, n, "%s, %d to go", INFO[level].name, squares_left());
}
static void draw_say(void) {
    char *t = say_drawn;
    say_text(t, sizeof say_drawn);
    fill(0, SAY_Y, W, SAY_H, WHITE);
    text_center(message[0] || won ? &f_ui_bold : &f_ui, 34, W / 2, SAY_Y + 4, t, message[0] || won ? BLACK : 0x40);
}
static void draw_buttons(void) {
    fill(0, BUTTONS_Y - 4, W, BUTTONS_H + 8, WHITE);
    for (int i = 0; i < NBUTTONS; i++) pill(button_r(i), BUTTON[i], i == B_NOTES && notes_on);
}
static void draw_game(void) {
    header("Sudoku");
    draw_board();
    draw_pad();
    draw_say();
    draw_buttons();
}

/* Brings the page up to date after a tap: the control under the finger goes
 * back, and each part that changed is sent once. The PW4's driver can drop
 * an update that lands on another still in flight, so no part is sent twice. */
static void settle(void) {
    char t[sizeof say_drawn];
    update_board();
    update_pad();
    press_off();
    say_text(t, sizeof t);
    if (strcmp(t, say_drawn)) {
        draw_say();
        refresh(0, SAY_Y, W, SAY_H, WF_GC16, 0, 0);
    }
}

/* ---- the New game page ------------------------------------------------------------ */

static int choosing;
static rect level_r(int i) { return (rect){MARGIN, 210 + i * 232, W - 2 * MARGIN, 200}; }

static void draw_choice(void) {
    header("New game");
    for (int i = 0; i < LEVELS; i++) {
        rect r = level_r(i);
        char n[32];
        rrect_line(r.x + 2, r.y + 2, r.w - 4, r.h - 4, 28, 4, BLACK);
        text(&f_serif_bold, 76, r.x + 44, r.y + 26, INFO[i].name, BLACK);
        text(&f_ui, 34, r.x + 46, r.y + 124, INFO[i].about, 0x30);
        snprintf(n, sizeof n, "%d solved", solved[i]);
        if (solved[i]) text_right(&f_ui_bold, 32, r.x + r.w - 44, r.y + 54, n, 0x30);
    }
    if (have_game && !won) text_center(&f_ui, 32, W / 2, 1190, "This replaces the puzzle you're on.", 0x40);
}

/* ---- playing ------------------------------------------------------------------------ */

static void say(const char *t) { snprintf(message, sizeof message, "%s", t); }

/* After any change to the board: what else on the page follows from it. */
static void after_move(void) {
    if (!won && !memcmp(now.v, answer, 81)) {
        won = 1;
        solved[level]++;
        sel = -1;
        notes_on = 0;
        undo_n = 0;
    } else if (!won && !squares_left())
        snprintf(message, sizeof message, "Not quite. Check shows what to fix.");
    save_game();
    if (won) {
        press_forget();
        draw_game();
        flip_flash();
        cells_since_clean = 0;
    }
}

static void enter_digit(int d) {
    if (sel < 0) { say("Tap a square first."); return; }
    if (given[sel]) { say("That one's a clue."); return; }
    if (notes_on) {
        if (now.v[sel]) { say("Erase the digit before adding notes."); return; }
        undo_push();
        now.note[sel] ^= (uint16_t)(1 << (d - 1));
    } else {
        undo_push();
        wrong[sel] = 0;
        now.note[sel] = 0;
        if (now.v[sel] == d) now.v[sel] = 0;
        else {
            now.v[sel] = (uint8_t)d;
            for (int i = 0; i < 20; i++) now.note[sees[sel][i]] &= (uint16_t)~(1 << (d - 1));
        }
    }
    after_move();
}

static void check(void) {
    int bad = 0;
    for (int s = 0; s < 81; s++) {
        wrong[s] = now.v[s] && now.v[s] != answer[s];
        bad += wrong[s];
    }
    if (bad) snprintf(message, sizeof message, "%d %s wrong.", bad, bad == 1 ? "square is" : "squares are");
    else snprintf(message, sizeof message, "No mistakes so far.");
}

static void press_button(int i) {
    if (i == B_NEW) {
        press_forget();
        choosing = 1;
        draw_choice();
        flip();
        return;
    }
    if (i == B_NOTES && !won) {
        rect r = button_r(B_NOTES);
        press_forget();
        notes_on = !notes_on;
        fill(r.x, r.y, r.w, r.h, WHITE);
        pill(r, BUTTON[B_NOTES], notes_on);
        wait_last_update();
        refresh(r.x, r.y, r.w, r.h, WF_GC16, 1, 0);
        save_game();
        return;
    }
    if (won) return;
    if (i == B_UNDO) {
        marks was = now;
        if (!undo_pop()) { say("Nothing to undo."); return; }
        for (int s = 0; s < 81; s++)
            if (now.v[s] != was.v[s]) { wrong[s] = 0; sel = s; }
        after_move();
    } else if (i == B_ERASE) {
        if (sel < 0) { say("Tap a square first."); return; }
        if (given[sel]) { say("That one's a clue."); return; }
        if (!now.v[sel] && !now.note[sel]) return;
        undo_push();
        now.v[sel] = 0;
        now.note[sel] = 0;
        wrong[sel] = 0;
        after_move();
    } else if (i == B_CHECK) check();
}

/* One event. Returns 1 when it's time to leave. */
static int app_event(event e) {
    if (e.type == EV_POWER) { press_off(); sleep_now(); return 0; }
    if (choosing) {
        if (e.type == EV_DOWN) {
            if (hit(back_btn, e.x, e.y)) press_on(back_btn);
            for (int i = 0; i < LEVELS; i++) if (hit(level_r(i), e.x, e.y)) press_on(level_r(i));
        }
        if (e.type != EV_TAP) return 0;
        if (hit(back_btn, e.x, e.y)) {
            press_forget();
            if (!have_game) return 1;
            choosing = 0;
            draw_game();
            flip();
            return 0;
        }
        for (int i = 0; i < LEVELS; i++) {
            if (!hit(level_r(i), e.x, e.y)) continue;
            press_off();
            if (i >= HARD) { toast("Making a puzzle..."); }
            begin_puzzle(i);
            save_game();
            choosing = 0;
            draw_game();
            flip_flash();
            input_drain(); /* taps made while it was working don't count */
            return 0;
        }
        press_off();
        return 0;
    }
    int s = cell_at(e.x, e.y);
    if (e.type == EV_DOWN) {
        if (hit(back_btn, e.x, e.y)) press_on(back_btn);
        else if (s >= 0 && !won) press_on(cell_r(s));
        for (int d = 1; d <= 9; d++) if (!won && hit(pad_r(d), e.x, e.y)) press_on(pad_r(d));
        for (int i = 0; i < NBUTTONS; i++) if (hit(button_r(i), e.x, e.y)) press_on(button_r(i));
        return 0;
    }
    if (e.type != EV_TAP) return 0;
    if (hit(back_btn, e.x, e.y)) { press_forget(); return 1; }
    message[0] = 0;
    if (s >= 0 && !won) {
        press_forget();
        sel = s == sel ? -1 : s;
        drawn[s] = 0; /* it is still black from the press */
    }
    for (int d = 1; d <= 9; d++) if (!won && hit(pad_r(d), e.x, e.y)) { enter_digit(d); break; }
    for (int i = 0; i < NBUTTONS; i++) if (hit(button_r(i), e.x, e.y)) { press_button(i); break; }
    if (!choosing) settle();
    return 0;
}

/* Faint ghosts build up as squares change. Once enough have, the board
 * flashes clean the next time you stop to think. */
#define CLEAN_AFTER 60
#define CLEAN_PAUSE_MS 3000
static int app_timeout(void) { return !choosing && cells_since_clean >= CLEAN_AFTER ? CLEAN_PAUSE_MS : -1; }
static void app_idle(void) { if (!choosing && !t_down && cells_since_clean >= CLEAN_AFTER) clean_board(); }

static void app_start(uint64_t seed) {
    engine_init();
    rng_seed(seed);
    load_game();
    choosing = !have_game;
    if (choosing) draw_choice();
    else draw_game();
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
        event e = input_wait(app_timeout());
        if (e.type == EV_NONE) app_idle();
        else if (app_event(e)) break;
    }
    if (have_game) save_game();
    return 0;
}
#endif
