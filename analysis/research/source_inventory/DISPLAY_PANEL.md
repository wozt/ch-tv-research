# Display, Panel, and Composition Sources

T31 contains real C/header/Makefile implementations for GFLIP
(`drv/gflip/mdrv_gflip_{io,interrupt}.c`), MPool/IOMAP and selected display
support. Its GFLIP Makefile composes I/O, core, interrupt, and the M7322 HAL
through `CONFIG_MSTAR_GFLIP`; stock kallsyms exposes the same GFLIP ioctl,
flip, VSync, capture, and MHAL function families. This is a strong driver
reference for composition scheduling, not a declaration that all display
directories are complete source.

`graphic`, `fusion`, `pnl_cust`, `backlight`, `pwm`, and `leds` must each be
classified by their actual contents before use; they are source-location leads
rather than a blanket implementation claim.

The target's DirectFB/Mali userspace remains proprietary. Public kernel
sources do not establish the CHiQ panel model, LVDS/V-by-One wiring, timing,
local-dimming hardware, or exact colour/HDR pipeline. The M7322 DTS files and
the JVC MSD6886 overlays are board-family evidence only.

Confidence: **strong driver-family match; board configuration not found**.
