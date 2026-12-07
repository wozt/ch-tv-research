# Video playback RE — status (2026-12-01)

> **Current safety update (2026-12-06):** This historical journal contains
> earlier experiments and hypotheses. The current static result is stricter:
> the VDP resource record is installed only after a private MMSDK/VMBX shared
> configuration handoff, the decoded-frame renderer callback ABI remains
> unrecovered, and the stock OMX core itself directly acquires, initializes,
> retrieves frames from, and exits global VDEC state. Do not revive the
> local-engine, GStreamer, service, OMX, or direct VDEC paths described below
> as a test procedure. The current evidence and hard gates are in
> `MIDDLEWARE.md`, `OMX_IL.md`, and `tools/pip/VDEC_CONTRACT.md`.

Goal: hardware video decode (H.264/HEVC) on the CHiQ U43H7L, usable
from our own code (custom rootfs / tools), like audhw does for MP3.

## What exists on the box (all in /mslib, p18)

- `libvdplayer.so` — main demux/parse/player lib (MP4, ASF, RM, FLV,
  MKV, AVI, TS, MPG, subtitles…; codecs per media_codecs.xml:
  AVC, HEVC, MPEG-2, VP8/VP9, VC-1, MJPEG, AVS/AVS2, RV, audio…).
- `libmdmpplayer.so` / `libmdmpplayer_adaption.so` — MStar Digital
  Media Player wrapper (the "mdmp" engine).
- `libOMX.MStar.so` — OpenMAX IL shim → hardware decoder components.
- `libmmplayerservice.so` + `libplayerimplservice.so` — binder
  services (`mstar.mmplayer` interface: MM_CreateMediaItem,
  MM_SetFileProcessInfo, MM_PushPayloadPartial, metadata, subtitles,
  shared-mem buffer ops).
- gst-0.10 plugins in `/mslib/gstreamer-0.10/`:
  `libgstmdmp.so` (**element `mdmp`** = all-in-one demux+decode,
  sink caps include video/quicktime), `libgstmdmpes.so`,
  `libgstdecodebin(2)`, `libgstplaybin`, `libgstdfbvideosink`
  (DirectFB video out), `libgstneon`, `libgsthls`, `libgstfluendash`…
  **No qtdemux/matroskademux/h264parse** — container+codec handling
  lives inside `mdmp`, not in generic gst elements.

## Environment needed to load the plugins (stock)

```
LD_LIBRARY_PATH=/mslib:/mslib/gstreamer-0.10:/mslib/utopia:/config:/Customer:/mslib/TLS
GST_PLUGIN_PATH=/mslib/gstreamer-0.10
GST_REGISTRY=/tmp/gstreg_v.bin
LD_PRELOAD=$(ls /mslib/utopia/*.so | tr '\n' ' ')
```

Without the extra paths: libgstmdmp fails on libMMAPInfo.so
(/config), dfbvideosink on libdrvMVOP.so (/mslib/utopia),
hls/fluendash on libssl/libcrypto (/mslib/TLS), mad on
libmad.so.0 (/Customer — we placed it there earlier).

## Experiments (2026-12-01, stock rootfs)

- `gst-discoverer-0.10 /Customer/bun_dem.mp4` → "missing plug-in"
  (before full LD path); with full env it stalls inside mdmp init
  (`iniparser: cannot open /config/MiuSelectRule.ini` — file absent
  on this board's /config, non-fatal).
- `filesrc ! mdmp ! fakesink` → **pipeline reaches PLAYING**:
  `MM_Initialize OK`, `MDMP_RegisterIoCallback`, prebuffer spy,
  parses `ftypisom…avc1mp41`, `CreateMedia: Seekable` → then
  **SIGSEGV at 0x4** when feeding decode data.
- `playbin2 uri=… video-sink=autovideosink audio-sink=fakesink` →
  `CreateMediaItem-error` — mdmp calls `MM_CreateMediaItem`
  (binder → `mstar.mmplayer` service), which rejects/fails in our
  bare client context. Log: `MediaType = 2`, `MediaFileType = 0`.
- Warning seen every run: `Version mismatch. MStreamer: ffffffff,
  Mdmpplayer: 00000005` — possibly benign, possibly related.

## Key fact: the mmplayer service IS running

`/proc/*/maps` scan: `libmmplayerservice`/`libvdplayer`/
`libmdmpplayer` are loaded in **PID 1331 `tvos`** and PID 1444
`chicken` — the service lives inside the stock UI process, not a
standalone daemon. It is up, yet our `MM_CreateMediaItem` fails →
likely client-side registration/permission checks or wrong call
parameters (the stock player app does extra setup first).

## Deep-dive: manual-pipeline SIGSEGV root cause (2026-12-01, gdb)

Debugged `filesrc ! mdmp ! fakesink` crash with gdbserver on the TV
(`/bin/gdbserver :2345`, gdb-multiarch locally, sysroot
`analysis/video_decoding/mmplayer/tvroot/`). Findings from `libgstmdmp.so`
(Ghidra decompiles `/tmp/ghidra_spy.c`, objdump `/tmp/mdmp_dis.txt`):

- Crash: `prebufferSpy(Gstmdmp*)` thread → `g_object_get(NULL, …)`
  → `g_object_ref` → `ldrex [4]` → SIGSEGV at 0x4.
- `self+0x73c` must hold a `GstElement*`: the **parent bin whose
  factory name is `"playbin2"`**. Writer is a single site
  (`str.w r6,[r4,#0x73c]` @0x1b6f6) inside func @0x1b530, which walks
  `gst_object_get_parent(mdmp)` upward comparing each ancestor's
  `gst_element_get_factory()->name` with `strcmp(name,"playbin2")`.
- In a manual `filesrc ! mdmp ! fakesink` pipeline the parent is
  `pipeline0` → `+0x73c` stays NULL → guaranteed crash. **mdmp is
  designed to live inside playbin2** (decodebin2 autoplugs it for
  MP4 since no qtdemux exists).
- `prebufferSpy` thread: spawned via `pthread_create` @0x15fac with
  arg = the Gstmdmp context (r9); trampoline @0x1fc4c calls
  `prebufferSpy(arg)` through PLT. Thread handle at self+0x6c8,
  stop flag self+0x6bc.
- The spy also reads `self+0x730` (MDMP player handle) and
  `self+0x74c`; both were NULL early — normal, filled during
  activation.

Conclusion: the manual-pipeline crash is a **red herring** — the
real gate is the playbin2 path, which already reaches
`MM_CreateMediaItem` and gets rejected by the `mstar.mmplayer`
binder service (see below). gdbserver recipe that works:

```
# on TV (via tvctl sh, args UNQUOTED — '!' is literal in sh script):
export GST_PLUGIN_PATH=/mslib/gstreamer-0.10 GST_REGISTRY=/tmp/gst_reg_gdb.bin
export LD_LIBRARY_PATH=/mslib/gstreamer-0.10:/mslib:/mslib/utopia:/config:/mslib/TLS:/Customer
/bin/gdbserver 0.0.0.0:2345 /mslib/gstreamer-0.10/bin/gst-launch-0.10 -f \
  filesrc location=/Customer/bun_dem_10s.mp4 ! mdmp ! fakesink &
# local: gdb-multiarch, sysroot tvroot, 'break _Z12prebufferSpyP8Gstmdmp_'
# NOTE: gdbserver wedges if client disconnects mid-run — kill
# gdbserver+gst-launch on TV before each new session.
```

## Engine internals — the three-layer stack (2026-12-01, gdb + RE)

Call chain on the playbin2 path (all confirmed via gdbserver bt):

```
prebufferSpy (libgstmdmp)
 → MDMPAdapt_CreateMediaItem (libmdmpplayer_adaption)
 → MDMP_CreateMediaItem      (libmdmpplayer)
 → MSrv_MM_PlayerInterface::MM_CreateMediaItem
 → MMSDK_CreateMediaItem     (libmmsdk.so)
```

`MSrv_MM_PlayerInterface` exists in TWO variants:
- `libmsrv_mmplayer_ipc.so` — binder client (BpMMPlayer), thin
  forwarders, `MM_Initialize()` no-arg.
- `libmsrv_mmplayer.so` — LOCAL in-process engine → libmmsdk,
  `MM_Initialize(EN_MM_PLAYER_AP_TYPE)` + `MM_CreateMediaItem`
  (2740 bytes, real impl).

**LD_PRELOAD trick that works**: preload `libmsrv_mmplayer.so`
(+ `libmsrv_mmplayer_ipc.so` still loaded for `MM_InitializeEv`)
→ symbol interposition makes `MM_CreateMediaItem` resolve to the
LOCAL engine → MMSDK runs inside our gst-launch process, no binder.
Needed env: `LD_LIBRARY_PATH=/mslib/TLS:...` FIRST (TLS OpenSSL for
libMStarSDK EVP_* symbols) + preload `/mslib/TLS/libcrypto.so.1.0.0
/mslib/TLS/libssl.so.1.0.0 /mslib/libmsrv_mmplayer.so`.

### Init requirements discovered (in order)

1. `MMSDK_Initialize()` — **never called by mdmp flow**. Called via
   gdb at `MDMPPlayer_System_Initialize` → returns 1. Without it
   `MMSDK_CreateMediaItem` fails silently.
2. `mapi_interface_common::new_mapi_system()` then `CreateSystem()`
   — ret 0. Fills `m_pMapiObj` slots (mapi_system at +4).
3. `mapi_interface_TV::Build()` — creates ~50 mapi_* decoder objects
   into `m_pMapiObj` slots (mpeg_subtitle at +0x38, video decoders at
   +0x6c..+0x78, ...). `this` is UNUSED (all globals) but it calls
   `mapi_syscfg_fetch::GetInstance()` which returns NULL → SIGSEGV.
   `mapi_syscfg_fetch` singleton must be created first (who creates
   it: still unknown — probably inside CreateSystem on stock, or
   another init we haven't found).
4. PT layer: `PT_Display_Initialize(Ex)`, `PT_Audio_Initialize(Ex)`,
   `PT_Subtitle_Initialize`, `PT_Ttx_Initialize` in
   libmmsdk_porting — called from internal MMSDK funcs
   (0x450f4334 area for subtitle/ttx; display/audio wrappers at
   0x451389a4/0x451389e8). Never reached before CreateMediaItem —
   probably called lazily or by app.

### Current blocker (local engine path)

`MMSDK_CreateMediaItem` → constructs `porting_InternalSubtitle`
(libmmsdk_porting ctor @0x460f5130) →
`mapi_interface_common::Get_mapi_mpeg_subtitle()` →
`ASSERT FAIL: mapi_interface_common.cpp ... 949` → **abort()**
because `m_pMapiObj[+0x38]` (mpeg_subtitle_decoder) is NULL.
Fix = get `mapi_interface_TV::Build()` to run, which needs
`mapi_syscfg_fetch` (and possibly more singletons) initialized first.
Each step reveals another dependency — replicating the full tvos
middleware init is the open work item.

### Binder path (service in tvos) — also fails

Without the preload, `MM_CreateMediaItem` → binder → tvos engine.
UART shows service-side `InitializeDisplayPath FAIL` then
"Invalid argument". Scanned `GST_DEBUG_MDMP_FORCE_APPTYPE=0..10`:
ALL fail (`Enter[Implement.cpp:MM_CreateMediaItem]` then error or
client-side SIGSEGV in DeleteMediaItem on NULL). Not an AppType
problem — likely the service can't allocate a display path for a
client that never registered a window (stock apps call
`MSrv_MediaBrowser::SetDisplayWindow` / AppIpc first).

## The stock API: MSrv_MediaBrowser (chicken's real path)

`chicken` (stock media player, /applications/bin/chicken) does NOT
use gst-mdmp for file playback — it uses **`MSrv_MediaBrowser`**
(binder IPC lib `libmsrv_mmbrowser_ipc.so`, service presumably in
tvos). Rich API: `Init(ST_MEDIA_BROWSER_INIT)`,
`connect()`, `SetDisplayWindow(mediaType,x,y,w,h,…)`,
`PlayNextFile`, `GetFileInfoFromPlayList`, playlist/drive mgmt,
subtitle/trickmode/thumbnail APIs, plus `MSrv_MediaFilePlayer{Movie,
Music,Photo,Document,Combo}` classes.

This is the SUPPORTED playback path — service-side process is fully
initialized, handles display window + decode. Writing a small
client against this API is the most promising route to real video.
Struct layouts (ST_MEDIA_BROWSER_INIT, UN_MM_INTERFACE_INIT) and the
service name still need RE.

## Open questions / next steps

1. **MSrv_MediaBrowser path** — RE `ST_MEDIA_BROWSER_INIT` layout,
   service name, connect handshake; write minimal player client.
   Likely THE answer for stock-rootfs playback.
2. Local-engine path alternative: keep replicating init
   (mapi_syscfg_fetch creation → Build → PT inits). Deep chain,
   uncertain payoff vs option 1.
3. How stock player registers display path for mmplayer service
   (AppIpc window?) — needed if we stay on gst-mdmp+service.
4. Video output: dfbvideosink exists; mdmp may drive video plane
   itself via libdrvMVOP (/mslib/utopia).
5. On custom rootfs: none of the stock services run — video there
   needs service stack replication OR direct-API path. Defer.

## Test file

`/Customer/bun_dem.mp4` — "Make It Bun Dem" official video,
H.264 1280x720 ~1.3 Mbps + AAC, 3:38, 38 MB (yt-dlp format 136+140).
Host copy: /tmp/bun_dem_720p.mp4.

## Incident — gdbserver attach to tvos froze the TV (2026-… session)

Attaching `gdbserver --attach` to **tvos (system process)** ptrace-stops
ALL its threads. Leftover gdbserver zombies from earlier sessions + a
fresh attach left tvos stopped → TV froze → warm reboot → **MBOOT
"Panel is not ready" loop** (U-Boot never reached; `Auth. CONFIG FAIL`
is benign noise that appears even on healthy boots).

Recovery that worked: cold power-cycle → `tvctl spam on` (\r spam
interrupts autoboot) → catch `<< MStar >>` → `tvctl fullboot`
(panel_pre_init → readKL → bootKL) → stock boots clean.

**RULE: never ptrace-attach gdbserver to system processes**
(tvos/chicken/svcmgr/any stock app). Only to processes we spawn
ourselves (gst-launch, test binaries). All engine RE must be done
statically on the pulled .so files under `analysis/video_decoding/mmplayer/`.

## Direct VDEC path (user direction — own app, no stock player)

The clean SDK route identified: **bypass all MStar middleware**,
decode via kernel VDEC + display via our existing DirectFB/GOP path
(the "mire"/Doom display path already works at 60fps).

### API found: `MApi_VDEC_*` in `/mslib/utopia/libapiVDEC.so`
Header docs in repo: `analysis/sdk/mstar-mboot/MstarCore/bsp/*/include/apiVDEC.h`
(napoli variant closest to m7322; ~470 API symbols).

Key calls: `MApi_VDEC_Init(VDEC_InitParam*)`, `MApi_VDEC_Play()`,
`MApi_VDEC_GetNextDispFrame(&frame)`, `MApi_VDEC_DisplayFrame`,
`MApi_VDEC_ReleaseFrame`, `MApi_VDEC_SetEvent` (frame-ready callbacks).

### VDEC_InitParam needs PHYSICALLY-CONTIGUOUS buffers (MS_PHYADDR)
- `u32FWBinaryAddr/Size` — VDEC firmware blob (must locate: likely
  /mslib or kernel module data)
- `u32CodeBufAddr/Size`, `u32FrameBufAddr/Size` (decoded frames),
  `u32BitstreamBufAddr/Size` (ES input), `u32DrvProcBufAddr/Size`,
  `u32VlcBinarySrcAddr` (RM only)
- Output frames: `VDEC_DispFrame.stFrmInfo.u32LumaAddr/u32ChromaAddr`
  = PHYSICAL addresses + u16Pitch/u16Width/u16Height → either push
  to display plane directly or memcpy to a framebuffer we own.

### Open work items
1. Pull `libapiVDEC.so` + check NEEDED deps (probably libapiGOP,
   libMsOS, kernel utopia modules — same stack audhw already inits).
2. Find VDEC FW blob + required buffer sizes (init probably queries
   or we size for 1080p).
3. Physically-contiguous allocation mechanism on this kernel
   (msIOCtl? /dev/mem? existing alloc API in libMsOS).
4. H.264 ES extraction: demux MP4→ES ourselves (small parser) or
   feed raw .h264 file for first test.
5. Display: frames are physical-addr luma/chroma — route through
   GOP video plane or CPU-copy to DirectFB surface.

### Status of other paths (for the record)
- gst-mdmp: parses+feeds, dies at MM_CreateMediaItem (no display
  window registered for naked client).
- Local MMSDK engine: init chain too deep (mapi_interface_TV::Build
  needs syscfg singletons).
- MSrv_MediaBrowser: local lib (not a service!) used by chicken;
  Init ST_MEDIA_BROWSER_INIT RE was in progress — fields copied to
  this+0x6c..0x1a8 (window/display params). Heavier dep tree.

### VDEC recon results (libs pulled to analysis/video_decoding/vdec/)

- `libapiVDEC.so` pulled + full utopia closure: **libapiDMX, libapiJPEG,
  libdrvIPAUTH, libdrvSYS, libMsOS, liblinux** (54 .so in utopia_so.tgz).
  NEEDED closure is tiny — app must link/load all 7 explicitly
  (symbols resolve via global scope).
- API surface: classic `MApi_VDEC_*` (Init/Play/GetNextDispFrame/
  DisplayFrame/ReleaseFrame/SetEvent/DecCmd via ES buffer) +
  `MApi_VDEC_EX_*` + `_MApi_VDEC_EX_V2_*` utopia-module variant
  (RegisterToUtopia/Open/IOctl). ~803 EX symbols — full modern VPU.
- Headers: `analysis/sdk/mstar-mboot/MstarCore/bsp/napoli/include/`
  apiVDEC.h + apiVDEC_EX.h + apiVDEC_EX_v2.h (SDK dir is "Napoli_tvos",
  closest BSP to m7322).
- `VDEC_InitParam`: codec type + SysCfg (FW binary addr, code buf,
  frame buf, bitstream buf, drv proc buf — all MS_PHYADDR) +
  VideoInfo + scaling. Output `VDEC_DispFrame` = phys luma/chroma
  addrs + pitch/w/h.
- Strings reveal: `CAP_SUPPORT_ALLOCATOR` +
  `E_VDEC_EX_USER_CMD_SET_ALLOCATOR_BUFFER_CONTROL` → lib can
  auto-allocate frame buffers (CMA); `CAP_ALWAYS_OPTEE_LOAD_FW` +
  "Load VDEC f/w code in Secure/Normal World" → FW loaded via
  OP-TEE (already initialized by stock boot) or normal world.
  `MApi_VDEC_EnableESBuffMalloc` → lib can malloc ES buffer itself.
- Memory: `MsOS_AllocateMemory`/`MMA_*` in libMsOS.so provide
  physically-contiguous alloc (mma_alloc_internal, buf_tag).
- Kernel side: `/dev/h264` (char 174) exists; `/proc/utopia_mdb/vdec`
  empty until driver active; devicetree `Mstar-utopia2k-str/vdec`.
- No sample app source in SDK tree (only static libapiVDEC*.a per BSP).

### Implementation plan (next)
1. `tools/vdecprobe/vdecprobe.c`: link the 7 libs, call
   MsOS/MMA init if needed, MApi_VDEC_Init(H264, minimal bufs),
   feed Annex-B .h264 ES via ES buffer or DecCmd, poll
   GetNextDispFrame → print frame info (decode-only proof first,
   display via GOP/DirectFB after).
2. Staged: decode-only → frames to /dev/null; then display.

### vdecprobe progress (tools/vdecprobe/, build.sh = audhw soft-float pattern)

WORKING on TV (stock, our own process — no system attach):
- `MsOS_Init()` then `UtopiaInit()` -> 0x34 OK (order matters:
  MsOS first, else SHM assert). Registers all utopia modules.
- `MApi_VDEC_EX_GetLibVer/GetInfo` OK.
- `MApi_VDEC_EX_GetFreeStream(&sid,8,MAIN,H264)` -> E_VDEC_EX_OK(1),
  sid.u32Id allocated (0x1014141/0x2024242 pattern).
- `MApi_VDEC_EX_Init` = thin wrapper -> `UtopiaIoctl(inst,1,{&res,sid,&param})`.
  ALL real work is KERNEL-side (utopia built into kernel, /proc/utopia_mdb/*).
- Init with zeroed SysConfig -> E_VDEC_EX_FAIL (kernel rejects: needs
  real physically-contiguous buffers).

BLOCKER: physically-contiguous buffer allocation for VDEC_EX_SysCfg
(FW binary, code buf, frame buf, bitstream buf, drv proc buf — MS_PHYADDR).
- `MsOS_AllocateMemory(size,id)`: id is NOT a plain pool index —
  high16 must be magic 0x7654, low16 = pool index (<=71 uses
  mstar_mspace pools, 0xffff -> plain malloc). Valid pool indices
  unknown; -1 rejected ("Invalid ID").
- `PT_MsOS_AllocateMemory` (libmmsdk_porting) = plain malloc — NOT
  contiguous; real buffers come from `PT_MMAP_GetBuffer` (C++ MMAPInfo,
  heavy dep chain — not usable directly).
- `liblinux.so` exports CMA pool API: `MApi_CMA_Pool_Init(struct*)`
  (opens /dev/cmapool, ioctl 0xc0285000, struct {id@0,flags@24}->
  info@28+), `MApi_CMA_Pool_GetMem/PutMem/Release`,
  `CMA_Pool_CMA_Mmap_User_VA_Page`, `CMA_Pool_Get_Info_From_PA`.
  Struct layout NOT yet RE'd — next step.
- `/dev/mma`, `/dev/cmapool`, `/dev/ion`, `/dev/miomap` all exist.
- audhw precedent: hardcoded phys addrs via /dev/mem mmap worked for
  audio — possible fallback for VDEC (find free region, risky).
- `libvdplayer.so` (in libmmsdk chain) is the reference consumer:
  GetFreeStream(pInfo=sid8B,size=8,stream,codec) then Init(sid,param)
  with buffers allocated upstream via PT_MMAP (VAs -> MsOS_VA2PA).
- VDEC FW: likely kernel-resident (KERN_MODE build); eFWSourceType
  NONE may be correct once buffers are real. dram.dat string in
  libvdplayer = probably config not FW.
- libapiVDEC has internal `_VDEC_EX_Allocator_*`/`NdecAllocator` —
  carves provided big buffers per-codec; doesn't replace SysConfig.

## 2026-12-02 — mmap.ini BREAKTHROUGH + FW/BBU blocker

### mmap.ini physical addresses WORK
`/config/mmap.ini` (pulled to /tmp/mmap.ini) gives fixed PAs for all MMAP
regions. VDEC-relevant:
- E_MMAP_ID_VDEC_CPU:        ADR 0x087C0000 LEN 0x0300000  (Code buf, 3MB)
- E_MMAP_ID_VDEC_SHARE_MEM:  ADR 0x08AC0000 LEN 0x00060000  (384KB)
- E_MMAP_ID_VDEC_BITSTREAM:  ADR 0x08C00000 LEN 0x1000000  (16MB)
- E_MMAP_ID_VDEC_FRAMEBUFFER:ADR 0x09C00000 LEN 0x0AC00000  (~172MB)
- (SD variants share same ADRs; VDPLAYER_* bufs at 0x5D40000+)

`vdecprobe` fills `VDEC_EX_SysCfg` (apiVDEC_EX.h ~L930-964, all MS_PHYADDR):
u32FWBinaryAddr/Size, u32CodeBufAddr/Size, u32FrameBufAddr/Size,
u32BitstreamBufAddr/Size, u32DrvProcBufAddr/Size,
u32VlcBinarySrcAddr/u32VlcTabBinarySize, eDbgMsgLevel, eFWSourceType.
With these PAs -> `VDEC_EX_Init(mmap) -> 0x0` SUCCESS. Kernel log
confirms: `FB addr=0x09C00000 size=0x0AC00000`, `BS addr=0x08C00000
size=0x01000000`, `PB addr=0x08AC0000 size=0x00060000`,
`Code addr=0x87c0000 size=0x300000`. FW load attempted via OP-TEE
(`CAP_ALWAYS_OPTEE_LOAD_FW`, log `[VDEC][TEE/OPTEE]_VPU_EX_InitAll,
TEE_type=2`).

### CURRENT BLOCKER: "no valid bbu id" / "Task create fail"
Two failure modes depending on `eSrcMode`:
- `E_VDEC_EX_SRC_MODE_DTV` (0): kernel reaches GetBBUId ->
  `HAL_VPU_EX_SetShareInfoAddr: set PA ShareInfoAddr[N]=0xffffffff`
  -> `HAL_HVD_EX_GetBBUId ... ret=0xffffffff` ->
  `MDrv_HVD_EX_Init: driver init failed due to no valid bbu id`
  -> Play/PushDecQ return 0x8, FrameCnt=0 ErrCode=0x1000002.
- `E_VDEC_EX_SRC_MODE_FILE` (2): gets FURTHER — kernel prints
  `Load VDEC f/w code in Normal World` then `[VPU][ERR]_VPU_EX_InitAll`
  -> `[HVD][ERR]_HVD_EX_SetRegCPU` -> `Task create fail!` ->
  FreeBBUId cleanup. FW load in Normal World fails (u32FWBinaryAddr=0).

### Kernel RE findings (utpa2k.ko)
- `/dev/h264` (char 174,0) = the utopia VDEC device = V2 API path
  (`MApi_VDEC_EX_V2_Open/IOctl/RegisterToUtopia`, apiVDEC_EX_v2.h).
- `MDrv_HVD_EX_Init` (0x34905c): loop over decoder slots; for slots
  with type==2 && flag==1 calls `HAL_VPU_EX_GetSHMAddr`->
  `HAL_VPU_EX_SetShareInfoAddr(idx,shm)`. GetSHMAddr returns ctx+0xbd
  if flag ctx+0xc5 — set by InitShareMem path, NOT by MDrv_HVD_EX_Init.
- `MDrv_HVD_EX_InitShareMem` (0x34a9f0) -> `HAL_HVD_EX_InitShareMem`
  (0x35d420, 0x7c4) — called during task create (SetRegCPU path).
- `HAL_HVD_EX_GetBBUId` (0x35b25c) -> `HAL_VPU_EX_GetBBUId` (0x36819c):
  reads BBU id — needs sharemem/VPU state initialized by FW.
- `HAL_VPU_EX_LoadCode` (0x365414): copies FW blob, validates
  `blob[6]==0x52`. FW src comes from param struct {src@0,dst@4,sz@8,?@12}.
- VDEC FW is compiled from proprietary `controller.h` —
  `.vdecfw_version` section in libapiVDEC.so says
  `MD5 (controller.h) = f73ae70b55df5647380218d3c75a7f99`.
  controller.h NOT in our SDK tree. FW bytes likely embedded in
  libapiVDEC.so `.rodata` (0x10c820 = ~1.1MB, high-entropy) OR in
  OP-TEE (secure world, TEE_type=2 path).

### vdplayer (stock consumer) notes
- `libvdplayer.so` is the ONLY local lib calling `MApi_VDEC_EX_Init`
  (verified via objdump -T). Uses V1 API only (no V2 symbols).
- Init call site ~0x4358e394: SysConfig fields populated from object
  `[r5+0x324]+0x30..0x44` (addr/size pairs) — buffers allocated by
  mmsdk caller chain, NOT hardcoded. FW addr likely one of these or
  left 0 if OP-TEE provides FW.
- `MApi_VDEC_EX_Init` (libapiVDEC 0x41e85458) = pure passthrough:
  `UtopiaIoctl(fd,1,{&res,sid,&param})`. No FW auto-fill.
- `MApi_VDEC_EX_PreSetControl`/`SystemPreSetControl` wrap cmd+param
  into stack struct -> UtopiaIoctl. Our PreSetControl(0x2302
  SET_SHAREMEMORY_BASE, 0x08AC0000) returned 0x1 (kernel rejected —
  probably needs V2 handler path or different arg semantics).

### Next steps
1. Find VPU FW bytes: scan libapiVDEC.so .rodata for FW blob (byte[6]
   ==0x52 header), OR check OP-TEE/armfw partitions, OR extract from
   a stock vdplayer run (dump u32FWBinaryAddr via gdb on OUR process
   only — NEVER attach to tvos/chicken!).
2. Try SRC_MODE_FILE + valid u32FWBinaryAddr/Size.
3. If FW is OP-TEE-provided, the FILE-mode failure may be missing
   sharemem registration — RE `MApi_VDEC_EX_V2_Open` flow or the
   `_VDEC_EX_USER_CMD_SET_SHAREMEMORY_BASE` (0x2302) proper usage.
4. Once Init truly succeeds (Play/PushDecQ OK, FrameCnt>0): feed
   Annex-B h264 to ES buffer PA 0x8c00000 via DecCmd, GetNextDispFrame
   -> phys luma/chroma -> GOP/DirectFB display path.

### SAFETY (reinforced)
- NEVER gdbserver-attach to tvos/chicken/svcmgr — froze tvos, caused
  MBOOT loop + MPOOL env revert. Only attach to processes we launch.
- Cold boot requires REAL unplug ~10s; warm boot loops MBOOT.
- MPOOL env backups: partial_partition must be ON (fixed 2026-12-02,
  see UNBRICK.md Incident 4).

## 2026-12-02 (suite) — SHAREMEM FIXED, now at buffer allocation

### SHAREMEMORY_BASE command = 0x2303 (NOT 0x2302!)
Correct enum (apiVDEC_EX.h ~L760): PRESET_CONTROL_BASE=0x2300,
0x2301=HVD_ONE_PENDING_BUFFER_MODE, 0x2302=MVD_HWBUFFER_REMAPPING_MODE,
**0x2303=SET_SHAREMEMORY_BASE**, 0x2304=HVD_COL_BBU_MODE.
GET block: GET_SHAREMEMORY_BASE=0x1011 (GET_CONTROL_BASE=0x1000).
`MApi_VDEC_EX_PreSetControl(sid, 0x2303, 0x08AC0000)` -> ret 0x1 (OK),
must be called BEFORE task creation ([ctx+3]==0 && [ctx+12]==0).
Kernel handler 0x323d10 -> `MDrv_MVD_SetShareMemoryBase` ->
`HAL_VPU_EX_REE_SetSHMBaseAddr` writes ctx+0xbd, `EnableSecurityMode`
sets ctx+0xc5. This FIXED the "no valid bbu id" / ShareInfoAddr=0xffffffff.

### NEW BLOCKER: NdecAllocator "no preset buffer" for BS_BASE
After sharemem fix, `MApi_VDEC_EX_V2_Init` (kernel) runs buffer alloc:
`BS_BASE TotalBuf(0,0) Ask(0x8c00000,0x1000000) MallocBuffer` ->
SearchMB finds region -> SearchSB -> `GetSubBlock failed` ->
`Alloc Bitstream Buffer Fail`. DrvProcBuf=0 gives `szSize==0` instead.
BitstreamBuf IS required but the NdecAllocator preset-buffer list is
EMPTY — it is populated by USERSPACE `MApi_VDEC_EX_V2_Init`
(libapiVDEC.so 0x41e865e0, 0x4150 bytes) which calls
`_VDEC_EX_NdecAllocator_GetRegisterBufferInfo`, `_VDEC_EX_SetMaxCMASize`,
`MDrv_HVD_EX_PreSetDynamicCMA` etc. BEFORE the kernel ioctl.
**V1 `MApi_VDEC_EX_Init` (0x41e85458) is a THIN ioctl passthrough that
skips ALL userspace allocator/CMA setup** -> kernel has no preset buffers.
FIX DIRECTION: call `MApi_VDEC_EX_V2_Init` (full setup) instead of V1 Init.
Its signature is undocumented — r0=ptr to struct, [r0+4]=index/codec
(used as stride into 0x2248-byte per-stream table). Internal caller at
0x41e943bc (inside/near `_MApi_VDEC_EX_V2_SetPowerState` 0x41e93e4c)
marshals a full V2_InitParam on stack then calls V2_Init@plt — that
wrapper is the model to RE for the public signature.
Also present: `MApi_VDEC_Init` (non-EX, old API), `VDEC_EXRegisterToUtopia`
(0x41e94a44 — registers module+resource, probably done by UtopiaInit).
SysConfig buffer addrs verified correct vs kernel log (BS/FB/Code/PB all
logged with our PAs). VideoInfo filled (FILE,1920x1080,30/1,u16NumSizes=1).
VDPLAYER_* regions in mmap.ini (bitstream 0x5D40000 etc) are for the
vdplayer APP's own ES buffers, separate from VDEC internal buffers.

## 2026-12-02 (fin) — DrvProcBuf required + V2_Init signature RE

### DrvProcBuf (PB) is REQUIRED
Kernel warning: `E_VDEC_EX_SRC_MODE_FILE u32DrvProcBufSize == 0,
bbu table may be overwrite by es data !!!` — DrvProcBuf holds the BBU
table. Correct value = VDEC_SHARE_MEM region 0x8AC0000/0x60000 (only
candidate in mmap.ini; no dedicated DRVPROC region). With
DrvProc=0x8AC0000/0x60000 + BS=0x8C00000/0x1000000 + FB=0x9C00000/0xAC00000
+ Code=0x87C0000/0x300000 all logged "In:" correctly, alloc still fails
at BS_BASE sub-block: `GetSubBlock failed`, `Used Allocators:2,
Used Blocks:5` (FB/PB DID allocate — only BS sub-block fails).

### BS_BASE "no preset buffer" root cause hypothesis
`_VDEC_EX_NdecAllocator_RegisterBufferInfoByInitParm` (kernel) reads
InitParam SysConfig fields [r1+24/28]=Bitstream,[r1+32/36]=DrvProc and
calls `_VDEC_EX_NdecAllocator_PreSetBufferInfo` with a type flag
(0x100/0x101/0x102 selected by r2&0xff00). Our buffers ARE received
("In: BS addr=...") but BS_BASE(0x100) finds no usable preset buffer —
possibly the bitstream buffer needs a specific size class, alignment,
or the buffer-type flag doesn't match mono H264. OR the preset list is
populated by USERSPACE `MApi_VDEC_EX_V2_Init` (0x41e865e0) which calls
`_VDEC_EX_NdecAllocator_GetRegisterBufferInfo`/`_VDEC_EX_SetMaxCMASize`/
`MDrv_HVD_EX_PreSetDynamicCMA` before kernel ioctl — V1 Init skips this.

### V2_Init signature NOT (sid*,param*)
Calling `MApi_VDEC_EX_V2_Init(&sid,&ip)` -> ret 0x5, "all vpu free
streams are occupied / No available stream" (consumed/failed differently).
r0 = ptr to struct, [r0+4]=codec/stream index (stride 0x2248=8776 into
per-stream table). Internal caller at 0x41e943bc (inside
`_MApi_VDEC_EX_V2_SetPowerState` 0x41e93e4c, huge fn) marshals a full
V2_InitParam on stack (sp+0x28..0x79 = SysConfig fields) then calls
V2_Init@plt with r0=ctxptr(computed lr+r8+6), r1=paramstack, r2=?.
NEXT: RE that wrapper's entry signature OR find public V2 API doc.
Probe restored to V1 MApi_VDEC_EX_Init.

## 2026-12-02 (approfondissement allocateur) — analyse PreSetBufferInfo

### Confirmed correct
- Codec=11 = E_VDEC_EX_CODEC_TYPE_H264 (enum NONE=0..H264=11). u32Version=0.
- SysConfig buffer offsets verified: kernel RegisterBufferInfoByInitParm
  reads [SysCfg+24]=BitstreamAddr,[+28]=size,[+32]=DrvProcAddr,[+36]=size
  -> calls _VDEC_EX_NdecAllocator_PreSetBufferInfo(idx, {type,addr,size,x}, flag).
- PreSetBufferInfo (kernel 0x2fb7d8): buffer-info = {u32 type@0, u32 addr@4,
  u32 size@8, u32 ?@12}. type low-byte selects slot (type-1), bits[8:15]
  = sub-index; slot table at global+0x2b848+idx*0x30. Types seen:
  0,1,2,3,0x100(BS_BASE),0x101,0x102. Registers addr/size into slot,
  sets used-bitmask (mostly 0 for these types -> separate tracking).
- mmap.ini memory map confirmed: VDEC_BITSTREAM 0x8C00000/16MB align
  0x100000 is the correct dedicated region (NOT VDPLAYER_BITSTREAM
  0x5D40000 which is the app's own ES buffer).

### BS_BASE alloc still fails with all buffers registered
Log: `FindNextBuffer: no preset buffer can be used for BS_BASE(0x100)`
then `TotalBuf(0,0) Ask(0x8c00000,0x1000000)` -> SearchMB finds region ->
SearchSB -> `GetSubBlock MallocStart failed`. FB/PB allocated OK
(`Used Allocators:2, Used Blocks:5`) — ONLY the BS sub-block fails.
codecMax=0x1000000 = exactly our 16MB. So the buffer IS found but the
sub-block carver rejects it — likely an alignment/granularity or
buffer-class constraint in GetSubBlock/MallocStart (functions stripped,
in .text.unlikely near FindNextBuffer 0x5fc).

### V2_Init signature (internal, for reference)
`MApi_VDEC_EX_V2_Init(r0, r1)` : r0 = ptr to {u32, u32 packed} where
packed>>24 = stream index (0..15, checked <=0xf); r1 = VDEC_EX_V2_InitParam*
(reads SysConfig/VideoInfo at +4..+64). This is the Open/Ioctl-path init,
NOT the V1 path. Public V2 API = VDEC_EX_V2_Open(&inst,&attr) +
VDEC_EX_V2_IOctl(inst,cmd,args) — heavy instance model.

### NEXT HYPOTHESES (ordered)
1. GetSubBlock needs the BS buffer split into fixed sub-blocks — maybe
   BitstreamBufSize must be a multiple of a granularity, or the buffer
   must be registered as MULTIPLE preset buffers. Try sizes: 0x800000,
   0x2000000, or check if VDPLAYER_BITSTREAM region works.
2. `EnableDynaScale`/InitParam flags may switch BS to CMA-alloc mode
   (log shows CMA=0, bAlloc=1, bDyn=1) — maybe need bDyn=0 or a flag.
3. Deep-RE GetSubBlock/MallocStart in .text.unlikely (near 0x5fc) to
   find exact constraint.
4. FW binary (u32FWBinaryAddr) is the NEXT blocker after buffers —
   kernel wants a blob with blob[6]==0x52; not yet located.

## 2026-12-02 (alloc MMA/CMA RE) — MsOS_MMA_Alloc signature

### Buffer allocation APIs found (liblinux.so / libMsOS.so, identical)
- `MsOS_MMA_Alloc(attr16*, name*, out{u32 addr,u32 size})` ->
  mma_alloc_internal(attr16, name, secflag=0, &handle). attr = 16-byte
  struct copied verbatim; out receives {addr,size} via strd. Uses
  /dev/mma (mma_alloc/mma_export_globalname/mma_free). Sec variant
  MsOS_MMA_Sec_Alloc uses secflag=1.
- `MApi_CMA_Pool_Init/GetMem/PutMem/Release` (weak) + 
  `CMA_Pool_CMA_Heap_Get_User_VA`, `CMA_Pool_Get_Info_From_PA` — pool
  based CMA alloc, ioctl /dev/cmapool. Struct not yet RE'd.
- NO callers of MMA_Alloc inside libapiVDEC/libapiDMX — vdplayer gets
  buffers from the MMSDK/framework layer (object [r5+0x324]), not VDEC lib.

### vdplayer Init sequence (from libvdplayer disasm @4358e1e4-4358e394)
1. MApi_VDEC_EX_SystemPreSetControl(0x2202=VPU_SECURITY_MODE, &struct)
2. MApi_VDEC_EX_SetControl(sid, cmd=20/0x14, &param)
3. MApi_VDEC_EX_Init(sid, InitParam) — InitParam buffers = VA2PA of
   framework-allocated objects ([r5+0x324]+0x30..0x68), NOT raw mmap.ini
   addresses. So stock uses framework CMA buffers whose PAs happen to
   live in the same physical regions.

### Working hypothesis for BS_BASE failure
NdecAllocator "preset buffer" likely requires the buffer to be allocated
through the kernel CMA/mma path (so it carries heap/MIU metadata the
sub-block carver checks), not just a bare physical address. Raw mmap.ini
PAs parse OK ("In: BS addr=...") but GetSubBlock/MallocStart rejects
them. NEXT: RE the 16-byte MMA attr struct (find a caller in MMSDK libs
or kernel mma_alloc ioctl) then MMA_Alloc the bitstream buffer and pass
its PA. Alternatively RE MApi_CMA_Pool_GetMem which is the dedicated
video-buffer pool API.

## 2026-12-02 (kernel alloc flow decoded) — buffers ARE registered

### PT_MMAP_GetBuffer (libmmsdk_porting.so 0x460f7a50)
Just a name->buffer-info lookup over a table populated by
PT_MMAP_Initialize (parses mmap.ini). Returns {PA,size,...} records.
NO kernel registration — confirms our raw mmap.ini PAs are the correct
values; stock uses the SAME physical regions via this lookup + VA2PA.

### Kernel MApi_VDEC_EX_V2_Init (utpa2k.ko 0x316f48) buffer registration
At 0x318288-0x3182b8 it calls _VDEC_EX_NdecAllocator_RegisterBufferInfoByInitParm TWICE:
- call1: r0=idx(stream u8), r1=r9(SysCfg), r2=0      -> registers DrvProcBuf
- call2: r0=idx, r1=r9, r2=0x100                     -> registers BitstreamBuf
Each checks ret==1 else branches to alt path (3184b0/318470).
RegisterBufferInfoByInitParm reads SysCfg[+24/28]=Bitstream,[+32/36]=DrvProc
and calls PreSetBufferInfo storing {type,addr,size} into per-allocator slot
table (global+0x2b848+idx*0x30, types 0/0x100/0x101/0x102).

### The paradox
Bitstream buffer IS registered (class 0x100) yet BS_BASE alloc logs
`FindNextBuffer: no preset buffer can be used for BS_BASE(0x100)` and
`TotalBuf(0,0)`. "Used Allocators:2" suggests TWO NdecAllocator instances —
preset buffers may land in allocator[A] while BS_BASE alloc runs in
allocator[B] (HVD vs MVD split, or per-codec). OR the AllocTask has a
separate buffer table not sharing the preset registrations.
NEXT: trace which allocator index each path uses (r0=idx at register vs
the alloc task's allocator), and whether SrcMode/codec selects a different
allocator instance. The alloc runs async in _VDEC_EX_AllocTask — its
allocator context may be initialized separately and NOT inherit presets.

## RESUME POINT (pause VDEC direct — a reprendre plus tard)

### Etat d'avancement
- tools/vdecprobe/vdecprobe.c + build.sh: MsOS_Init->UtopiaInit->
  GetFreeStream->PreSetControl(0x2303 SHAREMEM_BASE=0x8AC0000)->
  MApi_VDEC_EX_Init(mmap.ini PAs)->Play->PushDecQ->GetFrameCnt.
- Init retourne 0x0 (kernel parse tous les buffers) mais Play/PushDecQ=0x8,
  FrameCnt=0 ErrCode=0x1000002.

### Config SysConfig qui marche (kernel "In:" log)
Code=0x87C0000/0x300000 (VDEC_CPU), Frame=0x9C00000/0xAC00000
(VDEC_FRAMEBUFFER), Bitstream=0x8C00000/0x1000000 (VDEC_BITSTREAM),
DrvProc=0x8AC0000/0x60000 (VDEC_SHARE_MEM), FWBinary=0,
eFWSourceType=FLASH. VideoInfo: FILE,1920x1080,30/1,NumSizes=1,
eCodecType=H264(11),u32Version=0.
PreSetControl SHAREMEMORY_BASE=0x2303 (PAS 0x2302), param=0x8AC0000,
avant Init. DrvProcBuf OBLIGATOIRE (BBU table).

### Blocker exact
kernel [NDec][ALLOC] BS_BASE: FindNextBuffer "no preset buffer for
BS_BASE(0x100)", TotalBuf(0,0), SearchMB OK, SearchSB->GetSubBlock
MallocStart failed. FB/PB allouent OK (Used Allocators:2 Blocks:5).
Buffers ENREGISTRES via RegisterBufferInfoByInitParm(idx,SysCfg,0x100/0x0)
mais FindNextBuffer ne les matche pas -> suspicion instance d'allocateur
(2 instances, AllocTask async contexte separe).

### Fonctions kernel clefs (utpa2k.ko)
- MApi_VDEC_EX_V2_Init 0x316f48 (le vrai init, V1 Init=thin wrapper)
- RegisterBufferInfoByInitParm .text.unlikely 0x4bc (lit SysCfg+24/28 BS,
  +32/36 PB -> PreSetBufferInfo 0x2fb7d8, slot table global+0x2b848)
- FindNextBuffer .text.unlikely 0x5fc (matche preset buffers 12B entries)
- PreSetBufferInfo 0x2fb7d8, alloc log tag "MApi_VDEC_EX_V2_Init"~31560
- disasm: /tmp/utpa2k_dis.txt (54MB), /tmp/vdplayer_dis.txt (8.3MB)

### Userspace clefs (libapiVDEC.so)
- MApi_VDEC_EX_Init 0x41e85458 = thin UtopiaIoctl passthrough (SAUTE le
  setup CMA/buffer userspace)
- MApi_VDEC_EX_V2_Init 0x41e865e0 (0x4150B) = vrai setup, signature
  (r0={u32,packedIdx}, r1=VDEC_EX_V2_InitParam*) — PAS (sid*,param*)
- VDEC_EX_V2_Open/Ioctl = API publique instance (header apiVDEC_EX_v2.h)
- VDEC_EXRegisterToUtopia 0x41e94a44 (UtopiaModuleCreate(26)+ResourceReg)
- FW VPU: .vdecfw_version="MD5(controller.h)=f73ae70b..." proprietary,
  PAS dans .ko ni libs trouve; LoadCode verifie blob[6]==0x52; TEE_type=2
  -> possiblement OP-TEE. PROCHAIN BLOCAGE apres buffers.

### Headers SDK
analysis/sdk/mstar-mboot/MstarCore/bsp/napoli/include/apiVDEC_EX.h,
apiVDEC_EX_v2.h (V2_Open@1312,InitParam@~1145).

### Alloc APIs (si buffers doivent etre CMA/MMA)
MsOS_MMA_Alloc(attr16,name,&{addr,size}) liblinux.so 0x41d28068 ->
mma_alloc_internal (attr16 non RE). MApi_CMA_Pool_* /dev/cmapool.
PT_MMAP_GetBuffer=lookup mmap.ini (libmmsdk_porting.so 0x460f7a50).

## SESSION 2025-12-02 — VPU FIRMWARE = nouveau blocker (buffers+streams OK)

### Ce qui est RESOLU
- **Stream leak**: les runs vdecprobe successifs leakaient les streams VPU
  ("all vpu free streams are occupied"). Fix = REBOOT TV (rmmod utpa2k
  impossible: kdrv_xc display driver en depend). vdecprobe appelle maintenant
  MApi_VDEC_EX_Exit sur tous les chemins (Init fail inclus) -> plus de leak.
  Kernel cleanup Init-fail libere aussi proprement (FreeBBUId/NdecAllocator).
- **GetFreeStream OK** apres reboot: ->0x1 sid.id=0x4040/0x1014141.
  PreSetControl(0x2303 SHAREMEM_BASE=0x8AC0000) ->0x1 OK.
- **Buffers CONFIRMES corrects**: /config/mmap.ini VDEC regions == mes PAs:
  VDEC_CPU 0x87C0000/0x300000, SHARE_MEM 0x8AC0000/0x60000,
  BITSTREAM 0x8C00000/0x1000000, FRAMEBUFFER 0x9C00000/0xAC00000.
  NdecAllocator alloue/libere proprement (Allocators:2 Blocks:5->0).
  -> Le "BS_BASE MallocStart failed" d'avant etait un FAUX symptome:
     Init echouait au stream-check AVANT d'atteindre l'alloc buffer.
- **vdecprobe.c corrige**: E_VDEC_EX_OK=1 (etait teste !=0 = inverse),
  +FireDecCmd, +Exit cleanup, +args FW source (argv[2]=type,[3]=addr,[4]=size).

### NOUVEAU BLOCKER: VPU firmware load
Init va TOUT LE setup buffer puis echoue a:
  [VPU] 1520 Load VDEC f/w code in Normal World
  [VPU][ERR] 1524 HAL_VPU_EX_LoadCode fail!
  [HVD][ERR] Task create fail! -> MApi_VDEC_EX_Init,29012 -> ret 0(FAIL)

- TEE_type=2 = OP-TEE "Normal World"/REE path. Device: tee_mode=optee,
  SECURITY=ON, cmdline LX_MEM/LX_MEM2 reserves. bSecureModeEnable=0.
- FW source experiments (SysConfig.eFWSourceType):
    FLASH(2): FW(type:2 addr=0 size=0) -> LoadCode fail (lit flash, pas de blob)
    NONE(0):  skip load -> CheckEsReaderSupport fail (VPU pas vraiment lance)
    DRAM(1):  necessite u32FWBinaryAddr+Size = blob FW en DRAM
- LoadCode (kernel 0x365414): arg+16=FW src type; verifie blob[6]==0x52 ('R').
- FW VPU PAS un fichier: embarque dans utpa2k.ko (.rodata 1.4MB/.data 1.2MB,
  section .vdecfw_version=string seulement) OU lu d'une partition flash.
- Chemin Normal World ouvre un device (strncpy LC131) -> GetCapability -> LoadCode.
  Device name non extrait (rodata). _VPU_EX_REE_SendMBXMsg = mailbox REE<->TEE.

### Fonctions kernel FW cles
- HAL_VPU_EX_LoadCode 0x365414 (check blob[6]==0x52, copie src->dest VPU)
- HAL_VPU_EX_Init 0x365d90 (contexte InitAll inline, TEE_type branch)
- _VPU_EX_REE_SendMBXMsg 0x364a44 (mailbox REE->OP-TEE)
- HAL_VPU_EX_EnableSecurityMode / MDrv_MVD_EnableVPUSecurityMode (mode secure)
- MDrv_HVD_EX_SetVPUSecureMode, _VDEC_EX_IsSecureModeEnable
- strings .ko: set MVD3_FW_{IAP,DP,MV,SLQ}_BUF_ADR, /dev/mma, .vdecfw_version

### API legacy alternative (Meme mur FW probable)
libapiVDEC.so a AUSSI MApi_VDEC_* (non-EX, /dev/h264 legacy): Init/Play/
PushDecQ/GetNextDispFrame/ReleaseFrame/GetFwVersion. Memes champs
u32FWBinaryAddr/eFWSourceType dans VDEC_InitParam -> meme exigence FW.
/device nodes: /dev/h264(174), /dev/m4vd(139), /dev/mediacodec(244),
/dev/fw(246), /dev/mma, /dev/ion, /dev/miu, /dev/malloc.

### PISTES restantes (par cout)
1. DRAM source: extraire blob FW du .ko (.rodata/.data) -> charger a PA
   connu -> eFWSourceType=DRAM. Incertain (format/chiffrement FW).
2. OP-TEE client: TEEC invoke pour charger FW via TA secure. Très complexe.
3. Legacy /dev/h264 MApi_VDEC_Init: tester si FW path differe.
4. Software decode (libavcodec) -> GOP display: prouve display, pas VPU.
5. V2 API (Open/IOctl) via utopia instance: gererait peut-etre FW différemment.

## SESSION 2025-12-02 (suite) — OP-TEE VDEC TA cartographie

### Decouverte majeure: VDEC a une TA OP-TEE dediee
- `.ko` symbols: `vdec_uuid`@.data+0xbf680, `vdec_session`,
  `preset_vdec_session`, `mstar_vdec_teec_ctx`,
  `_MApi_VDEC_EX_V2_Send_OPTEE_CMD`@0x2ff254.
- **TA UUID = `61328cc8-8df1-4821-8901-761bb2b9115c`** (.ko .data).
- `Send_OPTEE_CMD(cmd,a1,a2)` -> `MDrv_SYS_TEEC_InvokeCmd(session,...)`.
  Ouvre session paresseusement (InitializeContext+Open si flag clear).
- OPTEE cmd IDs utilises par VDEC (call sites dans .ko):
    Init: cmd1(0,0), cmd2(buf,0x38), cmd5(buf,8)
    SetControl: cmd3(ptr,0x10)
    PreSetControl: cmd=r5(buf,0x18) [secure init]
    GetFreeStream: cmd0(buf,0x18) [si mode secure]
- => le FW VPU est tres probablement charge/configure PAR LA TA.

### Commandes PreSetControl decouvertes (dispatch .ko MApi_VDEC_EX_V2_PreSetControl 0x322ee8)
- **0x2317** = `_VDEC_EX_NdecAllocator_PreSetBufferInfo` — enregistre UN
  buffer preset. param = ptr->struct->sous-struct (pointeurs imbriques,
  sous-struct[+4]=?, [+20]=?). tag BS_BASE=0x100. COMPLEXE a reproduire.
- **0x2328** = VPU SECURITY MODE enable. param = ptr vers u32, low byte
  =mode (1=TRUSTZONE). Chaine: EnableVPUSecurityMode->
  HAL_VPU_EX_EnableSecurityMode(ecrit byte ctx+0xc5,ret 1)
  ->SetVPUSecureMode(1)->GetTEEInfo->TEE_type:
    type1=REE -> MDrv_MVD_REE_RegisterMBX+SetSHMBaseAddr
    type2=OPTEE-> memset24 + Send_OPTEE_CMD (init session secure)
- **0x2303** = SET_SHAREMEMORY_BASE (0x2300+3), param=PA bytes.
- TEE_type: 1=REE mailbox, 2=OPTEE (notre device=2).

### Resultat test 0x2328 (vdecprobe)
- `PreSetControl(0x2328, &smode=1)` -> **0x1 OK** (accepte).
- MAIS Init echoue alors a **BS_BASE alloc** (avant: passait jusqu'au FW).
  dmesg: `CMA=0 bAlloc=1 bDyn=1`, `FindNextBuffer: no preset buffer for
  BS_BASE(0x100)`, SearchMB ok, SearchSB->GetSubBlock MallocStart failed.
- => **mode secure EXIGE buffers preset/non-dynamiques** (string .ko:
  "secure mode can't support dynamic buffer"). Nos adresses mmap.ini ne
  sont PAS en CMA -> rejetes. Il faut enregistrer les buffers via 0x2317
  (ou allocation CMA via MApi_VDEC_EX_V2_Init userspace).
- `bSecureModeEnable=0` dans IsTaskSecureMode (flag tache, pas VPU flag).

### FW addr reveal
- dmesg `In: FW addr=0x087C0000 size=0x00300000` = le CODE buffer EST
  l'emplacement FW. eFWSourceType dit d'ou viennent les bytes:
  FLASH=lit flash, DRAM=copy depuis u32FWBinaryAddr, NONE=deja present.
- /dev/mem NE lit PAS 0x87C0000 ("Bad address") — region VDEC = carve-out
  protege, pas System RAM (iomem: RAM=0x20200000+/0x37100000+).
- mtdblock0-10 existent (SPI flash) mais /sys/class/mtd vide, /proc/mtd
  vide — mapping partitions non resolu.

### API V2 (voie propre, headers apiVDEC_EX_v2.h)
- `VDEC_EX_V2_RegisterToUtopia(FUtopiaOpen)` @.so 0x41e94a44
- `VDEC_EX_V2_Open(&inst,&attr)` W @0x41e94848 (attr=VerCtl{ver,size})
- `VDEC_EX_V2_IOctl(inst,cmd,args)` @0x41e945e0
- `VDEC_EX_V2_Close(inst)` @0x41e9499c
- Cmds: GET_FREE_STREAM_ID=0, INIT=1, SET_CONTROL=2, GET_CONTROL=3,
  PRE_SET_CONTROL=4, POST_SET_CONTROL=5.
- `VDEC_EX_V2_IO_Param`={StreamID*,eUserCmd,param[8],pRet}.
- `VDEC_EX_V2_InitParam` (napoli h ~1145): u32Version,eCodecType,
  SysConfig(FW/Code/Frame/Bitstream/DrvProc addrs+sizes+eFWSourceType+
  eDbgMsgLevel), VideoInfo, EnableDynaScale, bDisable*, stFBReduction.
- userspace `MApi_VDEC_EX_V2_Init`@0x41e865e0 = vrai setup CMA
  (PreSetDynamicCMA+GetRegisterBufferInfo+SetMaxCMASize) que V1 saute.
- => V2_Open+IOCTL fait le setup complet (CMA+ preset + secure) = la
  voie supportee. Stock utilise V1 mais framework fait les PreSetControl.

### Residual
- Implementer V2: Open->GetFreeStream->PreSetControl(buffer regs+secure)
  ->IOCTL INIT->Play/PushDecQ. OU reproduire structs 0x2317.
- TA VDEC = blob YCED signe, RE offline impossible; mais UUID+cmd IDs
  connus -> TEEC invoke possible une fois protocole params compris.

## 2026-12-03 — V2 probe run: Init avance mais BS_BASE = alloc CMA reel

`tools/vdecprobe/v2probe.c` (V2 API) build+push+run sur TV:
- `MsOS_Init->TRUE`, `UtopiaInit->0x34`.
- **`MApi_VDEC_EX_V2_GetFreeStream(&sid,sizeof,E_VDEC_EX_V2_MAIN_STREAM,
  E_VDEC_EX_V2_CODEC_TYPE_H264)` -> 0x1, sid.id=0x4040** (vrai stream).
- `MApi_VDEC_EX_V2_Init(&sid,&ip)` fait TOUT le setup userspace:
  NdecAllocator alloue events/tasks, `PreSetDynamicCMA 0x1`,
  `TEEmode_type=2` (Normal World), VA-translate chaque buffer
  (MS_PA2KSEG1 -> "return null va" pour tous, meme FW).
- Init retourne 0x0 mais kernel echoue: `u8Idx:1`.

### dmesg kernel (le vrai blocage)
```
[NDec][ALLOC][1] In: Codec=11 SrcMode=2 CMA=0 bAlloc=1 bDyn=1
[NDec][ALLOC][1] FindNextBuffer: no preset buffer can be used for BS_BASE(0x100)
BS_BASE TotalBuf(0,0) Ask(0x8c00000,0x1000000) MallocBuffer
BS_BASE SearchMB(0x8c00000,0x1000000) Done      <- notre buffer TRouve
BS_BASE SearchSB -> GetSubBlock -> MallocStart failed
[ALLOC][ERR] Could not find allocatable bitstream buffer (mono=1)
```
=> le kernel TROUVE notre BS buffer (SearchMB Done) mais ne peut pas le
"MallocStart" : les PAs mmap.ini ne sont PAS allouables par son
allocateur (pas dans un pool gere). Il faut des buffers alloues via le
vrai canal CMA/preset.

### Tests d'allocation
- `addr=0` partout -> "Get info error" (le driver n'auto-alloue PAS;
  exige de vraies adresses). GetFreeStream a aussi fail ce run (streams
  leak par segfault precedent -> reboot requis a chaque crash).
- Scan `MsOS_AllocateMemory(16MB, 0x76540000|pid)` pid 0-95 -> **AUCUN
  pool alloue 16MB contigu**. Les buffers VDEC ne viennent PAS du pool
  MsOS generique.
- `MsOS_InfoMemoryPool` : IDs 0x0-0x47 = "Un-used", 0x7654xxxx = "Invalid"
  -> mauvais format d'ID pour ce call.

### Decouverte cle : API CMA pool
`libMsOS.so` exporte la vraie API d'alloc contigu:
- `MApi_CMA_Pool_Init(struct*)`, `MApi_CMA_Pool_GetMem(struct*)`,
  `MApi_CMA_Pool_PutMem`, `MApi_CMA_Pool_Release`,
  `MApi_CMA_Pool_GetKernelCMAPooLUserVA`, `CMA_Pool_Get_Info_From_PA`,
  `MApi_CMA_Pool_PA_in_pool_info`.
- `MApi_CMA_Pool_GetMem(r0=poolInfoPtr)` : lit struct pool-info
  (~28B: handle@0, size@8 ldrd, @16,@20, out@24), fait
  `ioctl(fd, 0xc0205002, &req)`, ret 1=OK. Necessite un handle de pool
  obtenu via Init/GetKernelCMAPooLUserVA.
- `HAL_MVD_SetCMAInformation`/`SetMaxCMASize`/`SetCMAAllocateDone` +
  `MDrv_HVD_EX_PreSetDynamicCMA` (appele par V2_Init) gerent la CMA cote
  driver — `CMA=0` dans le log = pool CMA jamais initialisee avec memoire.

### Ou on en est
V2 GetFreeStream+Init fonctionnent jusqu'a l'allocation buffer. Reste:
(1) allouer les 4 buffers via MApi_CMA_Pool_* (ou preset 0x2316/0x2317
avec les bons tags 0x100-class) pour que MallocStart reussisse,
(2) verifier que le FW se charge (TEEmode=2 Normal World -> LoadCode,
ou OPTEE TA via cmd). Puis PushDecQ/GetNextDispFrame.

## 2026-12-03 (suite) — MPool mapping + suspend/stream-leak gotchas

### MsOS_MPool probe (v2probe)
- `MsOS_MPool_Init()` -> OK, mais `MsOS_MPool_Get(&va,&pa,&sz,0)` retourne
  TRUE avec sorties TOUTES A ZERO (56 iterations) -> la table de mapping
  est vide dans ce process. Les carve-outs doivent etre enregistres via
  `MsOS_MPool_Mapping(u8MiuSel, u32Offset, u32MapSize, bNonCache)` ou
  `MsOS_MPool_Add_PA2VARange` AVANT que PA2KSEG1/MPool_Get marchent.
- `MS_PA2KSEG1(0x87C0000...) return null va` (vu au V2_Init) = meme cause:
  les PAs carve-out ne sont pas dans la map PA->VA du process.

### GOTCHA: `reboot` via SSH = SUSPEND, pas cold boot
- `tvctl.py reboot` a mis la TV en **suspend-to-RAM** (uart: "Start to
  suspend Kernel", "Power Down", warm_boot_state=1). Les streams VPU
  leakés SURVIVENT au STR -> GetFreeStream reste 0 apres wake.
- **Wake depuis suspend**: WoL magic packet -> MAC `<MAC_ADDRESS>`
  (confirme STATUS.md). Uptime preserve (STR). ~15-20s.
- **Cold boot propre** (clear streams): `tvctl.py poweroff` (vrai power
  off) PUIS WoL -> cold boot, kernel state reset. Uptime repart a 0.
- Ne JAMAIS tester Init/GetFreeStream apres un simple wake STR: etat
  kernel preserve = streams toujours leakés.

## 2026-12-03 (fin) — Cold boot OK, streams libres, root-cause PA->VA

- **Cold boot propre** (U-Boot `reset` depuis prompt, PAS `reboot` SSH
  qui = suspend) -> `up 0 min`, `GetFreeStream -> 0x1 sid=0x4040` OK.
- MPool_Get retourne zeros meme sur cold boot -> table vide, la voie
  MPool_Get n'est pas le mecanisme.
- **HYPOTHESE ROOT-CAUSE** : `MS_PA2KSEG1(0x87C0000) return null va`
  (userspace V2_Init) = les PAs carve-out ne sont PAS dans la map
  PA->KVA du process. Si PA2KSEG1 retournait une VA valide, le kernel
  recevrait une vraie adresse buffer -> MallocStart pourrait reussir.
  Fix probable: enregistrer les ranges PA->VA via
  `MsOS_MPool_Add_PA2VARange`/`MsOS_MPool_Mapping(u8MiuSel,u32Offset,
  u32MapSize,bNonCache)` AVANT Init. libMsOS exporte:
  MsOS_MPool_Add_PA2VARange@0x43a09028, MPool_Mapping@0x43a080f8,
  MPool_Mapping_Dynamic@0x43a084e0, MPool_PA2VA@HAL 0x43a14ca0.
- A explorer: comment le stock (libmmsdk/MMAPInfo) appelle
  MPool_Mapping/Add_PA2VARange pour les regions VDEC de mmap.ini,
  et avec quels MIU/offset.

## SESSION 2026-12-04 — FW TROUVE + charge via blob embarque; blocker = sharemem/ES-reader

### Percée 1: PA->VA mappings (confirme)
- vdecprobe/v2probe appellent desormais MsOS_MPool_Mapping_Dynamic sur les
  4 regions VDEC de /config/mmap.ini avant Init: PA2KSEG1(NULL) -> VA
  valides (0xb5d10000, 0xb4cb0000, 0xaa12c000...). Hypothese PA2KSEG1
  CONFIRMEE comme cause du "null va" userspace.

### Percée 2: VPU firmware = blob embarque dans utpa2k.ko
- HAL_VPU_EX_LoadCode (ko 0x365414) disasm complet: param={dst@0,?@4,
  size@8,src@12,type@16}. Switch sur type: 2(FLASH)->ret 0 TOUJOURS,
  1(DRAM)->copy/decompress depuis src, autre(NONE=0)->chemin par defaut
  avec src LITTERAL .rodata+0x40ca8, taille copy 0x118278, src
  decompress 0xD75D0.
- Les 3 literals (0x3657b0/b4/b8) sont R_ARM_ABS32 vers .rodata ->
  blob a l'offset fichier 0x436fd8+0x40ca8 = 0x43BC80.
- Blob[0..7] = "VDEC32R2@M732200" : b[6]=0x52('R'), b[7]=0x32('2') =
  exactement le check LoadCode. GetPerf (0x3642c4) verifie magic
  "VDEC32" a +0 ET +0xe8 -> si magic: ms_VDECDecompress (FW COMPRESSE),
  sinon memcpy brut. Le blob .ko a le magic -> chemin decompress.
- Donc eFWSourceType=NONE(0) charge le FW embarque automatiquement.
  FW source DRAM possible: passer le blob (ou extrait) a PA connu,
  kernel choisit copy vs decompress via GetPerf(src).

### Résultat run fwsrc=0 (cold boot, stream OK sid=0x4040)
- PLUS de "Load VDEC f/w code in Normal World" / "LoadCode fail".
- FW decompressé, task VPU creee, mailbox commands envoyees.
- NOUVEAU BLOCKER: "Task 0 ES Reader Check timeout" ->
  HAL_VPU_EX_CheckEsReaderSupport poll GetData(0x1316)==2 pendant ~1s
  -> timeout -> "Check ES Reader Support failed!" -> Task create fail.
- Symptomes sharemem:
  * "set PA ShareInfoAddr[0] = 0xffffffff" (share info jamais enregistree)
  * "task share info offset = 0xffffffff"
  * ctl_init_done: version=0x3e907a85 statue=0x943538ac ... = GARBAGE
    (le CPU lit le control block la ou le FW ecrit -> pas au meme endroit)
  * "Send ARG 0x100000 to HVD" en boucle = attend ack FW jamais recu.
- GetSHMAddr (VPU 0x3678d4): retourne ctx[0xbd] seulement si ctx[0xc5]!=0,
  sinon 0 -> SetShareInfoAddr(taskid,0) DESACTIVE le share info.
  ctx[0xbd]/[0xc5] sont des flags bytes (strb) remplis par le chemin
  InitShareMem (HAL_HVD_EX_InitShareMem 0x35d420, memzero 0x2000 sur
  GetShmAddr(0x35b5c8)).
- Ordre suspect dans le log: SetShareInfoAddr (1088.465882) AVANT
  InitShareMem (1088.465990) -> share info enregistree avant d'etre
  ecrite? a verifier.
- NDec allocator: "Out: PB addr=0x08C00000 size=0x60000" = DrvProc place
  DANS la region Bitstream (probablement by design). "Out: FB size=0"
  a verifier (FB=0x9c00000/ac00000fourni mais Out FB size=0).
- PreSetControl SHAREMEM_BASE(0x2303)=0x8AC0000 -> ret 0x5 (pas 0x1!).

## Dec 7 — historical ES Reader run: corrected, evidence-ranked chronology

This correction supersedes only the earlier inference that selector `0x1315`
could cause a retry. It does not authorize a new run.

### Dec 7 addendum — ShareInfo/secure-setup correction

This addendum supersedes the older statements that `0x2303` fixed ShareInfo,
that the `SetShareInfoAddr` before `InitShareMem` order was suspicious, or
that `ctx+0xbd` was a flag byte. Target disassembly proves that `+0xbd` is the
VPU SHM-base word, gated by secure-mode byte `+0xc5`. The normal HVD order is
to register the per-task ShareInfo base first, then derive and clear the HVD
control block; the observed order is therefore expected.

`0xffffffff` is an explicit sentinel. HVD uses it to select its code-buffer
fallback control layout, rather than treating it as a valid ShareInfo address.
The failed probe caused this condition by acquiring a stream before enabling
secure mode, which skipped the target `GetFreeStream` TEE/OP-TEE base-acquisition
transaction. It must not be rerun with reordered calls: the missing TEE
ownership, VPU-global lifetime, cache, allocation, and teardown contracts are
still unproven.

The historical `PreSetControl(0x2303, ...) -> 0x5` is now decoded as
`E_VDEC_EX_RET_UNSUPPORTED` for the H.264/HVD route. It did not configure
HVD ShareInfo. The full current result and the exact address transformations
are in `MULTI_INSTANCE.md` and `tools/pip/VDEC_CONTRACT.md`.

| Historical observation | Static target interpretation | Confidence |
|---|---|---|
| Stream `0x4040` was acquired and firmware source `0` reached task creation. | The prototype passed stream reservation and entered late VPU task setup. | Demonstrated by the retained log. |
| VPU mailbox commands were sent, followed by `Task 0 ES Reader Check timeout`. | `HAL_VPU_EX_TaskCreate` submits `HAL_HVD_EX_SetCmd`, executes `MsOS_ReadMemory`, then calls `HAL_VPU_EX_CheckEsReaderSupport`. | Demonstrated by target disassembly. |
| The check waited for `GetData(0x1316) == 2`. | `0x1316` is an unsigned byte at HVD shared-memory `+0x1005`; zero skips the wait, otherwise state `2` is required within one second. | Demonstrated by target disassembly. |
| The log reported ShareInfo physical address and task offset `0xffffffff`, and garbage control values. | The historical path did not demonstrate a valid shared-control registration or a common CPU/VPU control location. | Demonstrated invalid value; causal link not proven. |
| The timeout followed. | Missing or invalid shared control is consistent with the VPU never publishing state `2`; it is not proof that this was the sole missing prerequisite. | Plausible, not proved. |

On success, the host reads `0x1315` (bit 3 of shared byte `+0xe5a`), optionally
clears TSP input, then stores `3` through selector `0x1112`. Selector `0x1112`
writes and flushes the same `+0x1005` byte read by `0x1316`. The target host
code recovered in this path does not write `2`; VPU/HVD firmware is therefore
the high-confidence producer after valid shared control has been installed.
The exact firmware instruction, command selector semantics, registration
operation, cache lifecycle, and first-versus-subsequent-stream differences
remain unrecovered. The former test must not be repeated or bypassed.

### Pistes suivantes (par cout)
1. Capturer le dmesg d'une LECTURE VIDEO STOCK reussie (chicken/mmplayer)
   pour comparer: FW type utilise, ShareInfoAddr value, GetSHMAddr path,
   ordre InitShareMem vs SetShareInfoAddr. Reference trace = cle.
2. RE qui remplit ctx[0xc5]/ctx[0xbd] (InitShareMem 0x35d420 suite) et
   pourquoi l'ordre semble mauvais -> peut-etre un PreSetControl manquant
   (SHAREMEM_BASE ret 0x5 = rejet?) ou un champ InitParam non rempli
   (u32DrvProcBufAddr sharemem? VlcBinarySrcAddr?).
3. Vérifier layout SysConfig: kernel a affiche Drv=0x8c00000 (pas notre
   0x8AC0000) -> soit by-design (PB dans BS), soit offset decode
   different. Comparer avec ce que stock vdplayer ecrit (sp+0x28..0xa0
   dans libvdplayer 0x4358e298+).
4. V2 API (v2probe): bloque plus tot sur RegisterBufferInfo — la voie
   V2 exige buffers enregistres (RegisterBufferInfoByInitParm); peut
   contourner tout ce chemin V1. A retester avec les mappings MPool OK.

## 2026-12-05 — mdmp pad output is not the continuous VPU frame stream

Static analysis in the existing Ghidra project and a read-only runtime
check resolve the apparent appsink/dfbvideosink discrepancy.

- `libgstmdmp.so` has a normal GStreamer output path. Its pad-management
  function creates `GstBuffer` objects, assigns raw-I420 caps, and pushes
  them downstream with `gst_pad_push`. This code has no VDEC framebuffer
  mapping, VPU-frame callback, surface descriptor, or copy from a decoded
  frame. It is a synthetic notification/preroll path around the service
  pipeline, not the continuous video plane.
- `libgstdfbvideosink.so` is also an ordinary GStreamer consumer. Its
  `gst_dfbvideosink_show_frame` receives a `GstBuffer`; with an external
  DirectFB surface it locks that surface and performs a CPU `memcpy`.
  It does not expose a proprietary VPU-frame pull API and cannot recover
  frames that mdmp did not push.
- Consequently, the two I420 buffers observed by `mdmptap` are not a
  usable continuous decode stream. Replacing appsink with dfbvideosink,
  fakesink, or fdsink cannot turn those notifications into decoded frames.
  `fdsink` remains prohibited because its previous run crashed TVOS.
- A no-source-switch control run (`NOSWITCH=1`, no RAM patch) kept HDMI3
  untouched and failed cleanly at `MM_CreateMediaItem`; appsink received
  zero buffers. This confirms that the current MMPlayerService client path
  remains coupled to its source/display admission policy. No kernel error
  or TVOS crash was observed.

Mali supports GLES2, `EGL_KHR_image`, `GL_OES_EGL_image`,
`GL_OES_EGL_image_external`, `EGL_MST_platform_directfb`, and the private
`EGL_MST_image_native_buffer`; its build identifies a DirectFB/DMA-BUF
variant. This is useful only after obtaining a supported native-buffer
descriptor. No such descriptor is present in mdmp's GstBuffer path, so it
does not establish a VDEC-to-EGL zero-copy route. The safe next RE target
is the MMPlayerService/vdplayer presentation callback or the proper
VDEC/CMA allocation and frame-release interface.

## 2026-12-05 — MMPlayer video-buffer query is scalar metadata, not an export

The MMPlayer IPC ABI was traced statically from the client through the TVOS
service into MMSDK. `BpMMPlayer::MM_GetVideoDataBufferInfo` submits Binder
transaction `0x18` with an item id and an 8-bit selector. Its reply contains
exactly two `int32` values: one scalar output and the status. It carries no
file descriptor, native-buffer object, surface handle, or frame-release
token.

`MMPlayerService::Client` accepts selectors below 20 and dispatches to the
per-item service object. `MSrv_MM_PlayerInterface::MM_GetVideoDataBufferInfo`
then calls `MMSDK_ES_GetDataBufferInfo(item, selector, &value)`. The MMSDK
front end validates a media-item slot and forwards the request to that
item's player implementation. Thus the API may document useful decoder
buffer attributes, but its fixed scalar ABI cannot itself provide a
continuous VDEC-to-EGL frame transport.

No live call was made: selector meanings, valid player state, and any
possible side effects remain to be recovered from the implementation. A
future query-only probe must use a service-created item and verified
selectors; it must not infer that a returned address is safe to map or
access.

## 2026-12-05 — vdplayer confirms the service consumes frame information

`libvdplayer.so` calls `MApi_VDEC_EX_GetDecFrameInfo` and
`MApi_VDEC_EX_GetDispFrameInfo` while driving the normal decode state
machine. The returned structures are copied into service-visible status
fields (two 32-bit values and three 16-bit values in the display-info path)
for presentation/state reporting. The caller does not receive a frame
pointer, DMA-BUF, EGL resource, or release token from either path.

The underlying `libapiVDEC.so` does expose the more relevant direct APIs:
V2 frame-info retrieval, `MApi_VDEC_EX_ReleaseFrame`, and V2 capture/display
operations. These are the correct next static target for a standalone
decoder, because they may define the buffer ownership and release contract
that the service deliberately hides. They must be recovered and exercised
only with correctly initialised VDEC-owned buffers; no service frame or
physical address may be borrowed.

## 2026-12-05 — VDEC V2 has a managed frame-descriptor lifecycle

`_MApi_VDEC_EX_V2_GetDispFrameInfo` obtains a hardware frame record from the
HVD/MVD/MJPEG backend and normalises it into a caller descriptor.
`_MApi_VDEC_EX_V2_ReleaseFrame` validates that descriptor's stream, buffer
index, and frame identity, decrements tracked reference counts, and only then
calls the matching HVD/MVD/MJPEG free-frame operation. Invalid or stale
identities are rejected.

This is the first identified interface with the required ownership model for
continuous retrieval. It is not yet a GPU export: recover the matching V2
acquisition call, descriptor layout, cache rules, and import/copy mechanism.
Do not query or release frames belonging to MMPlayerService, and do not map
descriptor values as physical memory.

## 2026-12-05 — independent V2 audit: allocator contract before ES-reader retry

The former `v2probe` runtime path has been retired. It registered stock VDEC
carve-outs with `MsOS_MPool_Mapping_Dynamic` and fed their fixed physical
addresses to VDEC. That is neither an owned allocation nor a valid CPU/VPU
shared-memory contract, and it must not be used by an independent decoder.

Static analysis corrects one older ambiguity: `MApi_VDEC_EX_V2_Init` at
`0x41e865e0` accepts `VDEC_EX_V2_StreamId *` followed by
`VDEC_EX_V2_InitParam *`. It reads the packed id from `StreamId.u32Id` at
offset 4, exactly as defined by the SDK. The former failure was therefore a
resource/context failure, not an incompatible call shape. The initializer
creates allocation tasks, configures HVD/MVD, and calls `MsOS_PA2KSEG1` for
the CPU-visible VPU control/shared-memory path. A shared-memory PA alone is
insufficient: its allocation must be registered for the current process.

`liblinux.so` identifies the candidate supported allocation path.
`MApi_CMA_Pool_Init` uses `/dev/cmapool` ioctl `0xc0285000`; on a successful
map-capable pool it calls `MsOS_MPool_Add_PA2VARange` itself.
`MApi_CMA_Pool_GetMem` then uses ioctl `0xc0205002`, and `PutMem` uses
`0xc0185003`. This is materially different from an application mapping a
guessed or stock PA. The exact pool identifier, allocation-request fields,
and teardown requirements remain unrecovered, so no CMA call was made on
hardware.

This leaves the `ES Reader Check timeout` unresolved but bounded: do not
retry it until all VDEC buffers and the shared control area are allocated,
mapped, and released by the CMA-pool contract. Reusing the stock carve-outs
or attempting to repair the VPU control block with a static PA is unsafe.

## 2026-12-05 — V2 acquisition/release wire contract and Mali import boundary

`_MApi_VDEC_EX_V2_GetNextDispFrame` fills a caller descriptor after obtaining
the backend display record. The shipping library uses a packed 42-byte wire
layout: luma PA 0, chroma PA 4, timestamp 8, IDs 12/16, pitch/width/height
20/22/24, frame-type 26, field-type 30, firmware private data 34, and display
queue index 38. The last two fields are required: `ReleaseFrame` validates
them against its per-stream queue before it decrements ownership and calls the
HVD/MVD/MJPEG free-frame method. The acquired descriptor must remain unchanged
until GPU work has completed, then be released exactly once by its decoder.

The SDK C declaration does not reproduce this packing with the host compiler,
so `tools/vdecprobe/v2probe.c` now records the recovered wire form only as an
ABI audit. It has no physical mapping, stream acquisition, VDEC init, or
frame-release path. The legacy `vdecprobe` executable now fails closed before
its fixed-address mapping or foreign-stream release code. Both ARM builds
succeed; neither executable was deployed or run.

Mali's `EGL_MST_image_native_buffer` accepts a separate native-buffer object,
not a `VDEC_EX_V2_DispFrame`. Its checked fields are version `0x100` at 0,
flags at 4, a driver-table format at 8, width/height/stride at 12/16/20, and
backing fields through offset 40. The physical-import branch passes the
fields at 24 and 32 through its page-alignment helper; flag bit 2 instead
selects an existing Mali/UMP-handle path using offset 40. It does not derive
a DMA-BUF, frame token, or plane description from a VDEC descriptor.

Zero-copy remains possible only after independently-owned VDEC frames expose
the allocation and synchronization information required by that descriptor.
The controlled-copy fallback likewise requires a CMA-provided CPU mapping and
cache contract; luma/chroma PAs must never be mapped directly. No EGL import
or copy test is safe yet.

## 2026-12-05 — CMA pool contract: exact envelopes, incomplete authority

The SDK copy does not contain the stock `/dev/cmapool` driver source. Static
analysis of the matching `liblinux.so` nevertheless recovers the user-space
ABI exactly enough to reject invented requests:

| Operation | ioctl | payload | library marshalling |
| --- | --- | --- | --- |
| pool init | `0xc0285000` | 40 bytes / 10 words | request: pool ID at word 0, flags at word 1; result words 0, 2, 6, 7, and 8 are copied to caller offsets 28, 32, 40, 44, and 48 |
| allocate | `0xc0205002` | 32 bytes / 8 words | quantity at 0/1, request word at 3, fixed `0x1000` alignment at 4, returned pool handle at 6, flags at 7 |
| return allocation | `0xc0185003` | 24 bytes / 6 words | pool handle at 0; caller words at offsets 8, 12, and 16 become payload words 2, 3, and 4 |
| release pool | `0x40045004` | 4 bytes | returned pool handle |

`GetMem` accepts an ioctl success only when the returned allocation flags have
bit 2 set; only then does it copy driver word 2 to caller offset 24. The
binary does not establish whether that word is a PA, bus address, offset, or
opaque token, so it must not be used as any of those. `Init` keeps a
process-local table of at most ten map-capable pools. Its flag bit 0 selects
`mmap(PROT_READ|PROT_WRITE, MAP_SHARED)` and MPool PA-to-VA registration;
flag bit 1 selects the MPool cached/non-cached attribute inversely to the
library's `bNonCache` argument. `Release` removes the registered range and
unmaps it, but does not prove that outstanding allocations were returned.
Correct order is consequently: stop VPU/GPU access, return every allocation,
then release the pool.

The related PA-info (`0xc0285005`), user-VA (`0xc0105006`), and user-page
unmap (`0xc0085007`) requests are also recovered by size, but their driver
field semantics are not. No per-allocation cache flush/invalidate is present
in these wrappers. The mapping attribute alone is not a cache-coherence
protocol; a CPU-write-to-VPU and VPU-write-to-CPU hand-off still needs a
vendor-proven synchronization operation. This remains a hard blocker.

Static analysis of the stock `utpa2k.ko` makes the VDEC relationship more
precise. Its dynamic-CMA allocation callback polls HVD/MVD allocation and
release status, receives allocation information through private driver calls,
and supplies it to the internal NDEC allocator. V2 initialisation retrieves
registered buffer information for class 1 (main) and class 3 (backward), then
sets its maximum CMA sizes. The function named
`_VDEC_EX_NdecAllocator_CMAPoolSelect` accepts only selector 3, but this is
an internal buffer-class selector, not evidence that CMA pool ID 3 is valid
for `/dev/cmapool`. The module imports the four CMA wrapper symbols weakly,
yet the recovered allocation callback does not make a direct user-pool call.

This explains why a guessed `MApi_CMA_Pool_Init` sequence cannot yet repair
the ES-reader timeout: VDEC needs the driver-mediated allocation state and
its VPU shared/control-memory registration, not merely a user process that
can open a pool. The missing driver source or a fully decoded, safe vendor
caller is required before a live allocation-only experiment. Until then,
`tools/vdecprobe/cma_contract.c` is deliberately an offline marshalling
self-test: it opens no device and cannot allocate, map, initialise VDEC, or
release a frame.

## 2026-12-06 — CMA private headers confirm the target wrapper wire ABI

The public Amazon T22 Linux 4.9 MStar tree supplies the previously missing
`mdrv_cma_pool_io.h` and `mdrv_cma_pool_st.h`. Its 32-bit New-Utopia
structures exactly reproduce the target `liblinux.so` requests: 40-byte
`cma_heap_info`, 32-byte `cma_alloc_args`, and 24-byte `cma_free_args`, with
the INIT/ALLOC/FREE/RELEASE ioctl values already recovered from the binary.
T31 supplies the matching CMA driver implementation and M7322 configuration.

This is strong ABI evidence, not an authorisation to call the driver. The
T22 source is a different product/SoC tree, although both it and the target
stock kernel are Linux 4.9.44-era builds. Heap IDs are configured at boot,
and the source does not prove
the target's VDEC HVD/MVD callback installation or CPU/VPU cache handoff.
The ES Reader timeout remains blocked on that missing VDEC-specific state.
See `analysis/research/source_inventory/MEMORY.md` for provenance and limits.

## 2026-12-06 — independent PIP code is fail-closed at the VDEC boundary

`tools/pip/` is now the reusable application boundary for the proposed
independent pipeline. Its Annex-B parser validates the presence of SPS, PPS,
and VCL NAL units without sending data to hardware. Its CPU frame queue has an
explicit application-owned release callback and intentionally contains no
physical address, MIU offset, VDEC descriptor, or service handle. The
host-only self-test validates both components; the soft-float ARM build
compiles with the TV DirectFB ABI. Neither build was deployed or executed on
the TV.

The normal application path parses an elementary stream and then refuses to
initialise VDEC. The gate is not an allocator substitute: it prevents opening
`/dev/cmapool`, VDEC, MIOMAP, XC, or MMPlayerService before a target-specific
standalone contract proves heap identity, HVD/MVD callback setup, CPU/VPU
shared-control registration, cache synchronization, frame acquisition, and
exactly-once release. Therefore it cannot repeat the former ES Reader test or
borrow any stock decoder resource.

This establishes a safe insertion point for a future V2 backend, but does
not solve `ES Reader Check timeout`. The next static target remains the
constructor's allocation/callback registration path, not a guessed CMA pool
request or a raw VDEC memory mapping.

## 2026-12-06 — stock constructor transaction and V2 CMA callback gate

The stock H.264 constructor in `libvdplayer.so` was re-read from its call
site at virtual address `0x4358e11c`. This is static evidence from the
pulled stock binary, not a call recipe. It establishes the following order
before the constructor invokes `MApi_VDEC_EX_Init`:

1. `MApi_VDEC_EX_GetFreeStream` obtains a stream ID, using the constructor's
   selected main/sub stream type and codec.
2. A conditional `MApi_VDEC_EX_SystemPreSetControl(0x2202, ...)` is issued.
   The exact condition and parameter are constructor state, so this must not
   be copied as a guessed security setting.
3. A local wrapper is called with selectors `0x300` and `0x301`. Its first
   branch calls `MApi_VDEC_EX_PreSetControl(stream, 0x2318, ...)`. Its second
   branch calls raw preset `0x2319` only when two fields in the framework
   allocation record are non-zero, with a local structure whose first word is
   `0x201`. Later target tracing recovered the wrapper mapper: these are
   **legacy EX** values `CAL_FRAMERATE` and `SET_BUFFER_INFO`, translated to
   direct V2 `0x2319` and `0x231a`. Direct V2 `0x2318` is instead
   `PRESET_STC`. The target parameter structures and lifetime remain
   incomplete, so no value may be replayed.
4. `MApi_VDEC_EX_SetControl(stream, 20, ...)` precedes init.
5. The call site clears 0x8d bytes and constructs the init record. Firmware
   and code addresses both come from one framework VA/size pair; frame,
   bitstream, and driver-process fields come from further framework VA/size
   pairs after `MsOS_VA2PA`; the driver-process size is literal `0xf000`.
   The VLC section remains zero in this H.264 path. It sets source mode and
   timestamp type to `2`, then calls `MApi_VDEC_EX_Init`.

This corrects the former comparison with `vdecprobe`/`v2probe`: those probes
passed fixed stock carve-out addresses and did not demonstrate the
constructor's allocation owner, VA-to-PA registrations, conditional presets,
or media-framework state. The observation does not authorise reuse of the
stock buffers; it explains why matching only the public init struct did not
establish the VPU context required by ES Reader.

The target module adds a second concrete dependency. `utpa2k.ko` exports
`MApi_VDEC_EX_V2_Init` at raw ELF address `0x00316f48` and contains the local
`_VDEC_EX_AllocateCMAActionCallBack` at `0x0030183c`. Static references from
two V2-init paths install that callback with event mask `0x00020000`; the
public M7322 header identifies that mask as `E_VDEC_EX_EVENT_DEC_CMA_ACTION`.
The callback exchanges allocate/release status and allocation data with
`MDrv_HVD_EX_*CMA*` and `MDrv_MVD_EX_*Allocate*` methods, then mediates the
NDEC allocation classes. It is not evidence that a standalone application
may substitute arbitrary `MApi_CMA_Pool_*` calls.

The remaining, test-blocking gaps are precise: identify the configuration
that enables this V2 callback branch; recover the owner that creates the
constructor's CPU/VPU shared records; prove its pool/heap choice, CPU mapping,
cache hand-off, and HVD/MVD release order; and recover the parameter layouts
and lifecycle for legacy presets `0x2318` and `0x2319`. Only then
can an allocate/init/release-only hardware procedure be proposed. No VDEC,
CMA, mapping, or TV test was performed during this analysis.

## 2026-12-06 — resource record is injected upstream of `libvdplayer`

Further static tracing identifies the immediate owner boundary for the
framework resource record consumed by the H.264 constructor. Internal
`libvdplayer.so` routine `0x43588738` stores its non-null `r0` argument in a
global constructor context at offset `0x324`. It has direct call sites at
`0x4356c6d8` and `0x43576c54`. In the first path, the argument is an internal
framework record. In the second, the caller first invokes `0x4357f8f0` and
`0x4359e8a4` on the record, then stores it through the same setter.

`0x4357f8f0` copies multiple record address/size fields into framework state
and derives fixed-offset subregions. This is a registration/consumption path:
there is no allocator call in it. The constructor at `0x4358e11c` later reads
the `+0x324` pointer and converts its selected VA fields with `MsOS_VA2PA`
while assembling the 0x8d-byte init record.

The import table of this stock library includes ordinary `malloc`, `realloc`,
and `free`, but has no `MsOS_MMA_Alloc` and no `MApi_CMA_Pool_*` symbol.
Accordingly, `libvdplayer.so` is a consumer of a framework-provided resource
record, not evidence of a standalone CMA allocation mechanism. The remaining
owner to recover is the upstream framework producer of the record. It must
be shown to create, register, synchronize, and retire each resource before
any VDEC initialization test is safe. No active VDEC/CMA test was run.

## 2026-12-06 — upstream MMap aggregation and dynamic-CMA reference

Target `libmmsdk.so` imports `PT_MMAP_GetBuffer` and `PT_MMAP_FreeBuffer`.
Target `libmmsdk_porting.so` implements the former at `0x460f7a50`, returning
a fixed 0x38-byte MMap metadata record prepared by `PT_MMAP_Initialize`; it is
not a CMA allocator. `libmmsdk.so` routine `0x450c806c` fills a larger
aggregate with those records for IDs 26, 7, 6, 4, 0, 2, 5, 3, 1, and 31.
Routine `0x450c8b74` releases matching slots. Its direct caller at
`0x450ce540` first allocates 0x24 bytes and separately supplies the aggregate.
This demonstrates framework resource-table setup and teardown, but not that
the aggregate is the `libvdplayer` context+0x324 record, nor that it provides
an independently usable VDEC allocation. Numeric MMap ID names are not
inferred from string order.

Amazon T1 UTPA2 commit `30772ada19cadc785c896987c13c026a830b95f6` is only a
cross-family source reference. Its `api/vdec_v3/apiVDEC_EX.c` registers
`E_VDEC_EX_EVENT_DEC_CMA_ACTION` for H.264/HEVC only when dynamic CMA is
enabled. The callback obtains allocation/release requests from HVD, uses an
already initialized pool handle, calls `GetMem`/`PutMem`, translates a MIU
offset, and reports the result back to HVD; its NDEC branch uses allocator
block records instead. The target's corresponding configuration, structures,
pool identity, ownership, and cache protocol are not demonstrated. This adds
requirements to the ES Reader gate; it does not permit a CMA or VDEC test.

## 2026-12-06 — multi-instance arbitration is real but not a safe API boundary

Target `utpa2k.ko` contains `MApi_VDEC_EX_V2_GetFreeStream` (`0x00324238`),
HVD/MVD free-stream routing, `HAL_VPU_EX_GetFreeStream` (`0x003658f0`), and
the corresponding rollback/release routine. This establishes that the vendor
stack manages stream IDs; it does not establish a safe external client.
The VPU generic-N bookkeeping scans 16 slots, while the exact M7322 T31 public
header configures two decoder records. These are implementation/configuration
limits from different evidence layers, not a CHiQ concurrency guarantee.

The shared-memory result was refined at the same time. Target `liblinux.so`
implements a named 480-entry userspace SHM table using `/dev/semutex`, platform
ioctls, and `mmap`; lookup requires the exact original object size and its
`FreeId` is a success-only stub. The module has a separate mutexed SHM registry
with real kernel allocation/free semantics. Matching `MsOS_SHM_*` names do not
prove a cross-layer ownership lease, so neither reservation nor exit may be
used to probe TVOS while it is live.

`libmmsdk.so` dynamically depends on `libvdplayer.so` and imports
`MApp_MediaCodec_Initialize`/`Destroy`; it also names VDP/VDEC resource
classes. This makes constructor middleware the highest-value static target for
the unknown resource-record producer. The existing scalar MMPlayer buffer-info
IPC and PiP control libraries still do not provide an owned decoded-frame
export. Full evidence and architecture comparison: `MULTI_INSTANCE.md`. No
runtime action occurred.
