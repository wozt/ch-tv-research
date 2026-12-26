#include "pip.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>

volatile sig_atomic_t pip_stop_requested;

static void on_signal(int signal_number)
{
    (void)signal_number;
    pip_stop_requested = 1;
}

static int is_help_request(int argc, char **argv)
{
    return argc == 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-?"));
}

static int run_self_test(void)
{
    int parser = pip_h264_self_test();
    int queue = pip_frame_queue_self_test();
    int yuv = pip_yuv_rgb_self_test();

    if (parser != PIP_OK || queue != PIP_OK || yuv != PIP_OK) {
        pip_logf("ERROR", "offline self-test failed (parser=%d queue=%d yuv=%d)",
                 parser, queue, yuv);
        return PIP_ERR_STATE;
    }
    pip_log("INFO", "offline parser, owned-frame queue, and YUV-to-RGB self-test passed");
    pip_log("INFO", "self-test made no TV API, CMA, VDEC, GPU, or physical-memory call");
    return PIP_OK;
}

int main(int argc, char **argv)
{
    struct pip_config config;
    struct pip_h264_info input;
    struct pip_renderer renderer;
    int result;

    if (is_help_request(argc, argv)) {
        pip_print_usage(argv[0]);
        return PIP_OK;
    }
    result = pip_config_parse(&config, argc, argv);
    if (result != PIP_OK) {
        pip_print_usage(argv[0]);
        return result;
    }
    {
        struct sigaction action;

        memset(&action, 0, sizeof(action));
        action.sa_handler = on_signal;
        sigemptyset(&action.sa_mask);
        action.sa_flags = 0;
        sigaction(SIGINT, &action, NULL);
        sigaction(SIGTERM, &action, NULL);
        sigaction(SIGHUP, &action, NULL);
    }

    if (config.self_test)
        return run_self_test();

    if (config.overlay_test) {
        memset(&renderer, 0, sizeof(renderer));
        result = pip_renderer_open(&renderer, &config);
        if (result == PIP_OK)
            result = pip_renderer_draw_wait(&renderer, config.duration_seconds);
        pip_renderer_close(&renderer);
        return result;
    }

    if (config.gpu_test)
        return pip_gpu_test_run(&config);

    result = pip_h264_inspect_file(config.input_path, &input);
    if (result != PIP_OK) {
        pip_logf("ERROR", "cannot parse Annex-B H.264 input '%s' (status %d)",
                 config.input_path, result);
        return result;
    }
    pip_logf("INFO", "Annex-B input: %zu bytes, NAL=%u VCL=%u IDR=%u SPS=%u PPS=%u",
             input.bytes, input.nal_units, input.vcl_units, input.idr_units,
             input.sps_units, input.pps_units);
    if (!input.sps_units || !input.pps_units || !input.vcl_units) {
        pip_log("ERROR", "input is not a self-contained H.264 decode candidate (SPS, PPS, and VCL are required)");
        return PIP_ERR_FORMAT;
    }
    if (config.inspect_only)
        return PIP_OK;

    result = pip_vdec_start(&config, &input);
    pip_vdec_stop();
    return result;
}
