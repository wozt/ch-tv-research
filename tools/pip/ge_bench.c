/* Measure MStar GE conversion and window composition without VDEC or EGL. */
#include <directfb.h>
#include <stdio.h>
#include <time.h>

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

#define CHECK(call) do { DFBResult r = (call); if (r != DFB_OK) { \
    fprintf(stderr, "%s: %s\n", #call, DirectFBErrorString(r)); goto done; } } while (0)

int main(int argc, char **argv)
{
    IDirectFB *dfb = NULL;
    IDirectFBDisplayLayer *layer = NULL;
    IDirectFBWindow *window = NULL;
    IDirectFBSurface *dst = NULL, *src = NULL;
    DFBWindowDescription win = {
        .flags = DWDESC_CAPS | DWDESC_WIDTH | DWDESC_HEIGHT | DWDESC_PIXELFORMAT,
        .caps = DWCAPS_NODECORATION | DWCAPS_NOFOCUS,
        .width = 1920, .height = 1080, .pixelformat = DSPF_ARGB
    };
    DFBSurfaceDescription desc = {
        .flags = DSDESC_CAPS | DSDESC_WIDTH | DSDESC_HEIGHT | DSDESC_PIXELFORMAT,
        .caps = DSCAPS_VIDEOONLY, .width = 1920, .height = 1080
    };
    const struct { const char *name; DFBSurfacePixelFormat fmt; } tests[] = {
        {"I420", DSPF_I420}, {"NV12", DSPF_NV12}, {"YUY2", DSPF_YUY2}, {"ARGB", DSPF_ARGB}
    };
    int rc = 1;
    CHECK(DirectFBInit(&argc, &argv));
    CHECK(DirectFBCreate(&dfb));
    CHECK(dfb->GetDisplayLayer(dfb, DLID_PRIMARY, &layer));
    CHECK(layer->SetCooperativeLevel(layer, DLSCL_SHARED));
    CHECK(layer->CreateWindow(layer, &win, &window));
    CHECK(window->GetSurface(window, &dst));
    for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        DFBAccelerationMask mask = 0;
        desc.pixelformat = tests[i].fmt;
        if (dfb->CreateSurface(dfb, &desc, &src) != DFB_OK) {
            fprintf(stderr, "GE %s unavailable\n", tests[i].name);
            continue;
        }
        CHECK(dst->GetAccelerationMask(dst, src, &mask));
        fprintf(stderr, "GE %s accelerated=%d\n", tests[i].name, !!(mask & DFXL_BLIT));
        if (mask & DFXL_BLIT) {
            CHECK(src->Clear(src, 24, 60, 88, 255));
            CHECK(dst->Blit(dst, src, NULL, 0, 0));
            CHECK(window->SetOpacity(window, 255));
            CHECK(dfb->WaitIdle(dfb));
            for (int flip = 0; flip <= 1; flip++) {
                double start = seconds();
                for (int n = 0; n < 90; n++) {
                    CHECK(dst->Blit(dst, src, NULL, 0, 0));
                    if (flip) CHECK(dst->Flip(dst, NULL, DSFLIP_NONE));
                }
                CHECK(dfb->WaitIdle(dfb));
                fprintf(stderr, "GE %s flip=%d fps=%.2f\n", tests[i].name, flip, 90 / (seconds() - start));
            }
        }
        src->Release(src);
        src = NULL;
    }
    rc = 0;
done:
    if (src) src->Release(src);
    if (dst) dst->Release(dst);
    if (window) {
        window->Destroy(window);
        window->Release(window);
    }
    if (layer) layer->Release(layer);
    if (dfb) dfb->Release(dfb);
    return rc;
}
