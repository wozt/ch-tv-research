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
    puts("  --loop                 Reserved for the future independent decoder");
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
        {"self-test", no_argument, NULL, 's'},
        {"help", no_argument, NULL, '?'},
        {NULL, 0, NULL, 0},
    };
    int value;

    pip_config_defaults(config);
    opterr = 0;
    while ((value = getopt_long(argc, argv, "i:nx:y:w:h:d:los?", options, NULL)) != -1) {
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
        case 's': config->self_test = 1; break;
        default: return PIP_ERR_ARGUMENT;
        }
    }
    if (optind != argc)
        return PIP_ERR_ARGUMENT;
    if (config->overlay_test && config->input_path)
        return PIP_ERR_ARGUMENT;
    if (!config->self_test && !config->overlay_test && !config->input_path)
        return PIP_ERR_ARGUMENT;
    return PIP_OK;
}
