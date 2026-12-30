/* ocd — OC daemon: keeps CPU/GPU clocks at the values published by the
 * PSO menu in /home/chiq/pso_oc_state, re-applying them in a loop so the
 * stock DVFS cannot drift them back while the menu is closed.
 * When the state file disappears it restores stock once and idles.
 *
 * NOTE: a utilization-based GPU throttle and a boot-phase GPU delay were
 * tried and removed — dynamically toggling gpu_clock under load (and
 * applying it mid-session) crashed the Mali driver into the MBOOT panel
 * loop. Keep this daemon to static apply + anti-drift only. */
#include "oc.h"

#ifdef PSO_TV

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define OC_STATE_FILE "/home/chiq/pso_oc_state"
#define OC_PID_FILE   "/home/chiq/pso_ocd.pid"

static int read_state(int *gpu, int *cpu) {
    FILE *f = fopen(OC_STATE_FILE, "r");
    if (!f) return 0;
    char k[32];
    int v;
    *gpu = -1; *cpu = -1;
    while (fscanf(f, "%31s %d", k, &v) == 2) {
        if (!strcmp(k, "gpu")) *gpu = v;
        else if (!strcmp(k, "cpu")) *cpu = v;
    }
    fclose(f);
    return 1;
}

/* Runtime-only rule: OC is valid only while a menu/supervisor session
   lives. If both are gone (kill -9, crash), drop the state file so the
   clocks return to stock instead of persisting forever. */
static int session_alive(void) {
    DIR *d = opendir("/proc");
    if (!d) return 1; /* cannot check -> assume alive, do not restore */
    struct dirent *e;
    int alive = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char p[64], cm[16] = {0};
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        int f = open(p, O_RDONLY | O_CLOEXEC);
        if (f < 0) continue;
        ssize_t n = read(f, cm, sizeof cm - 1);
        close(f);
        if (n <= 0) continue;
        cm[n] = 0;
        while (n > 0 && (cm[n-1] == '\n' || cm[n-1] == ' ')) cm[--n] = 0;
        if (!strcmp(cm, "pso-menu") || !strcmp(cm, "pso-supervisor")) {
            alive = 1;
            break;
        }
    }
    closedir(d);
    return alive;
}

int main(void) {
    /* Write our pid first: oc_init()->oc_ensure_daemon() must see us alive
       and not spawn a duplicate. */
    int fd = open(OC_PID_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char b[16];
        int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
        (void)!write(fd, b, (size_t)n);
        close(fd);
    }
    oc_init_daemon();
    int lg = -999, lc = -999, restored = 0, tick = 0;
    for (;;) {
        int g, c;
        if (read_state(&g, &c)) {
            restored = 0;
            if (c > 0 && c != lc) { oc_cpu_set(c); lc = c; }
            if (g > 0 && g != lg) { oc_gpu_set(g); lg = g; }
            oc_probe(); /* anti-drift: re-asserts freq+gov if it moved */
            /* Sweeper: no live session -> the state file is orphaned
               (owner died without oc_exit). Clear it once; the
               !restored branch then restores stock. */
            if (++tick >= 5 && !session_alive()) {
                tick = 0;
                oc_state_clear();
                continue;
            }
        } else if (!restored) {
            oc_restore_stock();
            lg = lc = -999;
            restored = 1;
        }
        usleep(400 * 1000);
    }
}

#else

int main(void) { return 0; }

#endif
