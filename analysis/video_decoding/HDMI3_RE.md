# HDMI3 bring-up — static reverse engineering notes

Scope: SSH-only / offline analysis of the STOCK system. Nothing executed on the
TV except read-only inspection. Goal: recover enough of the stock HDMI input
pipeline to reproduce an HDMI3 bring-up from the custom rootfs.

## Process / library ownership (verified on live stock)

| Layer | Owner | Evidence |
|---|---|---|
| UI / remote keys | `chicken` (PID ~1380) | imports `TvManager::setInputSource(int[,bool,bool,bool])`, `getCurrentInputSource`, `getSourceList` |
| Binder client | `libtvmanager.so` (in /mslib) | defines `_ZN9TvManager14setInputSourceEi` |
| AV service | `tvos` (PID 1304, `/applications/bin/tvos`) | opens `/dev/miomap`, `/dev/system`, `/dev/semutex`, `/dev/msmailbox`, `/dev/malloc`, `/dev/smaf`, `/dev/fusion/0`, `/dev/shm/dev/binder`, `/dev/shm/dev/mma`, `/dev/shm/dev/opteearmtz00`; maps `libapiXC.so`, `libapiVDEC.so`, `libdrvVIF.so`, `libvideoset.so`, `libvideosetservice.so`, `libhdcp1xCA.so`, `libapiGOP.so` |
| SDK orchestration | `libMStarSDK.so` (`analysis/stock/stockbin/`) | C++ `mapi_*` namespaces; `mapi_video_base::InputSourceSwitch()` is the main switch orchestrator |
| Hardware API | `libapiXC.so` (`/mslib/utopia/`, 3321 dyn syms, NOT stripped) | every `MApi_XC_*` = thin wrapper -> `UtopiaIoctl(instance, CMD, &params)` |
| Kernel | `utpa2k.ko` (+ `kdrv_xc`, `kdrv_alg`, `mdrv_ldm`, `utpa2k` chain) | kallsyms: `HDMIRxOpen/Ioctl/MdbIoctl`, `HDMIRXRegisterToUtopia`, `MApi_AUDIO_HDMI_RX_*`, `_Hal_tmds_GetHDMI3BankOffset` |

Dead ends verified: `/dev/hdmi` (137,0) and `/dev/video0` (81,0) are static
nodes with no registered driver — NOT the HDMI path.

## Call chain for an input switch (inferred, high confidence)

```
chicken UI
  -> TvManager::setInputSource(src)            [libtvmanager.so, binder client]
  -> tvos MSrv_* service handler               [tvos, /dev/shm/dev/binder]
  -> libMStarSDK: mapi_video_base::InputSourceSwitch()
       - creates threads/timers, calls MApi_XC_Mux_CreatePath,
         MApi_XC_Mux_EnablePath, MApi_XC_SetOffLineDetection,
         MApi_XC_set_FD_Mask, MApi_XC_SetDispWindowColor,
         MApi_XC_HDR_Control, MApi_XC_SetMCDIBufferAddress,
         MApi_XC_SetFrameColor, MApi_DMS_CreateWindow,
         MDrv_PWS_HandleSource, transferFrameColor/transferMuteColor
  -> libapiXC MApi_XC_* wrappers -> UtopiaIoctl(cmd, params)
  -> utpa2k.ko ioctl handlers -> hardware
```

`mapi_hdmi_video::SetHPD` (in libMStarSDK) also calls
`MApi_XC_Mux_GetHDMIPort` then `MApi_XC_SetInputSource` — the hotplug path.

## UtopiaIoctl command map (extracted by disassembly)

Each entry: `MApi_XC_*` exported function -> single `UtopiaIoctl(inst, cmd, params)`.
Params struct is built on stack; first fields are usually the function args.

| Function | ioctl cmd | Notes |
|---|---|---|
| MApi_XC_GetStatus | 3 | |
| MApi_XC_WaitInputVSync | 32 | |
| MApi_XC_SetHdmiSyncMode | 33 | |
| MApi_XC_SetInputSource | 23 | params {src, dst} — thin wrapper |
| MApi_XC_SetPanelTiming | 154 | |
| MApi_XC_SetOutTimingMode | 155 | |
| MApi_XC_SetFreeRunTiming | 156 | |
| MApi_XC_SupportSourceToVE | 149 | |
| MApi_XC_GenSpecificTiming | 104 | |
| MApi_XC_GetCaptureWindow | 108 | |
| MApi_XC_Mux_Init | 87 | |
| MApi_XC_Mux_SourceMonitor | 88 | |
| MApi_XC_Mux_CreatePath | 89 | params {src, dst, int16 status}; then calls `MDrv_HDMI_CreatePathInternal(priv)` |
| MApi_XC_Mux_EnablePath | 91 | |
| MApi_XC_Mux_GetHDMIPort | 98 | |
| MApi_XC_MUX_MapInputSourceToVDYMuxPORT | 99 | uses semaphore + instance private |
| MApi_XC_Mux_GetPortMappingMatrix | 100 | |
| MApi_XC_DisableInputSource | 122 | |
| MApi_XC_IsInputSourceDisabled | 123 | |
| MApi_XC_PCMonitor_Init | 435 | |
| MApi_XC_PCMonitor_SetTimingCount | 437 | |
| MApi_XC_PCMonitor | 438 | main timing-detect call |
| MApi_XC_PCMonitor_GetCurrentState | 439 | |
| MApi_XC_PCMonitor_GetSyncStatus | 440 | |
| MApi_XC_PCMonitor_InvalidTimingDetect | 450 | |
| MApi_XC_DIP_InitByDIP | 0 (suspicious) | DIP uses a different resource path — needs recheck |

`_U2` variants exist for most functions (newer code path, same cmds).

## Known structures / patterns

- `MApi_XC_SetInputSource(inst, a, b)`:
  builds `params={a,b}` on stack, `UtopiaIoctl(handle, 23, params)`.
- `MApi_XC_Mux_CreatePath(a, b)`:
  `params={a, b, int16 status=-1}` -> ioctl 89 -> `MDrv_HDMI_CreatePathInternal(priv[1])`,
  returns sxth(status).
- All wrappers first resolve the Utopia instance via GOT-indirect module table
  (`UtopiaInstanceGetPrivate`/`UtopiaIoctl@plt`); if module not registered they
  printf an error and return early.

## SDK headers obtained (analysis/sdk/)

Downloaded reference sources (third-party, for enum/struct/signature reference
only — our chip is NEWER than all BSPs in mstar-mboot, cmd numbering differs):

- `analysis/sdk/mstar-mboot/` (494 MB, github.com/neuschaefer/mstar-mboot):
  MStar MBoot source tree. Per-chip `MstarCore/bsp/<chip>/include/` headers:
  `apiXC.h`, `apiXC_PCMonitor.h`, `apiXC_DWIN.h`, `apiXC_EX.h`,
  `drvXC_HDMI_if.h`, `drvXC_IOPort.h`, `utopia.h`, `utopia_driver_id.h`,
  `apiXC_v2.h` (contains `E_XC_CMD_*` ioctl enum — numbering does NOT match
  our chip; ours is newer). Plus `sboot/src/*/pm/utopia/inc/` driver headers.
- `analysis/sdk/TvUI/` (github.com/cgoder/TvUI): `setting/include/mapi_types.h`,
  `mapi_video_datatype.h`, `mapi_audio_datatype.h` — app-level MAPI enums.
- `analysis/sdk/zidoo/`: Zidoo MStar capture headers incl. full
  `MAPI_INPUT_SOURCE_TYPE` listing.

## Confirmed enums (triple-verified: zidoo header + TvUI mapi_types.h + mstar-mboot apiXC.h)

`MAPI_INPUT_SOURCE_TYPE` == `INPUT_SOURCE_TYPE_t` (same numbering):

```
VGA=0, TV/ATV=1, CVBS(AV1..8)=2..9, SVIDEO=11..14, YPBPR=16..18,
SCART=20..21, HDMI=23, HDMI2=24, HDMI3=25, HDMI4=26, DTV=28,
DVI=29..32, STORAGE=34, KTV=35, JPEG=36, DTV2=37, STORAGE2=38,
DTV3=39, SCALER_OP=40, NUM=41, NONE=41
```

**HDMI3 = 25** at both the MAPI (libMStarSDK) and XC (libapiXC) levels.

Other enums (milan apiXC.h — verify against our chip before use):
- `SCALER_WIN`: MAIN_WINDOW=0, SUB_WINDOW=1
- `E_DEST_TYPE`: OUTPUT_NONE=0, OUTPUT_SCALER_MAIN_WINDOW=1,
  OUTPUT_SCALER_SUB_WINDOW=10, OUTPUT_CVBS1=20, OUTPUT_YPBPR0=40,
  OUTPUT_HDMI1=60, OUTPUT_HDMI2=61, OUTPUT_OFFLINE_DETECT=80,
  OUTPUT_SCALER_DWIN=100
- `E_MUX_INPUTPORT` (drvXC_IOPort.h): ANALOG0..4=1..5, *_SYNC=10..14,
  YMUX_CVBS0..7=30..37, CMUX_CVBS0..7=50..57, DVI0..3=80..83,
  MVOP=100..102, SCALER_OP=110 — no explicit HDMI entries on milan;
  our chip's HDMI port mapping TBD
- `XC_MUX_PATH_INFO` struct: {E_PATH_TYPE, src, dest, 4 function ptrs}
- `XC_PCMONITOR_STATUS`: STABLE_NOSYNC=0, STABLE_SYNC=1, UNSTABLE=2

## API signatures (from headers, match our .so exports)

```
void MApi_XC_SetInputSource(INPUT_SOURCE_TYPE_t src, SCALER_WIN win);   // ioctl 23
MS_S16 MApi_XC_Mux_CreatePath(XC_MUX_PATH_INFO *info, MS_U32 len);     // ioctl 89
MS_S16 MApi_XC_Mux_EnablePath(MS_U16 pathId);                          // ioctl 91
E_MUX_INPUTPORT MApi_XC_Mux_GetHDMIPort(INPUT_SOURCE_TYPE_t src);      // ioctl 98
MS_U8 MApi_XC_MUX_MapInputSourceToVDYMuxPORT(INPUT_SOURCE_TYPE_t);     // ioctl 99
void MApi_XC_Mux_Init(void(*src_to_port)(src, ports, count*));         // ioctl 87
void MApi_XC_Mux_SourceMonitor(MS_BOOL realtimeOnly);                  // ioctl 88
MS_U8 MApi_XC_Mux_GetPathInfo(XC_MUX_PATH_INFO*);                      // ioctl 100
MS_BOOL MApi_XC_PCMonitor_Init(MS_U8 maxWin);                          // ioctl 435
void MApi_XC_PCMonitor_SetTimingCount(u16 stable, u16 nosync);         // ioctl 437
XC_PCMONITOR_STATUS MApi_XC_PCMonitor(src, win);                       // ioctl 438
XC_PCMONITOR_STATUS MApi_XC_PCMonitor_GetCurrentState(win);            // ioctl 439
MS_U8 MApi_XC_PCMonitor_GetSyncStatus(win);                            // ioctl 440
MS_BOOL MApi_XC_PCMonitor_InvalidTimingDetect(MS_BOOL polling, win);   // ioctl 450
```

Note: `MApi_XC_Mux_CreatePath` in milan header takes (XC_MUX_PATH_INFO*, len)
but our disasm showed params {arg0, arg1, int16 status} — our chip's variant
may differ; treat header signatures as approximate for the newest gen.

## Still unknown (next steps)

1. ~~Numeric values~~ RESOLVED: HDMI3 = 25 (INPUT_SOURCE_TYPE_t and
   MAPI_INPUT_SOURCE_TYPE identical). Remaining: confirm the XC-level
   `E_MUX_INPUTPORT` for HDMI3 on OUR chip (milan header lacks HDMI ports)
   and the `XC_MUX_PATH_INFO` layout expected by our cmd 89.
2. **Param struct layouts** for cmds 154/155/156 (timing), 435-450 (PCMonitor),
   87-100 (MUX path mgmt). Partially documented in apiXC*.h — need to map
   each MApi function's stack-built params to the header structs.
3. **DIP path**: `MApi_XC_DIP_*` functions showed no direct UtopiaIoctl in the
   first window — they likely go through `MDrv_*` register access or a
   different ioctl resource. `MApi_XC_DIP_SetInputSource` needs a dedicated look.
4. **GOP output routing**: `MApi_GOP_DWIN_SelectSource`/`SetSourceSel` in
   libapiGOP (781 syms) — how decoded/scaled frames reach the panel.
5. **HDCP**: `Hal_HDCP22_*`, `libhdcp1xCA.so` — needed only if the sink requires
   it; check whether stock negotiates HDCP on HDMI3.

## Live-capture option (needs stock reboot, NOT done yet)

`tools/utlog/utlog.so` (LD_PRELOAD logger) already proved it can wrap
`UtopiaIoctl` + selected MApi functions — produced
`analysis/video_display/utlog_stock_boot1.txt` (56k lines, boot init only, no switch event).
To capture an HDMI3 switch:

1. Extend utlog.c: add WRAP8 variants (8-arg passthrough — safe superset) for
   `MApi_XC_SetInputSource`, `Mux_*`, `PCMonitor_*`, `SetPanelTiming`,
   `SetOutTimingMode`, `SetHdmiSyncMode`, `TimingChangeInit`, `WaitInputVSync`,
   `SupportSourceToVE`, `DisableInputSource`, DIP setters, GOP DWIN selectors.
   NOTE: current WRAP1 passes only 4 args — MUST NOT wrap >4-arg functions
   with it (would drop args and crash the caller).
2. Inject `envvN=LD_PRELOAD=/OAD/utlog.so` into `[tvos]` section of
   `/Customer/app.cfg` (backup first — a 0-byte app.cfg previously caused a
   U-Boot loop; see findings.md incident note).
3. Reboot stock, switch to HDMI3 with the remote, collect the log.
   `/OAD` is mounted on stock so the .so path works as-is.

## BREAKTHROUGH: physical HDMI port map extracted (2025-11-13)

Pulled `/config/libsysteminfo.so` from the TV (was missing from local dumps).
The board mux table lives there, not in libMStarSDK.

### Chain (all verified by disassembly)

```
mapi_video::InitHW (libMStarSDK.so @0x43198988)
  -> MApi_XC_Mux_Init(callback @0x43196634)         ; registers source->port cb
callback(src, port_ids*, u8* out):
  table = syscfg_fetch->vtable[0x34]() = SystemInfo::GetInputMuxInfo()
        = SystemInfo::m_pU32MuxInfo                  ; libsysteminfo.so
  entry = table + src*12                             ; MAPI_INPUT_SOURCE_NUM=45
  *out        = low byte of entry.word0              ; primary port (u8)
  port_ids[0] = entry.word1                          ; secondary
  port_ids[1] = entry.word2                          ; enable/count flag
```

`SystemInfo::SetInputMux` memcpy's a static table (45 x 12 bytes) from
`.data @0x45b15080` into the heap `m_pU32MuxInfo`.

### Extracted table (CHiQ U43H7L, libsysteminfo.so .data)

Fields decoded as {primary_port@0, secondary@4, flag@8}:

| MAPI idx | Source    | word0 (port) | word2 |
|----------|-----------|--------------|-------|
| 1        | ATV       | 1  ANALOG0   | 1     |
| 23       | HDMI      | 0  NONE      | 1     |
| 24       | HDMI2     | 80 DVI0      | 1     |
| 25       | HDMI3     | 81 DVI1      | 1     |
| 26       | HDMI4     | 83 DVI3      | 1     |
| 27       | HDMI_MAX  | 82 DVI2      | 0     |
| 28       | DTV       | 0            | 1     |
| 29       | DVI       | 100 MVOP     | 0     |
| 35-37    | KTV/JPEG/DTV2 | 100 MVOP | 1     |
| 38-39    | STORAGE2/DTV3 | 101 MVOP2 | 1   |
| 40       | SCALER_OP | 102 MVOP3    | 1     |
| 41       | RVU       | 110 SCALER_OP| 0     |

Port enum (monaco `drvXC_IOPort.h`, = our chip): NONE=0, ANALOG0-4=1-5,
ANALOG_SYNC=10-14, YMUX_CVBS0-7=30-37, YMUX_G0-2=38-40, CMUX_CVBS0-7=50-57,
CMUX_R0-2=58-60, DVI0-3=80-83, MVOP=100-102, MVOP3=102, SCALER_OP=110.

`MAPI_INPUT_SOURCE_TYPE`: VGA=0,ATV=1,CVBS=2..,YPBPR=16,SVIDEO=11,SCART=20,
HDMI=23,HDMI2=24,HDMI3=25,HDMI4=26,HDMI_MAX=27,DTV=28,DVI=29..33,
STORAGE=34..,NUM=45. (HDMI1=23,HDMI2=24,HDMI3=25,HDMI4=26 — labels match enum.)

### Physical HDMI jacks -> XC ports (this board)

- Source 24 (HDMI2) -> DVI0 (80)
- Source 25 (HDMI3) -> DVI1 (81)
- Source 26 (HDMI4) -> DVI3 (83)
- Source 27 (HDMI_MAX) -> DVI2 (82), flag=0 (disabled)
- Source 23 (HDMI) -> port 0 (NONE), flag=1

### UI enable config (pulled `/cusdata/config/inputsource/inputsource_3hdmi.ini`)

bHDMI1/2/3Enabled=1, bHDMI4Enabled=0, bAVEnabled=1, YPBPR/SCART/VGA=0.
There are 3 physical HDMI jacks; 4 DVI ports exist (DVI2 -> HDMI_MAX disabled).

### RESOLVED: menu "hdmi N" -> MAPI source via XC src_port  (2025-11-13)

Proven by live `SetInputSource` (WebUI TCP/3697) + `dmesg`
`Hal_SC_mux_dispatch src_port=X` + `TMDS switch to port N`:

| WebUI name | src_port (XC) | enum port | MAPI idx | TMDS/RX port |
|------------|---------------|-----------|----------|--------------|
| hdmi 1     | 80            | DVI0      | **24** (HDMI2) | 0        |
| hdmi 2     | 81            | DVI1      | **25** (HDMI3) | 1        |
| hdmi 3     | 83            | DVI3      | **26** (HDMI4) | **3**    |

The `src_port` values 80/81/83 are exactly the `GetInputMuxInfo` table
ports of MAPI 24/25/26 — the mux table DOES drive HDMI port selection
(feeding the scaler crossbar), and port 83 is unique to MAPI 26.

**menu "hdmi 3" = MAPI_INPUT_SOURCE_HDMI4 = 26 -> DVI3(83) -> RX port 3.**
The physical jack labeled HDMI3 is wired to RX block 3 (RX2 skipped).
MAPI 23 (HDMI) is unused (table port 0); MAPI 27 (HDMI_MAX->DVI2) disabled.

NOTE on naming: WebUI "hdmi 1..4" are SEQUENTIAL loop-counter labels
(GetSourceList `sprintf("hdmi %d", counter)`), NOT `index-22`. The
GetCurrentInputSource `index-22` branch belongs to a different source
family. Trust the src_port chain, not the display formula.

WebUI JSON-RPC client: `mstar_webui/` + `scripts/webui_raw.py
<host> SetInputSource inputSource="hdmi 3"`; getters
GetCurrentInputSource/GetSourceList are read-only. WebUIService-0.3
saved to analysis/stock/stockbin/.

### Also extracted

- `MDrv_XC_Mux_GetHDMIPort` (utpa2k.ko @0xd1b48): gates `src-23 <= 4` (HDMI range),
  calls `MDrv_XC_Mux_GetPort` which reads a per-source resource table
  (resource+0x2d80+src*12, fields at +12/+16/+20) populated at Mux_Init.
- `MApi_XC_Mux_GetHDMIPort` userspace = ioctl cmd 98 {src, &port}.

### h3probe: custom binary switches HDMI source on stock  (2025-11-13, VALIDATED)

`tools/h3probe/h3probe.c` — minimal ARM binary (glibc 2.18, softfp,
built via `tools/dfbtest/build_sf.sh`) that drives the XC input path
directly. Proven live: `h3probe 25 0` / `h3probe 26 0` produced kernel
`Hal_SC_mux_dispatch src_port=81/83` + `TMDS switch to port 1/3`.

Working recipe (all steps required, in order):

1. `dlopen` ~48 libs from `/mslib/utopia/*.so` + `/config/lib*.so` with
   `RTLD_LAZY|RTLD_GLOBAL`, retried to fixpoint — MStar libs have implicit
   global-symbol deps (e.g. `g_IPanel` lives in libapiPNL.so) that are
   NOT in DT_NEEDED. `/lib/librt.so.1` + `libpthread.so.0` needed for
   `sem_post`. `libsysteminfo.so` fails (needs libMountService->Binder)
   and `libdrvDEMOD.so` fails (needs `MDrv_MSPI_Write`) — both non-fatal.
2. `MsOS_Init()` (libMsOS.so) then `UtopiaInit()` (liblinux.so).
3. `UtopiaOpen(8, &inst, 0, NULL)` — **module ID 8 = XC on this platform**
   (NOT 0x127 from monaco headers). Returns a UtopiaIoctl-ready instance
   `{+4:fd, +8:0x80000000}`.
4. `UtopiaIoctl(inst, 23, {src, win})` — identical to what
   `MApi_XC_SetInputSource` issues (verified by disasm: params = 2xu32
   {source, window}, cmd 23). rc=0; kernel logs
   `MApi_XC_SetInputSource[Win 0] ... old src X -> Y`.

Dead ends documented:
- `XCOpenMinimum`/`XCOpenFull` instances (from `XCRegisterToUtopia` +
  open fn) are the "app model" — `UtopiaIoctl` on them = **bus error**
  (private-data ioctl proxy not populated).
- `MApi_XC_SetInputSource` prints "No instance existed" unless
  `MApi_XC_Init(XC_INITDATA*,len)` ran first — that needs full panel/FB
  init data; bypassed via direct `UtopiaIoctl` instead.
- First dlopen of libapiXC alone fails: `undefined symbol: g_IPanel`.

Source map confirmed again by this test: 25->src_port 81->RX1,
26->src_port 83->RX3.

### Caveat: bare cmd-23 ioctl freezes the picture  (2025-11-13)

`UtopiaIoctl(inst,23,{src,win})` alone switches the TMDS mux but NOT the
rest of the pipeline (PCMonitor unlock/lock on new RX, timing, HDCP,
scaler reconfig) — screen flickers twice then freezes on the old frame.
Recovery without reboot: `WebUI SetInputSource` (full stock path)
resyncs everything. For h3up we must replay the COMPLETE ioctl sequence
a normal switch emits — capture via strace on tvos or an ioctl-logging
preload injected into the stock stack.

### Kernel-side tracing via kprobes  (2025-11-13)

The TV kernel has ftrace + kprobe_events + readable /proc/kallsyms,
running as root over SSH. Working recipe:

    cd /sys/kernel/debug/tracing
    echo 0 > events/kprobes/enable
    echo > kprobe_events                      # clears ALL probes!
    echo 'p:uc utopia_proc_ioctl inner=+0(%r2):u32 pp=+4(%r2):u32' > kprobe_events
    echo 'p:up utopia_proc_ioctl p0=+0(+4(%r2)):u32 p1=+4(+4(%r2)):u32 \
          p2=+8(+4(%r2)):u32 p3=+12(+4(%r2)):u32' >> kprobe_events
    echo 1 > events/kprobes/enable
    cat trace > /tmp/tr.txt                  # then tvctl get it

- Register fetchargs use `%rN` (NOT `$argN` — unsupported on this kernel).
- Memory deref `+0(%r2):u32` and nested `+0(+4(%r2)):u32` both work.
- `utopia_proc_ioctl` @ kallsyms 0xbecca6dc [utpa2k] is THE entry for
  every `/proc/utopia` ioctl: r2 = ptr to {u32 inner_cmd, u32* params}.
- `mstar_utopia2k_str_ioctl` (builtin, c04defd4) is a SECOND utopia
  transport ("str") — probed, ZERO events during source switches.
- buffer_size_kb raisable (used 64000); trace clock != /proc/uptime.

### What the trace showed  (trace_full_switch.txt etc. in analysis/)

- Only ~6 comms ever call utopia_proc_ioctl: "HDMI Monitor Ta",
  "MSystem::Run" (tvos), "Picture Monitor", "CI Init Monitor",
  "MControl Monito", "MSrvSSSound Deb" — all monitor/poller threads.
- ~800-17000 ioctls/sec of pure polling; cmds seen: 1,3,4,5,6,8,9,11,12,
  25,33,36,37,40,41,42,43,44,48,50,52,53,88,94,98,103,105,148,159,438,
  454,460,489,800 + rare periodic 96/145/206.
- **NO inner=23 and no anomalous cmd burst** around WebUI SetInputSource
  switches — the stock high-level switch either uses a non-utopia path
  or its commands are indistinguishable in the noise. Trace also goes
  silent ~5s before each TMDS switch (pollers block during mode change).
- hdmi1 has NO signal -> TV auto-returns to hdmi3 after ~48s
  (observed TMDS port0 -> port3).

### Devices/modules inventory

- /proc/devices: `147 XC`, `148 system`, `156 ir`, `158 malloc`,
  `176 miomap`, `181 semutex`, `138 ModIIC`, `116 alsa`.
- /dev/system (major 148): opened by svcmgr, Jarves, WebUISer, SrafBrow
  — generic service device, not video-specific.
- lsmod video-related: utpa2k (9.3MB, all XC/MApi/MDrv symbols inside),
  kdrv_xc, kdrv_alg, mdrv_ldm, kdrv_dolby_vision.
- "TMDS switch to port %d" string lives in utpa2k.ko .rodata.
- tvos (PID varies) holds ~15+ fds on /proc/utopia.

### Working hypothesis for the h3probe freeze

Bare `UtopiaIoctl(23,{src,win})` switches mux+SC crossbar (dmesg shows
Hal_SC_mux_dispatch + TMDS switch) but picture freezes. Most likely cause:
**tvos conflict** — stock still believes source=old and keeps driving its
own pipeline state, fighting our low-level switch. On the custom rootfs
(no tvos) the same call may suffice, or need only a few extra cmds.
The kernel-side `MApi_XC_SetInputSource` (in utpa2k) does handle the full
switch internally — evidenced by "old src X -> Y" printk and the ~30s
SetInputSource->TMDS delay observed on stock.
