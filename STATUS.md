# STATUS — CHiQ U43H7L (m7322 / MSD6886)

> **Dec 30 — customer partition factory-restored, repaired via U-Boot
> TFTP; OC feature reduced to "menu only".** GPU-OC crash -> MBOOT
> panel loop -> cold boot landed on STOCK with `/Customer` (p5)
> wiped (platform self-repair, 2nd occurrence — see findings.md +
> UNBRICK.md 2026-12-30). `/home/chiq` survived intact. Reflashed p5
> from `backup_29_12_2026_2320/partitions/customer.bin` via manual
> U-Boot TFTP (estart + serverip/ipaddr/netmask env + 5x
> tftpboot/`mmc write.p.continue` chunks + `reset`) — all hacks back,
> SSH .154 verified. Overclock feature now ships ONLY "OC menu only"
> (Keep OC / OC on boot checkboxes + ocboot FastLogo hook commented
> out — GPU OC under sustained load kept crashing into the panel
> loop): `ocd` reverted to static apply+enforce (utilization throttle
> and 120 s boot-phase removed — they toggled gpu_clock under load),
> `oc_exit` restores stock on menu close, saved OC (840/1300) still
> re-applies at menu open via `oc_init`.
> **STATE: STABLE** — cold boot with OC active is safe (runtime-only
> clocks, nothing persists; power-cut fully resets the panel — the
> MBOOT loop only occurs on warm reboot after a kernel crash).
> Menu-only OC cycle verified: open menu -> 1300/840 -> close ->
> 1100/288 stock, ocd idle.

> **Dec 29 (milestone) — MILESTONE: PIP + PSO MENU FULLY FUNCTIONAL.**
> Remote control fully repaired via irserv **sniff mode** (commit
> `02dbd64b8`): irserv observes event0 without EVIOCGRAB, stock input
> path stays 100% native, grab is taken only while a bound program or
> PSO session runs. Root cause of the dead SOURCE/SETTINGS keys was
> DFB's broken keymap translation for the uinput proxy device —
> bypassed entirely, no uinput/keymap/directfbrc dependency anymore.
> Validated after cold boot: full remote (source/settings/apps) works.
> Sequential resource handoff re-validated 6x: bouncy-ball 10 s
> (~60 fps EOS) -> pso-menu ~10 s (transparent + CRT fx, clean TERM
> teardown) -> repeat, ending with zero leftover processes and
> dlidhold re-locked. eMMC fully backed up to
> `backup_29_12_2026_0733/` (verified 3,909,091,328-byte mmcblk0
> image + boot0/1 + 21 partition extracts); older backups purged.

> **Dec 29 (later) — lifecycle cleanup pass + working CRT effect;
> full cycle re-validated.** Applied the resource/lifecycle audit:
> omxprobe signal handlers now install before `OMX_Init`,
> `au_input_thread` joined + `au_stop` broadcast on every exit,
> fhd_ge.c releases dfb/layer on all `ge_open_real` error paths and
> stops/joins band threads in `ge_close`, fhd-play.sh TERM->KILL
> grace 1 s -> 4 s + `lhide` in fhd-av/fhd-ge traps, yuy2test/pcmplay
> release paths fixed, `fhd-play.sh` now `cd`s to PIPDIR (was
> cwd-dependent). pso-menu CRT is REAL now: `crtfx.{scan,vig,lines,
> curve,fringe}` in config.json drive the blit shader (barrel
> distortion + RGB fringe + scanlines + vignette, texture alpha
> preserved — first version forced a=1 and killed transparency).
> `psolaunch` promoted to `tools/pso-menu/`. Method audit:
> `analysis/AUDIT_RESOURCE_LIFECYCLE.md`. Re-validated live:
> ball 10 s (59.95 fps EOS) -> menu ~13 s (transparent + CRT fx,
> clean TERM) -> ball 10 s (60.04 fps EOS) -> zero leftover
> processes, dlidhold re-locked.

> **Dec 29 — "no ball" root-caused: DLID1 mode lock, not a code
> regression; sequential handoff VALIDATED end-to-end.** Rebuilt-from-
> HEAD omx-fhd (bit-identical to the working binary) failed the same
> way => environmental. chicken / sraf_browser holds DLID1's *mode*
> lock transiently ("Resource is locked" on SetConfiguration;
> `regions` stays 0). Fix: `tools/dlidhold/` — a boot-time broker
> daemon (wired into FastLogo.sh, `/home/chiq/bin/` now on PATH)
> that holds DLID1 at 1920x1080+TRIPLE under ADMINISTRATIVE and
> yields fully (layer Release) to lease holders
> (`/home/chiq/dlid1.d/*.lock` flocks), pso-menu sessions (`.lock`
> probe) and any client with regions; re-locks ~100 ms after they
> leave. Verified live: bouncy-ball 59.9fps -> pso-menu opened
> (dlidhold `yield (lease/pso)`) -> closed (`re-locked`) ->
> bouncy-ball 59.6fps, all visible. omx-fhd skips its resize when
> the layer is already 1080p. Method audit + lifecycle findings:
> `analysis/video_display/DLID1_BROKER.md`. WIP branch
> `wip/dec29-ge-720p-fallback` quarantines the 720p-surface fallback
> + pso-menu direct-layer experiments (never visually validated —
> do not ship).

> **Dec 29 — bouncy-ball video now spins with the ball, 60 fps.**
> The inscribed disc is rotated in-plane by the accumulated spin angle
> (`b_angle += b_w*dt`, NN sampling). Rotation + disc snapshot run
> inside the 4 CSC band threads (per-band `mode=1` pass right after
> each band's CSC, while its rows are still hot) — 36.9 -> 60.00 fps.
> Rotation runs on EVERY visible frame (skipping at rest made the
> ball snap upright). Optional mask chord clip (`GE_MCLIP=1`, off by
> default — it produced gray rim squares on dark frames); `GE_NOROT=1`
> disables rotation. Fixed a one-frame "snap upright" at the
> rest->hide transition: the box now parks off-screen in the same
> frame `b_state` flips, so no visible frame skips rotation.

> **Dec 28 (late night, bis) — "bouncy-ball" animation option.**
> `tools/pip/bouncy-ball.sh [video] [seconds]` plays video as a
> basketball bouncing around the screen. `GE_BOUNCE=1` in `fhd_ge.c`
> runs the physics in-engine per frame in SI units (panel ~1.2x0.68 m,
> ball r=12 cm at ~1.6 px/mm): e=0.85, g=9.81, quadratic drag, spin +
> slip->rolling coupling, rolling resistance 0.15 m/s^2, squash mask
> clamped to box halves (wall squash was clipping top/bottom).
> Random throw 1.8-3.5 m/s, never upward; settle->rest->hide->respawn.

> **Dec 28 (late night) — "soap-bubble" animation option shipped.**
> `tools/pip/soap-bubble.sh [video] [seconds]` plays video in a
> wavy-edged circle bouncing slowly (DVD-style) around the screen.
> Ripple mask (`GE_RIPPLE=amp,lobes,speed`, implies GE_CIRCLE):
> per-pixel alpha, r_eff = r + A·sin(n·θ−phase), amplitude
> ping-pongs 0->amp->0 over ~10 s. Root cause of earlier mask
> failures: the TV's SHARED libm returns wrong results for some
> sinf/cosf/sqrtf calls (sinf crashes, sqrtf(16900)->16900) — all
> mask math now uses in-tree fast_sincosf/fsqrtf/fast_atan2f.
> Off-screen boxes clip correctly; pend-clear covers box moves.

> **Dec 28 (night, bis) — live box resize works, flicker fixed.**
> `/tmp/ge-box` ("x,y,w,h") hot-swaps the render box mid-playback.
> Root cause of the stale-pixel flicker: the GE layer flips PHYSICAL
> pages behind one fixed CPU mapping — `Lock` always returns the same
> virtual address, so per-pointer clear tracking never reached the
> other scan pages. Fix: memset the old-box rect every frame for 8
> frames after each resize (pend_frames window, rects unioned on
> rapid resizes). User-validated flicker-free.

> **Dec 28 (night) — NN is now THE scaler, everywhere, by default.**
> User validated nearest-neighbor visually at all sizes; the bilinear
> path (`scale_rows_neon`) is only reachable via `GE_BILINEAR=1`.
> `fhd_ge.c` slimmed 1363 -> 720 lines: async ring, deep/priv
> pipeline, hw-stretch staging, copy-thread pool, split-flip thread
> and verify mode all deleted; single band pipeline remains
> (detile slice -> scale NN/bilinear -> CSC -> surface). `fhd_csc.c`
> lost the scalar scaler, tiled scaler and all debug envs
> (GE_NODETILE/GE_NOWIN/GE_SCALAR/GE_SEQ/GE_NONN/GE_NN/GE_LATEFILL).
> 14-geometry sweep on Blackpink 1080p60 (1000 frames each):
> 60.02-60.07 fps EVERYWHERE incl. fullscreen 1920x1080 (60.05),
> portrait 500x800, strips 1720x60/300x700, 4:3 800x600.
> `gcov_compat.c` deleted (PGO abandoned: no soft-float libgcov).
> Logging stripped to the minimum: /tmp/fp-omx.log gets exactly two
> lines per run (OMX_STATS + GE flipspan); crumb/GE_DEBUG/GE_DUMP,
> per-band timing and FP_DEBUG log files all removed.

> **Dec 28 (late) — near-fullscreen 1919x1079 at 60 fps.** NN fast path
> (`scale_rows_nn`, <2% geometry delta) + two bug fixes: GCC 14
> miscompiled a 64-bit `vld1_u16`/`vst1_u16` pair on a local array
> (half the chroma pairs never written -> green bands; fixed with
> `vld1q_u16`/`vst1q_u16`), and a memory-visibility race on uncached
> scanout writes (single `__sync_synchronize()` after band join).
> Build now defaults to `-flto -ffunction-sections -fdata-sections
> -funroll-loops` + `-Wl,--gc-sections -Wl,-O1` (+3% on the
> compute-bound bilinear path). See findings.md 2026-12-28 (suite).

> **Dec 28 — Unified FHD player `fhd-play.sh`: any H.264 MP4, box or
> fullscreen, per-pixel transparency, auto fps.** New general-geometry
> render path in `fhd_ge.c`/`fhd_csc.c` (detile -> bilinear scale -> NEON
> CSC into a sub-rect of the fullscreen DLID1 surface, alpha=0 border).
> 1080p60 fullscreen still on the untouched fast path (59.94 fps).
> Quad Cortex-A5 budget: ~60 fps even at 1080x1920@60 vertical in a box
> (scale reads the tiled layout directly, NEON luma+chroma, packed tap
> tables) and 1080p60->1280x720 box at 59.96 fps. `-O3 -mcpu=cortex-a5`
> in build_sf.sh. OMX_QUIET mode: omx-fhd is silent except OMX_FIRST/
> OMX_STATS/GE stats. TV `/home/chiq/pip/` cleaned to the 6 runtime
> files only. See findings.md 2026-12-28 entry.

> **Dec 27 - PiP allocator corrected and full clips played on TV.**
> Two USB 720p30 fullscreen passes (5503/5503 each) and one native opaque
> 1280x720 60 fps pass (10922/10922 in 182.11 s), with audio, zero drops
> and clean OMX shutdown. The old link selected the loader's bootstrap heap
> instead of libc. Rebuild with `tools/pip/build_hardware_player.sh`, not
> the old checked-in binaries. Fullscreen presentation remains capped at 30.
> See [hardware playback](tools/pip/HARDWARE_PLAYER.md).

> **Dec 26 (late) — fullscreen 1080p render wall identified and doubled.**
> The 1080p fullscreen bottleneck is NOT the hardware decoder (1798/1798
> frames decoded, 0 errors; 40 s of 46 s was pipe backpressure) but the
> GLES2 graphics-plane path. Isolated measurements: raw LUMINANCE 1080p
> texture upload is fast (4.7 ms, ~420 MB/s); the cost appears only when
> rendering fullscreen because updating the SAME texture the GPU is still
> sampling serializes upload behind render. Ping-pong double-buffered
> texture sets in `renderer_egl.c` doubled fullscreen throughput from 18
> to 36 fps (upload 47 ms -> 8 ms per frame). Removing the redundant
> per-frame fullscreen `glClear` and per-pixel-alpha window caps had no
> measurable effect. Even with uploads skipped entirely, fullscreen
> rendering caps near 37 fps (~14 MB/frame memory traffic on shared DDR),
> so 1080p60 content cannot be presented at full rate through the graphics
> plane; clean half-rate 30 fps presentation is the correct target
> (decoder-side decimation flag bit 0 added to omxprobe, first attempt
> failed with fill=0 — unresolved, possibly leftover VDEC state from
> interrupted runs). 720p fullscreen 70% opacity with audio remains
> validated end-to-end. See `tools/pip/HARDWARE_PLAYER.md`.

> **Dec 26 — Experimental hardware PiP:** OMX AVC -> I420 -> GLES with
> separate AAC decoding works on the USB clip. At 1920x1080 opacity 204,
> 300/300 sampled frame hashes matched, 298 displayed, 2 dropped. Video
> lag reached 407 ms. The earlier long windowed run crashed in the probe
> after 691 frames; not production-ready. The operator confirmed the short
> transparent fullscreen test. See [Hardware PiP](tools/pip/HARDWARE_PLAYER.md).

> **Dec 26, 2026 — local software MP4 playback in the PiP overlay is validated
> on the real TV.** A compressed H.264/AAC MP4 is read from USB storage and
> decoded on the TV by the static ffmpeg build; `tvmp4mux` paces the raw
> I420/PCM stream and `pipplay` renders video through GLES2/DirectFB while
> writing PCM directly to ALSA without changing the system volume. The stable
> 854x480@60 configuration reaches 600/600 frames with zero drops in a 640x360
> PiP, and a 30-second music-video clip reaches 1802/1802 frames with zero
> drops. Window opacity works over HDMI3 (128 and 204 validated). Fullscreen
> software rendering remains render-limited (819/1802 shown in the transparent
> 720p60 stress test), so hardware decoding/display is still the correct next
> path. Commands, benchmarks, quality tradeoffs, and limitations are documented
> in `tools/pip/SOFTWARE_PLAYER.md`.

> **Dec 9, 2026 — the active CHiQ product configuration rules out a native
> SUB/PIP route without boot-time reprovisioning.** An authorised read-only
> collection recovered the real `mmap.ini`, project rule, model/MM settings,
> memory reports, and Device Tree. `PIP_ENABLE=0`; its rule names the missing
> `XC_SUB_FB`, `VDEC_SUB_BITSTREAM`, and `VDEC_SUB_FRAMEBUFFER` resources.
> None exists in the actual MMAP file. The apparently secondary `*_SD`
> bitstream/framebuffer definitions are exact aliases of MAIN, not extra
> memory. Target VDEC code retains MAIN/SUB concepts and reference M7322
> headers describe two logical roles, but neither establishes concurrent
> hardware H.264 sessions on this product. No allocation, mapping, VDEC, XC,
> Binder, VMBX, service, module, or firmware operation occurred. See
> `analysis/video_decoding/SUB_DECODE.md`.

> **Dec 9, 2026 — the complete 42-case MMSDK porting dispatcher is now
> target-derived, and the direct VMBX sender search has a closed result.** A
> static ARM-table extractor recovers every `PT_MMAP_Initialize` case from
> target `libmmsdk_porting.so`, including ID 13 = `E_MMAP_ID_VDPLAYER_DATA`
> and the separate VDEC CPU/framebuffer/bitstream/share-memory entries. Cases
> retaining the initial `E_MMAP_ID_INVALID` string or no BSS record are kept
> explicitly invalid, not guessed. A new conservative memory-map report
> distinguishes PA, KSEG1, MIU, and Linux VA; inventories the target-static
> VDEC ranges proven by the retained trace; and states why neither a numeric
> overlap nor a CMA flag authorizes reuse. Separately, all 13 direct callers
> of MMSDK's VMBX retry sender are now enumerated: class `0x15` appears only
> with commands `0x72`, `0x64`, `0x61`, `0x62`, `0x63`, `0x73`, `0x27`, and
> `0x74`, never command `1`. The missing command-1 producer is therefore
> narrowed to an indirect/early/internal/unretained route, not disproved. No
> TV, VDEC, OMX, MMSDK, VMBX, MMap, CMA, MMA, mapping, cache, or firmware
> operation was performed. Independent VDEC remains fail-closed. See
> `analysis/video_decoding/MEMORY_MAP.md` and `MIDDLEWARE.md`.

> **Dec 8, 2026 — the MMSDK `+0x144` field is a target-proven MMAP
> translation, not an unexplained allocation.** The `0x940`-byte MMSDK global
> object is allocated zeroed and reference-counted by an internal initializer.
> During media-item construction, `PT_MMAP_GetBuffer(13, global + 0x140)`
> fills an embedded `0x38`-byte porting record. Porting ID 13 maps to the
> exact string `E_MMAP_ID_VDPLAYER_DATA`; `PT_MMAP_Initialize` resolves that
> string through `MMAPInfo::StrToMMAPID`/`get_mmap` and caches the result.
> In that record, offset `+0` is the MMAP-provided physical address, `+4` is
> `MsOS_PA2KSEG1(+0)`, and `+8` is the size. MMSDK therefore copies the CPU
> KSEG1 pointer at `global + 0x144` to `global + 0x100` before writing the
> large shared VDPLAYER_DATA configuration. This joins the producer and
> consumer address domains: VDP class `0x15`, command `1` accepts the physical
> address and independently applies `MsOS_PA2KSEG1`. The recovered code has a
> fast exact-header check for `0x00030e20` and a bounded fallback accepting the
> MMSDK-written `0x00030e1f`; the former mismatch is not a rejection proof.
> This is a static-reservation bridge owned by stock MMAP/MMSDK, not an
> application-owned allocation, lease, or safe VDEC route. No TV, VDEC, OMX,
> MMSDK, VMBX, MMap, mapping, cache, or firmware operation was performed.
> See `analysis/video_decoding/MIDDLEWARE.md`.

> **Dec 8, 2026 — VMBX class `0x2b` is a still-image path, not the missing
> VDP handoff.** Target `libvdplayer.so` read-only strings identify `0x15` as
> `E_MBX_CLASS_VDPLAYER_FS`, `0x16` as `E_MBX_CLASS_VDPLAYER`, and
> `0x2b`/`0x2c`/`0x2d` as the three `STILLIMAGE_*` classes. Its VDP worker
> registers all five, while its class-`0x15` receiver accepts command `1`,
> reconstructs a 32-bit value, converts it through `MsOS_PA2KSEG1`, and has an
> exact `0x00030e20` marker path plus a bounded fallback accepting the observed
> `0x00030e1f` revision. There is no recovered `0x2b`-to-`0x15`
> branch, callback relay, or payload conversion. MMSDK does build a related
> large VDPLAYER_DATA configuration: its media constructor adopts the MMAP
> CPU alias (`+0x144` to `+0x100`) and writes the marker at `+0xffc` with
> header `0x00030e1f`. The later MMAP pass identifies `+0x140` as its physical
> counterpart, but the emitter, ownership, cache sequence, sender, and
> destruction path remain unknown. VMBX itself is implemented with internal queues/mutexes in
> `libvdplayer.so`, with no separate dynamic provider or named userspace broker
> found in the retained named-library corpus. The 11-stage lifecycle has been
> restated with confirmed/hypothesis/unknown states. No TV, VDEC, OMX, MMSDK,
> VMBX, CMA, MMA, MMap, mapping, cache, or firmware operation was performed.
> Independent VDEC remains fail-closed; the application-owned I420 renderer is
> the only approved output path. See `analysis/video_decoding/MIDDLEWARE.md`.

> **Dec 8, 2026 — the MMSDK constructor boundary is a multi-stage global VMBX
> protocol, not a four-call media API.** Target disassembly now proves the
> MSrv facade keeps ten 40-byte bookkeeping records and invokes
> `MMSDK_CreateMediaItem` with a 64-byte-prefix configuration, a 16-by-24-byte
> table, maximum index 15, and an output pointer. Those are private observed
> temporary objects, not a VDEC capacity or an external ABI. The video-create
> path registers VMBX classes `0x2b`, `0x2c`, and `0x2d` with queue-depth 32
> and sends a four-byte class-`0x2b` packet; later class-name recovery identifies
> that branch as still-image traffic, not a demonstrated VDP handoff. VDP
> separately receives class `0x15`, leaving its physical shared-configuration
> sender and producer unresolved. `libmmsdk.so` imports that VMBX implementation from
> `libvdplayer.so`, whose global initialization calls VMBX init `(2, 0, 2000)`
> and starts a 1-MiB-stack worker. Therefore MMSDK has no private messaging
> lifetime or demonstrated independent session. No target interface, TV, VDEC,
> OMX, MMSDK, VMBX, allocation, mapping, or firmware operation was performed.
> See `analysis/video_decoding/MIDDLEWARE.md`.

> **Dec 8, 2026 — no public M7322-compatible independent decoder client was
> found; the stock MMSDK facade adds a critical ownership boundary.** A
> focused public-source catalogue examined exact MMDK/OMX/MMSDK identifiers,
> Amazon family releases, historical Chakra sources, camera/bootloader
> projects, and public code indexes. The three lawful useful references remain
> T31 (M7322 headers/archive), T1 (VDEC implementation family), and T22
> (allocator semantics); none provides a complete application-owned VDEC
> session or CPU-frame export. Historical Chakra contains substantial outer
> player code but its files are proprietary/confidential-labelled and its
> decoder core is precompiled, so it is analysis-only. Target disassembly now
> proves `libmsrv_mmplayer.so` is the direct MMSDK facade: it globally
> reference-counts initialization, registers media items, mediates input
> buffers, and dispatches callbacks through `MediaInstance`. The input
> “release” path calls MMSDK cancellation rather than releasing a decoded
> frame. This strengthens the conclusion that MMSDK is an owner-mediated
> constructor path, not an external VDEC API. No target interface, TV, VDEC,
> OMX, MMSDK, CMA, MMA, mapping, or firmware operation was performed. See
> `analysis/research/multimedia-source-catalog.md` and
> `analysis/video_decoding/MIDDLEWARE.md`.

> **Dec 7, 2026 — Utopia is a process-bound transport to a shared VDEC
> module, not an independent decoder-session API.** Static target analysis
> proves the kernel-mode route from `liblinux.so` through `/proc/utopia` into
> `utpa2k.ko`: `UtopiaOpen` selects a module on a per-file adapter, `Ioctl`
> forwards an adapter-validated module command, and `UtopiaClose` explicitly
> closes that module instance before the file descriptor. The target module
> contains `VDEC_EXRegisterToUtopia`, `VDEC_EX_V2_Open`, `VDEC_EX_V2_IOctl`,
> `VDEC_EX_V2_Close`, PID/resource bookkeeping, and the large
> `VDEC_EX_adp_Ioctl` adapter. Target `libapiVDEC.so` additionally proves the
> local VDEC registration is module `0x1a`, pool 0, with one two-byte resource:
> its V2 Open only obtains/releases that resource, then creates a 44-byte
> private function-table object; Close mirrors that short obtain/release before
> deleting it. It is consequently not a decoder reservation. The library's
> separate kernel-mode VDEC handle does not establish a durable lease either.
> This proves an ABI boundary and a process lifetime, not a client-owned
> hardware lease or TVOS isolation. A reference VDEC3 source
> explains the retained `Not Support Multi Main Stream` message as an existing
> MAIN logical-stream attribute; it neither proves concurrent hardware tasks
> nor authorizes reuse of that stream. The ordered trace parser now reports
> 124 valid acquire/release pairs and two unattributable orphan releases in
> the retained fragment, with 11 offline lifecycle tests. No TV, Utopia,
> VDEC, OMX, MMSDK, CMA, MMap, SHM, cache, or firmware operation was
> performed. `tools/pip` remains I420-only and fail-closed. See
> `analysis/video_decoding/MULTI_INSTANCE.md`.

> **Dec 7, 2026 — the retained successful H.264 trace is serial, non-secure,
> and does not provide an independent-session route.** A new offline parser
> normalizes all three `dm_stock2.txt` sessions. They all use stream index 0,
> H.264 codec 11, source mode 2, `bSecureModeEnable = 0`, setting `0x7800`,
> and the same FB/VPU ranges. Session A has 124 `GetNextDispFrame` records;
> every acquisition is matched to a later `ReleaseFrame` by its exact queue
> index and private-data token, while two extra releases are orphaned within
> the retained ordered fragment. Session A closes before B starts, and B closes before C
> starts; B/C each reach task `0x4040` and first-frame-ready. The trace proves
> neither two concurrent decoders, a spare stream, a resource lease, input
> submission, a frame mapping, nor a CPU I420 export. It also refutes the
> former claim that the secure OP-TEE branch was a prerequisite for ordinary
> playback: it is conditional and irrelevant to these successful sessions.
> VDEC remains fail-closed because the non-secure control-memory provider,
> resource owner, cache protocol, global-context isolation, and teardown
> contract are still missing. No TV, VDEC, OMX, MMSDK, CMA, or mapping action
> was performed. See `analysis/video_decoding/MIDDLEWARE.md` and the
> reproducible `scripts/analyze_stock_vdec_trace.py`.

> **Dec 7, 2026 — ordinary stock H.264 is non-secure; OP-TEE is not its
> mandatory VDEC control provider.** Retained stock playback traces show the
> target's `_MApi_VDEC_EX_V2_IsTaskSecureMode` reporting
> `bSecureModeEnable = 0`, followed by H.264 VDEC init, VPU task creation,
> `GetNextDispFrame`, and exactly paired `ReleaseFrame` activity. Separately,
> product boot logs repeatedly report `TEE_ENABLE disable` while declining the
> `VDEC_SHARE_MEM` MMap ID. Target code still includes an opt-in secure branch:
> it enables VPU/HVD secure flags and obtains a VPU SHM base through OP-TEE
> before stream reservation. The public V3 family source defaults that flag to
> false and has distinct VPU-security and per-stream secure-mode controls.
> Thus the former timeout was produced by an unnecessary secure-mode experiment,
> not evidence that local H.264 requires OP-TEE. This does **not** make direct
> non-secure VDEC safe: ordinary stock playback still consumes global static
> MMap ranges, VDEC/NDEC records, VPU task state, and a constructor-owned
> acquire/release lifecycle. OMX exposes normal and `.secure` AVC names but
> both enter the same global VDEC core; no independent session or
> application-owned CPU-frame contract is recovered. No TV, VDEC, OMX, or TEE
> action was performed. See `analysis/video_decoding/OMX_IL.md`.

> **Dec 7, 2026 — the ShareInfo failure has a target-proven cause, but no
> safe independent remedy.** The target's own
> `MApi_VDEC_EX_V2_GetFreeStream` first initialises the VDEC shared contexts,
> applies the global VPU/HVD secure-mode flags, obtains the TEE type, and for
> OP-TEE sends its private get-SHM command before passing its three returned
> values to `MDrv_MVD_REE_SetSHMBaseAddr`. The latter installs the resulting
> VPU shared-memory base. The former `vdecprobe` acquired its stream first and
> enabled security only afterwards, so it skipped this target transaction.
> The target then routed the invalid `0xffffffff` ShareInfo sentinel to its
> documented fallback layout; it did not demonstrate an application-owned VPU
> control area. `HAL_HVD_EX_GetShmAddr` derives the HVD control block either
> from the TEE-provided VPU base plus `0x10000`, or, only for the explicit
> sentinel, from the decoder code buffer plus a task-specific 1-MiB window.
> `HAL_HVD_EX_InitShareMem` clears `0x2000` bytes at that derived block.
> `0x2303` is an MVD-only legacy share-memory control: historical return `5`
> means `E_VDEC_EX_RET_UNSUPPORTED` for the H.264/HVD route and cannot repair
> ShareInfo. This resolves the chronology behind ES Reader, not the ownership,
> TEE-session, cache, VPU-global-lifetime, allocation, or teardown contracts.
> No TV, VDEC, TEE, CMA, memory mapping, or firmware operation was performed;
> an independent test remains prohibited. See
> `analysis/video_decoding/MULTI_INSTANCE.md` and `tools/pip/VDEC_CONTRACT.md`.

> **Dec 7, 2026 — the ES Reader condition is an exact shared-memory
> handshake, not an allocator diagnostic.** Target `utpa2k.ko` proves that
> `HAL_HVD_EX_GetData(stream, 0x1316)` reads one byte at HVD shared-memory
> offset `+0x1005`, after `MsOS_ReadMemory`. `HAL_HVD_EX_SetData(stream,
> 0x1112, value)` writes and flushes that same byte. After task-command
> submission, `HAL_VPU_EX_TaskCreate` calls `HAL_VPU_EX_CheckEsReaderSupport`:
> nonzero state is polled for one second until it becomes `2`, then the host
> writes `3` as its acknowledgement. Selector `0x1315` is a different shared
> byte's bit 3 at `+0xe5a`; if set, it clears TSP input before the same
> acknowledgement. It does not cause a retry. The target has no recovered
> host write of state `2`, so its VPU/HVD firmware is the high-confidence
> producer, contingent on valid registered shared control memory. The old
> prototype logged ShareInfo address `0xffffffff` and then this timeout: that
> is consistent with the missing registration, but is not proof of a single
> cause. MMSDK/OMX still expose no independent session lease or owned-frame
> export. No VDEC, OMX, CMA, MMap, MMSDK, cache, TV, or firmware operation was
> performed. `tools/pip` remains fail-closed and accepts only
> application-owned I420. See `analysis/video_decoding/MULTI_INSTANCE.md`.

> **Dec 7, 2026 — the target tags are real, but stock OMX explicitly disables
> its IOMMU ES helper and no VDEC-to-MMA route is proven.** The target DT has
> `vdec_fb` (236 MiB) and `vdec_es` (16 MiB), both `heaptype = 0`, `miu = 0`.
> The close public M7322 Haier DTS and T22 MMA implementation identify type 0
> as IOMMU: an ION dma-buf's scatter-gather pages are passed to TEE and an IOVA
> is returned. On this target, however, `libOMX.MStar.so`'s
> `Wrapper_MsVdec_QueryIsSupportIOMMU` is a literal constant-false function.
> Its `vdec_es` helper is therefore gated off before an MPool map and has no
> direct static caller. `vdec_fb` is only used as an extra diagnostic argument
> while OMX CPU-maps pre-existing decoded planes for conversion/detiling; the
> target MPool ABI ignores that tag and takes a PA/MIU range, not a dma-buf or
> IOVA. `utpa2k.ko` does embed generic Utopia MMA wrappers, but their direct
> MMA calls are confined to wrapper/MPool code; no HVD/MVD/VPU unit directly
> branches to them. MVD splits a raw aligned 32-bit address into a command and
> VPU stores a raw bitstream address, while PA/BA is a fixed +/-0x20000000
> transform. This does not prove an IOVA is acceptable, and it makes arbitrary
> conversion unsafe. The shared global HVD/MVD/VPU contexts remain a separate
> hard block. No hardware allocation, mapping, VDEC, OMX, cache, callback, or
> firmware operation was performed. See `tools/pip/VDEC_CONTRACT.md`.

> **Dec 7, 2026 — complete local CMA-call inventory found no constructor CMA
> owner; MMA is a real but unqualified physical-memory route.** A new
> read-only ELF/archive inventory scanned the extracted stock/OAD trees and
> every ELF in the local rootfs archive, distinguishing direct branch calls
> from address-table references. No application or multimedia DSO calls the
> four CMA pool APIs: the only definitions are the Utopia wrappers, while
> `utpa2k.ko` has four `R_ARM_ABS32` export references and its active VDEC
> callback does not call them. Public M7322 T22 CMA source proves that INIT
> attaches to a boot-created ION/CMA heap, and ALLOC reserves a caller-chosen
> 8-KiB-aligned offset rather than providing a generic allocation. Separately,
> target kernel symbols prove the complete MMA/dma-buf/ION/IOMMU allocator;
> the constructor DirectFB devmem plugin genuinely calls the MMA
> init/alloc/map/unmap/free lifecycle. MMA still has no demonstrated VPU
> contract: its target buffer tags, PA-versus-IOVA meaning, VDEC acceptance,
> cache handoff, and global VPU isolation are unknown. It is therefore a
> promising static lead, not permission to allocate or test. The CPU-only
> 16x32 detiler now separately models storage/crop geometry, including an
> 854x480 crop in an 864-wide tiled surface and independent tile vectors.
> 32x16/32x32 remain unsupported until their target permutations are proved.
> No TV, CMA, MMA, VDEC, OMX, mapping, callback, or firmware operation was
> performed. See `tools/pip/VDEC_CONTRACT.md`.

> **Dec 7, 2026 — target dynamic-CMA callback is NDEC-only; it cannot grant
> an independent VDEC allocation.** Static disassembly of the live
> 2,300-byte `_VDEC_EX_AllocateCMAActionCallBack` in target `utpa2k.ko`
> (`0x0030183c`) establishes its complete external call set: it serializes on
> the VDEC mutex; queries HVD/MVD allocation or release state; obtains an
> already-registered NDEC buffer record; and reports an address/result back
> to HVD/MVD. It has **no call** to `MApi_CMA_Pool_Init`, `GetMem`, `PutMem`,
> or `Release`. This differs materially from the older GPL T1 pool route.
> The target NDEC pre-set routine accepts only frame classes `1`, `2`, `3`
> and bitstream classes `0x101`, `0x102` (with bases `0`/`0x100`); it proves
> that the OMX value `0x201` is not an NDEC buffer class on this path. NDEC
> itself is a globally mutex-protected range suballocator (128 blocks and a
> target-correlated 34-slot allocator pool), not a physical-memory provider.
> Therefore dynamic CMA cannot turn an application allocation, a fabricated
> PA, or a TVOS reservation into an owned VDEC resource. The missing gate is
> a demonstrated target-side provider that creates a private CMA/MIU lease
> and a coexistence contract for global VPU state. No TV, VDEC, OMX, CMA,
> mapping, callback, or firmware operation was performed.

> **Dec 7, 2026 — target MMap IDs and OMX I420 CPU-copy path recovered;
> standalone VDEC remains prohibited.** Static analysis of target
> `libMMAPInfo.so` plus the target `config/mmap.ini` proves that its MMap IDs
> are dynamic parse-order indices of non-zero `*_ADR` entries, rather than the
> public T31 SBoot enum. OMX's six `SET_BUFFER_INFO` lookups now resolve to
> `VDPLAYER_DATA` (`0x17`), `VDPLAYER_BITSTREAM` (`0x18`), `AVPLAYER`
> (`0x13`), zero-length `MAD_COMMON` (`0x20`), `WIDI_STREAM_BUFFER` (`0x14`),
> and `VDEC_BITSTREAM` (`0x24`). They are static MIU0 uncached carve-outs with
> `CMA_HID 0`, not allocations or a lease for a new client. Separately, raw
> OMX `SetConfig` index `0x7f100000` controls the CPU-copy selector at
> component `+0x2dc`; its zero-format conversion wrappers prove I420 plane
> order (Y/U/V), including the linear YUYV sampling rule. A bounded,
> application-owned YUYV-to-I420 staging primitive and offline tests were
> added. The exact CPU byte layout of the 16x32 tiled branch is now reproduced
> offline for application-owned ranges (including 640x360, 1280x720, and
> 1920x1080 synthetic tests); 32x16/32x32 layouts and every VDEC mapping/cache
> contract remain unsupported. The
> recovered normal worker invokes the output callback and has an H.264 cleanup
> slot leading to `MsVdecFree`, but exact requeue/release timing is still not
> fully proven. No TV, VDEC, OMX, CMA, MMap, mapping, callback, or firmware
> operation was performed.

> **Dec 7, 2026 — OpenMAX VDEC contract advanced; active VDEC remains
> prohibited.** Static target analysis proves that the legacy EX preset API
> used by `libOMX.MStar.so` is translated to the direct V2 enum in
> `utpa2k.ko`: legacy `0x2319` is `SET_BUFFER_INFO` and maps to V2 `0x231a`,
> while direct V2 `0x2318/0x2319` mean `PRESET_STC/CAL_FRAMERATE`.
> `MsVdecInit` registers existing MMap ranges through those buffer-info
> records before passing an exactly `0x8d` packed init wire record to VDEC.
> No per-instance allocation occurs in that observed path. A passive,
> compile-checked C representation now asserts the recovered wire layout
> offline only. On output, `MsVdecGet` retains VDEC token words in a private
> `0x278` record; `MsVdecFree` is the sole direct `ReleaseFrame` caller and
> restores those tokens before release. OMX also contains a CPU-copy/detile
> output branch, but its format selector, mapping provenance, cache ordering,
> normal callback timing, and independent allocation ownership are not yet
> proven. The retired probe used fixed carve-outs and lacked both constructor
> resource ownership and the demonstrated registration path. No TV, VDEC,
> OMX, CMA, MMap, mapping, callback, or firmware operation was performed.
> See `analysis/video_decoding/OMX_IL.md`, `MIDDLEWARE.md`, and
> `tools/pip/VDEC_CONTRACT.md`.

> **Dec 6, 2026 — the MStar OMX core is a global-VDEC client, not a safe
> headless wrapper.** The stock-matched `libOMX.MStar.so` (SHA-256
> `ab58adf6f2dcb2013c31bffbc921e5b13707b9a814c19f20f73977374c40e675`)
> statically contains a 42-component in-core registry including
> `OMX.MS.AVC.Decoder`. Its Stagefright `MSOMXPlugin` opens that core, resolves
> `MS_OMX_Init/DeInit`, enumeration, handle, free, and role functions, then
> calls initialization. The core itself directly enters MMap/VDEC: component
> open calls `MApi_VDEC_EX_GetFreeStream`, init calls
> `MApi_VDEC_EX_Init`, frame retrieval calls `GetNextDispFrame`, and close
> calls `MApi_VDEC_EX_Exit`. It also imports MMap mapping and cache functions.
> A headless output port exists structurally, but neither application-owned
> YUV planes, CPU mapping, cache/fence rules, nor a callback-to-`ReleaseFrame`
> token is proven. Consequently OMX is not authorised for an active TV test.
> An offline-only ownership/lifecycle mock now covers the demonstrated IL
> callback model; it cannot load a target DSO. No TV, OMX, VDEC, CMA, mapping,
> or callback operation was performed. See `analysis/video_decoding/OMX_IL.md`.

> **Dec 6, 2026 — stock OMX renderer boundary recovered; no active route is
> safe.** `libstagefrighthw.so` was recovered and hash-matched to the stock
> MSLIB image, but it is an OMX plugin, not `OMXVideoRenderer`; the renderer is implemented by
> `libmmutils.so` and directly depends on the stock XC/GOP/MVOP display stack.
> Static analysis recovered its 0x40-byte `ST_FRAMEBUFFER_INFO` descriptor,
> callback slots, three-buffer detiler workflow, and private release path.
> It does not establish an application-owned buffer, CPU mapping, EGL image,
> fence, or release token. `MstPlayer` likewise delegates input, flush, and
> native-window work to private state. The generic public MBX header cannot be
> equated with the target's 32-byte VMBX envelope, so the `0x30e20` producer
> remains unknown. All four candidate routes (MstPlayer, MMSDK renderer,
> direct VDEC, and vendor OMX) remain rejected for active testing. No TV,
> VDEC, CMA, VMBX, OMX, callback, or display-stack operation was performed.
> See `analysis/video_decoding/STAGEFRIGHT_OMX.md`.

> **Dec 6, 2026 — constructor VDP resource handoff recovered; independent
> VDEC remains prohibited.** Static target analysis recovered the VDP private
> VMBX transaction and the internal `libvdplayer.so` record installed at
> decoder-context `+0x324`. The later Dec. 8 class and header analysis narrows
> the MMSDK association: its still-image `0x2b` path is not that transaction,
> and the physical sender remains unrecovered.
> The VDP receiver consumes the mailbox value as a physical address, maps it
> with `MsOS_PA2KSEG1`, and validates a `0x30e20` shared configuration with
> marker `0x5a5aa5a5` before deriving internal state. This proves that neither
> a 0x38-byte `PT_MMAP_GetBuffer` metadata copy nor a user allocation can be
> substituted for the record. `MApp_MediaCodec_Initialize` is only global
> VMBX/worker lifecycle infrastructure, not a decoder constructor. The
> discovered `OMXVideoRenderer` native-window callbacks are still private: the
> renderer implementation and descriptor/fence/release ABI were unavailable.
> No TV, VDEC, CMA, mapping, IPC, or renderer callback operation was performed.
> See `analysis/video_decoding/MIDDLEWARE.md`.

> **Dec 6, 2026 — VDEC stream arbitration exists, but does not establish a
> safe second decoder.** Target `utpa2k.ko` statically exposes V2/HVD/MVD/VPU
> free-stream and rollback paths; generic-N VPU bookkeeping has 16 slots, while
> the exact M7322 T31 header configures two decoder records. Neither value
> proves CHiQ's simultaneous H.264 capacity or coexistence with TVOS. More
> importantly, target `liblinux.so` and `utpa2k.ko` each implement a different
> `MsOS_SHM_*` layer: userspace maps a 480-object named table through
> `/dev/semutex` and has a no-op `FreeId`; the module owns a separate freeing
> kernel registry. Named attachment is therefore not a per-client lease.
> `GetFreeStream`, init, rollback, and exit remain prohibited as active probes,
> because they enter task/security state and can reach VPU task deletion. The
> constructor middleware is now the preferred static route to recover the
> resource-record producer and a sanctioned frame-export contract. No TV,
> VDEC, CMA, mapping, or IPC operation was performed. See
> `analysis/video_decoding/MULTI_INSTANCE.md`.

> **Dec 6, 2026 — VDEC contexts are global shared-driver state; no independent
> VDEC test is safe.** Target `libapiVDEC.so` directly proves that the HVD,
> MVD, and VPU initialisation paths use named `MsOS_SHM_GetId` objects. The
> target first queries, then creates only if absent, and zeroes only a newly
> created context: `Linux HAL VPU` (0x1fd bytes), `Linux HVD driver` (0x68e7),
> `Linux MVD driver` (0xab0), `Linux HVD HAL` (0x10507), and `Linux MVD HAL`
> (0x291b). A separate process can therefore attach to existing decoder driver
> state owned by TVOS; locally allocated buffers would not make that state
> application-private. This is a new hard gate against calling VDEC
> initialisation while stock services are active. Direct V2 control dispatch
> and the exact M7322 T31 header correlate `0x2318` with `PRESET_STC` and
> `0x2319` with `CAL_FRAMERATE`; a later target trace proves that the legacy
> EX wrapper used by OMX/VDP translates its own `0x2318/0x2319` values to V2
> `0x2319/0x231a`. Neither API variant nor its parameters may be replayed.
> The target VPU path performs firmware/CPU/task setup before the ES-reader
> readiness poll, so the former timeout remains a late symptom rather than an
> allocation-only diagnosis. No VDEC, CMA, mapping, callback, or TV action was
> performed. See `tools/pip/VDEC_CONTRACT.md`.

> **Dec 6, 2026 — NDEC registration and ES Reader timeout chain recovered;
> still static-only.** Exact source comparison now separates the GPL Amazon T1
> reference from the proprietary Utopia mirror (kept local and unpublished).
> The target `utpa2k.ko` has an active 2,300-byte CMA/NDEC callback, unlike the
> Utopia mirror's disabled callback body. More importantly,
> `MApi_VDEC_EX_V2_Init` calls its NDEC init-parameter registration twice,
> first for frame-buffer class `0` and then bitstream class `0x100`, before it
> searches allocation blocks. This records pre-existing physical ranges; it
> does not allocate or map them. The exact timeout string was traced to
> `HAL_VPU_EX_CheckEsReaderSupport`, called during VPU task creation after a
> VPU command and polling HVD readiness for up to one second. It is not a CMA
> callback error. This gives a concrete missing-stage diagnosis but does not
> establish the independent allocation, shared control, cache, or teardown
> contract, so no VDEC/CMA test is permitted. See `tools/pip/VDEC_CONTRACT.md`.

> **Dec 6, 2026 — VDEC resource-record trace corrected and narrowed; still
> static-only.** The ten-slot `PT_MMAP_GetBuffer` aggregate in `libmmsdk.so`
> is a photo/XC framework table, as shown by its target diagnostics
> (`E_MMSDK_BUF_PHOTO_*`, `E_MMSDK_BUF_XC_MAIN_FB`); it is not evidence for the
> VDEC record consumed by `libvdplayer`. The porting layer returns 0x38-byte
> metadata for existing static MMap reservations, including a PA and KSEG1
> alias, but does not allocate or establish cache ownership. Conversely, both
> target paths that prepare the pointer given to `libvdplayer`'s `+0x324`
> setter consume a substantially larger record (read through `+0x150`) and
> derive internal subregions before VDEC construction. This entry was
> superseded by the later VMBX handoff trace at the top of this file; it still
> rules out synthesising the pointer from the MMap table. No VDEC, CMA,
> mapping, or TV operation was attempted.

> **Dec 6, 2026 — optimized raw-I420 GPU validation completed; VDEC remains
> static-only.** The updated `tools/pip` renderer allocates GLES texture
> storage only on size change, uses `glTexSubImage2D`, caches uniforms and
> colour state, uses monotonic pacing, and distinguishes clean raw-file EOF
> from truncation. Host parser/source and EGL tests passed with ASan/UBSan.
> On the target, application-owned raw I420 maintained 30.1/60.1 submission
> fps with zero late frames at 640x360, 854x480, and 1280x720. At 720p60,
> CPU was 39.3%, with per-frame application timings of 2.302 ms read, 3.017 ms
> upload, 0.596 ms draw, and 0.136 ms swap. These are submissions, not panel
> refresh measurements. A 360p unpaced run reached 142.3 submissions/s but
> grew RSS from 14.8 to 23.9 MiB in five seconds, so no higher-resolution
> unpaced or 1080p run was attempted. Each process exited cleanly; a final
> read-only query returned HDMI3 (source 25), no `pip` process remained, and
> the kernel tail contained no OOPS, panic, or segfault. No VDEC, CMA, XC,
> physical mapping, MMPlayerService buffer, or source switch was used.

> **Dec 6, 2026 — VDEC resource setup was traced one stage upstream.**
> `libmmsdk.so` fills a large aggregate via `PT_MMAP_GetBuffer`; target
> `libmmsdk_porting.so` returns fixed 0x38-byte MMap metadata records, and a
> paired routine frees matching slots. This is demonstrated framework
> resource-table setup, not CMA allocation and not yet proof that the aggregate
> is the `libvdplayer` context+0x324 record. Amazon T1 UTPA2 source confirms
> the family model: dynamic-CMA H.264/HEVC registers its callback only under
> a dynamic-CMA condition, then needs an initialized pool, MIU translation,
> allocation ownership, callback lifetime, and exact release accounting. The
> target values and cache protocol remain unknown, so ES Reader/VDEC tests
> stay prohibited. See `tools/pip/VDEC_CONTRACT.md`.

> **Dec 6, 2026 — GPU overlay validation succeeded on the target; VDEC remains
> static-only.** `tools/pip` was built locally and deployed only beneath
> `/home/chiq/pip`. With HDMI3 selected, its DirectFB/EGL path rendered
> application-owned I420 content and released cleanly: synthetic 640x360,
> 854x480, and 1280x720 runs completed; a looping 640x360 raw-I420 sequence
> was paced at 30.2 fps using 9.7% CPU. The renderer exercised BT.601 and
> BT.709, full and limited ranges. A final read-only TvManager query returned
> source 25 (HDMI3), and post-run kernel logs contained no OOPS, panic, or
> segfault. The first launch with an incomplete library path was rejected by
> DirectFB before a window was created; it made no display or kernel change.
> No VDEC/CMA API, physical mapping, XC call, MMPlayerService resource, or
> stock frame was used. The VDEC path remains fail-closed pending the complete
> constructor allocation, callback, cache, and release contract.

> **Dec 6, 2026 — stock resource-record handoff localized.** In
> `libvdplayer.so`, internal routine `0x43588738` stores a caller-supplied
> resource-record pointer into the constructor context at `+0x324`; it does
> not allocate it. Two internal paths call that setter (`0x4356c6d8` and
> `0x43576c54`). The latter first passes the same record through routines that
> derive framework subregions. `libvdplayer.so` imports neither
> `MApi_CMA_Pool_*` nor `MsOS_MMA_Alloc`, so it is not the independent CMA
> allocator owner. This narrows the ES Reader prerequisite to the framework
> producer of that record; no attempt was made to synthesize it.

> **Dec 6, 2026 — ES Reader analysis advanced; no VDEC retry is yet safe.**
> Static reconstruction of the stock `libvdplayer.so` H.264 constructor now
> shows the missing pre-`MApi_VDEC_EX_Init` transaction: it obtains a stream,
> conditionally applies system preset `0x2202`, applies two private preset
> wrappers (`0x300` -> legacy raw preset `0x2318`, now identified as
> `CAL_FRAMERATE`; `0x301` -> legacy raw preset `0x2319`, now identified as
> `SET_BUFFER_INFO`, only when an auxiliary framework record is present), sets
> control `20`,
> then builds the 0x8d-byte init record from framework-owned virtual buffers
> through `MsOS_VA2PA`. The old raw-carve-out probes did not demonstrate any
> of that allocation ownership or preset state. Separately, target
> `utpa2k.ko` shows that V2 init conditionally registers
> `_VDEC_EX_AllocateCMAActionCallBack` for event mask `0x20000`
> (`E_VDEC_EX_EVENT_DEC_CMA_ACTION`); that callback services HVD/MVD
> allocation/release requests through the NDEC allocator, rather than being a
> user-space `/dev/cmapool` loop. The condition which enables it, the exact
> semantics and parameter layouts of the legacy raw presets `0x2318/0x2319`, the
> independent allocation provider, and its cache/shared-control lifecycle are
> not yet proven. Therefore no hardware procedure is submitted and no ES
> Reader/VDEC test was run.

> **Dec 6, 2026 — real offline I420 GLES2 renderer completed.**
> `tools/pip/` now incrementally parses Annex-B input in 4 KiB chunks and has
> split-boundary parser, exact-once owned-frame-queue, and BT.601 conversion
> tests. Its GLES2 path uploads three application-owned I420 planes, making a
> bounded row copy only for non-tight pitches, and converts them to RGB in a
> shader. A host EGL pbuffer test exercised shader compilation, texture
> uploads, drawing, and pixel readback from synthetic data; both it and the
> ARM soft-float build passed. Zero-copy through `EGL_MST_image_native_buffer`
> remains blocked because the VDEC frame record is not that descriptor. No
> binary was deployed or run on the TV; the VDEC backend remains fail-closed.

> **Dec 6, 2026 — independent PIP application scaffold compiled, with VDEC
> deliberately gated.** `tools/pip/` now contains a soft-float ARM DirectFB
> application split into configuration, Annex-B H.264 inspection,
> application-owned CPU-frame queue, DirectFB diagnostic renderer, VDEC gate,
> and diagnostics. `--self-test` passes entirely offline; the ARM build also
> passes. `--overlay-test` is a short-lived neutral DirectFB rectangle only,
> with configurable position/size and clean SIGINT/SIGTERM teardown; it was
> not deployed or run on the TV. A normal input is inspected for SPS/PPS/VCL,
> then the VDEC backend fails closed. It has no CMA, VDEC, MIOMAP, XC, source
> switch, physical-memory, or MMPlayerService call. This is intentional:
> target heap configuration, HVD/MVD callback installation, shared-control
> memory registration, cache handoff, and standalone frame ownership remain
> unproven, so the ES Reader timeout must not be retried.

> **Dec 6, 2026 — public MStar source inventory established.** The local,
> Git-ignored Amazon T31/T22/T1/MT9022 trees now provide a documented source
> corpus and an evidence-ranked support matrix under
> `analysis/research/source_inventory/`. T31 is a direct M7322/Linux 4.9
> Supernova/Utopia2K reference and includes M7322 plus JVC MSD6886 DTS
> variants; its exact CHiQ board/product build is not yet confirmed. The
> stock CHiQ kernel is also Linux 4.9.44+ (not 3.1.10). T22 contributes the previously
> missing `mdrv_cma_pool_io.h` and `mdrv_cma_pool_st.h`: their 32-bit
> New-Utopia layouts exactly match the `liblinux.so` CMA ioctl envelopes.
> This proves the wrapper ABI, not a legal target heap ID, VDEC registration,
> or a cache/fence handoff. No TV access, runtime experiment, firmware change,
> or build was performed.

> **Dec 5, 2026 — custom VDEC V2/GPU PIP: safe allocator boundary
> recovered.** The goal remains HDMI3 on the primary plane plus a
> GPU-composed hardware-decoded overlay, without official PIP or XC SUB.
> `MApi_VDEC_EX_V2_Init` accepts `VDEC_EX_V2_StreamId *` correctly; the
> former V2 failure is a memory/context failure, not a parameter mismatch.
> The ES-reader timeout must not be retried with static VDEC carve-outs:
> V2 expects CPU-visible, allocator-registered VPU shared memory.
> `MApi_CMA_Pool_Init/GetMem/PutMem/Release` is the candidate path because
> it maps a kernel CMA pool and registers its PA→VA range itself. Pool id,
> allocation fields, and teardown are still under RE; no live CMA call or
> VDEC init was performed. The managed V2 acquisition/release descriptor
> has required ownership fields at offsets 34 and 38. Mali's
> `EGL_MST_image_native_buffer` takes a separate private descriptor, not a
> generic VDEC frame. `tools/vdecprobe/v2probe.c` is now an ABI-only,
> non-destructive audit; legacy `vdecprobe` now fails closed. Their ARM
> builds passed locally and neither was run on TV. Next: recover a standalone
> vendor CMA caller, then perform a
> reversible allocate/map/free-only test before stream acquisition.

> **Dec 5, 2026 — CMA ABI recovered, but the allocation contract is not
> complete.** `liblinux.so` establishes the exact ioctl envelopes for
> `/dev/cmapool`: INIT `0xc0285000` (40 bytes), GET_MEM `0xc0205002`
> (32), PUT_MEM `0xc0185003` (24), and RELEASE `0x40045004` (4). A
> map-capable init registers its returned range through MPool; release
> removes that range and unmaps it. The stock VDEC module's dynamic-CMA
> path instead works through HVD/MVD allocation callbacks and its private
> main/backward buffer classes (1/3); those are not demonstrated CMA pool
> IDs. The actual `cmapool` driver source, legal pool ID, request-field
> semantics, returned-address meaning, and cache hand-off remain absent.
> Therefore a functional standalone allocation/VDEC prototype is still
> unsafe. `tools/vdecprobe/cma_contract.c` is an offline-only ABI/marshalling
> self-test and performs no device I/O. No TV test was run.

> **Dec 5, 2026 — native PIP re-integration is blocked at boot-time
> provisioning, not at an undocumented XC call.** MBoot parses the boot
> `mmap.ini` layout and establishes the `LX_MEM*` topology consumed by the
> kernel; TVOS's `libMMAPInfo.so` later parses the same file only as an
> address lookup and cannot reserve memory.  Thus an LD_PRELOAD/config
> overlay cannot create an XC SUB or VDEC SUB carve-out.  A read-only audit of the
> active mmap confirms `XC_MAIN_FB` (0x38f82000, 0x05800000) and primary VDEC
> buffers exist, but `XC_SUB_FB` and VDEC SUB buffers do not.  SDK
> `PIP_ENABLE=1` consumes those physical regions during TVOS XC startup,
> before the normal MAIN/SUB source lifecycle.  TVOS already owns exclusive
> XC; its loaded PipManager Binder ABI and low-level XC symbols cannot make
> the absent boot allocations appear.  Do not invoke Binder PIP methods or
> `EnableSubWindow`.  The viable route requires an exact, boot-integrated
> PIP-enabled TVOS/Control/MStarSDK build and mmap regeneration, which would
> modify signed-system components and needs separate explicit approval.
> Details: `analysis/video_display/PIP.md`.

> **Dec 5, 2026 — custom VPU-to-GPU PIP is blocked at frame export, not
> GPU composition.** The DirectFB/EGL overlay is already viable, and the
> Mali build has EGLImage/native-buffer facilities, but mdmp's GStreamer
> pads emit only synthetic preroll/notification buffers. Decoded frames
> remain in MMPlayerService/VDEC; `dfbvideosink` cannot retrieve them because
> it is only a conventional GstBuffer-to-DirectFB copy sink. A no-switch,
> unpatched mdmptap control run was cleanly refused by MMPlayerService while
> HDMI3 stayed active. Next: recover the service/vdplayer presentation
> callback or supported VDEC/CMA frame API before creating `tools/pip/`.

> **Dec 5, 2026 — the MMPlayer "video data buffer" method is not a frame
> export API.** Its complete static route ends in
> `MMSDK_ES_GetDataBufferInfo(item, selector, &u32)` and returns only a
> scalar 32-bit value plus status over Binder transaction `0x18`. It provides
> no descriptor/FD/fence/release lifecycle suitable for EGL import. Selector
> semantics are not yet recovered and no live query has been issued. Do not
> map or dereference any hypothetical returned address; continue with the
> vdplayer presentation callback or a sanctioned VDEC allocator API.

> **Dec 5, 2026 — the service only consumes VDEC frame metadata.** Static
> tracing shows `vdplayer` calls `GetDecFrameInfo`/`GetDispFrameInfo` to
> update presentation-state fields, not to give clients a reusable frame.
> `libapiVDEC` does expose a separate V2 frame/capture/release API family;
> recover that documented-in-binary lifetime contract and create an
> independent, VDEC-owned decode instance before any new runtime test.

> **Dec 5, 2026 — VDEC V2 is the first viable managed-frame lead.** Its
> display-frame descriptor has an explicit release operation that verifies
> stream/index/identity, tracks refs, and frees through HVD/MVD/MJPEG. This
> is not permission to access service-owned frames. Next static work:
> recover the matching V2 acquisition path, descriptor layout, cache rules,
> and GPU import/copy route before any new runtime test.

> **Dec 5, 2026 — dfbplay WORKS end-to-end**: `tools/dfbplay/dfbplay`
> plays video into OUR DirectFB window rect on the HDMI3 display,
> hardware-decoded via playbin2/mdmp + tvos MMPlayerService, no chicken
> involvement. Key facts: (1) `MM_CreateMediaItem` is refused unless the
> system input source is STORAGE(34) — dfbplay saves the current source
> via TvManager (`setInputSource` is a STATIC method, first arg = source
> not `this`), switches to 34 before pipeline start, restores it on exit
> (incl. SIGINT/SIGTERM). (2) `dfbvideosink surface=` injection memcpy's
> raw frames only — DEAD END for YUV->RGB; the working path is
> `video-sink=fakesink` (DFBVID=fakesink) + mdmp `rect_x/y/width/height/
> rect_set/rect_video_mute=0` props so the SERVICE display plane draws
> at our coords while our DF window stays as overlay UI. (3) mdmp never
> posts a bus EOS — dfbplay detects end via playbin2 position/duration
> query (GST_FORMAT_TIME). File can live anywhere readable
> (`/home/media500/test.mp4`), USB stick not needed. Clean exit verified:
> "position -> EOS", `setInputSource(25)`, "good bye". Remaining: real
> overlay UI in the DF window, audio path (currently fakesink = silent),
> longer files / seek / loop. See findings.md.

> **Dec 4, 2026 — video-in-our-surface path found**: decode works via
> playbin2/mdmp when chicken's USB file selector is open (input source
> STORAGE). Image was invisible because playbin2 routes decoded frames
> to `dfbvideosink`, which creates its own window on video layer 2 —
> behind the chicken UI. KEY FINDING: `dfbvideosink` has a `surface`
> property (gpointer = IDirectFBSurface*) — inject OUR DF surface and
> the sink memcpy's frames into it => video appears exactly where OUR
> window is ("a la place de la mire"). Built `tools/dfbplay/` (caps ->
> DSPF map, layer-selectable DF window, surface injection). UNTESTED.
> See findings.md.

> **Dec 3, 2026 (night) — workspace reorganization**: full eMMC backup
> verified in `backup_02_12_2026/` (raw image == device size, 21
> per-partition extracts + boot0/boot1; RPMB not readable — secure
> auth). `tvtree/` = full filesystem tar over SSH (BusyBox tar has no
> --exclude: `tvctl.py gettree` now takes explicit paths). Old dumps
> (`analysis/backups`, `analysis/dump`) deleted — superseded. analysis/
> reorganized by topic (audio_play, video_decoding, video_display,
> input*, ssh, secureboot, env, stock, research); secrets in `secret/`;
> rootfs attempts in `rootfs-research/`; third-party build env in
> `buildenv/` (local only). Docs: DEADEND-MISTAKE.md added, all path
> references updated, publish allowlist/deny rules + layout tests
> (`tests/test_repo_layout.py`) cover the new tree. GitLab = everything,
> GitHub = own work only.
>
> **Dec 3, 2026 — SSH termios stack + envfix guardian**: ttylink v2 +
> termshim.so (LD_PRELOAD termios emulation, soft-float/glibc-2.18
> freestanding build) gives Ctrl+C/^U/^W/canonical editing over dropbear
> pipes; 300ms dumb-pipe fallback keeps TAB completion for static bash.
> phoneblock watchdog DROP-filter outbound TCP of stock services.
> envfix (`tools/envfix/`) guards `partial_partition=ON` in all 4
> U-Boot env copies inside MPOOL (live + BrickTerminator rescue pairs,
> crc32+0xFFFC each) — MBOOT can flip it OFF mid-boot → next cold boot
> "Panle is not ready"; FastLogo runs envfix + 60s watchdog. See
> findings.md.
>
> **Dec 2, 2026 — decode-path deep dive (all documented in
> `analysis/video_decoding/MEDIABROWSER.md` + `analysis/video_decoding/VIDEO.md`)**: mapped the full
> stock decode architecture via /proc/maps + core analysis. chicken =
> DMPlayerApp GUI owns DirectFB display + is a CLIENT of the mmplayer
> binder service; `tvos` (PID ~1332) hosts libmmplayerservice = the
> "mmplayer" service (RUNNING). ALL decode paths (mmbrowser dlopen,
> MMPlayer IPC, gst mdmp/mvds) funnel through libmdmpplayer →
> libmsrv_mmplayer_ipc → tvos service → vdplayer → VDEC_EX. gst crash
> root-caused with a custom no-handler runner (tools/gstprobe): NULL
> deref in libglib/libgobject at PLAYING because the mmplayer service
> version handshake returns -1 ("MStreamer: ffffffff") in a bare
> process — chicken's client registration/init is required. NO
> headless decode path exists. VDEC direct path remains the only route
> to true headless HW decode (blocked at kernel BS_BASE allocator +
> VPU FW). Options weighed: drive chicken, MMPlayer IPC client, VDEC
> kernel RE, or software decode → GOP display.
>
> **Dec 1, 2026 (night) — SDK gap-fill session**: video recon
> (`analysis/video_decoding/VIDEO.md`: gst `mdmp` reaches PLAYING on H.264 MP4 then
> dies at `MM_CreateMediaItem` — service-side client rejection,
> next = RE libmmplayerservice/libmdmpplayer); `sdk/template/` app
> skeleton validated end-to-end on TV; `scripts/build_oad.sh`
> builds p21 ext4 image; FAST UPDATE PATH validated — stock mounts
> p21 rw at `/OAD`, push deltas via tvctl, no reflash (sdk/03 §3.5);
> stereo MP3 verified on HW path (`/Customer/stereo_lr_test.mp3`);
> hardware recon: WiFi = USB RTL8761BU dongle (wlan0/ap0/p2p0,
> unconfigured), USB mass-storage /dev/sd*, NO watchdog, RAM 623MB.
> Boot incident: warm reboot → MBOOT loop, cold boot recovered;
> custom-rootfs SSH rejected keys — rootfs work paused by user.

> **Dec 1, 2026 — irserv IR proxy COMPLETE + interactive mire `dfb2i`**:
> remote fully hijacked via EVIOCGRAB + uinput "irserv-remote";
> tvos reads the proxy device, Netflix button toggles custom overlay
> with stock muted; ALL 49 buttons work incl. function keys via
> `mst_InputDevice` per-device keymap (`/Customer/irservkeymap` +
> bind-mounted `/Customer/directfbrc`). `dfb2i` = rainbow + FPS +
> resolution + center panel showing last key (icon+name) from
> `/tmp/irserv_key`. Verified orientation pitfalls documented in
> `analysis/input/IRSERV.md`. See findings.md.
>
> **Dec 2, 2026 — irserv JSON key bindings + full recovery**: irserv
> now reads `/Customer/irserv_keys.json` (`"keycode": "command"`,
> hot-reloaded on every bound-key press) — Netflix/YouTube/Browser/
> PrimeVideo (104/109/471/82) each toggle their own program with stock
> muted while any runs. Same day: full USB reflash wiped `customer`;
> entry point restored via `customer_live_mod_clean` + Dec-1 overlay,
> dropbear re-patched for `/tmp/b` bash (backup
> `analysis/backups/dropbear_patched_tmpb.bin`).
>
> **Dec 2, 2026 (late) — /Customer overflow crash → reflash + big
> storage**: a stray clair.mp3 filled the 143MB customer partition to
> 0 bytes → tvos sqlite abort + Chicken crash boot-loop; recovered by
> reflashing a rebuilt image (`customer_mods_v2_20261202.img`).
> Then moved all our stuff to loop-mounted ext4 images:
> `/cusdata/chiq.img` (1GB) → `/home` with `/home/chiq/` toolkit,
> `/OAD/chiq500.img` (500MB) → `/home/media500` (clair.mp3 lives
> there permanently). New FastLogo.sh mounts both at boot and prefers
> /home/chiq with per-file /Customer fallback. Kernel has NO
> RAID/device-mapper — loop+ext4 only. Details in findings.md.
>
> **Audio**: TV speaker playback VERIFIED via stock
> `gst-launch-0.10 audiotestsrc ! alsasink device=hw:0,0`
> (ALSA card0 = MStarMADNo00 / mad_pcm). Direct libasound from our
> binaries crashes in snd_pcm_open — see analysis/audio_play/AUDIO.md.
> **HW MP3 decode WORKS** (2026-12-01): `tools/audhw/audhw.c` drives
> the MAD DSP via the U-Boot melody path — real-time decode of full
> 5+ min tracks. Volume matches the TV setting via the stock chain
> (`u8Volume[tbl_SoundSetting.Volume]` → `MApi_AUDIO_SetAbsoluteVolume`
> on T3 paths 0x30-0x35); raw MMIO reg restore does NOT work.
> AGC must be disabled (`EnableAutoVolume(0)`). Remote vol keys write
> only paths 0x31/0x34 and use a possibly-stale service cache — first
> press after audhw start can jump to ~30-40% (see findings.md).
> **sdk/** = full appliance pipeline docs (UART→install→SSH→display→
> audio→IR→block-stock→crosscompile).

> Last updated: Nov 13, 2026 — **STOCK SSH NOW GIVES FULL BASH**:
> `ssh -i ~/.ssh/tv_chiq_key root@<DEVICE_IP>` lands on
> `root@tv:~#` with working backspace, TAB completion, history
> (2000 lines) and clean CRLF — no doubled chars, no staircase.
> Stack: stock dropbear (patched at offset 125637: `exec /bin/sh -i`
> → `exec /tmp/b  -i`) → `/Customer/sshd/ttylink` (our ttylink-ng,
> source `analysis/ssh/sshd/ttylink.c`) → static bash 5.3
> (`/Customer/sshd/bash.bin`, copied to `/tmp/b` by start.sh each
> boot — /tmp is tmpfs). ttylink-ng = dumb pipe bridge + ONLCR
> emulation (`\n`→`\r\n`); kernel has NO devpts so no real pty.
> bash rebuilt with a jobs.c patch (isatty(stderr) quiet path) —
> the "cannot set terminal process group"/"no job control"
> warnings are GONE; Ctrl-Z still unavailable (no ctty).
> .bashrc = Debian-style: LS_COLORS, coloured `root@tv` prompt,
> history+timestamps, ll/la/l + grep --color aliases, LESS=-R,
> TERM=xterm fallback (needed for readline arrows); ls/grep aliases
> use --color=always since stdout is a pipe (auto never fires).
> Root passwd shell MUST stay `/bin/sh` (getusershell whitelist →
> lockout otherwise). Non-interactive `ssh host 'cmd'` unchanged.
> `tvctl.py put <local> <remote>` added (streams via ssh cat> —
> no scp on TV).
> Cold-boot panel regression RESOLVED Nov 13: MPOOL dbtable was
> corrupted by repeated `dbtable 1` rebuilds → restored
> `analysis/backups/MPOOL_dump_nov8.bin` + `dbtable 1` at U-Boot
> prompt. If it recurs: flash MPOOL dump, then `dbtable 1`, reset.
> HDMI3 input path RESOLVED (Nov 13): menu "hdmi N" -> MAPI idx +
> physical port proven live via WebUI SetInputSource (TCP/3697,
> `scripts/webui_raw.py`) + dmesg `Hal_SC_mux_dispatch src_port` /
> `TMDS switch to port`. hdmi1/2/3 = MAPI 24/25/26 (SDK HDMI2/3/4!)
> -> DVI0/DVI1/DVI3 (80/81/83) -> RX ports 0/1/3. Jack "HDMI3" =
> MAPI_INPUT_SOURCE_HDMI4=26 on RX3. Menu labels are sequential,
> shifted +1 vs enum names. See analysis/video_decoding/HDMI3_RE.md + findings.md.
> WebUI control works LAN-side, no UART/reboot needed.
> h3probe VALIDATED (Nov 13): custom ARM binary switches HDMI source
> via UtopiaOpen(module 8) + UtopiaIoctl(23,{src,win}) — no stock
> services. Bare cmd-23 freezes picture (suspected tvos conflict);
> kprobe tracing recipe documented for capturing full switch seq.
> Next: test same path on custom rootfs (no tvos) for live HDMI3.
> Previous: Nov 12 — **CUSTOM ROOTFS BOOTS**: p21 (`/OAD`) mounts
> as `/` via `root=/dev/mmcblk0p21 rootfstype=ext4 rw` + `setenv bootargs`;
> custom `/init` runs, static IP `<DEVICE_IP>` comes up.
> **SSH WITH INTERACTIVE PROMPT WORKS** on the custom rootfs — same
> experience as stock: `ssh -i ~/.ssh/tv_chiq_key root@<DEVICE_IP>`
> gives echo + `#` prompt + `sh -i`. Root cause found: the stock
> dropbear binary is PATCHED to exec `/Customer/sshd/ttylink` which
> runs `. /etc/profile; export PS1='# '; exec /bin/sh -i` — a userspace
> TTY emulation over pipes (kernel has no pty support at all). Replicated
> on `/OAD`: `/OAD/Customer/sshd/ttylink` + `/OAD/etc/profile`.
> Earlier fixes: removed invalid `-E` flag, `chmod +x`, `chown root:root`
> on authorized_keys; passwd root shell must stay `/bin/sh` (script
> wrappers are rejected as invalid shell → lockout).
> Reboot fixed: use `reboot -f` (busybox `reboot` signals PID1 which is
> our script, not busybox init); `/OAD/init` traps INT/TERM/USR1/USR2/
> HUP/QUIT → `reboot -f`. tvtool `reboot` sends `reboot -f\n` (SSH/TCP)
> or `reset\n` (UART).
> One-click custom boot: `tvctl.py rootfsboot` / GUI "CUSTOM ROOTFS" =
> KL_pristine.bin + validated p21 bootargs preset.
> One-click mode switch: `tvctl.py gocustom` / GUI "GO CUSTOM" = reboot +
> catch U-Boot prompt (\r spam) + auto custom-rootfs boot (stock->custom).
> `tvctl.py gostock` / GUI "GO STOCK" = plain reboot -> MBOOT autoboot ->
> stock firmware (custom->stock).
> UART input does NOT reach the custom shell — diagnostics go to
> `/OAD/*.txt` files. Only `/KL_pristine.bin` is a proven kernel image;
> the `kernel_uimg*/kernel.img/boot_live.img` variants were deleted
> (they crash instantly). `tvctl.py bootoad [img] [bootargs...]` now
> takes optional bootargs. See UNBRICK.md "CUSTOM ROOTFS" sections.
> Previous: Nov 11 — TV recovered & nominal. All signed partitions
> restored to verified eMMC-dump content; DirectFB crash was caused by an
> incomplete manual U-Boot boot sequence (missing panel_pre_init/post_init),
> NOT by firmware corruption. Normal autoboot is healthy.
> ⚠️ WARM-REBOOT HAZARD: since the utpa2k PNL oops, every warm reboot
> (`reboot -f`, WDT) loops in MBOOT ("Panel init first!!") — only a COLD
> power-cycle + U-Boot `fullboot` recovers. Never warm-reboot; see
> UNBRICK.md Incident 3.
> Latest: custom-rootfs display bring-up reached the MStar GOP driver but a
> PNL ioctl (`MApi_PNL_GetMirrorStatus_U2`) caused a kernel oops in
> utpa2k → warm reboots looped in MBOOT ("Auth. CONFIG FAIL" + "Panel init
> first!!"). Stock recovered via U-Boot prompt + `fullboot` — NO partition
> was modified. Next display attempt: GOP/framebuffer paths only, NO PNL
> ioctls; cold power-cycle after any kernel oops. See UNBRICK.md Incident 3.
> Detailed docs: `analysis/MODS.md` (mods+access), `analysis/secureboot/unbrick/UNBRICK.md`
> (recovery journal), `analysis/video_display/tv_boot_report.html` (boot audit), `findings.md`
> (software audit), `analysis/research/session-usb-factory-2026-11-08.md` (USB/factory session).

> SSH lockout incident RESOLVED (Nov 30): after a reboot BOTH password
> and pubkey SSH failed — dropbear log `/tmp/db.log` showed
> `User 'root' has invalid shell, rejected`. Cause: root pw_shell in
> `/Customer/sshd/passwd` (= live `/etc/passwd` via bind-mount) had been
> set to `/Customer/sshd/bash` (a wrapper script) — accepted on the
> custom rootfs (has `/etc/shells`) but INVALID on stock (no
> `/etc/shells` at all → getusershell whitelist rejects it). Fix:
> pw_shell back to `/bin/sh` (documented-safe; the patched dropbear
> still lands sessions in bash via `/tmp/b`). NOTE: `sed -i` on
> `/Customer/sshd/passwd` does NOT update `/etc/passwd` (bind-mount
> pins the old inode) — must `umount /etc/passwd && mount --bind`
> again or reboot. Also: headless tvtool gained `tcpshell`/`tcrecv`/
> `tctail` ctl commands (open/read the TCP shell without GUI);
> `sendtcp` now sends `\n` (bindshell ignores `\r`) and GUI TCP commit
> translates CR→LF; conn_new_tcp keeps O_NONBLOCK (blocking fd hung
> the whole main loop in read()).
> Follow-up same night: after a COLD boot interactive SSH broke again
> with `/tmp/b: not found` — the patched dropbear execs `/tmp/b`
> (bash.bin copy on tmpfs) but start.sh's one-shot `cp` raced the
> /Customer mount (or /tmp setup) and silently failed (`2>/dev/null`).
> Fixed: start.sh now has an `ensure()` function (bind mounts +
> /tmp/b copy) retried every 10 s inside the existing watcher loop —
> self-heals /tmp wipes and late mounts. Deployed to
> /Customer/sshd/start.sh + synced analysis/oad_deploy copy.
> RULE: if interactive SSH says "/tmp/b: not found", just
> `cp -f /Customer/sshd/bash.bin /tmp/b` via non-interactive ssh.

## Current state

- **TV: boot OK**, UI loaded, audio/video active. Screen OK.
- Signed partitions (APP/MSLIB/CONFIG/cacert/KL/dtb/optee/armfw/MPOOL) =
  **eMMC-dump content** (fs-only writes at offset 0 — 64 KiB signed header
  layout verified). cusdata = factory (`dataIndex_73.ini` present).
- customer = `customer_live_mod_clean.img` + Dec-1 overlay (restored
  2026-12-02 after USB flash wiped it) → bindshell + FastLogo.sh + sshd +
  irserv + directfbrc + vendorblock + dfb2_60/dfb2i/evgrab/tvinput/tvfac/
  tvsnap/gstprobe. **dropbear MUST be the `/tmp/b`-patched build** —
  `analysis/backups/dropbear_patched_tmpb.bin` (re-flash to
  /Customer/dropbear after ANY customer restore, else sessions get
  busybox sh). sshd/passwd root shell must stay `/bin/sh`.
- WoL confirmed: magic packet wakes TV from standby (~15 s).
- IR hijack PROVEN: `EVIOCGRAB` on `/dev/input/event0` starves stock tvos
  (all UI input dead) until release — instant restore on exit.
  `tools/evgrab` (`/Customer/evgrab`) dumps raw events; full 49-button
  remote mapped in `analysis/input/ir_keymap.md` — **POWER included and
  bindable**.
- **irserv WORKS end-to-end (Dec 1, JSON-driven since Dec 2)**:
  `/Customer/irserv` grabs event0, proxies everything through uinput
  "irserv-remote" (event1) which tvos reads; keycodes listed in
  `/Customer/irserv_keys.json` toggle their bound program (currently
  all four app buttons → `/Customer/dfb2i`) and mute stock while any
  runs. File hot-reloads on each bound-key press; per-key children
  logged to `/tmp/irserv_<code>.log`. Function keys fixed via
  `mst_InputDevice[irserv-remote]`
  keymap binding in a bind-mounted `/Customer/directfbrc` — all 49
  buttons verified on cold boot. Full doc: `analysis/input/IRSERV.md`,
  details in findings.md. Escape: `killall irserv; touch /tmp/irserv.off`.

## Access

| Access | Detail | State |
|---|---|---|
| UART | `/dev/ttyUSB1` 115200 (re-enumerated), prompt `<< MStar >>#` | OK — via `tvtool --headless` + `tvctl.py` |

### tvtool — unified console (GUI + CLI)

- **GUI**: `tools/tvtool/tvtool` — **Console** tab with sub-tabs
  UART / SSH / Shell TCP + U-Boot flash controls at the bottom (draggable splitter),
  then WebUI (:3697) and Presets (with live console). Icons + tooltips +
  confirmations on destructive actions. The CLI socket `/tmp/tvtool.sock`
  is also active in GUI mode. UI is 100% English (`LC_MESSAGES=C` forces
  English GTK stock texts). `--tab=uart|ssh|shell|webui|presets` opens
  directly on a tab (useful for screenshots/automation).
  Extras: `Dump RX` button exports the 1MB UART RX buffer to a file,
  Shell tab has an `auto-reconnect` checkbox (retry every 10s on drop),
  TCP connect is non-blocking (3s timeout), shortcuts Ctrl+1/2/3 switch
  top tabs and Ctrl+Shift+1/2/3 switch Console sub-tabs.
- **Headless** (screen/tmux, driven by CLI):
  ```bash
  screen -dmS tvuart bash -c 'cd tools/tvtool && ./tvtool --headless --dev /dev/ttyUSB1'
  # udev rule 99-tv-uart.rules -> no sudo needed
  tools/tvtool/tvctl.py ping|status|seq|dif|send "cmd"|tcpshell [host] [port]|sendtcp "cmd"|tcrecv|tctail [n]|raw|recv|tail [n]|dump <path>|expect|patch|spam|flash|reboot|qseq|fullboot|bootoad|rootfsboot|gocustom|gostock
  ```
- `patch` = runtime auth bypass (Secure_doAuthentication → return 0, `mw.l` in DRAM — see findings.md "EXPLOIT").
  `autopatch on` (ctl) / `auto on prompt` checkbox = PC-side persistence: the
  patch is queued automatically once per boot when `<< MStar >>#` is captured.
- `spam on` = `\r` every 30ms to catch the U-Boot prompt; auto-stops on prompt. GUI has an "auto on boot" checkbox (off by default) gating the re-arm.
- `dbtable 1` = cold-boot screen fix (rebuilds MBOOT panel table).
- Flash: PREP CHUNKS → `sudo cp /tmp/chiq_tftp/* /srv/tftp/` → FLASH; presets customer/cusdata/MPOOL/pkg→oad + browse; diff-flash CRC32 per extent; PATCH AUTH.
| bindshell :2323 | via customer FastLogo.sh | **OK** — `nc <DEVICE_IP> 2323` or `tools/tvsh` |
| sshd :22 | dropbear, key `/Customer/dropbear_ed25519_host_key` | **OK** — creds in `.env` |
| WebUI :3697, DIAL :56789/56790, HbbTV :7681 | native | OK |
| WoL | magic packet → MAC <MAC_ADDRESS> | **OK** — wakes from standby ~15 s |

## Local backups (gitignored)

- `analysis/backups/cusdata_factory.img` — proven cusdata (1.36GB, dataIndex_73)
- `analysis/backups/cusdata_mod.img` — cusdata + mods (1.36GB)
- `analysis/backups/customer_mod.img` — customer + mods SSH/apps/sinkhole (150MB)
- `analysis/backups/MPOOL_orig.bin` — healthy secure storage (CRC32 39F3FB4A)
- `analysis/dump/mmcblk0.bin` — full eMMC dump 8-Nov (healthy state)
- `analysis/official-u43h7l/` — packages + extracted images
- `secret/keys/` — signature blobs + `chiqkeys.txt`

## Customer mods — DONE (Nov 11)

`customer_live_mod_clean.img` flashed (5×32MB chunks via tvtool engine):
bindshell :2323 + dropbear :22 + FastLogo.sh + tvremote/tvws/tvinput/tvfac/
tvsnap binaries present. `tvws`/`tvremote`/`tvinput`/`tvfac`/`tvsnap` are on
disk but NOT auto-started — launch manually via bindshell when needed
(e.g. `/Customer/tvws &`, `/Customer/tvremote &`).

## Absolute rules

- **NEVER write** to signed partitions: APP, MSLIB, KL, RFS, CONFIG,
  cacert, armfw, MBOOT → breaks auth → bootloop.
- `store_secure_info` ≠ re-signing: writes secure-info into MPOOL from a
  valid signature blob. Official use = small blobs from the package (~header).
- After official update: re-flash factory cusdata + re-apply customer.
- U-Boot: offset=`mmc write.p` in **hex sectors**, size in **hex bytes**.

## Remaining goals

- [x] Restore customer mods (SSH/bindshell/tvremote/app.cfg/sinkhole) — flashed Nov 11
- [ ] Netflix: remove promo row via APPCACHE (`tile-catalog`) — never signed APP
- [ ] Inject touches on `:5555` via APM_Join + event 516o
- [x] Screen screenshots — `/dev/mem` XC_MAIN_FB 0x38F82000 via `tools/tvsnap` (PPM); framebuffer WRITE = overlay path (see findings.md "Custom-apps feasibility")
- [ ] Custom apps: Doom port (FB/directFB), DirectFB overlay window — feasibility confirmed Nov 11
- [x] KL partition DECRYPTED — analysis/secureboot/partitions/KL_decrypted.bin
      (0x8D8C98 B, Linux-4.9.44+ kernel image). Recovered from DRAM at
      0x37100000 (LX_MEM2 reserved region) via /dev/mem after `readKL KL`
      at U-Boot. Method + stub details in findings.md session 6.
- [ ] TEE/RPMB: key extraction = hardware/lab (not feasible remotely)

## Backups & remotes (2026-11-10 migration)

- `origin` = GitLab `http://<DEVICE_IP>:8080/wozt/chiq_reverse` (private, main)
- `github` = `git@github.com:wozt/chiq_reverse.git` (private mirror)
- Local mirror: `~/chiq_backup_2026-11-10/chiq_reverse.git`
- Data archives (~17 GB ignored data → ~2.4 GB): `~/chiq_backup_2026-11-10/*.tar.zst`
  + `SHA256SUMS`; same archives pushed to GitLab `wozt/chiq_reverse-data`
  (private). `SENSITIVE-local-only.tar.zst` (.env, secrets.py) stays local only.
- [x] Screen overlay — PROVEN: tools/dfbtest/dfbtest2.c draws translucent
      DirectFB window over live UI (see findings.md "DirectFB overlay")
- [x] GPU overlay — WORKING at 60 fps: tools/dfbtest/dfbegl2.c Mali-470
      GLES2 rainbow mire + GLSL FPS counter, VISIBLE on DLID 1 at
      ~60 fps (below chicken menu overlay). DLID_PRIMARY stays ~30 fps
      (OSD composite cap; OSDC runs 30 Hz on 4K output by design).
      Deployed at /Customer/dfb2_60 — run: `dfb2_60 SECONDS 0 1`.
      Earlier "invisible" tests = zero-size glViewport bug; shader
      needed cosine palette + no u_res (see findings.md sessions 3-4).
      DLID1 = 1280x720 @ ~60 fps VISIBLE, reproducible (dfb2_60 ... 1).
      DLID0 = 1920x1080 @ ~30 fps (dfb2_60 ... 0).
      Earlier DLID1 "frozen" results = broken gcc-direct build, NOT the
      layer. CRITICAL: binaries MUST be built with
      tools/dfbtest/build_sf.sh (soft-float) — plain arm-linux-gnueabihf-gcc
      produces frozen-scanout binaries (see findings.md session 5).
      /Customer/dfb2_60 = current good build (sf recipe).
- [x] Vendor/app traffic block — /Customer/vendorblock.sh (hosts 0.0.0.0
      + iptables OUTPUT drops), hooked in FastLogo.sh at boot; pre-existing
      debloat hosts already covered netflix/amazon/youtube/google.
- [x] tvtool Presets: mire L0/L1 + mire stop buttons (send to :2323 shell).

## Boot-state machine validated end-to-end (2026-11-12)

- `tvctl.py gocustom` : stock -> reboot -> U-Boot prompt (spam \r) ->
  auto `rootfsboot` (KL_pristine.bin + p21 bootargs). VALIDATED twice:
  `root=/dev/mmcblk0p21`, ext4 **rw**, uid=0, dropbear SSH on .154.
- `tvctl.py gostock` : custom -> reboot -> U-Boot prompt -> auto
  `fullboot` seq (panel_pre_init..bootKL). VALIDATED: back on
  `root=/dev/mmcblk0p12` squashfs ro, stock userspace up.
- `gostock` used to be a plain reboot and stalled in the MBOOT panel
  loop; it now arms the same prompt-catch + fullboot path as `gocustom`.
- Prompt detection tightened: was `"MStar"` (fires early on MBOOT text,
  consumed the armed flag -> seq sent commands into the void). Now
  requires `">>#"` / `"MStar >>#"` = the real `<< MStar >>#` prompt.
- `restartgui` respawn now retries up to 15 s and forces
  `DISPLAY=${DISPLAY:-:0}` — validated: old GUI exits, lock released,
  new GUI comes up and `tvctl ping/status/uart` work.
- Remaining known hazard: warm reboots can still loop in MBOOT
  ("Panel init first!!") — `g_mboot_loop>=3` makes gocustom/gostock
  refuse and demand a cold power-cycle. CH340 USB dropouts are hardware;
  tvtool auto-reconnects, manual replug only if it stays gone.

## Cold-boot regression — RESOLVED (2026-11-13)

- Root cause: **MPOOL dbtable corruption**, NOT cusdata panel ini,
  env, dtb or MBOOT. Repeated `dbtable 1` rebuilds during the HDMI3
  session left a truncated/inconsistent panel table (1323 B diff vs
  the Nov-8 dump: timing record @0xec00, count 0x34→0x14, checksums).
  MBOOT reads that table for boot-logo panel init → "Panle is not
  ready" on cold boot only.
- Fix (validated, cold boot fully repaired): flash
  `analysis/backups/MPOOL_dump_nov8.bin` to MPOOL, run `dbtable 1`
  at the real U-Boot prompt (regenerates the table from the CURRENT
  cusdata panel ini — required or the picture is superimposed),
  `reset`.
- If it recurs: same procedure — MPOOL restore + `dbtable 1`.
  `dbtable 1` alone does NOT fix a corrupted table structure.
