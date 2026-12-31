#define NO_MAIN
#include "../src/template.c"
#include "testscreen.h"
int main(int argc, char **argv) {
    if (screen_begin(argc > 1 ? argv[1] : 0)) return 1;
    app_start();
    tap(more.x + 20, more.y + 20);
    expect(taps == 1, "a tap counts");
    picture("template");
    tap(5, H - 5);
    expect(taps == 1, "one beside the button doesn't");
    expect(tap(back_btn.x + 20, back_btn.y + 20) == 1, "back leaves");
    return screen_end();
}
