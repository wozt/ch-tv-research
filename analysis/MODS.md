# CHiQ U43H7L — Mods & access methods that worked

Dec. 28: `/home/chiq/pip/omx-fhd` rebuilt from `tools/pip` (LTO build,
NN-only scaler by default — bilinear via `GE_BILINEAR=1`, dead paths
removed) — `fhd-play.sh` plays any H.264 MP4 in a positioned box or
fullscreen at up to 60 fps at every geometry (14-box sweep on
1080p60 source: 60.02-60.07 fps everywhere incl. fullscreen).
`/home/chiq/pip/bp-hylt-1080p60-aac.mp4` = Blackpink 1080p60 test clip.
New this session: live box resize via `/tmp/ge-box` (`x,y,w,h`,
polled per frame; off-screen boxes are clipped), `GE_CIRCLE=1`
inscribed-circle alpha mask, `GE_RIPPLE=amp,lobes,speed` wavy-edge
mask (implies circle; amp ping-pongs 0->amp->0 over ~10 s, speed rad/frame).
All mask math avoids the TV's shared libm (`sinf/cosf/sqrtf` return
wrong results there) via `fast_sincosf`/`fsqrtf`/`fast_atan2f`.
`soap-bubble.sh [video] [seconds]` = one-command launch of the
wavy-circle bubble with slow DVD-style bounce
(env: SOAP_W/H/AMP/LOBES/SPIN).
`bouncy-ball.sh [video] [seconds]` = basketball physics animation:
`GE_BOUNCE=1` in `fhd_ge.c` implies GE_CIRCLE; physics runs in-engine
at 60 fps in real SI units (panel ~1.2x0.68 m, ball r=12 cm, ~1.6 px/mm).
basketball-on-concrete model: e=0.85 restitution, g=9.81, quadratic
air drag (Cd~0.5), spin b_w with slip->rolling coupling (I~0.5mr^2),
rolling resistance ~0.15 m/s^2, tangential scrub x0.98 on real impacts
only, squash&stretch ellipse mask (rx/ry clamped to box halves so
wall squash never clips top/bottom). Spawn: random x on top edge,
random direction vector angle in [0,pi] (never upward), 1.8-3.5 m/s
~6.5-12.6 km/h, random initial spin. Settles -> rests ~0.75 s ->
hides ~0.5 s -> respawns. 8 physics substeps/frame.
Video content rotates in-plane with the ball: `b_angle` accumulates
`b_w*dt` and `rotate_disc()` NN-rotates the inscribed disc inside the
surface before masking. Snapshot+rotation are parallelized across the
4 CSC band threads (per-band mode pass) — holds 60.00 fps. Rotation
runs every visible frame (rest included; `GE_NOROT=1` disables).
Optional `GE_MCLIP=1` chord-clips the CSC to the mask shape (off by
default: rim artifacts on dark frames). `b_angle` persists across
respawns; rest->hide parks the box off-screen the same frame to avoid
a one-frame upright snap.

Dec. 27: `omx-inst`, `mux-inst`, `pipplay-fast` and `pip-video.sh` in `/home/chiq/pip`
updated for libc allocation, video EOF and input-rate pacing. Previous
versions have the `.before-libc` suffix. `pip-test-native60.mp4` is the
local 720p60 playback sample. No system library changes.

Dec. 26 PiP experiment: `omxprobe-pip`, `ffremux`, `tvmp4mux-pip`,
`omxshim.so`, compressed test inputs, frame samples and logs are under
`/home/chiq/pip`. The shim is scoped to the probe. No startup changes.

State as of Nov 9, 2026 — after recovery via the official `nstar` update.
Signature partitions (APP, MSLIB, KL, RFS, CONFIG, cacert, MBOOT): **never modify**.
Free partitions: `customer`, `cusdata`, `APPCACHE`, `oad`, `certificate`, `customerbackup`, `brickbackup`, `brickreserve`, `dtb`.

## Access

| Access | Details | Status |
|---|---|---|
| UART | `/dev/ttyUSB0` 115200 8N1, prompt `<< MStar >>#` (U-Boot) or root shell `/dev/ttyS0` under Linux | OK |
| SSH | `ssh root@<DEVICE_IP>` password `<PASSWORD>` (dropbear/custom sshd in customer) | re-apply after update |
| bindshell | TCP port 2323 (direct root shell) | re-apply |
| tvremote | TCP port 5555 — simulates an IR remote via `/dev/ir` | re-apply |
| WebUI | port 3697, API `/api/ws` (key-based auth) | native |

## Temporary operator test payloads

- **PIP GPU validation (Dec 6, 2026):** `tools/pip` ARM binary and a
  non-sensitive synthetic/raw-I420 test fixture were copied only beneath
  `/home/chiq/pip`. They use DirectFB/EGL and application-owned CPU buffers;
  they do not alter TVOS, source configuration, CMA, VDEC, XC, or signed
  storage. The final input source was read back as HDMI3 (25). Remove this
  directory manually when the temporary graphics test payload is no longer
  needed.

## Userspace mods (`customer` partition, ext4 150MB, mounted at `/Customer`)

- **42 apps disabled** via `app.cfg` — binaries kept (shared libs), apps removed from the auto_start launcher. Recovery: restore the entries in app.cfg.
- **sshd/dropbear** + key/trap for persistent root login.
- **bindshell** :2323 and **tvremote** :5555 installed in auto_start.
- **DNS sinkhole**: `/etc/hosts` or local dnsmasq — blocks domains of unwanted apps (Netflix ads etc.), leaves the rest of the Internet free. Browser/Sraf OpenBrowser kept.
- Scripts/tools deposited in `/Customer/` (tvtool, tvremote, tvws).
- **irserv IR proxy (Dec 1, WORKING)**: `/Customer/irserv` +
  `/Customer/irservkeymap` + `/Customer/directfbrc` (patched, bind-mounted
  over `/config/directfbrc` by FastLogo.sh). Started first in
  FastLogo.sh (no delay — must beat tvos input scan ~3-4 s).
  Details: `analysis/input/IRSERV.md`. Escape: `killall irserv; touch /tmp/irserv.off`.
- **SSH stack v2 (Dec 2-3)**: dropbear (patched → exec `/Customer/sshd/ttylink`)
  → ttylink v2 (pipe bridge + ONLCR + 0x03→SIGINT + canonical line editing
  emulation) → static bash 5.3 `/tmp/b` + `termshim.so` LD_PRELOAD for
  dynamic children (soft-float/glibc-2.18 freestanding, raw svc ioctls).
  Kernel has NO devpts → no real pty. 300 ms dumb-pipe fallback keeps
  TAB completion for static binaries. Sources: `analysis/ssh/sshd/`.
- **phoneblock (Dec 2)**: `tools/phoneblock/` — 5 s watchdog scanning
  /proc/net/tcp, DROP-filter outbound connections of stock services
  (uid≠0 or exe under /applications|/mslib) to external IPs via iptables
  chain PHONEBLOCK. LAN/loopback/multicast/DNS preserved. Sources +
  binary mirrored in `analysis/oad_deploy/Customer/`.
- **uartlog (Dec 3)**: `tools/uartlog/` — header-only UART logging lib
  (`uartlog.h`, rose default) + `ulog` CLI; colorized timestamped bars
  on /dev/ttyS0 for live debugging. Wired into FastLogo.sh banners +
  phoneblock/envfix/irserv.
- **envfix (Dec 3)**: `tools/envfix/` — keeps `partial_partition=ON` +
  `db_table=1` (read-only dbtable) in
  all 4 U-Boot env copies inside MPOOL (live pair @ 0x674000/0x684000 +
  BrickTerminator rescue pair @ 0x6E0000/0x6F0000; each crc32+0xFFFC).
  MBOOT can flip partial_partition OFF mid-boot (DisablePartialAuthentication /
  BrickTerminator env restore) → next cold boot "Panle is not ready";
  db_table absent/0 → write_dbtable rebuilds the MPOOL panel record
  (Nov-13 corruption vector) → enforced =1 = read-only. FastLogo runs
  it once + every 60 s; CRC-verified, round-trip checked, backs up to
  /home/chiq/envfix_backup.bin. --check = read-only.

## `cusdata` mods (1.36GB ext4)

- **dataIndex_73.ini REQUIRED** — `/cusdata/config/dataIndex/dataIndex_73.ini`. Without it: `iniparser: cannot open` → ASSERT FAIL `SystemInfo.cpp:10226` → tvos killed → loop. The official package does NOT provide it for this model → always re-flash the factory cusdata after an update.
- **Panel/display config** — `dataIndex_*.ini` + `WebUIConfig` drive panel timing, sources, UI. A bad state = split/shifted/corrupted screen. Standby/wake fixed it, cold boot did not → the config persisted in cusdata is authoritative.
- **`m_WebUIConfigPath`** in `dataIndex_73.ini` `[WebUI]` → points to `config_3hdmi.json` (apps + sources in the Home bar).
- **Home UI**: full "Source" bar kept (dtv/atv/hdmi1-3/av1), Browser (Sraf OpenBrowser) + Screen Cast (`open_miracast: default`) kept.
- **Netflix promo row** (`#netflix` in index.html, populated by `it()` from `GetNFXTiles`):
  - tiles read from `/appcache/Netflix_env/data/var/tiles/tile-catalog` — **encrypted binary** (TEE key `getSecretKey` + model name), impossible to forge.
  - **Possible action (APPCACHE not signed)**: delete/rename `tile-catalog` → `GetNFXTiles` fails → JS fallback `G()` → the row then only shows **one "Open NETFLIX" tile** instead of the promos. Full removal impossible without touching signed `app.bundle.js`.
  - Removing `Netflix` from `apps[]` in `config_3hdmi.json` (cusdata) removes the Netflix icon from the Apps row — the two are cumulative.

## Golden rules (learned the hard way)

1. **Signed partitions untouchable**: APP, MSLIB, KL, RFS, CONFIG, cacert, armfw, MBOOT. Any write → `Authenticate FAIL` → hang/bootloop. Even `mount -o remount,rw` + test file suffices.
2. **`store_secure_info` is NOT a re-signer**: it writes secure-info records into MPOOL from an already-valid signature blob (official usage: `filepartload` small blob → `mscompress7` → `crc32`+`mw` patch → `store_secure_info <sym> <adr_blob>`). The 2nd arg = address of the blob, not the image. Called with a partition image → corrupts MPOOL → `wrong sub image num` / `SecureInfo ID compare fail`.
3. **MPOOL (2MB) = secure storage**: `SECURITY` records 0x110o. Healthy backup = eMMC dump Nov 8 (`/tmp/MPOOL_orig.bin`, CRC32 `39F3FB4A`).
4. **APP/MSLIB = 16 signed fragments** (FRAGMENT_NUM(16)); other signed = 1 record.
5. **Official recovery**: drop `MstarUpgrade.bin` into oad (`/MstarUpgrade.bin`, ext4) → `nstar` → full update + secure info regeneration. Userspace failure → `brickbackup` redoes the update by itself (`MstarUpgrade_backup.bin`).
6. **After any official update**: customer+cusdata = stock → re-flash factory cusdata (otherwise dataIndex_73 crash) THEN re-apply customer mods.

## Validated flashing procedures (U-Boot)

- TFTP: `estart` → `setenv serverip <DEVICE_IP>` (+ipaddr/netmask) → `tftpboot 0x40000000 <file>` → `mmc write.p.continue 0x40000000 <PART> <offset_sectors_HEX> <taille_bytes_HEX>`.
  - **offset = 512-byte sectors in HEX, size = bytes in HEX** — classic trap.
  - Whole partition: `mmc read.p <adr> <PART> <taille>` / `mmc write.p <adr> <PART> <taille>`.
- YMODEM: `loady 0x24000000` then python sender (128-byte/block) — no sudo required.
- CRC32: `crc32 <adr> <taille>` — verify DRAM before/after write.
- NEVER send commands during a tftpboot (UART FIFO overflows, commands lost).
- Only one UART daemon at a time; spam `\r` only to catch the prompt (autoboot=0).

## Key local files

- `analysis/dump/mmcblk0.bin` — full eMMC dump Nov 8 (healthy state)
- `/tmp/cusdata_factory.img` — cusdata extracted from the dump (1.36GB, contains dataIndex_73.ini)
- `/tmp/cusdata_mod.img` — modified cusdata (UUID identical to factory)
- `/tmp/MPOOL_orig.bin` — healthy secure storage (CRC32 39F3FB4A)
- `secret/keys/sig_*.bin`, `chiqkeys.txt` — extracted signature blobs
- `analysis/official-u43h7l/ChiefUpgrade_m7322_dvb.bin` — official package + `~header` = update script
- `analysis/secureboot/unbrick/UNBRICK.md` — detailed recovery journal

## Tooling — tvtool (GTK3+VTE, `tools/tvtool/tvtool.c`)

Unified console for CHiQ U43H7L. Tabs: UART | Shell TCP | WebUI | **U-Boot Flash** | Presets.

### U-Boot Flash tab (added Nov 9)

- **Prompt capture**: "Spam \r" button sends `\r` every 25 ms until `MStar`/`>>#` is detected in the UART stream (auto-stop). Reproduces the `/tmp/uboot_daemon.py` daemon in-process.
- **Network env**: serverip/ipaddr/netmask fields + `setenv`+`saveenv`+`printenv` in one click (defaults <DEVICE_IP>/.154/255.255.255.0).
- **Flash image**: partition (21 eMMC partitions), image file, PREP CHUNKS splits into 32 MiB chunks in `/tmp/chiq_tftp/`, FLASH chains `estart` → `tftpboot 0x40000000 <chunk>` → `mmc write.p.continue` per chunk, waiting for the U-Boot prompt between each command (300 s timeout).
- **Quick commands**: estart, printenv, saveenv, reset, nstar, version, dumpSignature APP, crc32 check.
- **Presets**: MPOOL restore (MPOOL_orig.bin → TFTP), customer_live.img → customer, cusdata_factory.img → cusdata (chunked auto, paths relative to repo via /proc/self/exe).
- Command-sequence engine: command queue with prompt/fixed waits, log in the status bar, everything visible in the UART tab.

### Built-in safety rules

- `store_secure_info` deliberately absent from the buttons (documented MPOOL corruption).
- Flash = non-signed partitions only recommended (customer, cusdata, oad, APPCACHE); APP/MSLIB/signed → presets absent.

## Custom update packages (scripts/build_min_pkg.py)

- `build_min_pkg.py <orig.bin> <out.bin> <partition> [image.img]` — **minimal** ChiefUpgrade package: keeps only the blocks of the target partition (filepartload chunks + orphan `mw`/`mmc write` zero-fill attached to this partition). Everything else (APP, MSLIB, CONFIG, signed partitions + their `store_secure_info`) is dropped → official `nstar` update that only touches one non-signed partition.
- **Trap avoided**: the official script contains orphan `mw`+`mmc write.p.continue` pairs (zero-fill) outside filepartload blocks — they must be classified by partition otherwise the "minimal" package erases APP.
- cusdata = only **6 chunks** (~160MB written: start + end of partition); the middle is not rewritten by the official update — hence persistence of runtime data.
- cusdata-only package tested: 2.25MB (vs 221MB), 0 store_secure_info, writes cusdata only.
- Usage: rename to `ChiefUpgrade_m7322_dvb.bin`, inject into oad (`/MstarUpgrade.bin`), `nstar`.
- `repack_mstar.py` = variant that keeps all partitions and replaces one image (full custom update).

## Diff-flash (tvtool, U-Boot Flash tab)

- SCAN: for each extent (1/4/8/32 MiB) `mmc read`+`crc32` on the TV vs local CRC32 → map of differences.
- FLASH diff: generates `/tmp/chiq_tftp/diff_<part>.bin` = header (offset,size) + data of modified extents only → `tftpboot` once → `mmc write.p.continue` per extent.
- U-Boot syntax validated from the dump (bootloader strings): `mmc read.p.continue <adr> <part> <offset_secteurs> <taille_bytes>` — offset in 512-byte sectors, size in bytes (same as write.p.continue).
- Bonus discovered: `mmc crcall` = CRC32 of an entire partition in one command; `mmc part` = lists partitions.
- Still to validate on TV: exact output format of `crc32 <adr> <size>` (heuristic parse 0x+8hex; failure = extent considered modified, safe).

## Netflix tile-catalog (APPCACHE) — decrypted Nov 2026

- File: `APPCACHE/Netflix_env/data/var/tiles/tile-catalog` (partition APPCACHE, 200 MB, unsigned).
- Reader: `WebUIService-0.3` (APP partition), `TileManagerClient::GetNFXTiles` @ 0x1d264.
- Format: `[u32 ver=3][32B integrity tag][16B IV][AES-128-CBC ciphertext]`.
- **AES key = SecretKey[0:16]** = `getSecretKey("U43H7L")[:16]` = `U43H7Lmstarmstar` (model-derived, not per-device).
- Plaintext: `[16B nonce][u32 json_len][JSON {"groups":[{"tiles":[10 promo tiles]}]}]`.
- Tool: `analysis/research/tile_catalog_decrypt.py` — decrypts and validates JSON.
- **Format fully broken (read + forge)** — `analysis/research/tile_catalog_decrypt.py` decrypts AND re-encrypts valid catalogs:
  - AES-128-CBC key = `SecretKey[0:16]`, IV at file[52:68], CT at file[68:]
  - HMAC-SHA256 tag at file[12:44], key = `SecretKey[16:48]`, msg = file[48:]
  - `SecretKey = getSecretKey(model)` = model padded to 48 chars with 'mstar' → model-derived, same on every U43H7L
  - Plaintext = `[u32 json_len][JSON]`; JSON = `{"groups":[{"tiles":[...]}]}` (10 promo tiles observed)
- Verified: forged catalog with 1 tile re-encrypts, passes tag check, decrypts back to valid JSON.
- To deploy a forged catalog: write it to `APPCACHE/Netflix_env/data/var/tiles/tile-catalog` on the TV (APPCACHE is unsigned — writable via U-Boot `mmc write` or rootfs), keep a backup of the original first.

### Ready-to-flash APPCACHE mod (Nov 10)

- `analysis/secureboot/partitions/APPCACHE_mod.img` — full 200 MB image, e2fsck-clean, tile-catalog replaced by a forged 1-tile catalog (Lupin only).
- `analysis/secureboot/partitions/appcache_mod_flash/` — minimal flash payload: only **2 extents of 4 MiB changed** (verified by chunk diff vs stock):
  - `appcache_ext0_0-4m.bin`   → partition offset 0
  - `appcache_ext9_36-40m.bin` → partition offset 36 MiB (sector 73728)
  - plus original/forged `tile-catalog` binaries and decrypted JSON for reference.
- U-Boot flash (APPCACHE unsigned, no PATCH AUTH needed):
  ```
  tftpboot 0x40000000 appcache_ext0_0-4m.bin
  mmc write.p.continue 0x40000000 APPCACHE 0 4194304
  tftpboot 0x40000000 appcache_ext9_36-40m.bin
  mmc write.p.continue 0x40000000 APPCACHE 73728 4194304
  ```
  (offset = 512-byte sectors, size = bytes — same convention as write.p.continue)
- Regenerate a custom catalog: edit `tiles-orig-decrypted.json`, then
  `python3 analysis/research/tile_catalog_decrypt.py tiles.json -e tile-catalog.bin`
  and inject into the image with debugfs (see git history / MODS.md notes).

## Touch/key injection via APM (tvinput + tvremote :5555) — Nov 10

- **Path**: `tvremote` (:5555 web remote) → exec `/Customer/tvinput` → `dlopen("/mslib/libAPM.so")` → `APM_Join(handler)` → `APM_InjectInputEvent(ev,516)` / `APM_InjectInputEventToApp(ev,app)`.
- Signatures confirmed from libAPM.so assert strings:
  `APM_InjectInputEvent(APMInputEvent*, uint32_t)`, `APM_InjectInputEventToApp(APMInputEvent*, const char*)`, `APM_Join(APM_APPCTRL_HANDLER_t*)`.
- Event layout (from `sraf_mstar_apm_input_get_event` in libbrowser_client.so):
  `+0 serial, +4 key_delay, +8 DFBInputEvent{clazz,type,device_id,flags,tv_sec,tv_usec,union@+24}`; consumer accepts type ∈ {0,1,3,15,17}; key union = {key_code,key_id,key_symbol,modifiers,locks}.
- DirectFB also ships `libdirectfb_mstar_loopback_input.so` ("mstarloopback" driver dispatches DFBInputEvent via device ioctl) — alternative injection path, needs a DFB client.
- appmgr reads DFB input events itself ("Get Input Event from DFB Buffer", "/dev/ir", replay buffer) and has `-kr/-kd` debug toggles.
- **tvinput.c** (tools/tvinput): builds the 516-byte event, joins once, injects; subcommands `key|touch|raw|app|join`. Event type for touch is a guess (default 15) — MUST be tuned on target by sniffing a real touch (APM_GetInputWait dump) or iterating types {0,1,3,15,17}.
- **tvremote.c**: new endpoints `/api/key?k=` (key map table, DFB keycodes — tune live), `/api/touch?x=&y=&type=&app=`, `/api/inject?c=<args>`; touch pad added to the web UI (1920x1080 → TV coords).
- Both binaries built for ARM (`/lib/ld-linux.so.3` interp), deploy to `/Customer/` via existing flash path. `tvinput` needs `libAPM.so` at `/mslib/` (present in MSLIB partition).
- **Status**: code ready, NOT yet tested on TV. First live test should dump a real touch event to confirm layout, then adjust type/axis fields.

## Screenshot via /dev/mem (tvsnap + tvremote /api/snap) — Nov 10

- Main framebuffer pool found in `analysis/configfs/mmap.ini`: `E_MMAP_ID_XC_MAIN_FB_ADR = 0x38F82000`, len 0x5800000 (88 MB), MIU0 uncached.
- `tools/tvsnap/tvsnap.c`: mmaps `/dev/mem` at 0x38F82000, converts to PPM (RGB565 default, or bpp=4 BGRA). CLI: `tvsnap out.ppm [W] [H] [bpp] [base_hex]`, `-r` for raw.
- `tvremote` gains `/api/snap` (runs tvsnap → streams `/tmp/screen.ppm` as `image/x-portable-pixmap`) + "Screenshot (PPM)" button in the API tab.
- **Caveat**: GOP surfaces may be tiled/swizzled rather than linear — if the PPM looks wrong, adjust stride/offset or read the GOP surface descriptor. Root access required for /dev/mem.
- Binaries: tvsnap (~70 KB) + tvremote, both ARM `/lib/ld-linux.so.3`, deploy to /Customer/.
