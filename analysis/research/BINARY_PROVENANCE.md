# Tracked binary provenance

This file covers binary files currently tracked by Git. Firmware images,
partition dumps, extracted root filesystems, and helper-tool binaries remain
ignored by the public repository.

| File | Type | Provenance | SHA-256 |
| --- | --- | --- | --- |
| `analysis/dial-libs/libdialapm.so` | ARM ELF shared object | Extracted offline from the recovered `MSLIB.img` in the local official `v1.1.8` package; analyzed in `analysis/research/dial-audit.md` | `b518694e70205f03f63188f0de5a43ff19853111060dba957f0a71339a19113c` |
| `analysis/dial-libs/libcs.so` | ARM ELF shared object | Extracted offline from the same recovered `MSLIB.img`; analyzed in `analysis/research/libcs-audit.md` | `5c1dc67c4cefa6fab49139a276f6bb2a19da62af92c4bb22b0f178b458435fe5` |
| `analysis/research/qjy/libqjyPost.so` | ARM ELF shared object | Extracted offline from the recovered `MSLIB.img`; analyzed in `analysis/research/qjy-post-audit.md` | `79d6d2cec9b9b352f8333e3620de8b264ec26c09ec369a559980f5bdb1c3f53b` |
| `analysis/research/qjy/libmsrv_mmbrowser_ipc.so` | ARM ELF shared object | Extracted offline from the recovered QJY/MSLIB analysis set; no public upstream source was identified | `45d1883160ef4abe0672e074524f2550867315bc1e30107ec188bc262d698dfe` |
| `analysis/video_display/schematics/mainboard-page-8.png` | PNG schematic export | Supplied schematic page retained for board-net reference; original publication URL is not recorded | `aaebf29b99c6487c19405313e384c86678741562630dded0bd5af7cde72f98f3` |

The ELF samples are unmodified analysis copies. They are not executable on the
host architecture and are not firmware packages. No private signing material
is tracked. No separate redistribution licence or OEM permission was located;
their public-distribution status should therefore be treated as unresolved.
The board-photo URLs and their limitations are documented in
[`schematics/public-board-photos/SOURCES.md`](schematics/public-board-photos/SOURCES.md).
