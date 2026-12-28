/* Private 1080p AVC experiment. Only linked into omx-fhd, never tvos.
   Direct-write pipeline: the vendor detiler override converts tiled YUV
   straight into the ARGB window back buffer with NEON CSC. No GE pass,
   no intermediate surface: ~20 MB/frame traffic instead of ~31 MB. */
#include <directfb.h>
#include <pthread.h>
#include <arm_neon.h>
extern int pthread_setname_np(pthread_t, const char *);
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

#include <arm_neon.h>

#include "pip.h"

void csc_rows(uint8_t *dst, unsigned stride, const uint8_t *y, const uint8_t *uv,
              unsigned width, unsigned pitch, unsigned row0, unsigned row1);
void detile_i420_rows(const uint8_t *yl, const uint8_t *uvl, unsigned pitch,
                      unsigned vw, unsigned vh, uint8_t *y, uint8_t *uv,
                      unsigned py0, unsigned py1);
void scale_rows(const uint8_t *sy, const uint8_t *suv, unsigned sw, unsigned sh,
                uint8_t *dy, uint8_t *duv, unsigned dw, unsigned dh,
                unsigned row0, unsigned row1);
void scale_prep(unsigned sw, unsigned sh, unsigned dw, unsigned dh);
void scale_rows_tiled(const uint8_t *yl, const uint8_t *uvl, unsigned pitch,
                      unsigned sw, unsigned sh,
                      uint8_t *dy, uint8_t *duv, unsigned dw, unsigned dh,
                      unsigned row0, unsigned row1);
void scale_rows_neon(const uint8_t *sy, const uint8_t *suv,
                     unsigned sw, unsigned sh,
                     uint8_t *dy, uint8_t *duv, unsigned dw, unsigned dh,
                     unsigned row0, unsigned row1);
void scale_rows_nn(const uint8_t *sy, const uint8_t *suv,
                   unsigned sw, unsigned sh,
                   uint8_t *dy, uint8_t *duv, unsigned dw, unsigned dh,
                   unsigned row0, unsigned row1);
int scale_prep_nn_ok(void);
void csc_rows_lin(uint8_t *dst0, uint8_t *dst1,
                  const uint8_t *y0, const uint8_t *y1, const uint8_t *uv,
                  unsigned width);
extern unsigned char g_csc_alpha;
static int ge_open_real(void);
static void border_clear_once(void *p, int pitch);
static int flip_and_stats(void);
static int ge_lazy_done, ge_lazy_failed;

enum { W = 1920, H = 1080, CODED = 1088 };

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

/* General-geometry rendering: the decoded frame is detiled to linear
   planes, bilinear-scaled into a destination box and CSC'd to ARGB. The
   box lives inside the fullscreen layer surface; pixels outside it keep
   alpha 0 so the HDMI background shows through (per-pixel blend). */
static int box_x, box_y, box_w, box_h;          /* GE_BOX=x,y,w,h */
static unsigned vis_w = W, vis_h = H;           /* GE_SRCW/GE_SRCH visible src */
static int general_mode;                        /* resolved per frame */
static uint8_t *det_y, *det_uv;                 /* detiled visible planes */
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static pthread_t render_thread;
static int render_run, render_started, render_error;
static unsigned shown;
static unsigned long long flip_first_us, flip_last_us, flip_gap_max, flip_gaps20;
static unsigned long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ULL + t.tv_nsec / 1000;
}
static unsigned flip_flags = DSFLIP_NONE;
volatile sig_atomic_t pip_stop_requested;

/* Parallel CSC: three persistent workers each convert a horizontal band.
   Tile geometry requires band boundaries aligned to 32 rows. */
enum { NBAND = 4 };
static struct band {
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    const uint8_t *y, *uv;
    unsigned pitch, row0, row1;
    int go, done, idx;
    uint8_t *win;   /* per-band scale window: 2 luma rows + 1 chroma row */
} bands[NBAND];
static int bands_started;
/* rd_* is the per-frame render destination inside the layer surface. */
static int rd_w, rd_h, rd_x, rd_y;         /* render dims + dst origin */
static uint8_t *rd_base;
static int rd_stride;
static unsigned cuts_fast[NBAND + 1], cuts_gen[NBAND + 1];

static int selfflip;   /* producer flips its own frame (triple-buffered) */
static int triple_ok;
void MsVdec_DetileYUV_Neon(uint8_t *dst, const uint8_t *y, const uint8_t *uv,
                           unsigned width, unsigned pitch, unsigned height,
                           unsigned offset, unsigned yv12);

static void gen_cuts(unsigned h)
{
    cuts_gen[0] = 0;
    for (int i = 1; i < NBAND; i++)
        cuts_gen[i] = h * (unsigned)i / (unsigned)NBAND & ~1U;
    cuts_gen[NBAND] = h;
    for (int i = 1; i < NBAND; i++)
        if (cuts_gen[i] <= cuts_gen[i - 1])
            cuts_gen[i] = cuts_gen[i - 1];
}

static void *band_loop(void *arg)
{
    struct band *b = arg;
    rt_me();
    pthread_setname_np(pthread_self(), "ge-band");
    for (;;) {
        pthread_mutex_lock(&b->mutex);
        while (!b->go)
            pthread_cond_wait(&b->cond, &b->mutex);
        b->go = 0;
        pthread_mutex_unlock(&b->mutex);
        if (!general_mode) {
            csc_rows(win_pixels, win_stride, b->y, b->uv, W, b->pitch,
                     b->row0, b->row1);
        } else {
            /* Detile this band's source slice once into private linear
               planes, then scale+CSC row pairs from contiguous memory:
               the NEON taps become adjacent-byte paired loads and the
               rows stay cache-friendly. */
            const unsigned step_y = ((unsigned)vis_h << 16) / (unsigned)rd_h;
            unsigned smin = (unsigned)(((uint64_t)b->row0 * step_y) >> 16);
            unsigned smax = (unsigned)(((uint64_t)(b->row1 - 1U) * step_y) >> 16) + 2U;
            if (smax > vis_h) smax = vis_h;
            unsigned py0 = smin > 2 ? (smin - 2U) & ~1U : 0;
            unsigned py1 = smax + 1U;
            py1 &= ~1U;
            if (py1 > vis_h) py1 = vis_h;
            if (py1 <= py0) { py0 = 0; py1 = vis_h; }
            uint8_t *my_y = det_y + (size_t)b->idx * vis_w * vis_h;
            uint8_t *my_uv = det_uv + (size_t)b->idx * vis_w * vis_h / 2U;
            detile_i420_rows(b->y, b->uv, b->pitch, vis_w, vis_h,
                             my_y, my_uv, py0, py1);
            for (unsigned dy = b->row0; dy + 1 < b->row1; dy += 2) {
                /* Scale into the band's private 3-row window (luma rows
                   dy,dy+1 then chroma row dy/2), then CSC straight from
                   it: no global scl planes, everything stays L1-hot. */
                if (scale_prep_nn_ok())
                    scale_rows_nn(my_y, my_uv, vis_w, vis_h,
                                  b->win, b->win + 8192,
                                  (unsigned)rd_w, (unsigned)rd_h, dy, dy + 2);
                else
                    scale_rows_neon(my_y, my_uv, vis_w, vis_h,
                                    b->win, b->win + 8192,
                                    (unsigned)rd_w, (unsigned)rd_h, dy, dy + 2);
                uint8_t *d0 = rd_base +
                    (size_t)(rd_y + (int)dy) * (size_t)rd_stride +
                    (size_t)rd_x * 4;
                csc_rows_lin(d0, d0 + rd_stride,
                             b->win, b->win + (unsigned)rd_w,
                             b->win + 8192, (unsigned)rd_w);
            }
        }
        pthread_mutex_lock(&b->mutex);
        b->done = 1;
        pthread_cond_broadcast(&b->cond);
        pthread_mutex_unlock(&b->mutex);
    }
    return NULL;
}

static void bands_start(void)
{
    /* Fast path keeps 32-row-aligned cuts covering the visible frame; the
       general path covers rd_h rows (box height). Row ranges are
       (re)assigned on every dispatch by csc_parallel. */
    /* csc_rows computes tile offsets per row, so even unaligned cuts are
       safe here; quarters keep the four bands balanced. */
    cuts_fast[0] = 0; cuts_fast[1] = 272; cuts_fast[2] = 544;
    cuts_fast[3] = 816; cuts_fast[4] = H;
    gen_cuts((unsigned)rd_h > 0 ? (unsigned)rd_h : (unsigned)box_h);
    for (int i = 0; i < NBAND; i++) {
        struct band *b = bands + i;
        b->idx = i;
        if (!b->win) b->win = malloc(3 * 4096);
        pthread_mutex_init(&b->mutex, NULL);
        pthread_cond_init(&b->cond, NULL);
        if (!pthread_create(&b->thread, NULL, band_loop, b))
            bands_started++;
    }
}

/* Convert using all bands in parallel; the calling thread waits for all. */
static void csc_parallel(const uint8_t *y, const uint8_t *uv, unsigned pitch)
{
    const unsigned *cuts = general_mode ? cuts_gen : cuts_fast;
    for (int i = 0; i < NBAND; i++) {
        struct band *b = bands + i;
        pthread_mutex_lock(&b->mutex);
        b->y = y;
        b->uv = uv;
        b->pitch = pitch;
        b->row0 = cuts[i];
        b->row1 = cuts[i + 1];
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
    /* All band writes target the scanout surface: drain them before the
       caller unlocks+flips, or the GE can scan partially-written rows.
       One barrier per frame instead of one per band. */
    __sync_synchronize();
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
        if (ge_open_real()) {
            ge_lazy_failed = 1;
        }
    }
    /* Fast path: native 1920x1088 coded -> fullscreen. Anything else goes
       through the detile/scale/CSC general path. */
    general_mode = !(width == W && pitch == W && height == CODED &&
                     box_x == 0 && box_y == 0 && box_w == W && box_h == H &&
                     vis_w == W && vis_h == H);
    int geom_ok;
    if (!general_mode) {
        geom_ok = !offset && !yv12;
    } else {
        geom_ok = y && uv && !(width & 15U) && !(pitch & 15U) && pitch >= width &&
                  !(height & 1U) && vis_w && vis_h && !(vis_w & 1U) &&
                  !(vis_h & 1U) && vis_w <= width && vis_h <= height &&
                  !offset && !yv12;
    }
    if (!y || !uv || !geom_ok) {
        return;
    }
    pthread_mutex_lock(&mutex);
    while (state != ST_WRITE && !render_error)
        pthread_cond_wait(&cond, &mutex);
    pthread_mutex_unlock(&mutex);
    if (!win_surface || render_error) return;
    /* The devmem surface mapping is only valid while locked: lock fresh
       every frame, convert, unlock, then let the render thread flip. */
    void *p = NULL;
    int spitch = 0;
    if (win_surface->Lock(win_surface, DSLF_WRITE, &p, &spitch) != DFB_OK ||
        !p || (unsigned)spitch < W * 4 || (unsigned)surf_h < H) {
        render_error = 1;
        return;
    }
    win_pixels = p;
    win_stride = spitch;
    if (general_mode) {
        /* Box mode: pixels outside the box must stay transparent. */
        border_clear_once(win_pixels, win_stride);
        if (!det_y) {
            /* NBAND private detile slices: each band worker detiles only
               the source rows its destination slice needs. */
            det_y = malloc((size_t)NBAND * vis_w * vis_h);
            det_uv = malloc((size_t)NBAND * vis_w * vis_h / 2U);
        }
        if (!det_y || !det_uv) {
            render_error = 1;
            return;
        }
        rd_w = box_w; rd_h = box_h; rd_x = box_x; rd_y = box_y;
        rd_base = win_pixels; rd_stride = win_stride;
        scale_prep(vis_w, vis_h, (unsigned)rd_w, (unsigned)rd_h);
    }
    if (bands_started == NBAND) {
        csc_parallel(y, uv, pitch);
    } else if (!general_mode) {
        csc_rows(win_pixels, win_stride, y, uv, W, pitch, 0, H);
    } else {
        /* Serial fallback (band threads failed to start): same pipeline,
           one band worth of private planes and window. */
        static uint8_t *fb_win;
        if (!fb_win) fb_win = malloc(3 * 4096);
        if (!fb_win) {
            render_error = 1;
            win_surface->Unlock(win_surface);
            win_pixels = NULL;
            return;
        }
        detile_i420_rows(y, uv, pitch, vis_w, vis_h,
                         det_y, det_uv, 0, vis_h);
        for (unsigned dy = 0; dy + 1 < (unsigned)rd_h; dy += 2) {
            if (scale_prep_nn_ok())
                scale_rows_nn(det_y, det_uv, vis_w, vis_h,
                              fb_win, fb_win + 8192,
                              (unsigned)rd_w, (unsigned)rd_h, dy, dy + 2);
            else
                scale_rows_neon(det_y, det_uv, vis_w, vis_h,
                                fb_win, fb_win + 8192,
                                (unsigned)rd_w, (unsigned)rd_h, dy, dy + 2);
            uint8_t *d0 = rd_base +
                (size_t)(rd_y + (int)dy) * (size_t)rd_stride +
                (size_t)rd_x * 4;
            csc_rows_lin(d0, d0 + rd_stride,
                         fb_win, fb_win + (unsigned)rd_w,
                         fb_win + 8192, (unsigned)rd_w);
        }
    }
    win_surface->Unlock(win_surface);
    win_pixels = NULL;
    if (selfflip) {
        /* Triple-buffered surface: Flip() returns in ~0.2 ms and the
           next Lock always yields a different free back buffer, so the
           producer flips its own frame — no consumer thread, no
           handshake. Period = render + flip. */
        if (flip_and_stats()) render_error = 1;
    } else {
        pthread_mutex_lock(&mutex);
        state = ST_FULL;
        pthread_cond_broadcast(&cond);
        pthread_mutex_unlock(&mutex);
    }
}

/* Clear the transparent border once per back buffer pointer: the box does
   not cover the whole surface, and the border never changes within a run. */
static void border_clear_once(void *p, int pitch)
{
    if (!(box_x || box_y || box_w != W || box_h != H)) return;
    static void *cleared[8];
    static int ncleared;
    for (int i = 0; i < ncleared; i++)
        if (cleared[i] == p) return;
    memset(p, 0, (size_t)pitch * (surf_h > 0 ? surf_h : H));
    if (ncleared < 8) cleared[ncleared++] = p;
}

/* Flip the layer surface and update the gap statistics. */
static int flip_and_stats(void)
{
    if (win_surface->Flip(win_surface, NULL, (DFBSurfaceFlipFlags)flip_flags)) {
        return -1;
    }
    unsigned long long ft = now_us();
    if (!flip_first_us) flip_first_us = ft;
    else {
        unsigned long long g = ft - flip_last_us;
        if (g > flip_gap_max) flip_gap_max = g;
        if (g > 20000) flip_gaps20++;
    }
    flip_last_us = ft;
    shown++;
    return 0;
}

/* Render thread (fallback for non-triple surfaces): on ST_FULL flip the
   presented frame and reopen the surface for the next write. With
   selfflip the producer does this itself and this thread idles. */
static void *render_loop(void *arg)
{
    (void)arg;
    rt_me();
    pthread_setname_np(pthread_self(), "ge-rt");
    while (render_run) {
        pthread_mutex_lock(&mutex);
        while (render_run && state != ST_FULL)
            pthread_cond_wait(&cond, &mutex);
        if (!render_run) { pthread_mutex_unlock(&mutex); break; }
        pthread_mutex_unlock(&mutex);
        if (flip_and_stats()) { render_error = 1; break; }
        pthread_mutex_lock(&mutex);
        state = ST_WRITE;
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


static int ge_open_real(void)
{
    IDirectFB *dfb;
    IDirectFBDisplayLayer *layer;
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
    if (!getenv("GE_NOTRIPLE")) {
        DFBDisplayLayerConfig tc;
        if (layer->GetConfiguration(layer, &tc) == DFB_OK) {
            tc.flags = DLCONF_BUFFERMODE;
            tc.buffermode = DLBM_TRIPLE;
            DFBDisplayLayerConfigFlags failed = 0;
            if (layer->TestConfiguration(layer, &tc, &failed) == DFB_OK)
                layer->SetConfiguration(layer, &tc);
            else
                fprintf(stderr, "GE triple TestConfig failed=0x%x\n",
                        (unsigned)failed);
        }
    }
    const char *ff = getenv("GEFLIP");
    if (ff && !strcmp(ff, "onsync")) flip_flags = DSFLIP_ONSYNC;
    else if (ff && !strcmp(ff, "wait")) flip_flags = DSFLIP_WAIT;
    else if (ff && !strcmp(ff, "waitforsync")) flip_flags = DSFLIP_WAITFORSYNC;
    if (!getenv("GE_SKIP_OPA")) {
        int opa = getenv("GEOPA") ? atoi(getenv("GEOPA")) : 255;
        DFBResult orc = layer->SetOpacity(layer, (u8)opa);
        /* Re-apply once the surface exists: some drivers only latch alpha
           at region-realize time. */
    }
    /* The scanout ignores the layer-global opacity on this path; the
       hardware blend uses the per-pixel alpha written by the CSC. Default
       178 (~70% opaque); GEPIX_A overrides, GEOPA=0/GE_SKIP_OPA unused. */
    g_csc_alpha = (unsigned char)(getenv("GEPIX_A") ? atoi(getenv("GEPIX_A")) : 178);
    /* Destination box inside the fullscreen surface + visible source size.
       GE_BOX=x,y,w,h (default fullscreen); GE_SRCW/GE_SRCH = visible
       coded-frame crop (default 1920x1080). */
    box_x = box_y = 0; box_w = W; box_h = H;
    const char *gb = getenv("GE_BOX");
    if (gb)
        sscanf(gb, "%d,%d,%d,%d", &box_x, &box_y, &box_w, &box_h);
    if (box_w < 16) box_w = 16;
    if (box_h < 16) box_h = 16;
    box_w &= ~1; box_h &= ~1;
    if (box_x < 0) box_x = 0;
    if (box_y < 0) box_y = 0;
    if (box_x + box_w > W) box_w = W - box_x;
    if (box_y + box_h > H) box_h = H - box_y;
    box_w &= ~1; box_h &= ~1;
    if (box_w < 2 || box_h < 2) { box_x = 0; box_y = 0; box_w = W; box_h = H; }
    rd_w = box_w; rd_h = box_h;
    rd_x = box_x; rd_y = box_y;
    const char *sw = getenv("GE_SRCW");
    const char *sh = getenv("GE_SRCH");
    if (sw) vis_w = (unsigned)atoi(sw);
    if (sh) vis_h = (unsigned)atoi(sh);
    vis_w &= ~1U; vis_h &= ~1U;
    if (!vis_w || vis_w > 4096 || !vis_h || vis_h > 4096) { vis_w = W; vis_h = H; }
    if (getenv("GE_DROP_SHARED"))
        layer->SetCooperativeLevel(layer, DLSCL_SHARED);
    if (getenv("GE_SKIP_SURFACE")) {
        return 0;
    }
    if (dfb_check(layer->GetSurface(layer, &win_surface), "layer GetSurface"))
        return -1;
    if (!getenv("GE_SKIP_OPA")) {
        int opa = getenv("GEOPA") ? atoi(getenv("GEOPA")) : 255;
        DFBResult orc = layer->SetOpacity(layer, (u8)opa);
    }
    {
        DFBSurfaceCapabilities caps;
        if (win_surface->GetCapabilities(win_surface, &caps) == DFB_OK)
            triple_ok = (caps & DSCAPS_TRIPLE) != 0;
    }
    /* selfflip only once the surface really is triple-buffered: on a
       plain double-buffered surface Flip() blocks ~13 ms and the
       consumer-thread path is faster. */
    selfflip = triple_ok;
    if (win_surface->GetSize(win_surface, &surf_w, &surf_h) != DFB_OK)
        surf_w = surf_h = 0;
    void *p = NULL;
    if (dfb_check(win_surface->Lock(win_surface, DSLF_WRITE, &p, &win_stride), "Lock"))
        return -1;
    win_pixels = p;
    win_surface->Unlock(win_surface);
    win_pixels = NULL;
    if (surf_w < W || surf_h < H || win_stride < (int)(W * 4)) {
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
    {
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
    if (flip_first_us && flip_last_us > flip_first_us)
        fprintf(stderr, "GE flipspan=%llu frames=%u gaps20=%llu maxgap=%llu\n",
                flip_last_us - flip_first_us, shown, flip_gaps20, flip_gap_max);
}
