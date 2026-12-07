/* CPU-only output staging derived from the observed OMX YUYV-to-I420 branch. */
#include "pip.h"

#include <limits.h>
#include <stdlib.h>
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

/* Integer-address comparison avoids undefined relational pointer comparisons. */
static int ranges_overlap(const void *left, size_t left_bytes,
                          const void *right, size_t right_bytes)
{
    uintptr_t left_start = (uintptr_t)left;
    uintptr_t right_start = (uintptr_t)right;

    if (left_bytes > UINTPTR_MAX - left_start || right_bytes > UINTPTR_MAX - right_start)
        return 1;
    return left_start < right_start ? right_start - left_start < left_bytes
                                    : left_start - right_start < right_bytes;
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
    if (ranges_overlap(source, source_size, destination, destination_size))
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

/*
 * Reference reconstruction of the observed MsVdec_DetileYUV_Neon 16x32 path:
 * one luma tile stores 32 rows of 16 bytes, while one chroma tile stores 32
 * rows of interleaved U/V bytes for an 8-sample-wide chroma region. The source
 * tile-row stride is tile_pitch * 32 bytes. This is CPU-only: callers must
 * already own and coherently map both source ranges.
 */
int pip_detile_yuv420_16x32_to_i420(const uint8_t *source_luma,
                                    size_t source_luma_bytes,
                                    const uint8_t *source_chroma,
                                    size_t source_chroma_bytes,
                                    unsigned width, unsigned height,
                                    unsigned tile_pitch,
                                    uint8_t *destination,
                                    size_t destination_bytes)
{
    size_t tile_row_bytes;
    size_t luma_tile_rows;
    size_t chroma_tile_rows;
    size_t source_luma_size;
    size_t source_chroma_size;
    size_t destination_size;
    size_t luma_size;
    uint8_t *destination_u;
    uint8_t *destination_v;
    unsigned tile_y;
    unsigned tile_x;

    if (!source_luma || !source_chroma || !destination || !width || !height ||
        (width & 1U) || (height & 1U) || (width & 15U) || (tile_pitch & 15U) ||
        tile_pitch < width || width > SIZE_MAX / height)
        return PIP_ERR_ARGUMENT;
    if (tile_pitch && ((size_t)tile_pitch * 32U) / 32U != tile_pitch)
        return PIP_ERR_ARGUMENT;
    tile_row_bytes = (size_t)tile_pitch * 32U;
    luma_tile_rows = (size_t)height / 32U + (height % 32U != 0U);
    chroma_tile_rows = (size_t)(height / 2U) / 32U + (height / 2U % 32U != 0U);
    if (luma_tile_rows > SIZE_MAX / tile_row_bytes ||
        chroma_tile_rows > SIZE_MAX / tile_row_bytes)
        return PIP_ERR_ARGUMENT;
    source_luma_size = luma_tile_rows * tile_row_bytes;
    source_chroma_size = chroma_tile_rows * tile_row_bytes;
    luma_size = (size_t)width * height;
    if (luma_size > SIZE_MAX - luma_size / 2U)
        return PIP_ERR_ARGUMENT;
    destination_size = luma_size + luma_size / 2U;
    if (source_luma_bytes < source_luma_size || source_chroma_bytes < source_chroma_size ||
        destination_bytes < destination_size ||
        ranges_overlap(source_luma, source_luma_size, destination, destination_size) ||
        ranges_overlap(source_chroma, source_chroma_size, destination, destination_size))
        return PIP_ERR_ARGUMENT;

    destination_u = destination + luma_size;
    destination_v = destination_u + luma_size / 4U;
    for (tile_y = 0; tile_y < height; tile_y += 32U) {
        unsigned rows = height - tile_y < 32U ? height - tile_y : 32U;
        const uint8_t *source_row = source_luma + (size_t)(tile_y / 32U) * tile_row_bytes;

        for (tile_x = 0; tile_x < width; tile_x += 16U) {
            const uint8_t *tile = source_row + (size_t)(tile_x / 16U) * 512U;
            unsigned row;

            for (row = 0; row < rows; ++row)
                memcpy(destination + (size_t)(tile_y + row) * width + tile_x,
                       tile + (size_t)row * 16U, 16U);
        }
    }
    for (tile_y = 0; tile_y < height / 2U; tile_y += 32U) {
        unsigned rows = height / 2U - tile_y < 32U ? height / 2U - tile_y : 32U;
        const uint8_t *source_row = source_chroma + (size_t)(tile_y / 32U) * tile_row_bytes;

        for (tile_x = 0; tile_x < width; tile_x += 16U) {
            const uint8_t *tile = source_row + (size_t)(tile_x / 16U) * 512U;
            unsigned row;

            for (row = 0; row < rows; ++row) {
                unsigned column;
                size_t destination_offset =
                    (size_t)(tile_y + row) * (width / 2U) + tile_x / 2U;

                for (column = 0; column < 8U; ++column) {
                    destination_u[destination_offset + column] =
                        tile[(size_t)row * 16U + column * 2U];
                    destination_v[destination_offset + column] =
                        tile[(size_t)row * 16U + column * 2U + 1U];
                }
            }
        }
    }
    return PIP_OK;
}

static int detile_pattern_test(unsigned width, unsigned height)
{
    size_t tile_row_bytes = (size_t)width * 32U;
    size_t luma_bytes = ((size_t)height + 31U) / 32U * tile_row_bytes;
    size_t chroma_bytes = ((size_t)height / 2U + 31U) / 32U * tile_row_bytes;
    size_t luma_size = (size_t)width * height;
    size_t destination_bytes = luma_size + luma_size / 2U;
    uint8_t *source_luma = calloc(1U, luma_bytes);
    uint8_t *source_chroma = calloc(1U, chroma_bytes);
    uint8_t *destination = calloc(1U, destination_bytes);
    int result = PIP_ERR_STATE;
    unsigned y;

    if (!source_luma || !source_chroma || !destination)
        goto exit;
    for (y = 0; y < height; ++y) {
        unsigned x;
        uint8_t *tile_row = source_luma + (size_t)(y / 32U) * tile_row_bytes;

        for (x = 0; x < width; ++x)
            tile_row[(size_t)(x / 16U) * 512U + (size_t)(y % 32U) * 16U + x % 16U] =
                (uint8_t)(x * 3U + y * 5U);
    }
    for (y = 0; y < height / 2U; ++y) {
        unsigned x;
        uint8_t *tile_row = source_chroma + (size_t)(y / 32U) * tile_row_bytes;

        for (x = 0; x < width / 2U; ++x) {
            size_t offset = (size_t)(x / 8U) * 512U + (size_t)(y % 32U) * 16U +
                            (x % 8U) * 2U;
            tile_row[offset] = (uint8_t)(x * 7U + y * 11U);
            tile_row[offset + 1U] = (uint8_t)(x * 13U + y * 17U);
        }
    }
    if (pip_detile_yuv420_16x32_to_i420(source_luma, luma_bytes, source_chroma, chroma_bytes,
                                         width, height, width, destination, destination_bytes) != PIP_OK)
        goto exit;
    for (y = 0; y < height; ++y) {
        unsigned x;
        for (x = 0; x < width; ++x) {
            if (destination[(size_t)y * width + x] != (uint8_t)(x * 3U + y * 5U))
                goto exit;
        }
    }
    for (y = 0; y < height / 2U; ++y) {
        unsigned x;
        for (x = 0; x < width / 2U; ++x) {
            if (destination[luma_size + (size_t)y * (width / 2U) + x] !=
                    (uint8_t)(x * 7U + y * 11U) ||
                destination[luma_size + luma_size / 4U + (size_t)y * (width / 2U) + x] !=
                    (uint8_t)(x * 13U + y * 17U))
                goto exit;
        }
    }
    result = PIP_OK;
exit:
    free(destination);
    free(source_chroma);
    free(source_luma);
    return result;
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
    static const uint8_t padded_yuyv[24] = {
        10, 40, 11, 140, 12, 41, 13, 141, 0xee, 0xee, 0xee, 0xee,
        20, 50, 21, 150, 22, 51, 23, 151, 0xee, 0xee, 0xee, 0xee,
    };
    uint8_t output[12];
    uint8_t guarded[13];

    memset(output, 0, sizeof(output));
    if (pip_yuyv422_to_i420(yuyv, sizeof(yuyv), 4, 2, 8, output, sizeof(output)) != PIP_OK ||
        memcmp(output, expected, sizeof(output)))
        return PIP_ERR_STATE;
    memset(output, 0, sizeof(output));
    if (pip_yuyv422_to_i420(padded_yuyv, sizeof(padded_yuyv), 4, 2, 12,
                            output, sizeof(output)) != PIP_OK ||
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
            PIP_ERR_ARGUMENT ||
        pip_yuyv422_to_i420(yuyv, sizeof(yuyv), 4, 2, 8, (uint8_t *)yuyv,
                            sizeof(expected)) != PIP_ERR_ARGUMENT ||
        pip_yuyv422_to_i420(yuyv, sizeof(yuyv), 4, 2, 8, (uint8_t *)yuyv + 1U,
                            sizeof(expected)) != PIP_ERR_ARGUMENT)
        return PIP_ERR_STATE;
    if (detile_pattern_test(16, 2) != PIP_OK || detile_pattern_test(640, 360) != PIP_OK ||
        detile_pattern_test(1280, 720) != PIP_OK || detile_pattern_test(1920, 1080) != PIP_OK ||
        pip_detile_yuv420_16x32_to_i420(yuyv, sizeof(yuyv), yuyv, sizeof(yuyv), 18, 2, 18,
                                         output, sizeof(output)) != PIP_ERR_ARGUMENT)
        return PIP_ERR_STATE;
    return PIP_OK;
}
