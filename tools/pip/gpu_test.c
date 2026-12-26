/* GPU-only I420 source and playback loop; all memory is application-owned. */
#define _POSIX_C_SOURCE 200809L
#include "pip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <limits.h>

struct test_frame {
    uint8_t *storage;
    size_t bytes;
    struct pip_i420_frame frame;
};

enum i420_read_result {
    I420_READ_FRAME = PIP_OK,
    I420_READ_EOF = 1,
};

static double monotonic_seconds(void)
{
    struct timespec time;

    if (clock_gettime(CLOCK_MONOTONIC, &time))
        return 0.0;
    return (double)time.tv_sec + (double)time.tv_nsec / 1000000000.0;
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

static unsigned pattern_bar_index(unsigned x, unsigned width, unsigned offset)
{
    unsigned position;

    if (!width)
        return 0;
    position = (x + width - offset) % width;
    return (position * 8U) / width;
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
                unsigned bar = pattern_bar_index(x, width, offset);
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
                unsigned bar = pattern_bar_index(x * 2U, width, offset);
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
        return I420_READ_FRAME;
    if (ferror(file))
        return PIP_ERR_IO;
    if (!bytes && feof(file) && loop) {
        clearerr(file);
        rewind(file);
        bytes = fread(test->storage, 1, test->bytes, file);
        if (bytes == test->bytes)
            return I420_READ_FRAME;
        if (ferror(file))
            return PIP_ERR_IO;
    }
    if (!bytes && feof(file))
        return I420_READ_EOF;
    return PIP_ERR_FORMAT;
}

static void sleep_until(double deadline)
{
    double delay = deadline - monotonic_seconds();

    if (delay > 0.0) {
        struct timespec duration;

        duration.tv_sec = (time_t)delay;
        duration.tv_nsec = (long)((delay - duration.tv_sec) * 1000000000.0);
        if (duration.tv_nsec < 0) duration.tv_nsec = 0;
        nanosleep(&duration, NULL);
    }
}

static long resident_memory_kib(void)
{
    FILE *statm;
    unsigned long total_pages;
    unsigned long pages;
    long page_size;

    statm = fopen("/proc/self/statm", "r");
    if (!statm)
        return -1;
    if (fscanf(statm, "%lu %lu", &total_pages, &pages) != 2) {
        fclose(statm);
        return -1;
    }
    fclose(statm);
    page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0 || pages > (unsigned long)LONG_MAX / (unsigned long)page_size)
        return -1;
    return (long)(pages * (unsigned long)page_size / 1024U);
}

int pip_gpu_test_run(const struct pip_config *config)
{
    struct pip_renderer renderer;
    struct test_frame test;
    FILE *raw = NULL;
    int raw_is_stdin = 0;
    double start;
    double report_start;
    clock_t cpu_start;
    clock_t cpu_report_start;
    double next_frame_time;
    double read_seconds = 0.0;
    double upload_seconds = 0.0;
    double render_seconds = 0.0;
    double swap_seconds = 0.0;
    unsigned late_frames = 0;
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
        raw_is_stdin = !strcmp(config->raw_i420_path, "-");
        raw = raw_is_stdin ? stdin : fopen(config->raw_i420_path, "rb");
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
    renderer.finish_each_frame = config->gpu_finish;

    pip_logf("INFO", "GPU_TEST source=%s I420=%ux%u matrix=%s range=%s target_fps=%u finish=%s",
             raw_is_stdin ? "stdin" : (raw ? "raw" : "synthetic"),
             config->source_width, config->source_height,
             config->yuv_matrix == PIP_YUV_BT709 ? "BT.709" : "BT.601",
             config->yuv_range == PIP_YUV_LIMITED_RANGE ? "limited" : "full",
             config->target_fps, config->gpu_finish ? "on" : "off");
    start = monotonic_seconds();
    report_start = start;
    cpu_start = clock();
    cpu_report_start = cpu_start;
    next_frame_time = start;
    while (!pip_stop_requested) {
        double now;
        double read_start;

        read_start = monotonic_seconds();
        if (raw)
            result = read_i420_frame(raw, &test, config->loop);
        else {
            fill_synthetic_i420(&test, frame_count);
            result = PIP_OK;
        }
        read_seconds += monotonic_seconds() - read_start;
        if (pip_stop_requested) {
            result = PIP_OK;
            break;
        }
        if (result == I420_READ_EOF) {
            pip_log("INFO", "GPU_TEST reached complete raw-I420 file; releasing resources");
            result = PIP_OK;
            break;
        }
        if (result != PIP_OK)
            break;
        result = pip_renderer_draw_i420(&renderer, &test.frame);
        if (result != PIP_OK)
            break;
        upload_seconds += renderer.last_stats.upload_seconds;
        render_seconds += renderer.last_stats.render_seconds;
        swap_seconds += renderer.last_stats.swap_seconds;
        frame_count++;
        report_frames++;
        now = monotonic_seconds();
        if (now - report_start >= 1.0) {
            double elapsed = now - report_start;
            double cpu_seconds = (double)(clock() - cpu_report_start) / CLOCKS_PER_SEC;

            pip_logf("INFO", "GPU_TEST fps=%.1f cpu=%.1f%% frames=%u late=%u read=%.3fms upload=%.3fms render=%.3fms swap=%.3fms rss=%ldKiB",
                     report_frames / elapsed, 100.0 * cpu_seconds / elapsed, frame_count,
                     late_frames, 1000.0 * read_seconds / frame_count,
                     1000.0 * upload_seconds / frame_count,
                     1000.0 * render_seconds / frame_count,
                     1000.0 * swap_seconds / frame_count, resident_memory_kib());
            report_start = now;
            cpu_report_start = clock();
            report_frames = 0;
        }
        if (config->duration_seconds && now - start >= config->duration_seconds)
            break;
        if (config->target_fps) {
            next_frame_time += 1.0 / config->target_fps;
            if (next_frame_time <= monotonic_seconds()) {
                late_frames++;
                next_frame_time = monotonic_seconds();
            } else {
                sleep_until(next_frame_time);
            }
        }
    }
    if (result == PIP_OK && pip_stop_requested)
        pip_log("INFO", "GPU_TEST interrupted; releasing EGL and DirectFB resources");
    if (result == PIP_OK) {
        double elapsed = monotonic_seconds() - start;
        double cpu_seconds = (double)(clock() - cpu_start) / CLOCKS_PER_SEC;

        pip_logf("INFO", "GPU_TEST complete fps=%.1f cpu=%.1f%% frames=%u late=%u read=%.3fms upload=%.3fms render=%.3fms swap=%.3fms staging=%zu rss=%ldKiB",
                 frame_count / elapsed, 100.0 * cpu_seconds / elapsed, frame_count, late_frames,
                 frame_count ? 1000.0 * read_seconds / frame_count : 0.0,
                 frame_count ? 1000.0 * upload_seconds / frame_count : 0.0,
                 frame_count ? 1000.0 * render_seconds / frame_count : 0.0,
                 frame_count ? 1000.0 * swap_seconds / frame_count : 0.0,
                 renderer.last_stats.staging_bytes, resident_memory_kib());
    }

done:
    if (raw && !raw_is_stdin) fclose(raw);
    pip_renderer_close(&renderer);
    test_frame_destroy(&test);
    return result;
}

int pip_gpu_test_self_test(void)
{
    struct test_frame test;
    FILE *file;
    uint8_t bytes[] = {0, 1, 2, 3, 4, 5};
    unsigned width;
    unsigned offset;
    unsigned x;
    int result = PIP_ERR_STATE;

    for (width = 2; width <= 64; width += 2) {
        for (offset = 0; offset < width; offset++) {
            for (x = 0; x < width; x++) {
                if (pattern_bar_index(x, width, offset) >= 8)
                    return PIP_ERR_STATE;
                if (pattern_bar_index((x & ~1U), width, offset) >= 8)
                    return PIP_ERR_STATE;
            }
        }
    }
    memset(&test, 0, sizeof(test));
    test.bytes = sizeof(bytes);
    test.storage = malloc(test.bytes);
    if (!test.storage)
        return PIP_ERR_IO;
    file = tmpfile();
    if (!file) {
        free(test.storage);
        return PIP_ERR_IO;
    }
    if (fwrite(bytes, 1, sizeof(bytes), file) != sizeof(bytes) || fseek(file, 0, SEEK_SET))
        goto done;
    if (read_i420_frame(file, &test, 0) != I420_READ_FRAME ||
        memcmp(test.storage, bytes, sizeof(bytes)) ||
        read_i420_frame(file, &test, 0) != I420_READ_EOF)
        goto done;
    if (fseek(file, 0, SEEK_SET) || read_i420_frame(file, &test, 1) != I420_READ_FRAME ||
        read_i420_frame(file, &test, 1) != I420_READ_FRAME)
        goto done;
    fclose(file);
    file = tmpfile();
    if (!file || fwrite(bytes, 1, sizeof(bytes) - 1, file) != sizeof(bytes) - 1 ||
        fseek(file, 0, SEEK_SET) || read_i420_frame(file, &test, 0) != PIP_ERR_FORMAT)
        goto done;
    result = PIP_OK;
done:
    if (file) fclose(file);
    free(test.storage);
    return result;
}
