/* NEON BT.709 limited-range tiled-YUV to ARGB converter for the 1080p60
   DirectFB direct-write pipeline. Processes 16 pixels (one tile chunk) per
   iteration pair-of-rows, matching the verified tile geometry in fhd_ge.c. */
#pragma GCC target("fpu=neon")
#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>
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
/* Same taps expressed as byte offsets inside the 16x32 tiled layout:
   luma px -> (px>>4)*512 + (px&15); chroma pair -> (idx>>3)*512 + (idx&7)*2.
   Valid for sw <= 2048 (offsets stay < 64K). */
static uint16_t tx0_tab[SCALE_MAX_D], tx1_tab[SCALE_MAX_D];
static uint16_t tc0_tab[SCALE_MAX_C], tc1_tab[SCALE_MAX_C];
/* Packed tap pairs: one 32-bit table load yields both src offsets. */
static uint32_t ptx_tab[SCALE_MAX_D];
static uint32_t ptc_tab[SCALE_MAX_C];
static unsigned prep_sw, prep_sh, prep_dw, prep_dh;
static int prep_tiled_ok;

void scale_prep(unsigned sw, unsigned sh, unsigned dw, unsigned dh)
{
    if (prep_sw == sw && prep_sh == sh && prep_dw == dw && prep_dh == dh)
        return;
    prep_sw = sw; prep_sh = sh; prep_dw = dw; prep_dh = dh;
    prep_tiled_ok = 0;
    if (dw > SCALE_MAX_D || dw / 2U > SCALE_MAX_C) return;
    const unsigned step_x = (sw << 16) / dw;
    unsigned pos = 0;
    for (unsigned x = 0; x < dw; x++) {
        unsigned x0 = pos >> 16;
        unsigned x1 = x0 + 1 < sw ? x0 + 1 : x0;
        sx0_tab[x] = (uint16_t)x0;
        sx1_tab[x] = (uint16_t)x1;
        sfx_tab[x] = (uint16_t)(pos & 0xFFFFU);
        tx0_tab[x] = (uint16_t)(((x0 >> 4) << 9) + (x0 & 15U));
        tx1_tab[x] = (uint16_t)(((x1 >> 4) << 9) + (x1 & 15U));
        ptx_tab[x] = (uint32_t)tx0_tab[x] | ((uint32_t)tx1_tab[x] << 16);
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
        tc0_tab[x] = (uint16_t)(((x0 >> 3) << 9) + (x0 & 7U) * 2U);
        tc1_tab[x] = (uint16_t)(((x1 >> 3) << 9) + (x1 & 7U) * 2U);
        ptc_tab[x] = (uint32_t)tc0_tab[x] | ((uint32_t)tc1_tab[x] << 16);
        cpos += cstep;
    }
    prep_tiled_ok = sw <= 2048;
}

/* Scale detiled planes (sw x sh visible, uv interleaved sw bytes/row) into
   box-sized planes (dw x dh) for destination rows [row0, row1). dy/duv are
   the FULL box buffers; rows outside the range are left untouched so
   parallel band workers can own disjoint slices. row0/row1 must be even.
   scale_prep() must have been called for this geometry. */
void scale_rows(const uint8_t *sy, const uint8_t *suv, unsigned sw, unsigned sh,
                uint8_t *dy, uint8_t *duv, unsigned dw, unsigned dh,
                unsigned row0, unsigned row1)
{
    if (row1 > dh) row1 = dh;
    if (row0 >= row1) return;
    if (dw > SCALE_MAX_D || dw / 2U > SCALE_MAX_C ||
        prep_sw != sw || prep_sh != sh || prep_dw != dw || prep_dh != dh)
        return;
    const unsigned step_y = (sh << 16) / dh;
    const unsigned step_cy = ((sh / 2U) << 16) / (dh / 2U);
    const unsigned cw = dw / 2U;
    uint8_t t0[SCALE_MAX_D], t1[SCALE_MAX_D];
    for (unsigned y = row0; y < row1; y++) {
        unsigned pos_y = (unsigned)(((uint64_t)y * step_y));
        unsigned sy0 = pos_y >> 16;
        unsigned fy = pos_y & 0xFFFFU;
        unsigned sy1 = sy0 + 1 < sh ? sy0 + 1 : sy0;
        const uint8_t *r0 = sy + (size_t)sy0 * sw;
        const uint8_t *r1 = sy + (size_t)sy1 * sw;
        uint8_t *dr = dy + (size_t)y * dw;
        if (fy == 0 || sy0 == sy1) {
            for (unsigned x = 0; x < dw; x++) {
                unsigned x0 = sx0_tab[x], x1 = sx1_tab[x];
                int f = sfx_tab[x];
                int a = r0[x0];
                dr[x] = (uint8_t)(a + (((int)r0[x1] - a) * f >> 16));
            }
        } else {
            for (unsigned x = 0; x < dw; x++) {
                unsigned x0 = sx0_tab[x], x1 = sx1_tab[x];
                int f = sfx_tab[x];
                int a0 = r0[x0], b0 = r0[x1];
                int a1 = r1[x0], b1 = r1[x1];
                t0[x] = (uint8_t)(a0 + (((b0 - a0) * f) >> 16));
                t1[x] = (uint8_t)(a1 + (((b1 - a1) * f) >> 16));
            }
            for (unsigned x = 0; x < dw; x++)
                dr[x] = (uint8_t)(t0[x] + (((int)t1[x] - t0[x]) * (int)fy >> 16));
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
            uint8_t *dc = duv + (size_t)cy * dw;
            int vert = cy0 != cy1;
            for (unsigned x = 0; x < cw; x++) {
                unsigned x0 = scx0_tab[x] * 2U, x1 = scx1_tab[x] * 2U;
                int f = scfx_tab[x];
                const uint8_t *p0 = c0 + x0, *p1 = c0 + x1;
                const uint8_t *q0 = c1 + x0, *q1 = c1 + x1;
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

/* Same bilinear scale as scale_rows() but reading the source DIRECTLY in
   the 16x32 tiled layout: no detile pass, no intermediate planes. Row
   bases are computed per output row; per-pixel taps use the precomputed
   tiled byte offsets. Requires prep_tiled_ok (sw <= 2048). */
static inline const uint8_t *tile_row(const uint8_t *plane, unsigned pitch,
                                      unsigned p)
{
    return plane + (size_t)(p / 32U) * pitch * 32U + (size_t)(p % 32U) * 16U;
}

/* Gather 8 luma taps for dst pixels [x, x+8): two src rows, two x taps.
   ptx packs both tile offsets in one u32. */
static inline void gather8(const uint8_t *r, const uint32_t *t,
                           uint8_t *o0, uint8_t *o1)
{
    for (int i = 0; i < 8; i++) {
        uint32_t p = t[i];
        o0[i] = r[p & 0xFFFFU];
        o1[i] = r[p >> 16];
    }
}

void scale_rows_tiled(const uint8_t *yl, const uint8_t *uvl, unsigned pitch,
                      unsigned sw, unsigned sh,
                      uint8_t *restrict dy, uint8_t *restrict duv,
                      unsigned dw, unsigned dh,
                      unsigned row0, unsigned row1)
{
    const uint32_t *restrict ptx = ptx_tab;
    const uint32_t *restrict ptc = ptc_tab;
    const uint16_t *restrict sfx = sfx_tab;
    const uint16_t *restrict scfx = scfx_tab;
    if (row1 > dh) row1 = dh;
    if (row0 >= row1) return;
    if (!prep_tiled_ok ||
        prep_sw != sw || prep_sh != sh || prep_dw != dw || prep_dh != dh)
        return;
    const unsigned step_y = (sh << 16) / dh;
    const unsigned step_cy = ((sh / 2U) << 16) / (dh / 2U);
    const unsigned cw = dw / 2U;
    uint8_t t0[SCALE_MAX_D], t1[SCALE_MAX_D];
    for (unsigned y = row0; y < row1; y++) {
        unsigned pos_y = (unsigned)(((uint64_t)y * step_y));
        unsigned sy0 = pos_y >> 16;
        unsigned fy = pos_y & 0xFFFFU;
        unsigned sy1 = sy0 + 1 < sh ? sy0 + 1 : sy0;
        const uint8_t *r0 = tile_row(yl, pitch, sy0);
        const uint8_t *r1 = tile_row(yl, pitch, sy1);
        uint8_t *dr = dy + (size_t)y * dw;
        if (fy == 0 || sy0 == sy1) {
            unsigned x = 0;
            for (; x + 8 <= dw; x += 8) {
                uint8_t a[8], b[8];
                gather8(r0, ptx + x, a, b);
                uint16x8_t fv = vld1q_u16(sfx + x);
                int16x8_t f16 = vreinterpretq_s16_u16(vshrq_n_u16(fv, 1));
                int16x8_t va = vreinterpretq_s16_u16(vmovl_u8(vld1_u8(a)));
                int16x8_t vb = vreinterpretq_s16_u16(vmovl_u8(vld1_u8(b)));
                int16x8_t h = vaddq_s16(va, vqdmulhq_s16(vsubq_s16(vb, va), f16));
                vst1_u8(dr + x, vqmovun_s16(h));
            }
            for (; x < dw; x++) {
                int f = sfx[x];
                int a = r0[tx0_tab[x]];
                dr[x] = (uint8_t)(a + (((int)r0[tx1_tab[x]] - a) * f >> 16));
            }
        } else {
            unsigned x = 0;
            int16x8_t fyv = vdupq_n_s16((int16_t)(fy >> 1));
            for (; x + 8 <= dw; x += 8) {
                /* One packed-table load per pixel feeds both src rows. */
                uint8_t a0[8], b0[8], a1[8], b1[8];
                for (int i = 0; i < 8; i++) {
                    uint32_t p = ptx[x + i];
                    unsigned o0 = p & 0xFFFFU, o1 = p >> 16;
                    a0[i] = r0[o0]; b0[i] = r0[o1];
                    a1[i] = r1[o0]; b1[i] = r1[o1];
                }
                uint16x8_t fv = vld1q_u16(sfx + x);
                int16x8_t f16 = vreinterpretq_s16_u16(vshrq_n_u16(fv, 1));
                int16x8_t va0 = vreinterpretq_s16_u16(vmovl_u8(vld1_u8(a0)));
                int16x8_t vb0 = vreinterpretq_s16_u16(vmovl_u8(vld1_u8(b0)));
                int16x8_t va1 = vreinterpretq_s16_u16(vmovl_u8(vld1_u8(a1)));
                int16x8_t vb1 = vreinterpretq_s16_u16(vmovl_u8(vld1_u8(b1)));
                int16x8_t h0 = vaddq_s16(va0, vqdmulhq_s16(vsubq_s16(vb0, va0), f16));
                int16x8_t h1 = vaddq_s16(va1, vqdmulhq_s16(vsubq_s16(vb1, va1), f16));
                int16x8_t out = vaddq_s16(h0, vqdmulhq_s16(vsubq_s16(h1, h0), fyv));
                vst1_u8(dr + x, vqmovun_s16(out));
            }
            unsigned tail = dw & ~7U;
            for (; x < dw; x++) {
                int f = sfx[x];
                int a0 = r0[tx0_tab[x]], b0 = r0[tx1_tab[x]];
                int a1 = r1[tx0_tab[x]], b1 = r1[tx1_tab[x]];
                t0[x] = (uint8_t)(a0 + (((b0 - a0) * f) >> 16));
                t1[x] = (uint8_t)(a1 + (((b1 - a1) * f) >> 16));
            }
            for (x = tail; x < dw; x++)
                dr[x] = (uint8_t)(t0[x] + (((int)t1[x] - t0[x]) * (int)fy >> 16));
        }
        /* chroma: one output row per 2 luma rows */
        if (!(y & 1U)) {
            unsigned cy = y / 2U;
            unsigned pos_cy = (unsigned)(((uint64_t)cy * step_cy));
            unsigned cy0 = pos_cy >> 16;
            unsigned fcy = pos_cy & 0xFFFFU;
            unsigned cy1 = cy0 + 1 < sh / 2U ? cy0 + 1 : cy0;
            const uint8_t *c0 = tile_row(uvl, pitch, cy0);
            const uint8_t *c1 = tile_row(uvl, pitch, cy1);
            uint8_t *dc = duv + (size_t)cy * dw;
            /* Vertical chroma interp only matters when fcy != 0; when
               cy0 == cy1 the second row equals the first anyway. */
            int vert = fcy != 0;
            const uint16x8_t maskff = vdupq_n_u16(0xFF);
            const int16x8_t fcyv = vdupq_n_s16((int16_t)(fcy >> 1));
            unsigned x = 0;
            for (; x + 8 <= cw; x += 8) {
                /* Each u16 gather yields one UV pair (U=low, V=high). */
                uint16_t g00[8], g01[8], g10[8], g11[8];
                for (int i = 0; i < 8; i++) {
                    uint32_t p = ptc[x + i];
                    unsigned o0 = p & 0xFFFFU, o1 = p >> 16;
                    memcpy(&g00[i], c0 + o0, 2);
                    memcpy(&g01[i], c0 + o1, 2);
                    if (vert) {
                        memcpy(&g10[i], c1 + o0, 2);
                        memcpy(&g11[i], c1 + o1, 2);
                    }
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
                /* V component: same gathers, high byte */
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
                const uint8_t *p0 = c0 + tc0_tab[x], *p1 = c0 + tc1_tab[x];
                const uint8_t *q0 = c1 + tc0_tab[x], *q1 = c1 + tc1_tab[x];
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
