/* Offline test runner: intentionally excludes DirectFB and all TV APIs. */
#include "pip.h"

#include <stdio.h>

int main(void)
{
    int parser = pip_h264_self_test();
    int queue = pip_frame_queue_self_test();
    int yuv = pip_yuv_rgb_self_test();
    int gpu_source = pip_gpu_test_self_test();

    if (parser != PIP_OK || queue != PIP_OK || yuv != PIP_OK || gpu_source != PIP_OK) {
        fprintf(stderr, "offline test failed: parser=%d queue=%d yuv=%d gpu_source=%d\n",
                parser, queue, yuv, gpu_source);
        return 1;
    }
    puts("offline parser, owned-frame queue, and I420 source tests passed");
    return 0;
}
