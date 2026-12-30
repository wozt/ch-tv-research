# Unbrick CHiQ U43H7L — UART / U-Boot / eMMC patch (2026-11-08)

Recovery session after bricking following a flash of the official firmware
v1.1.8 (`ChiefUpgrade_m7322_dvb.bin`): black screen + watchdog loop.

## Root cause of the brick

- The v1.1.8 package is **generic**: its `cusdata` partition only contains
  `dataIndex_1..63.ini`. This TV has `projectID = 73` (read from SPI by MBOOT,
  log `projectID --> 73`), so the system looks for
  `/cusdata/config/dataIndex/dataIndex_73.ini` → missing →
  `ASSERT FAIL: SystemInfo::LoadModuleIniFile()` → tvos dies → chicken waits
  for `mstar.TimerManager` indefinitely → watchdog reset → loop.
- The `cusdata_projectid` bootarg is **rewritten by MBOOT on every boot**
  (`set cusdata_projectid=73 to bootargs OK`) from the SPI projectID —
  modifying it in the U-Boot env is pointless.
- `dataIndex_10.ini` = exact **U43H7L** config (same panel
  `C430Y19-7N_UHG7LSS01`) → `dataIndex_73.ini` = a copy of
  `dataIndex_10.ini` is the correct content.

## UART console → U-Boot (access validated)

- Wiring: HDMI2 pin2 = TV UART-TX → adapter RX ; pin14 = TV UART-RX ←
  adapter TX ; pin17 = GND. 115200 8N1.

![UART wiring schematic](../schematics/schematics_wirering.png)
- Sending `\r` during the MBOOT window interrupts autoboot →
  prompt `<< MStar >>#` (U-Boot 2011.06 custom MStar).
- **Important**: in the Linux phase, RX (pin14) no longer decodes our bytes
  (responses `^@`) — pin probably re-muxed by the kernel. U-Boot alone
  accepts commands.
- `ttyS0::respawn:-/bin/sh` exists in the inittab (a root shell is planned)
  but is unusable as long as Linux RX is dead.

## U-Boot — useful commands discovered

- `mmc part` / `mmc look <name>`: partition table (start in **512-byte
  sectors**, but passed in **hex** in the commands).
- `mmc read.p <addr> <partition> <size>`: reads a partition from its start.
- `mmc read.p.continue / write.p.continue <addr> <partition> <offset> <size>`:
  offset = **512-byte sectors in hex**, size = **bytes in hex** (verified
  experimentally — asymmetric!).
- Absolute `mmc write`/`read` do NOT fall on the same region as `*.p` —
  use only the `.p` variants.
- `ext4ls mmc 0:19 /...`: ext4 read on the cusdata partition (p19).
  **No ext4write** — writing only via raw blocks through `write.p.continue`.
- `loady <addr>`: ymodem (SOH 128-byte and STX 1KB accepted, CRC mode).
  `loadb` kermit, `loads` S-record also available.
- `usb start 0|1|2`: **no USB port detects a device in U-Boot**
  (host probably unpowered outside Linux) → `udstar`, `usb2mmc`, `fatwrite`
  unusable in this state.
- `boot`/`bootm` **cannot boot the kernel**: KL is encrypted/signed,
  `Wrong Image Format`. Only MBOOT does the secure-boot → impossible to force
  `init=/bin/sh` via env (MBOOT rebuilds bootargs at every boot anyway).
- Factory commands: `bootcheck`, `bootargs_set`, `ac`/`dc` (bootargs),
  `auto_flash`, `bstar`, `custar`, `cnstar`, `costar`, `bin2emmc`,
  `emmcbootbin`, `flashbin`, `store_secure_info`, `usb_partial_upgrade_to_emmc`,
  `udstar`, `BrickTerminator`, `testmode`, `update_mode`.

## eMMC partition table (mmc part)

| # | name | start (sect) | size (sect) |
|---|-----|--------------|----------------|
| 10 | KL | 0x92000 | 0x6000 |
| 12 | RFS (root squashfs) | — | — |
| 16 | CONFIG | — | — |
| 17 | APP | — | — |
| 18 | MSLIB | — | — |
| 19 | **cusdata** | **0x294880** | **0x28A000** (1.36 GB) |

## cusdata patch plan (9 ext4 blocks to write)

Reference image: `/tmp/orig_parts/cusdata.img` (= official v1.1.8 package,
extracted via `scripts/extract_mstar_mscompress7.py --partition cusdata`).
Modified image: `analysis/secureboot/unbrick/cusdata_mod.img` (dataIndex_73.ini added,
647 bytes of useful diff).

4 KB ext4 blocks that differ → byte offset in the partition →
`mmc write.p.continue <ram> cusdata <offset_hex> <size_hex>` command:

| RAM segment | ext4 blk | offset (hex) | size (hex) | content |
|---|---|---|---|---|
| 0x24000000 | 0-1 | `0` | `2000` | superblock + GDT |
| 0x24002000 | 90 | `5A000` | `1000` | group 1 block bitmap |
| 0x24003000 | 105 | `69000` | `1000` | group 0 inode bitmap |
| 0x24004000 | 240 | `F0000` | `1000` | inode table (inode 1914) |
| 0x24005000 | 14380 | `382C000` | `1000` | directory block (dirent) |
| 0x24006000 | 34805-07 | `87F5000` | `3000` | dataIndex_73.ini data |

Ready payload: `analysis/secureboot/unbrick/payload_cusdata_patch.bin` (36,864 bytes,
6 segments concatenated in the order above).

Checks already done on the TV side: inode 1914 is free (region read = zeros,
identical to the pristine image) → safe write. cusdata has probably not
drifted since the flash (bootloop crashes before any settings write).

## ymodem transfer state

- `loady 0x24000000` answers `## Ready for binary (ymodem) download` and sends
  `C` in CRC mode.
- Scripts: `analysis/secureboot/unbrick/uart_bridge3.py` (logged bridge,
  `/tmp/uart_live.log` + `/tmp/uart_in.txt`, optional auto-CR via
  `/tmp/uart_autocr`), `analysis/secureboot/unbrick/ymodem_flash3.py` (send + writes +
  ext4ls verification).
- Problem encountered: very slow ACKs (~10/288 blocks) — the script died
  along the way. Leads: use STX 1024-byte (36 blocks instead of 288),
  make the ACK-wait more reliable, or test `loads` (S-record, text lines
  via the bridge).
- **After the writes**: `ext4ls mmc 0:19 /config/dataIndex` must list
  `dataIndex_73.ini`, then `reset` → MBOOT rebuilds normal bootargs → the TV
  should boot (v1.1.8 + correct panel config).

## Session files

- `analysis/secureboot/unbrick/payload_cusdata_patch.bin` — data to write (36 KB)
- `analysis/secureboot/unbrick/cusdata_mod.img` / `cusdata_v118_orig.img` — ext4 images
  (1.3 GB each, not meant for git)
- `analysis/secureboot/unbrick/uart_bridge3.py`, `ymodem_flash3.py`
- UART logs: `/tmp/uart_live.log` (volatile), copies in `analysis/`
- Complete fixed package (v1.1.8 + dataIndex_73.ini, MBOOT flashes):
  `/tmp/ChiefUpgrade_fix.bin` — unnecessary if the cusdata patch works, but
  remains the fallback if we find a USB/factory path.

## Remaining to do

1. Finish the payload → RAM transfer (ymodem STX or loads).
2. The 6 `mmc write.p.continue`.
3. `ext4ls` check + `reset` → normal boot expected.
4. On failure: retry with STX, or restore cusdata from
   `MstarUpgrade_backup.bin` (brickbackup) via the U-Boot command
   `usb_partial_upgrade_to_emmc` if USB ever works.
5. Once the TV is repaired: resume the network surface audit (see
   `analysis/research/session-usb-factory-2026-11-08.md`).

## Post-recovery: root shell via customer partition (2026-11-08)

### Problem
- TV booted (userspace OK) but display shifted/crossed → panel timing mismatch.
- Original `dataIndex_73.ini` lost (v1.1.9 cusdata never dumped; the file does not
  exist in the eMMC dump either = v1.1.8 firmware only).
- ttyS0 shell present (`inittab: ttyS0::respawn:-/bin/sh`) but **RX dead in Linux
  phase**: pin14 probably re-muxed by the kernel. RX OK in U-Boot only.

### Solution: FastLogo.sh hook + bindshell
- `rcS` executes `/Customer/bootlogo/FastLogo.sh` if it exists (customer = ext4 RW,
  mounted at line ~9 of rcS, check at line ~50).
- No telnetd/dropbear/nc in the firmware; busybox has no telnetd.
- `gdbserver` and `devmem` exist in /bin and /sbin.
- Cross-compiled `bindshell.c` → ARM static (~390 KB), listens on TCP:2323, fork+exec /bin/sh.
- `customer_mod.img` = original customer.img + `/bootlogo/FastLogo.sh` (launches
  bindshell in a loop after 20 s) + `/bindshell` (chmod 777 at boot).
- Flash: entire customer partition (0x9600000 bytes) in 19 chunks of 8 MB via
  `tftpboot` + `mmc write.p.continue 0x24000000 customer <sector> <size>`.
  offset = 512-byte sector relative to the partition; size in hex bytes.
- Script: `analysis/secureboot/unbrick/flash_customer.py` (waits for 'MStar >>#', sends
  estart + env + chunks + reset). Gotcha: the U-Boot prompt contains 'MStar' —
  must match 'MStar >>#' otherwise false positive on Linux logs.

### Display debug
- dataIndex_73.ini = copy of dataIndex_10.ini (panel C430Y19-7N_UHG7LSS01).
  Variant tested afterwards: dataIndex_48.ini → panel C430Y19-7N_UCG7LSS01
  (its internal m_pPanelName = UHG7LSS01_2, matches the v1.1.9 log!).
- Untested remainders: di_33 (UHG7NSS01), di_41 (UCG7NSS01), di_49 (UCG7LSS01).
- With a root shell: edit /cusdata/config/dataIndex/dataIndex_73.ini directly
  (remount cusdata rw) and quickly iterate on variants / timing params.

### Follow-up (root shell obtained)
- Customer flash succeeded: 150 chunks of 1 MB (8 MB chunks time out ~50 s
  in tftpboot -> U-Boot time limit). Script
  `analysis/secureboot/unbrick/flash_customer_1m.py` (integrated prompt catch +
  "Bytes transferred"/"blocks written" check at each step).
- bindshell active: `nc <DEVICE_IP> 2323` -> uid=0. Helper `tools/tvsh`.
- `/dev/mmcblk*` absent -> `mknod /tmp/emmc b 179 0` (boot0=179:32,
  boot1=179:64) then `cat /tmp/emmc` streamed over TCP.
- Full dump in `analysis/dump/` (gitignored): mmcblk0.bin 3.9 GB +
  boot0/boot1 2 MB each. Scripts: `analysis/research/dump_emmc.py`.

### Display bug: cold-boot panel init (RESOLVED workaround)
- Symptom: image shifted/superimposed after cold boot with dataIndex_73 ->
  panel C430Y19-7N_UCG7LSS01.ini (internal name UHG7LSS01_2).
- CONFIRMED: sleep->wake cycle (remote power) FIXES the display every time.
  Resume path calls `MSrv_Backend::ursaResume` -> full Ursa/panel re-init.
  Cold boot skips part of this init (MBOOT pre-inits panel for boot logo).
- Panel ini itself is CORRECT (DualPort=0 needed; =1 makes it worse).
- Workaround: after any cold boot, do one sleep/wake cycle.
- TODO: find app-level standby trigger (tvos/chicken IPC) to auto sleep/wake
  at boot, or invoke panel re-init directly; kernel `echo mem` suspend is
  blocked (Device or resource busy).
- TV IP varies via DHCP (.201 or .154) — tools/tvsh auto-detects.

### DISPLAY BUG — SOLVED (dbtable 1)
- Root cause: MBOOT keeps its OWN panel config table ("dbtable") built at
  flash time. After the v1.1.9->v1.1.8 downgrade the dbtable was stale ->
  panel initialized with wrong timing from the CHiQ logo onward; Linux
  inherited the bad state. Sleep/wake worked because ursaResume re-inits.
- FIX: at U-Boot prompt run `dbtable 1` (rebuilds table from current
  /cusdata panel ini), then `reset`. Display correct at cold boot.
- Documented in Customer_1.ini comments: after changing panel ini path with
  MBOOT logo enabled, must run `dbtable 1`.
- panel_path is NOT a U-Boot env var (it lives in bootargs generated by
  bootcmd). MBOOT cmds seen: panel_init, panel_pre_init (init by panel.ini).

## Recovery 2026-11-09 — Auth APP FAIL (signed partition modified)

### Cause
- Test `mount -o remount,rw /applications` + creating/deleting `.wtest` →
  APP filesystem modified → hash ≠ `applicationsSign` (secure storage) →
  `Secure_doAuthentication: Auth. APP FAIL` → hang "Panel init first!!" →
  bootloop (no WDT on this hang).
- **Golden rule: NEVER write to signed partitions** (APP, MSLIB,
  KL, RFS, CONFIG, cacert, ROOTFS). `customer`/`cusdata`/`customerbackup` = free.

### Validated recovery (no USB, via TFTP)
1. UART: spam `\r` ~30/s continuously → prompt `<< MStar >>#` (daemon
   `/tmp/uboot_daemon.py`, fifo `/tmp/ubcmd`).
2. `estart` + `setenv ipaddr <DEVICE_IP>` + `setenv serverip <DEVICE_IP>`
   (EMAC up, fixed IP — dhcp works too).
3. TFTP server: `in.tftpd` already running on :69 serving `/srv/tftp`
   (uploads refused — copy via `sudo cp`).
4. APP.img (600MB, md5-identical to the original) split into 19 chunks of 32MB
   (`/tmp/tftproot/app_00..18`).
5. Loop: `tftpboot 0x22000000 app_XX` (~9s) then
   `mmc write.p.continue 0x22000000 APP <sector_hex> <size_hex>`.
   - **offset = 512-byte sectors in hex** (proven: offset 0x12C000 = partition
     size → refusal "bigger than partition"), size = bytes hex.
   - Chunk i → offset `i*0x10000` sectors, size `0x2000000` (last
     `0x1800000`).
   - **Gotcha**: sending write during tftpboot = lost command
     (UART FIFO). Wait for "Bytes transferred" (by log offset) first.
6. `reset` (NOT `boot` — signed KL → "Wrong Image Format", only MBOOT
   does the secure-boot). Auth passes → normal boot.

### Result
- TV booted, SSH/dropbear/bindshell OK, `customer` intact (42 disabled
  apps preserved), tvremote to be relaunched manually.

---

## Incident 2 (Nov 9) — secure info MPOOL corrupted + official update

### Sequence of events
1. Tested `store_secure_info` (thought = re-sign) → it wrote records into
   **MPOOL** (secure storage, 2MB) → corrupted (CRC `FF2D097A` vs original
   `39F3FB4A`).
2. APP restored to stock (verified block-by-block) → auth still fails:
   `wrong sub image num,larger than FRAGMENT_NUM(16)` then
   `SecureInfo ID compare fail` → `Please do sw upgrade` → `jump_to_console`.
3. **MPOOL restoration**: dump `/tmp/MPOOL_orig.bin` (Nov 8) sent via
   **YMODEM** (`loady 0x24000000`, ~11min) → `mmc write.p.continue
   0x24000000 MPOOL 0 200000` → read-back CRC `39F3FB4A` OK.
   → APP auth passes again, boot progresses… but `SecureInfo ID compare fail`
   persists on another zone → recovery console.
4. **Official update**: `oad` partition (ext4 580MB) extracted from the
   eMMC dump, `/MstarUpgrade.bin` (ChiefUpgrade_m7322_dvb.bin) injected via
   debugfs → 19 chunks TFTP → `nstar` → ~header script executed:
   rmgpt + recreate + flash all partitions + `store_secure_info` with
   the real signature blobs → secure info regenerated → **Linux boots OK**.
5. **New problem**: cusdata from the package = stock WITHOUT
   `dataIndex_73.ini` → `ASSERT FAIL SystemInfo.cpp:10226` → tvos crash
   loop → `MsApi_BrickTerminator` → auto recovery from `brickbackup`
   (`MstarUpgrade_backup.bin`) → same result → loop.
6. **Fix**: factory cusdata extracted from `mmcblk0.bin` (Nov 8 dump,
   `/tmp/cusdata_factory.img`, 1.36GB, UUID 57f8f4bc) → 41 chunks TFTP →
   `mmc write.p.continue ... cusdata` → reboot.

### Lessons
- `store_secure_info <sym> <adr>`: the 2nd argument = address of a VALID
  signature blob in DRAM (not the partition image). Official usage =
  after `filepartload`+`mscompress7`+CRC patch of a small blob from the package.
- Never call it with a partition image: MPOOL corruption.
- `dumpSignature <KL|RFS|MSLIB|APP|MWLIB|LIB|CON>`: dumps the SECURITY
  records (0x110 bytes); APP/MSLIB = 16 records.
- After official update: ALWAYS re-flash factory cusdata
  (dataIndex_73.ini absent from the package) + re-apply customer mods.
- `mmc read.p` of a large partition (580MB) can "hang" for minutes —
  do not enqueue commands during (they are sent live afterwards).

---

## Recovery 2026-11-11 — signed ext4 partition layout (64 KiB header) + mount EINVAL

### Symptoms
- After reflashing signed partitions (APP/MSLIB/CONFIG/cacert) with raw
  package images: kernel boots, init runs, but
  `mount: mounting /dev/shm/by-name/{MSLIB,APP,CONFIG} failed: Invalid argument`
  → `/applications` empty → `bigbang: not found` → no chicken →
  `mstar.TimerManager` assert → watchdog loop. Black screen.
- e2fsck on by-name devices reported BOTH `Bad magic number in super-block`
  AND `clean, N files` results for the same partitions.

### Root cause — partition layout discovered
- Signed ext4 partitions (APP, MSLIB, CONFIG, cacert) on eMMC have a
  **64 KiB header area BEFORE the ext4 filesystem**:
  - In `mmcblk0.bin` dump: first non-zero byte at partition+0x10401;
    ext4 superblock magic at +0x10438 (fs starts at +0x10000).
  - The fs size = partition_size - 64 KiB exactly
    (e.g. APP fs = 629,080,064 B = 600 MiB - 64 KiB).
- Package images (`ChiefUpgrade` extracts) contain the fs at offset 0
  with size = FULL partition size → writing them at U-Boot offset 0 makes
  the fs 64 KiB too large for the kernel block device → mount EINVAL.
- **Correct image to flash = dump partition content SHIFTED: write
  `dump_<PART>.bin[0x10000:]` (fs only, exact device size) at offset 0**,
  OR equivalently keep the 64 KiB zero prefix only if U-Boot's partition
  start maps to the header start — verified empirically: fs-at-offset-0
  is what the kernel mounts.
- Unsigned ext4 partitions (customer, cusdata, APPCACHE, certificate,
  oad, brick*) have NO 64 KiB prefix — package/fs images flash as-is.

### MPOOL note
- `mmcblk0.bin` MPOOL region (offset 0x500000, 2 MiB) CRC32 = `40591B6A`
  differs from `MPOOL_orig.bin` (`39F3FB4A`) — MPOOL evolves (counters).
  The dump's own MPOOL is the one consistent with dump partitions.
- After restoring dump MPOOL: CRC read-back verified `40591B6A`.

### Tooling gotchas hit
- `tvctl.py flash` queues ONE sequence (`seq_clear()` per call) — never
  queue several flashes back-to-back; only the last survives.
- Engine chunks land in `/tmp/chiq_tftp/` — MUST `sudo cp` them to
  `/srv/tftp/` BEFORE the sequence reaches the first tftpboot, else
  `*** ERROR: serverip not set` / `File not found` BUT the
  `mmc write.p.continue` still executes → **stale DRAM written to the
  partition** (this corrupted KL/dtb/optee once — reflashed from dump).
- U-Boot loses its network env on every `reset` — re-set ipaddr/serverip/
  netmask/gatewayip + `estart` before each flash session.
- `mmc read.p 0x24000000 KL 0x600000` (12 MiB) crashed U-Boot (data abort)
  — keep single reads ≤ ~4 MiB.
- ttyS0 root shell exists but RX is dead in Linux phase — no interactive
  shell; bindshell :2323 needs CONFIG mounted (tunenetwork.sh) so it is
  unavailable while CONFIG is broken.

### State after this recovery
- eMMC signed partitions = dump content (fs-only writes at offset 0),
  MPOOL = dump MPOOL (`40591B6A`), cusdata = factory, customer = mods.

---

## Recovery 2026-11-11 (night) — full signed restore + DirectFB crash RESOLVED

### What was flashed (all verified `written: OK` per chunk)
- Signed ext4 partitions rewritten with **fs-only dump content**
  (`dump_<PART>.bin[0x10000:]`, exact partition-64KiB size) at offset 0:
  APP (19 chunks), MSLIB (10), CONFIG (2), cacert (1).
- Small signed partitions from dump: armfw, dtb, KL (12 MiB), optee.
- MPOOL = dump version, read-back CRC32 `40591B6A` verified.
- cusdata = `cusdata_factory.img` (41 chunks) — contains `dataIndex_73.ini`.
- customer = `customer_live_mod_clean.img` (5 chunks) — mods + tools.
- `dbtable 1` run at U-Boot (rebuilds MBOOT panel table from cusdata).

### Symptom that remained
- Kernel boots, ALL mounts succeed (`Mounting mslib/apps/appcache`,
  e2fsck clean), tvos starts → DirectFB init →
  `*** Error in /applications/bin/tvos: double free or corruption (fasttop)`
  in `libdirectfb_mstar_linux_input.so` during `DirectFBCreate` cleanup →
  chicken waits `mstar.TimerManager` → assert → watchdog loop.

### ROOT CAUSE — incomplete manual boot sequence (NOT firmware corruption)
- Normal power-on boot does **NOT** go through U-Boot: MBOOT runs a compiled
  sequence then jumps to KL directly. Interrupting autoboot (`\r`) drops into
  U-Boot where `boot`/`bootm` CANNOT boot the encrypted KL — the manual
  sequence must replicate MBOOT.
- Our sequence `SecureInit; readArmFw; readOptee; readKL; bootKL` was missing
  the **panel steps** → GOP/input hardware left in a bad state → heap
  corruption inside the DirectFB input driver at init.
- MBOOT real flow (from `[AT][MBoot]`/`[AT][MB]` tags in the MBOOT image):
  `panel_pre_init` → `SecureInit` → `readArmFw;readOptee` ("Boot Nuttx",
  starts core1 NuttX = keypad/IR/panel assist) → verify tee/KL →
  `readKL` (mmc read.p KL + `mmc read.p 0x23000000 dtb 0x0100000`) →
  `bootKL` (SecureKLBoot → `bootm`) → `panel_post_init` (backlight on).
  `bootargs_set` runs automatically just before "Hit any key".
- **RESOLUTION: let autoboot run (cold boot, no key press) → TV boots
  perfectly, image OK, bindshell :2323 + sshd :22 up.** The manual sequence
  is only needed for recovery; tvtool now has a FULL BOOT button queuing
  `panel_pre_init; SecureInit; readArmFw; readOptee; readKL; panel_post_init;
  bootKL`.

### CUSTOM KERNEL BOOT — VALIDATED (2025-11-12)

`readKL` decrypts the KL partition into a **standard U-Boot uImage** at
`0x37100000` (LX_MEM2): magic `0x27051956`, name `Linux-4.9.44+`,
data size `0x8D8C58` = 9,276,504 B, load/entry `0x20208000`, followed by
~3.3 MiB of trailing signature/security data (total 12 MiB written).
`bootKL` resolves to `bootm 0x37100000` via `E_LX_MEM2_ADR` (+0x20000000).

The pristine `readKL` output was captured by dumping `0x37100000` to
APPCACHE right after `readKL` (before `bootKL`):
`mmc write.p.continue 0x37100000 APPCACHE 0x5A000 0xC00000 0`
(offset/size = 512B sectors / bytes). Saved as
`analysis/secureboot/partitions/KL_readKL_pristine_12MB.bin`.
NOTE: a `/dev/mem` dump of `0x37100000` AFTER boot is NOT the same image —
~5.5 MB differ (regions 0-2 MB and 8-11 MB are rewritten during boot).
`analysis/secureboot/partitions/KL_readKL_full_12MB.bin` is that post-boot dump.

**Working custom-boot sequence** (image file inside ext4 `/OAD`):

```
panel_pre_init; SecureInit; readArmFw; readOptee; panel_post_init
mmc read.p 0x23000000 dtb 0x100000          # DTB is REQUIRED (readKL does it internally)
ext4load mmc 0:21 0x37100000 /<image>.bin   # any 12 MiB image, e.g. KL_pristine.bin
bootKL
```

- `bootm`/`iminfo` accept the image (`Legacy image found`, CRCs OK).
- **The DTB step is mandatory**: without `0x23000000` the kernel crashes
  silently right after `Starting kernel ...` (the two
  `E_LX_MEM3/4_ADR fail` lines are benign — they appear in stock boots too).
- `setenv bootargs ...` **DOES reach the kernel** — U-Boot `bootm` writes
  env `bootargs` into the dtb `/chosen/bootargs`, overriding whatever the
  dtb file contains. A custom dtb is therefore NOT needed for cmdline
  changes; `setenv` is the way (verified: `loglevel=8` produced full
  kernel logs, `root=/dev/mmcblk0p21` mounted our ext4 rootfs).
- Stock kernel still prints `[AT][KR]...` messages on ttyS0 despite `quiet`.
- Verified end-to-end: TV booted to full userspace (SSH + HbbTV logs on UART).

### CUSTOM ROOTFS — first boot (2025-11-12, panicked then fixed)

Minimal rootfs deployed directly into `/OAD` (p21 ext4, rw):
`init` script + busybox 1.23.2 (ARM, glibc 2.18 libs in `/lib`) +
`/etc/passwd` + dropbear (`/usr/sbin/dropbear` from `/Customer`) +
`/etc/dropbear_ed25519_host_key` + `/root/.ssh/authorized_keys` +
`/usr/share/udhcpc/default.script` (DHCP client script — busybox udhcpc
needs it or no IP is configured).

Boot args used: stock cmdline but `root=/dev/mmcblk0p21
rootfstype=ext4 rw` via `setenv bootargs` (no `quiet`, `loglevel=8`).

Result: kernel mounted p21 as `/`, ran our `/init`, printed the banner,
started udhcpc + dropbear — then **panic** because the init ended with
`exec sh </dev/console` and `/dev/console` did not exist (devtmpfs not
mounted/absent). Fix: `exec /bin/sh` with NO redirect (init already
inherits kernel console fds) + `[ -e /dev/console ] || mknod /dev/console
c 5 1` fallback.

### CUSTOM ROOTFS — second boot (2025-11-12, WORKING + diagnosed)

Retest with `exec /bin/sh` (no redirect): **boots cleanly, no panic**.
Kernel mounts p21, banner prints, `#` prompt appears, init stays alive
(uptime verified >40 s). Kernel MStar threads keep spamming
`projectID = 73` / `IRWhiteBalance` messages on ttyS0 — cosmetic only.

**UART shell input does NOT work**: bytes sent to ttyS0 never reach the
`sh` stdin (no echo, commands have no effect — verified: no output files
appeared). `reboot -f` typed on UART does nothing. **Confirmed dead on
stock too** (2025-11-12): stock `inittab` has `ttyS0::respawn:-/bin/sh`
yet typing on UART does nothing; `/proc/tty/driver/serial` shows
`rx:0` — the kernel UART RX path never receives bytes even though U-Boot
RX works fine on the same wiring. Kernel/driver-level dead end, not a
rootfs issue. UART is TX-only past the U-Boot stage — do not send UART
commands then. Workaround: init writes diagnostics into the rootfs
itself (`/init_status.txt`, `/ps.txt`, `/if.txt`, `/mnt.txt`,
`/dev.txt`, `/dropbear.log`) readable from stock as `/OAD/*.txt`, and
SSH for real interaction.

Diagnostics collected (init v3):
- Static IP works: `eth0 UP <DEVICE_IP>/24` (no DHCP needed).
- Mounts OK: proc, sysfs, tmpfs. **devtmpfs is NOT mounted by the
  kernel** and devpts mount failed (probably unsupported).
- `/dev` ships static nodes: `console` (c 5,1 — that's why the console
  works), `pts/` dir, and `null` was a **regular file** (fixed:
  `mknod c 1 3`).
- **dropbear failed with `Permission denied`** — the binary was copied
  without `+x`. Fixed with `chmod 755` (persistent in `/OAD`).
- `/etc/passwd` + `/root/.ssh/authorized_keys` present (stock passwd
  copied over, root hash + our pubkey).

### CUSTOM ROOTFS — third boot (2025-11-12, SSH WORKS)

Two more dropbear bugs found and fixed:
1. `dropbear -E` → **`Invalid option -E`** (v2024.86 has no `-E`); it
   printed usage and exited. Removed the flag.
2. Pubkey auth still denied after that → `authorized_keys` was owned by
   `SystemSe:SystemSe` (tar preserved ownership). Dropbear rejects key
   files not owned by root/the user → `chown -R 0:0 /OAD/root` +
   `chmod 700 /OAD/root`, `600 authorized_keys`.

Result: **full root SSH on the custom rootfs** —
`ssh -i ~/.ssh/tv_chiq_key root@<DEVICE_IP>` → `uid=0(root)`,
dropbear PID running, `Pubkey auth succeeded`. Static IP `.154`,
eth0 UP (RX/TX counters live, IPv6 SLAAC also configured).

Known leftovers: UART input still dead (use SSH/files), devtmpfs not
mounted by kernel (static `/dev` nodes used), kernel MStar threads spam
ttyS0 (cosmetic).

**No kernel PTY anywhere**: the kernel has NO devpts (`mount -t devpts`
→ `No such device` even on stock; `/proc/filesystems` lacks devpts AND
devtmpfs; `/proc/devices` has no pty major). `/dev/pts/0-2` on stock are
static nodes baked into the RFS image (char 136,x) — dead relics,
`openpty` → ENXIO on both systems.

### CUSTOM ROOTFS — fourth boot (2025-11-12, INTERACTIVE SSH)

**The stock SSH "pty" is fake — and now replicated.** Stock dropbear is
PATCHED: `strings /Customer/dropbear` shows hardcoded
`/Customer/sshd/ttylink` + `. /etc/profile >/dev/null 2>&1; export
PS1='# '; exec /bin/sh -i`. Each session runs
`ttylink /bin/sh -c '<cmd>'`; ttylink (70 KB ARM ELF, pipe/fork/dup2/
poll bridge, libc only) forwards the channel over pipes AND echoes input
back = userspace TTY emulation. That is why stock shows `\r\n` echo +
`#` prompt + `can't access tty` while `tty` still says "not a tty".

Our `/OAD` dropbear is the SAME patched binary — it was silently
falling back to plain `/bin/sh` because `/Customer/sshd/ttylink` did
not exist on the custom rootfs. Fix deployed on `/OAD`:
`/OAD/Customer/sshd/ttylink` (755 root:root) + `/OAD/etc/profile`
(minimal PATH/PS1). passwd root shell kept `/bin/sh`.

**Trap**: pointing a user's shell in `/etc/passwd` at a script wrapper
(`/bin/ish`) makes dropbear reject the account —
`User 'root' has invalid shell, rejected` → total SSH lockout until
stock reboot. Never do that; the ttylink path is the supported route.

Verified byte-identical to stock: input echo, `#` prompt, `sh -i`
warning, `\r\n` endings — with AND without `-tt`.

### CUSTOM ROOTFS — reboot fix + one-click boot (2025-11-12)

**`reboot` via SSH did nothing on the custom rootfs.** Cause: busybox
`reboot` (no `-f`) signals PID 1 expecting busybox init to handle it —
our PID 1 is a shell script, so the signal was ignored. Fixes shipped:

- `/OAD/init` now keeps PID 1 as the script: `trap "reboot -f"
  INT TERM USR1 USR2 HUP QUIT` + console shell as child in a respawn
  loop (also prevents init-death panic if the shell exits).
- `reboot -f` always works as root on BOTH systems (direct reboot()
  syscall, skips init).
- tvtool `reboot` channel now sends `reboot -f\n` to SSH/TCP sessions
  (`\r` alone did not submit the line in `sh -i`) and `reset\n` to UART
  (the U-Boot command; Linux UART RX is dead anyway).

**One-click custom boot**: `tvctl.py rootfsboot` / ctl `rootfsboot` /
GUI "CUSTOM ROOTFS" button — queues `KL_pristine.bin` + the validated
p21 bootargs (`OAD_ROOTFS_BA` in tvtool.c) so the giant setenv string
no longer has to be retyped. `bootoad [img] [bootargs...]` remains for
experiments.

Reproduce the boot from U-Boot prompt:

```
panel_pre_init; SecureInit; readArmFw; readOptee; panel_post_init
mmc read.p 0x23000000 dtb 0x100000
ext4load mmc 0:21 0x37100000 /KL_pristine.bin
setenv bootargs vmalloc=450M console=ttyS0,115200 loglevel=8 ignore_loglevel root=/dev/mmcblk0p21 rootfstype=ext4 rw rootwait init=/init delaylogo=true CLOSE_BOOTLOGO bootlogo_dfblayer=2 panel_path=/ BRICK_TERMINATOR_SPI_STATUS_OFFSET=00173E00 cusdata_projectid=73 LX_MEM=0x5400000 LX_MEM2=0x37100000,0x21E00000 EMAC_MEM=0x100000 PM51_ADDR=0x20010000 PM51_LEN=0x10000 tee_mode=optee SAR5=ON BOOTLOGO_IN_MBOOT ENV_VAR_OFFSET=0x0 ENV_VAR_SIZE=0x10000 ENV=EMMC SECURITY=ON MIRROR=0
bootKL
```

or `tvctl.py bootoad /KL_pristine.bin "<same bootargs>"` (new syntax:
img then optional bootargs) / `tvctl.py qseq "..."`.

**Kernel image trap**: `/OAD/kernel_uimg.bin`, `kernel_uimg2.bin`,
`kernel.img`, `boot_live.img` are NOT the stock kernel (all md5 differ
from the KL_pristine payload). Booting them dies instantly after
`Starting kernel ...` → cold reboot. **`/KL_pristine.bin` (the 12 MiB
`readKL` capture) is the ONLY proven-bootable image.** ext4 path inside
p21 has NO `/OAD` prefix: use `/KL_pristine.bin`, not `/OAD/...`.

### U-Boot env notes (from eMMC env block @ 0x674000)
- `bootcmd` is BROKEN in nvram:
  `mmc read.p 0x23000000 dtb 0x100000; mmc read.p 0x22000000 KL 0x8D8C98; ; ; bootm 0x22000000`
  — the secure commands were erased (`; ; ;`). Harmless because normal boot
  bypasses U-Boot entirely.
- Useful env: `info_exchange=emmc`, `tee_mode=optee`, `keybank_done=1`,
  `ethaddr/macaddr=<MAC_ADDRESS>`, `bootlogo_dfblayer=2`,
  `partial_partition=ON`, `verify=n`.

### Linux facts collected via bindshell (root, :2323)
- Kernel `4.9.44+ #2 SMP PREEMPT` armv7l, `root=/dev/mmcblk0p12` squashfs ro.
- `/proc/partitions`: 21 partitions, kernel names mmcblk0p1..p21 map 1:1 to
  the U-Boot names above (p5=customer 150MB, p10=KL 12MB, p12=RFS 26MB,
  p16=CONFIG 64MB, p17=APP 600MB, p18=MSLIB 300MB, p19=cusdata ~1.27GiB,
  p20=APPCACHE 200MB, p21=oad 580MB).
- Start sectors verified via `/sys/block/mmcblk0/mmcblk0p*/start` (512B units):
  p1=0x1000 p2=0x2800 p3=0x8000 p4=0x14000 p5=0x24000 p6=0x6F000 p7=0x7F000
  p8=0x8F000 p9=0x91800 p10=0x92000 p11=0x98000 p12=0x98800 p13=0xA5800
  p14=0xA8800 p15=0xA8880 p16=0xB2880 p17=0xD2880 p18=0x1FE880 p19=0x294880
  p20=0x51E880 p21=0x582880 — matches the U-Boot `mmc part` LBA table exactly.
- Mounts: customer→/Customer+root+etc/passwd (bind!), MSLIB/APP/CONFIG/cusdata/
  cacert ro, APPCACHE/customerbackup/certificate/oad/brick* rw.
- customer also bind-mounts /etc/passwd and /Customer/hosts — mods there are
  persistent across the signed RO mounts.
- RAM ~624 MB total, zram swap 400 MB enabled.
- TV IP is DHCP: seen .201 AND .154 — `tools/tvsh` auto-detects both.
- **Wake-on-LAN works**: magic packet to broadcast (port 7/9) with MAC
  `<MAC_ADDRESS>` wakes the TV from standby — SSH/bindshell come back in
  ~15 s. No physical remote needed.

### tvtool fixes shipped with this recovery
- **Stale-DRAM guard**: every `tftpboot` in a flash sequence now requires
  `Bytes transferred` and every `mmc write.p.continue` requires
  `written: OK` in NEW UART output — sequence ABORTS otherwise (this is what
  corrupted dtb/KL/optee when TFTP files were missing).
- **Busy guard**: flash/MPOOL/diff/env/quick-cmd/PATCH AUTH refuse to start
  while a sequence runs (previously `seq_clear()` let later requests kill
  earlier flashes mid-write).
- UART RX sanitized to valid UTF-8 before GtkTextBuffer insert (kills the
  `g_utf8_validate` criticals).
- UART toolbar: added **Reboot** button (SSH→UART→WebUI) and **auto on boot**
  checkbox gating the \r spam re-arm (off by default = manual spam only).
- U-Boot tab: added **FULL BOOT** button (complete manual boot sequence).
- Partitions tab: corrected LBA offsets (optee 0xA5800, cacert 0xA8880,
  CONFIG 0xB2880, APP 0xD2880, APPCACHE 0x51E880, oad 0x582880), added kernel
  mmcblk0pN names, 64 KiB signed-fs layout note, real MBOOT boot flow.

---

## Incident 3 — custom-rootfs display bring-up → PNL kernel oops → MBOOT loop

### What happened
1. Custom rootfs (p21) booted with full device nodes + stock mounts
   (`/config`=p16, `/mslib`=p18, `/cusdata`=p19, `/Customer`=p5).
2. `utpa2k.ko` loaded manually (381 unresolved symbols without deps — needs
   kdrv_xc, kdrv_alg, mdrv_ldm, mali, mdrv-util first). Utopia/MIU init OK.
3. DirectFB reached the MStar GOP driver, then a PNL ioctl ran
   `MApi_PNL_GetMirrorStatus_U2` → mutex timeout →
   **kernel oops in `MHal_PNL_GetMirrorStatus` (utpa2k)** dereferencing
   `0x00206400`. Kernel left with locked mutexes → every later DirectFB
   run blocked in D-state on `/dev/miomap`/`/dev/semutex`/`/dev/system`.
4. Reboot → MBOOT loop: partition scans then
   `Secure_doAuthentication ... Auth. CONFIG FAIL` +
   `Panle is not ready` / `do Panel init first!!` — no U-Boot banner.
5. UART made it worse: CH340 adapter kept re-enumerating
   (ttyUSB0↔ttyUSB1) and replaying buffered logs — "reboots" partly phantom.
   Cleaning/replugging the adapter + catching the real U-Boot prompt
   (`<< MStar >>`) fixed observability.
6. `fullboot` from the U-Boot prompt → **stock confirmed**
   (`root=/dev/mmcblk0p12` squashfs ro via SSH). No partition was
   modified — nothing to restore.

### Root-cause hypotheses (unproven)
- PNL/panel state corrupted by the kernel oops persists across warm
  reboots (panel not re-initialized by MBOOT after WDT reset).
- `Auth. CONFIG FAIL` may be a *consequence*: MBOOT cannot complete panel
  init, so later auth steps report fail — NOT necessarily a modified
  CONFIG partition (it was never written).
- UART garbage amplified the apparent severity.

### Rules for the next display attempt
- **NEVER call PNL ioctls blindly** — `MApi_PNL_GetMirrorStatus_U2` and
  panel timing changes are the crash path. Test GOP/framebuffer paths only.
- Prefer a **cold power-cycle** (unplug 10 s) after any kernel oops —
  warm/WDT reboots may keep the panel in the bad state.
- If MBOOT loops again: clean UART first (one adapter, fresh plug), spam
  `\r` to catch `<< MStar >>`, then `fullboot`. Do NOT flash anything.
- Keep `/OAD/init` minimal-risk: no autoload of utpa2k until the PNL crash
  path is understood — module loading stays manual per-test.

### Confirmed pattern (reproduced twice)
- After the utpa2k PNL kernel oops, **every warm reboot** (`reboot -f` via
  SSH, WDT reset) lands in the MBOOT loop: `Auth. CONFIG FAIL` (benign —
  appears even on healthy boots) then `Panle is not ready` /
  `do Panel init first!!` forever. U-Boot is NEVER reached on warm reboot.
- **Only a cold power-cycle** (unplug ~10 s) lets MBOOT get far enough to
  reach the U-Boot prompt; then `fullboot` (panel_pre_init → readKL →
  bootKL) boots stock cleanly.
- Working recovery loop: `tvctl spam on` → user power-cycles →
  `prompt=1` → `tvctl fullboot`. UART auto-reconnect survives the CH340
  re-enumeration during power-cycle.
- RULE until the panel-state root cause is fixed: **never warm-reboot the
  TV** — always cold power-cycle, or recover via U-Boot `fullboot`.

### CH340 adapter hardware flakiness (recurring)
- Kernel log shows the CH340 **disconnecting/reconnecting on USB**
  (`urb stopped: -32` → `USB disconnect` → re-attach as ttyUSB0/1,
  device number increments). Not a tvtool bug — the adapter itself drops
  off the bus, possibly on TV power-cycles or marginal USB power/cable.
- Symptoms seen: "uart parasite" (replayed buffered boot logs after each
  re-enumeration), phantom "reboots" in the log, ttyUSB0↔ttyUSB1 swaps.
- Mitigations in tvtool: UART auto-reconnect + `tcflush(TCIFLUSH)` on open
  (drops stale RX), singleton lock (no second instance stealing the tty),
  `conn_kill` really closes dead Conns.
- If it loops rapidly: **unplug/replug the CH340 once** — a single
  re-enumeration usually stabilizes it. A different USB cable/port or a
  powered hub may help long-term.
- tvtool fixes shipped: `uart` ctl command (CLI open/close UART),
  one-shot SSH reboot (fork+`timeout 10`, no GTK main-loop block).

## Incident: cold-boot "Panle is not ready" loop (2026-11-13)

- After the app.cfg incident + dbtable rebuild, TRUE cold boot
  (unplug/replug) fails: `Secure_doAuthentication CONFIG fail` →
  `do_bootlogo: Panle is not ready` → `do_backLigth_on: do Panel init
  first!!` → warmboot loop. Warm `reset` reaches U-Boot fine.
- `dbtable 1` was run (documented fix for stale panel table) — did NOT
  resolve this symptom; the rebuild reads the same cusdata panel ini.
- bootcmd was changed (saveenv) to the full manual sequence
  `panel_pre_init;SecureInit;readArmFw;readOptee;readKL;panel_post_init;bootKL`.
  Warm reset autoboot now boots stock correctly. Original bootcmd:
  `mmc read.p 0x23000000 dtb 0x100000; mmc read.p 0x22000000 KL 0x8D8C98; ; ; bootm 0x22000000`
- Because `BOOTLOGO_IN_MBOOT` is set, the failing panel check happens in
  MBOOT before U-Boot — U-Boot env changes cannot reach it. Next step is
  verifying the cusdata panel ini (dataIndex_73.ini) against the
  pristine v1.1.8 cusdata image before touching anything else.

### RESOLUTION (2026-11-13, same day)

- **CRC audit vs Nov 8 dump** (`analysis/research/part_hashes_nov8.txt`): only
  MPOOL, certificate, customerbackup, brickreserve, CONFIG differed.
  KL/dtb/RFS/optee/armfw/cacert/MBOOT all matched — signed partitions
  untouched.
- **MPOOL diff = 1323 bytes in 4 regions**: `0x2c` (table checksum),
  `0xec02` (panel timing record: live had UCG values 4560/4240/2790/2200/
  DCLK 594 vs dump UHG 4500/4300/2360/2160/DCLK 600, plus a count field
  0x14 vs 0x34), `0x1e0000`/`0x1f0000` (U-Boot env backups).
- **MPOOL = MBOOT secure storage / dbtable + env backups.** The repeated
  `dbtable 1` rebuilds during the HDMI3 session rewrote the panel record
  with a truncated/inconsistent table -> MBOOT cold-boot panel init read
  garbage -> "Panle is not ready". Warm boot skips this path.
- **FIX (validated, cold boot fully repaired)**:
  1. At U-Boot prompt: `tftpboot 0x24000000 MPOOL_dump_nov8.bin` then
     `mmc write.p.continue 0x24000000 MPOOL 0 200000`
     (image = MPOOL extracted from `analysis/dump/mmcblk0.bin`, backup
     `analysis/backups/MPOOL_dump_nov8.bin`; live backup
     `analysis/backups/MPOOL_live_20261113.bin`).
  2. Then `dbtable 1` at the U-Boot prompt to rebuild the table from the
     CURRENT cusdata panel ini (dataIndex_73 -> UCG7LSS01) — required so
     the dbtable matches the active panel variant, otherwise the old
     UHG timings cause the superimposed/shifted image.
  3. `reset` -> cold boot works, display correct.
- **If it recurs**: reflash MPOOL (NOT MBOOT — MBOOT itself was
  byte-identical) then run `dbtable 1`. The dbtable rebuild alone is NOT
  sufficient if the table structure itself is corrupt; the MPOOL restore
  is the reliable path. tvtool: `tvctl.py flash MPOOL <img>` (image must
  be <=4 MB, copied to /srv/tftp first).
- Env audit: all vars healthy, only `bootcmd` customized; env is NOT the
  cause. SPI has no role in this boot chain (eMMC boot0/1 -> BL3 -> MBOOT).

## Partition CRC audit — find what changed vs Nov 8 dump (2026-11-13)

Reference MD5 per partition computed from `analysis/dump/mmcblk0.bin`
(post-unbrick state, BEFORE the HDMI3 bring-up session):
`analysis/research/part_hashes_nov8.txt` — 21 partitions, `name<TAB>bytes<TAB>md5`.

### Procedure (stock SSH, read-only)

Small partitions (<150 MB) fit the `sh` 20 s limit directly:

```
tvctl.py sh "md5sum /dev/mmcblk0p<N>"
```

Large ones (cusdata 1.3 GB, oad 580 MB, APP 600 MB, MSLIB 300 MB,
APPCACHE 200 MB) may exceed 20 s — run detached and poll:

```
tvctl.py sh "md5sum /dev/mmcblk0p19 > /tmp/h19 &"
tvctl.py sh "cat /tmp/h19"
```

Kernel partition numbering = GPT order: p1 MBOOT, p2 MPOOL, p3 MBOOTBAK,
p4 certificate, p5 customer, p6 customerbackup, p7 brickbackup,
p8 brickreserve, p9 RTPM, p10 KL, p11 dtb, p12 RFS, p13 optee,
p14 armfw, p15 cacert, p16 CONFIG, p17 APP, p18 MSLIB, p19 cusdata,
p20 APPCACHE, p21 oad.

If stock is unreachable, same check at U-Boot via
`mmc read.p 0x22000000 <part> <sectors>` + `crc32` — but U-Boot crc32
output must first be calibrated against a known file (tftpboot a file,
crc32 it, compare with local zlib crc32 — algorithms appeared to differ
on the MBOOT check).

### Expected diffs (known legitimate changes)

- `customer` — reflashed with bindshell/sshd/FastLogo mods
- `cusdata` — `dataIndex_73.ini` added (= dataIndex_48 content)
- `oad` — wiped by user (was our custom rootfs)
- `brickreserve` — BrickTerminator counter (Count:15)
- `RTPM`, `APPCACHE` — replay counters / cache, always dirty

### Suspicious if they differ

MBOOT, MBOOTBAK, MPOOL, certificate, customerbackup, brickbackup,
KL, dtb, RFS, optee, armfw, cacert, CONFIG, APP, MSLIB.
Any diff there = a real persistent modification to investigate.

### SSH bash upgrade (2026-11-13)

Stock dropbear is PATCHED: sessions exec
`/Customer/sshd/ttylink /bin/sh -c '. /etc/profile >/dev/null 2>&1; export
PS1="# "; exec /bin/sh -i'` — a userspace TTY pipe (no kernel pty).
`pw_shell` in passwd must stay `/bin/sh` (getusershell whitelist →
"invalid shell" lockout otherwise).

To get real bash (readline: backspace, history, TAB completion):

- Static bash 5.3 built for armv7 (`arm-linux-gnueabihf-gcc`, ncurses+
  readline static) → `/Customer/sshd/bash.bin` (1.4 MB).
- Patched `/Customer/dropbear` .rodata: `exec /bin/sh -i` →
  `exec /tmp/b  -i` (dd seek=125637, 8 bytes ` /tmp/b `). `/tmp/b` =
  copy of bash.bin on tmpfs, recreated by `/Customer/sshd/start.sh`
  (`cp -f ... /tmp/b`) — required because the patched string only fits
  a 7-char path.
- `/etc/profile` bind-mount trick does NOT work for this: the dropbear
  string sources it under `>/dev/null 2>&1` and `exec` inside inherits
  the null fds → silent dead shell. Keep profile neutral.
- `/Customer/sshd/root/.bashrc` + `.bash_profile` give PS1
  `root@tv:\w\$ `, history, aliases. `HOME` must point at
  `/Customer/sshd/root` (passwd pw_dir is `/root`, bind-mounted there).
- Non-interactive `ssh host cmd` still runs `/bin/sh -c` — scripting
  unaffected.
- Cosmetic: `cannot set terminal process group` / `no job control`
  warnings on login (no ctty — expected with ttylink pipes).
- tvctl.py gained `put <local> <remote>` (ssh `cat >` stream — dropbear
  has no scp/sftp-server).

### ttylink-ng: dumb pipe bridge replaces line-discipline ttylink (2026-11-13)

The stock `/Customer/sshd/ttylink` implements its OWN line discipline:
per-keystroke echo + backspace erase sequences + key classification
(jump table in main). With bash readline active this produced DOUBLED
characters on screen (ttylink echo + readline echo) — backspace and
completion worked but display was unusable.

Fix: `analysis/ssh/sshd/ttylink.c` — a ~120-line dumb bidirectional bridge
(socket fd0/fd1 <-> child pipes, pure forwarding, zero echo/discipline).
Child shell (bash -i via patched dropbear string) does ALL editing —
single echo, working backspace/history/TAB completion.

Build: `arm-linux-gnueabihf-gcc -O2 -static -o ttylink ttylink.c`
Deploy: `tvctl.py put ttylink /Customer/sshd/ttylink.new` then
`mv` into place (original kept as `/Customer/sshd/ttylink.orig`).

Poll-loop gotcha: only kill the child on channel EOF/HUP — killing on
plain POLLIN kills the session on first keystroke.

v2 (same day): kernel has NO devpts (no /proc/filesystems entry, ptmx
open -> ENXIO) so a real pty is impossible. Added ONLCR emulation on
the output path: every '\n' not preceded by '\r' goes out as "\r\n" —
exactly what the tty line discipline would do, fixes the staircase
wrap. Same semantics as a real tty (binary output gets the same
translation a hardware tty would apply). Remaining cosmetic warnings
"cannot set terminal process group"/"no job control" are inherent to
pipe-mode (no ctty) — job control (Ctrl-Z) unavailable, everything else
works.

### CUSTOM ROOTFS — reconstruction after /OAD wipe (2026-11-13)

/OAD (p21) had been wiped; NO image backup existed (/tmp/oad_factory.img
turned out to be the FACTORY empty image, not ours). Rebuilt from:

- Base tree: `git archive 6f1b93e9d rootfs-research` (busybox + glibc
  2.18 libs + etc skeleton) -> staging `analysis/oad_deploy/`
- `/mslib` (119 MB full) + `/Customer/sshd` pulled LIVE from stock via
  new `tvctl.py getdir` (tar-over-ssh; dropbear has no scp/sftp)
- `/usr/sbin/dropbear` = LIVE patched `/Customer/dropbear`
  (`exec /tmp/b  -i` @125633 — the earlier dropbear_full pull predated
  the patch, keep `analysis/ssh/sshd/dropbear.patched.bin` = live md5
  ef573393fc196b5fb13ebe29c6bfb22f)
- `/KL_pristine.bin` = `analysis/secureboot/partitions/KL_readKL_pristine_12MB.bin`
  (uImage magic 27051956, Linux-4.9.44+)
- `/usr/local/bin/` = dfbtest/dfbpattern/dfbfill + probes from
  `tools/dfbtest/` (ARM binaries already built)
- `/etc/passwd` root shell -> `/bin/sh` (getusershell whitelist)
- `/etc/profile` = real minimal file (was symlink -> /Customer/profile)
- `/root/.ssh/authorized_keys` + Debian `.bashrc`/`.bash_profile`
- `/init` rewritten from scratch (the live one was lost): PID1 script,
  proc/sys/devtmpfs+shm+tmp mounts, all display char-device mknods
  (gop 231,0/gflip 234,0/miu 141,0/dma 245,0/malloc 158,0/miomap
  176,0/msmailbox 175,0/semutex 181,0/system 148,0/ir 156,0/keypad
  157,0/h264 174,0/dvbc 133,0), misc via /sys/class/misc ->
  /dev/shm/dev + /dev symlinks, evdev event0-5, mmcblk0p1..p21,
  mounts p16->/config ro, p19->/cusdata ro, p5->/Customer rw,
  p6->/CustomerBackup rw, bash.bin->/tmp/b, static IP .154,
  dropbear -p 22, diagnostics -> /init_status.txt + /ps.txt,
  trap INT/TERM/USR1/USR2/HUP/QUIT -> reboot -f, PID1 sleep loop.
- Deploy: `tar czf` -> `tvctl.py put` -> `tar xzf -C /OAD` ->
  `chown -R 0:0 /OAD`. Verified: `sh -n /OAD/init` SYNTAX_OK,
  md5 match on dropbear/kernel/init. /OAD usage 144.7M/554.9M.
- Stock /Customer/sshd content == /OAD/Customer/sshd content, so SSH
  works whether or not p5 mounts over /Customer (mount failure leaves
  the /OAD copy visible — deliberate redundancy).
- tvctl.py gained `getdir <remote> <local>` (recursive tar pull).

## Incident 4 — tvos ptrace freeze → MBOOT loop → env-restore repair (2026-12-02)

### What happened
1. `gdbserver --attach` to **tvos** (system process) froze all its
   threads; leftover gdbserver zombies + fresh attach left tvos stopped
   → TV froze → warm reboot → MBOOT "Panel is not ready" loop.
2. First repair attempt: MPOOL restore (`MPOOL_dump_nov8.bin` via
   tftpboot+`mmc write.p.continue`) + `dbtable 1` + fullboot — stock
   booted, BUT true cold boot still failed: MBOOT panel init loop,
   no CHiQ logo.
3. Partition CRC audit vs Nov-8 (`part_hashes_nov8.txt`): all signed
   partitions identical; certificate diff = only `KeyStatus.ini`
   HDCP/Widevine usage counters (benign); cusdata diff = expected
   dataIndex_73.ini; oad empty (known).
4. **Root cause found in MPOOL env backups** (regions 0x1e0000/0x1f0000):
   the Nov-8 MPOOL restore had reverted env vars to pre-Nov-13-fix
   values — `partial_partition=ON`→OFF (and broken bootcmd). These
   backups are what MBOOT reads for cold-boot panel init.
5. **Fix**: at U-Boot prompt `setenv partial_partition ON` +
   `setenv bootcmd panel_pre_init;SecureInit;readArmFw;readOptee;readKL;panel_post_init;bootKL`
   + `saveenv` → cold boot VALIDATED (logo + stock + SSH, uptime 0).

### Rules learned
- **NEVER ptrace-attach to system processes** (tvos/chicken/svcmgr) —
  freezes them, can wedge TV into MBOOT loop. Only self-spawned
  processes. All engine RE stays static/local.
- Restoring old MPOOL also restores OLD ENV BACKUPS — after any
  MPOOL flash, re-check env vars (`partial_partition`, `bootcmd`,
  `ipaddr`) and re-apply with setenv+saveenv if needed.
- `partial_partition` ON is REQUIRED for MBOOT cold-boot panel init
  (it selects the partition set MBOOT mounts for panel/cusdata).
- U-Boot TFTP needs `estart` (EMAC up) + `setenv ipaddr/serverip`
  first; `flash <part>` via tvctl queues chunks to /tmp/chiq_tftp
  which must be `sudo cp`'d to /srv/tftp/ before tftpboot.
- tvctl `expect "MStar"` can false-positive on stale UART text —
  confirm with `printenv` at the real `<< MStar >>#` prompt.

### Env auto-fix (Dec 3) — partial_partition guardian
- Recurrence confirmed: partial_partition flipped OFF again despite the
  Nov-13 setenv+saveenv -> cold boot "Panle is not ready" loop.
- MBOOT contains DisablePartialAuthentication/EnablePartialAuthentication
  (setenv+saveenv on partial_partition) and BrickTerminator
  backup_env/RestoreEnv (env snapshots in MPOOL).
- ALL env copies live inside MPOOL eMMC partition (p2 @ 0x500000):
  live pair @ eMMC 0x674000/0x684000 (MPOOL 0x174000/0x184000), rescue
  pair @ 0x6E0000/0x6F0000 (MPOOL 0x1e0000/0x1f0000). Format per copy:
  crc32(4B LE) + data(0xFFFC), stride 0x10000, zlib crc32 over data.
- `tools/envfix/envfix.c` rewrites partial_partition=ON in all 4 copies
  (CRC-verified, round-trip checked, backup -> /home/chiq/envfix_backup.bin,
  --check read-only). Deployed /home/chiq + /Customer; FastLogo.sh runs
  it at boot + every 60 s. Survives reboots; works even without /home
  image (fallback /tmp/devx/mmcblk0 node).
- If cold boot bricks again: check /tmp/envfix.log, verify all 4 copies
  show ON, and confirm the brick is not the panel dbtable issue instead
  (that one needs MPOOL restore + dbtable 1 per above).

---

## Recovery 2026-12-29 — env-only MPOOL repair via U-Boot (no ext4write needed)

### Situation
- Auto-recovery (BrickTerminator) after a panel-init failure left the TV at
  the U-Boot prompt with an unknown MPOOL/env state; every cold boot risked
  the `Panle is not ready` loop again because envfix only runs from Linux
  (which never boots when panel init fails in MBOOT).

### Key insight
- The MStar env block lives in **MPOOL (p2, raw partition)** — U-Boot can
  write it with `mmc write.p.continue <addr> MPOOL <start_sector> <size_bytes>`
  (start_sector in 512-byte sectors, size in bytes; verified by the
  customer flasher stepping 0x800 sectors per 0x100000-byte chunk).
  No ext4write needed — only the 4 env copies are touched, secure-info
  records and the panel dbtable are left alone.

### Procedure (flash_env_tvtool.py)
- Source blocks: `backup_02_12_2026/partitions/MPOOL.bin` offsets
  0x174000 / 0x184000 / 0x1E0000 / 0x1F0000 (64 KiB each, zlib CRC32
  verified OK, contain partial_partition=ON + db_table=1).
- Staged as /srv/tftp/env_{174000,184000,1e0000,1f0000}.bin.
- At `<< MStar >>#`: setenv ipaddr/serverip/netmask/gatewayip + estart,
  then per block: `tftpboot 0x24000000 <file>` +
  `mmc write.p.continue 0x24000000 MPOOL <sector> 0x10000`
  (sectors: 0xBA0 / 0xC20 / 0xF00 / 0xF80), then `reset`.
- Script: `analysis/secureboot/unbrick/flash_env_tvtool.py` (drives the
  tvtool ctl socket, resumable per block, `--no-reset` to inspect first).

### Rules
- NEVER write the whole MPOOL from an old backup: it also holds the
  secure-info records which must match the CURRENT KL/RFS/APP signatures —
  a stale MPOOL breaks authentication. Env-copy-only writes are safe.
- After any env write, cold power-cycle (unplug 10 s) — warm reboots keep
  corrupted panel state (Incident 3 pattern).

## 2026-12-30 — customer (p5) factory-restored after GPU-OC crash; manual TFTP repair

Incident: GPU overclock crash -> kernel hang -> MBOOT panel loop ->
cold power-cycle -> TV booted STOCK with `/Customer` (p5) restored to
factory content (same self-repair as Dec 29 — not caused by our writes).
`/home/chiq` (chiq.img loop on cusdata p19) survived: all binaries OK.

Repair (stock boot only, no OAD/custom rootfs):
1. tvtool UART open + `spam on` (\r spam) -> cold boot -> autoboot
   interrupted -> `<< MStar >>#` prompt caught.
2. `estart` (vendor cmd) brings up EMAC (100M full-duplex). Ethernet is
   NOT up by default at the prompt — "Net: No ethernet found" until
   estart runs.
3. REQUIRED env (RAM-only, do NOT saveenv):
   `setenv serverip <DEVICE_IP>` / `setenv ipaddr <DEVICE_IP>` /
   `setenv netmask 255.255.255.0` — without serverip tftpboot fails
   with "`serverip' not set".
4. Chunks in /srv/tftp named `<base>_NN` where base = image filename
   minus extension, '.'->'_' (customer.bin -> `customer_bin_00..04`),
   32 MiB each, last one smaller.
5. Per chunk: `tftpboot 0x40000000 <name>` (~30 s) then
   `mmc write.p.continue 0x40000000 customer <off_hex> <size_hex>`.
   GOTCHA: argument order is ADDR, PARTITION, offset, size — reversed
   order fails with "Bad Signature on 0:22". off = 512B sectors rel.
   to partition, size = bytes, both hex. Sum must equal partition size
   (customer p5 = 307200 sectors = 0x9600000 bytes).
6. `reset` to boot (plain `reboot` is an UNKNOWN command in this
   U-Boot). Stock autoboot -> FastLogo.sh -> all hacks back -> SSH .154.

Notes:
- `tvctl.py flash customer <img>` auto-queues estart+chunks but fired
  tftpboot before estart finished -> "No ethernet found" abort. Manual
  per-chunk sends are more reliable; dedicated scripts exist:
  `analysis/secureboot/unbrick/flash_customer.py`,
  `flash_customer_tvtool.py`, `flash_env_tvtool.py`.
- After restore, re-sync /Customer files from
  `analysis/oad_deploy/Customer/` (canonical mirror) and redeploy
  /home/chiq/bin binaries — /home/chiq itself needs no restore.
