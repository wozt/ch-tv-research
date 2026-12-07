/* Offline test runner: intentionally excludes DirectFB and all TV APIs. */
#include "pip.h"

#include <stdio.h>

int main(void)
{
    int parser = pip_h264_self_test();
    int queue = pip_frame_queue_self_test();
    int yuv = pip_yuv_rgb_self_test();
    int output = pip_vdec_output_self_test();
    int gpu_source = pip_gpu_test_self_test();
    int vdec_wire = pip_vdec_init_wire_self_test();

    if (parser != PIP_OK || queue != PIP_OK || yuv != PIP_OK || output != PIP_OK ||
        gpu_source != PIP_OK || vdec_wire != PIP_OK) {
        fprintf(stderr,
                "offline test failed: parser=%d queue=%d yuv=%d output=%d gpu_source=%d vdec_wire=%d\n",
                parser, queue, yuv, output, gpu_source, vdec_wire);
        return 1;
    }
    puts("offline parser, owned-frame queue, I420 source, output staging, and VDEC wire tests passed");
    return 0;
}
