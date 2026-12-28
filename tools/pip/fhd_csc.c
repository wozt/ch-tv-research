/* NEON BT.709 limited-range tiled-YUV to ARGB converter for the 1080p60
   DirectFB direct-write pipeline. Processes 16 pixels (one tile chunk) per
   iteration pair-of-rows, matching the verified tile geometry in fhd_ge.c. */

#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

unsigned char g_csc_alpha = 255;

/* Convert one row-pair segment of 16 pixels. y0/y1: 16 luma bytes each,
   uv: 16 interleaved chroma bytes (U0V0..U7V7). dst0/dst1: 16 ARGB pixels. */
static inline void convert16(const uint8_t *y0, const uint8_t *y1, const uint8_t *uv,
                             uint8_t *dst0, uint8_t *dst1)
{
    const int16x8_t sub16 = vdupq_n_s16(16);
    const int16x8_t sub128 = vdupq_n_s16(128);
    /* load and widen chroma: deinterleave UV pairs, duplicate for pixel pairs */
    uint8x8x2_t uvp = vld2_u8(uv);           /* uvp.val[0]=U0..U7 val[1]=V0..V7 */
    uint8x8_t uu = vzip_u8(uvp.val[0], uvp.val[0]).val[0];
    uint8x8_t vv = vzip_u8(uvp.val[1], uvp.val[1]).val[0];
    uint8x8_t uu2 = vzip_u8(uvp.val[0], uvp.val[0]).val[1];
    uint8x8_t vv2 = vzip_u8(uvp.val[1], uvp.val[1]).val[1];
    int16x8_t u_lo = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(uu)), sub128);
    int16x8_t u_hi = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(uu2)), sub128);
    int16x8_t v_lo = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(vv)), sub128);
    int16x8_t v_hi = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(vv2)), sub128);

    for (int half = 0; half < 2; half++) {
        /* process 8 pixels per half: rows share chroma */
        int16x8_t u = half ? u_hi : u_lo;
        int16x8_t v = half ? v_hi : v_lo;
        int16x8_t cr_r = vmulq_n_s16(v, 115);   /* 1.793*64 */
        int16x8_t cr_g = vaddq_s16(vmulq_n_s16(u, 14), vmulq_n_s16(v, 34));
        int16x8_t cr_b = vmulq_n_s16(u, 135);   /* 2.115*64 */
        uint8x8_t rgb[2][3];
        for (int row = 0; row < 2; row++) {
            const uint8_t *ys = row ? y1 : y0;
            uint8x8_t yb = vld1_u8(ys + half * 8);
            int16x8_t yw = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(yb)), sub16);
            int16x8_t c = vmulq_n_s16(yw, 74);  /* 1.164*64 */
            int16x8_t r = vshrq_n_s16(vaddq_s16(c, cr_r), 6);
            int16x8_t g = vshrq_n_s16(vsubq_s16(c, cr_g), 6);
            int16x8_t b = vshrq_n_s16(vaddq_s16(c, cr_b), 6);
            rgb[row][0] = vqmovun_s16(b);
            rgb[row][1] = vqmovun_s16(g);
            rgb[row][2] = vqmovun_s16(r);
        }
        /* interleave B,G,R,A into memory order for little-endian ARGB32 */
        uint8x8_t alpha = vdup_n_u8(g_csc_alpha);
        for (int row = 0; row < 2; row++) {
            uint8x8x2_t bg = vzip_u8(rgb[row][0], rgb[row][1]);
            uint8x8x2_t ra = vzip_u8(rgb[row][2], alpha);
            uint16x4x2_t lo = vzip_u16(vreinterpret_u16_u8(bg.val[0]), vreinterpret_u16_u8(ra.val[0]));
            uint16x4x2_t hi = vzip_u16(vreinterpret_u16_u8(bg.val[1]), vreinterpret_u16_u8(ra.val[1]));
            uint8_t *d = (row ? dst1 : dst0) + half * 32;
            vst1_u8(d, vreinterpret_u8_u16(lo.val[0]));
            vst1_u8(d + 8, vreinterpret_u8_u16(lo.val[1]));
            vst1_u8(d + 16, vreinterpret_u8_u16(hi.val[0]));
            vst1_u8(d + 24, vreinterpret_u8_u16(hi.val[1]));
        }
    }
}

/* Convert a full frame: tiled semi-planar input, row-major ARGB output.
   Same tile geometry as the verified YUY2 pack. */
void csc_rows(uint8_t *dst, unsigned stride, const uint8_t *y, const uint8_t *uv,
              unsigned width, unsigned pitch, unsigned row0, unsigned row1)
{
    for (unsigned row = row0; row < row1; row += 2) {
        const unsigned tr = row / 32;
        const unsigned ri = row % 32;
        const uint8_t *lb = y + tr * 32 * pitch + ri * 16;
        const uint8_t *cb = uv + (tr / 2) * 32 * pitch + (tr % 2) * 256 + ri * 8;
        uint8_t *d0 = dst + row * stride;
        uint8_t *d1 = d0 + stride;
        for (unsigned x = 0; x < width; x += 16)
            convert16(lb + x * 32, lb + x * 32 + 16, cb + x * 32, d0 + x * 4, d1 + x * 4);
    }
}

void csc_frame(uint8_t *dst, unsigned stride, const uint8_t *y, const uint8_t *uv,
               unsigned width, unsigned height, unsigned pitch)
{
    csc_rows(dst, stride, y, uv, width, pitch, 0, height);
}

/* ------------------------------------------------------------------ */
/* General-geometry path: detile the coded tiled-YUV frame into linear */
/* planes, scale to the destination box, then CSC into ARGB.           */
/* ------------------------------------------------------------------ */

/* Luma sample (px,py) in the 16x32 tiled layout shared by luma and the
   interleaved chroma plane (band stride = pitch * 32 bytes). */
#define TILED_LUMA(plane, pitch, px, py) \
    ((plane) + (size_t)((py) / 32U) * (size_t)(pitch) * 32U + \
     (size_t)((px) / 16U) * 512U + (size_t)((py) % 32U) * 16U + ((px) & 15U))
/* Interleaved UV pair for chroma sample (cx,cy); +0 = U, +1 = V. */
#define TILED_CHROMA(plane, pitch, cx, cy) \
    ((plane) + (size_t)((cy) / 32U) * (size_t)(pitch) * 32U + \
     (size_t)((cx) / 8U) * 512U + (size_t)((cy) % 32U) * 16U + (((cx) & 7U) * 2U))

/* Detile only luma rows [py0,py1) (even-aligned) plus the chroma rows that
   cover them. Rows outside the range are left untouched so parallel band
   workers can own disjoint slices; overlapping margins between bands write
   identical bytes and are benign. */
void detile_i420_rows(const uint8_t *yl, const uint8_t *uvl, unsigned pitch,
                      unsigned vw, unsigned vh, uint8_t *y, uint8_t *uv,
                      unsigned py0, unsigned py1)
{
    if (py0 >= vh) return;
    if (py1 > vh) py1 = vh;
    py0 &= ~1U;
    py1 &= ~1U;
    if (py1 <= py0) return;
    for (unsigned py = py0; py < py1; py++) {
        const uint8_t *srow = yl + (size_t)(py / 32U) * pitch * 32U +
                              (size_t)(py % 32U) * 16U;
        uint8_t *d = y + (size_t)py * vw;
        for (unsigned px = 0; px < vw; px += 16) {
            unsigned n = vw - px < 16 ? vw - px : 16;
            const uint8_t *t = srow + (size_t)(px / 16U) * 512U + (px & 15U);
            /* fast path: full 16-byte tile chunk */
            if (n == 16 && !(px & 15U))
                memcpy(d + px, t, 16);
            else
                for (unsigned i = 0; i < n; i++)
                    d[px + i] = t[i];
        }
    }
    unsigned cy0 = py0 / 2U;
    if (cy0) cy0--;
    unsigned cy1 = py1 / 2U + 2U;
    if (cy1 > vh / 2U) cy1 = vh / 2U;
    if (cy1 <= cy0) return;
    for (unsigned cy = cy0; cy < cy1; cy++) {
        const uint8_t *srow = uvl + (size_t)(cy / 32U) * pitch * 32U +
                              (size_t)(cy % 32U) * 16U;
        uint8_t *d = uv + (size_t)cy * vw;   /* vw bytes = vw/2 interleaved pairs */
        for (unsigned cx = 0; cx < vw / 2U; cx += 8) {
            unsigned n = vw / 2U - cx < 8 ? vw / 2U - cx : 8;
            const uint8_t *t = srow + (size_t)(cx / 8U) * 512U + (cx & 7U) * 2U;
            if (n == 8 && !(cx & 7U))
                memcpy(d + cx * 2U, t, 16);
            else
                for (unsigned i = 0; i < n; i++) {
                    d[(cx + i) * 2U] = t[i * 2U];
                    d[(cx + i) * 2U + 1U] = t[i * 2U + 1U];
                }
        }
    }
}

void detile_i420(const uint8_t *yl, const uint8_t *uvl, unsigned pitch,
                 unsigned vw, unsigned vh, uint8_t *y, uint8_t *uv)
{
    detile_i420_rows(yl, uvl, pitch, vw, vh, y, uv, 0, vh);
}

/* Precomputed dst->src horizontal mapping (16.16 fixed point). The x
   positions are identical for every output row, so scale_prep() builds the
   tables once per geometry and scale_rows() reuses them for all rows and
   all band workers. */
#define SCALE_MAX_D 4096
#define SCALE_MAX_C 2048
static uint16_t sx0_tab[SCALE_MAX_D], sx1_tab[SCALE_MAX_D], sfx_tab[SCALE_MAX_D];
static uint16_t scx0_tab[SCALE_MAX_C], scx1_tab[SCALE_MAX_C], scfx_tab[SCALE_MAX_C];
/* Nearest-neighbor source indices for large-output geometry. */
static uint16_t nnx_tab[SCALE_MAX_D], nncx_tab[SCALE_MAX_C];
static int nn_ok;
static unsigned prep_sw, prep_sh, prep_dw, prep_dh;

void scale_prep(unsigned sw, unsigned sh, unsigned dw, unsigned dh)
{
    if (prep_sw == sw && prep_sh == sh && prep_dw == dw && prep_dh == dh)
        return;
    prep_sw = sw; prep_sh = sh; prep_dw = dw; prep_dh = dh;
    nn_ok = 0;
    if (dw > SCALE_MAX_D || dw / 2U > SCALE_MAX_C) return;
    const unsigned step_x = (sw << 16) / dw;
    unsigned pos = 0;
    for (unsigned x = 0; x < dw; x++) {
        unsigned x0 = pos >> 16;
        unsigned x1 = x0 + 1 < sw ? x0 + 1 : x0;
        sx0_tab[x] = (uint16_t)x0;
        sx1_tab[x] = (uint16_t)x1;
        sfx_tab[x] = (uint16_t)(pos & 0xFFFFU);
        pos += step_x;
    }
    const unsigned cw = dw / 2U, scw = sw / 2U;
    const unsigned cstep = (scw << 16) / cw;
    unsigned cpos = 0;
    for (unsigned x = 0; x < cw; x++) {
        unsigned x0 = cpos >> 16;
        unsigned x1 = x0 + 1 < scw ? x0 + 1 : x0;
        scx0_tab[x] = (uint16_t)x0;
        scx1_tab[x] = (uint16_t)x1;
        scfx_tab[x] = (uint16_t)(cpos & 0xFFFFU);
        cpos += cstep;
    }
    /* Nearest-neighbor is the default scaler at every output size: it
       holds the panel's 59.94 Hz even at fullscreen on the Cortex-A5
       and is visually acceptable per user validation. The bilinear
       path (scale_rows_neon) stays reachable via GE_BILINEAR=1 for
       quality comparisons. */
    nn_ok = dw && dh && !getenv("GE_BILINEAR");
    if (nn_ok) {
        for (unsigned x = 0; x < dw; x++)
            nnx_tab[x] = (uint16_t)(((uint64_t)x * sw) / dw);
        for (unsigned x = 0; x < cw; x++)
            nncx_tab[x] = (uint16_t)(((uint64_t)x * (sw / 2U)) / cw);
    }
}
int scale_prep_nn_ok(void) { return nn_ok; }

/* Bilinear scale on LINEAR (detiled) planes: the source rows are contiguous, so the two
   horizontal taps of each output pixel are adjacent bytes: one u16 load
   yields both luma taps, one u32 load both chroma UV pairs. Rows outside
   [row0,row1) are left untouched for parallel band workers. Requires
   scale_prep() for this geometry; the last ~16 outputs stay scalar
   because paired loads are only valid while the second tap is the
   adjacent byte (fails only at the last source pixel / row edge). */
void scale_rows_neon(const uint8_t *sy, const uint8_t *suv, unsigned sw, unsigned sh,
                     uint8_t *dy, uint8_t *duv, unsigned dw, unsigned dh,
                     unsigned row0, unsigned row1)
{
    const uint16_t *restrict sx0 = sx0_tab;
    const uint16_t *restrict sx1 = sx1_tab;
    const uint16_t *restrict sfx = sfx_tab;
    const uint16_t *restrict scx0 = scx0_tab;
    const uint16_t *restrict scx1 = scx1_tab;
    const uint16_t *restrict scfx = scfx_tab;
    if (row1 > dh) row1 = dh;
    if (row0 >= row1) return;
    if (dw > SCALE_MAX_D || dw / 2U > SCALE_MAX_C ||
        prep_sw != sw || prep_sh != sh || prep_dw != dw || prep_dh != dh)
        return;
    const unsigned step_y = (sh << 16) / dh;
    const unsigned step_cy = ((sh / 2U) << 16) / (dh / 2U);
    const unsigned cw = dw / 2U;
    const unsigned xn = dw >= 24 ? (dw - 16) & ~7U : 0;
    const unsigned cn = cw >= 24 ? (cw - 8) & ~7U : 0;
    for (unsigned y = row0; y < row1; y++) {
        unsigned pos_y = (unsigned)(((uint64_t)y * step_y));
        unsigned sy0 = pos_y >> 16;
        unsigned fy = pos_y & 0xFFFFU;
        unsigned sy1 = sy0 + 1 < sh ? sy0 + 1 : sy0;
        const uint8_t *r0 = sy + (size_t)sy0 * sw;
        const uint8_t *r1 = sy + (size_t)sy1 * sw;
        /* dst rows are indexed relative to row0: callers may pass a small
           per-band window holding only the rows they will consume next. */
        uint8_t *dr = dy + (size_t)(y - row0) * dw;
        if (fy == 0 || sy0 == sy1) {
            unsigned x = 0;
            for (; x + 8 <= xn; x += 8) {
                /* u16 paired loads: lo byte = x0 tap, hi byte = x1 tap.
                   vmovn narrows both taps in one NEON op each. */
                uint16_t w[8];
                for (int i = 0; i < 8; i++)
                    memcpy(&w[i], r0 + sx0[x + i], 2);
                uint16x8_t vw = vld1q_u16(w);
                uint16x8_t fv = vld1q_u16(sfx + x);
                int16x8_t f16 = vreinterpretq_s16_u16(vshrq_n_u16(fv, 1));
                int16x8_t va = vreinterpretq_s16_u16(vmovl_u8(vmovn_u16(vw)));
                int16x8_t vb = vreinterpretq_s16_u16(vmovl_u8(vmovn_u16(vshrq_n_u16(vw, 8))));
                int16x8_t h = vaddq_s16(va, vqdmulhq_s16(vsubq_s16(vb, va), f16));
                vst1_u8(dr + x, vqmovun_s16(h));
            }
            for (; x < dw; x++) {
                int f = sfx[x];
                int a = r0[sx0[x]];
                int b = sx1[x] == sx0[x] ? a : r0[sx1[x]];
                dr[x] = (uint8_t)(a + (((b - a) * f) >> 16));
            }
        } else {
            unsigned x = 0;
            for (; x + 8 <= xn; x += 8) {
                uint16_t w0[8], w1[8];
                for (int i = 0; i < 8; i++) {
                    memcpy(&w0[i], r0 + sx0[x + i], 2);
                    memcpy(&w1[i], r1 + sx0[x + i], 2);
                }
                uint16x8_t v0 = vld1q_u16(w0), v1 = vld1q_u16(w1);
                uint16x8_t fv = vld1q_u16(sfx + x);
                int16x8_t f16 = vreinterpretq_s16_u16(vshrq_n_u16(fv, 1));
                int16x8_t va0 = vreinterpretq_s16_u16(vmovl_u8(vmovn_u16(v0)));
                int16x8_t vb0 = vreinterpretq_s16_u16(vmovl_u8(vmovn_u16(vshrq_n_u16(v0, 8))));
                int16x8_t va1 = vreinterpretq_s16_u16(vmovl_u8(vmovn_u16(v1)));
                int16x8_t vb1 = vreinterpretq_s16_u16(vmovl_u8(vmovn_u16(vshrq_n_u16(v1, 8))));
                int16x8_t h0 = vaddq_s16(va0, vqdmulhq_s16(vsubq_s16(vb0, va0), f16));
                int16x8_t h1 = vaddq_s16(va1, vqdmulhq_s16(vsubq_s16(vb1, va1), f16));
                int16x8_t fyv = vdupq_n_s16((int16_t)(fy >> 1));
                int16x8_t out = vaddq_s16(h0, vqdmulhq_s16(vsubq_s16(h1, h0), fyv));
                vst1_u8(dr + x, vqmovun_s16(out));
            }
            uint8_t t0[SCALE_MAX_D], t1[SCALE_MAX_D];
            unsigned xs = xn;
            for (; xs < dw; xs++) {
                int f = sfx[xs];
                int a0 = r0[sx0[xs]], b0 = sx1[xs] == sx0[xs] ? a0 : r0[sx1[xs]];
                int a1 = r1[sx0[xs]], b1 = sx1[xs] == sx0[xs] ? a1 : r1[sx1[xs]];
                t0[xs] = (uint8_t)(a0 + (((b0 - a0) * f) >> 16));
                t1[xs] = (uint8_t)(a1 + (((b1 - a1) * f) >> 16));
            }
            for (xs = xn; xs < dw; xs++)
                dr[xs] = (uint8_t)(t0[xs] + (((int)t1[xs] - (int)t0[xs]) * (int)fy >> 16));
        }
        /* chroma: one output row per 2 luma rows */
        if (!(y & 1U)) {
            unsigned cy = y / 2U;
            unsigned pos_cy = (unsigned)(((uint64_t)cy * step_cy));
            unsigned cy0 = pos_cy >> 16;
            unsigned fcy = pos_cy & 0xFFFFU;
            unsigned cy1 = cy0 + 1 < sh / 2U ? cy0 + 1 : cy0;
            const uint8_t *c0 = suv + (size_t)cy0 * sw;
            const uint8_t *c1 = suv + (size_t)cy1 * sw;
            uint8_t *dc = duv + (size_t)(cy - row0 / 2U) * dw;
            int vert = fcy != 0;
            const uint16x8_t maskff = vdupq_n_u16(0xFF);
            const int16x8_t fcyv = vdupq_n_s16((int16_t)(fcy >> 1));
            unsigned x = 0;
            for (; x + 8 <= cn; x += 8) {
                uint16_t g00[8], g01[8], g10[8], g11[8];
                for (int i = 0; i < 8; i++) {
                    unsigned o = (unsigned)scx0[x + i] * 2U;
                    uint32_t w0, w1;
                    memcpy(&w0, c0 + o, 4);
                    memcpy(&w1, c1 + o, 4);
                    g00[i] = (uint16_t)w0;
                    g01[i] = (uint16_t)(w0 >> 16);
                    g10[i] = (uint16_t)w1;
                    g11[i] = (uint16_t)(w1 >> 16);
                }
                int16x8_t f16 = vreinterpretq_s16_u16(
                    vshrq_n_u16(vld1q_u16(scfx + x), 1));
#define CHROMA_COMP(gA, gB, gC, gD, OUT) do { \
                uint16x8_t wA = vld1q_u16(gA), wB = vld1q_u16(gB); \
                uint16x8_t wC = vld1q_u16(gC), wD = vld1q_u16(gD); \
                int16x8_t a0 = vreinterpretq_s16_u16(vandq_u16(wA, maskff)); \
                int16x8_t b0 = vreinterpretq_s16_u16(vandq_u16(wB, maskff)); \
                int16x8_t va = vaddq_s16(a0, vqdmulhq_s16(vsubq_s16(b0, a0), f16)); \
                if (vert) { \
                    int16x8_t a1 = vreinterpretq_s16_u16(vandq_u16(wC, maskff)); \
                    int16x8_t b1 = vreinterpretq_s16_u16(vandq_u16(wD, maskff)); \
                    int16x8_t vb = vaddq_s16(a1, vqdmulhq_s16(vsubq_s16(b1, a1), f16)); \
                    va = vaddq_s16(va, vqdmulhq_s16(vsubq_s16(vb, va), fcyv)); \
                } \
                OUT = va; \
            } while (0)
                int16x8_t ou, ov;
                CHROMA_COMP(g00, g01, g10, g11, ou);
#undef CHROMA_COMP
#define CHROMA_COMPV(gA, gB, gC, gD, OUT) do { \
                uint16x8_t wA = vld1q_u16(gA), wB = vld1q_u16(gB); \
                uint16x8_t wC = vld1q_u16(gC), wD = vld1q_u16(gD); \
                int16x8_t a0 = vreinterpretq_s16_u16(vshrq_n_u16(wA, 8)); \
                int16x8_t b0 = vreinterpretq_s16_u16(vshrq_n_u16(wB, 8)); \
                int16x8_t va = vaddq_s16(a0, vqdmulhq_s16(vsubq_s16(b0, a0), f16)); \
                if (vert) { \
                    int16x8_t a1 = vreinterpretq_s16_u16(vshrq_n_u16(wC, 8)); \
                    int16x8_t b1 = vreinterpretq_s16_u16(vshrq_n_u16(wD, 8)); \
                    int16x8_t vb = vaddq_s16(a1, vqdmulhq_s16(vsubq_s16(b1, a1), f16)); \
                    va = vaddq_s16(va, vqdmulhq_s16(vsubq_s16(vb, va), fcyv)); \
                } \
                OUT = va; \
            } while (0)
                CHROMA_COMPV(g00, g01, g10, g11, ov);
                uint8x8_t nu = vqmovun_s16(ou), nv = vqmovun_s16(ov);
                uint8x8x2_t zz = vzip_u8(nu, nv);
                uint8_t *dcp = dc + (size_t)x * 2U;
                vst1_u8(dcp, zz.val[0]);
                vst1_u8(dcp + 8, zz.val[1]);
            }
            for (; x < cw; x++) {
                int f = scfx[x];
                unsigned o0 = (unsigned)scx0[x] * 2U, o1 = (unsigned)scx1[x] * 2U;
                const uint8_t *p0 = c0 + o0, *p1 = c0 + o1;
                const uint8_t *q0 = c1 + o0, *q1 = c1 + o1;
                for (unsigned k = 0; k < 2; k++) {
                    int va = p0[k] + (((int)p1[k] - p0[k]) * f >> 16);
                    if (vert) {
                        int vb = q0[k] + (((int)q1[k] - q0[k]) * f >> 16);
                        va += (((vb - va) * (int)fcy) >> 16);
                    }
                    dc[x * 2 + k] = (uint8_t)va;
                }
            }
        }
    }
}

/* CSC one row pair from LINEAR scaled planes into ARGB. y0/y1: dw luma
   bytes each; uv: dw bytes = dw/2 interleaved UV pairs (4:2:0, each pair
   serves 2 horizontal pixels). dst0/dst1 point at the first destination
   pixel; row stride is applied by the caller via the pointers. */
void csc_rows_lin(uint8_t *dst0, uint8_t *dst1,
                  const uint8_t *y0, const uint8_t *y1, const uint8_t *uv,
                  unsigned width)
{
    for (unsigned x = 0; x < width; x += 16) {
        unsigned n = width - x < 16 ? width - x : 16;
        if (n == 16)
            convert16(y0 + x, y1 + x, uv + x, dst0 + x * 4, dst1 + x * 4);
        else
            for (unsigned i = 0; i < n; i++) {
                /* scalar fallback for narrow tails */
                unsigned cx = (x + i) & ~1U;
                uint8_t yy0 = y0[x + i], yy1 = y1[x + i];
                uint8_t u = uv[cx], v = uv[cx + 1];
                int r = ((yy0 - 16) * 74 + (v - 128) * 115 + 512) >> 6;
                int g = ((yy0 - 16) * 74 - ((u - 128) * 14 + (v - 128) * 34) + 512) >> 6;
                int b = ((yy0 - 16) * 74 + (u - 128) * 135 + 512) >> 6;
                if (r < 0) r = 0; if (r > 255) r = 255;
                if (g < 0) g = 0; if (g > 255) g = 255;
                if (b < 0) b = 0; if (b > 255) b = 255;
                uint8_t *d0 = dst0 + (x + i) * 4, *d1 = dst1 + (x + i) * 4;
                d0[0] = (uint8_t)b; d0[1] = (uint8_t)g; d0[2] = (uint8_t)r; d0[3] = g_csc_alpha;
                int r1 = ((yy1 - 16) * 74 + (v - 128) * 115 + 512) >> 6;
                int g1 = ((yy1 - 16) * 74 - ((u - 128) * 14 + (v - 128) * 34) + 512) >> 6;
                int b1 = ((yy1 - 16) * 74 + (u - 128) * 135 + 512) >> 6;
                if (r1 < 0) r1 = 0; if (r1 > 255) r1 = 255;
                if (g1 < 0) g1 = 0; if (g1 > 255) g1 = 255;
                if (b1 < 0) b1 = 0; if (b1 > 255) b1 = 255;
                d1[0] = (uint8_t)b1; d1[1] = (uint8_t)g1; d1[2] = (uint8_t)r1; d1[3] = g_csc_alpha;
            }
    }
}

/* Nearest-neighbor scale for near-identity geometry (scale_prep_nn_ok):
   one source row per output row, one source tap per output pixel — half
   the gathers of the bilinear path and half the source rows read.
   Same dst-relative-to-row0 window convention as scale_rows_neon. */
void scale_rows_nn(const uint8_t *sy, const uint8_t *suv, unsigned sw, unsigned sh,
                   uint8_t *dy, uint8_t *duv, unsigned dw, unsigned dh,
                   unsigned row0, unsigned row1)
{
    const uint16_t *restrict nnx = nnx_tab;
    const uint16_t *restrict nncx = nncx_tab;
    if (row1 > dh) row1 = dh;
    if (row0 >= row1 || !nn_ok) return;
    if (dw > SCALE_MAX_D || dw / 2U > SCALE_MAX_C ||
        prep_sw != sw || prep_sh != sh || prep_dw != dw || prep_dh != dh)
        return;
    const unsigned cw = dw / 2U;
    for (unsigned y = row0; y < row1; y++) {
        unsigned syy = (unsigned)(((uint64_t)y * sh) / dh);
        if (syy >= sh) syy = sh - 1U;
        const uint8_t *r0 = sy + (size_t)syy * sw;
        uint8_t *dr = dy + (size_t)(y - row0) * dw;
        unsigned x = 0;
        for (; x + 16 <= dw; x += 16) {
            uint8_t a[16];
            for (int i = 0; i < 16; i++) a[i] = r0[nnx[x + i]];
            vst1q_u8(dr + x, vld1q_u8(a));
        }
        for (; x < dw; x++) dr[x] = r0[nnx[x]];
        if (!(y & 1U)) {
            unsigned cy = y / 2U;
            unsigned cys = (unsigned)(((uint64_t)cy * (sh / 2U)) / (dh / 2U));
            if (cys >= sh / 2U) cys = sh / 2U - 1U;
            const uint8_t *c0 = suv + (size_t)cys * sw;
            uint8_t *dc = duv + (size_t)(cy - row0 / 2U) * dw;
            uint16_t *d16 = (uint16_t *)dc;
            x = 0;
            for (; x + 8 <= cw; x += 8) {
                uint16_t c[8];
                for (int i = 0; i < 8; i++)
                    memcpy(&c[i], c0 + (size_t)nncx[x + i] * 2U, 2);
                /* 128-bit load/store: the 64-bit vld1_u16/vst1_u16 pair is
                   miscompiled by this GCC (writes only half the pairs). */
                vst1q_u16(d16 + x, vld1q_u16(c));
            }
            for (; x < cw; x++)
                memcpy(dc + (size_t)x * 2U, c0 + (size_t)nncx[x] * 2U, 2);
        }
    }
}
