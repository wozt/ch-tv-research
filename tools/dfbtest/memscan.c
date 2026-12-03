/* Scan another process's memory for a pointer value (vtable scan).
 * Usage: memscan <pid> <hex_value> [dump_off dump_len]
 * Prints every occurrence address; if dump args given, dumps that much
 * data after the FIRST occurrence (assumed object base).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s pid hexval [off len]\n", argv[0]); return 1; }
    pid_t pid = atoi(argv[1]);
    uint32_t needle = strtoul(argv[2], NULL, 0);
    long dump_off = argc > 3 ? strtol(argv[3], NULL, 0) : -1;
    long dump_len = argc > 4 ? strtol(argv[4], NULL, 0) : 256;

    char mapspath[64], mempath[64];
    snprintf(mapspath, sizeof mapspath, "/proc/%d/maps", pid);
    snprintf(mempath, sizeof mempath, "/proc/%d/mem", pid);
    FILE *f = fopen(mapspath, "r");
    if (!f) { perror("maps"); return 1; }
    int mem = open(mempath, O_RDONLY);
    if (mem < 0) { perror("mem"); return 1; }

    char line[512];
    static uint32_t buf[1 << 16]; /* 256KB chunks */
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned long s, e;
        char perm[8], path[256] = "";
        int n = sscanf(line, "%lx-%lx %7s %*s %*s %*s %255[^\n]", &s, &e, perm, path);
        if (n < 3 || !strchr(perm, 'w')) continue;
        /* skip huge file-backed regions? keep all rw */
        for (unsigned long a = s; a < e; a += sizeof buf) {
            size_t want = e - a < sizeof buf ? e - a : sizeof buf;
            ssize_t r = pread(mem, buf, want, a);
            if (r <= 0) break;
            size_t words = r / 4;
            for (size_t i = 0; i < words; i++) {
                if (buf[i] == needle) {
                    unsigned long addr = a + i * 4;
                    printf("HIT 0x%08lx %s\n", addr, path);
                    found++;
                    if (dump_off >= 0 && found == 1) {
                        unsigned char db[512];
                        if (dump_len > (long)sizeof db) dump_len = sizeof db;
                        ssize_t dr = pread(mem, db, dump_len, addr + dump_off);
                        if (dr > 0) {
                            for (ssize_t j = 0; j < dr; j += 16) {
                                printf("%08lx: ", addr + dump_off + j);
                                for (ssize_t k = j; k < j + 16 && k < dr; k++)
                                    printf("%02x ", db[k]);
                                printf("\n");
                            }
                        }
                    }
                }
            }
        }
    }
    printf("done, %d hits\n", found);
    return 0;
}
