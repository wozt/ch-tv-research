# env — eMMC/MPOOL environment block

MStar env layout (verified on real dumps):

- 4 copies total, ALL inside the MPOOL eMMC partition (p2 @ 0x500000):
  - live pair: eMMC 0x674000 / 0x684000 (MPOOL +0x174000/+0x184000)
  - rescue pair: eMMC 0x6E0000 / 0x6F0000 (MPOOL +0x1e0000/+0x1f0000,
    read by BrickTerminator RestoreEnv)
- Format per copy: crc32(zlib) over data[0xFFFC], stride 0x10000, no flags byte.
- Required vars enforced by `tools/envfix/` (runs at boot + 60s watchdog):
  `partial_partition=ON` (cold-boot panel/cusdata mount) and `db_table=1`
  (keeps MBOOT on read_dbtable instead of rewriting the MPOOL panel record).
- Root cause of the OFF flip (SDK source MsSecureBoot.c): MBOOT
  authenticates RFS/MSLIB/APP every boot; with partial auth ON it checks
  ONE RANDOM sub-image per partition. A transient Secure_doAuthentication
  failure (bad eMMC read / crypto glitch) → DisablePartialAuthentication
  → setenv OFF + saveenv → Secure_HaltCPU. envfix repairs the symptom;
  the transient itself is not preventable from user space.
- History: partial_partition flipped OFF twice → "Panle is not ready"
  warmboot loop. See `../secureboot/unbrick/UNBRICK.md` and `../findings.md`.
