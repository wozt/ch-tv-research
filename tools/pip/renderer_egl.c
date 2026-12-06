/*
 * Future EGL renderer boundary.
 *
 * The DirectFB window is intentionally implemented separately in
 * renderer_dfb.c.  This file has no EGL entry points because the recovered
 * EGL_MST_image_native_buffer descriptor is not a VDEC descriptor, and a
 * standalone VDEC allocation/synchronisation contract has not been proven.
 */
#include "pip.h"

int pip_renderer_egl_requires_owned_frame(void)
{
    return PIP_ERR_UNAVAILABLE;
}
