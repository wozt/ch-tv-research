# Cryptography, TEE, and Secure-Boot Sources

T31 commit `d0011b595354dbb8da1671b61d880a683a4d8873` includes kernel-side
`drivers/mstar2/drv/optee_linuxdriver/`, `tee_api/`, `tee_shm/`, and `sc/`.
Its bootloader includes the C source
`bootable/bootloader/uboot-mstar/t31/sboot/src/optee_loader/ns_uboot_loader_optee.c`
and the loader assembly `sboot/src/optee_loader/tee_loader.S`. The loader
parses a MStar OP-TEE header, checks load boundaries and rollback metadata,
reads OP-TEE/ARMFW partitions, and invokes the AESDMA verification/decryption
path. It is an architecture source reference, not a CHiQ secure-boot match.

The associated M7322 AESDMA C sources are
`sboot/src/aesdma/src/drvAESDMA.c` and
`sboot/src/aesdma/src/hal/M7322/halAESDMA.c`, both marked
`GPL-2.0-only OR BSD-3-Clause`. The stock kernel independently has TEE SHM,
mailbox, and AES-related symbols, but no source identity has been proven.

They do not provide CHiQ keys, authorisation material, or permission to
modify secure boot. Target OP-TEE/KL/armfw partitions remain signed and out
of scope. Multimedia paths may depend on secure state, but no bypass,
key-extraction, or live security experiment is part of this inventory.

Confidence: **architecture reference / partial source**.
