# CH-TV-Research

Independent security and reverse-engineering research on the **CHiQ U43H7L**
smart TV (MStar MSD6886 / m7322 platform).

This repository contains **only our own work**: original tools, scripts,
analysis notes and documentation produced during the research. It is
published as a curated, sanitized subset of a private working repository.

> [!IMPORTANT]
> **No firmware, no proprietary binaries, no extracted keys.**
> This repository deliberately excludes all firmware dumps, partition
> images, vendor libraries, cryptographic keys and certificates recovered
> or extracted from the device, serial numbers, MAC addresses and other
> device-unique identifiers. Documentation is published with sensitive
> values replaced by placeholders such as `<DEVICE_IP>`, `<MAC_ADDRESS>`
> and `<DEVICE_KEY>`. If you are looking for firmware or vendor binaries,
> they are not here and will not be added.

## Goals

- Understand the boot chain (MBoot, U-Boot, kernel, root filesystems).
- Map the eMMC partition layout and the update/package format.
- Exercise the factory/service consoles and the WebUI control channel.
- Build an operator toolchain (`tvtool`/`tvctl.py`) for UART, SSH and
  WebUI-driven diagnostics and controlled modification.
- Document findings responsibly, without redistributing vendor material.

## Repository layout

| Path | Content |
|---|---|
| `tools/` | Original C/Python/GTK tools for the TV (UART, DirectFB, IR proxy, framebuffer, SEC probes) |
| `mstar_webui/` | Python package + CLI to drive the TV WebUI (source control, keys, apps) |
| `scripts/` | Ghidra helper scripts and analysis utilities |
| `tests/` | Synthetic-data tests for the WebUI client |
| `tuto/` | Step-by-step tutorials (UART/U-Boot, flashing, consoles, CLI) |
| `analysis/` | Curated research notes, audits and synthetic test media |
| `findings.md`, `STATUS.md`, `CUSTOM_OS.md`, `IDEA.md`, `JAILBREAK_GOALS.md` | Living research documents |

## Highlights of the research

- Full eMMC partition map and a validated unbrick/recovery procedure
  (UART Y-modem flashing of `BOOT`/`APP`/`Customer` partitions).
- A DirectFB-based "mire" overlay and an IR proxy (`irserv`) that forwards
  the stock IR remote through a `uinput` device while adding custom
  on-screen feedback — including a per-key DirectFB keymap mechanism.
- WebUI reverse engineering: source switching, key injection, app
  control, HbbTV/DIAL attack-surface audit.
- Chromium 47 embedded-browser audit and media-playback edge-case tests
  (generated synthetic media only).

## Building and using the tools

Most tools are small C programs built on the TV itself or cross-compiled
for ARM Linux. See `tuto/` for environment setup and per-tool notes.

```sh
# WebUI client (Python 3)
python3 -m mstar_webui --help
pytest tests/

# tvtool GTK/CLI suite — see tools/tvtool/Makefile and tuto/08_cli_tvctl.md
```

Device IP addresses, MAC addresses and credentials are **not** baked in;
configure them for your own network (`TV_IP`, CLI arguments, or the GTK
fields).

## Publication policy

This repository is published through `scripts/publish-github.py`, which:

1. Copies only files matching `publish-allowlist.txt`.
2. Sanitizes sensitive values (IPs, MACs, serials, keys, tokens) to
   placeholders.
3. Runs a fail-closed audit (`scripts/audit-publication.py`) plus a
   secret scan before every commit.
4. Maintains an independent Git history — it is never a mirror of the
   private repository.

No license has been chosen yet; all rights reserved by the author.
