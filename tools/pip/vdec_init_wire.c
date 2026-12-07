/* Offline-only checks for the recovered VDEC initialisation wire layout. */
#include "pip.h"
#include "vdec_init_wire.h"

int pip_vdec_init_wire_self_test(void)
{
    if (sizeof(struct pip_vdec_ex_init_wire) != 0x8d ||
        offsetof(struct pip_vdec_ex_init_wire, sys_config) != 0x08 ||
        offsetof(struct pip_vdec_ex_init_wire, video_info) != 0x40 ||
        offsetof(struct pip_vdec_ex_init_wire, frame_reduction) != 0x84)
        return PIP_ERR_STATE;
    return PIP_OK;
}
