/* Private 1080p AVC experiment. Only linked into omx-fhd, never tvos.
   Direct-write pipeline: the vendor detiler override converts tiled YUV
   straight into the ARGB window back buffer with NEON CSC. No GE pass,
   no intermediate surface: ~20 MB/frame traffic instead of ~31 MB. */
#include <directfb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#pragma GCC target("fpu=neon")
#include <arm_neon.h>

#include "pip.h"

void csc_rows(uint8_t *dst, unsigned stride, const uint8_t *y, const uint8_t *uv,
              unsigned width, unsigned pitch, unsigned row0, unsigned row1);

enum { W = 1920, H = 1080, CODED = 1088 };
enum { ST_WRITE, ST_FULL };
static struct pip_renderer renderer;
static IDirectFBSurface *win_surface;
static uint8_t *win_pixels;
static int win_stride;
static int state = ST_WRITE;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static pthread_t render_thread;
static int render_run, render_started, render_error;
static unsigned shown;
static unsigned long long pack_us, wait_us, flip_us, lock_us;
static unsigned long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ULL + t.tv_nsec / 1000;
}
static int verify;
static unsigned geometry[6];
volatile sig_atomic_t pip_stop_requested;

/* Parallel CSC: three persistent workers each convert a horizontal band.
   Tile geometry requires band boundaries aligned to 32 rows. */
enum { NBAND = 3 };
static struct band {
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    const uint8_t *y, *uv;
    unsigned pitch, row0, row1;
    int go, done;
} bands[NBAND];
static int bands_started;

static void *band_loop(void *arg)
{
    struct band *b = arg;
    for (;;) {
        pthread_mutex_lock(&b->mutex);
        while (!b->go)
            pthread_cond_wait(&b->cond, &b->mutex);
        b->go = 0;
        pthread_mutex_unlock(&b->mutex);
        csc_rows(win_pixels, win_stride, b->y, b->uv, W, b->pitch, b->row0, b->row1);
        pthread_mutex_lock(&b->mutex);
        b->done = 1;
        pthread_cond_broadcast(&b->cond);
        pthread_mutex_unlock(&b->mutex);
    }
    return NULL;
}

static void bands_start(void)
{
    /* 1080 = 34 tile rows of 32: split 12+12+10 tiles = 384+384+312 rows */
    static const unsigned cuts[NBAND + 1] = {0, 384, 768, 1080};
    for (int i = 0; i < NBAND; i++) {
        struct band *b = bands + i;
        b->row0 = cuts[i];
        b->row1 = cuts[i + 1];
        pthread_mutex_init(&b->mutex, NULL);
        pthread_cond_init(&b->cond, NULL);
        if (!pthread_create(&b->thread, NULL, band_loop, b))
            bands_started++;
    }
}

/* Convert using all bands in parallel; the calling thread waits for all. */
static void csc_parallel(const uint8_t *y, const uint8_t *uv, unsigned pitch)
{
    for (int i = 0; i < NBAND; i++) {
        struct band *b = bands + i;
        pthread_mutex_lock(&b->mutex);
        b->y = y;
        b->uv = uv;
        b->pitch = pitch;
        b->done = 0;
        b->go = 1;
        pthread_cond_broadcast(&b->cond);
        pthread_mutex_unlock(&b->mutex);
    }
    for (int i = 0; i < NBAND; i++) {
        struct band *b = bands + i;
        pthread_mutex_lock(&b->mutex);
        while (!b->done)
            pthread_cond_wait(&b->cond, &b->mutex);
        pthread_mutex_unlock(&b->mutex);
    }
}

/* The vendor calls this with mapped, cached CPU pointers. Never retain an
   input pointer beyond the call. Converts directly into the window back
   buffer, waiting until the previous frame has been presented. */
void MsVdec_DetileYUV_Neon(uint8_t *dst, const uint8_t *y, const uint8_t *uv,
                           unsigned width, unsigned pitch, unsigned height,
                           unsigned offset, unsigned yv12)
{
    (void)dst;
    geometry[0] = width;
    geometry[1] = pitch;
    geometry[2] = height;
    geometry[3] = offset;
    geometry[4] = yv12;
    geometry[5] = 1;
    if (!y || !uv || width != W || height != CODED || pitch != W || offset || yv12)
        return;
    unsigned long long start = now_us();
    if (!verify) {
        pthread_mutex_lock(&mutex);
        while (state != ST_WRITE && !render_error)
            pthread_cond_wait(&cond, &mutex);
        pthread_mutex_unlock(&mutex);
        if (!win_pixels) return;
    }
    wait_us += now_us() - start;
    start = now_us();
    if (verify) {
        static uint8_t *copy;
        if (!copy) copy = malloc(W * H * 4);
        if (!copy) return;
        csc_rows(copy, W * 4, y, uv, W, pitch, 0, H);
        static int dumped;
        if (!dumped) {
            dumped = 1;
            FILE *f = fdopen(3, "wb");
            if (f) {
                fwrite(copy, 1, W * H * 4, f);
                fclose(f);
            }
        }
    } else {
        if (bands_started == NBAND)
            csc_parallel(y, uv, pitch);
        else
            csc_rows(win_pixels, win_stride, y, uv, W, pitch, 0, H);
    }
    pack_us += now_us() - start;
    if (!verify) {
        pthread_mutex_lock(&mutex);
        state = ST_FULL;
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&mutex);
    }
}

/* Render thread: unlock the written frame, flip, relock the new back
   buffer, mark it writable. Flip overlaps the next frame's CSC. */
static void *render_loop(void *arg)
{
    (void)arg;
    while (render_run) {
        pthread_mutex_lock(&mutex);
        while (render_run && state != ST_FULL)
            pthread_cond_wait(&cond, &mutex);
        int have = state == ST_FULL;
        pthread_mutex_unlock(&mutex);
        if (!have) break;
        if (win_surface->Unlock(win_surface)) { render_error = 1; break; }
        win_pixels = NULL;
        unsigned long long start = now_us();
        if (win_surface->Flip(win_surface, NULL, DSFLIP_NONE)) { render_error = 1; break; }
        flip_us += now_us() - start;
        start = now_us();
        void *p = NULL;
        if (win_surface->Lock(win_surface, DSLF_WRITE, &p, &win_stride) || !p) {
            render_error = 1;
            break;
        }
        win_pixels = p;
        lock_us += now_us() - start;
        pthread_mutex_lock(&mutex);
        state = ST_WRITE;
        shown++;
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&mutex);
    }
    pthread_mutex_lock(&mutex);
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&mutex);
    return NULL;
}

static int dfb_check(DFBResult r, const char *what)
{
    if (r == DFB_OK) return 0;
    fprintf(stderr, "GE %s: %s\n", what, DirectFBErrorString(r));
    return -1;
}

/* DLID1 is the 60 Hz hardware overlay path. */
int ge_open(int check)
{
    IDirectFB *dfb;
    IDirectFBDisplayLayer *layer;
    IDirectFBWindow *window;
    verify = check;
    if (verify) return 0;
    int argc = 0;
    char **argv = NULL;
    if (dfb_check(DirectFBInit(&argc, &argv), "DirectFBInit") ||
        dfb_check(DirectFBCreate(&dfb), "DirectFBCreate") ||
        dfb_check(dfb->GetDisplayLayer(dfb, 1, &layer), "GetDisplayLayer1"))
        return -1;
    layer->SetCooperativeLevel(layer, DLSCL_ADMINISTRATIVE);
    DFBDisplayLayerConfig lc;
    if (layer->GetConfiguration(layer, &lc) == DFB_OK &&
        (lc.width != W || lc.height != H)) {
        lc.flags = DLCONF_WIDTH | DLCONF_HEIGHT;
        lc.width = W;
        lc.height = H;
        DFBDisplayLayerConfigFlags failed = 0;
        if (layer->TestConfiguration(layer, &lc, &failed) == DFB_OK)
            layer->SetConfiguration(layer, &lc);
    }
    layer->SetCooperativeLevel(layer, DLSCL_SHARED);
    DFBWindowDescription desc = {
        .flags = DWDESC_CAPS | DWDESC_WIDTH | DWDESC_HEIGHT | DWDESC_PIXELFORMAT |
                 DWDESC_POSX | DWDESC_POSY,
        .caps = DWCAPS_ALPHACHANNEL | DWCAPS_NODECORATION | DWCAPS_NOFOCUS |
                DWCAPS_DOUBLEBUFFER,
        .width = W, .height = H, .pixelformat = DSPF_ARGB, .posx = 0, .posy = 0
    };
    if (dfb_check(layer->CreateWindow(layer, &desc, &window), "CreateWindow"))
        return -1;
    window->SetOpacity(window, getenv("GEOPA") ? atoi(getenv("GEOPA")) : 178);
    if (dfb_check(window->GetSurface(window, &win_surface), "GetSurface"))
        return -1;
    void *p = NULL;
    if (dfb_check(win_surface->Lock(win_surface, DSLF_WRITE, &p, &win_stride), "Lock"))
        return -1;
    win_pixels = p;
    renderer.directfb = dfb;
    renderer.layer = layer;
    renderer.window = window;
    renderer.surface = win_surface;
    bands_start();
    render_run = 1;
    if (!pthread_create(&render_thread, NULL, render_loop, NULL))
        render_started = 1;
    return render_started ? 0 : -1;
}

int ge_register(unsigned index, void *output)
{
    (void)index;
    return output ? 0 : -1;
}

/* The frame is already converted by the time the fill loop runs; nothing
   to do here but count ordering correctness. */
int ge_show(void *output)
{
    (void)output;
    if (verify) shown++;
    return 0;
}

void ge_close(void)
{
    if (render_started) {
        render_run = 0;
        pthread_mutex_lock(&mutex);
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&mutex);
        pthread_join(render_thread, NULL);
    }
    if (!verify) {
        if (win_surface) {
            if (win_pixels) win_surface->Unlock(win_surface);
            win_surface->Release(win_surface);
        }
        IDirectFBWindow *w = renderer.window;
        IDirectFBDisplayLayer *l = renderer.layer;
        IDirectFB *d = renderer.directfb;
        if (w) { w->Destroy(w); w->Release(w); }
        if (l) l->Release(l);
        if (d) d->Release(d);
    }
    fprintf(stderr, "GE pack=%llu wait=%llu flip=%llu lock=%llu us\n",
            pack_us, wait_us, flip_us, lock_us);
    fprintf(stderr, "GE frames=%u verify=%d geometry=%u,%u,%u,%u,%u called=%u\n",
            shown, verify, geometry[0], geometry[1], geometry[2], geometry[3], geometry[4], geometry[5]);
}
