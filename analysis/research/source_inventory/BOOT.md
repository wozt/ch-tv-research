# Boot and Image Sources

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
