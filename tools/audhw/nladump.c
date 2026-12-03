/* nladump.c - dump the live NLA table region from a process and print
 * the VOLUME curve (first MS_NLA_POINT) of every 144-byte struct.
 * usage: nladump <pid> <hex_addr> <len>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>

static uint32_t ru32(const unsigned char *p) {
    return p[0] | (p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int main(int argc, char **argv) {
    int pid = argc > 1 ? atoi(argv[1]) : 1332;
    unsigned long base = argc > 2 ? strtoul(argv[2], 0, 16) : 0x14eb000;
    size_t len = argc > 3 ? strtoul(argv[3], 0, 0) : 0x8000;
    char mem[64];
    snprintf(mem, sizeof mem, "/proc/%d/mem", pid);
    int mfd = open(mem, O_RDONLY);
    if (mfd < 0) { perror("mem"); return 1; }
    unsigned char *buf = malloc(len);
    ssize_t n = pread(mfd, buf, len, base);
    if (n <= 0) { perror("pread"); return 1; }
    printf("read %zd bytes @0x%lx\n", n, base);

    /* scan for 144-byte structs: hdr u32, then 35 u32 points.
       VOLUME = first point (offset +4). Print index, hdr, VOLUME curve. */
    for (size_t i = 0; i + 144 <= (size_t)n; i += 4) {
        const unsigned char *p = buf + i;
        /* quick sanity: volume point values mostly <= 200 */
        int small = 0;
        for (int k = 0; k < 5; k++)
            if (ru32(p + 4 + k * 4) <= 200) small++;
        if (small < 5) continue;
        /* backlight point (last, +124) should have big values */
        int big = 0;
        for (int k = 0; k < 5; k++) {
            uint32_t v = ru32(p + 124 + k * 4);
            if (v >= 500 && v <= 200000) big++;
        }
        if (big < 3) continue;
        printf("@0x%lx hdr=%08x VOL={%u,%u,%u,%u,%u} BL={%u,%u,%u,%u,%u}\n",
               base + i, ru32(p),
               ru32(p+4), ru32(p+8), ru32(p+12), ru32(p+16), ru32(p+20),
               ru32(p+124), ru32(p+128), ru32(p+132), ru32(p+136), ru32(p+140));
        i += 140; /* skip rest of struct */
    }
    return 0;
}
