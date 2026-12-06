# Kernel Sources and Configuration

The primary public kernel source is T31 Linux 4.9.44 with an M7322 ARM
Supernova/Utopia2K configuration at
`kernel/mstar/t31/4.9/.config_m7322_SMP_arm_supernova_emmc_nand_utopia2k`.
It enables `CONFIG_MSTAR_M7322`, CMA driver-buffer patches, and the
Utopia-to-kernel CMA bridge. It is not the stock CHiQ 3.1.10 kernel.

The target `analysis/stock/kernel/kallsyms.txt` confirms MStar CMA, MIU,
MPOOL, VDEC, and HVD/MVD symbols, supplying family-level corroboration. A
symbol-name overlap alone is not enough to claim code identity; kernel
version, compiler, static options, and target board configuration differ.

Useful source families under `drivers/mstar2/` include `hal/m7322`, `drv/cpu`,
`system`, `mbx`, `sem`, and `util`. The T22, T1, and MT9022 trees are kept
only as version/variant comparisons.

Confidence: **strong family match**, not exact source.
