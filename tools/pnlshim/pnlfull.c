/* pnlfull - full Utopia init + real PNL init on custom rootfs.
 * Sequence (from findings.md, verified working for instance creation):
 *   dlopen liblinux.so (kernel backend) RTLD_GLOBAL
 *   UtopiaInit()
 *   UtopiaOpen(classID, &inst, 0, 0)   GOP=5 XC=8 PNL=12
 *   dlopen libapiPNL.so.orig
 *   MApi_PNL_Init_U2(pnl_inst, NULL) -> MDrv_PNL_Init (kernel)
 * Then try real getters with the instance.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

typedef int (*utopia_open_t)(int, void **, int, int);
typedef int (*utopia_init_t)(void);
typedef int (*pnl_init_t)(void *, void *);
typedef int (*pnl_get_t)(void *, void *);

static void *sym(void *h, const char *s) { return dlsym(h, s); }

int main(int argc, char **argv)
{
    int do_init = argc > 1 ? atoi(argv[1]) : 1;
    const char *pre[] = {
        "/mslib/utopia/libMsOS.so",
        "/mslib/utopia/libdrvMMIO.so",
        "/mslib/utopia/libdrvIPAUTH.so",
        "/mslib/utopia/liblinux.so",
        NULL
    };
    void *hlinux = NULL, *hmsos = NULL;
    for (int i = 0; pre[i]; i++) {
        void *h = dlopen(pre[i], RTLD_LAZY | RTLD_GLOBAL);
        printf("dlopen %s: %s\n", pre[i], h ? "ok" : dlerror()); fflush(stdout);
        if (h && !strcmp(pre[i], "/mslib/utopia/liblinux.so")) hlinux = h;
        if (h && !strcmp(pre[i], "/mslib/utopia/libMsOS.so")) hmsos = h;
    }
    if (!hlinux && !hmsos) { printf("no utopia backend\n"); return 1; }

    /* MsOS_Init -> MsOS_SHM_Init -> UtopiaInit (findings.md sequence) */
    if (hmsos) {
        int (*msos_init)(void) = (int (*)(void))sym(hmsos, "MsOS_Init");
        int (*shm_init)(void) = (int (*)(void))sym(hmsos, "MsOS_SHM_Init");
        if (msos_init) { int r = msos_init(); printf("MsOS_Init ret=%d\n", r); fflush(stdout); }
        if (shm_init) { int r = shm_init(); printf("MsOS_SHM_Init ret=%d\n", r); fflush(stdout); }
    }

    utopia_init_t utopia_init = (utopia_init_t)sym(hmsos ? hmsos : hlinux, "UtopiaInit");
    utopia_open_t utopia_open = (utopia_open_t)sym(hmsos ? hmsos : hlinux, "UtopiaOpen");
    printf("UtopiaInit=%p UtopiaOpen=%p\n", utopia_init, utopia_open); fflush(stdout);
    if (!utopia_init || !utopia_open) return 1;

    /* mode "clean": trust UtopiaInit to auto-load+register modules from
     * utopia.conf — no manual dlopen/Register (manual calls double-
     * register and may corrupt state). */
    int clean = argc > 2 && !strcmp(argv[2], "clean");
    void *pnl = NULL, *hxc = NULL, *hgop = NULL, *hgfx = NULL;
    if (!clean) {
        const char *apis[] = {
            "/mslib/utopia/libapiPNL.so.orig",
            "/mslib/utopia/libapiXC.so",
            "/mslib/utopia/libapiGOP.so",
            "/mslib/utopia/libapiGFX.so",
            NULL
        };
        for (int i = 0; apis[i]; i++) {
            void *h = dlopen(apis[i], RTLD_LAZY | RTLD_GLOBAL);
            printf("dlopen %s: %s\n", apis[i], h ? "ok" : dlerror()); fflush(stdout);
            if (h && !pnl && strstr(apis[i], "PNL")) pnl = h;
        }
        if (!pnl) pnl = dlopen("/mslib/utopia/libapiPNL.so.orig", RTLD_LAZY | RTLD_GLOBAL);
    }

    int r = utopia_init();
    printf("UtopiaInit ret=%d\n", r); fflush(stdout);

    if (!clean) {
        /* Register module classes AFTER init. */
        struct { void *h; const char *sym; } regs[] = {
            { pnl, "PNLRegisterToUtopia" },
            { hxc, "XCRegisterToUtopia" },
            { hgop, "GOPRegisterToUtopia" },
            { hgfx, "GFXRegisterToUtopia" },
        };
        hxc = dlopen("/mslib/utopia/libapiXC.so", RTLD_LAZY | RTLD_GLOBAL);
        hgop = dlopen("/mslib/utopia/libapiGOP.so", RTLD_LAZY | RTLD_GLOBAL);
        hgfx = dlopen("/mslib/utopia/libapiGFX.so", RTLD_LAZY | RTLD_GLOBAL);
        regs[1].h = hxc; regs[2].h = hgop; regs[3].h = hgfx;
        for (int i = 0; i < 4; i++) {
            if (!regs[i].h) continue;
            int (*reg)(void) = (int (*)(void))sym(regs[i].h, regs[i].sym);
            if (reg) { int rr = reg(); printf("%s ret=%d\n", regs[i].sym, rr); fflush(stdout); }
            else printf("%s MISSING\n", regs[i].sym);
        }
    } else {
        /* clean mode: grab handles to already-loaded libs */
        pnl = dlopen("/mslib/utopia/libapiPNL.so", RTLD_LAZY | RTLD_GLOBAL);
        hxc = dlopen("/mslib/utopia/libapiXC.so", RTLD_LAZY | RTLD_GLOBAL);
        hgop = dlopen("/mslib/utopia/libapiGOP.so", RTLD_LAZY | RTLD_GLOBAL);
        hgfx = dlopen("/mslib/utopia/libapiGFX.so", RTLD_LAZY | RTLD_GLOBAL);
        printf("clean: pnl=%p xc=%p gop=%p gfx=%p\n", pnl, hxc, hgop, hgfx); fflush(stdout);
    }

    void *pnl_inst = NULL, *xc_inst = NULL, *gop_inst = NULL;
    r = utopia_open(12, &pnl_inst, 0, 0);
    printf("UtopiaOpen(PNL=12) ret=%d inst=%p\n", r, pnl_inst); fflush(stdout);
    r = utopia_open(8, &xc_inst, 0, 0);
    printf("UtopiaOpen(XC=8) ret=%d inst=%p\n", r, xc_inst); fflush(stdout);
    r = utopia_open(5, &gop_inst, 0, 0);
    printf("UtopiaOpen(GOP=5) ret=%d inst=%p\n", r, gop_inst); fflush(stdout);

    pnl_init_t init_u2 = (pnl_init_t)sym(pnl, "MApi_PNL_Init_U2");
    pnl_init_t init_ = (pnl_init_t)sym(pnl, "MApi_PNL_Init");
    printf("Init_U2=%p Init=%p\n", init_u2, init_); fflush(stdout);

    /* Try XC init variants with the real instance — this is what the
     * DirectFB gfxdriver needs before "No instance existed" goes away. */
    void *hxc_lib = dlopen("/mslib/utopia/libapiXC.so", RTLD_LAZY | RTLD_GLOBAL);
    if (do_init > 1 && hxc_lib && xc_inst) {
        int (*xc_init)(void *, void *) = (int (*)(void *, void *))sym(hxc_lib, "MApi_XC_Init");
        int (*xc_initu2)(void *, void *, void *) = (int (*)(void *, void *, void *))sym(hxc_lib, "MApi_XC_Init_U2");
        unsigned char zbuf[128]; memset(zbuf, 0, sizeof zbuf);
        if (xc_initu2) {
            printf("MApi_XC_Init_U2(inst,zbuf,NULL)...\n"); fflush(stdout);
            int rr = xc_initu2(xc_inst, zbuf, NULL);
            printf("  ret=%d\n", rr); fflush(stdout);
        }
        if (xc_init) {
            printf("MApi_XC_Init(inst,NULL)...\n"); fflush(stdout);
            int rr = xc_init(xc_inst, NULL);
            printf("  ret=%d\n", rr); fflush(stdout);
        }
    }

    /* PNLOpen is the real entry: it does UtopiaInstanceCreate(404) and
     * returns a proper API instance with private data. */
    void *(*pnlopen)(void *) = (void *(*)(void *))sym(pnl, "PNLOpen");
    void *pnl_api = pnl_inst;
    if (pnlopen && pnl_inst) {
        printf("PNLOpen(&inst_holder)...\n"); fflush(stdout);
        void *ret = pnlopen(&pnl_api);
        printf("  ret=%p out=%p\n", ret, pnl_api); fflush(stdout);
        if (pnl_api) pnl_inst = pnl_api;
    }

    /* Direct kernel PNL init — bypass the MApi_PNL_Init_U2 wrapper that
     * segfaults on our instance. MDrv_PNL_Init(inst) does the ioctls. */
    int (*mdrv_init)(void *) = (int (*)(void *))sym(pnl, "MDrv_PNL_Init");
    int (*mhal_init)(void *) = (int (*)(void *))sym(pnl, "MHal_PNL_Init");
    if (mdrv_init && pnl_inst) {
        printf("MDrv_PNL_Init(inst)...\n"); fflush(stdout);
        int rr = mdrv_init(pnl_inst);
        printf("  ret=%d\n", rr); fflush(stdout);
    }
    if (mhal_init && pnl_inst) {
        printf("MHal_PNL_Init(inst)...\n"); fflush(stdout);
        int rr = mhal_init(pnl_inst);
        printf("  ret=%d\n", rr); fflush(stdout);
    }

    if (do_init && pnl_inst) {
        if (init_u2) { r = init_u2(pnl_inst, NULL); printf("MApi_PNL_Init_U2(inst,NULL) ret=%d\n", r); }
        else if (init_) { r = init_(pnl_inst, NULL); printf("MApi_PNL_Init(inst,NULL) ret=%d\n", r); }
        fflush(stdout);
    }

    /* Try real GetDstInfo: arg0 = &instance, arg1 = 36B param block.
     * Guess layout: {void *ubuf; u32 size; ...} — kernel copies the
     * block then writes the 26B DstInfo into *ubuf. */
    pnl_get_t getdst = (pnl_get_t)sym(pnl, "MApi_PNL_GetDstInfo");
    if (getdst && pnl_inst) {
        unsigned char out[256]; memset(out, 0, sizeof out);
        unsigned char param[64]; memset(param, 0, sizeof param);
        *(void **)param = out;
        *(unsigned *)(param + 4) = sizeof out;
        printf("GetDstInfo(&inst, param{ptr=out,256})...\n"); fflush(stdout);
        r = getdst(&pnl_inst, param);
        printf("GetDstInfo ret=%d out:", r);
        for (int i = 0; i < 64; i++) printf(" %02x", out[i]);
        printf("\nparam:");
        for (int i = 0; i < 36; i++) printf(" %02x", param[i]);
        printf("\n"); fflush(stdout);
    }
    printf("pnlfull done\n"); fflush(stdout);
    return 0;
}
