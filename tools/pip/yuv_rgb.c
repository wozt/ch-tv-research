#include "pip.h"

static uint8_t clamp_u8(int value)
{
    if (value < 0)
        return 0;
    if (value > 255)
        return 255;
    return (uint8_t)value;
}

/* Integer reference for the colour controls used by the GLES fragment shader. */
void pip_yuv_to_rgb_ex(uint8_t y, uint8_t u, uint8_t v,
                       enum pip_yuv_matrix matrix, enum pip_yuv_range range,
                       uint8_t rgb[3])
{
    int cb = (int)u - 128;
    int cr = (int)v - 128;
    int yy;

    if (matrix != PIP_YUV_BT601 && matrix != PIP_YUV_BT709)
        matrix = PIP_YUV_BT601;
    if (range == PIP_YUV_LIMITED_RANGE) {
        yy = (298 * ((int)y - 16) + 128) / 256;
        if (matrix == PIP_YUV_BT709) {
            rgb[0] = clamp_u8(yy + (459 * cr + 128) / 256);
            rgb[1] = clamp_u8(yy - (55 * cb + 136 * cr + 128) / 256);
            rgb[2] = clamp_u8(yy + (541 * cb + 128) / 256);
        } else {
            rgb[0] = clamp_u8(yy + (409 * cr + 128) / 256);
            rgb[1] = clamp_u8(yy - (100 * cb + 208 * cr + 128) / 256);
            rgb[2] = clamp_u8(yy + (516 * cb + 128) / 256);
        }
        return;
    }
    if (matrix == PIP_YUV_BT709) {
        rgb[0] = clamp_u8((int)y + (403 * cr + 128) / 256);
        rgb[1] = clamp_u8((int)y - (48 * cb + 120 * cr + 128) / 256);
        rgb[2] = clamp_u8((int)y + (475 * cb + 128) / 256);
        return;
    }

    rgb[0] = clamp_u8((int)y + (359 * cr + 128) / 256);
    rgb[1] = clamp_u8((int)y - (88 * cb + 183 * cr + 128) / 256);
    rgb[2] = clamp_u8((int)y + (454 * cb + 128) / 256);
}

void pip_yuv_to_rgb(uint8_t y, uint8_t u, uint8_t v, uint8_t rgb[3])
{
    pip_yuv_to_rgb_ex(y, u, v, PIP_YUV_BT601, PIP_YUV_FULL_RANGE, rgb);
}

int pip_yuv_rgb_self_test(void)
{
    uint8_t rgb[3];

    pip_yuv_to_rgb(64, 128, 128, rgb);
    if (rgb[0] != 64 || rgb[1] != 64 || rgb[2] != 64)
        return PIP_ERR_STATE;
    pip_yuv_to_rgb(0, 0, 0, rgb);
    if (rgb[0] != 0 || rgb[1] != 135 || rgb[2] != 0)
        return PIP_ERR_STATE;
    pip_yuv_to_rgb(255, 255, 255, rgb);
    if (rgb[0] != 255 || rgb[1] != 121 || rgb[2] != 255)
        return PIP_ERR_STATE;
    pip_yuv_to_rgb_ex(16, 128, 128, PIP_YUV_BT601, PIP_YUV_LIMITED_RANGE, rgb);
    if (rgb[0] != 0 || rgb[1] != 0 || rgb[2] != 0)
        return PIP_ERR_STATE;
    pip_yuv_to_rgb_ex(235, 128, 128, PIP_YUV_BT709, PIP_YUV_LIMITED_RANGE, rgb);
    if (rgb[0] != 255 || rgb[1] != 255 || rgb[2] != 255)
        return PIP_ERR_STATE;
    pip_yuv_to_rgb_ex(54, 99, 255, PIP_YUV_BT709, PIP_YUV_FULL_RANGE, rgb);
    if (rgb[0] < 250 || rgb[1] > 4 || rgb[2] > 5)
        return PIP_ERR_STATE;
    return PIP_OK;
}
