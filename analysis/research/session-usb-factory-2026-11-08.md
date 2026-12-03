
## USB / factory surface session (2026-11-08)

### Confirmed live
- USB key must have a **partition table** (MBR+FAT32) to mount at `/usb/sda1` — superfloppy mounts at `/usb/sda` and chicken's hardcoded path `/usb/sda1/%s` misses it.
- On insert, chicken shows dialog **"Run Changhong Comman ?"** (oui/non) → file `changhong_comman.sh` IS found and offered. After "Oui" **nothing executes** with 3 file formats tried (4 DSL lines, shell script with /dev/console writes, 55-variant fuzz file). DSL parse format still unknown OR feature gated (factory mode?).
- Boot-time check also produces nothing (rebooted with key inserted).
- `libmsrv_common_customer.so` (MSLIB) handles USB provisioning on mount: writes HDCP/Widevine/CI+/PlayReady/ESN/ULPK keys to EEPROM, imports `interta` calibration from `/OAD/ChanghongTool` or `/Customer/interta`, restores channel lists. All gated by **`auto flag` = false** → likely `KeyupgradeAuto` factory option.
- chicken contains full **FactoryModeApp/FactoryModeFrame** (factory.db `tbl_FactoryKeyUpgradeSetting`, options `KeyupgradeAuto`/`KeyupgradeForce`, `factory_poweron_mode` ini flag). NOT in app.cfg → not OpenApp-launchable (res:4). Entry method unknown (probably remote key combo or poweron flag).
- WebUI `OpenNativeUI command="open_from_webui: <cmd>"` dispatches inner commands to focused app scene 974 (seen: `factory_reset: now` → treated as source change). Command="X" without prefix → `Invalid command`.

### USB attack surface for later
- `system()`-style commands in libmsrv_common_customer.so with USB-influenced paths: `cp -vf %s/ChanghongTool/* %s`, `chmod 755 %s`, `%s -c %s`, `cp -f %s%s%s %s`, `ls %s%s | sort | awk >> %s` — filename injection possible IF auto flag enabled.
- chicken `system()` sites: DLNA thumbnail gen (`cd ` + path concat, potential filename injection via media filenames), DMPFileSelectorFrame, DMPTextPlayerFrame.

### Open questions
- Exact `changhong_comman.sh` DSL line format (strings suggest `Start Run Netflix App` etc. but no match observed).
- Factory menu entry sequence on U43H7L (remote combo? hidden settings path?).
- Whether `auto flag`/`KeyupgradeAuto` can be enabled without factory menu.

### changhong_comman.sh DSL — identified commands (9 Nov)

Plain-text strings in `chicken` (APP partition, ~/.rodata) — the USB
script `/usb/sda1/changhong_comman.sh` accepts command lines:

```
Start Run Netflix App
Start Run YouTube App      (+ "https://www.youtube.com/tv?%s&%s",
                            "launch=remote",
                            "additionalDataUrl=http://localhost:56789/apps/YouTube/dial_data#/")
Start Run Amazon App       (+ "AMAZON")
Start Run Browser          (+ "Sraf OpenBrowser")
```

- USB dialog "Run Changhong Comman ?" (oui/non) in chicken.
- `libmsrv_common_customer.so` handles the USB mount + key upgrade
  (CI+/HDCP/Widevine/PlayReady/ESN/ULPK/Netflix keys -> EEPROM/certificate),
  gated by "auto flag" (`Usb mount, but auto flag is false, return !!!`).
- The exact line format and gating remain to be confirmed on TV
  (previous tests: 3 formats tried, nothing executed -> probably
  factory mode / auto flag required, not the format).
- chicken = stripped, referenced strings via rodata tables (bsearch?),
  no direct xref found by pattern scan.

### chicken = ELF32 ARM EXEC non-PIE (vaddr = fileoff + 0x8000)

- `.text` 0x31b98-0x9ac8a8, `.rodata` 0x9ac8a8+, `.data.rel.ro` 0xa52930.
- The DSL strings ("Start Run X App") are reachable via **GOT** (`add r4,pc,r4` + `ldr r3,[r4,r3]`), not direct pointers — hence the absence of literal xrefs.
- Around vaddr 0xa2800-0xa3410: ~30 nearly identical mini-functions (~0x7c bytes) each loading a command string via GOT then calling a common helper (0x2f5ac = probably log/cleanup) — candidates = handlers for the USB `changhong_comman.sh` commands.
- No static dispatch table found (no pointers to these functions in the file) → likely dynamic registration.
- Verdict: line format + gating (auto flag / factory mode) to be confirmed empirically on TV — the binary is too large for a useful full RE here.

### Secure boot (in progress — subagent)

- Signature records = 272-byte "SECURITY" + ~256 bytes → RSA-2048 almost certain.
- Bootloader = ARM blob ~0x200000-0x480000 of the eMMC dump; module `MsSecureBoot.c`; strings "Get public key N/E fail", "Wrong RSA Key Index", "secure info store in MPOOL".
- MBOOT key bank: extract_keys.py outputs AESBoot/AESUpgrade (16 bytes) + RSA*_pub (empty at default offset).
- "Customer KeyBank" lead: MStar supports customer-provisioned keybanks — protection = ? (analysis in progress).

### Secure boot — full MsSecureBoot analysis (9 Nov, RE subagent)

**Mapping resolved**: bootloader blob at file `0x208200` → vaddr `0x23500000`
(delta `+0x232F7E00`). Bootinfo header `MBOT` v11-0.6.4.01 at `0x200000`,
board `MS84T_1BANTQ_181_MSD7223N`. U-Boot command table at file `0x44F670+`
(stride 0x1c). Addresses below = file offsets of the dump.

**Crypto confirmed**: RSA-2048 + SHA-256 + PKCS#1 v1.5.
`Secure_doAuthentication` (file `0x25291C`): rsa_main (`s^E mod N`, HW→Optee→SW)
then SHA-256 of the image bytes, compared to the block recovered at offset 224
(`00 01 FF..FF 00 | DigestInfo | H`), + memcmp 224-byte padding.

**What is signed**: the raw CONTENT of each signed partition/image
(SHA256(partition_bytes)). Signatures = "SECURITY" 0x110-byte records in
**MPOOL (dump 0x500000, 2MB)** — APP/MSLIB = 16 fragments each.
`CheckSignature` (`0x24B65C`) validates the secure-info header (SecureInfo ID
vs constant + flags). → **modifying APP/MSLIB/KL/RFS/cacert = auth fail**.

**Customer KeyBank**: MStar mechanism to replace verification keys slot 2.
`_LoadCustomerKeyBank` (`0x24CD80`) reads the keybank from secure storage;
`isCustomerKeyBankValid` (`0x24A0C4`) verifies it via RSA signature with the
**MStar root public key in RIU/secure storage (`0x1FC0xxxx`)** — not in the
image. Unprovisioned keybank = "Boot-Up is forbidden!".
TV boot log: "Customer key bank is not encrypted", keybank_done=1
(keybank exists but plaintext — active slot undetermined).

**Private key**: NONE on the device. rsa_main only does `s^E mod N`.
Root of trust = MStar public key in on-chip secure storage.

**Discovered U-Boot commands** (table `0x44F670-0x44F7B0`):
`authenticate`, `authenticateAN`, `store_secure_info`, `dumpSignature`,
`SecureInit`, `SecureBootCmd`, `checktee`, `rsa`, `sha256`,
`verify_sha256`, `kernelProtect`, `kbup` (update key bank), `nstar`,
`mmc read.p[.continue]`, `mmc write.p[.continue]`, `mmc crcall`,
`mmc part`, `loady`, `tftpboot`, `fatload usb`, `ext4load mmc`...

**Verdict on custom signature**: impossible without the RSA private key
(external, held by MStar/customer). Remaining avenues: TEE/secure processor
flaw, or exploitation of the U-Boot interface (bypass, not crypto break).
Unsigned partitions (customer, cusdata, APPCACHE, oad, CONFIG? no — CONFIG
is signed) remain our only mod ground.

### EXPLOIT — bypass signed-partition auth via runtime U-Boot patch (9 Nov)

**Concept**: the U-Boot bootloader executes from DRAM at fixed vaddr
`0x23500000` (= file `0x208200` of the dump, delta `+0x232F7E00`, position-fixed,
no relocation). From the `<< MStar >>#` console, the `mm` (examine) and `mw`
(write) commands allow patching the running code — **without touching the
eMMC or the signatures**. Lost on reboot.

**Single choke point**: `Secure_doAuthentication` @ vaddr
`0x2354A71C` (file `0x25291C`) — the ONLY RSA+SHA256 wrapper, 3 call sites
(keybank, _RawData_Authentication, IsImageRight). All test `r0==-1`
= failure; return 0 = success.

**Patch (2 words)**:
```
md.l 0x2354a71c 2      # verify: e59fc3f0 e92d4ef0 (original prologue)
mw.l 0x2354a71c 0xe3a00000   # mov r0,#0
mw.l 0x2354a720 0xe12fff1e   # bx lr
md.l 0x2354a71c 2      # verify: e3a00000 e12fff1e
```
→ `Secure_doAuthentication` always returns 0 = all partition auth
passes (APP, RFS, MSLIB, MWLIB, CONFIG, cacert, recovery,
authenticateAN).

**Boot coverage**: the boot script calls
`authenticate RFS 0 / APP 0 / MSLIB 0 / CONFIG 0 / cacert 0`
(strings @0x237299EE+). KL and armfw/tee remain encrypted by the secure
processor/OP-TEE → **do not modify them** (keep stock).

**⚠ icache**: no `icache` command — patch early at `<< MStar >>#`
before the auth code is fetched, otherwise stale. If needed, alternative
surgical patches (bne→b) at the call sites:
- `mw.l 0x23546ba4 0xea00006f` (_RawData_Authentication, file 0x24EDA4)
- `mw.l 0x23548484 0xea000072` (IsImageRight fragments, file 0x250684)
- `mw.l 0x23542068 0xea00006e` (keybank check, file 0x24A268)

**`partial_partition ON`**: legitimate env var that only authenticates
1 fragment out of 16 for filesystem partitions (IsImageRight skips
fragments != secure index) — weaker bypass but without patching,
the verified fragment must remain stock. `setenv partial_partition ON`
without saveenv suffices (read at runtime).

**Consequence**: we can flash a modified APP (patched apps,
modified WebUI, etc.) in U-Boot then boot with the patch active —
custom firmware on SIGNED partitions WITHOUT private key. The signature
remains invalid but the check is bypassed at runtime.

### Consequence of signed-partition mods + autopatch (10 Nov)

- `nstar` (official update) is a U-Boot command — its signature checks go
  through `Secure_doAuthentication` → PATCH AUTH covers it too.
- A modified signed partition (APP/MSLIB/...) only boots while the patch
  is applied at that boot. tvtool `autopatch on` re-applies it every boot
  as long as the UART adapter stays attached — PC-side persistence.
  Without UART attached the TV will NOT boot such a system (recoverable
  via UART/U-Boot, not a hard brick).
- No Linux-side MsSecureBoot library found in extracted rootfs/appfs —
  all auth lives in the U-Boot blob.
