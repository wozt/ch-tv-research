/* secmbox - raw /dev/msmailbox client: init + register 0x34 + SMbx GetDeviceID.
 * Bypasses liblinux MDrv_MBX_Init (blocked by DMD_VD guard) and mapi_secure
 * (needs full Utopia). Uses pagemap to hand the secure processor a physical
 * address it can write the device ID into. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <dlfcn.h>

#define IOCTL_INIT   0xC0106D00UL
#define IOCTL_REG    0xC00A6D02UL
#define IOCTL_SEND   0xC0086D05UL
#define IOCTL_RECV   0xC0146D07UL

static int fd;

static void hexdump(const char *t, const void *p, int n) {
    const unsigned char *b = p;
    printf("%s (%d):\n", t, n);
    for (int i = 0; i < n; i += 16) {
        printf("  %04x: ", i);
        for (int j = 0; j < 16 && i + j < n; j++) printf("%02x ", b[i + j]);
        printf("\n");
    }
}

/* physical address of a page we own, via /proc/self/pagemap */
static uint64_t virt2phys(void *v) {
    int pm = open("/proc/self/pagemap", O_RDONLY);
    if (pm < 0) return 0;
    uint64_t e = 0;
    off_t off = ((uintptr_t)v / 4096) * 8;
    if (pread(pm, &e, 8, off) != 8) { close(pm); return 0; }
    close(pm);
    if (!(e & (1ULL << 63))) return 0; /* not present */
    return (e & ((1ULL << 55) - 1)) * 4096 + ((uintptr_t)v & 4095);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    /* bring up the MStar middleware pieces SMbx depends on:
       MsOS (mutexes/shm), MMIO (register windows), SEM, AESDMA (crypto engine) */
    /* preload the whole utopia lib set in chicken's load order (deps resolve) */
    FILE *lf = fopen("/tmp/libs.txt", "r");
    char lpath[512]; int nok = 0, nfail = 0;
    if (lf) {
        while (fgets(lpath, sizeof lpath, lf)) {
            lpath[strcspn(lpath, "\n")] = 0;
            if (!*lpath) continue;
            void *h = dlopen(lpath, RTLD_LAZY | RTLD_GLOBAL);
            if (h) nok++; else nfail++;
        }
        fclose(lf);
    }
    printf("preload ok=%d fail=%d\n", nok, nfail);
    void *ll = dlopen("/mslib/utopia/liblinux.so", RTLD_NOW | RTLD_GLOBAL);
    printf("liblinux=%p err=%s\n", ll, dlerror());
    void *(*msos_init)(void) = dlsym(RTLD_DEFAULT, "MsOS_Init");
    void *(*mmio_init)(void) = dlsym(RTLD_DEFAULT, "MDrv_MMIO_Init");
    void *(*sem_init)(void) = dlsym(RTLD_DEFAULT, "MDrv_SEM_Init");
    printf("MsOS_Init=%p MMIO_Init=%p SEM_Init=%p\n", msos_init, mmio_init, sem_init);
    if (msos_init) printf("MsOS_Init()=%d\n", ((int(*)(void))msos_init)());
    if (mmio_init) printf("MMIO_Init()=%d\n", ((int(*)(void))mmio_init)());
    void *aes = dlopen("/mslib/utopia/libdrvAESDMA.so", RTLD_NOW | RTLD_GLOBAL);
    printf("libdrvAESDMA=%p err=%s\n", aes, dlerror());
    void *(*aes_init)(int,int,int) = dlsym(RTLD_DEFAULT, "MDrv_AESDMA_Init");
    void *(*aes_rst)(void) = dlsym(RTLD_DEFAULT, "MDrv_AESDMA_Reset");
    printf("AESDMA_Init=%p Reset=%p\n", aes_init, aes_rst);
    if (aes_init) printf("AESDMA_Init(0,0x3f700000,2)=%d\n",
                         ((int(*)(int,int,int))aes_init)(0, 0x3f700000, 2));
    if (aes_rst) printf("AESDMA_Reset()=%d\n", ((int(*)(void))aes_rst)());
    if (sem_init) printf("SEM_Init()=%d\n", ((int(*)(void))sem_init)());
    int a1 = argc > 1 ? (argv[1][0] - '0') : 2;
    int a2 = argc > 2 ? (argv[2][0] - '0') : 0;
    uint32_t a3 = argc > 3 ? 1500 : 1500;

    /* scratch inside the HW AES shared buffer 0x3F700000 (2MB), via /dev/mem */
    int mem = open("/dev/mem", O_RDWR | O_SYNC);
    if (mem < 0) { perror("open /dev/mem"); return 1; }
    uint64_t PA_BASE = 0x3F700000ULL;
    void *pg = mmap(NULL, 0x200000, PROT_READ | PROT_WRITE, MAP_SHARED, mem, PA_BASE);
    if (pg == MAP_FAILED) { perror("mmap /dev/mem"); return 1; }
    memset(pg, 0, 0x1000);
    uint64_t pa = PA_BASE + 0x100000; /* use upper half of the 2MB buf */
    memset((char*)pg + 0x100000, 0, 0x1000);
    printf("scratch va=%p pa=0x%llx\n", (char*)pg + 0x100000, (unsigned long long)pa);

    fd = open("/dev/msmailbox", O_RDWR);
    if (fd < 0) { perror("open msmailbox"); return 1; }
    printf("fd=%d\n", fd);

    /* init: {a1, a2, cfgptr, 0 } - cfgptr must be nonzero userspace ptr */
    uint32_t init[4] = { (uint32_t)a1, (uint32_t)a2, a3, 0 };
    int r = ioctl(fd, IOCTL_INIT, init);
    printf("init(%d,%d) -> %d errno=%d\n", a1, a2, r, errno);
    if (r) return 1;

    /* register response class 0x34 type 8 (as DoSMbxInit does) */
    uint8_t reg[10];
    memset(reg, 0, sizeof reg);
    *(uint32_t *)(reg + 0) = 0x34;
    *(uint16_t *)(reg + 4) = 8;
    r = ioctl(fd, IOCTL_REG, reg);
    printf("register(0x34,8) -> %d errno=%d out=%02x%02x%02x%02x\n",
           r, errno, reg[6], reg[7], reg[8], reg[9]);
    if (r) return 1;

    /* enable the mailbox (MDrv_MBX_Enable) */
    uint8_t en[8] = {1,0,0,0,0,0,0,0};
    r = ioctl(fd, 0xC0056D09UL, en);
    printf("enable(1) -> %d errno=%d\n", r, errno);

    /* build 24-byte SMbx GetDeviceID message (from _CmdSMbxToGetDeviceID) */
    uint8_t msg[24];
    memset(msg, 0, sizeof msg);
    *(uint32_t *)(msg + 0) = 2;
    *(uint32_t *)(msg + 4) = 1;
    *(uint32_t *)(msg + 8) = 0;
    msg[9]  = 0x35;      /* SMbx command */
    msg[10] = 0x05;
    msg[11] = 0x0a;
    /* physical addr big-endian at +12..+15, len BE at +16..+17 */
    msg[12] = (pa >> 24) & 0xff;
    msg[13] = (pa >> 16) & 0xff;
    msg[14] = (pa >>  8) & 0xff;
    msg[15] = (pa      ) & 0xff;
    msg[16] = 0x00;      /* len hi */
    msg[17] = 0x10;      /* len lo: 16 bytes */
    hexdump("msg", msg, sizeof msg);

    if (argc <= 3 || argv[3][0] != 'n') {
        uint32_t sarg[2] = { (uint32_t)(uintptr_t)msg, 0 };
        r = ioctl(fd, IOCTL_SEND, sarg);
        printf("send -> %d errno=%d\n", r, errno);
        if (r) return 1;
    } else printf("send SKIPPED\n");

    /* drain class 0x34: the SP reply may sit behind async noise */
    uint8_t rbuf[128];
    for (int i = 0; i < 10; i++) {
        memset(rbuf, 0, sizeof rbuf);
        uint32_t rarg[5] = { 0x34, (uint32_t)(uintptr_t)rbuf, 1500, 0, 0 };
        r = ioctl(fd, IOCTL_RECV, rarg);
        printf("recv[%d] -> %d errno=%d\n", i, r, errno);
        hexdump("resp", rbuf, 24);
        unsigned char *sc = pg;
        int nz = 0; for (int j = 0; j < 32; j++) nz |= sc[j];
        printf("scratch-nz=%d first=%02x%02x%02x%02x\n", nz, sc[0],sc[1],sc[2],sc[3]);
        if (nz) break;
    }
    return 0;
}
