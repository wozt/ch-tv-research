#include "oc.h"

#ifdef PSO_TV

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Stock values captured at menu start; restored on exit/crash. */
static int stock_cpu[4] = {-1,-1,-1,-1};
static int applied_cpu = -1, applied_gpu = -1;
static int gpu_unlocked = 0, gpu_dirty = 0;
static OcStats stats;
static struct timespec probe_at;
static char stock_gov[4][16];
static int gov_applied = 0;

#define OC_DVFS_FREQ "/proc/mstar_dvfs/frequency"
#define OC_DVFS_TEMP "/proc/mstar_dvfs/temperature"
#define OC_GPU_CLK   "/sys/kernel/debug/mali/gpu_clock"
#define OC_MALI_DBG  "/sys/kernel/debug/mali/mali_debug_level"
#define OC_GPU_DVFS  "/sys/module/mali/parameters/dvfs_enable"
#define OC_GPU_STOCK 600
#define OC_GPU_MAX   840 /* measured stable ceiling: 888+ unstable, 924 crashed */
#define OC_MALI_PASS 112233
#define OC_CPU_MAX   1300 /* 1400 showed random imbalance errors */
#define OC_HOLD_FILE "/home/chiq/pso_oc_hold" /* cross-process hold flag */
#define OC_STATE_FILE "/home/chiq/pso_oc_state" /* daemon desired-state file */
#define OC_STOCK_FILE "/home/chiq/pso_oc_stock" /* true stock captured once */
#define OC_DAEMON    "/home/chiq/bin/ocd"
#define OC_DPID_FILE "/home/chiq/pso_ocd.pid"
#define OC_SAVE_FILE "/home/chiq/pso_oc_saved" /* memorized OC settings */
#define OC_BOOT_FILE "/home/chiq/pso_oc_boot"   /* "OC on boot" enabled */
#define OC_BOOTOFF   "/home/chiq/pso_oc_bootoff" /* crash latch (2 fails) */

static void gov_path(char *buf, size_t n, int cpu) {
    snprintf(buf, n,
        "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", cpu);
}

/* Async-signal-safe write of a short string to a sys/proc node. */
static void wr(const char *path, const char *buf) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    (void)!write(fd, buf, strlen(buf));
    close(fd);
}

static int rd_int(const char *path) {
    char buf[64];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    return atoi(buf);
}

static void rd_str(const char *path, char *buf, size_t n) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || n < 2) { if (buf && n) buf[0] = 0; if (fd >= 0) close(fd); return; }
    ssize_t r = read(fd, buf, n - 1);
    close(fd);
    if (r <= 0) { buf[0] = 0; return; }
    buf[r] = 0;
    while (r > 0 && (buf[r-1] == '\n' || buf[r-1] == ' ')) buf[--r] = 0;
}

static void now_ts(struct timespec *t) {
    clock_gettime(CLOCK_MONOTONIC, t);
}

static int uptime_secs(void) {
    FILE *f = fopen("/proc/uptime", "r");
    if (!f) return 0;
    double u = 0;
    if (fscanf(f, "%lf", &u) != 1) u = 0;
    fclose(f);
    return (int)u;
}

/* True stock values persist in a file: without it, reopening the menu
   while OC is held would capture the OC'd freq/governor as "stock". */
static int load_stock(void) {
    FILE *sf = fopen(OC_STOCK_FILE, "r");
    if (!sf) return 0;
    char line[200];
    int ok = 0;
    while (fgets(line, sizeof line, sf)) {
        int c, f0, f1, f2, f3;
        char g0[16], g1[16], g2[16], g3[16];
        if (sscanf(line, "cpu %d %d %d %d", &f0, &f1, &f2, &f3) == 4 && f0 > 0) {
            stock_cpu[0] = f0; stock_cpu[1] = f1;
            stock_cpu[2] = f2; stock_cpu[3] = f3; ok = 1;
        } else if (sscanf(line, "gov %15s %15s %15s %15s", g0, g1, g2, g3) == 4) {
            strcpy(stock_gov[0], g0); strcpy(stock_gov[1], g1);
            strcpy(stock_gov[2], g2); strcpy(stock_gov[3], g3);
        }
    }
    fclose(sf);
    return ok;
}

static void save_stock(void) {
    FILE *sf = fopen(OC_STOCK_FILE, "w");
    if (!sf) return;
    fprintf(sf, "cpu %d %d %d %d\n",
            stock_cpu[0], stock_cpu[1], stock_cpu[2], stock_cpu[3]);
    fprintf(sf, "gov %s %s %s %s\n",
            stock_gov[0], stock_gov[1], stock_gov[2], stock_gov[3]);
    fclose(sf);
}

/* True while ocd holds a valid pidfile entry (comm-checked: immune to
   pid reuse). When alive, ocd is the single hardware writer — menu and
   supervisor must only touch the state files, never the clocks. */
static int daemon_alive(void) {
    char pb[32];
    int pf = open(OC_DPID_FILE, O_RDONLY | O_CLOEXEC);
    if (pf < 0) return 0;
    char b[16] = {0};
    ssize_t n = read(pf, b, sizeof b - 1);
    close(pf);
    if (n <= 0) return 0;
    pid_t p = (pid_t)atoi(b);
    if (p <= 0 || kill(p, 0) != 0) return 0;
    char cp[64], cm[32] = {0};
    snprintf(cp, sizeof cp, "/proc/%d/comm", (int)p);
    int cf = open(cp, O_RDONLY | O_CLOEXEC);
    if (cf >= 0) {
        ssize_t r = read(cf, cm, sizeof cm - 1);
        close(cf);
        if (r > 0) {
            cm[r] = 0;
            while (r > 0 && (cm[r-1] == '\n' || cm[r-1] == ' ')) cm[--r] = 0;
        }
    }
    return !strcmp(cm, "ocd");
}

/* Spawn the OC daemon once per boot; it survives menu exit and keeps
   re-applying the desired clocks against stock DVFS drift. */
void oc_ensure_daemon(void) {
    if (daemon_alive()) return;
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        execl(OC_DAEMON, "ocd", (char *)NULL);
        _exit(127);
    }
}

static void oc_init_core(int apply_saved) {
    if (!load_stock()) {
        FILE *f = fopen(OC_DVFS_FREQ, "r");
        if (f) {
            char line[96];
            int cpu = -1, freq = -1;
            while (fgets(line, sizeof line, f)) {
                if (sscanf(line, "CPU_%d_freq:%d", &cpu, &freq) == 2 &&
                    cpu >= 0 && cpu < 4)
                    stock_cpu[cpu] = freq;
            }
            fclose(f);
        }
        for (int i = 0; i < 4; i++) {
            char gp[96];
            gov_path(gp, sizeof gp, i);
            rd_str(gp, stock_gov[i], sizeof stock_gov[i]);
            if (!stock_gov[i][0]) strcpy(stock_gov[i], "interactive");
        }
        /* Only persist stock if no OC looks active: a "performance"
           governor means we captured mid-OC values. */
        int clean = 1;
        for (int i = 0; i < 4; i++)
            if (strcmp(stock_gov[i], "interactive") != 0) clean = 0;
        if (clean) save_stock();
    }
    /* The hold flag intentionally survives menu sessions: it is only
       cleared by oc_hold_set(0) / oc_reset() (user action) or reboot
       semantics handled by the caller. Do NOT unlink here. */
    /* If a previous session/crash left the GPU unlocked or DVFS off,
       flag it so oc_reset() still restores stock on exit. */
    if (rd_int(OC_MALI_DBG) == OC_MALI_PASS || rd_int(OC_GPU_DVFS) == 0)
        gpu_dirty = 1;
    oc_probe();
    /* "Save overclock": re-apply the memorized clocks at every OC
       subsystem start (menu, supervisor). oc_state_save publishes
       them so ocd keeps enforcing after menu exit in hold mode.
       The daemon itself must NOT do this — it only enforces whatever
       state file the session published (runtime-only rule). */
    if (apply_saved) {
        int sg, sc;
        if (oc_saved(&sg, &sc)) {
            oc_state_save(sg, sc); /* publish first: ocd must never see
                                      a stale/absent state mid-apply */
            oc_gpu_set(sg);
            oc_cpu_set(sc);
        }
        oc_ensure_daemon();
    }
}

void oc_init(void) { oc_init_core(1); }

void oc_init_daemon(void) { oc_init_core(0); }

const OcStats *oc_probe(void) {
    struct timespec t;
    now_ts(&t);
    if (probe_at.tv_sec || probe_at.tv_nsec) {
        long long ms = (t.tv_sec - probe_at.tv_sec) * 1000 +
                       (t.tv_nsec - probe_at.tv_nsec) / 1000000;
        if (ms >= 0 && ms < 500) return &stats;
    }
    probe_at = t;
    for (int i = 0; i < 4; i++) { stats.cpu[i] = -1; stats.temp[i] = -1; }
    stats.gpu = rd_int(OC_GPU_CLK);

    FILE *f = fopen(OC_DVFS_FREQ, "r");
    if (f) {
        char line[96];
        int cpu = -1, freq = -1;
        while (fgets(line, sizeof line, f)) {
            if (sscanf(line, "CPU_%d_freq:%d", &cpu, &freq) == 2 &&
                cpu >= 0 && cpu < 4)
                stats.cpu[cpu] = freq;
        }
        fclose(f);
    }
    f = fopen(OC_DVFS_TEMP, "r");
    if (f) {
        char line[96];
        int cpu = -1, temp = -1;
        while (fgets(line, sizeof line, f)) {
            if (sscanf(line, "CPU_%d_temp:%d", &cpu, &temp) == 2 &&
                cpu >= 0 && cpu < 4)
                stats.temp[cpu] = temp;
        }
        fclose(f);
    }
    /* The interactive governor reverts manual freq writes within ~100 ms.
       While a CPU OC is applied we run the performance governor (no periodic
       re-evaluation) and re-assert the freq if anything drifted. */
    if (applied_cpu >= 0 && stats.cpu[0] > 0) {
        int d = stats.cpu[0] - applied_cpu;
        if (d < 0) d = -d;
        if (d > 15) {
            char b[32], gp[96];
            for (int i = 0; i < 4; i++) {
                snprintf(b, sizeof b, "%d %d\n", i, applied_cpu);
                wr(OC_DVFS_FREQ, b);
                gov_path(gp, sizeof gp, i);
                wr(gp, "performance\n");
            }
            gov_applied = 1;
        }
    }
    return &stats;
}

void oc_gpu_set(int mhz) {
    if (mhz < 200 || mhz > OC_GPU_MAX) return;
    mhz = (mhz / 12) * 12; /* PLL granularity: ctrl1 = freq/12 */
    if (mhz < OC_GPU_STOCK) mhz = OC_GPU_STOCK; /* OC only: never below stock */
    if (!gpu_unlocked) {
        char b[24];
        snprintf(b, sizeof b, "%d", OC_MALI_PASS);
        wr(OC_MALI_DBG, b);
        wr(OC_GPU_DVFS, "0\n");
        gpu_unlocked = 1;
        gpu_dirty = 1;
    }
    char b[24];
    snprintf(b, sizeof b, "%d\n", mhz);
    wr(OC_GPU_CLK, b);
    applied_gpu = mhz;
    probe_at.tv_sec = probe_at.tv_nsec = 0; /* force refresh */
}

void oc_cpu_set(int mhz) {
    /* OC only: never go below the stock freq captured at menu start
       (sub-stock clocks crashed this unit). */
    int floor = stock_cpu[0] > 0 ? stock_cpu[0] : 1100;
    if (mhz < floor) mhz = floor;
    if (mhz > OC_CPU_MAX) mhz = OC_CPU_MAX;
    if (mhz < 200) return;
    char b[32], gp[96];
    if (!gov_applied) {
        for (int i = 0; i < 4; i++) {
            gov_path(gp, sizeof gp, i);
            wr(gp, "performance\n");
        }
        gov_applied = 1;
    }
    for (int i = 0; i < 4; i++) {
        snprintf(b, sizeof b, "%d %d\n", i, mhz);
        wr(OC_DVFS_FREQ, b);
    }
    applied_cpu = mhz;
    probe_at.tv_sec = probe_at.tv_nsec = 0;
}

static void oc_restore(void) {
    if (gpu_unlocked || applied_gpu >= 0 || gpu_dirty) {
        char b[24];
        snprintf(b, sizeof b, "%d\n", OC_GPU_STOCK);
        wr(OC_GPU_CLK, b);
        wr(OC_GPU_DVFS, "1\n");
        snprintf(b, sizeof b, "%d", 0);
        wr(OC_MALI_DBG, b);
        gpu_unlocked = 0;
        gpu_dirty = 0;
        applied_gpu = -1;
    }
    if (applied_cpu >= 0 || gov_applied) {
        char b[32], gp[96];
        for (int i = 0; i < 4; i++) {
            int f = stock_cpu[i] > 0 ? stock_cpu[i] : 1100;
            snprintf(b, sizeof b, "%d %d\n", i, f);
            wr(OC_DVFS_FREQ, b);
            gov_path(gp, sizeof gp, i);
            wr(gp, stock_gov[i][0] ? stock_gov[i] : "interactive");
        }
        applied_cpu = -1;
        gov_applied = 0;
    }
    probe_at.tv_sec = probe_at.tv_nsec = 0;
}

void oc_reset(void) {
    unlink(OC_HOLD_FILE);
    unlink(OC_SAVE_FILE); /* full reset: forget memorized clocks too */
    unlink(OC_BOOT_FILE); /* and never auto-apply at boot */
    unlink(OC_BOOTOFF);
    oc_state_clear();
    /* Single-writer rule: with ocd alive it performs the restore on its
       next tick; only write clocks ourselves when it is not running. */
    if (!daemon_alive()) oc_restore();
}

void oc_exit(void) {
    /* Hold flag survives across processes (menu -> supervisor) via file.
       Without hold, drop the daemon state file: ocd then restores stock
       itself. Direct restore only as fallback when ocd is not running —
       racing two writers on the Mali debugfs nodes crashed the panel. */
    if (access(OC_HOLD_FILE, F_OK) != 0) {
        oc_state_clear();
        if (!daemon_alive()) oc_restore();
    }
}

void oc_state_save(int gpu, int cpu) {
    char b[64];
    int fd = open(OC_STATE_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    int n = snprintf(b, sizeof b, "gpu %d\ncpu %d\n", gpu, cpu);
    (void)!write(fd, b, (size_t)n);
    close(fd);
}

void oc_state_clear(void) {
    unlink(OC_STATE_FILE);
}

void oc_save(int gpu, int cpu) {
    char b[64];
    int fd = open(OC_SAVE_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    int n = snprintf(b, sizeof b, "gpu %d\ncpu %d\n", gpu, cpu);
    (void)!write(fd, b, (size_t)n);
    close(fd);
}

int oc_saved(int *gpu, int *cpu) {
    FILE *f = fopen(OC_SAVE_FILE, "r");
    if (!f) return 0;
    char k[32];
    int v, g = -1, c = -1;
    while (fscanf(f, "%31s %d", k, &v) == 2) {
        if (!strcmp(k, "gpu")) g = v;
        else if (!strcmp(k, "cpu")) c = v;
    }
    fclose(f);
    if (g <= 0 || c <= 0) return 0;
    *gpu = g; *cpu = c;
    return 1;
}

void oc_boot_set(int on) {
    if (on) {
        int fd = open(OC_BOOT_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) close(fd);
        unlink(OC_BOOTOFF); /* re-enabling clears the crash latch */
        /* Independent from the hold flag: boot OC re-applies at next
           boot via ocboot regardless of the menu-exit policy. */
    } else {
        unlink(OC_BOOT_FILE);
    }
}

int oc_boot_get(void) {
    return access(OC_BOOT_FILE, F_OK) == 0 && access(OC_BOOTOFF, F_OK) != 0;
}


void oc_restore_stock(void) {
    oc_restore();
}

void oc_hold_set(int on) {
    if (on) {
        int fd = open(OC_HOLD_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) close(fd);
    } else {
        unlink(OC_HOLD_FILE);
    }
}

int oc_hold_get(void) {
    return access(OC_HOLD_FILE, F_OK) == 0;
}

int oc_stock_cpu(void) {
    return stock_cpu[0] > 0 ? stock_cpu[0] : 1100;
}

static void oc_crash(int sig) {
    oc_exit();
    signal(sig, SIG_DFL);
    raise(sig);
}

void oc_install_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = oc_crash;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
}

#else /* !PSO_TV — host build stubs */

void oc_init(void) {}
void oc_init_daemon(void) {}
const OcStats *oc_probe(void) {
    static OcStats s = {{1100,1100,1100,1100},600,{70,70,70,70}};
    return &s;
}
void oc_gpu_set(int mhz) { (void)mhz; }
void oc_cpu_set(int mhz) { (void)mhz; }
void oc_reset(void) {}
void oc_exit(void) {}
void oc_hold_set(int on) { (void)on; }
int oc_hold_get(void) { return 0; }
int oc_stock_cpu(void) { return 1100; }
void oc_state_save(int gpu, int cpu) { (void)gpu; (void)cpu; }
void oc_save(int gpu, int cpu) { (void)gpu; (void)cpu; }
int oc_saved(int *gpu, int *cpu) { (void)gpu; (void)cpu; return 0; }
void oc_boot_set(int on) { (void)on; }
int oc_boot_get(void) { return 0; }
void oc_state_clear(void) {}
void oc_restore_stock(void) {}
void oc_ensure_daemon(void) {}
void oc_install_handlers(void) {}

#endif
