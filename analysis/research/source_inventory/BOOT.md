# Boot and Image Sources

## Provenance

- Repository/commit: [`android_kernel_mstar_t31` at
  `d0011b595354dbb8da1671b61d880a683a4d8873`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/tree/d0011b595354dbb8da1671b61d880a683a4d8873).
- Licence: the inspected SBoot AESDMA files are `GPL-2.0-only OR
  BSD-3-Clause`; each file retains its own licence notice.
- Target baseline: stock Linux is `4.9.44+ #2` (2020-06-24), not a 3.1
  kernel. The source branch remains a Fire TV product build, not CHiQ board
  source.

## Evidence

The local MStar MBoot SDK remains the primary source reference for the
documented CHiQ `mmap.ini` and boot-argument flow. It contains Monaco/
Supernova/eMMC configuration families, including `configs/monaco/` variants.
T31 additionally contains `bootable/bootloader/uboot-mstar/`, an MStar
bootloader lineage reference.

The T31 M7322 configuration and DTS provide board-family boot inputs, but
they are Linux 4.9/Fire TV material. The CHiQ stock boot stack and its
validated OAD `KL_pristine.bin` path remain a separate, signed firmware
chain. No source match for the CHiQ KL image, panel configuration, bootenv,
or partition image format has been established.

## Relevant paths

- Local SDK: `analysis/sdk/mstar-mboot/sboot/configs/monaco/`.
- T31: `bootable/bootloader/uboot-mstar/t31/`, including
  `sboot/inc/M7322/`, `sboot/src/mmc/`, `sboot/src/nand/`, `src/miu/`,
  `src/aesdma/`, and OP-TEE loader code.
- T31: `kernel/mstar/t31/4.9/arch/arm/boot/dts/m7322_*.dts`.

Confidence: **strong family match** for M7322 bootloader implementation and
**strong family match** for M7322 DTS support; the CHiQ board image is not
confirmed. This report is documentary only; it
does not permit bootenv, MBoot, U-Boot, OAD, or partition modification.

## M7322 SBoot/MBoot material actually present

| Kind | Exact path | What it establishes | Target relation |
| --- | --- | --- | --- |
| M7322 board headers | `bootable/bootloader/uboot-mstar/t31/sboot/inc/M7322/board/` | Board selection, M7322 board/chip declarations | C/header source; board variants are not CHiQ proof |
| SBoot eMMC/NAND | `sboot/src/mmc/`, `sboot/src/nand/` | Boot-media drivers and M7322 platform config | Source family reference |
| M7322 MIU/AESDMA | `sboot/src/miu/`, `sboot/src/aesdma/src/hal/M7322/` | Address/bus and secure-DMA hardware abstraction | Strong SoC-family source |
| U-Boot MStar app | `u-boot-2011.06/MstarApp/src/MsMmap.c`, `MsEnvironment.c` | `mmap.ini` parsing and LX memory boot-argument flow | Strong source-level match to prior CHiQ research |
| OP-TEE loader | `sboot/src/optee_loader/ns_uboot_loader_optee.c` | Static load/verify/decrypt control flow | Architecture reference only |

The M7322 AESDMA source consists of generic driver
`sboot/src/aesdma/src/drvAESDMA.c` plus the M7322 register HAL
`sboot/src/aesdma/src/hal/M7322/halAESDMA.c`. Named entry points include
`MDrv_AESDMA_SecureAuthen`, `MDrv_AESDMA_SecureMain`, and HAL operations for
input address, length, start, status, SHA direction, and hardware-key mode.
This aligns with the stock kernel's documented AESDMA/secure-memory surface,
but no source identity or security operation against the target is inferred.

`ns_uboot_loader_optee.c` defines an OP-TEE image header magic, validates
load ranges, reads the OP-TEE/ARMFW partitions, verifies body data, and then
dispatches the loader. Its anti-rollback and authentication logic is recorded
solely to explain partition dependencies; it must not be used to alter secure
boot or extract key material.

## MSD6886 JVC DTS lead

The repository includes ARM64 paths
`arch/arm64/boot/dts/m7322_JVC_MTCMSD6886{EU,US,UK}_*.dts`, including EU/US
main DTS and EU/US/UK overlays. These are explicit M7322/MSD6886 product
references. They are **not** CHiQ DTS files, and their ARM64 product setup
cannot be substituted for the stock ARM CHiQ board. They are useful for
identifying shared compatible strings, peripheral names, and configuration
conventions only.
