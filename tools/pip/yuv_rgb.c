#include "pip.h"

static uint8_t clamp_u8(int value)
{
    if (value < 0)
        return 0;
    if (value > 255)
        return 255;
    return (uint8_t)value;
}

/* Full-range BT.601 conversion, shared with the GLES fragment shader. */
void pip_yuv_to_rgb(uint8_t y, uint8_t u, uint8_t v, uint8_t rgb[3])
{
    int cb = (int)u - 128;
    int cr = (int)v - 128;

    rgb[0] = clamp_u8((int)y + (359 * cr + 128) / 256);
    rgb[1] = clamp_u8((int)y - (88 * cb + 183 * cr + 128) / 256);
    rgb[2] = clamp_u8((int)y + (454 * cb + 128) / 256);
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
    return PIP_OK;
}
