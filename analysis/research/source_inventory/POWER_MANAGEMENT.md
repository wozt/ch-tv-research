# Power, Clock, and System-Management Sources

T31 provides MStar sources for `pm`, `lp_standby`, `dvfs`, `clkm`, `rtc`,
`watchdog`-adjacent kernel support, `leds`, `pwm`, and `CPU_calibrating`.
These are strong SoC-family references for sleep/wake, thermal/DVFS, clocks,
RTC, PM51/R2 coordination, and visible power controls.

The CHiQ board's PMIC, wake sources, thermal tables, LED wiring, and standby
firmware are not confirmed by these sources. Confidence: **strong family
match; exact board data not found**.
