# USB/media-player surface audit

Date: 2026-10-22

## Static evidence

- HomePortal maps the `media` input to the native event `open_media_player: main`.
- `OpenNativeUI()` wraps that string as `open_from_webui: ...` and sends it through APM. The reviewed path contains no `system()`, `exec*()`, or shell expansion. The WebUI exposes only the fixed command route; it is not an arbitrary native executable launcher.
- USB automount uses `/dev/sd*` and mounts under `/usb/sd*`, with special handling for `vfat` and `ntfs`. It does not execute files from the mounted volume.
- The MSLIB image contains the native media stack: `libvdplayer.so`, `libmdmpplayer.so`, `libOMX.MStar.so`, `libsubtitlemanager.so`, `libusbmassstoragemanager.so`, and related Binder services.
- `libvdplayer.so` contains demux/parse paths and format markers for MP4, ASF, RM, FLV, SWF, OGM, MKV, AVI, TS, MPG, DSS, JPEG/MPO, and subtitles. `media_codecs.xml` advertises MStar AVC, HEVC, MPEG-2, VP8/VP9, VC-1, MJPEG, AVS/AVS2, RealVideo, and numerous audio decoders.
- The extracted media libraries import file I/O and MStar decoder APIs. The reviewed `libvdplayer.so` imports no `system`, `exec*`, `popen`, or `dlopen`; `libOMX.MStar.so` imports `dlopen`, but its visible use is codec/component loading.
- The selected ARM media shared libraries have no `__stack_chk_fail` reference and no `GNU_RELRO` segment; their `GNU_STACK` is non-executable (`RW`). This is a confirmed hardening weakness in the recovered `v1.1.8` image, not by itself a memory-corruption bug or a working jailbreak. It would make a separately proven parser overflow easier to exploit.

## Assessment

This is a credible local crash/RCE surface because many old native parsers and hardware codecs process USB-controlled bytes, especially containers, subtitles, JPEG/MPO, and codec extradata. It is separate from Chromium and does not automatically provide a shell: a parser compromise would still need to escape the media process and then cross the platform privilege boundary.

No malformed media had been sent during the initial review. The later USB check below was limited to the three documented corpus files; no other malformed media was used.

## Binder reachability

`libmmplayerservice.so` registers a Binder service named `mstar.mmplayer`. Its interface includes `MM_CreateMediaItem`, `MM_SetFileProcessInfo`, `MM_PushPayloadPartial`, metadata/thumbnail operations, subtitle controls, and shared-memory buffer operations. `libusbmassstoragemanagerservice.so` similarly exposes a Binder-only USB mount list, and the subtitle/player service libraries contain no socket, `exec*`, `system`, or `popen` imports.

This confirms a sizeable local IPC attack surface, but not a LAN entry point. The current WebUI command table does not expose Binder transactions directly, and no network socket is imported by the reviewed media services.

## Offline parser review (2026-10-23)

Ghidra ARM analysis mapped the main parser warning strings in `libvdplayer.so` to concrete functions. The reviewed paths reject or stop on several boundary conditions: oversized demux packets, audio-specific-config headers, font buffers, static/table buffers, RM superblock memory, LZW table depth, and libpng allocation/width limits. The decompiled code shows explicit upper bounds and error returns around the table/LZW and PNG helpers; these strings are indicators of defensive checks, not proof of an overwrite.

The most useful remaining candidates are the RM/ASF-style demuxers, subtitle/font parsing, and image metadata paths because they process attacker-controlled USB bytes and have large state machines. `libOMX.MStar.so` additionally imports `dlopen`/`dlsym` and several unbounded C string APIs while loading codec components. Its `MS_OMX_ComponentLoad()` only calls `dlopen()` when the component callback is null; the built-in component table supplies callbacks for the enumerated codecs, and the recovered path-provider helper returns zero. No arbitrary user-controlled library path or network-to-loader bridge was established.

One higher-priority validation candidate is the audio-extradata handler `FUN_435a4994` (the function referencing the “Audio Specific Config header is too large” diagnostic). Its four-byte input length comes from the generic stream reader without a format-specific minimum; the allocation/read helper accepts a zero or short length as long as it fits the ring buffer. The `uVar9 == 4` path does apply an upper-bound check before its codec-buffer copy, but a later `local_84 - 0xc` copy has no visible lower-bound check. The copied data is recognized as an `OpusHead` header, and the controlling byte is read near the end of that header; for truncated inputs it can come from stale bytes in the reused `0x4000`-byte buffer. This is a suspected truncated-header/state-reuse length-underflow path, not a confirmed crash.

A separate medium/high-priority candidate is the GIF initialization path `FUN_436007ec`. GIF width and height are taken from 16-bit header fields, then expressions such as `aligned_width * bytes_per_pixel * height` and `stride * height` are evaluated as 32-bit values before buffer-fit decisions. For example, 32768×32768 at four bytes per pixel wraps the first product to zero. The code has later resolution and buffer checks, so reachability and the resulting write path still need confirmation; this is an integer-overflow/size-calculation hypothesis, not a demonstrated overwrite.

An offline corpus file, `analysis/video_decoding/media-tests/gif_logical_32768x32768_1px.gif`, was generated and validated by `file` and ImageMagick. It was later tested manually on the TV and rejected as unsupported.

An additional video corpus file, `analysis/video_decoding/media-tests/mp4_tkhd_32768x32768_16px.mp4`, contains a normal 16×16 MPEG-4 sample with only the MP4 `tkhd` display dimensions changed to 32768×32768. `file`, `ffprobe`, and `ffmpeg` accept it. It was later tested manually on the TV and rejected as unsupported.

An Opus corpus file, `analysis/video_decoding/media-tests/webm_opushead_truncated_8bytes.webm`, was generated from a valid WebM/Opus sample with the `CodecPrivate` value reduced to the eight-byte `OpusHead` marker. The parent EBML sizes were adjusted so the file remains a parseable WebM container, while the codec extradata is intentionally malformed. `file` identifies WebM; `ffprobe` rejects it with `Invalid extradata size: 8`, confirming that the truncation reaches the demux/codec boundary. It was later tested manually on the TV and rejected before playback.

A second corpus file, `analysis/video_decoding/media-tests/mkv_opushead_truncated_8bytes.mkv`, uses the Matroska (`.mkv`) container instead of WebM while keeping the same eight-byte `OpusHead` truncation. This better matches the `matroska`, `webm`, and Opus markers present in `libvdplayer.so`; it is offline-validated only and has not been opened on the TV.

Live USB check (2026-10-23): the GIF, patched-MP4, and truncated-WebM artifacts each produced the TV's `file not supported` message; no freeze, reboot, or persistent change occurred. This indicates early format/codec rejection and does not exercise the suspected native parser path. A known-good MP4 from the same USB is needed as a control before treating this as a format-support limitation.

The Matroska/Opus variant was subsequently rejected with the same `file not supported` message. The USB media route is therefore not a practical trigger for this hypothesis on the tested firmware/player configuration.

Result: no confirmed media decoder vulnerability or shell path yet. The three corpus files were rejected without a freeze or reboot. Further safe work is bounded decompilation/call-graph review and valid-file corpus testing offline; repeated malformed-file testing remains high-risk because the player can hang or reboot the device.
