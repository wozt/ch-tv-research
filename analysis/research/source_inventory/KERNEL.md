# Kernel Sources and Configuration

The primary public kernel source is T31 Linux 4.9.44 with an M7322 ARM
Supernova/Utopia2K configuration at
`kernel/mstar/t31/4.9/.config_m7322_SMP_arm_supernova_emmc_nand_utopia2k`.
It enables `CONFIG_MSTAR_M7322`, CMA driver-buffer patches, and the
Utopia-to-kernel CMA bridge. The stock CHiQ kernel is also Linux 4.9.44+
(`#2`, built 2020-06-24); the unresolved difference is its board/product
configuration, patch set, and toolchain, not the kernel major/minor release.

The target `analysis/stock/kernel/kallsyms.txt` confirms MStar CMA, MIU,
MPOOL, VDEC, and HVD/MVD symbols, supplying family-level corroboration. A
symbol-name overlap alone is not enough to claim code identity; kernel
version, compiler, static options, and target board configuration differ.

Useful source families under `drivers/mstar2/` include `hal/m7322`, `drv/cpu`,
`system`, `mbx`, `sem`, and `util`. The T22, T1, and MT9022 trees are kept
only as version/variant comparisons.

Confidence: **strong family match**, not exact source.

## Concrete common driver evidence

The T31 tree contains C implementations and headers for `iomap`, `mpool`,
`gflip`, and `mma`, rather than merely Kconfig entries. Examples are
`drv/iomap/mdrv_iomap.c`, `drv/mpool/mdrv_mpool.c`,
`drv/gflip/mdrv_gflip_{io,interrupt}.c`, and `drv/mma/mma_{api,core,tee_inf}.c`.
Their Makefiles select M7322 HAL objects through `CONFIG_MSTAR_CHIP_NAME`.
This is directly relevant because stock kallsyms exposes `_MDrv_MIOMAP_Ioctl`,
`_MDrv_MPOOL_Ioctl`, `MDrv_MPOOL_IOC_FlushDache`, and
`_MDrv_GFLIPIO_IOCtl`, as well as `mma_userdev_ioctl`.

This shared naming and Linux 4.9.44 family elevates these particular drivers
to **strong implementation references**. It does not establish matching
ioctl command values or safe runtime behaviour without a target-binary
comparison.
