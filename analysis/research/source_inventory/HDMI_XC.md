# HDMI, XC, and Scaler Sources

T31 contains the MStar display/scaler driver tree at
`kernel/mstar/t31/4.9/drivers/mstar2/drv/xc/`, with related clock, panel,
graphics, and HDMI TX support (`hdmitx4vx1`). This is the best public source
lead for the target's MStar XC interfaces.

The stock firmware has proprietary TVOS/XC libraries and an active main-plane
configuration. Earlier research demonstrates that its SUB path is not
provisioned in the boot memory map and must not be activated. The public T31
source may explain registers, headers, ioctls, and configuration dependencies,
but it cannot create the missing CHiQ XC_SUB/VDEC_SUB reservations.

No exact target HDMI-RX driver/module source has yet been confirmed. EDID,
HDCP, CEC, panel timing, and input-routing claims must remain component-level
until source symbols are matched to target kallsyms/modules.

Confidence: **partial source / strong family match**.
