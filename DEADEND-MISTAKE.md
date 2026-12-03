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
