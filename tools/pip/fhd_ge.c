/* Private 1080p AVC experiment. Only linked into omx-fhd, never tvos.
   Direct-write pipeline: the vendor detiler override converts tiled YUV
   straight into the ARGB window back buffer with NEON CSC. No GE pass,
   no intermediate surface: ~20 MB/frame traffic instead of ~31 MB. */
#include <directfb.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#pragma GCC target("fpu=neon")
#include <arm_neon.h>

#include "pip.h"

void csc_rows(uint8_t *dst, unsigned stride, const uint8_t *y, const uint8_t *uv,
              unsigned width, unsigned pitch, unsigned row0, unsigned row1);
extern unsigned char g_csc_alpha;
static int ge_open_real(int check);
static int ge_lazy_done, ge_lazy_failed;

enum { W = 1920, H = 1080, CODED = 1088 };

static void crumb(const char *s)
{
    write(2, s, strlen(s));
}

/* Frame-critical threads run under SCHED_FIFO by default: without it the
   display pipeline misses ~8 vsyncs per 30 s clip under normal TV load.
   Set GE_NORT=1 to opt out. */
static int rt_on = -1;
static void rt_me(void)
{
    if (rt_on < 0) rt_on = getenv("GE_NORT") == NULL;
    if (!rt_on) return;
    struct sched_param sp;
    sp.sched_priority = 50;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

enum { ST_WRITE, ST_FULL };
static struct pip_renderer renderer;
static IDirectFBSurface *win_surface;
static uint8_t *win_pixels;
static int win_stride;
static int surf_w, surf_h;
static int state = ST_WRITE;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static pthread_t render_thread;
static int render_run, render_started, render_error;
static unsigned shown;
static unsigned long long pack_us, wait_us, flip_us, lock_us, hand_us, full_us;
static unsigned long long flip_first_us, flip_last_us, flip_gap_max, flip_gaps20;
static unsigned long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ULL + t.tv_nsec / 1000;
}
static int verify;
static unsigned geometry[6];
static unsigned flip_flags = DSFLIP_NONE;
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
    rt_me();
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
    rt_me();
    if (!ge_lazy_done && !ge_lazy_failed) {
        ge_lazy_done = 1;
        crumb("[dt] lazy ge_open\n");
        if (ge_open_real(verify)) {
            ge_lazy_failed = 1;
            crumb("[dt] lazy ge_open FAILED\n");
        }
    }
    geometry[0] = width;
    geometry[1] = pitch;
    geometry[2] = height;
    geometry[3] = offset;
    geometry[4] = yv12;
    geometry[5] = 1;
    if (!y || !uv || width != W || height != CODED || pitch != W || offset || yv12) {
        if (geometry[5] == 1) crumb("[dt] geometry mismatch\n");
        return;
    }
    if (geometry[5] == 1) crumb("[dt] first call enter\n");
    unsigned long long start = now_us();
    unsigned long long t_wait = 0;
    if (!verify) {
        pthread_mutex_lock(&mutex);
        while (state != ST_WRITE && !render_error)
            pthread_cond_wait(&cond, &mutex);
        pthread_mutex_unlock(&mutex);
        t_wait = now_us();
        if (!win_surface || render_error) return;
        /* The devmem surface mapping is only valid while locked: lock fresh
           every frame, convert, unlock, then let the render thread flip. */
        void *p = NULL;
        int pitch = 0;
        if (win_surface->Lock(win_surface, DSLF_WRITE, &p, &pitch) != DFB_OK ||
            !p || (unsigned)pitch < W * 4 || (unsigned)surf_h < H) {
            crumb("[dt] lock FAIL\n");
            render_error = 1;
            return;
        }
        win_pixels = p;
        win_stride = pitch;
        lock_us += now_us() - t_wait;
        wait_us += t_wait - start;
    }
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
    if (geometry[5] == 1) crumb("[dt] first csc done\n");
    if (!verify) {
        win_surface->Unlock(win_surface);
        win_pixels = NULL;
        pthread_mutex_lock(&mutex);
        state = ST_FULL;
        full_us = now_us();
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&mutex);
    }
}

/* Render thread: unlock the written frame, flip, relock the new back
   buffer, mark it writable. Flip overlaps the next frame's CSC. */
static void *render_loop(void *arg)
{
    (void)arg;
    rt_me();
    while (render_run) {
        pthread_mutex_lock(&mutex);
        while (render_run && state != ST_FULL)
            pthread_cond_wait(&cond, &mutex);
        int have = state == ST_FULL;
        pthread_mutex_unlock(&mutex);
        if (!have) break;
        unsigned long long start = now_us();
        hand_us += start - full_us;
        if (win_surface->Flip(win_surface, NULL, (DFBSurfaceFlipFlags)flip_flags)) { crumb("[rt] flip FAIL\n"); render_error = 1; break; }
        if (shown == 0) crumb("[rt] first flip done\n");
        flip_us += now_us() - start;
        {
            unsigned long long ft = now_us();
            if (!flip_first_us) flip_first_us = ft;
            else {
                unsigned long long g = ft - flip_last_us;
                if (g > flip_gap_max) flip_gap_max = g;
                if (g > 20000) flip_gaps20++;
            }
            flip_last_us = ft;
        }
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

/* DLID1 is the 60 Hz hardware overlay path. Layer-direct surface: no
   window manager compositing, alpha blending happens in hardware at
   scanout. Measured 59.96 fps write+flip at opacity 178. */
static int orig_w, orig_h;

int ge_open(int check)
{
    (void)check;
    return 0;  /* deferred: real init happens on the first decoded frame,
                  after the vendor OMX init has fully completed */
}


static int ge_open_real(int check)
{
    IDirectFB *dfb;
    IDirectFBDisplayLayer *layer;
    verify = check;
    if (verify) return 0;
    int argc = 0;
    char **argv = NULL;
    if (dfb_check(DirectFBInit(&argc, &argv), "DirectFBInit") ||
        dfb_check(DirectFBCreate(&dfb), "DirectFBCreate") ||
        dfb_check(dfb->GetDisplayLayer(dfb, 1, &layer), "GetDisplayLayer1"))
        return -1;
    layer->SetCooperativeLevel(layer, DLSCL_ADMINISTRATIVE);
    if (!getenv("GE_SKIP_RESIZE")) {
        DFBDisplayLayerConfig lc;
        if (layer->GetConfiguration(layer, &lc) == DFB_OK) {
            orig_w = lc.width;
            orig_h = lc.height;
            if (lc.width != W || lc.height != H) {
                lc.flags = DLCONF_WIDTH | DLCONF_HEIGHT;
                lc.width = W;
                lc.height = H;
                DFBDisplayLayerConfigFlags failed = 0;
                if (layer->TestConfiguration(layer, &lc, &failed) == DFB_OK)
                    layer->SetConfiguration(layer, &lc);
            }
        }
    }
    const char *ff = getenv("GEFLIP");
    if (ff && !strcmp(ff, "onsync")) flip_flags = DSFLIP_ONSYNC;
    else if (ff && !strcmp(ff, "wait")) flip_flags = DSFLIP_WAIT;
    else if (ff && !strcmp(ff, "waitforsync")) flip_flags = DSFLIP_WAITFORSYNC;
    if (!getenv("GE_SKIP_OPA")) {
        int opa = getenv("GEOPA") ? atoi(getenv("GEOPA")) : 255;
        DFBResult orc = layer->SetOpacity(layer, (u8)opa);
        crumb("[ge] SetOpacity -> ");
        crumb(DirectFBErrorString(orc));
        crumb("\n");
        /* Re-apply once the surface exists: some drivers only latch alpha
           at region-realize time. */
    }
    /* The scanout ignores the layer-global opacity on this path; the
       hardware blend uses the per-pixel alpha written by the CSC. Default
       178 (~70% opaque); GEPIX_A overrides, GEOPA=0/GE_SKIP_OPA unused. */
    g_csc_alpha = (unsigned char)(getenv("GEPIX_A") ? atoi(getenv("GEPIX_A")) : 178);
    if (getenv("GE_DROP_SHARED"))
        layer->SetCooperativeLevel(layer, DLSCL_SHARED);
    if (getenv("GE_SKIP_SURFACE")) {
        crumb("[ge] surface skipped\n");
        return 0;
    }
    crumb("[ge] before GetSurface\n");
    if (dfb_check(layer->GetSurface(layer, &win_surface), "layer GetSurface"))
        return -1;
    crumb("[ge] GetSurface ok\n");
    if (!getenv("GE_SKIP_OPA")) {
        int opa = getenv("GEOPA") ? atoi(getenv("GEOPA")) : 255;
        DFBResult orc = layer->SetOpacity(layer, (u8)opa);
        crumb("[ge] SetOpacity2 -> ");
        crumb(DirectFBErrorString(orc));
        crumb("\n");
    }
    {
        DFBSurfaceCapabilities caps;
        if (win_surface->GetCapabilities(win_surface, &caps) == DFB_OK)
            fprintf(stderr, "GE caps=0x%08x\n", (unsigned)caps);
    }
    if (win_surface->GetSize(win_surface, &surf_w, &surf_h) != DFB_OK)
        surf_w = surf_h = 0;
    crumb("[ge] surface size ok\n");
    void *p = NULL;
    if (dfb_check(win_surface->Lock(win_surface, DSLF_WRITE, &p, &win_stride), "Lock"))
        return -1;
    win_pixels = p;
    win_surface->Unlock(win_surface);
    win_pixels = NULL;
    crumb("[ge] initial lock+unlock ok\n");
    if (surf_w < W || surf_h < H || win_stride < (int)(W * 4)) {
        crumb("[ge] surface too small\n");
        return -1;
    }
    renderer.directfb = dfb;
    renderer.layer = layer;
    renderer.window = NULL;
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
        IDirectFBDisplayLayer *l = renderer.layer;
        IDirectFB *d = renderer.directfb;
        if (win_surface) {
            /* Leave a fully transparent black frame scanout-visible, then
               drop the layer opacity before releasing: the hardware keeps
               scanning this buffer after process death, so it must be
               invisible and black. Lock fresh: the mapping is only valid
               while locked. */
            void *p = NULL;
            int pitch = 0;
            if (win_surface->Lock(win_surface, DSLF_WRITE, &p, &pitch) == DFB_OK && p) {
                memset(p, 0, (size_t)pitch * (surf_h > 0 ? surf_h : H));
                win_surface->Unlock(win_surface);
                win_surface->Flip(win_surface, NULL, (DFBSurfaceFlipFlags)flip_flags);
            }
            win_surface->Release(win_surface);
        }
        if (l) {
            l->SetOpacity(l, 0);
            DFBDisplayLayerConfig lc;
            if (orig_w && orig_h && (orig_w != W || orig_h != H) &&
                l->GetConfiguration(l, &lc) == DFB_OK) {
                lc.flags = DLCONF_WIDTH | DLCONF_HEIGHT;
                lc.width = orig_w;
                lc.height = orig_h;
                l->SetConfiguration(l, &lc);
            }
            l->Release(l);
        }
        if (d) d->Release(d);
    }
    fprintf(stderr, "GE pack=%llu wait=%llu flip=%llu lock=%llu hand=%llu us\n",
            pack_us, wait_us, flip_us, lock_us, hand_us);
    if (flip_first_us && flip_last_us > flip_first_us)
        fprintf(stderr, "GE flipspan=%llu frames=%u gaps20=%llu maxgap=%llu\n",
                flip_last_us - flip_first_us, shown, flip_gaps20, flip_gap_max);
    fprintf(stderr, "GE frames=%u verify=%d geometry=%u,%u,%u,%u,%u called=%u flip0=%llu\n",
            shown, verify, geometry[0], geometry[1], geometry[2], geometry[3], geometry[4], geometry[5], flip_first_us);
}
