# Display, Panel, and Composition Sources

T31 exposes MStar driver families for `graphic`, `gflip`, `fusion`,
`fusion_8_10`, `fusion_9_03`, `pnl_cust`, `backlight`, `pwm`, and `leds`.
These are useful static references for DirectFB-era plane composition,
vertical synchronisation, panel configuration, and backlight control.

The target's DirectFB/Mali userspace remains proprietary. Public kernel
sources do not establish the CHiQ panel model, LVDS/V-by-One wiring, timing,
local-dimming hardware, or exact colour/HDR pipeline. The M7322 DTS files and
the JVC MSD6886 overlays are board-family evidence only.

Confidence: **strong driver-family match; board configuration not found**.
