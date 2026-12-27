/* Layer-direct surface flip bench: bypass the window manager entirely.
   Measures whether hardware scanout blending is cheaper than WM compositing. */
#include <directfb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    IDirectFBSurface *surf = NULL;
    void *pixels = NULL;
    int pitch = 0;
    int rc = 1;
    CHECK(DirectFBInit(&argc, &argv));
    CHECK(DirectFBCreate(&dfb));
    CHECK(dfb->GetDisplayLayer(dfb, 1, &layer));
    CHECK(layer->SetCooperativeLevel(layer, DLSCL_ADMINISTRATIVE));
    DFBDisplayLayerConfig lc;
    if (layer->GetConfiguration(layer, &lc) == DFB_OK &&
        (lc.width != 1920 || lc.height != 1080)) {
        lc.flags = DLCONF_WIDTH | DLCONF_HEIGHT;
        lc.width = 1920;
        lc.height = 1080;
        DFBDisplayLayerConfigFlags failed = 0;
        if (layer->TestConfiguration(layer, &lc, &failed) == DFB_OK)
            layer->SetConfiguration(layer, &lc);
    }
    /* layer surface: direct scanout buffer, no window manager */
    if (layer->GetSurface(layer, &surf) != DFB_OK) {
        fprintf(stderr, "layer GetSurface failed (no direct surface)\n");
        goto done;
    }
    DFBSurfaceDescription sd;
    if (surf->GetSize(surf, &sd.width, &sd.height) == DFB_OK)
        fprintf(stderr, "layer surface %dx%d\n", sd.width, sd.height);
    for (int opa = 0; opa < 2; opa++) {
        int opacity = opa ? 178 : 255;
        layer->SetOpacity(layer, opacity);
        CHECK(surf->Lock(surf, DSLF_WRITE, &pixels, &pitch));
        /* write full frame changing content */
        for (int y = 0; y < 1080; y++) {
            unsigned *row = (unsigned *)((char *)pixels + y * pitch);
            for (int x = 0; x < 1920; x++)
                row[x] = 0xff000000 | ((x + y) & 0xff) << 8;
        }
        surf->Unlock(surf);
        surf->Flip(surf, NULL, DSFLIP_NONE);
        double start = seconds();
        int n = 0;
        while (seconds() - start < 3.0) {
            CHECK(surf->Lock(surf, DSLF_WRITE, &pixels, &pitch));
            unsigned *row = pixels;
            for (int x = 0; x < 1920; x++) row[x] = 0xff000000 | (n << 8);
            surf->Unlock(surf);
            surf->Flip(surf, NULL, DSFLIP_NONE);
            n++;
        }
        fprintf(stderr, "layer-direct opacity=%d write+flip fps=%.2f\n",
                opacity, n / (seconds() - start));
    }
    /* pure flip without rewriting */
    layer->SetOpacity(layer, 178);
    double start = seconds();
    int n = 0;
    while (seconds() - start < 3.0) {
        surf->Flip(surf, NULL, DSFLIP_NONE);
        n++;
    }
    fprintf(stderr, "layer-direct opacity=178 flip-only fps=%.2f\n", n / (seconds() - start));
    rc = 0;
done:
    if (surf) surf->Release(surf);
    if (layer) layer->Release(layer);
    if (dfb) dfb->Release(dfb);
    return rc;
}
