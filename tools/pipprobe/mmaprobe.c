/* mmaprobe - map /dev/miomap at a given offset and dump sample bytes.
 * Used to probe whether a physical region (e.g. VDEC framebuffer) is
 * reachable from userspace. Usage: mmaprobe <off_hex> <len_hex> [skip_hex]
 * Prints first non-zero 64-byte rows so we can eyeball YUV/RGB content. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

int main(int argc, char **argv)
{
    int fd;
    unsigned long off, len, skip = 0;
    unsigned char *p;
    int i, nz = 0;

    if (argc < 3) {
        fprintf(stderr, "usage: mmaprobe <off_hex> <len_hex> [skip_hex]\n");
        return 2;
    }
    off = strtoul(argv[1], NULL, 0);
    len = strtoul(argv[2], NULL, 0);
    if (argc > 3)
        skip = strtoul(argv[3], NULL, 0);

    fd = open("/dev/miomap", O_RDONLY);
    if (fd < 0) { perror("open miomap"); return 1; }
    p = mmap(NULL, len, PROT_READ, MAP_SHARED, fd, off);
    if (p == MAP_FAILED) { perror("mmap"); return 1; }
    fprintf(stderr, "[mmaprobe] mapped off=%#lx len=%#lx -> %p\n", off, len, p);

    /* scan up to 256 rows of 64B looking for non-zero data */
    {
        unsigned char *q = p + skip;
        int rows = 0;
        for (i = 0; i < 4096 && rows < 256; i += 64) {
            int j, any = 0;
            for (j = 0; j < 64; j++)
                if (q[i + j]) { any = 1; break; }
            if (any) {
                fprintf(stderr, "row @%#lx:", skip + i);
                for (j = 0; j < 32; j++)
                    fprintf(stderr, " %02x", q[i + j]);
                fprintf(stderr, "\n");
                rows++;
                nz++;
            }
        }
        fprintf(stderr, "[mmaprobe] nonzero rows: %d\n", nz);
    }
    munmap(p, len);
    close(fd);
    return 0;
}
