/* mempatch - write bytes into another process's memory via /proc/pid/mem.
 * No ptrace attach -> does not stop the target. Root only.
 * Usage: mempatch <pid> <addr_hex> <hexbytes>
 * Example: mempatch 1234 0x460ecfb0 0100a0e31eff2fe1
 * Prints before/after words for verification. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int main(int argc, char **argv)
{
    char path[64], mempath[64];
    int pid, fd;
    unsigned long addr;
    int i, n;
    unsigned char buf[256], orig[256];

    if (argc < 4) {
        fprintf(stderr, "usage: mempatch <pid> <addr_hex> <hexbytes>\n");
        return 2;
    }
    pid = atoi(argv[1]);
    addr = strtoul(argv[2], NULL, 0);
    n = strlen(argv[3]) / 2;
    if (n <= 0 || n > (int)sizeof(buf)) {
        fprintf(stderr, "bad hex data\n");
        return 2;
    }
    for (i = 0; i < n; i++) {
        int hi = hexval(argv[3][2 * i]), lo = hexval(argv[3][2 * i + 1]);
        if (hi < 0 || lo < 0) { fprintf(stderr, "bad hex\n"); return 2; }
        buf[i] = (hi << 4) | lo;
    }

    snprintf(mempath, sizeof(mempath), "/proc/%d/mem", pid);
    fd = open(mempath, O_RDWR);
    if (fd < 0) { perror("open mem"); return 1; }

    if (pread(fd, orig, n, addr) != n) { perror("pread"); return 1; }
    fprintf(stderr, "[mempatch] pid=%d addr=%#lx before:", pid, addr);
    for (i = 0; i < n; i++) fprintf(stderr, " %02x", orig[i]);
    fprintf(stderr, "\n");

    if (pwrite(fd, buf, n, addr) != n) { perror("pwrite"); return 1; }

    if (pread(fd, orig, n, addr) != n) { perror("pread2"); return 1; }
    fprintf(stderr, "[mempatch] after: ");
    for (i = 0; i < n; i++) fprintf(stderr, " %02x", orig[i]);
    fprintf(stderr, "\n");
    close(fd);
    return 0;
}
