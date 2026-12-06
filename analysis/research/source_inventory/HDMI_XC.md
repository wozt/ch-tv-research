# HDMI, XC, and Scaler Sources

At T31 commit `d0011b595354dbb8da1671b61d880a683a4d8873`,
`kernel/mstar/t31/4.9/drivers/mstar2/drv/xc/` contains only `Kconfig`.
It declares XC/HDR/Dolby build switches but is not an XC implementation.
`hdmitx4vx1` is a separate driver location and must not be conflated with
target HDMI RX or the XC scaler.

The stock firmware has proprietary TVOS/XC libraries and an active main-plane
configuration. Earlier research demonstrates that its SUB path is not
provisioned in the boot memory map and must not be activated. The public T31
source may explain registers, headers, ioctls, and configuration dependencies,
but it cannot create the missing CHiQ XC_SUB/VDEC_SUB reservations.

No exact target HDMI-RX driver/module source has yet been confirmed. EDID,
HDCP, CEC, panel timing, and input-routing claims must remain component-level
until source symbols are matched to target kallsyms/modules.

Confidence: **configuration-only for XC; separate HDMI sources require a
symbol-level comparison**.
