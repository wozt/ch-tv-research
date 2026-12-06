# Public Source Inventory

## Method and scope

The Amazon OSS Kernels organisation contains 20 public kernel repositories,
not a complete Fire OS userspace source release. The MStar repositories were
reviewed first because they are the only relevant platform family. Repository
metadata and branch tips were enumerated on 2026-12-06; local source copies
are ignored from Git and public publication.

| Repository | Relevant branches reviewed | Primary relevance | Status |
| --- | --- | --- | --- |
| [android_kernel_mstar_t31](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31) | 24 Fire TV product branches; local default: `insignia_4k_uhd/amazonfiretvedition_4k_uhd-7.6.4.6-20230601`, `d0011b595354dbb8da1671b61d880a683a4d8873` | M7322, Linux 4.9, Supernova/Utopia2K | Primary source |
| [android_kernel_mstar_t22](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22) | 8 product/version branches | Nearby MStar 4.9 TV family | Comparison tree |
| [android_kernel_mstar_t1](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1) | 2 product branches | Older MStar TV family | Comparison tree |
| [android_kernel_mstar_mt9022](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_mt9022) | 3 product branches | Different later MStar/MediaTek family | Comparison tree |

The organisation's remaining repositories are Amlogic, Broadcom, MediaTek, or
Capri platforms. They are catalogued as non-matching platform references and
were not treated as CHiQ sources.

## T31 source facts

- License: kernel source files carry GPL-2.0 identifiers or the Linux kernel
  licensing terms; individual bootloader files have their stated licences.
- Kernel path: `kernel/mstar/t31/4.9/`; board configuration:
  `.config_m7322_SMP_arm_supernova_emmc_nand_utopia2k`.
- The configuration selects `CONFIG_MSTAR_M7322`, MStar CMA driver-buffer and
  Utopia-to-kernel patches. It explicitly does **not** select generic
  `CONFIG_ION`; generic staging ION code is consequently a reference, not
  proof of the target's active heap set.
- Direct M7322 evidence includes `hal/m7322/` and ARM/ARM64 M7322 DTS files.
  The tree also contains JVC `MTCMSD6886` overlay/main-DTS files, which is a
  strong MSD6886-family lead but not evidence of CHiQ board identity.
- T31 is not kernel-only: its `bootable/`, `vendor/`, `packages/`,
  `prebuilts/`, and `fireos/` roots were inspected. In particular,
  `bootable/bootloader/uboot-mstar/t31/` includes M7322 SBoot/MBoot,
  eMMC/NAND, MIU, AESDMA, OP-TEE-loader, and board-header sources. The
  vendor tree includes a Mali Bifrost kernel source package, which is a later
  GPU generation and not a source match for the target Mali-470 userspace.
- The actual `mdrv_cma_pool.c` source is present. T31 omits the private
  `mdrv_cma_pool_io.h` and `mdrv_cma_pool_st.h` files, but T22 Linux 4.9
  supplies both at `drivers/mstar2/include/`. Their 32-bit New-Utopia ioctl
  structures reproduce every target `liblinux.so` payload size and word
  position. This is a strong ABI match, not proof that both kernels select
  the same heap configuration.

## Deduplication policy

Branch tip commits are recorded before material checkout. Identical paths are
compared by Git object ID before a second copy is retained. Sparse/partial
clones are preferred for neighbouring platforms. This avoids treating a
product-branch label as a separate source implementation.

## Limits

No public repository currently establishes the exact CHiQ board DTS, panel,
vendor userspace, signed partitions, or stock-kernel build recipe. The local
stock library/module comparisons in this inventory are the evidence for each
strong match.
