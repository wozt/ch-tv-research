# analysis/ — reverse-engineering knowledge base

Organized by topic. Each folder holds the findings, dumped binaries and
research artifacts for one subsystem. Our own documentation is in English;
vendor/TV-derived files are kept for reference only.

| Folder | Topic |
|---|---|
| `audio_play/` | Audio playback path: Utopia audio libs, AUDIO.md |
| `audio_decoding/` | Audio decode pipeline notes (gst/audio probes) |
| `video_display/` | Framebuffer/DirectFB, schematics, boot/display traces |
| `video_decoding/` | Video decode: mmplayer, VDEC libraries, HDMI3, media tests, and multi-instance analysis |
| `input/` | IR remote service (irserv), keymaps |
| `input_interception/` | Input event grabbing (evgrab/evcap) |
| `input_masquerade/` | Input injection/spoofing (evinject, uinput) |
| `ssh/` | dropbear/ttylink/termshim SSH terminal work |
| `secureboot/` | Unbrick procedures, TEE TAs, partition dumps |
| `env/` | eMMC/MPOOL environment block layout and envfix |
| `stock/` | Stock binaries, kernel symbols, customer/cusdata config |
| `research/` | Cross-cutting audits (browser, DRM, discovery, persistence…) |
| `research/source_inventory/` | Public-source provenance, support matrix, and subsystem reports |
| `firmware/` | Official CHiQ firmware package (recovery source) |
| `sdk/` | MStar SDK sources + vendor docs (mostly git-ignored) |
| `logs/` | Captured UART/service logs |
| `oad_deploy/` | Deployment payload mirror (what FastLogo installs) |

Main journal: `../findings.md` — append new findings there.
Dead ends and mistakes: `../DEADEND-MISTAKE.md`.
Current state: `../STATUS.md`. Deployed mods: `MODS.md`.
