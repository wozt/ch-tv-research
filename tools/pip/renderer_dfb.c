#include "pip.h"

#include <directfb.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>

static int dfb_result(DFBResult result, const char *operation)
{
    if (result == DFB_OK)
        return PIP_OK;
    fprintf(stderr, "pip[ERROR]: %s: %s\n", operation, DirectFBErrorString(result));
    return PIP_ERR_STATE;
}

int pip_renderer_open(struct pip_renderer *renderer, const struct pip_config *config)
{
    IDirectFB *dfb = NULL;
    IDirectFBDisplayLayer *layer = NULL;
    IDirectFBWindow *window = NULL;
    IDirectFBSurface *surface = NULL;
    DFBWindowDescription description;
    DFBResult result;
    int argc = 1;
    char argument[] = "pip";
    char *argv[] = { argument, NULL };
    char **arguments = argv;

    if (!renderer || !config)
        return PIP_ERR_ARGUMENT;
    memset(renderer, 0, sizeof(*renderer));
    result = DirectFBInit(&argc, &arguments);
    if (dfb_result(result, "DirectFBInit"))
        return PIP_ERR_STATE;
    result = DirectFBCreate(&dfb);
    if (dfb_result(result, "DirectFBCreate"))
        return PIP_ERR_STATE;
    result = dfb->GetDisplayLayer(dfb, DLID_PRIMARY, &layer);
    if (dfb_result(result, "GetDisplayLayer"))
        goto failed;
    result = layer->SetCooperativeLevel(layer, DLSCL_SHARED);
    if (dfb_result(result, "SetCooperativeLevel"))
        goto failed;

    memset(&description, 0, sizeof(description));
    description.flags = DWDESC_CAPS | DWDESC_WIDTH | DWDESC_HEIGHT |
                        DWDESC_PIXELFORMAT | DWDESC_POSX | DWDESC_POSY;
    description.caps = DWCAPS_NODECORATION | DWCAPS_NOFOCUS;
    if (config->opacity != 255)
        description.caps |= DWCAPS_ALPHACHANNEL;
    description.width = config->width;
    description.height = config->height;
    description.pixelformat = getenv("PIP_RGB565") ? DSPF_RGB16 : DSPF_ARGB;
    description.posx = config->x;
    description.posy = config->y;
    result = layer->CreateWindow(layer, &description, &window);
    if (dfb_result(result, "CreateWindow"))
        goto failed;
    result = window->SetOpacity(window, (uint8_t)config->opacity);
    if (dfb_result(result, "SetOpacity"))
        goto failed;
    result = window->RaiseToTop(window);
    if (dfb_result(result, "RaiseToTop"))
        goto failed;
    result = window->GetSurface(window, &surface);
    if (dfb_result(result, "GetSurface"))
        goto failed;

    renderer->directfb = dfb;
    renderer->layer = layer;
    renderer->window = window;
    renderer->surface = surface;
    renderer->width = config->width;
    renderer->height = config->height;
    pip_logf("INFO", "DirectFB diagnostic overlay created at %d,%d (%dx%d)",
             config->x, config->y, config->width, config->height);
    return PIP_OK;

failed:
    if (surface) surface->Release(surface);
    if (window) window->Release(window);
    if (layer) layer->Release(layer);
    if (dfb) dfb->Release(dfb);
    return PIP_ERR_STATE;
}

int pip_renderer_draw_wait(struct pip_renderer *renderer, unsigned seconds)
{
    IDirectFBSurface *surface;
    unsigned elapsed = 0;
    int width = 0;
    int height = 0;
    DFBResult result;

    if (!renderer || !renderer->surface)
        return PIP_ERR_STATE;
    surface = renderer->surface;
    result = surface->GetSize(surface, &width, &height);
    if (dfb_result(result, "GetSize"))
        return PIP_ERR_STATE;
    result = surface->SetColor(surface, 22, 38, 58, 210);
    if (dfb_result(result, "SetColor"))
        return PIP_ERR_STATE;
    result = surface->FillRectangle(surface, 0, 0, width, height);
    if (dfb_result(result, "FillRectangle"))
        return PIP_ERR_STATE;
    result = surface->SetColor(surface, 90, 190, 245, 255);
    if (dfb_result(result, "SetColor"))
        return PIP_ERR_STATE;
    result = surface->DrawRectangle(surface, 0, 0, width, height);
    if (dfb_result(result, "DrawRectangle"))
        return PIP_ERR_STATE;
    result = surface->Flip(surface, NULL, DSFLIP_WAITFORSYNC);
    if (dfb_result(result, "Flip"))
        return PIP_ERR_STATE;

    pip_log("INFO", "diagnostic overlay contains no video frame and owns no VDEC resource");
    while (!pip_stop_requested && (!seconds || elapsed < seconds)) {
        sleep(1);
        elapsed++;
    }
    return PIP_OK;
}

void pip_renderer_close(struct pip_renderer *renderer)
{
    IDirectFBSurface *surface;
    IDirectFBWindow *window;
    IDirectFBDisplayLayer *layer;
    IDirectFB *dfb;

    if (!renderer)
        return;
    pip_renderer_egl_close(renderer);
    surface = renderer->surface;
    window = renderer->window;
    layer = renderer->layer;
    dfb = renderer->directfb;
    memset(renderer, 0, sizeof(*renderer));
    if (window) {
        window->SetOpacity(window, 0);
        window->Destroy(window);
    }
    if (surface) surface->Release(surface);
    if (window) window->Release(window);
    if (layer) layer->Release(layer);
    if (dfb) dfb->Release(dfb);
}
