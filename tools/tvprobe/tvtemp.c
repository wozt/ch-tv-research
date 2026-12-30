/* tvtemp - print the hottest CPU temperature in whole degrees C.
 * Reads /proc/mstar_dvfs/temperature (MStar DVFS proc node, updated
 * once per second by the kernel DVFS thread). Static, ~5 KB, safe to
 * exec at any rate: it only parses one small proc file. */
#include <stdio.h>

int main(void) {
    FILE *f = fopen("/proc/mstar_dvfs/temperature", "r");
    if (!f) return 1;
    char line[128];
    int best = -1, cpu, t;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "CPU_%d_temp:%d:", &cpu, &t) == 2 && t > best)
            best = t;
    }
    fclose(f);
    if (best < 0) return 1;
    printf("%d\n", best);
    return 0;
}
