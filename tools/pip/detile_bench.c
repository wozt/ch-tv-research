/* Host-only benchmark for CPU-owned synthetic 16x32 VDEC-like tiles. */
#define _POSIX_C_SOURCE 200809L
#include "pip.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct geometry {
    unsigned storage_width;
    unsigned storage_height;
    unsigned crop_x;
    unsigned visible_width;
    const char *name;
};

static uint64_t monotonic_nanoseconds(void)
{
    struct timespec time;

    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0)
        return 0;
    return (uint64_t)time.tv_sec * UINT64_C(1000000000) + (uint64_t)time.tv_nsec;
}

/* Exact scalar crop loop used by the prior revision, retained only as a benchmark baseline. */
static void detile_pixel_baseline(const uint8_t *source_luma, const uint8_t *source_chroma,
                                  const struct geometry *geometry, uint8_t *destination)
{
    const size_t tile_row_bytes = (size_t)geometry->storage_width * 32U;
    const size_t luma_size = (size_t)geometry->visible_width * geometry->storage_height;
    uint8_t *destination_u = destination + luma_size;
    uint8_t *destination_v = destination_u + luma_size / 4U;
    unsigned y;

    for (y = 0; y < geometry->storage_height; ++y) {
        const uint8_t *source_row = source_luma + (size_t)(y / 32U) * tile_row_bytes;
        unsigned x;
        for (x = 0; x < geometry->visible_width; ++x) {
            const unsigned source_x = geometry->crop_x + x;
            const uint8_t *tile = source_row + (size_t)(source_x / 16U) * 512U;
            destination[(size_t)y * geometry->visible_width + x] =
                tile[(size_t)(y % 32U) * 16U + source_x % 16U];
        }
    }
    for (y = 0; y < geometry->storage_height / 2U; ++y) {
        const uint8_t *source_row = source_chroma + (size_t)(y / 32U) * tile_row_bytes;
        unsigned x;
        for (x = 0; x < geometry->visible_width / 2U; ++x) {
            const unsigned source_x = geometry->crop_x / 2U + x;
            const uint8_t *tile = source_row + (size_t)(source_x / 8U) * 512U;
            const size_t offset = (size_t)(y % 32U) * 16U + (source_x % 8U) * 2U;
            destination_u[(size_t)y * (geometry->visible_width / 2U) + x] = tile[offset];
            destination_v[(size_t)y * (geometry->visible_width / 2U) + x] = tile[offset + 1U];
        }
    }
}

static void fill_tiles(uint8_t *luma, uint8_t *chroma, const struct geometry *geometry)
{
    const size_t tile_row_bytes = (size_t)geometry->storage_width * 32U;
    unsigned y;

    for (y = 0; y < geometry->storage_height; ++y) {
        uint8_t *tile_row = luma + (size_t)(y / 32U) * tile_row_bytes;
        unsigned x;
        for (x = 0; x < geometry->storage_width; ++x)
            tile_row[(size_t)(x / 16U) * 512U + (size_t)(y % 32U) * 16U + x % 16U] =
                (uint8_t)(x * 3U + y * 5U);
    }
    for (y = 0; y < geometry->storage_height / 2U; ++y) {
        uint8_t *tile_row = chroma + (size_t)(y / 32U) * tile_row_bytes;
        unsigned x;
        for (x = 0; x < geometry->storage_width / 2U; ++x) {
            const size_t offset = (size_t)(x / 8U) * 512U + (size_t)(y % 32U) * 16U +
                                  (x % 8U) * 2U;
            tile_row[offset] = (uint8_t)(x * 7U + y * 11U);
            tile_row[offset + 1U] = (uint8_t)(x * 13U + y * 17U);
        }
    }
}

static uint64_t checksum(const uint8_t *bytes, size_t count)
{
    uint64_t result = 1469598103934665603ULL;
    size_t index;
    for (index = 0; index < count; ++index)
        result = (result ^ bytes[index]) * 1099511628211ULL;
    return result;
}

static int run_geometry(const struct geometry *geometry)
{
    const size_t tile_row_bytes = (size_t)geometry->storage_width * 32U;
    const size_t luma_bytes = ((size_t)geometry->storage_height + 31U) / 32U * tile_row_bytes;
    const size_t chroma_bytes = ((size_t)geometry->storage_height / 2U + 31U) / 32U * tile_row_bytes;
    const size_t output_bytes = (size_t)geometry->visible_width * geometry->storage_height * 3U / 2U;
    const unsigned frames = geometry->visible_width >= 1920U ? 120U : 240U;
    uint8_t *luma = malloc(luma_bytes);
    uint8_t *chroma = malloc(chroma_bytes);
    uint8_t *baseline = malloc(output_bytes);
    uint8_t *optimized = malloc(output_bytes);
    uint64_t start;
    uint64_t elapsed;
    uint64_t baseline_hash;
    unsigned frame;

    if (!luma || !chroma || !baseline || !optimized) {
        fprintf(stderr, "allocation failed for %s\n", geometry->name);
        free(optimized); free(baseline); free(chroma); free(luma);
        return 1;
    }
    fill_tiles(luma, chroma, geometry);
    detile_pixel_baseline(luma, chroma, geometry, baseline);
    if (pip_detile_yuv420_16x32_crop_to_i420(luma, luma_bytes, chroma, chroma_bytes,
                                              geometry->storage_width, geometry->storage_height,
                                              geometry->storage_width, geometry->crop_x, 0U,
                                              geometry->visible_width, geometry->storage_height,
                                              optimized, output_bytes) != PIP_OK ||
        memcmp(baseline, optimized, output_bytes) != 0) {
        fprintf(stderr, "output mismatch for %s\n", geometry->name);
        free(optimized); free(baseline); free(chroma); free(luma);
        return 1;
    }
    baseline_hash = checksum(baseline, output_bytes);

    start = monotonic_nanoseconds();
    for (frame = 0; frame < frames; ++frame)
        detile_pixel_baseline(luma, chroma, geometry, baseline);
    elapsed = monotonic_nanoseconds() - start;
    printf("%s\tpixel-baseline\t%.3f\t%.1f\t%.1f\t%" PRIu64 "\n", geometry->name,
           (double)elapsed / (double)frames / 1000000.0,
           (double)frames * 1000000000.0 / (double)elapsed,
           (double)output_bytes * frames * 1000000000.0 / (double)elapsed /
               (1024.0 * 1024.0 * 1024.0),
           baseline_hash);

    start = monotonic_nanoseconds();
    for (frame = 0; frame < frames; ++frame) {
        if (pip_detile_yuv420_16x32_crop_to_i420(luma, luma_bytes, chroma, chroma_bytes,
                                                 geometry->storage_width, geometry->storage_height,
                                                 geometry->storage_width, geometry->crop_x, 0U,
                                                 geometry->visible_width, geometry->storage_height,
                                                 optimized, output_bytes) != PIP_OK) {
            fprintf(stderr, "optimized call failed for %s\n", geometry->name);
            free(optimized); free(baseline); free(chroma); free(luma);
            return 1;
        }
    }
    elapsed = monotonic_nanoseconds() - start;
    printf("%s\tblock-copy\t%.3f\t%.1f\t%.1f\t%" PRIu64 "\n", geometry->name,
           (double)elapsed / (double)frames / 1000000.0,
           (double)frames * 1000000000.0 / (double)elapsed,
           (double)output_bytes * frames * 1000000000.0 / (double)elapsed /
               (1024.0 * 1024.0 * 1024.0),
           checksum(optimized, output_bytes));

    free(optimized);
    free(baseline);
    free(chroma);
    free(luma);
    return 0;
}

int main(void)
{
    static const struct geometry geometries[] = {
        {640U, 360U, 0U, 640U, "640x360"},
        {864U, 480U, 2U, 854U, "854x480-in-864"},
        {1280U, 720U, 0U, 1280U, "1280x720"},
        {1920U, 1080U, 0U, 1920U, "1920x1080"},
    };
    size_t index;

    puts("geometry\tmethod\tms/frame\tfps\tGiB/s-output\tchecksum");
    for (index = 0; index < sizeof(geometries) / sizeof(geometries[0]); ++index)
        if (run_geometry(&geometries[index]) != 0)
            return 1;
    return 0;
}
