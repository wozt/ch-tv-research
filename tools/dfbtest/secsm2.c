/* secsm2 - call the real mapi_secure SMbx path now that the full utopia
 * lib set is preloaded: MDrv_MBX_Init(2,0,1500) + RegisterMSG(0x34,8)
 * + _CmdSMbxToGetDeviceID(this=dummy, pa, len). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <sys/mman.h>

static void hexdump(const char *t, const void *p, int n) {
    const unsigned char *b = p;
    printf("%s (%d):\n", t, n);
    for (int i = 0; i < n; i += 16) {
        printf("  %04x: ", i);
        for (int j = 0; j < 16 && i + j < n; j++) printf("%02x ", b[i + j]);
        printf("\n");
    }
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    FILE *lf = fopen("/tmp/libs.txt", "r");
    char lpath[512]; int nok = 0;
    if (lf) {
        while (fgets(lpath, sizeof lpath, lf)) {
            lpath[strcspn(lpath, "\n")] = 0;
            if (*lpath && dlopen(lpath, RTLD_LAZY | RTLD_GLOBAL)) nok++;
        }
        fclose(lf);
    }
    printf("preload ok=%d\n", nok);

    void *(*msos_init)(void) = dlsym(RTLD_DEFAULT, "MsOS_Init");
    void *(*mmio_init)(void) = dlsym(RTLD_DEFAULT, "MDrv_MMIO_Init");
    void *(*sem_init)(void) = dlsym(RTLD_DEFAULT, "MDrv_SEM_Init");
    void *(*mbx_init)(int,int,int) = dlsym(RTLD_DEFAULT, "MDrv_MBX_Init");
    void *(*mbx_en)(int) = dlsym(RTLD_DEFAULT, "MDrv_MBX_Enable");
    void *(*mbx_reg)(int,int) = dlsym(RTLD_DEFAULT, "MDrv_MBX_RegisterMSG");
    void *(*aes_init)(int,int,int) = dlsym(RTLD_DEFAULT, "MDrv_AESDMA_Init");
    void *(*aes_rst)(void) = dlsym(RTLD_DEFAULT, "MDrv_AESDMA_Reset");
    void *(*aes_clk)(int) = dlsym(RTLD_DEFAULT, "MDrv_AESDMA_Set_Clk");
    printf("syms: msos=%p mmio=%p sem=%p mbxinit=%p mben=%p mbxreg=%p aes=%p aesrst=%p aesclk=%p\n",
           msos_init, mmio_init, sem_init, mbx_init, mbx_en, mbx_reg, aes_init, aes_rst, aes_clk);

    if (msos_init) printf("MsOS_Init=%d\n", ((int(*)(void))msos_init)());
    if (mmio_init) printf("MMIO_Init=%d\n", ((int(*)(void))mmio_init)());
    if (sem_init) printf("SEM_Init=%d\n", ((int(*)(void))sem_init)());
    if (aes_init) printf("AESDMA_Init=%d\n", ((int(*)(int,int,int))aes_init)(0, 0x3f700000, 2));
    if (aes_rst) printf("AESDMA_Reset=%d\n", ((int(*)(void))aes_rst)());
    if (aes_clk) printf("AESDMA_Set_Clk(1)=%d\n", ((int(*)(int))aes_clk)(1));

    /* proper mailbox init as CreateSystem does */
    if (mbx_init) printf("MBX_Init(2,0,1500)=%d\n", ((int(*)(int,int,int))mbx_init)(2,0,1500));
    if (mbx_reg) printf("MBX_RegisterMSG(0x34,8)=%d\n", ((int(*)(int,int))mbx_reg)(0x34,8));
    if (mbx_en)  printf("MBX_Enable(1)=%d\n", ((int(*)(int))mbx_en)(1));

    /* shared AES buffer via /dev/mem */
    int mem = open("/dev/mem", O_RDWR | O_SYNC);
    void *pg = mmap(NULL, 0x200000, PROT_READ|PROT_WRITE, MAP_SHARED, mem, 0x3f700000);
    if (pg == MAP_FAILED) { perror("mmap"); return 1; }
    memset((char*)pg + 0x100000, 0, 0x100);
    uint64_t pa = 0x3f800000ULL;
    if (argc > 1) { pa = 0; for (const char *c = argv[1]; *c; c++) {
        int v = (*c<='9')?*c-'0':(*c<='F'?*c-'A'+10:*c-'a'+10); pa = pa*16+v; } }
    printf("scratch pa=0x%llx\n", (unsigned long long)pa);

    /* full path: mapi_secure singleton + public GetDeviceID(buf,len) */
    void *(*getinst)(void) = dlsym(RTLD_DEFAULT, "_ZN11mapi_secure11GetInstanceEv");
    void *(*pubgetid)(void*,void*,int) = dlsym(RTLD_DEFAULT, "_ZN11mapi_secure11GetDeviceIDEPht");
    printf("GetInstance=%p PubGetDeviceID=%p\n", getinst, pubgetid);
    void *inst = getinst ? ((void*(*)(void))getinst)() : 0;
    printf("instance=%p\n", inst);
    void * autotest = dlsym(RTLD_DEFAULT, "_ZN11mapi_secure8AutoTestEv");
    printf("AutoTest=%p\n", autotest);
    if (inst && autotest) {
        printf(">>> calling AutoTest (may take a while) <<<\n");
        int at = ((int(*)(void*))autotest)(inst);
        printf("AutoTest -> %d\n", at);
    }
    if (0 && inst && pubgetid) {
        unsigned char buf[64]; memset(buf, 0, sizeof buf);
        int rr = ((int(*)(void*,void*,unsigned short))pubgetid)(inst, buf, 16);
        printf("PubGetDeviceID -> %d\n", rr);
        hexdump("devid", buf, 32);
    }
    void *cmd = dlsym(RTLD_DEFAULT,
        "_ZN11mapi_secure16secure_processor21_CmdSMbxToGetDeviceIDEmt");
    printf("CmdGetDeviceID=%p\n", cmd);
    if (cmd) {
        int dummy;
        int r = ((int(*)(void*,uint64_t,uint16_t))cmd)(&dummy, pa, 0x10);
        printf("CmdGetDeviceID -> %d\n", r);
        /* scan whole 2MB AES window for nonzero */
        int found = 0;
        for (int off = 0; off < 0x200000; off += 0x1000) {
            unsigned char *pgp = (unsigned char*)pg + off;
            int nz = 0;
            for (int j = 0; j < 256; j++) nz |= pgp[j];
            if (nz) { printf("nonzero page @0x%x\n", off); hexdump("data", pgp, 64); found++; if(found>4) break; }
        }
        printf("nonzero pages=%d\n", found);
        hexdump("scratch", (char*)pg + 0x100000, 32);
    }

    /* also try the public wrapper mapi_secure::GetDeviceID(buf,len) - needs this;
       skip: secure_processor level is enough */
    return 0;
}
