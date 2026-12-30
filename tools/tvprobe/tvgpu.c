/* tvgpu - print the current Mali-400 GPU clock in MHz.
 * Reads /sys/kernel/debug/mali/gpu_clock (kernel debugfs node).
 * Static, ~5 KB, safe to exec at any rate. */
#include <stdio.h>

int main(void) {
    FILE *f = fopen("/sys/kernel/debug/mali/gpu_clock", "r");
    if (!f) return 1;
    int mhz = -1;
    if (fscanf(f, "%d", &mhz) != 1 || mhz < 0) mhz = -1;
    fclose(f);
    if (mhz < 0) return 1;
    printf("%d\n", mhz);
    return 0;
}
