/* CPU-only output staging derived from the observed OMX YUYV-to-I420 branch. */
#include "pip.h"

#include <limits.h>
#include <string.h>

static int image_sizes(unsigned width, unsigned height, unsigned source_pitch,
                       size_t *source_size, size_t *destination_size)
{
    size_t luma;

    if (!width || !height || width > UINT_MAX / 2U || (width & 1U) || (height & 1U) ||
        source_pitch < width * 2U || source_pitch & 1U)
        return PIP_ERR_ARGUMENT;
    if (height > SIZE_MAX / source_pitch)
        return PIP_ERR_ARGUMENT;
    luma = (size_t)width * height;
    if (width > SIZE_MAX / height || luma > SIZE_MAX - luma / 2U)
        return PIP_ERR_ARGUMENT;
    *source_size = (size_t)source_pitch * height;
    *destination_size = luma + luma / 2U;
    return PIP_OK;
}

int pip_yuyv422_to_i420(const uint8_t *source, size_t source_bytes,
                        unsigned width, unsigned height, unsigned source_pitch,
                        uint8_t *destination, size_t destination_bytes)
{
    size_t source_size;
    size_t destination_size;
    size_t luma;
    uint8_t *plane_u;
    uint8_t *plane_v;
    unsigned row;

    if (!source || !destination)
        return PIP_ERR_ARGUMENT;
    if (image_sizes(width, height, source_pitch, &source_size, &destination_size) != PIP_OK ||
        source_bytes < source_size || destination_bytes < destination_size)
        return PIP_ERR_ARGUMENT;

    luma = (size_t)width * height;
    plane_u = destination + luma;
    plane_v = plane_u + luma / 4U;
    for (row = 0; row < height; ++row) {
        const uint8_t *input = source + (size_t)row * source_pitch;
        uint8_t *output_y = destination + (size_t)row * width;
        unsigned column;

        for (column = 0; column < width; column += 2U) {
            output_y[column] = input[column * 2U];
            output_y[column + 1U] = input[column * 2U + 2U];
            if (!(row & 1U)) {
                size_t chroma = (size_t)(row / 2U) * (width / 2U) + column / 2U;
                plane_u[chroma] = input[column * 2U + 1U];
                plane_v[chroma] = input[column * 2U + 3U];
            }
        }
    }
    return PIP_OK;
}

int pip_vdec_output_self_test(void)
{
    static const uint8_t yuyv[16] = {
        10, 40, 11, 140, 12, 41, 13, 141,
        20, 50, 21, 150, 22, 51, 23, 151,
    };
    static const uint8_t expected[12] = {
        10, 11, 12, 13, 20, 21, 22, 23,
        40, 41, 140, 141,
    };
    uint8_t output[12];
    uint8_t guarded[13];

    memset(output, 0, sizeof(output));
    if (pip_yuyv422_to_i420(yuyv, sizeof(yuyv), 4, 2, 8, output, sizeof(output)) != PIP_OK ||
        memcmp(output, expected, sizeof(output)))
        return PIP_ERR_STATE;

    memset(guarded, 0xa5, sizeof(guarded));
    if (pip_yuyv422_to_i420(yuyv, sizeof(yuyv), 4, 2, 8, guarded, sizeof(output)) != PIP_OK ||
        guarded[sizeof(output)] != 0xa5)
        return PIP_ERR_STATE;
    if (pip_yuyv422_to_i420(yuyv, sizeof(yuyv) - 1U, 4, 2, 8, output, sizeof(output)) !=
            PIP_ERR_ARGUMENT ||
        pip_yuyv422_to_i420(yuyv, sizeof(yuyv), 3, 2, 8, output, sizeof(output)) !=
            PIP_ERR_ARGUMENT ||
        pip_yuyv422_to_i420(yuyv, sizeof(yuyv), 4, 2, 7, output, sizeof(output)) !=
            PIP_ERR_ARGUMENT)
        return PIP_ERR_STATE;
    return PIP_OK;
}
