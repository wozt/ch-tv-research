/* pipprobe - XC sub-window (PIP hardware) probe for CHiQ TV (MStar monaco).
 *
 * Enables the XC SUB_WINDOW scaler at a given rect, routes the
 * INPUT_SOURCE_STORAGE (MVOP / decoder output) to it, and fills it with
 * a solid color / black video so we can SEE it over the live HDMI3 main
 * window. The system input source is NOT touched - tvos keeps HDMI3 on
 * MAIN_WINDOW.
 *
 * Usage: pipprobe <x> <y> <w> <h> [mode] [hold_seconds]
 *   mode: "color" (default, magenta-ish test pattern), "black", "mvop"
 *         (no fill - taps live MVOP, for use while mdmp is decoding)
 *
 * All XC access goes through libapiXC -> UtopiaIoctl -> kernel driver,
 * so it affects the same global hardware tvos uses. We only touch the
 * SUB_WINDOW; MAIN_WINDOW is never reconfigured by us.
 *
 * On exit (SIGTERM/SIGINT/timeout) the sub window is disabled again.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

extern void *dlopen(const char *filename, int flags);
extern char *dlerror(void);
extern void *dlsym(void *handle, const char *symbol);

typedef unsigned short MS_U16;
typedef unsigned char MS_U8;
typedef unsigned int MS_U32;
typedef int MS_BOOL;
typedef int MS_S32;

typedef struct {
    MS_U16 x, y, width, height;
} MS_WINDOW_TYPE;

typedef enum {
    INPUT_PORT_NONE_PORT = 0,
    INPUT_PORT_MVOP = 100,
    INPUT_PORT_MVOP2 = 101,
    INPUT_PORT_MVOP3 = 102,
} E_MUX_INPUTPORT_PARTIAL;

#define INPUT_SOURCE_STORAGE 34
#define INPUT_SOURCE_STORAGE2 38
#define SCALER_WIN_MAIN 0
#define SCALER_WIN_SUB 1

static void *H_MSOS, *H_XC;
static int g_sub_enabled = 0;

/* ---- libMsOS ---- */
typedef MS_BOOL (*MsOS_Init_t)(void);
typedef MS_U32 (*UtopiaInit_t)(void);
/* ---- libapiXC ---- */
typedef void (*Mux_Init_t)(void (*cb)(int, void *, MS_U8 *));
typedef void (*EnableSubWindow_t)(MS_WINDOW_TYPE *);
typedef void (*DisableSubWindow_t)(void);
typedef void (*SetInputSource_t)(int, int);
typedef MS_BOOL (*Is_SubWindowEanble_t)(void);
typedef void (*SetDispWindowColor_t)(MS_U8, int);
typedef void (*GenerateBlackVideo_t)(MS_BOOL, int);
typedef void (*EnableWindow_t)(MS_BOOL, int);

static Mux_Init_t pMux_Init;
static EnableSubWindow_t pEnableSubWindow;
static DisableSubWindow_t pDisableSubWindow;
static SetInputSource_t pSetInputSource;
static Is_SubWindowEanble_t pIs_SubWindowEanble;
static SetDispWindowColor_t pSetDispWindowColor;
static GenerateBlackVideo_t pGenerateBlackVideo;
static EnableWindow_t pEnableWindow;

static void *sym(void *h, const char *n)
{
    void *p = dlsym(h, n);
    fprintf(stderr, "[pipprobe] %-40s %s\n", n, p ? "ok" : "MISSING");
    return p;
}

/* Mux table callback: map abstract input source -> physical XC input
 * ports. We only care about the MVOP (decoder) sources for the sub
 * window probe; everything else reports no port. */
static void mux_cb(int src, void *port_ids, MS_U8 *count)
{
    unsigned short *ports = (unsigned short *)port_ids;
    *count = 0;
    switch (src) {
    case INPUT_SOURCE_STORAGE:
        ports[(*count)++] = INPUT_PORT_MVOP;
        break;
    case INPUT_SOURCE_STORAGE2:
        ports[(*count)++] = INPUT_PORT_MVOP2;
        break;
    default:
        break;
    }
}

    /* XC_INITDATA layout (32-bit build): MS_PHYADDR=U32, MS_BOOL=U8.
     * sizeof = 88 bytes. Panel info is 40 bytes, zeroed. */
typedef struct {
    MS_U32 u32XC_version;
    MS_U32 u32XTAL_Clock;
    MS_U32 u32Main_FB_Start_Addr;
    MS_U32 u32Main_FB_Size;
    MS_U32 u32Sub_FB_Start_Addr;
    MS_U32 u32Sub_FB_Size;
    MS_U8  bCEC_Use_Interrupt;
    MS_U8  bIsShareGround;
    MS_U8  bEnableIPAutoCoast;
    MS_U8  bMirror;
    MS_U8  stPanelInfo[40];
    MS_U8  bDLC_Histogram_From_VBlank;
    MS_U8  _pad1[3];
    MS_U16 eScartIDPort_Sel;
    MS_U16 _pad2;
    MS_U32 u32Main_FRCM_FB_Start_Addr;
    MS_U32 u32Main_FRCM_FB_Size;
    MS_U32 u32Sub_FRCM_FB_Start_Addr;
    MS_U32 u32Sub_FRCM_FB_Size;
} XC_INITDATA_L;

typedef MS_BOOL (*XC_Init_t)(void *, MS_U32);
typedef int (*XC_SkipSWReset_t)(MS_BOOL);
typedef int (*XC_GetChipCaps_t)(int, MS_U32 *, MS_U32);

static XC_Init_t pXC_Init;
static XC_SkipSWReset_t pXC_SkipSWReset;
static XC_GetChipCaps_t pXC_GetChipCaps;

static int xc_init_done = 0;
static int do_xc_init(void)
{
    if (xc_init_done) return 1;
    pXC_SkipSWReset = (XC_SkipSWReset_t)dlsym(H_XC, "MApi_XC_SkipSWReset");
    pXC_Init = (XC_Init_t)dlsym(H_XC, "MApi_XC_Init");
    pXC_GetChipCaps = (XC_GetChipCaps_t)dlsym(H_XC, "MApi_XC_GetChipCaps");
    fprintf(stderr, "[pipprobe] SkipSWReset=%p Init=%p GetChipCaps=%p\n",
            pXC_SkipSWReset, pXC_Init, pXC_GetChipCaps);
    if (pXC_GetChipCaps) {
        MS_U32 v = 0;
        for (int cap = 1; cap <= 0x400; cap <<= 1) {
            if (pXC_GetChipCaps(cap, &v, 0) == 0 && v)
                fprintf(stderr, "[pipprobe] cap 0x%x -> %u\n", cap, v);
        }
    }
    if (pXC_SkipSWReset) {
        int r = pXC_SkipSWReset(1);
        fprintf(stderr, "[pipprobe] SkipSWReset(1) -> %d\n", r);
    }
    if (!pXC_Init) { fprintf(stderr, "[pipprobe] no MApi_XC_Init\n"); return 0; }
    XC_INITDATA_L d;
    memset(&d, 0, sizeof(d));
    d.u32XC_version = 1;
    d.u32XTAL_Clock = 12000000UL;
    /* same pool stock uses: E_MMAP_ID_XC_MAIN_FB @0x038F82000 len 0x5800000.
     * sub window shares the pool like the PIP_ENABLE=0 stock init does. */
    d.u32Main_FB_Start_Addr = 0x038F82000;
    d.u32Main_FB_Size = 0x05800000;
    d.u32Sub_FB_Start_Addr = 0x038F82000;
    d.u32Sub_FB_Size = 0x05800000;
    int r = pXC_Init(&d, sizeof(d));
    fprintf(stderr, "[pipprobe] MApi_XC_Init -> %d\n", r);
    xc_init_done = (r != 0);
    return xc_init_done;
}

static void cleanup(int sig)
{
    (void)sig;
    fprintf(stderr, "[pipprobe] cleanup: disabling sub window\n");
    if (g_sub_enabled) {
        if (pGenerateBlackVideo) pGenerateBlackVideo(0, SCALER_WIN_SUB);
        if (pDisableSubWindow) pDisableSubWindow();
        g_sub_enabled = 0;
    }
    _exit(0);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    int x = argc > 1 ? atoi(argv[1]) : 100;
    int y = argc > 2 ? atoi(argv[2]) : 100;
    int w = argc > 3 ? atoi(argv[3]) : 320;
    int h = argc > 4 ? atoi(argv[4]) : 180;
    const char *mode = argc > 5 ? argv[5] : "color";
    int hold = argc > 6 ? atoi(argv[6]) : 30;

    fprintf(stderr, "[pipprobe] start rect=%d,%d %dx%d mode=%s hold=%ds\n",
            x, y, w, h, mode, hold);

    /* dep order matters, circular PNL<->XC refs need RTLD_LAZY:
     * liblinux (MDrv_MMIO) -> libMsOS -> libapiPNL -> libapiGOP -> libapiXC */
    const int FL = 1 | 0x100; /* RTLD_LAZY | RTLD_GLOBAL */
    dlopen("libpthread.so.0", FL);
    dlopen("liblinux.so", FL);
    H_MSOS = dlopen("libMsOS.so", FL);
    fprintf(stderr, "[pipprobe] libMsOS: %s\n", H_MSOS ? "ok" : dlerror());
    void *hpnl = dlopen("libapiPNL.so", FL);
    fprintf(stderr, "[pipprobe] libapiPNL: %s\n", hpnl ? "ok" : dlerror());
    void *hgop = dlopen("libapiGOP.so", FL);
    fprintf(stderr, "[pipprobe] libapiGOP: %s\n", hgop ? "ok" : dlerror());
    H_XC = dlopen("libapiXC.so", FL);
    fprintf(stderr, "[pipprobe] libapiXC: %s\n", H_XC ? "ok" : dlerror());
    if (!H_MSOS || !H_XC)
        return 1;

    MsOS_Init_t pMsOS_Init = (MsOS_Init_t)sym(H_MSOS, "MsOS_Init");
    UtopiaInit_t pUtopiaInit = (UtopiaInit_t)sym(H_MSOS, "UtopiaInit");

    pMux_Init = (Mux_Init_t)sym(H_XC, "MApi_XC_Mux_Init");
    pEnableSubWindow = (EnableSubWindow_t)sym(H_XC, "MApi_XC_EnableSubWindow");
    pDisableSubWindow = (DisableSubWindow_t)sym(H_XC, "MApi_XC_DisableSubWindow");
    pSetInputSource = (SetInputSource_t)sym(H_XC, "MApi_XC_SetInputSource");
    pIs_SubWindowEanble = (Is_SubWindowEanble_t)sym(H_XC, "MApi_XC_Is_SubWindowEanble");
    pSetDispWindowColor = (SetDispWindowColor_t)sym(H_XC, "MApi_XC_SetDispWindowColor");
    pGenerateBlackVideo = (GenerateBlackVideo_t)sym(H_XC, "MApi_XC_GenerateBlackVideo");
    pEnableWindow = (EnableWindow_t)sym(H_XC, "MApi_XC_EnableWindow");

    if (pMsOS_Init) fprintf(stderr, "[pipprobe] MsOS_Init -> %d\n", pMsOS_Init());
    if (pUtopiaInit) fprintf(stderr, "[pipprobe] UtopiaInit -> 0x%x\n", pUtopiaInit());
    if (pMux_Init) { pMux_Init(mux_cb); fprintf(stderr, "[pipprobe] Mux_Init done\n"); }

    /* EX API probe: query device info / sub-window state per device id.
     * XC_DEVICE_ID = {u32Version, u32Id}; try a small grid. */
    if (!strcmp(mode, "exinfo")) {
        typedef void *(*EX_GetInfo_t)(void *, void *);
        typedef int (*EX_IsSub_t)(void *, void *);
        void *hex = dlopen("libapiXC.so", FL);
        EX_GetInfo_t pGetInfo = (EX_GetInfo_t)dlsym(hex, "MApi_XC_EX_GetInfo");
        EX_IsSub_t pIsSub = (EX_IsSub_t)dlsym(hex, "MApi_XC_EX_Is_SubWindowEanble");
        fprintf(stderr, "[pipprobe] EX_GetInfo=%p EX_IsSub=%p\n", pGetInfo, pIsSub);
        for (unsigned ver = 0; ver < 3; ver++) {
            for (unsigned id = 0; id < 4; id++) {
                unsigned dev[2] = {ver, id};
                char buf[256]; memset(buf, 0, sizeof(buf));
                if (pGetInfo) {
                    void *r = pGetInfo(dev, buf);
                    fprintf(stderr, "[pipprobe] EX_GetInfo v%u id%u -> %p raw=", ver, id, r);
                    for (int i = 0; i < 32; i++) fprintf(stderr, "%02x", (unsigned char)buf[i]);
                    fprintf(stderr, "\n");
                }
                if (pIsSub) {
                    int r = pIsSub(dev, NULL);
                    fprintf(stderr, "[pipprobe] EX_IsSubWindowEanble v%u id%u -> %d\n", ver, id, r);
                }
            }
        }
        return 0;
    }

    signal(SIGTERM, cleanup);
    signal(SIGINT, cleanup);
    signal(SIGHUP, cleanup);

    /* xcinit-only mode: just init the XC instance + report caps */
    if (!strcmp(mode, "xcinit")) {
        do_xc_init();
        if (pIs_SubWindowEanble)
            fprintf(stderr, "[pipprobe] Is_SubWindowEanble -> %d\n", pIs_SubWindowEanble());
        sleep(3);
        return 0;
    }

    /* normal modes need a live XC instance first */
    if (!do_xc_init()) {
        fprintf(stderr, "[pipprobe] XC init failed, aborting\n");
        return 1;
    }

    MS_WINDOW_TYPE win;
    memset(&win, 0, sizeof(win));
    win.x = (MS_U16)x;
    win.y = (MS_U16)y;
    win.width = (MS_U16)w;
    win.height = (MS_U16)h;

    if (pEnableSubWindow) {
        pEnableSubWindow(&win);
        g_sub_enabled = 1;
        fprintf(stderr, "[pipprobe] EnableSubWindow done, IsEnable=%d\n",
                pIs_SubWindowEanble ? pIs_SubWindowEanble() : -1);
    }
    usleep(100 * 1000);

    /* route STORAGE (MVOP) into the sub window */
    if (pSetInputSource) {
        pSetInputSource(INPUT_SOURCE_STORAGE, SCALER_WIN_SUB);
        fprintf(stderr, "[pipprobe] SetInputSource(STORAGE, SUB) done\n");
    }
    usleep(100 * 1000);

    if (!strcmp(mode, "black")) {
        if (pGenerateBlackVideo) { pGenerateBlackVideo(1, SCALER_WIN_SUB); fprintf(stderr, "[pipprobe] black video on SUB\n"); }
    } else if (!strcmp(mode, "mvop")) {
        /* no fill: whatever MVOP carries shows through */
        fprintf(stderr, "[pipprobe] mvop tap mode (no fill)\n");
    } else {
        /* color modes: try a few known color encodings */
        if (pSetDispWindowColor) {
            pSetDispWindowColor(0xE0, SCALER_WIN_SUB); /* guess: bright color */
            fprintf(stderr, "[pipprobe] disp window color 0xE0 on SUB\n");
        }
        if (pEnableWindow) {
            pEnableWindow(1, SCALER_WIN_SUB);
            fprintf(stderr, "[pipprobe] EnableWindow(SUB) done\n");
        }
    }

    for (int i = 0; i < hold; i++) {
        sleep(1);
        if (pIs_SubWindowEanble)
            fprintf(stderr, "[pipprobe] t=%d IsEnable=%d\n", i + 1, pIs_SubWindowEanble());
    }

    cleanup(0);
    return 0;
}
