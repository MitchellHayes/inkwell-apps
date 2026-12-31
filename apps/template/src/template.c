/* template: somewhere to start. Copy this folder, rename this file to what
 * the program should be called, and change what it draws and does. */
#include "ui.h"

static int taps;
static const rect more = {MARGIN, 400, 480, 104};

static void draw(void) {
    char s[60];
    header("Template");
    snprintf(s, sizeof s, "Tapped %d times", taps);
    text(&f_serif_bold, 52, MARGIN, 240, s, BLACK);
    pill(more, "Tap me", 1);
    flip();
}

static void app_start(void) { draw(); }

/* 1 to leave the app. */
static int app_event(event e) {
    if (e.type == EV_POWER) { press_off(); sleep_now(); return 0; }
    if (e.type == EV_DOWN) {
        if (hit(back_btn, e.x, e.y)) press_on(back_btn);
        else if (hit(more, e.x, e.y)) press_on(more);
    }
    if (e.type != EV_TAP) return 0;
    if (hit(back_btn, e.x, e.y)) { press_forget(); return 1; }
    if (hit(more, e.x, e.y)) { press_forget(); taps++; draw(); }
    else press_off();
    return 0;
}

#ifndef NO_MAIN
int main(void) {
    if (fb_open() || fonts_load()) return 1;
    input_open();
    app_start();
    while (!app_event(input_wait(-1))) {}
    return 0;
}
#endif
