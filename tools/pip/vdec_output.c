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

/* Copy one row fragment from a 16-byte luma tile without changing layout. */
static void copy_luma_tile_row(uint8_t *destination, const uint8_t *source,
                               unsigned samples)
{
    memcpy(destination, source, samples);
}

/*
 * One chroma tile row is eight adjacent U/V pairs.  Keep the short scalar
 * deinterleave explicit: it is correct for both a cropped edge and a complete
 * tile, and gives a later NEON implementation a single replacement point.
 */
static void copy_chroma_tile_row(uint8_t *destination_u, uint8_t *destination_v,
                                 const uint8_t *source, unsigned samples)
{
    unsigned sample;

    for (sample = 0; sample < samples; ++sample) {
        destination_u[sample] = source[sample * 2U];
        destination_v[sample] = source[sample * 2U + 1U];
    }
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
int pip_detile_yuv420_16x32_crop_to_i420(const uint8_t *source_luma,
                                         size_t source_luma_bytes,
                                         const uint8_t *source_chroma,
                                         size_t source_chroma_bytes,
                                         unsigned storage_width,
                                         unsigned storage_height,
                                         unsigned tile_pitch,
                                         unsigned crop_x, unsigned crop_y,
                                         unsigned visible_width,
                                         unsigned visible_height,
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
    unsigned y;

    if (!source_luma || !source_chroma || !destination || !storage_width || !storage_height ||
        !visible_width || !visible_height || (storage_width & 15U) ||
        (storage_height & 1U) || (tile_pitch & 15U) || tile_pitch < storage_width ||
        (crop_x & 1U) || (crop_y & 1U) || (visible_width & 1U) ||
        (visible_height & 1U) || crop_x > storage_width || crop_y > storage_height ||
        visible_width > storage_width - crop_x || visible_height > storage_height - crop_y ||
        storage_width > SIZE_MAX / storage_height)
        return PIP_ERR_ARGUMENT;
    if (tile_pitch && ((size_t)tile_pitch * 32U) / 32U != tile_pitch)
        return PIP_ERR_ARGUMENT;
    tile_row_bytes = (size_t)tile_pitch * 32U;
    luma_tile_rows = (size_t)storage_height / 32U + (storage_height % 32U != 0U);
    chroma_tile_rows = (size_t)(storage_height / 2U) / 32U +
                       (storage_height / 2U % 32U != 0U);
    if (luma_tile_rows > SIZE_MAX / tile_row_bytes ||
        chroma_tile_rows > SIZE_MAX / tile_row_bytes)
        return PIP_ERR_ARGUMENT;
    source_luma_size = luma_tile_rows * tile_row_bytes;
    source_chroma_size = chroma_tile_rows * tile_row_bytes;
    luma_size = (size_t)visible_width * visible_height;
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
    for (y = 0; y < visible_height; ++y) {
        const unsigned source_y = crop_y + y;
        const uint8_t *source_row = source_luma +
            (size_t)(source_y / 32U) * tile_row_bytes;
        uint8_t *output = destination + (size_t)y * visible_width;
        unsigned source_x = crop_x;
        unsigned remaining = visible_width;
        unsigned written = 0U;

        while (remaining) {
            const unsigned in_tile = source_x & 15U;
            const unsigned samples = remaining < 16U - in_tile ? remaining : 16U - in_tile;
            const uint8_t *tile = source_row + (size_t)(source_x / 16U) * 512U +
                                  (size_t)(source_y % 32U) * 16U + in_tile;

            copy_luma_tile_row(output + written, tile, samples);
            source_x += samples;
            written += samples;
            remaining -= samples;
        }
    }
    for (y = 0; y < visible_height / 2U; ++y) {
        const unsigned source_y = crop_y / 2U + y;
        const uint8_t *source_row = source_chroma +
            (size_t)(source_y / 32U) * tile_row_bytes;
        uint8_t *output_u = destination_u + (size_t)y * (visible_width / 2U);
        uint8_t *output_v = destination_v + (size_t)y * (visible_width / 2U);
        unsigned source_x = crop_x / 2U;
        unsigned remaining = visible_width / 2U;
        unsigned written = 0U;

        while (remaining) {
            const unsigned in_tile = source_x & 7U;
            const unsigned samples = remaining < 8U - in_tile ? remaining : 8U - in_tile;
            const uint8_t *tile = source_row + (size_t)(source_x / 8U) * 512U +
                                  (size_t)(source_y % 32U) * 16U + in_tile * 2U;

            copy_chroma_tile_row(output_u + written, output_v + written, tile, samples);
            source_x += samples;
            written += samples;
            remaining -= samples;
        }
    }
    return PIP_OK;
}

int pip_detile_yuv420_16x32_to_i420(const uint8_t *source_luma,
                                    size_t source_luma_bytes,
                                    const uint8_t *source_chroma,
                                    size_t source_chroma_bytes,
                                    unsigned width, unsigned height,
                                    unsigned tile_pitch,
                                    uint8_t *destination,
                                    size_t destination_bytes)
{
    return pip_detile_yuv420_16x32_crop_to_i420(source_luma, source_luma_bytes,
                                                 source_chroma, source_chroma_bytes,
                                                 width, height, tile_pitch, 0U, 0U,
                                                 width, height, destination,
                                                 destination_bytes);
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

static int detile_crop_pattern_test(void)
{
    const unsigned storage_width = 864U;
    const unsigned storage_height = 480U;
    const unsigned crop_x = 2U;
    const unsigned visible_width = 854U;
    const size_t tile_row_bytes = (size_t)storage_width * 32U;
    const size_t luma_bytes = ((size_t)storage_height + 31U) / 32U * tile_row_bytes;
    const size_t chroma_bytes = ((size_t)storage_height / 2U + 31U) / 32U * tile_row_bytes;
    const size_t luma_size = (size_t)visible_width * storage_height;
    const size_t destination_bytes = luma_size + luma_size / 2U;
    uint8_t *source_luma = calloc(1U, luma_bytes);
    uint8_t *source_chroma = calloc(1U, chroma_bytes);
    uint8_t *destination = calloc(1U, destination_bytes);
    int result = PIP_ERR_STATE;
    unsigned y;

    if (!source_luma || !source_chroma || !destination)
        goto exit;
    for (y = 0; y < storage_height; ++y) {
        unsigned x;
        uint8_t *tile_row = source_luma + (size_t)(y / 32U) * tile_row_bytes;
        for (x = 0; x < storage_width; ++x)
            tile_row[(size_t)(x / 16U) * 512U + (size_t)(y % 32U) * 16U + x % 16U] =
                (uint8_t)(x + y * 3U);
    }
    for (y = 0; y < storage_height / 2U; ++y) {
        unsigned x;
        uint8_t *tile_row = source_chroma + (size_t)(y / 32U) * tile_row_bytes;
        for (x = 0; x < storage_width / 2U; ++x) {
            const size_t offset = (size_t)(x / 8U) * 512U + (size_t)(y % 32U) * 16U +
                                  (x % 8U) * 2U;
            tile_row[offset] = (uint8_t)(0x40U + x + y * 5U);
            tile_row[offset + 1U] = (uint8_t)(0x80U + x * 3U + y * 7U);
        }
    }
    if (pip_detile_yuv420_16x32_crop_to_i420(source_luma, luma_bytes,
                                              source_chroma, chroma_bytes,
                                              storage_width, storage_height,
                                              storage_width, crop_x, 0U,
                                              visible_width, storage_height,
                                              destination, destination_bytes) != PIP_OK)
        goto exit;
    for (y = 0; y < storage_height; ++y) {
        unsigned x;
        for (x = 0; x < visible_width; ++x) {
            if (destination[(size_t)y * visible_width + x] !=
                    (uint8_t)(crop_x + x + y * 3U))
                goto exit;
        }
    }
    for (y = 0; y < storage_height / 2U; ++y) {
        unsigned x;
        for (x = 0; x < visible_width / 2U; ++x) {
            const size_t offset = luma_size + (size_t)y * (visible_width / 2U) + x;
            const unsigned source_x = crop_x / 2U + x;
            if (destination[offset] != (uint8_t)(0x40U + source_x + y * 5U) ||
                destination[offset + luma_size / 4U] !=
                    (uint8_t)(0x80U + source_x * 3U + y * 7U))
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
    uint8_t tile_luma[512];
    uint8_t tile_chroma[512];
    uint8_t tile_i420[48];
    static const uint8_t expected_tile_i420[48] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
        0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
        0xb0, 0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7,
    };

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
    memset(tile_luma, 0, sizeof(tile_luma));
    memset(tile_chroma, 0, sizeof(tile_chroma));
    memset(tile_i420, 0, sizeof(tile_i420));
    memcpy(tile_luma, expected_tile_i420, 16U);
    memcpy(tile_luma + 16U, expected_tile_i420 + 16U, 16U);
    for (size_t column = 0; column < 8U; ++column) {
        tile_chroma[column * 2U] = expected_tile_i420[32U + column];
        tile_chroma[column * 2U + 1U] = expected_tile_i420[40U + column];
    }
    if (pip_detile_yuv420_16x32_to_i420(tile_luma, sizeof(tile_luma),
                                         tile_chroma, sizeof(tile_chroma),
                                         16U, 2U, 16U, tile_i420,
                                         sizeof(tile_i420)) != PIP_OK ||
        memcmp(tile_i420, expected_tile_i420, sizeof(tile_i420)) ||
        detile_crop_pattern_test() != PIP_OK || detile_pattern_test(16, 2) != PIP_OK ||
        detile_pattern_test(640, 360) != PIP_OK ||
        detile_pattern_test(1280, 720) != PIP_OK || detile_pattern_test(1920, 1080) != PIP_OK ||
        pip_detile_yuv420_16x32_to_i420(yuyv, sizeof(yuyv), yuyv, sizeof(yuyv), 18, 2, 18,
                                         output, sizeof(output)) != PIP_ERR_ARGUMENT ||
        pip_detile_yuv420_16x32_crop_to_i420(tile_luma, sizeof(tile_luma),
                                              tile_chroma, sizeof(tile_chroma),
                                              16U, 2U, 16U, 2U, 0U, 16U, 2U,
                                              tile_i420, sizeof(tile_i420)) != PIP_ERR_ARGUMENT ||
        pip_detile_yuv420_16x32_crop_to_i420(tile_luma, 1U, tile_chroma,
                                              sizeof(tile_chroma), 16U, 2U, 16U,
                                              0U, 0U, 16U, 2U, tile_i420,
                                              sizeof(tile_i420)) != PIP_ERR_ARGUMENT)
        return PIP_ERR_STATE;
    return PIP_OK;
}
