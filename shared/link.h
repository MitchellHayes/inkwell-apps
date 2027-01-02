/* link.h: one lasting link between two Kindles on the same Wi-Fi. One hosts:
 * it listens, and calls out over UDP broadcast so the other can find it. The
 * other joins. Either may sleep, lose Wi-Fi or restart, and the link comes
 * back by itself. It carries short lines of text and knows nothing of what
 * they mean. Nothing here blocks. apps/template-wifi shows all of it in use.
 *
 * Before including it, after ui.h, an app defines
 *   LINK_GAME     one word of capitals that no other app uses
 *   LINK_PORT     its own port, so two apps never answer each other
 *   LINK_VERSION  a number to raise when old and new can't play together
 * with _GNU_SOURCE at the very top, and provides the on_ functions below.
 *
 * A line sent just as the link drops is lost, and neither end is told. So
 * save before sending, and in on_up say again whatever the other may have
 * missed, in lines that do no harm when they come twice.
 *
 * It isn't encrypted: anyone on the network could read the lines, so send
 * nothing private. A key made when two Kindles first meet keeps anyone else
 * from joining a game under way by accident. Treat what arrives as coming
 * from a stranger: check every number before using it. */
#ifndef LINK_H
#define LINK_H
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#if !defined LINK_GAME || !defined LINK_PORT || !defined LINK_VERSION
#error "define LINK_GAME, LINK_PORT and LINK_VERSION before link.h"
#endif
#define NAME_MAX_ 16
#define LINE_MAX_ 160
#ifndef PING_MS
#define PING_MS 10000
#define DEAD_MS 32000 /* three missed pings */
#define DIAL_MS 3000
#define HELLO_MS 6000
#define CALL_MS 2000
#endif
#ifndef WIFI_IF
#define WIFI_IF "wlan0"
#endif

typedef struct { int fd; char in[1024]; int n; long since, heard; int opening; } wire;
typedef struct { char id[9], name[NAME_MAX_ + 1], addr[16]; long seen; } caller;
enum { LINK_OFF, LINK_HOST, LINK_JOIN };
#define CALLERS 5

static struct {
    int role, up, open;           /* open: a host still waiting for its first player */
    char id[9], key[17];          /* id is public and names the game, key is only for the two players */
    char me[NAME_MAX_ + 1], addr[16]; /* addr: who to dial */
    wire w, cand;                 /* the link, and a caller who hasn't said who they are */
    int listener, udp;
    long dialled, called, pinged, checked;
    int online, tried;            /* tried: a dial failed since the last success */
    struct in_addr ip, mask;
    int walled;                   /* the firewall rules are in place */
    char ports_ip[16];
} net = {.w = {.fd = -1}, .cand = {.fd = -1}, .listener = -1, .udp = -1};
static caller callers[CALLERS];
static int ncallers;

/* Provided by the app. */
static void on_line(const char *line);              /* a line from the other player */
static void on_up(void);                            /* the link is ready */
static int on_welcome(const char *id, const char *key, const char *name, int first); /* joining worked */
static int on_player(const char *name);             /* hosting: someone new joins. Returns who goes first */
static void on_refused(void);                       /* the host no longer has this game */

/* A name from the network or the keyboard: printable ASCII, trimmed. */
static void clean_name(char *out, const char *in) {
    int n = 0;
    while (*in == ' ') in++;
    for (; *in && n < NAME_MAX_; in++) if (*in >= ' ' && *in < 127) out[n++] = *in;
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    if (!n) strcpy(out, "Player");
}

/* ---- the firewall ------------------------------------------------------------ */

/* Amazon's firewall drops what the Kindle didn't ask for. While a game has its
 * ports open, that one port is let through, from this Wi-Fi network only. The
 * rules sit in a chain named after the app, so taking them out can't touch a
 * rule someone else made, even one just like ours. */
#define LINK_CHAIN "INKWELL_" LINK_GAME
_Static_assert(sizeof LINK_CHAIN <= 29, "iptables allows 28 letters in a chain's name");
#define STOCK_ARGS 16
#ifndef LINK_TEST
static int stock(const char *const *args) { /* Amazon's iptables. Returns 1 if it worked */
    const char *v[STOCK_ARGS + 3] = {"kindle", "iptables"};
    for (int i = 0; i < STOCK_ARGS && args[i]; i++) v[i + 2] = args[i];
    pid_t pid = fork();
    if (pid == 0) {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0); dup2(null, 1); dup2(null, 2);
        for (int fd = 3; fd < 256; fd++) close(fd);
        execv("/usr/local/bin/kindle", (char *const *)v);
        _exit(127);
    }
    int st;
    return pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
}
#else
static int stock(const char *const *args); /* the test's pretend firewall, in testwall.h */
#endif
#define STOCK(...) stock((const char *const[STOCK_ARGS + 1]){__VA_ARGS__})

static void wall_clear(void) {
    for (int k = 0; k < 8 && STOCK("-D", "INPUT", "-j", LINK_CHAIN); k++) {}
    STOCK("-F", LINK_CHAIN);
    STOCK("-X", LINK_CHAIN);
}
static void wall_close(void) { if (net.walled) wall_clear(); net.walled = 0; }
static void wall_open(const char *from) { /* the network to let in */
    char port[8];
    snprintf(port, sizeof port, "%d", LINK_PORT);
    wall_clear(); /* left by a crash */
    net.walled = 1; /* even if only part of it works, there is something to take out */
    if (!STOCK("-N", LINK_CHAIN) ||
        !STOCK("-A", LINK_CHAIN, "-i", WIFI_IF, "-s", from, "-p", "tcp", "--dport", port, "-j", "ACCEPT") ||
        !STOCK("-A", LINK_CHAIN, "-i", WIFI_IF, "-s", from, "-p", "udp", "--dport", port, "-j", "ACCEPT") ||
        !STOCK("-I", "INPUT", "-j", LINK_CHAIN)) fprintf(stderr, "%s: the firewall rules failed\n", app_name());
}

/* ---- sockets -------------------------------------------------------------------- */

static void shut(int *fd) { if (*fd >= 0) close(*fd); *fd = -1; }
static void wire_close(wire *w) { shut(&w->fd); w->n = 0; w->opening = 0; }
static void wire_open(wire *w, int fd) {
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    w->fd = fd; w->n = 0; w->opening = 0;
    w->since = w->heard = mono_ms();
}
static int new_socket(int type) { /* one that only hears and speaks over Wi-Fi */
    int fd = socket(AF_INET, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, WIFI_IF, (socklen_t)strlen(WIFI_IF) + 1)) shut(&fd);
    return fd;
}

/* The Kindle's address and network. */
static int find_ip(void) {
    struct ifaddrs *all, *i;
    net.online = 0;
    if (getifaddrs(&all)) return 0;
    for (i = all; i; i = i->ifa_next) {
        if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != AF_INET || strcmp(i->ifa_name, WIFI_IF)) continue;
        if (!(i->ifa_flags & IFF_RUNNING)) continue; /* the address can outlast the Wi-Fi */
        net.ip = ((struct sockaddr_in *)i->ifa_addr)->sin_addr;
        net.mask = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr;
        net.online = 1;
        break;
    }
    freeifaddrs(all);
    return net.online;
}
static void my_address(char *out) { inet_ntop(AF_INET, &net.ip, out, 16); }

/* A message is a few dozen bytes on a link that is otherwise idle. If even
 * that doesn't fit the link is dead, and dropping it brings a fresh one. */
static int put(wire *w, const char *t) {
    char b[LINE_MAX_ + 2];
    int n = snprintf(b, sizeof b, "%s\n", t);
    if (w->fd < 0 || n >= (int)sizeof b) return 0;
    if (send(w->fd, b, (size_t)n, MSG_NOSIGNAL) == n) return 1;
    if (w == &net.w) net.up = 0;
    wire_close(w);
    return 0;
}
static void link_send(const char *t) { if (net.up) put(&net.w, t); }

static void drop(void) { net.up = 0; wire_close(&net.w); net.dialled = 0; }

/* The firewall rules never outlast the sockets: leaving a game, sleeping,
 * losing Wi-Fi and changing address all come through here. */
static void ports_close(void) {
    drop();
    wire_close(&net.cand);
    shut(&net.listener);
    shut(&net.udp);
    wall_close();
}
static void link_off(void) { /* call it on leaving a game, and the app */
    ports_close();
    net.role = LINK_OFF;
    net.open = net.tried = 0;
    ncallers = 0;
}

static void link_start(int role) {
    link_off();
    net.role = role;
    net.checked = net.called = 0;
}

static int ports_open(void) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(LINK_PORT)};
    int one = 1;
    if (net.udp < 0) {
        int fd = new_socket(SOCK_DGRAM);
        if (fd < 0) return 0;
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        /* Bound to the interface alone: one bound to our address wouldn't hear broadcasts. */
        if (net.role == LINK_JOIN && bind(fd, (struct sockaddr *)&a, sizeof a)) { close(fd); return 0; }
        net.udp = fd;
    }
    if (net.role == LINK_HOST && net.listener < 0) {
        int fd = new_socket(SOCK_STREAM);
        if (fd < 0) return 0;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        a.sin_addr = net.ip;
        if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 2)) { close(fd); return 0; }
        net.listener = fd;
    }
    return 1;
}

/* ---- hosting: calling out, and who may join ----------------------------------------- */

static void call_out(void) {
    char b[80];
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(LINK_PORT)};
    a.sin_addr.s_addr = net.ip.s_addr | ~net.mask.s_addr;
    int n = snprintf(b, sizeof b, LINK_GAME " %d %s %s %s", LINK_VERSION, net.id, net.open ? "open" : "held", net.me);
    if (sendto(net.udp, b, (size_t)n, MSG_NOSIGNAL, (struct sockaddr *)&a, sizeof a) < 0) shut(&net.udp);
}

/* A stranger's first line. The right key takes the place of a link that may
 * be dead already without this end knowing. */
static void meet(const char *line) {
    int v = 0, at = 0;
    char id[9], key[17], name[NAME_MAX_ + 1], b[LINE_MAX_];
    if (sscanf(line, "HELLO %d %8s %16s %n", &v, id, key, &at) != 3 || !at) { wire_close(&net.cand); return; }
    clean_name(name, line + at);
    int back = !net.open && !strcmp(id, net.id) && !strcmp(key, net.key), fresh = net.open && !strcmp(key, "new");
    if (v != LINK_VERSION || (!back && !fresh)) {
        put(&net.cand, v != LINK_VERSION ? "NO version" : "NO game");
        wire_close(&net.cand);
        return;
    }
    int first = fresh ? on_player(name) : 0;
    wire_close(&net.w);
    net.w = net.cand;
    net.cand.fd = -1;
    net.cand.n = 0;
    net.open = 0;
    snprintf(b, sizeof b, "WELCOME %s %s %d %s", net.id, net.key, first, net.me);
    if (!put(&net.w, b)) return;
    net.up = 1;
    net.pinged = mono_ms();
    on_up();
}

/* ---- joining: finding a host and dialling it ------------------------------------------ */

static void hear_callers(void) {
    char b[128], id[9], how[5], name[NAME_MAX_ + 1], addr[16];
    struct sockaddr_in from;
    for (int k = 0; k < 32; k++) {
        socklen_t len = sizeof from;
        ssize_t n = recvfrom(net.udp, b, sizeof b - 1, 0, (struct sockaddr *)&from, &len);
        if (n < 0) return;
        b[n] = 0;
        int v = 0, at = 0;
        if (net.role != LINK_JOIN || sscanf(b, LINK_GAME " %d %8s %4s %n", &v, id, how, &at) != 3 || !at || v != LINK_VERSION) continue;
        inet_ntop(AF_INET, &from.sin_addr, addr, sizeof addr);
        if (net.id[0]) { /* looking for one game: its host may have a new address */
            if (!strcmp(id, net.id) && strcmp(addr, net.addr)) { strcpy(net.addr, addr); if (!net.up) drop(); }
            continue;
        }
        if (strcmp(how, "open")) continue;
        clean_name(name, b + at);
        int i = 0;
        while (i < ncallers && strcmp(callers[i].id, id)) i++;
        if (i == CALLERS) continue;
        if (i == ncallers) ncallers++;
        strcpy(callers[i].id, id); strcpy(callers[i].name, name); strcpy(callers[i].addr, addr);
        callers[i].seen = mono_ms();
    }
}
static void forget_callers(void) {
    int n = 0;
    for (int i = 0; i < ncallers; i++) if (mono_ms() - callers[i].seen < 4 * CALL_MS) callers[n++] = callers[i];
    ncallers = n;
}
static void link_dial(const char *addr) { snprintf(net.addr, sizeof net.addr, "%s", addr); drop(); net.tried = 0; }

static void hello(void) {
    char b[LINE_MAX_];
    net.w.opening = 0;
    snprintf(b, sizeof b, "HELLO %d %s %s %s", LINK_VERSION, net.id[0] ? net.id : "-", net.id[0] ? net.key : "new", net.me);
    put(&net.w, b);
}
static void dial(void) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(LINK_PORT)};
    net.dialled = mono_ms();
    if (inet_pton(AF_INET, net.addr, &a.sin_addr) != 1) return;
    int fd = new_socket(SOCK_STREAM);
    if (fd < 0) return;
    int r = connect(fd, (struct sockaddr *)&a, sizeof a);
    if (r && errno != EINPROGRESS) { close(fd); net.tried = 1; return; }
    wire_open(&net.w, fd);
    if (r) net.w.opening = 1;
    else hello();
}

static void link_line(const char *t) {
    if (net.up) {
        if (!strcmp(t, "PING")) return; /* hearing it was the point */
        on_line(t);
        return;
    }
    char id[9], key[17], name[NAME_MAX_ + 1];
    int first = 0, at = 0;
    if (!strncmp(t, "NO ", 3)) { net.tried = 1; drop(); net.dialled = mono_ms(); on_refused(); return; }
    if (net.role != LINK_JOIN || sscanf(t, "WELCOME %8s %16s %d %n", id, key, &first, &at) != 3 || !at ||
        strlen(id) != 8 || strlen(key) != 16 || (net.id[0] && strcmp(id, net.id))) { drop(); net.dialled = mono_ms(); return; }
    clean_name(name, t + at);
    if (!net.id[0] && !on_welcome(id, key, name, first == 1)) { drop(); return; }
    strcpy(net.id, id);
    strcpy(net.key, key);
    net.up = 1;
    net.tried = 0;
    net.pinged = mono_ms();
    on_up();
}

/* Reads whole lines. Handling one can close or replace the wire, so each is
 * copied out first and the wire checked again after it. */
static void wire_read(wire *w, void (*line)(const char *)) {
    for (;;) {
        ssize_t n = recv(w->fd, w->in + w->n, sizeof w->in - (size_t)w->n, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) return;
        if (n <= 0) { if (w == &net.w) { drop(); net.dialled = mono_ms(); } else wire_close(w); return; }
        w->n += (int)n;
        w->heard = mono_ms();
        char *e;
        while (w->fd >= 0 && (e = memchr(w->in, '\n', (size_t)w->n))) {
            char t[LINE_MAX_];
            int len = (int)(e - w->in), bad = len >= LINE_MAX_, fd = w->fd;
            if (!bad) { memcpy(t, w->in, (size_t)len); t[len] = 0; }
            w->n -= len + 1;
            memmove(w->in, e + 1, (size_t)w->n);
            if (bad) { if (w == &net.w) drop(); else wire_close(w); return; }
            line(t);
            if (w->fd != fd) return;
        }
        if (w->fd < 0) return;
        if (w->n >= LINE_MAX_) { if (w == &net.w) drop(); else wire_close(w); return; }
    }
}

/* ---- running it ------------------------------------------------------------------------ */

/* Everything that goes by the clock. Call it at least once a second. */
static void link_tick(void) {
    long t = mono_ms();
    if (net.role == LINK_OFF) return;
    if (!net.checked || t - net.checked >= 1000) {
        char now[16];
        net.checked = t ? t : 1;
        if (!find_ip()) { ports_close(); ncallers = 0; return; }
        my_address(now);
        if (strcmp(now, net.ports_ip)) { /* a new address: the old sockets are no use */
            ports_close();
            strcpy(net.ports_ip, now);
        }
        if (!net.walled) {
            char from[40], m[16];
            inet_ntop(AF_INET, &net.mask, m, sizeof m);
            snprintf(from, sizeof from, "%s/%s", now, m);
            wall_open(from);
        }
        if (!ports_open()) return;
        forget_callers();
    }
    if (!net.online) return;
    if (net.cand.fd >= 0 && t - net.cand.since > HELLO_MS) wire_close(&net.cand);
    if (net.up) {
        if (t - net.w.heard > DEAD_MS) drop();
        else if (t - net.pinged >= PING_MS) { net.pinged = t; put(&net.w, "PING"); }
        return;
    }
    if (net.role == LINK_HOST && net.udp >= 0 && (!net.called || t - net.called >= CALL_MS)) { net.called = t; call_out(); }
    if (net.role == LINK_JOIN) {
        if (net.w.fd >= 0 && t - net.w.since > HELLO_MS) { drop(); net.tried = 1; }
        if (net.w.fd < 0 && net.addr[0] && (!net.dialled || t - net.dialled >= DIAL_MS)) dial();
    }
}

#define LINK_FDS 4
static int link_fds(struct pollfd *p) {
    p[0] = (struct pollfd){net.w.fd, net.w.opening ? POLLOUT : POLLIN, 0};
    p[1] = (struct pollfd){net.cand.fd, POLLIN, 0};
    p[2] = (struct pollfd){net.listener, POLLIN, 0};
    p[3] = (struct pollfd){net.role == LINK_JOIN ? net.udp : -1, POLLIN, 0};
    return LINK_FDS;
}
static void link_ready(const struct pollfd *p) {
    if (p[3].revents && net.udp == p[3].fd) hear_callers();
    if (p[0].revents && net.w.fd >= 0 && net.w.fd == p[0].fd) {
        if (net.w.opening) {
            int err = 0;
            socklen_t len = sizeof err;
            getsockopt(net.w.fd, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err) { drop(); net.dialled = mono_ms(); net.tried = 1; }
            else hello();
        } else wire_read(&net.w, link_line);
    }
    if (p[1].revents && net.cand.fd >= 0 && net.cand.fd == p[1].fd) wire_read(&net.cand, meet);
    if (p[2].revents && net.listener >= 0 && net.listener == p[2].fd) {
        int fd = accept4(net.listener, 0, 0, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd >= 0 && net.cand.fd >= 0) close(fd); /* one at a time: the other end tries again */
        else if (fd >= 0) wire_open(&net.cand, fd);
    }
}
#endif
