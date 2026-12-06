# Power, Clock, and System-Management Sources

T31 provides concrete MStar source for `pm/mdrv_pm{,_io}.c`,
`dvfs/mdrv_dvfs.c`, `rtc/{mdrv_rtc,mstar-rtc}.c`, and
`r2/{mdrv_r2,mdrv_r2_io}.c`, plus supporting clock, PWM, LED, and CPU
calibration trees. These are SoC-family references for sleep/wake,
thermal/DVFS, clocks, RTC, PM51/R2 coordination, and visible power controls.

`lp_standby` and `clkm` require file-level verification in each branch before
they can be called implementations; their directory names alone are not used
as evidence.

The CHiQ board's PMIC, wake sources, thermal tables, LED wiring, and standby
firmware are not confirmed by these sources. Confidence: **strong family
match; exact board data not found**.
