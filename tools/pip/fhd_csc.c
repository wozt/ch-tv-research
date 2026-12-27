/* NEON BT.709 limited-range tiled-YUV to ARGB converter for the 1080p60
   DirectFB direct-write pipeline. Processes 16 pixels (one tile chunk) per
   iteration pair-of-rows, matching the verified tile geometry in fhd_ge.c. */
#pragma GCC target("fpu=neon")
#include <arm_neon.h>
#include <stdint.h>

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
