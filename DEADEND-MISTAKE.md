# DEADEND-MISTAKE.md — disproven paths and known mistakes

Concise list of things that DID NOT work, with the reason. Check here
before retrying an old idea. Details in `findings.md`.

## Env / boot

- **`fw_setenv`/`fw_printenv` (U-Boot tools) on this eMMC**: their write
  path uses MTD ioctls (`MEMERASE`) that fail on a block device, and the
  assumed redundant env format does not match MStar's
  `crc32 + data[0xFFFC]` layout. Replaced by `tools/envfix/envfix.c`.
- **U-Boot `;`-separated commands**: `setenv ...; saveenv` in one line gets
  corrupted by the serial console — send commands ONE BY ONE.
- **`dbtable 1` at U-Boot**: forces `write_dbtable` → rewrites the panel
  timing record in MPOOL (the Nov-13 brick vector). Never run it; the env
  var `db_table=1` keeps MBOOT on the read-only path.
- **KL partition is ciphertext on eMMC**: only `readKL`/`bootKL` in
  U-Boot or `/KL_pristine.bin` can boot it. Do not treat KL dumps as
  bootable images.
- **Broken/truncated `bootcmd`**: harmless — the normal boot path bypasses
  U-Boot entirely (MBOOT chainloads KL directly).

## SSH / terminal

- **UART commands after U-Boot stage**: once Linux is up the UART is not
  a shell — always check SSH first (ping is disabled on the TV, test the
  SSH port instead).
- **Second manual irserv instance**: fights the FastLogo respawn loop over
  `EVIOCGRAB` → "Device or resource busy" spam. Kill extras and let the
  loop own it.
- **ttylink full termios emulation (v2 first cut)**: static bash can never
  report termios → TAB stayed canonical-buffered. Fixed by dumb-pipe
  fallback when no ctl report arrives within 300 ms.

## Tooling

- **`tvctl.py getdir` for large trees**: buffers the whole tar in RAM —
  use `gettree` (streams to a local file) for anything big.
- **`tar` of `/` without excludes**: `/home/chiq/mmcblk0` is a live 3.6 GB
  block device — tar tries to read it. Excluded in `gettree`.
- **scp/sftp to the TV**: dropbear has neither — use `tvctl.py put/get`
  (streams through `cat`).

## Assumptions that were wrong

- "timemanager is a process" — it is `/mslib/libtimermanager*.so`,
  dlopen'd on demand by stock apps (chicken/tvos/WebUIService); it does
  not appear in `ps`.
- "env lives in a dedicated eMMC region" — all 4 env copies are inside
  the MPOOL partition; the "eMMC env block @0x674000" is MPOOL+0x174000.
- "MPOOL backups are separate data" — they are byte-identical-format env
  copies that BrickTerminator can restore over the live pair.

## /dev/miomap blind mmap -> kernel panic (2026-12-05)

`mmap(/dev/miomap, off=0x14000000)` from `tools/pipprobe/mmaprobe` caused
a deliberate kernel panic ("user mode app has bug!"). The miomap device
offset is NOT the raw physical address — regions must be allocated via
the proper ioctl/API first. Do not probe arbitrary offsets; each bad
attempt panics the whole TV.

## tvos crash -> panel-init loop (2026-12-05, HDMI-overlay session)

Running `tools/pipprobe/mdmptap` with `FDSINK=` (fdsink as playbin2
video-sink) while tvos RAM-patch `0x460ed084 beq->b` was active made
tvos crash (SIGSEGV/SIGABRT during MM_CreateMediaItem). On the next
cold boot the TV fell into the MBOOT panel-init loop and needed a
restore. LESSON: fdsink is NOT a safe video-sink for mdmp playback —
it gets 0 buffers anyway. Do NOT use FDSINK again; for frame capture
prefer fakesink `dump` or dfbvideosink (proven to receive real frames).
Also: every tvos crash during this session has risked wedging the
display stack — expect a possible panel-loop recovery after crashes.

## tvos crash loop during STORAGE-gate bypass (2026-12-05, session 2)

- Patch `0x460ed084 beq->b` alone: first playback OK, SECOND run crashes
  tvos in `mapi_video_base::Initialize` assert "Main window is
  re-initialized before being finalized" (libMStarSDK.so+0x3e8) because
  the display path stays initialized after playback.
- Adding `0x4318375c beq->b` (force re-init path instead of abort):
  tvos SURVIVES playback, video shows (pink, wrong CSC) via the SERVICE
  display path — but on exit the display is left in STORAGE state:
  black screen, and bouncing input source crashes tvos again
  (GetMSrvVga assert). setsrc itself can segfault during the bounce.
- LESSON: letting `_PT_Display_InitializeDisplayPath` run its vtable
  init calls hijacks the main window and breaks teardown. Next variant:
  also patch `0x460ed104` -> `b 0x460ed130` to skip BOTH vtable calls
  (Initialize + commit) so the function returns success without
  touching XC/main window; frames should still reach our dfbvideosink.

## enDstWin=SUB_WINDOW patch -> kernel panic (2026-12-05)

Patching `_PT_Display_InitializeDisplayPath` arg r2 `mov r2,#0`->`#1`
(enDstWin SUB_WINDOW) + source-gate bypass + assert bypass, then
dfbplay: KERNEL PANIC during Initialize. The sub-window path touches
XC/scaler resources that were never allocated (no E_MMAP_ID_XC_SUB_FB
in mmap.ini, PIP_ENABLE=0 build). Do NOT retry SUB_WINDOW init — the
hardware path is not provisioned. Any init that reaches real XC
registers for SUB is fatal.
