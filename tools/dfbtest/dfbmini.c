/* dfbmini - minimal DirectFB fullscreen fill test for CHiQ U43H7L.
 * Init -> SetVideoMode -> primary surface -> solid color -> Flip -> hold.
 * Args: [width height] [r g b] [seconds]   (defaults: native-ish 1920x1080 red 8s)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <directfb.h>

/* Try to init the XC (display controller) instance before DirectFB.
 * Stock chicken calls MApi_XC_Init_U2 with panel info at boot; without
 * it libapiXC getters fail with "No instance existed". */
static void xc_preinit(void)
{
    void *h = dlopen("/mslib/utopia/libapiXC.so", RTLD_NOW | RTLD_GLOBAL);
    if (!h) { fprintf(stderr, "xc: dlopen %s\n", dlerror()); return; }
    int (*init)(void *, void *) = dlsym(h, "MApi_XC_Init");
    int (*initu2)(void *, void *) = dlsym(h, "MApi_XC_Init_U2");
    if (initu2) { int r = initu2(NULL, NULL); fprintf(stderr, "xc: Init_U2(NULL,NULL)=%d\n", r); }
    else if (init) { int r = init(NULL, NULL); fprintf(stderr, "xc: Init(NULL,NULL)=%d\n", r); }
    else fprintf(stderr, "xc: no init symbol\n");
}

static void die(const char *what, DFBResult r)
{
    fprintf(stderr, "%s: %s\n", what, DirectFBErrorString(r));
}

int main(int argc, char **argv)
{
    int w = 1920, h = 1080, secs = 8;
    u8 cr = 255, cg = 0, cb = 0;
    if (argc >= 3) { w = atoi(argv[1]); h = atoi(argv[2]); }
    if (argc >= 6) { cr = atoi(argv[3]); cg = atoi(argv[4]); cb = atoi(argv[5]); }
    if (argc >= 7) { secs = atoi(argv[6]); }

    /* Inject DirectFB options to disable the crashing mstar input driver */
    static char *dfbargs[] = {
        "dfbmini",
        "--dfb:mst_new_mstar_linux_input=false",
        "--dfb:mst_PTK_customized_input_driver_enable=false",
        "--dfb:mst_load_all_input_modules=false",
        NULL
    };
    if (getenv("DFB_ARGS")) {
        /* keep user args */
    } else {
        argc = 4; argv = dfbargs;
    }

    DFBResult ret;
    IDirectFB *dfb = NULL;
    IDirectFBSurface *surf = NULL;

    if (getenv("XC_PREINIT")) xc_preinit();
    ret = DirectFBInit(&argc, &argv);
    if (ret) { die("DirectFBInit", ret); return 1; }
    ret = DirectFBCreate(&dfb);
    if (ret) { die("DirectFBCreate", ret); return 1; }
    printf("dfb ok\n"); fflush(stdout);

    ret = dfb->SetVideoMode(dfb, w, h, 32);
    printf("SetVideoMode(%dx%d@32): %s\n", w, h, DirectFBErrorString(ret));
    fflush(stdout);

    DFBSurfaceDescription desc;
    memset(&desc, 0, sizeof(desc));
    desc.flags = DSDESC_CAPS | DSDESC_WIDTH | DSDESC_HEIGHT | DSDESC_PIXELFORMAT;
    desc.caps = DSCAPS_PRIMARY;
    desc.width = w;
    desc.height = h;
    desc.pixelformat = DSPF_RGB32;

    ret = dfb->CreateSurface(dfb, &desc, &surf);
    if (ret) { die("CreateSurface", ret); goto out; }
    printf("surface ok\n"); fflush(stdout);

    ret = surf->SetColor(surf, cr, cg, cb, 255);
    ret = surf->FillRectangle(surf, 0, 0, w, h);
    printf("fill: %s\n", DirectFBErrorString(ret)); fflush(stdout);

    ret = surf->Flip(surf, NULL, DSFLIP_WAITFORSYNC);
    printf("flip: %s\n", DirectFBErrorString(ret)); fflush(stdout);

    for (int i = 0; i < secs; i++) { sleep(1); }

out:
    if (surf) surf->Release(surf);
    if (dfb) dfb->Release(dfb);
    return 0;
}
