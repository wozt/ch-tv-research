/* Offline test runner: intentionally excludes DirectFB and all TV APIs. */
#include "pip.h"

#include <stdio.h>

int main(void)
{
    int parser = pip_h264_self_test();
    int queue = pip_frame_queue_self_test();
    int yuv = pip_yuv_rgb_self_test();

    if (parser != PIP_OK || queue != PIP_OK || yuv != PIP_OK) {
        fprintf(stderr, "offline test failed: parser=%d queue=%d yuv=%d\n", parser, queue, yuv);
        return 1;
    }
    puts("offline parser and owned-frame queue tests passed");
    return 0;
}
