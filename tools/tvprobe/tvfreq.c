/* tvfreq - print the highest current CPU frequency in MHz.
 * Reads /proc/mstar_dvfs/frequency (MStar DVFS proc node). The cores
 * normally share one clock; the max covers any transient skew.
 * Static, ~5 KB, safe to exec at any rate. */
#include <stdio.h>

int main(void) {
    FILE *f = fopen("/proc/mstar_dvfs/frequency", "r");
    if (!f) return 1;
    char line[128];
    int best = -1, cpu, fq;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "CPU_%d_freq:%d:", &cpu, &fq) == 2 && fq > best)
            best = fq;
    }
    fclose(f);
    if (best < 0) return 1;
    printf("%d\n", best);
    return 0;
}
