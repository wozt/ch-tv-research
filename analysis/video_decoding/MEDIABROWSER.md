# MediaBrowser (MSrv_MediaBrowser) — RE notes

Goal: play video via the STOCK media stack instead of raw VDEC.
`chicken` (stock player) drives `MSrv_MediaBrowser` from
`libmsrv_mmbrowser_ipc.so` — a SELF-CONTAINED media-management layer that
wraps `libmsrv_mmplayer_ipc.so` (the real decode+display engine).

## Library
`analysis/video_decoding/mmplayer/libmsrv_mmbrowser_ipc.so` (~1MB). NEEDED deps (all on
stock TV): libsmaf, libfreetype, libdirectfb-1.4, librt, libpthread,
libdirect-1.4, libusbmassstoragemanager, libmdroid, libtvmanager,
libpvrmanager, libmsrv_mmplayer_ipc, libiconv, libmuf, libstdc++, libm,
libc, libgcc_s. Self-contained: Init() news up MediaDatabase, MediaDrive,
MediaDevice, MediaSubtitle, MediaFilePlayer{Movie,Music,Photo},
MediaMessageQueue and spawns mediaBrowserThread — NO remote binder
service needed (the "ipc" lib is usable in-process).

## chicken usage (analysis/stock/stockbin/chicken, call sites)
- `DMPlayerFrame::MMBrowser` global holds the instance.
- 0x1ac478: `new MSrv_MediaBrowser()` — object size 0x290 (656 bytes),
  ctor `_ZN17MSrv_MediaBrowserC1Ev`.
- optional `setPvrManager(sp<PvrManager>)`, `setUsbMassStorageManager(...)`.
- 0x1ac654: `MMBrowser->Init(&stInit)` — stInit = 176-byte struct at fp-0xc8.
- `SetDisplayWindow(type,x,y,w,h)` / `SetPreviewWindow(type,x,y,w,h)` /
  `SetDisplayAspectRatio` — claim a display rect per media type.
- `PlayNextFile(type)`, `BeginPreview(type)`, `StopPreview(type)`,
  `ChangeDrive`, `EnterFolder`, `GetFileInfo`, playlists, resume DB, etc.
  (~100 methods). Media type enum EN_MEDIA_BROWSER_MEDIA_TYPE.

## ST_MEDIA_BROWSER_INIT layout (~0xb0 = 176 bytes, from chicken @1ac210)
memset(0) then:
- +0x00..+0x10 : five u32 = 17 (0x11)   [per-type marker/version?]
- +0x14 : u32 = 1000
- +0x18 : u32 = pathconf(path) result or 1024   [block/buffer size]
- +0x1c : u32 = 3000
- +0x20 : u32 = 5000
- +0x24 : u32 = 32
- +0x28 : u32 = 5000
- +0x2c..+0x34 : u32 = 0 (padding)
- +0x38 : u32 = 1366      (0x556)
- +0x3c : u32 = 768       (0x300)
- +0x40..+0x60 : u32 pairs {456,256} x4 then 256  [per-type buf/cfg]
- +0x64..+0xa4 : const char* ext[17] — FILE EXTENSION LISTS per media type:
    +0x64 "BMP"  +0x68 "JPG;JPEG;JPE;MPO"  +0x6c "PNG"  +0x70 "GIF"
    +0x74 "MP3"  +0x78 "M4A;AAC;AC3"       +0x7c "WAV"  +0x80 "PCM"
    +0x84 "WMA;PYV" +0x88 "OGG"            +0x8c "FLAC"
    +0x90 "WMV;PYV" +0x94 "MPG;MPE;VOB;DAT;BUK;MPEG"
    +0x98 "TS;TP;TRP;M2TS;SSIF"
    +0x9c "AVI;MP4;DIV;MOV;MKV;DIVX;FLV;ASF;3GP;WEBM"
    +0xa0 "RM;RMV;RMVB"  +0xa4 "#x&aadd**TXT" (subtitle/text, odd encoding)
- tail fields ~+0xa8..+0xac may be 2 more ptrs/paths.
The extension strings let MediaBrowser classify files by type; the
movie group (+0x90..+0xa0) covers MP4/MKV/TS/etc = our target.

## Plan for minimal client
C++ prog: dlopen libmsrv_mmbrowser_ipc.so (+LD_LIBRARY_PATH to stock libs),
`new MSrv_MediaBrowser()` (656B), build ST_MEDIA_BROWSER_INIT replicating
chicken's values, `Init(&st)`, `SetDisplayWindow(MOVIE,x,y,w,h)`,
`PlayNextFile(MOVIE)` after ChangeDrive/EnterFolder to a media dir, or a
direct file path API. Iterate on TV.

## 2026-12-02 — mmbtest probe + dependency/bootstrap wall

Built tools/mmbtest/mmbtest (soft-float/armel, same recipe as vdecprobe,
--export-dynamic). dlopens libmsrv_mmbrowser_ipc.so and calls
MSrv_MediaBrowser::{ctor,Init,SetDisplayWindow,PlayNextFile}.

### ST_MEDIA_BROWSER_INIT (chicken @0x1ac210, ~176B) — CONFIRMED layout
- +0x00..+0x10 five u32=17; +0x14=1000; +0x18=1024; +0x1c=3000;+0x20=5000;
  +0x24=32;+0x28=5000; +0x2c..+0x34=0; +0x38=1366;+0x3c=768;
  +0x40..+0x60 u32 pairs {456,256}; +0x64.. ext[17] char* lists
  (BMP/JPG/PNG/GIF/MP3/M4A-AAC-AC3/WAV/PCM/WMA-OGG-FLAC/WMV/MPG/TS/
  AVI-MP4-.../RM/TXT); tail +0xa8=3,+0xac=1. Replicated in mmbtest.c.

### Dependency resolution (iterative, all in /mslib)
- libMMAPInfo.so lives in /config (NOT /mslib). LD_LIBRARY_PATH needs
  /mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/lib:/mslib/mm.
- libpvrmanager.so has UNDEF AsBinderWrapper -> provided by
  libtvoscommon.so, which itself needs RefBase::incStrong -> libmdroid.so.
  ORDER MATTERS: preload libmdroid.so BEFORE libtvoscommon.so.
- mmbrowser NEEDs ~40 manager libs (chicken links them all directly).
  Preloading the full chicken NEEDED set (RTLD_NOW|RTLD_GLOBAL) resolves
  every symbol EXCEPT app-provided globals.
- App globals chicken defines (BSS, exported): pFactoryManager,
  pAudioManager, pPvrManager (+ probably more). Provided as NULL in
  mmbtest via --export-dynamic -> dlopen gets PAST symbol resolution.

### BLOCKER: dlopen crashes in ld-2.18.so (NULL deref @0x0)
After all managers preloaded + pFactoryManager/pAudioManager/pPvrManager
exported, `dlopen(libmsrv_mmbrowser_ipc.so)` SEGFAULTS inside the dynamic
linker during load (core_dump.PID.gz, fault addr 0x0). RTLD_LAZY same.
Cause: mmbrowser NEEDs libdirectfb-1.4/libdirect-1.4/libmuf/libiconv/
libtvmanager/libmsrv_mmplayer_ipc — DirectFB/UI libs whose constructors
expect a real display/session + initialized manager singletons. This is
the file-BROWSER layer (OSD, playlists, drives), NOT the decode engine.
Replicating chicken's full app bootstrap (new+connect ~40 manager
singletons to binder services) is required -> not worth it.

## libmsrv_mmplayer_ipc.so = the REAL decode engine client (light deps)
- Only 9 NEEDED; undef = MsOS/MDrv (utopia) + strzcmp16 + __android_log.
  NO manager singletons. Self-contained binder IPC client.
- Service: binder "mmplayer" (descriptor mstar.IMMPlayerService /
  mstar.IMMPlayer). MMPlayer::getMMPlayerService() -> defaultServiceManager
  ->getService retries ~3x (usleep 40ms) building String16 name.
- MMPlayer::connect() -> IMMPlayerService->connect(IMMPlayerClient binder).
- Rich API on MSrv_MM_PlayerInterface / MMPlayer: MM_CreateMediaItem,
  MM_Initialize(_APSelect), MM_PushPayload(Partial), MM_SetDisplayRectangle,
  MM_BeginPreview, MM_Play, MM_SetFileProcessInfo, demux/subtitle/DRM...
- The lib encapsulates Parcel marshaling -> we call C++ methods only.
  BUT needs correct C++ object construction (no headers in SDK) + the
  "mmplayer" binder service must be registered (hosted in SystemService/
  appmgr on stock).

## KEY REALIZATION (from media-player-audit.md)
Stock decode engine = libvdplayer.so (SAME vdplayer RE'd for VDEC!) +
libOMX.MStar.so behind binder service mstar.mmplayer
(libmmplayerservice.so). So "stock decode" uses the SAME MApi_VDEC_EX
underneath — the ONLY difference vs our probe is vdplayer's correct
userspace buffer/CMA setup. => Fixing VDEC probe = fixes BOTH paths.
MediaBrowser path adds DirectFB+manager bootstrap on top for no decode gain.

## gst-launch-0.10 + libgstmdmp.so exist in analysis/video_decoding/mmplayer/ (prior pull)
GStreamer mdmp plugin path was pulled Dec 1 but not pursued. Possible
lighter decode route IF gst-launch-0.10 runs on TV (not in PATH earlier).

## 2026-12-02 (suite) — GStreamer path DISCOVERED on TV

TV HAS a full GStreamer 0.10 install: /mslib/gstreamer-0.10/bin/
(gst-launch-0.10, gst-inspect-0.10, playbin, decodebin) + plugins in
/mslib/gstreamer-0.10/. NOT on PATH — call by absolute path.
Env needed: GST_PLUGIN_PATH=/mslib/gstreamer-0.10,
LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/lib.
Some plugins fail to load (libssl.so.1.0.0, libcrypto.so.1.0.0,
libmad.so.0 missing) — harmless, not needed for video.

### Elements
- mdmp (libgstmdmp.so) = "MStar Digital Media Player": SINK accepts
  CONTAINERS directly (video/quicktime=MP4, x-matroska=MKV, mpegts=TS,
  mpeg=PS, x-msvideo=AVI, x-flv, webm, x-ms-asf + audio mp4/m4a/wav/mp3/
  ac3/flac). SRC pads video_src%02d/audio_src%02d = ANY (decoded raw).
  = demux+decode in one element. Props: rect-x/y/width/height, rect-set,
  zoom-view, move-direction (display window control).
- mvds/mads (libgstmdmpes.so) = ES decoders: mvds SINK takes
  video/x-h264-es, x-h265, mpeg-es, mpegts-es, divx-es, vc1-es, vp9-es,
  realvideo, jpeg... SRC = video/x-raw-yuv. mads = audio ES decoder.
- dfbvideosink (libgstdfbvideosink.so) = DirectFB video sink (yuv/rgb).
- NO qtdemux/avidemux/tsdemux/mpegpsdemux/h264parse — mdmp IS the demuxer.
- playbin present; decodebin present.

### Pipeline test results (test.mp4 = h264+aac, testva.mp4 = h264 only,
test.h264 = raw annex-B 57KB)
- `filesrc ! video/quicktime ! mdmp ! video/x-raw-yuv ! dfbvideosink`:
  pipeline BUILT + decode initialized (MM_Initialize OK, Use Multi
  Pipeline, PREROLLED, PLAYING, moov/ftyp parsed) -> dfbvideosink FAILED
  "Failed initializing DirectFB system" (DirectFB single-owner; stock UI
  holds display). => decode works, display sink blocked.
- `... mdmp ! video/x-raw-yuv ! fakesink` and `playbin video-sink=fakesink
  audio-sink=fakesink`: reaches PLAYING, parses MP4, "Start feeding data",
  then SIGSEGV @0x4 (NULL deref) in gst-launch. Same for video-only.
- `filesrc ! video/x-h264-es ! mvds ! video/x-raw-yuv ! fakesink`: caps
  set OK (gst_mvds_set_caps sees video/x-h264-es) but not-negotiated +
  same SIGSEGV @0x4.
- autovideosink: "Failed to find a usable video sink" (only dfbvideosink
  exists and it can't init).

### KEY: mdmp/mvds do NOT use VDEC_EX
No VDEC/VPU/HVD messages in dmesg during gst runs. They use a DIFFERENT
decode engine (likely /dev/h264 classic or OMX), unrelated to the
MApi_VDEC_EX path in vdecprobe. The @0x4 crash is in THAT path.

### Blockers for gst path
1. SIGSEGV @0x4 at PLAYING on every decode attempt (mdmp AND mvds) —
   NULL deref, probably missing display/output surface or decoder init.
   NOT the VPU stream exhaustion (different engine).
2. No working videosink: dfbvideosink can't init DirectFB because the
   stock UI owns the display. For frame EXTRACTION need appsink client
   (raw YUV off the pad) — gst-launch fakesink doesn't pull/dump frames.

### Next ideas
- appsink-based custom client to pull raw YUV from mdmp/mvds pad ->
  feed our GOP/DirectFB display (bypasses videosink entirely).
- Debug @0x4 via core/gdb to see if it's display-surface or decoder.
- dfbvideosink DirectFB init — maybe needs same init our GOP apps do.

## 2026-12-02 (suite 2) — FULL architecture map + gst crash root-caused

### Who hosts what (verified via /proc/*/maps)
- chicken (PID ~1447) = DMPlayerApp GUI. Loads: libmsrv_mmbrowser_ipc
  (MediaBrowser), libmsrv_mmplayer_ipc (MMPlayer CLIENT), libvdplayer
  (decoder), full DirectFB stack (libdirectfb-1.4 + mstar_g2 gfxdriver).
  It is a CLIENT everywhere; owns the DISPLAY.
- tvos (PID ~1332) = hosts libmmplayerservice.so + libmsrv_mmplayer.so
  = the mmplayer BINDER SERVICE ("mmplayer" / mstar.IMMPlayerService).
  Service IS running.
- gst mdmp/mvds plugins -> libmdmpplayer.so -> libmsrv_mmplayer_ipc
  (client) + libdirectfb-1.4. ALL gst decode routes through the service
  + DirectFB. NO headless decode element exists.

### gst crash root cause (core-analyzed)
- Built tools/gstprobe (ARM, gst_parse_launch, NO gst-launch SIGSEGV
  handler) -> real core on crash.
- Crash: SIGSEGV NULL deref (fault=0x0). Crashing thread PC in libglib,
  LR in libgobject -> GObject signal/property dispatch NULL deref during
  gst_element_set_state(PLAYING), right after first decoded data flows.
- Warning seen every run: "Version mismatch. MStreamer: ffffffff,
  Mdmpplayer: 00000005". MDMPPlayer_VersionHandshake(u32 mStreamerVer,
  u32* out): mStreamerVer arg = 0xffffffff = the MStreamer (mmplayer
  service) VERSION QUERY returned -1 -> service handshake FAILS.
- So: mdmpplayer can't complete the mmplayer-service handshake in a
  bare gst-launch/gstprobe process (no chicken-style client registration),
  leaves a NULL that crashes in GObject dispatch at PLAYING.

### chicken scan/drive
- chicken scans /USB and /DLNA for VIDEO.mp4; connects to TvManager,
  PlayerImpl, AudioManager, DatabaseManager, TimerManager, FactoryManager,
  ChannelManager, ScanManagerImpl binder services. Top-level app, no
  externally-callable "play file" service found.

### Conclusion
Stock video decode is a DISTRIBUTED system: client apps -> binder ->
tvos mmplayer service -> vdplayer -> VDEC_EX -> DirectFB display, all
coupled to the running UI (chicken owns display; tvos owns service).
There is NO supported headless decode path. Every client route
(mmbrowser dlopen, MMPlayer IPC, gst-mdmp/mvds) funnels through the same
service+display coupling and needs chicken's full init environment.

### Realistic remaining options
1. Drive chicken to play a file (drop VIDEO.mp4 in /USB or /DLNA scan
   path, or automate its DirectFB UI) -> decode+display via stock path,
   but NO raw-frame access (frames go to display plane only).
2. MMPlayer IPC client: replicate chicken's exact init (manager
   singletons + display window + service handshake) — heavy RE, bounded
   by chicken's disassembly, still ends at same service+display.
3. VDEC direct path (paused): kernel BS_BASE allocator RE + VPU FW blob.
   The only route to TRUE headless hardware decode + frame access.
4. Software decode (libavcodec?) -> feed our existing GOP/DirectFB
   display path. CPU-only, proves display but not VPU.
