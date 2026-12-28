/* lhide: emergency layer cleanup. Clears the DL1 layer surface (black
   frame + flip) and drops opacity to 0 so a crashed/killed player does
   not leave a frozen scanout image. Run after any omx-fhd/lbench exit. */
#include <directfb.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    IDirectFB *dfb = NULL;
    IDirectFBDisplayLayer *layer = NULL;
    IDirectFBSurface *surf = NULL;
    void *pixels = NULL;
    int pitch = 0;

    if (DirectFBInit(&argc, &argv) != DFB_OK) { fprintf(stderr, "init fail\n"); return 1; }
    if (DirectFBCreate(&dfb) != DFB_OK) { fprintf(stderr, "create fail\n"); return 1; }
    if (dfb->GetDisplayLayer(dfb, 1, &layer) != DFB_OK) { fprintf(stderr, "layer fail\n"); return 1; }
    if (layer->SetCooperativeLevel(layer, DLSCL_ADMINISTRATIVE) != DFB_OK)
        fprintf(stderr, "coop warn\n");
    layer->SetOpacity(layer, 0);
    if (layer->GetSurface(layer, &surf) == DFB_OK && surf) {
        if (surf->Lock(surf, DSLF_WRITE, &pixels, &pitch) == DFB_OK && pixels) {
            memset(pixels, 0, (size_t)pitch * 1080);
            surf->Unlock(surf);
        }
        surf->Flip(surf, NULL, DSFLIP_NONE);
        surf->Release(surf);
    } else {
        fprintf(stderr, "no layer surface\n");
    }
    layer->Release(layer);
    dfb->Release(dfb);
    fprintf(stderr, "lhide done\n");
    return 0;
}
