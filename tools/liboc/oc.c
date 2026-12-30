#include "oc.h"

#ifdef TV_OC

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Platform constants — measured on this unit (see analysis/). */
#define OC_DVFS_FREQ "/proc/mstar_dvfs/frequency"
#define OC_DVFS_TEMP "/proc/mstar_dvfs/temperature"
#define OC_GPU_CLK   "/sys/kernel/debug/mali/gpu_clock"
#define OC_MALI_DBG  "/sys/kernel/debug/mali/mali_debug_level"
#define OC_GPU_DVFS  "/sys/module/mali/parameters/dvfs_enable"
#define OC_GPU_STOCK 600   /* DVFS-off floor; restored value on exit */
#define OC_GPU_MAX   840   /* measured stable ceiling: 888+ unstable, 924 crashed */
#define OC_MALI_PASS 112233
#define OC_CPU_MAX   1300  /* 1400 showed random imbalance errors */

/* Refuse to run while the PSO menu OC session is live: ocd enforces its
 * own state file and two writers on the Mali debugfs nodes crashed the
 * panel. Checked at oc_begin() only — once we own the clocks, ocd's
 * sweeper will idle anyway once pso-menu/supervisor are gone. */
#define OC_DPID_FILE "/home/chiq/pso_ocd.pid"
#define OC_STATE_FILE "/home/chiq/pso_oc_state"

static int stock_cpu[4] = {-1, -1, -1, -1};
static char stock_gov[4][16];
static int applied_cpu = -1, applied_gpu = -1;
static int gpu_unlocked = 0, armed = 0;
static OcStats stats;
static struct timespec probe_at;

static void gov_path(char *buf, size_t n, int cpu) {
    snprintf(buf, n,
        "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", cpu);
}

/* Async-signal-safe: open/write/close only. */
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

/* True while another OC session looks active: ocd pidfile alive, or a
 * leftover pso_oc_state file (menu session in progress). */
static int foreign_oc_active(void) {
    if (access(OC_STATE_FILE, F_OK) == 0) return 1;
    char b[16] = {0};
    int pf = open(OC_DPID_FILE, O_RDONLY | O_CLOEXEC);
    if (pf < 0) return 0;
    ssize_t n = read(pf, b, sizeof b - 1);
    close(pf);
    if (n <= 0) return 0;
    pid_t p = (pid_t)atoi(b);
    if (p <= 0) return 0;
    char cp[64], cm[8] = {0};
    snprintf(cp, sizeof cp, "/proc/%d/comm", (int)p);
    int cf = open(cp, O_RDONLY | O_CLOEXEC);
    if (cf < 0) return 0;
    ssize_t r = read(cf, cm, sizeof cm - 1);
    close(cf);
    if (r <= 0) return 0;
    cm[r] = 0;
    while (r > 0 && (cm[r-1] == '\n' || cm[r-1] == ' ')) cm[--r] = 0;
    return !strcmp(cm, "ocd");
}

static void capture_stock(void) {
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
}

static void oc_restore(void) {
    if (gpu_unlocked || applied_gpu >= 0) {
        char b[24];
        snprintf(b, sizeof b, "%d\n", OC_GPU_STOCK);
        wr(OC_GPU_CLK, b);
        wr(OC_GPU_DVFS, "1\n");
        snprintf(b, sizeof b, "%d", 0);
        wr(OC_MALI_DBG, b);
        gpu_unlocked = 0;
        applied_gpu = -1;
    }
    if (applied_cpu >= 0) {
        char b[32], gp[96];
        for (int i = 0; i < 4; i++) {
            int f = stock_cpu[i] > 0 ? stock_cpu[i] : 1100;
            snprintf(b, sizeof b, "%d %d\n", i, f);
            wr(OC_DVFS_FREQ, b);
            gov_path(gp, sizeof gp, i);
            wr(gp, stock_gov[i][0] ? stock_gov[i] : "interactive");
        }
        applied_cpu = -1;
    }
    probe_at.tv_sec = probe_at.tv_nsec = 0;
}

static void oc_crash(int sig) {
    oc_restore();
    signal(sig, SIG_DFL);
    raise(sig);
}

static void oc_atexit(void) {
    oc_restore();
    armed = 0;
}

static void arm_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = oc_crash;
    sigemptyset(&sa.sa_mask);
    static const int sigs[] = {
        SIGSEGV, SIGBUS, SIGABRT, SIGTERM, SIGINT, SIGHUP
    };
    for (size_t i = 0; i < sizeof sigs / sizeof sigs[0]; i++)
        sigaction(sigs[i], &sa, NULL);
    atexit(oc_atexit);
}

int oc_begin(int gpu_mhz, int cpu_mhz) {
    if (armed) oc_end();
    if (foreign_oc_active()) return -1;
    if (geteuid() != 0) return -1;
    /* Refuse to capture "stock" while clocks are already non-stock:
       the true stock floor is 1100 MHz CPU / DVFS GPU on this unit. */
    capture_stock();
    int stock = stock_cpu[0] > 0 ? stock_cpu[0] : 1100;
    if (stock < 900) return -1; /* already overclocked by someone else */

    int want_gpu = 0, want_cpu = 0;
    if (gpu_mhz > 0) {
        if (gpu_mhz > OC_GPU_MAX) gpu_mhz = OC_GPU_MAX;
        if (gpu_mhz < OC_GPU_STOCK) gpu_mhz = OC_GPU_STOCK;
        gpu_mhz = (gpu_mhz / 12) * 12; /* PLL granularity */
        want_gpu = gpu_mhz;
    }
    if (cpu_mhz > 0) {
        if (cpu_mhz > OC_CPU_MAX) cpu_mhz = OC_CPU_MAX;
        if (cpu_mhz < stock) cpu_mhz = stock;
        want_cpu = cpu_mhz;
    }
    if (!want_gpu && !want_cpu) return -1;

    if (want_gpu) {
        char b[24];
        snprintf(b, sizeof b, "%d", OC_MALI_PASS);
        wr(OC_MALI_DBG, b);
        wr(OC_GPU_DVFS, "0\n");
        gpu_unlocked = 1;
        snprintf(b, sizeof b, "%d\n", want_gpu);
        wr(OC_GPU_CLK, b);
        applied_gpu = want_gpu;
    }
    if (want_cpu) {
        char b[32], gp[96];
        for (int i = 0; i < 4; i++) {
            gov_path(gp, sizeof gp, i);
            wr(gp, "performance\n");
        }
        for (int i = 0; i < 4; i++) {
            snprintf(b, sizeof b, "%d %d\n", i, want_cpu);
            wr(OC_DVFS_FREQ, b);
        }
        applied_cpu = want_cpu;
    }
    armed = 1;
    arm_handlers();
    oc_probe(); /* refresh sensors so stats are valid immediately */
    return 0;
}

void oc_end(void) {
    if (!armed && applied_cpu < 0 && applied_gpu < 0 && !gpu_unlocked)
        return;
    oc_restore();
    armed = 0;
}

bool oc_active(void) {
    return armed || applied_cpu >= 0 || applied_gpu >= 0 || gpu_unlocked;
}

const OcStats *oc_probe(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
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
    /* Interactive governor reverts manual freq writes within ~100 ms;
       while a CPU OC is applied we run the performance governor. */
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
        }
    }
    return &stats;
}

#else /* !TV_OC — host stub: apps still link and run on dev machines */

int oc_begin(int gpu_mhz, int cpu_mhz) { (void)gpu_mhz; (void)cpu_mhz; return -1; }
void oc_end(void) {}
bool oc_active(void) { return false; }
const OcStats *oc_probe(void) {
    static OcStats s = {{1100,1100,1100,1100},600,{70,70,70,70}};
    return &s;
}

#endif
