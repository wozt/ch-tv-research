/* Link-only renderer stubs for gpu_test_self_test; no EGL/DirectFB is opened. */
#include "pip.h"

volatile sig_atomic_t pip_stop_requested;

int pip_renderer_open(struct pip_renderer *renderer, const struct pip_config *config)
{
    (void)renderer;
    (void)config;
    return PIP_ERR_UNAVAILABLE;
}

int pip_renderer_egl_open(struct pip_renderer *renderer)
{
    (void)renderer;
    return PIP_ERR_UNAVAILABLE;
}

int pip_renderer_draw_i420(struct pip_renderer *renderer, const struct pip_i420_frame *frame)
{
    (void)renderer;
    (void)frame;
    return PIP_ERR_UNAVAILABLE;
}

void pip_renderer_close(struct pip_renderer *renderer)
{
    (void)renderer;
}
