#include "pip.h"

/*
 * Do not turn this gate into an ioctl probe.  The target heap identity,
 * HVD/MVD callback installation, shared-memory registration, cache handoff,
 * and standalone buffer lifecycle have not yet been proven on the TV.
 */
int pip_vdec_start(const struct pip_config *config, const struct pip_h264_info *info)
{
    (void)config;
    (void)info;
    pip_log("ERROR", "independent VDEC is disabled: the target CMA/HVD/MVD ownership and synchronization contract is incomplete");
    pip_log("ERROR", "no /dev/cmapool, VDEC, MIOMAP, XC, or MMPlayerService API was opened");
    return PIP_ERR_UNAVAILABLE;
}

void pip_vdec_stop(void)
{
    /* Kept intentionally empty: no VDEC context can be created before the gate opens. */
}
