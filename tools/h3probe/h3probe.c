// h3probe - minimal XC Utopia client: open instance + SetInputSource.
// Runs ON the TV (ARM, glibc 2.18). dlopens stock libapiXC.so from /mslib.
// Purpose: prove OUR code can drive the XC input path (same calls h3up
// will use on the custom rootfs). Safe/reversible: only selects an
// input source, exactly like the remote's source button.
//
// Usage: h3probe <src_int> [win]     e.g. h3probe 26 0  (HDMI4=menu hdmi3)
//        h3probe list               (just open+report, no switch)
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>

typedef uint32_t MS_U32;
typedef uint32_t MS_BOOL;
typedef void* (*open_fn)(void);
typedef MS_U32 (*open2_fn)(void **ppInstance, const void *pAttribute);
typedef void (*reg_fn)(open2_fn);
typedef void (*setsrc_fn)(int src, int win);
typedef void (*init_fn)(void *p, MS_U32 len);
typedef int (*misc_fn)(void *p, MS_U32 len);

static void *hXC;

static void *sym(const char *n) {
    void *p = dlsym(hXC, n);
    if (!p) fprintf(stderr, "missing symbol %s: %s\n", n, dlerror());
    return p;
}

int main(int argc, char **argv) {
    // Minimal dependency closure for libapiXC, ordered deps-first.
    // MStar libs have implicit global-symbol deps (g_IPanel etc.) NOT in
    // DT_NEEDED — they must all be RTLD_GLOBAL before libapiXC loads.
    // RTLD_LAZY defers function binding; data syms still bind at load.
    static const char *base[] = {
        "/lib/librt.so.1", "/lib/libpthread.so.0",
        "/config/libsysteminfo.so", "/config/libMMAPInfo.so",
        "/config/libdfbinfo.so",
        "/mslib/utopia/libMsOS.so",
        "/mslib/utopia/liblinux.so",
        "/mslib/utopia/libdrvIPAUTH.so",
        "/mslib/utopia/libdrvSYS.so",
        "/mslib/utopia/libdrvCPU.so",
        "/mslib/utopia/libdrvCMDQ.so",
        "/mslib/utopia/libdrvMMIO.so",
        "/mslib/utopia/libdrvGPIO.so",
        "/mslib/utopia/libdrvHWI2C.so",
        "/mslib/utopia/libdrvIR.so",
        "/mslib/utopia/libdrvPM.so",
        "/mslib/utopia/libdrvPWM.so",
        "/mslib/utopia/libdrvPWS.so",
        "/mslib/utopia/libdrvRTC.so",
        "/mslib/utopia/libdrvSERFLASH.so",
        "/mslib/utopia/libdrvVBI.so",
        "/mslib/utopia/libdrvVE.so",
        "/mslib/utopia/libdrvVIF.so",
        "/mslib/utopia/libdrvWDT.so",
        "/mslib/utopia/libdrvAVD.so",
        "/mslib/utopia/libdrvDEMOD.so",
        "/mslib/utopia/libdrvDSCMB.so",
        "/mslib/utopia/libdrvMFD.so",
        "/mslib/utopia/libdrvMSPI.so",
        "/mslib/utopia/libdrvMVOP.so",
        "/mslib/utopia/libdrvPCMCIA.so",
        "/mslib/utopia/libdrvPQ.so",
        "/mslib/utopia/libdrvAESDMA.so",
        "/mslib/utopia/libapiPNL.so",
        "/mslib/utopia/libapiGOP.so",
        "/mslib/utopia/libapiGFX.so",
        "/mslib/utopia/libapiMBX.so",
        "/mslib/utopia/libapiMFE.so",
        "/mslib/utopia/libapiVDEC.so",
        "/mslib/utopia/libapiJPEG.so",
        "/mslib/utopia/libapiSWI2C.so",
        "/mslib/utopia/libapiGPD.so",
        "/mslib/utopia/libapiAUDIO.so",
        "/mslib/utopia/libapiACE.so",
        "/mslib/utopia/libapiCEC.so",
        "/mslib/utopia/libapiDLC.so",
        "/mslib/utopia/libapiDMS.so",
        "/mslib/utopia/libapiDMX.so",
        "/mslib/utopia/libapiXC.so",
        NULL
    };
    int nl = 0, nbase = 0;
    for (int i = 0; base[i]; i++) nbase++;
    char done[80] = {0};
    for (int pass = 0; pass < 6; pass++) {
        int progress = 0;
        for (int i = 0; i < nbase; i++) {
            if (done[i]) continue;
            void *h = dlopen(base[i], RTLD_LAZY | RTLD_GLOBAL);
            if (h) { done[i] = 1; nl++; progress++; }
            else fprintf(stderr, "[h3probe] fail %s: %s\n", base[i], dlerror());
        }
        if (!progress) break;
    }
    fprintf(stderr, "[h3probe] preloaded %d/%d libs\n", nl, nbase);

    // global init chain — MsOS first (mutexes/queues), then Utopia
    void *hOs = dlopen("/mslib/utopia/libMsOS.so", RTLD_LAZY | RTLD_GLOBAL);
    void *hLin = dlopen("/mslib/utopia/liblinux.so", RTLD_LAZY | RTLD_GLOBAL);
    typedef MS_U32 (*uinit_fn)(void);
    uinit_fn pOsInit = hOs ? (uinit_fn)dlsym(hOs, "MsOS_Init") : NULL;
    if (pOsInit) {
        MS_U32 orc = pOsInit();
        fprintf(stderr, "[h3probe] MsOS_Init rc=%u\n", orc);
    } else fprintf(stderr, "[h3probe] no MsOS_Init\n");
    uinit_fn pUInit = hLin ? (uinit_fn)dlsym(hLin, "UtopiaInit") : NULL;
    if (pUInit) {
        MS_U32 urc = pUInit();
        fprintf(stderr, "[h3probe] UtopiaInit rc=%u\n", urc);
    } else fprintf(stderr, "[h3probe] no UtopiaInit\n");

    const char *paths[] = {
        "/mslib/utopia/libapiXC.so",
        "/mslib/libapiXC.so",
        "libapiXC.so", NULL
    };
    for (int i = 0; paths[i] && !hXC; i++)
        hXC = dlopen(paths[i], RTLD_NOW | RTLD_GLOBAL);
    if (!hXC) { fprintf(stderr, "dlopen libapiXC: %s\n", dlerror()); return 1; }
    fprintf(stderr, "[h3probe] libapiXC loaded\n");

    reg_fn  pReg   = (reg_fn)sym("XCRegisterToUtopia");
    open2_fn pOpen = (open2_fn)sym("XCOpenMinimum");
    setsrc_fn pSet = (setsrc_fn)sym("MApi_XC_SetInputSource");
    if (!pReg || !pOpen || !pSet) return 1;

    // MApi_XC_Init opens the XC module with UtopiaOpen(8,...) — module
    // ID 8 on this platform, NOT 0x127. That yields a UtopiaIoctl-ready
    // instance {fd, flag}. XCOpenFull/Minimum give app-model instances
    // whose private proxy is not set up -> bus error on ioctl.
    typedef MS_U32 (*uopen_fn)(MS_U32 mod, void **pInst, MS_U32 ver, const void *attr);
    uopen_fn pUOpen = hLin ? (uopen_fn)dlsym(hLin, "UtopiaOpen") : NULL;
    void *inst = NULL;
    MS_U32 rc = 0xFFFFFFFF;
    if (pUOpen) {
        rc = pUOpen(8, &inst, 0, NULL);
        fprintf(stderr, "[h3probe] UtopiaOpen(8) rc=%u inst=%p\n", rc, inst);
    } else fprintf(stderr, "[h3probe] no UtopiaOpen\n");
    if (!inst) { fprintf(stderr, "[h3probe] no XC instance\n"); return 1; }

    if (argc < 2 || !strcmp(argv[1], "list")) {
        fprintf(stderr, "[h3probe] instance open, no switch (list mode)\n");
        return 0;
    }
    // manual atoi: glibc 2.18 has no __isoc23_strtol that new headers emit
    int src = 0, win = 0;
    for (const char *p = argv[1]; *p >= '0' && *p <= '9'; p++) src = src * 10 + (*p - '0');
    if (argc > 2) for (const char *p = argv[2]; *p >= '0' && *p <= '9'; p++) win = win * 10 + (*p - '0');
    fprintf(stderr, "[h3probe] direct UtopiaIoctl cmd=23 src=%d win=%d\n", src, win);

    // bypass MApi layer: same ioctl MApi_XC_SetInputSource issues —
    // UtopiaIoctl(inst, 23, {src, win}) on OUR XC instance
    typedef MS_U32 (*uioctl_fn)(void *inst, MS_U32 cmd, void *args);
    uioctl_fn pIoctl = hLin ? (uioctl_fn)dlsym(hLin, "UtopiaIoctl") : NULL;
    if (!pIoctl) { fprintf(stderr, "[h3probe] no UtopiaIoctl\n"); return 1; }
    MS_U32 params[2] = { (MS_U32)src, (MS_U32)win };
    MS_U32 ioc_rc = pIoctl(inst, 23, params);
    fprintf(stderr, "[h3probe] UtopiaIoctl rc=%u\n", ioc_rc);

    // also try the MApi path in case it works now
    if (pSet) { fprintf(stderr, "[h3probe] MApi_XC_SetInputSource fallback\n"); pSet(src, win); }
    fprintf(stderr, "[h3probe] done\n");
    return 0;
}
