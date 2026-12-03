/* volmon.c - MMIO audio register change monitor for CHiQ TV.
 * Dumps a window of the AUDIO MMIO space every 250 ms to /tmp/vm.bin
 * as records: [u32 ms][u32 win_off][u32 win_len][data...].
 * Usage: volmon [seconds] [win_off_hex] [win_len_hex]
 * Then press remote volume keys while audio plays; pull vm.bin and
 * diff offline to find which regs the system volume actually writes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/time.h>

extern int MDrv_MMIO_Init(void);
extern int MDrv_MMIO_GetBASE(unsigned *base, unsigned *size, unsigned module);

#define MS_MODULE_AUDIO 0x0102

static unsigned long now_ms(void) {
    struct timeval tv; gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000UL + tv.tv_usec / 1000;
}

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 180;
    unsigned win_off = argc > 2 ? strtoul(argv[2], NULL, 0) : 0x20000;
    unsigned win_len = argc > 3 ? strtoul(argv[3], NULL, 0) : 0x10000;
    int period_ms = argc > 4 ? atoi(argv[4]) : 250;
    setbuf(stdout, NULL);

    printf("MMIO_Init -> %d\n", MDrv_MMIO_Init());
    unsigned abase = 0, asize = 0;
    int gr = MDrv_MMIO_GetBASE(&abase, &asize, MS_MODULE_AUDIO);
    printf("GetBASE -> %d base=0x%x size=0x%x\n", gr, abase, asize);
    if (!gr || !abase) return 1;
    if (win_off + win_len > asize) { printf("window too big\n"); return 1; }

    int fd = open("/dev/mem", O_RDONLY | O_SYNC);
    if (fd < 0) { perror("mem"); return 1; }
    unsigned char *map = mmap(NULL, asize, PROT_READ, MAP_SHARED, fd, abase);
    if (map == MAP_FAILED) { perror("mmap"); return 1; }

    FILE *out = fopen("/tmp/vm.bin", "wb");
    if (!out) { perror("vm.bin"); return 1; }
    printf("recording %d s, window off=0x%x len=0x%x -> /tmp/vm.bin\n",
           secs, win_off, win_len);

    unsigned long end = now_ms() + (unsigned long)secs * 1000;
    unsigned n = 0;
    while (now_ms() < end) {
        unsigned long t = now_ms();
        unsigned hdr[3] = { (unsigned)t, win_off, win_len };
        fwrite(hdr, 4, 3, out);
        fwrite(map + win_off, 1, win_len, out);
        n++;
        usleep(period_ms * 1000);
    }
    fclose(out);
    printf("done: %u snapshots\n", n);
    return 0;
}
