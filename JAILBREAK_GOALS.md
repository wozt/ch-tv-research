# Jailbreak goals — CHiQ U43H7L (m7322 / MSD6886)

Status: TV unlocked via U-Boot + root bindshell TCP:2323 (FastLogo.sh in customer).
Full eMMC dump in analysis/dump/ (gitignored).

## Goals (in priority order)

1. **Dump all encryption keys**
   - TEE/optee (tee-supplicant, /dev/shm/dev/opteearmtz00), SECRETKEY DBG in UART logs
   - eMMC / per-partition crypto keys, certificates
2. **Uninstall applications**
   - apps in /applications (APP partition), /Customer/{NETFLIX,YTTV,AMAZON} (ext4 loop)
   - appmgr/app.cfg auto_start, APM framework
3. **Build a valid firmware update**
   - official package format (mscompress7), MbootUsbUpgrade.java script, repack_mstar.py
   - signature/verification to bypass or reproduce
4. **Install SSH**
   - static ARM dropbear/openssh, or bind a shell on :22 via FastLogo.sh
   - alternative already achieved: bindshell :2323 (persistent)
5. **Unlock everything**
   - factory mode (InterTACa/brunkey.sh touches boot1!), watchdog, secure boot checks
6. **Unencrypted boot / debug mode**
   - cmdline (te_mode=optee, SECURITY=ON, BRICK_TERMINATOR), U-Boot env, verified boot
7. **Decrypt everything**
   - encrypted partitions (if applicable), TEE secrets, customer db
8. **Full jailbreak**
   - persistent shell + SSH + app removal + custom firmware + unsecured boot

## Constraints / warnings
- /applications, /mslib, /cusdata mounted ro — remount rw for modifications (cusdata OK)
- customer partition = only safe place for persistence (FastLogo.sh + bindshell)
- customerbackup/brickbackup/oad = backups to exploit to recover original files
- InterTACa + brunkey.sh write to mmcblk0boot1 (factory) — DANGEROUS
- Variable DHCP TV IP (.201/.154) — tools/tvsh auto-detects
- UART: /dev/ttyUSB0 115200, log /tmp/uart_now.log, screen -r tvmon for monitoring

## RESOLVED
- **Display cold-boot shift**: `dbtable 1` at the U-Boot prompt (rebuilds the
  MBOOT panel table from current panel ini) — permanent fix, no longer needs
  the standby/wake cycle.
- **Unbrick x3** (Nov 9): APP auth fail → TFTP restore; MPOOL corrupted by
  store_secure_info → YMODEM restore; inconsistent secure info → official
  `nstar` update (MstarUpgrade.bin in oad) → cusdata factory reflash (dataIndex_73).
  See STATUS.md + analysis/secureboot/unbrick/UNBRICK.md.
- **SSH/dropbear + bindshell :2323 + tvremote :5555**: installed via customer
  partition (auto_start) — LOST on official update, backup in
  analysis/backups/customer_mod.img, restore = flash customer.
- **42 apps disabled** via app.cfg (customer) — same, to be restored.
- **DNS sinkhole** (customer) — same.
- **Secure boot understanding**: signed partitions (APP/MSLIB/KL/RFS/CONFIG/
  cacert/MBOOT) + MPOOL secure-info + store_secure_info (blob-only, NOT a
  re-signer). Private TEE/RPMB keys not extractable remotely.

## SSH — DONE (2024-11-08)
- Dropbear 2024.86 dynamic ARM/glibc2.18 in /Customer/dropbear, port 22
- Auth: password `<PASSWORD>` + key ~/.ssh/tv_chiq_key
- No kernel PTY -> dropbear patched (fake pty-req success + nopty fallback)
  + /Customer/sshd/ttylink = userspace terminal emulator (echo,^C,^U,^\,^Z)
- Persistence: /Customer/bootlogo/FastLogo.sh -> /Customer/sshd/start.sh
  (bind /root<-sshd/root, /etc/passwd<-sshd/passwd, watchdog dropbear)
- /Customer/profile: guard /dev/shm/.boot_profile_done (boot-once)
- Fallback: bindshell nc :2323

## Keys — results (SSH session)

### WebUI/SecretKey — RESOLVED
- `getSecretKey(modelName)` in WebUIService-0.3 / nfxdevsplash / netflix
- Algo : `key = modelName; while len<48: key += "mstar"; key.truncate(48)`
- For U43H7L : `U43H7Lmstarmstarmstarmstarmstarmstarmstarmstarms` (48 chars)
- Debug hash `3edc00ad` (unidentified, probably custom MStar)
- Used by : Netflix_Splash (sSecretKey), SRAF browser, WebUI TileManager

### TEE / OP-TEE — documented, not extractable offline
- Secure storage : `/certificate/tee/atee/` (ext4, certificate partition p4)
- Encrypted objects (hex names) : `/key/KpeKph` (Netflix), `/certificate/hdcp2_key.bin`,
  `ProvisionKeyBox.bin`, `/certificate/netflix/keyLadder`
- FEK keys rooted in RPMB/eFuse → not decryptable from eMMC dump alone
- Dumps : analysis/dump/secparts/{optee,RTPM,KL,certificate,armfw,cacert}.bin
- `KL.bin` = encrypted key ladder ; `RTPM.bin` = RPMB-like data ; `optee.bin` = OP-TEE image

### PlayReady
- secret/keys/ : playready_priv.dat, zgpriv.dat, bgroupcert.dat, devcerttemplate.dat
- cusdata : priv.dat / zgpriv.dat

### SSH — OPERATIONAL
- `ssh root@<DEVICE_IP>` pwd `<PASSWORD>` or key ~/.ssh/tv_chiq_key
- ttylink userspace (no kernel PTY) : echo/backspace/^C/^U OK
- Persistent : FastLogo.sh → /Customer/sshd/start.sh
- bindshell fallback : nc <DEVICE_IP> 2323

### Display — RESOLVED
- `dbtable 1` in U-Boot rebuilt the MBOOT panel table → correct image at cold boot

## Apps — debloat RESOLVED (2 layers)
- app.cfg : 14 widget sections renamed zz_ (launch blocked)
- UI Menu = WebUI HomePortal : /cusdata/config/WebUIConfig/WEB_UI_SKIN_*/**/config*.json
  - 86 files cleaned (all locales/countries/resolutions), ~600 entries removed
  - Kept : Source, settings, media, Netflix, Cobalt YTTV, AMAZON, Screen Cast, Sraf OpenBrowser
  - /cusdata remounted rw (mount -o remount,rw /cusdata) — redone at each boot if needed

## Firmware — ChiefUpgrade format DECODED
- Package = 64KB cleartext script (auto_update.txt) + concatenated mscompress7 (LZMA1) chunks
- Per chunk : filepartload → mscompress7 d → crc32 → 4-byte magic (cmp.b) → mmc write.p
- store_secure_info <part>Sign : signature stored in TEE at flash time (ROOTFS, APP, MSLIB, CONFIG, kernel, cacert)
- NO crypto signature on the package itself — CRC32 + magic only
- repack_mstar.py exists : replaces chunks (recompress + recalc crc32/magic)
- kernel = KL partition (bootm via bootcmd), verified by keySet/kernelSign in secure storage
- cusdata + customer : NO store_secure_info → freely modifiable by custom firmware
- setenv verify n during the update ; ForceUpgradePath /ChiefUpgrade_m7322_dvb.bin (USB)
