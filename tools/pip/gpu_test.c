/* GPU-only I420 source and playback loop; all memory is application-owned. */
#include "pip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

struct test_frame {
    uint8_t *storage;
    size_t bytes;
    struct pip_i420_frame frame;
};

static double now_seconds(void)
{
    struct timeval time;

    gettimeofday(&time, NULL);
    return (double)time.tv_sec + (double)time.tv_usec / 1000000.0;
}

static int test_frame_init(struct test_frame *test, const struct pip_config *config)
{
    size_t luma;
    size_t chroma;

    if (!test || !config || !config->source_width || !config->source_height ||
        (config->source_width & 1) || (config->source_height & 1) ||
        config->source_width > SIZE_MAX / config->source_height)
        return PIP_ERR_ARGUMENT;
    luma = (size_t)config->source_width * config->source_height;
    chroma = luma / 4;
    if (luma > SIZE_MAX - 2 * chroma || luma + 2 * chroma > 64U * 1024U * 1024U)
        return PIP_ERR_ARGUMENT;
    memset(test, 0, sizeof(*test));
    test->bytes = luma + 2 * chroma;
    test->storage = malloc(test->bytes);
    if (!test->storage)
        return PIP_ERR_IO;
    test->frame.y = test->storage;
    test->frame.u = test->storage + luma;
    test->frame.v = test->storage + luma + chroma;
    test->frame.width = config->source_width;
    test->frame.height = config->source_height;
    test->frame.y_pitch = config->source_width;
    test->frame.chroma_pitch = config->source_width / 2;
    test->frame.matrix = config->yuv_matrix;
    test->frame.range = config->yuv_range;
    return PIP_OK;
}

static void test_frame_destroy(struct test_frame *test)
{
    if (!test)
        return;
    free(test->storage);
    memset(test, 0, sizeof(*test));
}

static void fill_synthetic_i420(struct test_frame *test, unsigned frame_number)
{
    static const uint8_t bars[][3] = {
        {255, 128, 128}, {226, 0, 149}, {179, 171, 0}, {150, 44, 21},
        {105, 212, 235}, {76, 85, 255}, {29, 255, 107}, {0, 128, 128},
    };
    unsigned x;
    unsigned y;
    unsigned width = test->frame.width;
    unsigned height = test->frame.height;
    unsigned offset = (frame_number * 4U) % width;

    for (y = 0; y < height; y++) {
        uint8_t *line = (uint8_t *)test->frame.y + (size_t)y * width;
        for (x = 0; x < width; x++) {
            if (y < height * 2U / 3U) {
                unsigned bar = ((x + width - offset) * 8U) / width;
                line[x] = bars[bar][0];
            } else {
                line[x] = (uint8_t)((x * 255U) / (width - 1U));
            }
            if ((x + offset) % width < 8U || y < 4U)
                line[x] = 255;
        }
    }
    for (y = 0; y < height / 2U; y++) {
        uint8_t *u = (uint8_t *)test->frame.u + (size_t)y * (width / 2U);
        uint8_t *v = (uint8_t *)test->frame.v + (size_t)y * (width / 2U);
        for (x = 0; x < width / 2U; x++) {
            if (y * 2U < height * 2U / 3U) {
                unsigned bar = ((x * 2U + width - offset) * 8U) / width;
                u[x] = bars[bar][1];
                v[x] = bars[bar][2];
            } else {
                u[x] = 128;
                v[x] = 128;
            }
        }
    }
}

static int read_i420_frame(FILE *file, struct test_frame *test, int loop)
{
    size_t bytes;

    bytes = fread(test->storage, 1, test->bytes, file);
    if (bytes == test->bytes)
        return PIP_OK;
    if (!bytes && feof(file) && loop) {
        clearerr(file);
        rewind(file);
        bytes = fread(test->storage, 1, test->bytes, file);
        if (bytes == test->bytes)
            return PIP_OK;
    }
    return PIP_ERR_FORMAT;
}

int pip_gpu_test_run(const struct pip_config *config)
{
    struct pip_renderer renderer;
    struct test_frame test;
    FILE *raw = NULL;
    double start;
    double report_start;
    clock_t cpu_start;
    clock_t cpu_report_start;
    double next_frame_time;
    unsigned frame_count = 0;
    unsigned report_frames = 0;
    int result;

    if (!config || !config->gpu_test)
        return PIP_ERR_ARGUMENT;
    memset(&renderer, 0, sizeof(renderer));
    result = test_frame_init(&test, config);
    if (result != PIP_OK)
        return result;
    if (config->raw_i420_path) {
        raw = fopen(config->raw_i420_path, "rb");
        if (!raw) {
            test_frame_destroy(&test);
            return PIP_ERR_IO;
        }
    }
    result = pip_renderer_open(&renderer, config);
    if (result == PIP_OK)
        result = pip_renderer_egl_open(&renderer);
    if (result != PIP_OK)
        goto done;

    pip_logf("INFO", "GPU_TEST source=%s I420=%ux%u matrix=%s range=%s target_fps=%u",
             raw ? "raw" : "synthetic", config->source_width, config->source_height,
             config->yuv_matrix == PIP_YUV_BT709 ? "BT.709" : "BT.601",
             config->yuv_range == PIP_YUV_LIMITED_RANGE ? "limited" : "full",
             config->target_fps);
    start = now_seconds();
    report_start = start;
    cpu_start = clock();
    cpu_report_start = cpu_start;
    next_frame_time = start;
    while (!pip_stop_requested) {
        double now;

        if (raw)
            result = read_i420_frame(raw, &test, config->loop);
        else {
            fill_synthetic_i420(&test, frame_count);
            result = PIP_OK;
        }
        if (result != PIP_OK)
            break;
        result = pip_renderer_draw_i420(&renderer, &test.frame);
        if (result != PIP_OK)
            break;
        frame_count++;
        report_frames++;
        now = now_seconds();
        if (now - report_start >= 1.0) {
            double elapsed = now - report_start;
            double cpu_seconds = (double)(clock() - cpu_report_start) / CLOCKS_PER_SEC;

            pip_logf("INFO", "GPU_TEST fps=%.1f cpu=%.1f%% frames=%u",
                     report_frames / elapsed, 100.0 * cpu_seconds / elapsed, frame_count);
            report_start = now;
            cpu_report_start = clock();
            report_frames = 0;
        }
        if (config->duration_seconds && now - start >= config->duration_seconds)
            break;
        if (config->target_fps) {
            double delay;

            next_frame_time += 1.0 / config->target_fps;
            delay = next_frame_time - now_seconds();
            if (delay > 0.0)
                usleep((useconds_t)(delay * 1000000.0));
            else
                next_frame_time = now_seconds();
        }
    }
    if (result == PIP_OK && pip_stop_requested)
        pip_log("INFO", "GPU_TEST interrupted; releasing EGL and DirectFB resources");
    if (result == PIP_OK) {
        double elapsed = now_seconds() - start;
        double cpu_seconds = (double)(clock() - cpu_start) / CLOCKS_PER_SEC;

        pip_logf("INFO", "GPU_TEST complete fps=%.1f cpu=%.1f%% frames=%u",
                 frame_count / elapsed, 100.0 * cpu_seconds / elapsed, frame_count);
    }

done:
    if (raw) fclose(raw);
    pip_renderer_close(&renderer);
    test_frame_destroy(&test);
    return result;
}
