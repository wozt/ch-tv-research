# CUSTOM_OS — objective & gap analysis

> Goal: evolve the custom rootfs (eMMC p21 `/OAD`) from "SSH shell" to a
> usable custom TV OS — display, input, media, then a personal UI.
> Everything below is grounded in what we verified on the hardware.

## 0. What works TODAY (verified)

- Stock kernel `4.9.44+` boots from `/OAD/KL_pristine.bin` via the
  MBOOT-equivalent U-Boot sequence (see UNBRICK.md).
- p21 mounts as `/` (`root=/dev/mmcblk0p21 rootfstype=ext4 rw` via
  `setenv bootargs`). Custom `/init` runs as PID 1.
- busybox 1.23.2 + glibc 2.18 userland; static IP `<DEVICE_IP>`;
  dropbear SSH as root — `ssh -i ~/.ssh/tv_chiq_key root@<DEVICE_IP>`.
- Diagnostics pattern: init writes `/init_status.txt`, `/ps.txt`,
  `/if.txt`, `/mnt.txt`, `/dev.txt`, `/net.txt`, `/dropbear.log`,
  `/db_exit.txt` into the rootfs → readable from stock as `/OAD/*.txt`.
- Fallback: any reboot without the manual sequence = stock. Nothing
  signed is touched.

## 1. Gap analysis — what is missing per goal

### 1.1 "SSH with a real prompt on arrival" — SOLVED

**Status: DONE.** SSH on the custom rootfs now gives the exact same
interactive experience as stock: input echo, `#` prompt, `PS1='# '`,
`sh -i` job-control warning — verified byte-identical (`\r\n` endings).

How it actually works (discovered 2025-11-12): the stock `dropbear`
binary is **patched** — it does not exec the passwd shell directly.
Strings inside `/Customer/dropbear` show hardcoded:

```
/Customer/sshd/ttylink
. /etc/profile >/dev/null 2>&1; export PS1='# '; exec /bin/sh -i
```

For each session it runs `ttylink /bin/sh -c '<that command>'`.
`ttylink` (70 KB ARM ELF, pipe/fork/dup2/poll bridge, libc only)
forwards the SSH channel over pipes AND echoes input back — a userspace
TTY emulation, which is why stock "has a pty" despite the kernel having
**no** devpts/devtmpfs/pty driver at all (`openpty` → ENXIO even on
stock; `/proc/devices` has no pty major; the `/dev/pts/0-2` `136,x`
nodes are dead relics).

Replicated on the custom rootfs (`/OAD`):

- `/OAD/Customer/sshd/ttylink` (755, root:root)
- `/OAD/etc/profile` (minimal: PATH + PS1 exports)
- `/OAD/etc/passwd` root shell stays `/bin/sh` — do NOT point it at a
  script wrapper: dropbear's `valid_user_shell` rejects non-standard
  shells (`User 'root' has invalid shell, rejected` → lockout).

Remaining gap vs a real pty: no job control (Ctrl+C, fg/bg) — same as
stock, platform limit.

Options still on the table for MORE:

- **C. Custom kernel with devpts** — rebuild with
  `CONFIG_DEVPTS_FS=y` + `CONFIG_UNIX98_PTYS=y` → real PTYs → job
  control. Needs the MStar kernel source/NDK; highest effort.
- **B. UART console shell** — fix UART RX (see §1.6) →
  `cttyhack /bin/sh </dev/console`. Dead end so far (`rx:0`).

### 1.2 "Normal TV display — full bring-up" — CLEAN-ROOM PATH (primary)

Decision (2025-11-12): **we do NOT reuse the stock TV userspace**. We
code the bring-up ourselves on top of the stock kernel drivers. TV
functions (sources, EPG, vendor apps) are explicitly OUT of scope — the
goal is display + input + audio + own UI, i.e. a personal appliance.

**Decision update (2026-11-13):** display target = **LIVE HDMI3 input**
(real video from the jack labeled HDMI3), not just a test pattern.
Stock userspace LIBS ARE reused — already copied into `/OAD/mslib/`
(libapiXC/GOP/GFX/PNL + all utopia/*.so); we write our own init/orchestration
on top, no chicken/msrv/tvmanager. Rootfs **coexists** with stock —
`tvctl.py gocustom`/`gostock` switch at will, nothing signed touched.

HDMI3 path is now fully mapped (see analysis/video_decoding/HDMI3_RE.md):
menu "hdmi 3" = `MAPI_INPUT_SOURCE_HDMI4` = **26** -> XC port **DVI3(83)**
-> **HDMI RX block 3**. So `h3up` must call `MApi_XC_SetInputSource(26)`
(+ Mux/PCMonitor/timing) then route RX3 -> scaler -> GOP -> panel.

Concretely the live-HDMI3 bring-up adds an INPUT side on top of the
existing OUTPUT (GOP) work:

1. XC input init: `UtopiaOpen(MS_MODULE_XC=0x127)` -> `MApi_XC_Init` +
   `Init_MISC` + `Mux_Init` (libapiXC.so in /OAD/mslib does the ioctl
   marshaling — reuse it, dlopen).
2. `SetInputSource(26)` -> `MApi_XC_Mux_*` path DVI3 -> wait
   `PCMonitor` signal-stable on RX3 (HPD/timing from the source).
3. Output: existing GOP/panel path (dfbtest stack) once scaler has a
   stable input — panel already initialized by U-Boot.

The stock kernel contains the **entire display stack** — verified device
nodes on stock: `/dev/gop*` (graphics output processor), `/dev/miu`,
`/dev/dma`, `/dev/ion`, `h264`, `m4vd`, `jpeg`, `mediacodec`, `/dev/mali`
(GPU), `/proc/mstar_*`. The panel is already initialized by U-Boot
(`panel_pre_init/post_init` in our boot sequence) — the scanout hardware
is alive when Linux starts.

**The bring-up stack already exists and is reusable:**

- `/mslib/directfb-1.4-0/` on stock = full DirectFB 1.4 install with
  `gfxdrivers/libdirectfb_mstar_g2.so` (MStar GOP graphics driver) and
  `systems/libdirectfb_devmem.so`.
- `/mslib/utopia/` = MStar API layer the gfxdriver sits on:
  `libapiGOP.so`, `libapiGFX.so`, `libapiPNL.so`, `libapiMBX.so`,
  `libapiMFE.so`, `libapiXC.so`, plus `libdrv*` kernel-interface libs.
- `tools/dfbtest/` in this repo = **42 ARM test programs already built
  for this TV** (static + dynamic): `dfbtest`, `dfbpattern`, `dfbfill`,
  `dfbegl*` (EGL/GLES probes), `memscan`, `pnlprobe`, etc. They were
  written against exactly this DirectFB+GOP stack.

So "coding the bring-up ourselves" concretely means:

1. ~~Copy the DirectFB tree + utopia libs~~ **DONE (2025-11-12)** —
   copied live from stock `/mslib` to `/OAD/mslib/` (29.8 MB):
   `libdirectfb-1.4.so.0`, `libdirect-1.4.so.0`, `libfusion-1.4.so.0`,
   `libz.so.1`, full `directfb-1.4-0/` tree (mstar_g2 GOP gfxdriver,
   input drivers, wm) and all 54 `utopia/*.so` (libapiGOP/GFX/PNL/MBX,
   libdrv*). Test binaries in `/OAD/usr/local/bin/`: `dfbtest` (static,
   dlopens `/mslib/libdirectfb-1.4.so.0`), `dfbpattern`, `dfbfill`.
   `/OAD/etc/profile` sets `LD_LIBRARY_PATH=/mslib:...`.
   Device nodes for the stack are created by `/OAD/init` (gop 231,0 /
   gflip 234,0 / miu 141,0 / dma 245,0 / malloc 158,0 / miomap 176,0 /
   msmailbox 175,0 / semutex 181,0 / system 148,0 / ir 156,0 / keypad
   157,0 / h264 174,0 / dvbc 133,0 + misc ion/mma/binder/ashmem/
   opteearmtz00 via sysfs + evdev event0-5 + all mmcblk0pN).
2. Get `dfbpattern`/`dfbtest` running in the custom rootfs → first
   pixels on the panel. **IN PROGRESS (2025-11-12 live session)**:
   - Kernel modules must be loaded manually in dep order — stock loads
     them via its app stack, our init loads none. Working order:
     `util/mdrv-util.ko` → `xc/kdrv_xc.ko` → `xc/kdrv_alg.ko` →
     `xc/kdrv_dolby_vision.ko` → `ldm/mdrv_ldm.ko` →
     `utopia/utpa2k.ko` (the big one — 381 undef syms resolved once
     deps are in). After this `/proc/devices` gains XC/system/malloc/
     semutex/GFLIP/MSMAILBOX/miomap/mstar_util/mstar_share_resource/
     env_handler/PM/localdimming/cpu/fusion.
   - `/dev/gop` (231), `/dev/miu` (141), `/dev/dma` (245), h264, dvbc,
     keypad are DEAD nodes even on stock (major absent from
     /proc/devices) — display does NOT need them; GOP is driven via
     Utopia userspace libs + /dev/mem mmap.
   - `/config` needs the real stock files copied from p16 (CONFIG):
     `directfbrc` (full version with mst_* options), `module/`,
     `utopia.conf`, `mmap.ini`, `sys.ini`, `libdfbinfo.so`,
     `libMMAPInfo.so`, `libsysteminfo.so`.
   - `/cusdata` (p19) must be mounted — kernel IR thread + project
     config 73 live there. `/Customer` (p5) too.
   - `/dev/shm` must be tmpfs-mounted AND `/dev/shm/dev/{binder,ashmem,
     ion,mma,opteearmtz00}` recreated as misc nodes (stock mknode.sh);
     `/dev/{mma,ion,ashmem,binder}` are symlinks into it.
   - Verified working standalone: `MsOS_MPool_Init()` and
     `MsOS_MMA_Init()` return 1 (test prog `/tmp/msostest` on TV).
   - `DirectFBCreate` still ends `Initialization error!` right after
     `dfb_system_lookup: module name = devmem (with Msos)` — no
     `dfb_MPool_Init fail` printf, so devmem system init likely
     passes; suspicion now on `libdirectfb_mstar_g2.so` gfxdriver
     probe (its init chain: MDrv_SYS_GlobalInit via dlopen
     liblinux.so → MDrv_CMDQ_Init → DF_BOOT_DEVICE_GOP_INIT →
     MApi_GOP_InitByGOP → MApi_GFX/XC/PNL init).
3. Write our own minimal display lib / UI on the DirectFB API
   (`IDirectFB`, `IDirectFBDisplayLayer`, fonts, input events) — or go
   lower-level to `libapiGOP` ioctls if we want zero DirectFB.
4. Input: evdev on `/dev/input/event*` + `/dev/ir` — standard kernel
   API, trivial compared to display.
5. Audio: ALSA (`libasound` copy or tiny PCM wrapper) — standard.
6. GPU/UI acceleration (later): Mali blob (`libmali` in MSLIB) +
   EGL/GLES — the `dfbegl*` probes already mapped this path.

Deeper clean-room (optional, later): RE `libapiGOP`/`libdrv*` ioctl
ABI from the stock blobs (or public MStar SDK leaks for sibling
MSD6xx/MST9xx chips) and write a from-scratch display lib — no vendor
userspace blobs at all. Bounded work: the ioctl surface for modeset +
layer flip is small; everything else (DE, widgets, apps) is ours anyway.

What we do NOT need anymore: DCC, SystemService, MstarLauncher,
sraf/chicken/cobalt, Netflix/Amazon stack, EPG, tuner stack. All
explicitly dropped.

### 1.3 Input (IR remote + keys)

Kernel side is present: `/dev/input/event0-3`, `/dev/keypad`, `/dev/ir`,
IR decoder threads already spam `projectID`/`IRWhiteBalance` messages.
Missing: userspace that reads events and maps keycodes (stock: DCC +
`ir_keycodes` config in cusdata). For a custom UI we need our own
event→action layer — straightforward once display exists. IR config
files live in `/Customer`/`cusdata` (readable, we have dumps).

### 1.4 Audio

ALSA is fully there: `controlC0-2`, `pcmC0D0c/p`, `pcmC1D0c`… plus
`/dev/dac`. Tiny alsa-utils (`aplay`, `amixer`) or direct ALSA calls
from our UI suffice for basic sound; stock mixer maps are in
`/Customer`/MSLIB.

### 1.5 TV functions — OUT OF SCOPE (decision 2025-11-12)

We explicitly drop the stock TV stack: no sources/EPG, no vendor apps,
no tuner pipeline for now. The custom OS is a **personal appliance**:
own UI, own apps, retro/console use-case. The kernel still HAS the
video blocks (`/dev/h264`, `m4vd`, `jpeg`, `mediacodec`, `dvbc`, `hdmi`)
if we ever want local video playback or HDMI-in preview later — but
that is a "nice to have" after display+input+audio work, not a goal.

If we ever revisit TV functions, the escape hatch is strategy S1/S2
(stock diet / hybrid rootfs) documented below — but the primary path
is clean-room.

### 1.6 UART input dead (blocking good diagnostics)

UART TX (TV→PC) works; RX (PC→TV) bytes never reach the custom shell —
verified: typed commands have zero effect. Unknown cause candidates:
serial driver flow control, wrong UART mux after our manual boot, or
the kernel console input path. Worth one focused debug session
(`stty -F /dev/ttyS0`, `cat /proc/tty/driver/serial`, test with
`getty`/`sh </dev/console`) — a working UART shell would give job
control without needing devpts.

### 1.7 Boot automation / persistence

Today every custom boot needs the manual U-Boot sequence. Options:

- Fix U-Boot `bootcmd` (currently broken in env) to try OAD first and
  fall back to `readKL`+stock — env is writable, low risk, reversible.
- Or MBOOT-level default (riskier, signed area — avoid).
- Boot counter / watchdog fallback so a broken custom boot self-recovers
  to stock.

## 2. Storage plan for a real custom OS

- p21 `/OAD` = 580 MB — fine for minimal rootfs + SSH + early UI.
- Room to grow: APPCACHE (200 MB), cusdata tail, or repartition later.
- Keep stock partitions untouched; custom OS stays on p21 (+maybe p20).

## 3. Missing pieces — inventory

| Piece | Status | Needed for |
|---|---|---|
| Kernel drivers (display/input/audio/video/DRM) | present in stock kernel | everything |
| devpts/devtmpfs | **absent** — no PTY possible | real SSH prompt (C only) |
| UART RX | broken in custom boot | debug console |
| Display userspace | DirectFB+`libdirectfb_mstar_g2`+utopia libs identified on stock — copy to p21 | screen output |
| MStar media blobs | in APP/MSLIB partitions (have dumps) | TV functions (S2) |
| Kernel .config / source | partial notes only | custom kernel (C) |
| Input mapping | kernel events OK, no userspace | UI navigation |
| Audio userspace | alsa-lib likely needed | sound |
| Boot automation | manual sequence only | daily use |

## 4. Proposed phases

- **P0 — done**: custom rootfs boots, SSH root, static IP, diag files.
- **P1 — livable box**: init polish (motd/PS1/autostart), UART RX debug,
  optional bootcmd automation with stock fallback. Deliverable: TV boots
  custom by itself, SSH pleasant, one-key return to stock.
- **P2 — pixels (clean-room)**: libs already in `/OAD/mslib`. First
  `dfbpattern`/`dfbtest` → first pixels, then own minimal UI lib on
  DirectFB (or raw `libapiGOP` ioctls). Deliverable: moving pattern /
  logo / text on the panel.
- **P2b — live HDMI3 input**: `h3up` binary — dlopen `/OAD/mslib`
  libapiXC, `UtopiaOpen(XC)` + `MApi_XC_Init/Mux_Init`,
  `SetInputSource(26)`, wait PCMonitor stable on RX3, then GOP/panel
  route. Deliverable: real video from the HDMI3 jack on the stock panel
  under the custom rootfs. Source index/port proven — see HDMI3_RE.md.
- **P3 — control**: input event layer (IR + keys via evdev), audio out
  via ALSA, on-screen UI chrome.
- **P4 — own UI**: personal launcher/frontend — apps, retro, media
  player shell. GPU acceleration via Mali blob + GLES if needed.
- **P5 — retro/console**: emulators, game library, HDMI-out check.
- **P6 — optional video**: local playback via `/dev/h264|m4vd|jpeg`
  RE, or HDMI-in preview — only if wanted.

## 5. Open questions to resolve early

1. Does the panel show anything during custom boot? (look, 1 min)
2. Kernel `.config` — extractable? (`/proc/config.gz` absent; IKCONFIG
   probably off — check `scripts/extract-ikconfig` on the uImage)
3. Do we have/need the MStar kernel source for a devpts rebuild, or is
   there an NDK drop (mstar-bin-tool, .buildenv remnants)?
4. HDMI output present on this board? (schematics/photos —
   `analysis/video_display/schematics/`)
5. Which stock blobs are legally/technically reusable in our rootfs
   (they're the vendor's — fine on our own TV, just note provenance).

## 6. Non-goals / guardrails

- Never flash signed partitions; custom OS lives on p21 (+p20 maybe).
- Always keep stock fallback: power-cycle or `reboot` → stock.
- Document every new finding in UNBRICK.md/STATUS.md/this file.

## 7. App SDK: runtime-only overclock (`tools/liboc`)

Spec for apps built for this OS: **overclock is a runtime resource,
never a persisted setting.**

- `oc_begin(gpu, cpu)` at app start; `oc_end()` on exit; stock clocks
  are auto-restored on `atexit` AND on fatal signals
  (SEGV/BUS/ABRT/TERM/INT/HUP) — clean quit and crash are both covered.
- Nothing is written to flash/env: after any exit or reboot the
  hardware is stock by construction.
- Safe envelope: GPU 600–840 MHz, CPU stock–1300 MHz (measured limits).
- Single-writer rule: `oc_begin()` refuses while the PSO menu OC
  session (`ocd`/`pso_oc_state`) is live — verified on hardware.
- Full API + link instructions: `tools/liboc/README.md`.
