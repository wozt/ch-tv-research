/* Probe: does the MStar GE convert YUY2 -> ARGB on Blit/StretchBlit,
   and does DSBLIT_BLEND_COLORALPHA produce a constant-alpha blend?
   Fills a YUY2 surface with 4 known color bands, blits into an ARGB
   window surface, flips, then reads back pixels for verification. */
#include <directfb.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

#define CHECK(call) do { DFBResult r = (call); if (r != DFB_OK) { \
    fprintf(stderr, "%s: %s\n", #call, DirectFBErrorString(r)); goto done; } } while (0)

/* limited-range BT.601-ish YUV triples for solid colors */
static const struct { const char *name; int y, u, v; } bands[] = {
    {"red  ",  81,  90, 240},
    {"green", 145,  54,  34},
    {"blue ",  41, 240, 110},
    {"gray ", 128, 128, 128},
};

static void fill_yuy2(IDirectFBSurface *s, int w, int h)
{
    void *p; int pitch;
    if (s->Lock(s, DSLF_WRITE, &p, &pitch) != DFB_OK) { fprintf(stderr, "src Lock fail\n"); return; }
    const int bpr = w * 2;
    for (int y = 0; y < h; y++) {
        uint8_t *row = (uint8_t *)p + y * pitch;
        const typeof(bands[0]) *b = &bands[y * 4 / h];
        for (int x = 0; x < w; x += 2) {
            row[x * 2 + 0] = (uint8_t)b->y;
            row[x * 2 + 1] = (uint8_t)b->u;
            row[x * 2 + 2] = (uint8_t)b->y;
            row[x * 2 + 3] = (uint8_t)b->v;
        }
    }
    s->Unlock(s);
    (void)bpr;
}

static void readback(IDirectFBSurface *s, int x0, int y0, int w, int h)
{
    void *p; int pitch;
    if (s->Lock(s, DSLF_READ, &p, &pitch) != DFB_OK) {
        fprintf(stderr, "dst Lock fail (video-only?) - visual check needed\n");
        return;
    }
    for (int i = 0; i < 4; i++) {
        int y = y0 + h * (2 * i + 1) / 8;
        int x = x0 + w / 2;
        uint8_t *px = (uint8_t *)p + y * pitch + x * 4;
        /* ARGB32 little-endian memory order: B G R A */
        printf("%-5s @(%d,%d): B=%3d G=%3d R=%3d A=%3d\n",
               bands[i].name, x, y, px[0], px[1], px[2], px[3]);
    }
    s->Unlock(s);
}

int main(int argc, char **argv)
{
    IDirectFB *dfb = NULL;
    IDirectFBDisplayLayer *layer = NULL;
    IDirectFBWindow *window = NULL;
    IDirectFBSurface *dst = NULL, *src = NULL, *dst2 = NULL;
    DFBWindowDescription win = {
        .flags = DWDESC_CAPS | DWDESC_WIDTH | DWDESC_HEIGHT | DWDESC_PIXELFORMAT,
        .caps = DWCAPS_NODECORATION | DWCAPS_NOFOCUS,
        .width = 1920, .height = 1080, .pixelformat = DSPF_ARGB
    };
    DFBSurfaceDescription desc = {
        .flags = DSDESC_CAPS | DSDESC_WIDTH | DSDESC_HEIGHT | DSDESC_PIXELFORMAT,
        .caps = DSCAPS_VIDEOONLY, .width = 800, .height = 450,
        .pixelformat = DSPF_YUY2
    };
    int alpha = argc > 1 ? atoi(argv[1]) : 128;
    int rc = 1;
    CHECK(DirectFBInit(&argc, &argv));
    CHECK(DirectFBCreate(&dfb));
    CHECK(dfb->GetDisplayLayer(dfb, DLID_PRIMARY, &layer));
    CHECK(layer->SetCooperativeLevel(layer, DLSCL_SHARED));
    CHECK(layer->CreateWindow(layer, &win, &window));
    CHECK(window->GetSurface(window, &dst));
    CHECK(dfb->CreateSurface(dfb, &desc, &src));
    fill_yuy2(src, 800, 450);

    DFBAccelerationMask mask = 0;
    CHECK(dst->GetAccelerationMask(dst, src, &mask));
    fprintf(stderr, "YUY2->ARGB blit accel mask=0x%x (BLIT=%d STRETCH=%d)\n",
            mask, !!(mask & DFXL_BLIT), !!(mask & DFXL_STRETCHBLIT));

    /* test 1: 1:1 blit with constant-alpha blend at (100,100) */
    CHECK(dst->SetColor(dst, 0, 0, 0, (u8)alpha));
    CHECK(dst->SetBlittingFlags(dst, DSBLIT_BLEND_COLORALPHA));
    CHECK(dst->Blit(dst, src, NULL, 100, 100));
    CHECK(dst->SetBlittingFlags(dst, DSBLIT_NOFX));
    /* test 2: stretched blit 800x450 -> 1600x900 at (1000,50), no blend */
    {
        DFBRectangle sr = { 0, 0, 800, 450 };
        DFBRectangle dr = { 1000, 50, 1600, 900 };
        CHECK(dst->StretchBlit(dst, src, &sr, &dr));
    }
    CHECK(window->SetOpacity(window, 255));
    CHECK(dfb->WaitIdle(dfb));
    CHECK(dst->Flip(dst, NULL, DSFLIP_NONE));
    CHECK(dfb->WaitIdle(dfb));

    printf("== blit region (100,100) alpha=%d ==\n", alpha);
    readback(dst, 100, 100, 800, 450);
    printf("== stretchblit region (1000,50) 1600x900 ==\n");
    readback(dst, 1000, 50, 1600, 900);
    rc = 0;
done:
    /* Release everything acquired: surfaces, window (hidden first so
       no test frame stays scanout-visible), layer, dfb. */
    if (dst) dst->Release(dst);
    if (src) src->Release(src);
    if (dst2) dst2->Release(dst2);
    if (window) {
        window->SetOpacity(window, 0);
        window->Destroy(window);
        window->Release(window);
    }
    if (layer) layer->Release(layer);
    if (dfb) dfb->Release(dfb);
    return rc;
}
