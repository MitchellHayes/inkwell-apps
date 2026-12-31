/* testscreen.h: a pretend PW4 for tests. The screen driver is a stand-in
 * that copies each update onto a pretend panel, as the real one does, so
 * anything drawn but not sent shows up as a difference. Include it after the
 * app, built with NO_MAIN.
 *   screen_begin(pictures folder or 0); ... return screen_end(); */
#ifndef TESTSCREEN_H
#define TESTSCREEN_H
#include <stdarg.h>
static unsigned char *panel;
static int bad, checks;
static const char *pictures;
#ifdef __GLIBC__
int ioctl(int fd, unsigned long req, ...) {
    va_list a;
    va_start(a, req);
#else /* musl's takes an int */
int ioctl(int fd, int request, ...) {
    unsigned req = (unsigned)request;
    va_list a;
    va_start(a, request);
#endif
    void *p = va_arg(a, void *);
    va_end(a);
    (void)fd;
    if (req == MXCFB_SEND_UPDATE_PW4) {
        struct mxcfb_update_data_pw4 *u = p;
        for (unsigned y = u->region.top; y < u->region.top + u->region.height; y++) memcpy(panel + y * W + u->region.left, fb + y * PITCH + u->region.left, u->region.width);
        return 0;
    }
    if (req == MXCFB_WAIT_FOR_UPDATE_COMPLETE) return 0;
    errno = ENOTTY;
    return -1;
}
static void expect(int ok, const char *what) { checks++; if (!ok) { bad++; printf("FAIL %s\n", what); } }
static int screen_begin(const char *folder) {
    pictures = folder;
    W = 1072; H = 1448; PITCH = W;
    fb = malloc((size_t)PITCH * H); panel = malloc((size_t)W * H);
    memset(fb, 255, (size_t)PITCH * H); memset(panel, 255, (size_t)W * H);
    fbfd = 0; board_is_pw4 = 1; pw4_release = 1;
    return fonts_load();
}
/* Saves what the panel shows as a PGM, when there is a folder for it. */
static void picture(const char *name) {
    if (!pictures) return;
    char p[300];
    snprintf(p, sizeof p, "%s/%s.pgm", pictures, name);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f, "P5 %d %d 255\n", W, H);
    fwrite(panel, 1, (size_t)W * H, f);
    fclose(f);
}
/* A finger down and up on an app with an app_event. What it returned. */
static int tap(int x, int y) {
    app_event((event){EV_DOWN, x, y, x, y});
    int r = app_event((event){EV_TAP, x, y, x, y});
    expect(!pressed.px, "nothing stays pressed");
    if (!r) expect(!memcmp(panel, fb, (size_t)W * H), "the panel shows what was drawn");
    return r;
}
static int screen_end(void) { printf("%d checks, %d failed\n", checks, bad); return bad != 0; }
#endif
