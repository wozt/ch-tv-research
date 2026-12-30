/* Minimal liboc demo: applies OC, prints sensors, exits (auto-restore). */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "oc.h"

int main(int argc, char **argv) {
    int gpu = argc > 1 ? atoi(argv[1]) : 0;
    int cpu = argc > 2 ? atoi(argv[2]) : 0;
    if (oc_begin(gpu, cpu) != 0) {
        printf("oc_begin refused (need root, no foreign OC session)\n");
        return 1;
    }
    printf("OC active: gpu=%d cpu=%d\n", gpu, cpu);
    for (int i = 0; i < 3; i++) {
        const OcStats *s = oc_probe();
        printf("cpu=%dMHz gpu=%dMHz temps=%d/%d/%d/%dC\n",
               s->cpu[0], s->gpu, s->temp[0], s->temp[1],
               s->temp[2], s->temp[3]);
        sleep(1);
    }
    oc_end();
    printf("restored: active=%d\n", (int)oc_active());
    return 0;
}
