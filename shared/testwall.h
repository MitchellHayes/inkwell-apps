/* testwall.h: a pretend firewall for tests of apps that use link.h. Include it
 * after the app's source, with LINK_TEST defined before. It keeps what iptables
 * would, and a rule of the user's own that is just like one of the app's. */
#ifndef TESTWALL_H
#define TESTWALL_H
static struct { int chain, rules, jumps, theirs, wrong; } fw = {.theirs = 1};
static int stock(const char *const *a) {
    int ours = !strcmp(a[1], LINK_CHAIN), jump = !strcmp(a[1], "INPUT") && a[2] && !strcmp(a[2], "-j") && !strcmp(a[3], LINK_CHAIN);
    switch (a[0][1]) {
    case 'N': if (!ours || fw.chain) return 0; fw.chain = 1; return 1;
    case 'A': if (!ours || !fw.chain) { fw.wrong++; return 0; } fw.rules++; return 1;
    case 'I': if (!jump || !fw.chain) { fw.wrong++; return 0; } fw.jumps++; return 1;
    case 'F': if (!ours || !fw.chain) return 0; fw.rules = 0; return 1;
    case 'X': if (!ours || !fw.chain || fw.rules || fw.jumps) return 0; fw.chain = 0; return 1;
    case 'D':
        if (!jump) { fw.wrong++; fw.theirs = 0; return 0; } /* by its contents, so it could be anyone's */
        if (!fw.jumps) return 0;
        fw.jumps--;
        return 1;
    }
    fw.wrong++;
    return 0;
}
static int fw_open(void) { return fw.chain == 1 && fw.rules == 2 && fw.jumps == 1 && !fw.wrong; }
static int fw_shut(void) { return !fw.chain && !fw.rules && !fw.jumps && fw.theirs && !fw.wrong; }
#endif
