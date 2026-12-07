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

## PIP Binder API is not a safe workaround (2026-12-05)

`libpipmanager.so` and `libpipmanagerservice.so` expose `enablePip*` and
`enablePop*` Binder methods, but the live memory map has no XC SUB or VDEC
SUB allocation and TVOS exclusively owns XC.  Do not call these methods as a
"harmless probe": they may enter the same unprovisioned SUB lifecycle that
already panicked.  First produce and validate an exact boot-time PIP memory
configuration and full Control/TVOS lifecycle.

## mdmp sink substitution is not VPU frame capture (2026-12-05)

`libgstmdmp.so` supplies only a short synthetic/preroll GStreamer buffer
path; its decoded frames remain in the MMPlayerService/VDEC presentation
path. `appsink` seeing two I420 buffers is therefore not continuous image
capture. `dfbvideosink` merely consumes the same `GstBuffer` and copies it
to a DirectFB surface; it has no private VPU-frame export channel.

Do not retry appsink/fakesink/dfbvideosink substitution as if it could
produce a video-rate VPU stream. `fdsink` is specifically prohibited by
the TVOS-crash incident above. A `NOSWITCH=1` mdmp run is safe as an
admission-control probe, but it is expected to be rejected by
`MM_CreateMediaItem` while HDMI remains active and cannot validate decode.

## MMPlayer buffer-info scalar is not a frame-export handle (2026-12-05)

`MM_GetVideoDataBufferInfo` is a Binder metadata query (`0x18`), not a
buffer-sharing ABI. Its request is `(item, selector)` and its reply is one
32-bit scalar plus status. It does not carry an FD, native-buffer object,
EGLImage, fence, or release token. Do not treat a returned scalar as a
physical address or map it through `/dev/miomap`; that would bypass ownership
and cache/lifetime control. Recover selector semantics and a sanctioned
frame-release interface first.

## VDEC service frame-info calls are status reporting, not frame borrowing (2026-12-05)

`vdplayer` uses `MApi_VDEC_EX_GetDecFrameInfo` and
`MApi_VDEC_EX_GetDispFrameInfo` to update its own presentation state. The
observed consumer copies metadata fields only; it receives no client-owned
frame object or release capability. Do not interpose on these calls or reuse
the service's VDEC context. If pursuing VDEC directly, recover the V2
allocation/capture/release contract in `libapiVDEC.so` and initialise an
independent decoder instance.

## Do not mix VDEC V2 descriptors across owners (2026-12-05)

V2 `ReleaseFrame` checks stream, buffer index, and frame identity before
updating refcounts and freeing an HVD/MVD/MJPEG frame. A descriptor received
from an MMPlayerService-owned decoder must never be released, retained, or
repurposed by an independent process. Build and validate an independent VDEC
context first; use its matching V2 acquire/release pair.

## OMXVideoRenderer callback registration is not a safe frame-export probe (2026-12-06)

Static analysis now shows that `NativeWinSetAllocateFrameBufferCallback` and
`NativeWinSetRenderFrameBufferCallback` install callbacks into the stock
`libmmutils.so` `OMXVideoRenderer`. Before those callbacks run, its queue path
can initialize or flip the stock XC/GOP/MVOP display path. Its 0x40-byte frame
descriptor contains a bus address and opaque `MstarBufferItem` bookkeeping,
not a CPU pointer, EGL image, dma-buf FD, fence, or external release token.

Do not register callbacks to "inspect one frame," retain the descriptor, map
its address, or call the private free-texture operation. The renderer owns a
three-slot detiler/native-buffer cycle and returns native resources only via
its private `Detiler::PutBuffer` path. This would risk the same display-stack
ownership conflict as the failed stock PIP experiments.

## Raw VDEC carve-out mapping is not an allocator (2026-12-05)

Do not use `MsOS_MPool_Mapping_Dynamic`, `/dev/miomap`, or fixed VDEC
addresses from `mmap.ini` to bootstrap an independent VDEC V2 instance. The
old `v2probe` experiment proved only that an application can create a local
PA-to-VA entry; it did not create an allocator-owned CPU/VPU shared region and
led to the ES-reader/control-block failure path. `v2probe` is now an ABI-only
audit and contains no such mapping or decoder initialization; the older
`vdecprobe` fails closed before its mapping/release code.

The next acceptable memory experiment, after its pool id and full lifecycle
are recovered, is `MApi_CMA_Pool_*`. It must allocate, map, synchronize, and
release every buffer it supplies. Never use a VDEC frame PA returned from a
service-owned stream as input to EGL, DirectFB, or a CPU mapping.

## Do not replay the retired VDEC secure setup out of order (2026-12-07)

Static target analysis proves that secure `MApi_VDEC_EX_V2_GetFreeStream`
obtains a VPU SHM base through a private TEE transaction before it reserves a
stream. The retired `vdecprobe` enabled security only after stream acquisition
and consequently missed that transaction. This explains the historical
ShareInfo sentinel and ES Reader failure, but it does not authorise a retry
with the calls reordered: the TEE response, global VPU state, memory owner,
cache protocol, and last-task teardown are still not an independent-client
contract. Do not send the private TEE command, use `0x2303` as an HVD repair,
or manufacture/map its ShareInfo fallback layout.

## CMA ioctl envelopes are not allocation authority (2026-12-05)

The `/dev/cmapool` ioctl sizes and word positions can be recovered from
`liblinux.so`, but the stock `cmapool` driver source is absent. Do not turn
that partial ABI into a live probe by guessing a pool ID, flags, address
meaning, or cache operation. `MApi_CMA_Pool_GetMem` exposes an output only
under a driver-returned flag; it does not prove that output is a PA or that it
belongs to the caller's VDEC instance.

The constructor VDEC dynamic-CMA path is callback-driven by HVD/MVD and uses
private main/backward buffer classes. Those classes are not `/dev/cmapool`
pool IDs. A direct pool allocation without the same driver-mediated VPU state
could reproduce the ES-reader failure or cause unsynchronised DMA. Until a
complete allocate/map/cache/return/release contract is demonstrated, run only
the offline `cma_contract` self-test; do not open `/dev/cmapool` on the TV.

## Named VDEC shared-memory contexts are not application-private (2026-12-06)

Target `libapiVDEC.so` creates or reuses named `MsOS_SHM_GetId` contexts for
the VPU, HVD driver/HAL, and MVD driver/HAL. It queries an existing object
before it creates one; when TVOS has already initialised a decoder, a separate
client may bind the same global driver state. Do not describe a process as an
"independent VDEC instance" merely because its CPU buffers are separately
allocated. Calling VDEC initialisation could alter shared VPU task, firmware,
or control state while TVOS is live. No active VDEC call is permitted until a
target-safe isolation and ownership mechanism is demonstrated.

## Stream reservation is not a harmless capability probe (2026-12-06)

The target does have `MApi_VDEC_EX_V2_GetFreeStream` and VPU free-stream
bookkeeping, but reservation is part of the decoder state machine. The same
target flow enters security/TEE configuration and can lead to task creation;
its rollback and exit paths reach HVD/MVD exit and VPU task deletion. Do not
call `GetFreeStream`, a release-after-failure control, init, or exit merely to
discover whether TVOS left a stream free. No target contract yet proves that
these operations isolate a second process from TVOS or preserve its task.

Also keep the two `MsOS_SHM_*` layers separate: userspace `liblinux.so` has a
named `/dev/semutex`-mapped table whose `FreeId` is a no-op, while `utpa2k.ko`
has a separate mutexed registry which frees kernel allocations. Matching names
do not establish a transferable lease or authorise deleting either side's
state.

## `setsrc` without an explicit source is not a query (2026-12-06)

The historical `setsrc` binary defaults an omitted source argument to
STORAGE(34). It must never be used as a read-only input-source query: it can
change the active source. One accidental invocation was restored immediately
to HDMI3(25), with no other side effect observed. `tools/setsrc` now provides
an explicit `--get` path that returns before any set operation. Use only
`setsrc --get` for status checks, and always pass an explicit source for a
deliberate source change.

## Constructor middleware helpers are not standalone APIs (2026-12-06)

`MApp_MediaCodec_Initialize`, `MMSDK_CreateMediaItem`, the VMBX helpers, and
the `NativeWin*` functions are stock-infrastructure entry points, not safe
application APIs. The VDP record at decoder-context `+0x324` is installed
after a private mailbox handoff of a larger shared configuration; it is not a
0x38-byte MMAP record or a caller-owned CMA allocation. Do not call, preload,
interpose on, or replay these helpers to construct a second decoder while TVOS
is active.

The native-window renderer callbacks are also private `OMXVideoRenderer`
operations. Their descriptor layout, allocation ownership, synchronization,
and exactly-once release semantics are unknown. Do not request texture mode,
native buffers, or callback registration, and do not treat them as an
`EGL_MST_image_native_buffer` export route. See
`analysis/video_decoding/MIDDLEWARE.md`.

## Stock OpenMAX is not a harmless headless decoder probe (2026-12-06)

Do not call `OMX_Init`, `MS_OMX_Init`, component enumeration, `GetHandle`, or
`FreeHandle` merely to inspect the stock MStar OMX implementation. Static
target evidence shows that initialization enters MMap setup; opening a video
component calls global `MApi_VDEC_EX_GetFreeStream`; initialization calls
`MApi_VDEC_EX_Init`; and close calls `MApi_VDEC_EX_Exit`. An open retry can
also reach an exit path before retrying stream acquisition.

The core's output-port callbacks do not establish that the buffer is
application-owned or CPU-mapped. Do not retain an output pointer, infer YUV
planes, use an address as an EGL native buffer, or fabricate a release token.
The private worker's complete `ReleaseFrame` relationship, cache/fence rules,
and independent resource contract remain unproven. Use the offline
`tools/omxprobe` lifecycle model for client ownership regression tests only;
it must never be extended into a target library loader until all gates in
`analysis/video_decoding/OMX_IL.md` are satisfied.
