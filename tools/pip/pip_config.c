#include "pip.h"

#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_nonnegative(const char *value, int *out)
{
    char *end = NULL;
    long parsed;

    if (!value || !*value)
        return PIP_ERR_ARGUMENT;
    parsed = strtol(value, &end, 10);
    if (*end || parsed < 0 || parsed > INT_MAX)
        return PIP_ERR_ARGUMENT;
    *out = (int)parsed;
    return PIP_OK;
}

void pip_config_defaults(struct pip_config *config)
{
    memset(config, 0, sizeof(*config));
    config->x = 64;
    config->y = 64;
    config->width = 640;
    config->height = 360;
    config->duration_seconds = 5;
    config->target_fps = 30;
    config->yuv_matrix = PIP_YUV_BT601;
    config->yuv_range = PIP_YUV_FULL_RANGE;
    config->opacity = 255;
}

void pip_print_usage(const char *argv0)
{
    printf("Usage: %s [options]\n\n", argv0);
    puts("Independent PIP safety-gated prototype for CHiQ U43H7L.");
    puts("It never opens /dev/cmapool, VDEC, MIOMAP, XC, or MMPlayerService.");
    puts("");
    puts("  --input FILE           Inspect an Annex-B H.264 elementary stream");
    puts("  --inspect              Parse input only; no renderer or decoder");
    puts("  --x PX --y PX          Overlay position (default 64,64)");
    puts("  --width PX --height PX Overlay dimensions (default 640x360)");
    puts("  --duration SEC         Diagnostic overlay lifetime (default 5)");
    puts("  --overlay-test         Draw a neutral DirectFB ownership diagnostic only");
    puts("  --gpu-test             Render owned synthetic or raw I420 frames with GLES2");
    puts("  --raw-i420 FILE        Use a raw I420 sequence for --gpu-test (owned CPU read buffer)");
    puts("  --source-width PX      Raw/synthetic I420 width (default: overlay width)");
    puts("  --source-height PX     Raw/synthetic I420 height (default: overlay height)");
    puts("  --matrix 601|709       I420 colour matrix (default 601)");
    puts("  --range full|limited   I420 range (default full)");
    puts("  --fps N                GPU-test frame rate; 0 = unpaced benchmark (default 30)");
    puts("  --gpu-finish           Force GLES completion per frame (queue diagnostic only)");
    puts("  --loop                 Loop a raw I420 sequence in --gpu-test mode");
    puts("  --self-test            Run parser and queue checks without device I/O");
    puts("  --help                 Show this help");
}

int pip_config_parse(struct pip_config *config, int argc, char **argv)
{
    static const struct option options[] = {
        {"input", required_argument, NULL, 'i'},
        {"inspect", no_argument, NULL, 'n'},
        {"x", required_argument, NULL, 'x'},
        {"y", required_argument, NULL, 'y'},
        {"width", required_argument, NULL, 'w'},
        {"height", required_argument, NULL, 'h'},
        {"duration", required_argument, NULL, 'd'},
        {"loop", no_argument, NULL, 'l'},
        {"overlay-test", no_argument, NULL, 'o'},
        {"gpu-test", no_argument, NULL, 'g'},
        {"raw-i420", required_argument, NULL, 'r'},
        {"source-width", required_argument, NULL, 'W'},
        {"source-height", required_argument, NULL, 'H'},
        {"matrix", required_argument, NULL, 'm'},
        {"range", required_argument, NULL, 'R'},
        {"fps", required_argument, NULL, 'f'},
        {"gpu-finish", no_argument, NULL, 'F'},
        {"self-test", no_argument, NULL, 's'},
        {"help", no_argument, NULL, '?'},
        {NULL, 0, NULL, 0},
    };
    int value;

    pip_config_defaults(config);
    opterr = 0;
    while ((value = getopt_long(argc, argv, "i:nx:y:w:h:d:logr:W:H:m:R:f:Fs?", options, NULL)) != -1) {
        int parsed;
        switch (value) {
        case 'i': config->input_path = optarg; break;
        case 'n': config->inspect_only = 1; break;
        case 'x':
            if (parse_nonnegative(optarg, &config->x)) return PIP_ERR_ARGUMENT;
            break;
        case 'y':
            if (parse_nonnegative(optarg, &config->y)) return PIP_ERR_ARGUMENT;
            break;
        case 'w':
            if (parse_nonnegative(optarg, &config->width) || !config->width) return PIP_ERR_ARGUMENT;
            break;
        case 'h':
            if (parse_nonnegative(optarg, &config->height) || !config->height) return PIP_ERR_ARGUMENT;
            break;
        case 'd':
            if (parse_nonnegative(optarg, &parsed)) return PIP_ERR_ARGUMENT;
            config->duration_seconds = (unsigned)parsed;
            break;
        case 'l': config->loop = 1; break;
        case 'o': config->overlay_test = 1; break;
        case 'g': config->gpu_test = 1; break;
        case 'r': config->raw_i420_path = optarg; break;
        case 'W':
            if (parse_nonnegative(optarg, &parsed) || !parsed) return PIP_ERR_ARGUMENT;
            config->source_width = (unsigned)parsed;
            break;
        case 'H':
            if (parse_nonnegative(optarg, &parsed) || !parsed) return PIP_ERR_ARGUMENT;
            config->source_height = (unsigned)parsed;
            break;
        case 'm':
            if (!strcmp(optarg, "601")) config->yuv_matrix = PIP_YUV_BT601;
            else if (!strcmp(optarg, "709")) config->yuv_matrix = PIP_YUV_BT709;
            else return PIP_ERR_ARGUMENT;
            break;
        case 'R':
            if (!strcmp(optarg, "full")) config->yuv_range = PIP_YUV_FULL_RANGE;
            else if (!strcmp(optarg, "limited")) config->yuv_range = PIP_YUV_LIMITED_RANGE;
            else return PIP_ERR_ARGUMENT;
            break;
        case 'f':
            if (parse_nonnegative(optarg, &parsed)) return PIP_ERR_ARGUMENT;
            config->target_fps = (unsigned)parsed;
            break;
        case 'F': config->gpu_finish = 1; break;
        case 's': config->self_test = 1; break;
        default: return PIP_ERR_ARGUMENT;
        }
    }
    if (optind != argc)
        return PIP_ERR_ARGUMENT;
    if ((config->overlay_test && config->input_path) ||
        (config->gpu_test && config->input_path) ||
        (config->overlay_test && config->gpu_test) ||
        (config->raw_i420_path && !config->gpu_test))
        return PIP_ERR_ARGUMENT;
    if (!config->source_width)
        config->source_width = (unsigned)config->width;
    if (!config->source_height)
        config->source_height = (unsigned)config->height;
    if ((config->gpu_test || config->raw_i420_path) &&
        ((config->source_width & 1) || (config->source_height & 1)))
        return PIP_ERR_ARGUMENT;
    if (config->loop && config->raw_i420_path && !strcmp(config->raw_i420_path, "-"))
        return PIP_ERR_ARGUMENT;
    if (!config->self_test && !config->overlay_test && !config->gpu_test && !config->input_path)
        return PIP_ERR_ARGUMENT;
    return PIP_OK;
}
