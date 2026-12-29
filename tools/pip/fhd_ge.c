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
#include <fcntl.h>
#include <math.h>

#include <arm_neon.h>

#include "pip.h"

void csc_rows(uint8_t *dst, unsigned stride, const uint8_t *y, const uint8_t *uv,
              unsigned width, unsigned pitch, unsigned row0, unsigned row1);
void detile_i420_rows(const uint8_t *yl, const uint8_t *uvl, unsigned pitch,
                      unsigned vw, unsigned vh, uint8_t *y, uint8_t *uv,
                      unsigned py0, unsigned py1);
void scale_prep(unsigned sw, unsigned sh, unsigned dw, unsigned dh);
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
static int flip_and_stats(void);
static void poll_box(void);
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
    int go, done, idx, mode;   /* mode: 0=CSC rows, 1=rotate rows */
    uint8_t *win;   /* per-band scale window: 2 luma rows + 1 chroma row */
} bands[NBAND];
static int bands_started;
static volatile sig_atomic_t bands_stop;
static uint8_t *fb_win;   /* serial-fallback scale window (file scope for ge_close) */
/* rd_* is the per-frame render destination inside the layer surface. */
static int rd_w, rd_h, rd_x, rd_y;         /* render dims + dst origin */
static uint8_t *rd_base;
static int rd_stride;
static unsigned cuts_fast[NBAND + 1], cuts_gen[NBAND + 1];
/* pend_*: rect pending a re-clear for a few frames after a geometry
   change. The GE layer flips physical pages behind a single fixed CPU
   mapping, so per-pointer tracking cannot work — the rect is memset
   every frame for pend_frames frames instead, letting every physical
   page cycle through. Covers box->box moves/resizes AND the
   fullscreen->box transition (old box = whole surface). Box->fullscreen
   needs no clear: the opaque fullscreen render covers everything. */
static int pend_ox, pend_oy, pend_ow, pend_oh, pend_frames;
/* Visible sub-rect of the render box, in box coords: the box may sit
   partially off-screen (circle-bounce tests), so bands/CSC/mask only
   touch pixels that land inside the surface. clip_x0 is always even
   to keep chroma pairs aligned. */
static int clip_x0, clip_x1, clip_y0, clip_y1;

static int selfflip;   /* producer flips its own frame (triple-buffered) */
static int triple_ok;
static int ge_circle;  /* GE_CIRCLE=1: inscribed-circle alpha mask */
static float sq_x, sq_y;   /* rubber squash 0..~0.4 (GE_BOUNCE impacts) */
static int rip_amp, rip_n;       /* GE_RIPPLE="amp[,lobes[,speed]]" */
static float rip_speed = 0.15f, rip_phase;
static float rip_ls[512], rip_lc[512];  /* sin/cos(n*theta) LUT */
static float amp_phase;               /* amplitude ping-pong LFO */
#define AMP_LFO_SPEED 0.010472f       /* ~10 s full 0->amp->0 cycle @60fps */

/* Fast atan2 (~0.3 deg max error): plenty for a 50 px wave edge. */
static float fast_atan2f(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    float mn = ax < ay ? ax : ay, mx = ax > ay ? ax : ay;
    float t = mx > 0.f ? mn / mx : 0.f;
    float a = t * 0.7853981634f - t * (t - 1.f) * (0.2447f + 0.0663f * t);
    float ang = (ay > ax) ? 1.5707963268f - a : a;
    if (x < 0) ang = 3.1415926536f - ang;
    return y < 0 ? -ang : ang;
}

/* floor/ceil without libm (shared libm transcendentals crash here). */
static inline int ifloorf(float x)
{
    int i = (int)x;
    return (float)i > x ? i - 1 : i;
}
static inline int iceilf(float x)
{
    int i = (int)x;
    return (float)i < x ? i + 1 : i;
}

/* sqrt without libm: the shared libm on the TV miscomputes some calls.
   Inverse-sqrt bit hack + 3 Newton iterations (~1e-7 rel accuracy). */
static inline float fsqrtf(float x)
{
    union { float f; unsigned u; } v = { x };
    v.u = 0x5f3759dfU - (v.u >> 1);
    float y = v.f;
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    return x * y;
}

/* sin/cos without libm: double-precision argument reduction (safe for
   the ever-growing rip_phase) then Taylor polys on [-pi/4,pi/4].
   Max error ~1e-9, invisible on a 50 px wave edge. */
static void fast_sincosf(float x, float *sp, float *cp)
{
    double xd = (double)x;
    double k = xd * 0.1591549430918953358;      /* 1/(2*pi) */
    k = (double)(long long)(k >= 0 ? k + 0.5 : k - 0.5);
    double r = xd - k * 6.2831853071795864769;
    double qd = r * 0.6366197723675813431;      /* 2/pi */
    int q = (int)(qd >= 0 ? qd + 0.5 : qd - 0.5);
    double rr = r - (double)q * 1.5707963267948966192;
    double r2 = rr * rr;
    double ss = rr * (1.0 + r2 * (-1.6666666666666666667e-01 +
                r2 * (8.3333333333333333333e-03 +
                r2 * (-1.9841269841269841270e-04 +
                r2 * (2.7557319223985890653e-06 +
                r2 * (-2.5052108385441718775e-08 +
                r2 * 1.6059043836821614599e-10))))));
    double cc = 1.0 - 0.5 * r2 + r2 * r2 * (4.1666666666666666667e-02 +
                r2 * (-1.3888888888888888889e-03 +
                r2 * (2.4801587301587301587e-05 +
                r2 * (-2.7557319223985890653e-07 +
                r2 * (2.0876756987868098979e-09 +
                r2 * (-1.1470745597729724714e-11))))));
    switch (q & 3) {
    case 0: *sp = (float)ss; *cp = (float)cc; break;
    case 1: *sp = (float)cc; *cp = (float)-ss; break;
    case 2: *sp = (float)-ss; *cp = (float)-cc; break;
    default: *sp = (float)-cc; *cp = (float)ss; break;
    }
}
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

/* Per-frame mask clip: when a circle/ripple mask is active, only the
   rows' chord inside the inscribed disc (union the squash ellipse)
   can ever be visible — CSC skips everything else. g_m* are filled
   in MsVdec before the bands are dispatched. */
static int g_mclip;
static float g_mrx, g_mry;
static int g_mcx, g_mcy, g_mr;

/* Visible x-range [x0,x1) for a row pair dy,dy+1 under the mask.
   Returns 0 when the whole pair is outside the mask shape. */
static int mask_span(int dy, int dy1, int *ox0, int *ox1)
{
    float best = -1.f;
    for (int k = 0; k < 2; k++) {
        float vy = (float)((k ? dy1 : dy) - g_mcy);
        float rem = (float)g_mr * g_mr - vy * vy;
        if (rem > 0.f) {
            float h = fsqrtf(rem);
            if (h > best) best = h;
        }
        float t = vy / g_mry;
        float at = t < 0.f ? -t : t;
        if (at < 1.f) {
            float h = g_mrx * fsqrtf(1.f - t * t);
            if (h > best) best = h;
        }
    }
    if (best < 0.f) return 0;
    /* +3 px safety margin: float chord rounding must never clip a
       pixel the mask still considers inside — skipped pixels would
       show stale surface content (gray squares at the rim). */
    int hx = (int)best + 3;
    int x0 = g_mcx - hx, x1 = g_mcx + hx + 1;
    if (x0 < clip_x0) x0 = clip_x0;
    if (x1 > clip_x1) x1 = clip_x1;
    x0 &= ~1; x1 += x1 & 1;          /* even bounds for chroma pairs */
    if (x1 <= x0) return 0;
    *ox0 = x0; *ox1 = x1;
    return 1;
}

static void rotate_band_rows(unsigned l0, unsigned l1);
static void snapshot_band_rows(unsigned l0, unsigned l1);
static int g_rr, g_rside, g_rcx, g_rcy, g_rot_snap;
static int g_tix0, g_tix1, g_tiy0, g_tiy1;  /* snapshotted tmp bounds */
static float g_rsn, g_rcs;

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
        if (bands_stop)
            break;
        if (b->mode == 1) {
            rotate_band_rows(b->row0, b->row1);
        } else if (!general_mode) {
            csc_rows(win_pixels, win_stride, b->y, b->uv, W, b->pitch,
                     b->row0, b->row1);
        } else {
            /* Visible row range: band cuts intersected with the
               on-screen clip. Columns are clipped inside the CSC call
               via plane/dst offsets (clip_x0 stays even for chroma). */
            unsigned y0 = b->row0 > (unsigned)clip_y0 ? b->row0 : (unsigned)clip_y0;
            unsigned ylim = b->row1 < (unsigned)clip_y1 ? b->row1 : (unsigned)clip_y1;
            if (ylim > y0 + 1 && clip_x1 > clip_x0) {
            /* Detile this band's source slice once into private linear
               planes, then scale+CSC row pairs from contiguous memory:
               the NEON taps become adjacent-byte paired loads and the
               rows stay cache-friendly. */
            const unsigned step_y = ((unsigned)vis_h << 16) / (unsigned)rd_h;
            unsigned smin = (unsigned)(((uint64_t)y0 * step_y) >> 16);
            unsigned smax = (unsigned)(((uint64_t)(ylim - 1U) * step_y) >> 16) + 2U;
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
            for (unsigned dy = y0; dy + 1 < ylim; dy += 2) {
                /* Mask clip: rows outside the inscribed shape are
                   skipped entirely; inside rows only get the chord. */
                int mx0 = clip_x0, mx1 = clip_x1;
                if (g_mclip && !mask_span((int)dy, (int)dy + 1, &mx0, &mx1))
                    continue;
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
                    (size_t)(rd_x + mx0) * 4;
                csc_rows_lin(d0, d0 + rd_stride,
                             b->win + mx0, b->win + (unsigned)rd_w + mx0,
                             b->win + 8192 + mx0,
                             (unsigned)(mx1 - mx0));
            }
            /* Rotation snapshot: copy this band's disc rows into
               rot_tmp while the surface lines are still hot — the
               rotate pass then needs no serial copy. */
            if (g_rot_snap) snapshot_band_rows(y0, ylim);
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
        b->mode = 0;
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

/* Ripple variant: the mask radius undulates with angle,
   r_eff(theta) = r + amp*sin(n*theta - phase). Only pixels in the
   ~2*amp band around the base circle need the atan2/sin eval; rows
   fully outside r+amp or chords fully inside r-amp are bulk-filled. */
static void mask_circle_ripple(void)
{
    const float cx = rd_w * 0.5f, cy = rd_h * 0.5f;
    /* Amplitude ping-pongs 0 -> rip_amp -> 0 on a slow cosine LFO:
       at A=0 the mask degenerates to the plain inscribed circle. */
    float lfo_s, lfo_c;
    fast_sincosf(amp_phase, &lfo_s, &lfo_c);
    const float A = (float)rip_amp * (0.5f - 0.5f * lfo_c);
    amp_phase += AMP_LFO_SPEED;
    /* Base radius sits amp inside the inscribed circle: the ripple's
       outer reach (r+A) then touches the box edge exactly instead of
       being clipped flat by it — the inscribed circle has zero margin
       on the small dimension. */
    const float r = (rd_w < rd_h ? rd_w : rd_h) * 0.5f - A;
    if (r <= 1.f) return;
    const float ro = r + A, ri = r - A;
    float sph, cph;
    fast_sincosf(rip_phase, &sph, &cph);
    for (int dy = clip_y0; dy < clip_y1; dy++) {
        float v = (float)dy - cy;
        uint8_t *a = rd_base + (size_t)(rd_y + dy) * (size_t)rd_stride +
                     (size_t)rd_x * 4 + 3;
        float ro2 = ro * ro - v * v;
        if (ro2 <= 0.f) {           /* row fully beyond outer radius */
            for (int x = clip_x0; x < clip_x1; x++) a[x * 4] = 0;
            continue;
        }
        float hw_out = fsqrtf(ro2);
        float hw_in = 0.f;
        float ri2 = ri * ri - v * v;
        if (ri2 > 0.f) hw_in = fsqrtf(ri2);
        /* definitely-outside bulk: |dx| > hw_out */
        int zl = clip_x0, zr = clip_x1;
        /* band to evaluate: |dx| in (hw_in, hw_out] roughly */
        int el = ifloorf(cx - hw_out);
        int eh = iceilf(cx + hw_out);
        int il = ifloorf(cx - hw_in);
        int ih = iceilf(cx + hw_in);
        /* zero pure-outside left [zl, min(el,zl..) ) — evaluate from el-1
           for safety margin */
        int eval_l0 = el - 1 < zl ? zl : el - 1;
        int eval_l1 = il + 1 > zr ? zr : il + 1;
        int eval_r0 = ih - 1 < zl ? zl : ih - 1;
        int eval_r1 = eh + 1 > zr ? zr : eh + 1;
        /* All loop bounds must stay inside [zl,zr): a narrow/off-screen
           clip can push eval_l0 past zr or eval_r1 below zl. */
        if (eval_l0 > zr) eval_l0 = zr;
        if (eval_l1 < zl) eval_l1 = zl;
        if (eval_r0 > zr) eval_r0 = zr;
        if (eval_r1 < zl) eval_r1 = zl;
        for (int x = zl; x < eval_l0; x++) a[x * 4] = 0;
        for (int x = eval_r1; x < zr; x++) a[x * 4] = 0;
        for (int side = 0; side < 2; side++) {
            int xs = side ? eval_r0 : eval_l0;
            int xe = side ? eval_r1 : eval_l1;
            for (int x = xs; x < xe; x++) {
                float dx = (float)x - cx;
                float d2 = dx * dx + v * v;
                if (d2 < 1.f) continue;      /* center pixel: inside */
                float th = fast_atan2f(v, dx);
                int idx = (int)((th + 3.14159265f) * 81.48733f) & 511;
                float sn = rip_ls[idx] * cph - rip_lc[idx] * sph;
                float re = r + A * sn;
                if (d2 > re * re) a[x * 4] = 0;
            }
        }
    }
    rip_phase += rip_speed;
}

static int bounce_on;             /* fwd: defined with the bounce block */
static int b_state;
static float b_angle;

/* GE_BOUNCE: rotate the inscribed disc's pixels in-plane by b_angle
   (NN sampling). The disc maps onto itself under rotation, so every
   destination pixel inside the circle reads a valid source pixel —
   no extra source area needed. Runs before mask_circle zeroes the
   exterior; ~130k px copies, cheap next to decode+scale. */
static uint8_t *rot_tmp;
static size_t rot_tmp_sz;

/* Copy rows [l0,l1) of the disc's chord into rot_tmp — run by each
   band right after its CSC pass while the surface lines are hot. */
static void snapshot_band_rows(unsigned l0, unsigned l1)
{
    const int r = g_rr, side = g_rside, cx = g_rcx, cy = g_rcy;
    int a = l0 > (unsigned)(cy - r) ? (int)l0 : cy - r;
    int b = l1 < (unsigned)(cy + r) ? (int)l1 : cy + r;
    for (int ly = a; ly < b; ly++) {
        float dy = (float)(ly - cy);
        float rem = (float)r * (float)r - dy * dy;
        int lx0, lx1;
        if (rem > 0.f) {
            int hw = ifloorf(fsqrtf(rem) + 0.5f);
            lx0 = cx - hw > clip_x0 ? cx - hw : clip_x0;
            lx1 = cx + hw < clip_x1 ? cx + hw + 1 : clip_x1;
        } else {
            /* Edge rows (rem<=0) hold no disc pixels but rotation can
               still sample them — copy the clipped square width so
               tmp never serves stale data. */
            lx0 = cx - r > clip_x0 ? cx - r : clip_x0;
            lx1 = cx + r < clip_x1 ? cx + r : clip_x1;
        }
        memcpy(rot_tmp + (size_t)(ly - (cy - r)) * side * 4 +
               (size_t)(lx0 - (cx - r)) * 4,
               rd_base + (size_t)(rd_y + ly) * (size_t)rd_stride +
               (size_t)(rd_x + lx0) * 4,
               (size_t)(lx1 - lx0) * 4);
    }
}

/* Rotate destination rows [l0,l1): dst(lx,ly) samples the snapshot at
   the inverse-rotated offset. rdx/rdy stay in [-r, r] so
   (int)(v + r + 0.5) never goes negative; rdx += cs / rdy -= sn per
   step replaces 4 multiplies per pixel. Runs on band workers. */
static void rotate_band_rows(unsigned l0, unsigned l1)
{
    const int r = g_rr, side = g_rside, cx = g_rcx, cy = g_rcy;
    const float sn = g_rsn, cs = g_rcs;
    if (l0 < (unsigned)clip_y0) l0 = (unsigned)clip_y0;
    if (l1 > (unsigned)clip_y1) l1 = (unsigned)clip_y1;
    if (l0 >= l1) return;
    for (unsigned ly = l0; ly < l1; ly++) {
        float dy = (float)((int)ly - cy);
        float rem = (float)r * (float)r - dy * dy;
        if (rem <= 0.f) continue;
        int hw = ifloorf(fsqrtf(rem) + 0.5f);
        int lx0 = cx - hw > clip_x0 ? cx - hw : clip_x0;
        int lx1 = cx + hw < clip_x1 ? cx + hw + 1 : clip_x1;
        if (lx1 <= lx0) continue;
        float rdx = (float)(lx0 - cx) * cs + dy * sn;
        float rdy = -(float)(lx0 - cx) * sn + dy * cs;
        uint8_t *d = rd_base +
            (size_t)(rd_y + (int)ly) * (size_t)rd_stride +
            (size_t)(rd_x + lx0) * 4;
        for (int lx = lx0; lx < lx1; lx++, d += 4, rdx += cs, rdy -= sn) {
            int sx = (int)(rdx + (float)r + 0.5f);
            int sy = (int)(rdy + (float)r + 0.5f);
            /* Clamp to the snapshotted region: box parts off-screen
               were never copied — replicate the nearest valid edge
               pixel instead of reading stale tmp. */
            if (sx < g_tix0) sx = g_tix0; else if (sx > g_tix1) sx = g_tix1;
            if (sy < g_tiy0) sy = g_tiy0; else if (sy > g_tiy1) sy = g_tiy1;
            memcpy(d, rot_tmp + ((size_t)sy * side + sx) * 4, 4);
        }
    }
}

static void rotate_disc(void)
{
    int r = (rd_w < rd_h ? rd_w : rd_h) / 2;
    if (r < 2 || clip_x1 <= clip_x0 || clip_y1 <= clip_y0) return;
    int side = 2 * r, cx = rd_w / 2, cy = rd_h / 2;
    size_t need = (size_t)side * side * 4;
    if (rot_tmp_sz < need) {
        free(rot_tmp);
        rot_tmp = malloc(need);
        rot_tmp_sz = rot_tmp ? need : 0;
        if (!rot_tmp) return;
    }
    /* Snapshot the disc's chord rows into tmp first — rotation reads
       arbitrary rows, so the whole disc must be copied before any
       destination row is overwritten. When the band workers already
       snapshotted their slices during CSC (g_rot_snap), skip this. */
    if (!g_rot_snap || bands_started != NBAND)
    for (int ly = cy - r; ly < cy + r; ly++) {
        float dy = (float)(ly - cy);
        float rem = (float)r * (float)r - dy * dy;
        int lx0, lx1;
        if (rem > 0.f) {
            int hw = ifloorf(fsqrtf(rem) + 0.5f);
            lx0 = cx - hw > clip_x0 ? cx - hw : clip_x0;
            lx1 = cx + hw < clip_x1 ? cx + hw + 1 : clip_x1;
        } else {
            lx0 = cx - r > clip_x0 ? cx - r : clip_x0;
            lx1 = cx + r < clip_x1 ? cx + r : clip_x1;
        }
        memcpy(rot_tmp + (size_t)(ly - (cy - r)) * side * 4 +
               (size_t)(lx0 - (cx - r)) * 4,
               rd_base + (size_t)(rd_y + ly) * (size_t)rd_stride +
               (size_t)(rd_x + lx0) * 4,
               (size_t)(lx1 - lx0) * 4);
    }
    float sn, cs;
    fast_sincosf(b_angle, &sn, &cs);
    g_rr = r; g_rside = side; g_rcx = cx; g_rcy = cy;
    g_rsn = sn; g_rcs = cs;
    /* Tmp coords valid = surface pixels inside the on-screen clip. */
    g_tix0 = clip_x0 - (cx - r); if (g_tix0 < 0) g_tix0 = 0;
    g_tix1 = clip_x1 - (cx - r) - 1; if (g_tix1 >= side) g_tix1 = side - 1;
    g_tiy0 = clip_y0 - (cy - r); if (g_tiy0 < 0) g_tiy0 = 0;
    g_tiy1 = clip_y1 - (cy - r) - 1; if (g_tiy1 >= side) g_tiy1 = side - 1;
    if (g_tix1 < g_tix0) g_tix1 = g_tix0;
    if (g_tiy1 < g_tiy0) g_tiy1 = g_tiy0;
    if (bands_started != NBAND) {          /* serial fallback */
        rotate_band_rows((unsigned)(cy - r), (unsigned)(cy + r));
        return;
    }
    /* Split the disc rows across the (idle) band workers. */
    int rows = 2 * r;
    unsigned slice = (unsigned)((rows + NBAND - 1) / NBAND + 1);
    for (int i = 0; i < NBAND; i++) {
        struct band *b = bands + i;
        unsigned r0 = (unsigned)(cy - r) + (unsigned)i * slice;
        unsigned r1 = r0 + slice;
        if (r1 > (unsigned)(cy + r)) r1 = (unsigned)(cy + r);
        if (r0 > (unsigned)(cy + r)) r0 = r1 = (unsigned)(cy + r);
        if (r0 < (unsigned)clip_y0) r0 = (unsigned)clip_y0;
        if (r1 > (unsigned)clip_y1) r1 = (unsigned)clip_y1;
        if (r0 >= r1) r0 = r1 = (unsigned)clip_y1;
        pthread_mutex_lock(&b->mutex);
        b->row0 = r0; b->row1 = r1; b->mode = 1;
        b->done = 0; b->go = 1;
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

/* GE_CIRCLE=1: keep the per-pixel alpha only inside the circle
   inscribed in the render box (diameter = smaller box dimension,
   centered). Runs after the bands join, before Unlock: one sqrt per
   row, alpha bytes zeroed outside the chord — inside pixels keep the
   CSC-written g_csc_alpha. */
static void mask_circle(void)
{
    int cx = rd_w / 2, cy = rd_h / 2;
    int r = (rd_w < rd_h ? rd_w : rd_h) / 2;
    if (r < 1 || clip_x1 <= clip_x0 || clip_y1 <= clip_y0) return;
    if (getenv("GE_NOROT") == NULL && bounce_on && b_state != 2 &&
        b_angle != 0.f)
        rotate_disc();
    if (rip_amp > 0) { mask_circle_ripple(); return; }
    /* Ellipse mask: sq_x/sq_y squash the inscribed circle on impacts
       (rubber ball). rx/ry come from the per-frame g_m* params —
       identical formula, computed once in MsVdec. */
    float rx = g_mrx, ry = g_mry;
    if (ry < 1.f || rx < 1.f) return;
    for (int dy = clip_y0; dy < clip_y1; dy++) {
        float v = (float)dy - cy;
        float t = v / ry;
        float at = t < 0.f ? -t : t;
        uint8_t *a = rd_base + (size_t)(rd_y + dy) * (size_t)rd_stride +
                     (size_t)rd_x * 4 + 3;
        if (at >= 1.f) {                    /* row fully outside ellipse */
            for (int x = clip_x0; x < clip_x1; x++) a[x * 4] = 0;
            continue;
        }
        float hw = rx * fsqrtf(1.f - t * t);
        int in0 = (int)(cx - hw), in1 = (int)(cx + hw);
        int l1 = in0 < clip_x1 ? in0 : clip_x1;
        int r0 = in1 + 1 > clip_x0 ? in1 + 1 : clip_x0;
        for (int x = clip_x0; x < l1; x++) a[x * 4] = 0;
        for (int x = r0; x < clip_x1; x++) a[x * 4] = 0;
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
        if (ge_open_real()) {
            ge_lazy_failed = 1;
        }
    }
    poll_box();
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
    if (win_surface->Lock(win_surface, DSLF_WRITE, &p, &spitch) != DFB_OK || !p) {
        render_error = 1;
        return;
    }
    if ((unsigned)spitch < W * 4 || (unsigned)surf_h < H) {
        render_error = 1;
        win_surface->Unlock(win_surface);
        win_pixels = NULL;
        return;
    }
    win_pixels = p;
    win_stride = spitch;
    /* On-screen clip of the render box, in box coords. The box may sit
       partially off-screen; only the intersection is written. */
    clip_x0 = rd_x < 0 ? -rd_x : 0;
    if (clip_x0 & 1) clip_x0++;
    clip_x1 = W - rd_x < rd_w ? W - rd_x : rd_w;
    clip_y0 = rd_y < 0 ? -rd_y : 0;
    clip_y0 += clip_y0 & 1;
    clip_y1 = H - rd_y < rd_h ? H - rd_y : rd_h;
    if (clip_x1 < clip_x0) clip_x1 = clip_x0;
    if (clip_y1 < clip_y0) clip_y1 = clip_y0;
    if (general_mode) {
        /* Box mode: pixels outside the box must stay transparent. The
           surface pages start zeroed, but re-clear once per run for
           safety on the first frames (pend_frames armed at open). */
        if (pend_frames > 0) {
            /* The GE layer flips physical pages behind a single fixed
               CPU mapping: Lock always returns the same virtual address,
               so pointer tracking cannot reach the other scan buffers.
               Re-clear the stale rect every frame for a short window —
               by the time all physical pages have cycled through, every
               one has been rewritten. Resizes re-arm and union the rect.
               The rect may hang off-screen: clip to the surface. */
            int px0 = pend_ox > 0 ? pend_ox : 0;
            int py0 = pend_oy > 0 ? pend_oy : 0;
            int px1 = pend_ox + pend_ow < W ? pend_ox + pend_ow : W;
            int py1 = pend_oy + pend_oh < H ? pend_oy + pend_oh : H;
            if (px1 > px0 && py1 > py0) {
                uint8_t *bp = win_pixels + (size_t)py0 * (size_t)win_stride +
                              (size_t)px0 * 4;
                int rw = (px1 - px0) * 4;
                for (int r = py0; r < py1; r++, bp += win_stride)
                    memset(bp, 0, (size_t)rw);
            }
            pend_frames--;
        }
        if (!det_y) {
            /* NBAND private detile slices: each band worker detiles only
               the source rows its destination slice needs. */
            det_y = malloc((size_t)NBAND * vis_w * vis_h);
            det_uv = malloc((size_t)NBAND * vis_w * vis_h / 2U);
        }
        if (!det_y || !det_uv) {
            render_error = 1;
            win_surface->Unlock(win_surface);
            win_pixels = NULL;
            return;
        }
        rd_w = box_w; rd_h = box_h; rd_x = box_x; rd_y = box_y;
        rd_base = win_pixels; rd_stride = win_stride;
        scale_prep(vis_w, vis_h, (unsigned)rd_w, (unsigned)rd_h);
        /* Mask clip params for this frame: inscribed disc union the
           squash ellipse (same math as mask_circle). The chord clip
           caused rim artifacts — kept but OFF by default; GE_MCLIP=1
           re-enables it for future costly masks. */
        static int mclip = -1;
        if (mclip < 0) mclip = getenv("GE_MCLIP") != NULL;
        g_mclip = mclip && (ge_circle || rip_amp > 0);
        g_mr = (rd_w < rd_h ? rd_w : rd_h) / 2;
        g_mcx = rd_w / 2; g_mcy = rd_h / 2;
        float erx = (float)g_mr * (1.f + sq_y * 0.9f) * (1.f - sq_x);
        float ery = (float)g_mr * (1.f + sq_x * 0.9f) * (1.f - sq_y);
        float mrx = (float)(rd_w / 2) - 2.f, mry = (float)(rd_h / 2) - 2.f;
        g_mrx = erx > mrx ? mrx : erx;
        g_mry = ery > mry ? mry : ery;
        /* Rotation: bands snapshot the disc during their CSC pass,
           then rotate_band_rows runs on them after the join. Every
           visible frame must be rotated — skipping would snap the
           ball upright since fresh video frames arrive unrotated.
           Only the hidden state (box parked off-screen) skips. */
        g_rot_snap = bounce_on && b_state != 2 && b_angle != 0.f &&
                     bands_started == NBAND;
        if (g_rot_snap) {
            g_rr = g_mr; g_rside = 2 * g_mr;
            g_rcx = g_mcx; g_rcy = g_mcy;
            size_t need = (size_t)g_rside * g_rside * 4;
            if (rot_tmp_sz < need) {
                free(rot_tmp);
                rot_tmp = malloc(need);
                rot_tmp_sz = rot_tmp ? need : 0;
            }
            if (!rot_tmp) g_rot_snap = 0;
        }
    } else { g_mclip = 0; g_rot_snap = 0; }
    if (bands_started == NBAND) {
        csc_parallel(y, uv, pitch);
    } else if (!general_mode) {
        csc_rows(win_pixels, win_stride, y, uv, W, pitch, 0, H);
    } else {
        /* Serial fallback (band threads failed to start): same pipeline,
           one band worth of private planes and window. */
        if (!fb_win) fb_win = malloc(3 * 4096);
        if (!fb_win) {
            render_error = 1;
            win_surface->Unlock(win_surface);
            win_pixels = NULL;
            return;
        }
        detile_i420_rows(y, uv, pitch, vis_w, vis_h,
                         det_y, det_uv, 0, vis_h);
        unsigned sy0 = clip_y0 > 0 ? (unsigned)clip_y0 : 0;
        unsigned sy1 = clip_y1 > 0 ? (unsigned)clip_y1 : 0;
        for (unsigned dy = sy0; dy + 1 < sy1; dy += 2) {
            int mx0 = clip_x0, mx1 = clip_x1;
            if (g_mclip && !mask_span((int)dy, (int)dy + 1, &mx0, &mx1))
                continue;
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
                (size_t)(rd_x + mx0) * 4;
            csc_rows_lin(d0, d0 + rd_stride,
                         fb_win + mx0, fb_win + (unsigned)rd_w + mx0,
                         fb_win + 8192 + mx0,
                         (unsigned)(mx1 - mx0));
        }
    }
    if ((ge_circle || rip_amp > 0) && general_mode) mask_circle();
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

/* Live box override for testing: /tmp/ge-box holding "x,y,w,h" is
   polled once per frame (stat on mtime, read only on change) and the
   new geometry takes effect on the next frame — bands re-cut, border
   re-cleared, scale tables re-prepped by the regular per-frame path. */
static void apply_box(int x, int y, int w, int h)
{
    if (w < 16) w = 16;
    if (h < 16) h = 16;
    w &= ~1; h &= ~1;
    if (w > W) w = W;
    if (h > H) h = H;
    /* The box may hang off-screen (masked-content tests): only the
       intersection with the surface is rendered, clipped per frame. */
    if (x < -w) x = -w;
    if (x > W) x = W;
    if (y < -h) y = -h;
    if (y > H) y = H;
    if (x == box_x && y == box_y && w == box_w && h == box_h) return;
    if (pend_frames > 0) {
        /* A resize while a previous clear is still draining: union
           the rects so no intermediate box leaves stale pixels.
           During continuous motion the union grows along the path —
           bounded by the pend_frames window of travel, and the
           memset stays cheap relative to the render budget. */
        int x1 = pend_ox + pend_ow > box_x + box_w ?
                 pend_ox + pend_ow : box_x + box_w;
        int y1 = pend_oy + pend_oh > box_y + box_h ?
                 pend_oy + pend_oh : box_y + box_h;
        pend_ox = pend_ox < box_x ? pend_ox : box_x;
        pend_oy = pend_oy < box_y ? pend_oy : box_y;
        pend_ow = x1 - pend_ox;
        pend_oh = y1 - pend_oy;
    } else {
        pend_ox = box_x; pend_oy = box_y;
        pend_ow = box_w; pend_oh = box_h;
    }
    pend_frames = 8;
    box_x = x; box_y = y; box_w = w; box_h = h;
    rd_w = w; rd_h = h; rd_x = x; rd_y = y;
    gen_cuts((unsigned)h);
}

/* GE_BOUNCE=1: bouncy-ball animation. A masked circle (implies
   GE_CIRCLE) is thrown at the top edge with a random direction and
   force, falls under gravity, bounces off floor/ceiling/walls with a
   basketball-on-concrete restitution, rolls with friction, settles,
   disappears and respawns. Physics runs once per rendered frame in
   real SI units (m, s): the panel is ~1.2x0.68 m so ~1.6 px/mm makes
   a 24 cm basketball render ~190 px — close to the 180 px radius. */
static int bounce_on;
static float b_x, b_y, b_vx, b_vy;   /* meters, m/s */
static float b_w;                    /* spin, rad/s (w>0 rolls +x) */
static float b_angle;                /* accumulated spin angle, rad */
static int b_state;          /* 0=active 1=resting 2=hidden */
static int b_rest, b_hide, b_slow;
static unsigned b_rng = 22222;
#define BOUNCE_W 640
#define BOUNCE_H 360

static unsigned b_rand(void)
{
    b_rng = b_rng * 1664525u + 1013904223u;
    return b_rng >> 8;
}

/* Respawn: random position on the top edge, thrown with a random
   direction vector and random force. Angle in [0,pi] => vy >= 0
   always: the ball is never thrown upward. */
static void bounce_spawn(void)
{
    float s, c;
    fast_sincosf(3.14159265f * (float)(b_rand() % 1000) / 1000.f, &s, &c);
    /* 1.8..3.5 m/s ~ 6.5..12.6 km/h, ~10 km/h average throw. */
    float spd = 1.8f + (float)(b_rand() % 1700) / 1000.f;
    b_x = 0.12f + (float)(b_rand() % 960) / 1000.f;   /* within [r, W-r] */
    b_y = 0.12f;
    b_vx = spd * c;
    b_vy = spd * s;
    /* Initial spin: a thrown ball arrives with topspin/backspin.
       Factor -0.5..1.0 x vx/r gives varied sliding vs near-roll. */
    b_w = (b_vx / 0.12f) * ((float)((int)(b_rand() % 150) - 50) / 100.f);
}

static void bounce_step(void)
{
    const float dt = 1.f / 60.f;
    /* Basketball (r=12 cm, m=0.62 kg) on compact concrete, SI units.
       Panel ~1.2x0.68 m; display scale ~1.6 px/mm applied at the end. */
    const float g = 9.81f;          /* m/s^2 */
    const float e = 0.85f;          /* restitution, ball on concrete ~0.8 */
    const float r = 0.12f;
    const float cd = 0.021f;        /* quadratic air drag, 1/m (Cd~0.5) */
    const float x0 = r, x1 = 1.2f - r, y0 = r, y1 = 0.675f - r;
    int floor_hit = 0;
    if (b_state == 2) {            /* hidden: park the box off-screen */
        sq_x = sq_y = 0.f;
        apply_box(W, 0, BOUNCE_W, BOUNCE_H);
        if (++b_hide > 30) {       /* ~0.5 s gone, then respawn on top */
            b_state = 0; b_slow = 0; b_rest = 0; sq_x = sq_y = 0.f; b_w = 0.f;
            bounce_spawn();
        }
        return;
    }
    if (b_state == 1) {            /* resting on the floor, stay visible */
        sq_x *= 0.9f; sq_y *= 0.9f;
        if (++b_rest > 45) {
            b_state = 2; b_hide = 0;
            /* Park off-screen NOW: otherwise this frame still renders
               the box at the rest spot but mask_circle skips rotation
               (state==2) — a one-frame "snap upright" before hide. */
            apply_box(W, 0, BOUNCE_W, BOUNCE_H);
        }
        return;
    }
    /* Rubber relax: squash decays ~10 frames after each impact. */
    sq_x *= 0.78f; sq_y *= 0.78f;
    /* Substeps so fast balls cannot tunnel through surfaces. */
    const int ns = 8;
    const float sdt = dt / ns;
    for (int i = 0; i < ns; i++) {
        /* Quadratic drag: a = -cd*|v|*v — preserves horizontal speed
           at low velocity like a real ball in air. */
        float sp = fsqrtf(b_vx * b_vx + b_vy * b_vy);
        float k = cd * sp * sdt;
        b_vx -= k * b_vx;
        b_vy -= k * b_vy;
        b_vy += g * sdt;
        b_x += b_vx * sdt;
        b_y += b_vy * sdt;
        if (b_x < x0) {
            b_x = x0;
            float imp = fabsf(b_vx) / 6.f; if (imp > 0.4f) imp = 0.4f;
            sq_x = imp; b_vx = -b_vx * e; b_vy *= 0.98f;
        } else if (b_x > x1) {
            b_x = x1;
            float imp = fabsf(b_vx) / 6.f; if (imp > 0.4f) imp = 0.4f;
            sq_x = imp; b_vx = -b_vx * e; b_vy *= 0.98f;
        }
        if (b_y < y0) {
            b_y = y0;
            float imp = fabsf(b_vy) / 6.f; if (imp > 0.4f) imp = 0.4f;
            sq_y = imp; b_vy = -b_vy * e; b_vx *= 0.98f;
        } else if (b_y > y1) {
            float impact = fabsf(b_vy);
            b_y = y1;
            b_vy = -b_vy * e;
            if (impact > 0.3f) {    /* real bounce: squash + scrub */
                float imp = impact / 6.f; if (imp > 0.4f) imp = 0.4f;
                sq_y = imp;
                b_vx *= 0.98f;      /* tangential scrub on impact */
            }
            floor_hit = 1;
            /* Dead zone: micro-bounces below ~0.3 m/s die instantly. */
            if (fabsf(b_vy) < 0.3f) b_vy = 0.f;
        }
    }
    /* Floor contact: friction couples slip into spin, then pure
       rolling with tiny rolling resistance — the ball keeps its
       horizontal inertia instead of dying on the floor. */
    if (floor_hit && b_vy == 0.f) {
        float slip = b_vx - b_w * r;
        if (fabsf(slip) > 0.02f) {
            /* Sliding: kinetic friction spins the ball up. For a
               sphere I~0.5mr^2 the slip splits ~1/3 to vx, ~2/3 to
               omega*r, decaying at ~4 m/s^2. */
            float sdec = fminf(fabsf(slip), 4.f * dt);
            float s = slip > 0.f ? 1.f : -1.f;
            b_vx -= s * sdec * 0.33f;
            b_w  += s * sdec * 0.67f / r;
        } else {
            /* Pure rolling: rolling resistance ~0.15 m/s^2. */
            float dec = 0.15f * dt;
            if (fabsf(b_w) <= dec / r) { b_vx = 0.f; b_w = 0.f; }
            else {
                float s = b_w > 0.f ? 1.f : -1.f;
                b_w -= s * dec / r;
                b_vx = b_w * r;
            }
        }
    }
    /* "Infinitesimally slow" = settled: |v| < 0.1 m/s for ~0.33 s. */
    if (b_vx * b_vx + b_vy * b_vy < 0.01f) {
        if (++b_slow > 20) { b_state = 1; b_rest = 0; b_w = 0.f; }
    } else b_slow = 0;
    /* Spin angle drives the in-plane video rotation. */
    b_angle += b_w * dt;
    if (b_angle > 6.2831853f) b_angle -= 6.2831853f;
    else if (b_angle < -6.2831853f) b_angle += 6.2831853f;
    /* Display: center px = m * ~1600 (panel ~1.2x0.68 m real size). */
    apply_box((int)(b_x * 1600.f) - BOUNCE_W / 2,
              (int)(b_y * 1600.f) - BOUNCE_H / 2,
              BOUNCE_W, BOUNCE_H);
}

static void poll_box(void)
{
    if (bounce_on) { bounce_step(); return; }
    /* ~5 us per frame: one open/read/close on a tiny file. */
    int fd = open("/tmp/ge-box", O_RDONLY);
    if (fd < 0) return;
    char buf[64];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return;
    buf[n] = 0;
    int x, y, w, h;
    if (sscanf(buf, "%d,%d,%d,%d", &x, &y, &w, &h) == 4)
        apply_box(x, y, w, h);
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
    ge_circle = getenv("GE_CIRCLE") != NULL;
    bounce_on = getenv("GE_BOUNCE") != NULL;
    if (bounce_on) ge_circle = 1;   /* the ball is a circle */
    if (bounce_on) {                /* first drop: top edge, random throw */
        b_state = 0; b_rest = b_hide = b_slow = 0; sq_x = sq_y = 0.f;
        bounce_spawn();
    }
    rip_amp = 0; rip_n = 10;
    const char *rp = getenv("GE_RIPPLE");
    if (rp) sscanf(rp, "%d,%d,%f", &rip_amp, &rip_n, &rip_speed);
    if (rip_amp < 0) rip_amp = 0;
    if (rip_n < 1) rip_n = 1;
    if (rip_amp > 0) {
        for (int i = 0; i < 512; i++) {
            float th = -3.14159265f + 6.2831853f * (float)i / 512.f;
            fast_sincosf((float)rip_n * th, &rip_ls[i], &rip_lc[i]);
        }
    }
    /* Destination box inside the fullscreen surface + visible source size.
       GE_BOX=x,y,w,h (default fullscreen); GE_SRCW/GE_SRCH = visible
       coded-frame crop (default 1920x1080). */
    box_x = box_y = 0; box_w = W; box_h = H;
    const char *gb = getenv("GE_BOX");
    if (gb) {
        int bx, by, bw, bh;
        if (sscanf(gb, "%d,%d,%d,%d", &bx, &by, &bw, &bh) == 4)
            apply_box(bx, by, bw, bh);
    }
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
        /* Debug path: decode continues with no overlay. Still release
           the handles — renderer.* is never armed, ge_close can't. */
        if (layer) { layer->Release(layer); layer = NULL; }
        if (dfb) { dfb->Release(dfb); dfb = NULL; }
        return 0;
    }
    if (dfb_check(layer->GetSurface(layer, &win_surface), "layer GetSurface"))
        goto fail_open;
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
        goto fail_open;
    win_pixels = p;
    win_surface->Unlock(win_surface);
    win_pixels = NULL;
    if (surf_w < W || surf_h < H || win_stride < (int)(W * 4)) {
        goto fail_open;
    }
    renderer.directfb = dfb;
    renderer.layer = layer;
    renderer.window = NULL;
    renderer.surface = win_surface;
    bands_start();
    render_run = 1;
    if (!pthread_create(&render_thread, NULL, render_loop, NULL))
        render_started = 1;
    if (!render_started)
        goto fail_open;
    return 0;

fail_open:
    /* Release everything acquired so far: dfb/layer handles (incl. any
       coop level and mode change already applied) and the surface.
       ge_close cannot see them — renderer.* is only armed on success. */
    if (win_surface) { win_surface->Release(win_surface); win_surface = NULL; }
    if (layer) { layer->Release(layer); layer = NULL; }
    if (dfb) { dfb->Release(dfb); dfb = NULL; }
    return -1;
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
    /* Stop and reap the band workers, then free their buffers. They
       sleep on their condvars, so waking with go=1 + bands_stop makes
       each exit at its next check. Only threads that were actually
       created are joined (thread==0 marks the unstarted ones). */
    if (bands_started) {
        bands_stop = 1;
        for (int i = 0; i < NBAND; i++) {
            pthread_mutex_lock(&bands[i].mutex);
            bands[i].go = 1;
            pthread_cond_broadcast(&bands[i].cond);
            pthread_mutex_unlock(&bands[i].mutex);
        }
        for (int i = 0; i < NBAND; i++) {
            if (bands[i].thread) {
                pthread_join(bands[i].thread, NULL);
                bands[i].thread = 0;
            }
        }
        bands_started = 0;
        bands_stop = 0;
    }
    for (int i = 0; i < NBAND; i++) {
        free(bands[i].win);
        bands[i].win = NULL;
    }
    free(det_y);  det_y = NULL;
    free(det_uv); det_uv = NULL;
    free(rot_tmp); rot_tmp = NULL; rot_tmp_sz = 0;
    free(fb_win); fb_win = NULL;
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
