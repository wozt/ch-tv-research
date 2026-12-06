# Cryptography, TEE, and Secure-Boot Sources

The T31 tree includes `optee_linuxdriver`, `tee_api`, `tee_shm`, `sc`, and
mailbox/system infrastructure. The local MBoot SDK contains security/TEE
configuration families. Together they are useful references for TrustZone,
TEE shared memory, secure-controller interfaces, and boot security
architecture.

They do not provide CHiQ keys, authorisation material, or permission to
modify secure boot. Target OP-TEE/KL/armfw partitions remain signed and out
of scope. Multimedia paths may depend on secure state, but no bypass,
key-extraction, or live security experiment is part of this inventory.

Confidence: **architecture reference / partial source**.
