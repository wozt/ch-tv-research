# PIP / dual-display paths on MSD6886 (m7322 "monaco")

Research log for displaying a hardware-decoded video in a sub-window
while HDMI3 stays on the main window. See also
`analysis/video_decoding/VIDEO.md`.

## TL;DR (current state)

- Firmware is built **PIP_ENABLE=0, TRAVELING_ENABLE=1** — the PIP/POP
  policy layer is compiled out of `libmsrv_control.so`; the XC scaler
  hardware and `libapiXC.so` sub-window API are intact but unreachable
  in practice (see below).
- The XC kernel module is **exclusive**: `UtopiaOpen("XC")` fails with
  "UtopiaOpen XC failed" from any second process — only tvos holds the
  instance. Direct XC control from our process is dead while tvos runs.
- `E_MMAP_ID_XC_SUB_FB` is **not allocated** in `mmap.ini` — the sub
  window has no dedicated framebuffer in this build.
- **BREAKTHROUGH (partial)**: decoded video frames DO reach our process —
  `appsink` plugged into playbin2 receives real I420 buffers
  (640x360, fcc `I420`) produced by the VPU through mdmp. If we can keep
  the decode alive while the system source stays on HDMI3, we can render
  those frames ourselves (DF surface / GOP) — no XC sub-window needed.

## PIP_ENABLE investigation (compile-time, not runtime)

- `PIP_ENABLE` comes from `default_config.mk` in the MStar SDK
  (`-DPIP_ENABLE=1` at build time). There is **no runtime flag**: no env
  var, no config file read at boot, no DB setting consumed by the
  deployed libs.
- Verified on-device: `libmsrv_control.so` exports Traveling-mode
  symbols (`InitTravelingMode`, `StartTravelingMode`, ...) but **no**
  `EnablePopMM`/`EnablePopTV`/`SetPIPSubInputSource`/`setPipMode`
  symbols and no POP strings — PIP/POP code was `#if`'d out.
- `libMStarSDK.so` DOES contain mapi_video PIP code
  (`SetPipMode`, `IsPipMode`, `SetPipMainSubInputSourceType`,
  `Get_mapi_submvop`, DualView strings) — the low-level SDK layer kept
  it, but nothing calls `XC_SUB_FB` allocation or `EnableSubWindow`
  (only `Is_SubWindowEanble` queries).
- `libpipmanager.so`/`libpipmanagerservice.so` exist in tvos with a
  Binder API (`enablePipMm`, `enablePopMm`, `enablePopTv`, traveling),
  chicken has the client — but the service-side implementations are
  gated by the same compile-time flag, so the calls are no-ops/absent.
- Traveling mode is a **capture-to-memory** engine (frames -> JPEG
  previews for the file browser), not a display path; its sub-window
  branch is also `#if(PIP_ENABLE)`.

Conclusion: enabling native PIP would require rebuilding
`libmsrv_control.so`/tvos from the graciezhou SDK tree with
`PIP_ENABLE=1` — a persistent, risky modification. Parked.

## XC hardware layer (libapiXC.so)

- Full sub-window API exported: `MApi_XC_EnableSubWindow`,
  `DisableSubWindow`, `SetInputSource(src, SCALER_WIN)`,
  `EnableWindow`, `Is_SubWindowEanble`, `SkipSWReset`, `GetChipCaps`,
  plus `MApi_XC_EX_*` multi-device variants (`E_XC_EX_DEVICE0/1`,
  `E_XC_SUPPORT_DEVICE1` cap 0x40 exists).
- `INPUT_SOURCE_TYPE_t`: HDMI3=25, STORAGE=34, STORAGE2=38, DTV2=37,
  SCALER_OP=40; `E_MUX_INPUTPORT`: INPUT_PORT_MVOP=100/101/102;
  `E_DEST_TYPE`: OUTPUT_SCALER_SUB_WINDOW=10.
- **BLOCKER**: every entry point requires a per-process instance
  (`MApi_XC_Init` / `MApi_XC_EX_Init` -> `UtopiaOpen`). On the TV,
  `UtopiaOpen XC failed` — the kernel XC module grants a single
  exclusive client (tvos). `pipprobe xcinit` confirmed: init impossible
  from our process.
- SDK reference (`mapi_video.cpp` in
  `analysis/sdk/graciezhou-test/.../MStarSDK/src/video/`):
  `EnablePopMM(main,...)` = `EnablePopTV(main, STORAGE, ...)` — the
  exact target architecture (main=HDMI3, sub=STORAGE decode) exists in
  source but is compiled out.

## VDEC frames via GStreamer appsink — current lead

- `libgstapp-0.10.so.0.24.0` exports `gst_app_sink_pull_buffer`;
  `libgstapp.so` plugin registers `appsink`/`appsrc`.
- `tools/pipprobe/mdmptap.c`: playbin2 with `video-sink=appsink`,
  audio=fakesink, mdmp `media-type-hint=2`. Result: **appsink receives
  real decoded I420 buffers** (caps `640x360 fcc=I420`) — the VPU
  decode output is accessible in-process.
- GstBuffer layout is nonstandard (MStar gst build); header words show a
  per-buffer pointer (~0xb1f0xxxx) — exact data/size offsets TBD.
- Caveat: mdmp may not stream ALL frames through gst (service display
  path may consume the rest). Only ~2 buffers seen in the first probe —
  needs verification whether the full stream flows or just preroll.
- KEY OPEN EXPERIMENT: does decode continue if we switch the input
  source back to HDMI3 mid-playback (`MIDRESTORE` env in mdmptap)?
  If buffers keep arriving, we have everything needed: VPU decode +
  frames in our process + HDMI3 untouched on the main window.

## Files

- `tools/pipprobe/pipprobe.c` — XC API probe (dlopen libapiXC/libapiGOP,
  modes: exinfo / xcinit). Result: UtopiaOpen exclusive -> dead end.
- `tools/pipprobe/mdmptap.c` — playbin2+appsink frame tap (Alt B probe).
- `tools/pipprobe/gstpads.c` — pad template dumper (unbuilt, no gst
  headers; externs approach used instead).

## STORAGE-lock bypass via runtime RAM patch (WORKS for decode)

`_PT_Display_InitializeDisplayPath` in `libmmsdk_porting.so` (runs inside
tvos) checks `MSrv_Control::GetCurrentInputSource()` and requires
STORAGE(34) or RVU(41), else returns 0 -> `MM_CreateMediaItem` fails.

Disassembly (vaddr == runtime addr, lib is prelinked at 0x460e0000):

```
460ed070  GetInstance()
460ed07c  vtable[0x74]()          ; GetCurrentInputSource
460ed080  cmp r0, #34 ; beq OK
460ed098  cmp r0, #41 ; beq OK
460ed0a0  -> return 0
460ed0b8  OK: Get_mapi_video(34) + display init calls
```

Patch applied with `tools/mempatch` (pwrite /proc/<tvos_pid>/mem, NO
ptrace attach -> tvos keeps running; RAM-only, gone on reboot):

- addr `0x460ecfb0` (function entry) <- `01 00 a0 e3 1e ff 2f e1`
  = `mov r0,#1 ; bx lr`  => InitializeDisplayPath becomes no-op success.

RESULT (mdmptap NOSWITCH=1, source stays HDMI3=25):
- `MM_CreateMediaItem` SUCCEEDED, playback ran full 10 s, AUDIO played.
- appsink still only got 2 preroll buffers -> mdmp does NOT stream the
  decoded frames through gst pads; real frames stay in VDEC FB -> XC.
- Screen went black (no display path) and tvos later crashed on a
  source switch (assert GetMSrvVga) -> cold boot needed.

LESSON: skipping display init entirely is too blunt — teardown/state
becomes inconsistent. Next variant: bypass ONLY the source check (patch
`beq`->`b` at 0x460ed084) so display init still runs for STORAGE, OR
find where decoded frames can be grabbed (VDEC FB phys addrs are in
mmap.ini; mdmp pads may expose them differently).

## VDEC framebuffer direct read — attempt + blocker

Goal: read decoded frames straight from `E_MMAP_ID_VDEC_FRAMEBUFFER`
(PA 0x09C00000, len 0xAC00000 = 172MB, MIU0 UNCACHE) — the buffer is
hardware-only (VDEC writes, XC reads; NOT mapped in tvos/chicken/mdmptap
userspace maps; only 4 small /dev/miomap control regions are mapped).

- `/dev/mem` refuses the region ("Bad address" — STRICT_DEVMEM, it's
  carved RAM). Device regions (Mali regs) DO read fine.
- `/dev/miomap` is world-rw but its mmap offset is an allocated handle,
  not a PA: blind `mmap(off=0x14000000)` => kernel panic (see
  DEADEND-MISTAKE.md). The correct path is the miomap ioctl protocol
  (liblinux.so / MsOS_Mapping_SharedMem uses ioctl 0x5302/0x5308 for a
  different shared-mem mechanism; the mmap.ini regions are mapped by the
  kernel at boot and handed out via miomap alloc ioctls — RE needed).
- appsink only ever receives ~2 preroll buffers (mdmp
  `show-preroll-frame`); real frames never enter gst.

## fdsink attempt = tvos crash + panel loop (2026-12-05)

`mdmptap` with `FDSINK=/path` (fdsink video-sink): `MM_CreateMediaItem`
got further than before but tvos crashed mid-run; next cold boot hit
the MBOOT panel-init loop (restore needed). fdsink received 0 bytes —
mdmp does not stream decoded frames to arbitrary sinks. DEAD END:
see DEADEND-MISTAKE.md. Known-good sinks: dfbvideosink (real frames,
chroma/format issue -> green), appsink (2 preroll buffers only).

## NOSWITCH service-display incident (2026-12-26)

A controlled `dfbplay` test with `DFBVID=fakesink`, `NOSWITCH=1`, and the
source-gate-only patch at `0x460ed084` did create playback while the logical
input source remained HDMI3. The video appeared in the requested small corner
rectangle, but the rest of the screen was still black. This proves that the
black background is not caused by `setInputSource(34)` alone: the MM service
display-path initialization itself takes over or replaces the main video
window.

The run never reached normal playback events (`Item` stayed `0`, no
`MDMP_Play OK` / decode-first-frame sequence in the client log), the process
did not exit at EOS, and after termination the TV rebooted. `tvos` and
`chicken` came back normally, but this variant is unsafe and must not be
tested again in its current form.

Conclusion: true PiP cannot be achieved by merely bypassing the STORAGE input
check. The service display path must be decoupled from the main-window/video
path, or hardware decode must be obtained without activating that service
display plane. Future experiments first require a complete offline state model
of display initialization, ownership, mute, and teardown.

## tvos RAM patch set — current best (2026-12-05)

All patches are 4-byte writes to `/proc/<tvos_pid>/mem` (no ptrace),
RAM-only, gone on reboot. `tools/dfbplay` now applies+restores them
automatically (env `NOPATCH=1` disables):

| addr | orig | patch | role |
|---|---|---|---|
| 0x460ed084 (libmmsdk_porting) | `0b00000a` beq | `0b0000ea` b | bypass STORAGE/RVU gate in `_PT_Display_InitializeDisplayPath` |
| 0x4318375c (libMStarSDK) | `58ffff0a` beq | `58ffffea` b | bypass "Main window re-initialized" assert -> force fresh-init path |

Notes:
- Without patch 2, the SECOND media item crashes tvos (assert at
  mapi_video_base.cpp:3102 -> abort). With it, playback survives but the
  forced re-init can make the service display path take over the main
  window (pink/stretched video + HDMI3 glitches) and teardown leaves a
  black screen; bouncing the input source then crashes tvos
  (GetMSrvVga assert) — NEVER bounce source while patched.
- Skipping the two vtable init calls entirely (patch at 0x460ed104 ->
  `b 0x460ed130`) makes CreateMediaItem succeed but NO frames reach the
  gst sink (decoder runs, audio plays, video starves) — display init is
  required for the frame-done pipeline.
- enDstWin=SUB_WINDOW (patch `mov r2,#0`->`#1` at 0x460ed108):
  KERNEL PANIC — sub-window scaler resources were never allocated
  (PIP_ENABLE=0, no XC_SUB_FB). Dead end, documented in
  DEADEND-MISTAKE.md.
- dfbplay also prints the ACTUAL DF surface pixel format via
  IDirectFBSurface::GetPixelFormat (vtable void** index 8) — needed to
  fix the green/pink chroma issue in dfbvideosink rendering.

## Native PIP re-integration audit (2026-12-05)

This is a static audit plus read-only inspection of the running stock TV.
It does **not** make the SUB window safe to activate.  No PIP Binder call,
XC call, memory allocation, TVOS patch, or partition write was performed.

### What `PIP_ENABLE=1` actually changes

The reference `mapi_video.cpp` initialises XC from `E_MMAP_ID_XC_MAIN_FB`.
With `PIP_ENABLE=1`, it additionally obtains `E_MMAP_ID_XC_SUB_FB` and
`E_MMAP_ID_XC_SUB_FRCM_FB`, passes their physical address and size in the
XC init structure, advertises `bpip` to the video customer layer, and only
then marks the SUB path usable if `MApi_XC_GetInfo()->u8MaxWindowNum >= 2`.
Startup blackens and disables both windows before normal source routing.

The `MSrv_Control_common` PIP path is a lifecycle, not a single XC call:

1. Validate the main/sub pair against `SystemInfo` policy and reject 3D or
   unsupported 4K cases.
2. Set PIP mode and record the two input-source types in `mapi_video`.
3. Disable conflicting DMS/PQ state, configure the PIP rectangle, then
   route MAIN and SUB through the normal `SetInputSource(..., SCALER_WIN)`
   path.
4. On disable, route SUB to NONE, restore MAIN/PQ/DMS/audio state and clear
   the sub rectangle.

For `EnablePipMM`, the SDK selects `STORAGE` as the SUB source.  The
reference memory-map table also contains `E_MMAP_ID_VDEC_SUB_FRAMEBUFFER`
and `E_MMAP_ID_VDEC_SUB_BITSTREAM`: a complete PIP build therefore reserves
both scaler and second-decode resources at boot.

### Stock-TV evidence

Read-only inspection of the active `/config/mmap.ini` found:

| Region | Address | Size | State |
|---|---:|---:|---|
| `E_MMAP_ID_VDEC_BITSTREAM` | `0x08c00000` | `0x01000000` | allocated |
| `E_MMAP_ID_VDEC_FRAMEBUFFER` | `0x09c00000` | `0x0ac00000` | allocated |
| `E_MMAP_ID_XC_MAIN_FB` | `0x38f82000` | `0x05800000` | allocated |
| `E_MMAP_ID_XC_SUB_FB` | — | — | **absent** |
| `E_MMAP_ID_VDEC_SUB_*` | — | — | **absent** |

The running `tvos` process maps `libMStarSDK.so`, `libmsrv_control.so`,
`libpipmanager.so`, and `libpipmanagerservice.so`.  The hardware API is
therefore already owned by TVOS; a second-process `MApi_XC_Init` has already
been shown to fail its exclusive Utopia open.  The current libraries export
the PipManager Binder client/service ABI and the low-level XC SUB APIs, but
the deployed `libmsrv_control.so` lacks exported `EnablePip*`, `EnablePop*`,
`DisablePip`, and `SetPipSubwindow` control methods.  Thus an available
Binder method name is not evidence that the required Control lifecycle is
compiled into this firmware.

### Strategy decision

- **Reuse Binder service:** not safe to test.  It cannot establish the
  missing boot-time memory reservations, and its exact implementation must
  first be recovered statically.  Calling it could reach the known-fatal SUB
  initialisation path.
- **Independent native helper:** blocked.  XC is exclusive to TVOS and the
  helper cannot supply the physical buffers that `MApi_XC_Init` consumes.
- **Rebuild the PIP stack:** the only technically coherent route.  It needs
  an exact-version build of TVOS/Control/MStarSDK plus generated mmap data
  reserving non-overlapping XC SUB and VDEC SUB buffers.  This changes
  boot-time, signed-system components and is outside the authorised write
  scope until a recoverable image and explicit approval exist.

`tools/pip/` now exists only as an independent, fail-closed overlay and
renderer boundary. It neither calls `EnableSubWindow` nor initialises XC, so
it does not alter this native-PIP conclusion.

## mmap.ini ownership and boot-time reservation (2026-12-05)

The terms "parse mmap.ini" and "reserve a media buffer" refer to separate
stages.  They must not be conflated when assessing a possible PIP overlay.

1. **MBoot is the boot-time layout authority.** In the MStar MBoot source,
   `MstarApp/src/MsMmap.c::LoadMMAP()` mounts `CONFIG` and reads
   `mmap.ini`; `_get_mmap()` reads each `E_*_ADR` / `E_*_LEN` pair.
   `MsEnvironment.c::syncMmap2bootargs()` derives `LX_MEM`, `LX_MEM2`, and
   related boot arguments from that layout.  The active unit booted with
   `LX_MEM=0x5400000` and `LX_MEM2=0x37100000,0x21e00000`.
2. **The Linux kernel consumes the boot topology, not mmap.ini text.** It
   exposes `LX_MEM_setup` and `LX_MEM2_setup`, along with MStar SYS,
   MIOMAP, MPOOL, XC, and VDEC support.  These components govern media
   mappings and buffer ownership after boot.
3. **TVOS makes an independent metadata lookup.** `/config/libMMAPInfo.so`
   contains `MMAPInfo::Init`, `MMAPFileParser`, and `get_mmap`; MMSDK's
   `PT_MMAP_Initialize` has the same role.  This gives TVOS static physical
   addresses to put in XC/VDEC initialisation structures.  It does not
   reserve pages, allocate a carve-out, or alter the kernel map.

MBoot is itself MStar/U-Boot-derived, so its source labels and logging use
`UBOOT_*`; this does not make ordinary U-Boot environment handling a
separate post-boot reservation mechanism.

### Consequence for XC SUB and secondary VDEC

The stock map has neither `XC_SUB_FB` nor VDEC SUB entries.  A PIP image
needs those fixed regions before its PIP-enabled TVOS startup passes them
to `MApi_XC_Init`, plus the normal second-stream/Control lifecycle.

The primary VDEC ranges are outside the Linux System-RAM banks.  By
contrast, `XC_MAIN_FB` (`0x38f82000`, length `0x05800000`) lies within the
visible `LX_MEM2` System-RAM bank, and `/proc/iomem` does not identify a
separate XC reservation.  It is therefore not evidence of spare RAM: it is
an already-used, vendor-managed fixed media range whose exact ownership is
not safely reproducible from userspace.

A temporary config or library overlay can only change a userspace lookup.
It cannot create the missing boot layout, claim pages from the kernel,
establish VDEC CMA/allocator metadata, reinitialise TVOS's singleton XC
instance, or enable code compiled out by `PIP_ENABLE=0`.  An invented SUB
address could make XC/VDEC DMA overwrite Linux or existing media memory.
It is consequently neither sufficient nor safe for native PIP; no overlay
or activation test is authorised.

## Custom VPU-to-GPU PIP status (2026-12-05)

The replacement architecture deliberately avoids XC SUB and keeps HDMI as
the primary source. Its immediate blocker is frame extraction, not GLES2
composition: the DirectFB/EGL overlay has already been validated.

`mdmp` does not provide the required continuous image stream. Ghidra
analysis shows that its GStreamer source-pad code manufactures capped
`GstBuffer` notifications; decoded frames remain owned by the
MMPlayerService/VDEC presentation path. `appsink` therefore obtains only
the short preroll/notification output. `dfbvideosink` has no hidden VPU
transport: it consumes ordinary buffers and copies them into a DirectFB
surface. It cannot be used as a frame-export adaptor.

The Mali-470 driver supports EGLImage-related extensions and a private
MStar native-buffer extension, but no VDEC-compatible native-buffer handle
has been obtained. Do not create `tools/pip/` until a continuous,
documented frame producer with lifetime/release semantics exists. The next
safe work item is static recovery of the MMPlayerService/vdplayer
frame-presentation callback or the sanctioned VDEC/CMA frame API; neither
requires touching MBoot, mmap.ini, XC SUB, or raw physical mappings.

The candidate MMPlayer method named `MM_GetVideoDataBufferInfo` does not
change that conclusion. Its Binder transaction returns one 32-bit value plus
a status code, after forwarding `(item, selector, out-u32)` to
`MMSDK_ES_GetDataBufferInfo`. There is no native buffer, DMA-BUF fd,
EGLImage, fence, or release callback in the reply ABI. It can only become a
diagnostic aid after its selectors are understood; it is not a GPU-import
interface and must not be used to guess a physical mapping.

`vdplayer` itself confirms the distinction: it asks VDEC for decoded and
display frame information, then copies a small set of fields into service
state for the presentation state machine. That code does not export a frame
object to its caller. The potential independent route remains the direct
VDEC V2 API family, which includes explicit frame-release and capture/
display operations; its allocation and lifetime contract must be recovered
before any implementation or hardware test.

Static work in `libapiVDEC.so` now confirms an enforced V2 lifetime:
`ReleaseFrame` verifies stream, buffer index, and frame identity, maintains
reference counts, then dispatches the matching HVD/MVD/MJPEG free operation.
This is a viable independent-producer lead, but it does not authorise
borrowing service frames or mapping descriptor values. Recover V2 acquisition,
descriptor layout, cache rules, and a GPU import/copy mechanism before any
implementation or hardware test.

## 2026-12-05 — independent VDEC/GPU boundary refined

The custom path remains HDMI3 on the primary plane plus a DirectFB/EGL GPU
overlay. It must not enable an XC secondary plane and must not consume any
MMPlayerService allocation.

The VDEC V2 display descriptor carries lifecycle data in a packed wire form,
including firmware private data and a queue index. Those values must survive
from acquisition through EGL rendering and are required for the decoder's
matching release call. They are not a Mali native-buffer descriptor and must
not be treated as a physical-memory import recipe.

`EGL_MST_image_native_buffer` is present in `libMali.so`, but its input is a
separate versioned descriptor with a private format table and backing-memory
fields. The driver has a physical-memory import branch and a Mali/UMP-handle
branch; neither accepts VDEC luma/chroma addresses alone. Consequently the
zero-copy decision is deferred until the standalone VDEC allocator can supply
an owned allocation, plane geometry, cache/sync rules, and safe lifetime.
The only acceptable fallback is a controlled copy through an allocator-supplied
CPU mapping into GLES2 textures. There is no safe direct PA mapping fallback.

## 2026-12-05 — CMA investigation gates the custom VDEC producer

The CMA study recovered the `/dev/cmapool` ioctl envelopes and the library's
pool-map teardown sequence, but not a legal pool ID, returned-address
semantics, cache hand-off, or the stock driver's allocation policy. The
constructor's VDEC module uses a separate HVD/MVD dynamic-CMA callback path;
its main/backward selectors are not user-visible CMA pool identifiers.

Consequently, neither zero-copy EGL import nor a CPU YUV copy can start yet:
both require a standalone VDEC allocation whose ownership, CPU mapping, cache
state, and VPU release are demonstrated. The offline `cma_contract` checker
documents only the recovered binary ABI and has no hardware path. HDMI3, XC,
MMPlayerService buffers, and physical address mappings remain untouched.

## 2026-12-06 — application-level overlay boundary added without native PIP

`tools/pip/` now separates the safe overlay/application work from the blocked
decoder work. Its optional `--overlay-test` creates a configurable DirectFB
ARGB window on the established primary display layer, fills a neutral
diagnostic rectangle, observes SIGINT/SIGTERM, and releases its DirectFB
objects. It does not switch input, initialise XC, request an XC SUB window,
or create a TVOS media item. It was compiled but not deployed or run on the
TV during this work.

`tools/pip/renderer_egl.c` now contains an actual GLES2 I420 renderer for
application-owned CPU planes. It validates even I420 dimensions, uploads Y/U/V
as separate `GL_LUMINANCE` textures, performs a bounded row copy only when a
plane pitch is not tight, and applies full-range BT.601 conversion in the
fragment shader. `build_egl_offline_test.sh` creates a host pbuffer, renders a
synthetic neutral I420 frame, and validates the RGB readback. This proves the
renderer independently of VDEC; it neither accepts physical addresses nor
imports a VDEC descriptor.

A direct Mali native-image import still needs an independently-owned VDEC
frame plus the separate MStar descriptor, valid format/plane metadata,
cache/fence handoff, and a GPU-completion point before V2 `ReleaseFrame`.
The controlled-copy fallback likewise needs the allocator-proven CPU mapping
and cache contract. Until that is recovered, the application accepts an H.264
elementary stream only for offline inspection and refuses VDEC start. Thus
the directory is not a native PIP or XC-SUB experiment and cannot consume an
MMPlayerService frame.

## 2026-12-06 — target validation of the independent GLES2 path

The constrained graphics validation authorized for this work has completed.
`tools/pip` was built locally and copied only to `/home/chiq/pip`; no TVOS
file, firmware component, configuration, or media allocator was modified.
The program used the previously validated DirectFB/EGL runtime search path,
created an EGL 1.4 context, and used only application-owned I420 buffers.

`--gpu-test` has two sources. Its synthetic source owns a bounded heap I420
frame containing colour bars, a grey ramp, and a moving vertical marker. Its
`--raw-i420` source reads complete I420 frames into the same owned buffer and
can loop a sequence. It never accepts a physical address, file descriptor,
native-buffer descriptor, or a VDEC/MMPlayerService frame.

Target results as reported by the application were 45.8 fps at 640x360
(BT.601/full, unpaced), 25.3 fps at 854x480 (BT.601/limited, unpaced), and
12.4 fps at 1280x720 (BT.709/full, unpaced). Those unpaced values include
CPU synthesis and confirm that swap completion alone is not a display-clock
measurement. The rate-limited runs are the relevant presentation check:
640x360 synthetic BT.709/limited held 30.1 fps at 67.1% CPU; a looping raw
640x360 BT.601/limited sequence held 30.2 fps at 9.7% CPU. All tested runs
created and released DirectFB/EGL resources cleanly.

After the final run, the explicit read-only `setsrc --get` query reported
input source 25 (HDMI3). Kernel-log checks found no panic, OOPS, or segfault.
No screen capture or physical-display mapping was used; the pattern itself is
the colour/orientation diagnostic. This validates the owned-CPU-I420 GLES2
fallback path only. It does not validate VDEC, zero-copy, native-image import,
or frame release, all of which remain statically gated.

## 2026-12-06 — optimized raw-I420 benchmark and safety limit

The owned-buffer renderer now allocates texture storage only on a source-size
change and updates it with `glTexSubImage2D`; it caches shader uniforms and
colour state, reuses pitch-packing storage, preserves aspect ratio, and uses
`CLOCK_MONOTONIC` pacing. Host source/parser and EGL pbuffer tests passed with
ASan/UBSan. These changes remain wholly outside VDEC and CMA.

New short raw-I420 target runs used BT.709 limited-range test content and the
same 640x360 overlay rectangle. The application reported the following final
submission metrics; they are not panel-refresh measurements:

| Source size | Requested fps | Submitted fps | CPU | Late | Read / upload / draw / swap (ms) |
|---|---:|---:|---:|---:|---|
| 640x360 | 30 | 30.1 | 8.5% | 0 | 0.890 / 0.808 / 0.613 / 0.132 |
| 640x360 | 60 | 60.1 | 16.0% | 0 | 0.586 / 0.772 / 0.601 / 0.176 |
| 854x480 | 30 | 30.1 | 13.8% | 0 | 1.640 / 2.026 / 0.626 / 0.150 |
| 854x480 | 60 | 60.1 | 25.4% | 0 | 1.056 / 1.959 / 0.597 / 0.131 |
| 1280x720 | 30 | 30.1 | 20.9% | 0 | 3.200 / 3.066 / 0.627 / 0.145 |
| 1280x720 | 60 | 60.1 | 39.3% | 0 | 2.302 / 3.017 / 0.596 / 0.136 |

One bounded 640x360 unpaced run reached 142.3 submissions/s at 104.1% CPU,
but its RSS rose from 14.8 MiB to 23.9 MiB over five seconds. The process did
exit cleanly, but this makes unpaced operation unsuitable as a sustained
benchmark. No further unpaced, 1080p, or VDEC test was run. After all runs,
the guarded read-only source query returned HDMI3 (25), no PIP process
remained, and the kernel tail had no OOPS, panic, or segfault.
