/* nlascan.c - scan a process's memory for the live MSrv_System_Database
 * NLA table: array of 144-byte structs, each = 4B header + 7 MS_NLA_POINT
 * (5 x U32). VOLUME point at +4 (values ~0-100), BACKLIGHT at +124
 * (values ~1000-60000). Prints candidate tables.
 * usage: nlascan <pid>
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
    char maps[64], mem[64];
    snprintf(maps, sizeof maps, "/proc/%d/maps", pid);
    snprintf(mem, sizeof mem, "/proc/%d/mem", pid);
    FILE *f = fopen(maps, "r");
    if (!f) { perror("maps"); return 1; }
    int mfd = open(mem, O_RDONLY);
    if (mfd < 0) { perror("mem"); return 1; }

    char line[512];
    unsigned char *buf = malloc(1 << 20);
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long s, e;
        char perm[8];
        if (sscanf(line, "%lx-%lx %7s", &s, &e, perm) != 3) continue;
        if (!strchr(perm, 'r')) continue;
        if (e - s > (64UL << 20)) continue;   // skip huge regions
        for (unsigned long off = s; off < e; off += (1 << 20) - 4096) {
            size_t want = (e - off < (1UL << 20)) ? e - off : (1UL << 20);
            ssize_t n = pread(mfd, buf, want, off);
            if (n < 4096) break;
            for (ssize_t i = 0; i + 144 + 4096 < n; i += 4) {
                const unsigned char *p = buf + i;
                /* VOLUME point at +4: 5 u32 in 0..100, non-decreasing-ish */
                int ok = 1, prev = -1;
                for (int k = 0; k < 5; k++) {
                    uint32_t v = ru32(p + 4 + k * 4);
                    if (v > 100) { ok = 0; break; }
                    if (v < prev) { /* allow any order */ }
                    prev = v;
                }
                if (!ok) continue;
                /* BACKLIGHT at +4+6*20 = +124: 5 u32 in 500..100000 */
                int big = 0;
                for (int k = 0; k < 5; k++) {
                    uint32_t v = ru32(p + 124 + k * 4);
                    if (v >= 500 && v <= 100000) big++;
                }
                if (big < 4) continue;
                /* verify next struct has same shape */
                int ok2 = 1;
                for (int k = 0; k < 5; k++) {
                    uint32_t v = ru32(p + 144 + 4 + k * 4);
                    if (v > 100) { ok2 = 0; break; }
                }
                if (!ok2) continue;
                printf("CANDIDATE @0x%lx (file off in region)\n", off + i);
                /* dump 3 structs x 36 u32 */
                for (int s2 = 0; s2 < 3; s2++) {
                    printf(" struct%d hdr=%08x:", s2, ru32(p + s2 * 144));
                    for (int k = 0; k < 35; k++)
                        printf(" %u", ru32(p + s2 * 144 + 4 + k * 4));
                    printf("\n");
                }
                found++;
                if (found > 8) return 0;
            }
        }
    }
    printf("done, %d candidates\n", found);
    return 0;
}
