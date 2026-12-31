# CHiQ U43H7L — Software Findings

## Scope

- Target: CHiQ U43H7L on a private LAN (address redacted)
- Software-only, non-destructive assessment
- No hardware disassembly, soldering, flashing, or persistent changes
- The full device serial is intentionally omitted

## Dec 26 — NOSWITCH hardware playback is not true PiP and can reboot the TV

The `DFBVID=fakesink` + `NOSWITCH=1` experiment demonstrated an important
negative result. With only the STORAGE-source gate bypassed, the logical input
source stayed HDMI3, but the MM service display-path initialization still
replaced the main video presentation with black while showing the decoded MP4
in a small rectangle. Thus source switching is not the primary reason HDMI
disappears; display-path ownership is. The run had abnormal service state
(`Item` 0, missing normal playback events, no EOS exit) and the TV rebooted
after teardown. This exact variant is frozen as unsafe. Hardware work now
starts with offline reverse engineering of display ownership and teardown
before any further RAM patch is tested. Details are in
`analysis/video_display/PIP.md`.

## Dec 26 — local software MP4 PiP validated; fullscreen remains software-limited

The unified software test path now plays real compressed MP4 files locally from
USB storage. Two on-TV ffmpeg processes decode H.264 video and AAC audio;
`tvmp4mux` paces the resulting CHP1 raw stream with bounded buffering, and
`pipplay` presents video in the DirectFB/GLES overlay while writing PCM to ALSA
without touching the system volume. The initial audio stutter was a scheduling
problem caused by `ffmpeg -re` plus insufficient jitter buffering, not an ALSA
volume/mixer problem. The later OOM was allocator fragmentation in `pipplay`;
reusing one persistent video-packet buffer fixed it.

Measured on the real TV: 854x480@60 in a 640x360 PiP completes 600/600 frames
with zero drops; a 30-second music-video clip completes 1802/1802 frames with
zero drops. DirectFB window opacity works over HDMI3 at 128 and 204. Scaling is
done with `fast_bilinear` because the default scaler is only about 0.90x
realtime, while the fast path is about 1.57x realtime. Large windows remain
GLES/DirectFB-limited: fullscreen transparent 720p60 output reaches only
819/1802 frames shown. This is therefore a validated software PiP mode, not a
replacement for the hardware decode/display path. Full details:
`tools/pip/SOFTWARE_PLAYER.md`.

## Dec 9 — active product configuration disables PIP and omits SUB reservations

An explicitly authorised, read-only collection recovered the target's active
`/config/mmap.ini`, product rules, multimedia settings, memory reports, and
Device Tree. Raw captures remain private under `analysis/logs/`; no service,
module, mapping, allocation, or firmware state was changed. The configuration
sets `PIP_ENABLE=0` and names `XC_SUB_FB`, `VDEC_SUB_BITSTREAM`, and
`VDEC_SUB_FRAMEBUFFER` as the resources the disabled feature would need. None
is defined in the target MMAP file. `VDEC_BITSTREAM_SD` and
`VDEC_FRAMEBUFFER_SD` are exact aliases of MAIN's PA and length, not additional
buffers. The former claim that all primary VDEC ranges were adjacent is also
corrected: there is an unlabelled numeric gap from `0x08b20000` to
`0x08c00000`, which is not inferred free.

The target retains MAIN/SUB HVD/VDEC code, while reference M7322 headers define
two logical roles and two callback types. That establishes a generic feature
family, not active two-H.264 coexistence on this product. The Device Tree has
allocator-policy tags `vdec_es` and `vdec_fb`, but no SUB tag; such tags do not
prove an allocation or ownership. The complete evidence and backend decision
are recorded in `analysis/video_decoding/SUB_DECODE.md`.

## Dec 9 — full MMSDK MMAP dispatcher recovered; direct VMBX sender remains incomplete

Offline extraction from target `libmmsdk_porting.so` now recovers all 42 cases
of the ARM dispatch used by `PT_MMAP_Initialize`. This is a target-table result,
not an enum borrowed from a reference SDK. It confirms ID 13 as
`E_MMAP_ID_VDPLAYER_DATA`, associated with BSS record `0x4610aab8`, and recovers
the VDEC CPU/framebuffer/bitstream/share-memory names at IDs 18–25 and 33.
Several cases deliberately retain the initial `E_MMAP_ID_INVALID` resolver
string or have no record pointer; they are documented as invalid rather than
being guessed. The complete table, target video reservation inventory, address
domain rules, and tooling details are in `analysis/video_decoding/MEMORY_MAP.md`.

The generic MMSDK VMBX sender at `0x450b0684` has 13 direct static callers.
It serializes class, command, and length as byte fields, then copies the caller
payload and invokes `MDrv_VMBX_SendMsg`. No direct caller sends class `0x15`,
command `1`: observed class-`0x15` commands are `0x72`, `0x64`, `0x61`, `0x62`,
`0x63`, `0x73`, `0x27`, and `0x74`. `libmmsdk.so` is the only retained target
media importer and `libvdplayer.so` the only implementation found by dynamic
symbol scan. This narrows but does not close the missing-emitter search;
indirect and early-init/internal-queue producers remain possible. No packet,
mapping, VDEC, MMAP, CMA, MMA, or TV action occurred.

## Dec 8 — VDPLAYER_DATA MMAP record resolves MMSDK global `+0x144`

Static analysis now connects the previously unexplained MMSDK global field to
the target MMAP stack without invoking it. An unnamed internal initializer
allocates the MMSDK global object with `PT_MsOS_AllocateMemory(0x940)`, clears
all `0x940` bytes, reference-counts it, and frees/clears the pointer slot on
last finalization. Thus field `+0x144` starts as zero and is not the result of
that allocator.

The media-item constructor calls an internal helper that invokes
`PT_MMAP_GetBuffer(13, global + 0x140)`. In the target porting library, numeric
ID 13 resolves to `E_MMAP_ID_VDPLAYER_DATA`. `PT_MMAP_Initialize` iterates 42
such porting IDs and, for each, obtains the named MMAP record through
`MMAPInfo::GetInstance()`, `StrToMMAPID`, and `get_mmap`. The target
`libMMAPInfo.so` contains the parser and the literal fallback paths
`/config/mmap.ini` and `/config/mmaps.ini`.

The destination is a private 0x38-byte porting record. The target code proves
the following first fields, without assigning speculative C type names to the
remaining bytes:

| Record offset | Target-proven value |
|---:|---|
| `+0x00` | Physical address from the MMAP source record at `+0x04` |
| `+0x04` | `MsOS_PA2KSEG1(physical address)` |
| `+0x08` | MMAP source record value at `+0x08` (used as size by MMAP validation) |
| `+0x0c`, `+0x10`, `+0x14` | Derived control/MIU-related values; their field names are not recovered |

MMSDK field `global + 0x140` is therefore the physical VDPLAYER_DATA address,
and `global + 0x144` is its CPU KSEG1 alias. The constructor copies the latter
to `global + 0x100` and writes the configuration marker/header and other
fields through that CPU pointer. This explains why VDP can receive a physical
address on class `0x15`, command `1`, call `MsOS_PA2KSEG1`, and inspect the
same data. It does not create an allocation for our application or establish
cache ownership, mutual exclusion, a mailbox sender, or safe teardown.

The VDP validator's `0x00030e20` path is an exact fast check; its following
bounded fallback admits the observed MMSDK `0x00030e1f` header. The old claim
that the one-unit difference alone proved rejection is withdrawn. No target
action, mapping, MMap call, VMBX send, or VDEC test was performed.

## Dec 8 — VMBX class correction and shared-configuration boundary

Static disassembly of the retained target `libvdplayer.so` resolves the VMBX
class names that were previously only numeric. Class `0x15` is
`E_MBX_CLASS_VDPLAYER_FS`, class `0x16` is `E_MBX_CLASS_VDPLAYER`, and classes
`0x2b`, `0x2c`, and `0x2d` are respectively
`E_MBX_CLASS_STILLIMAGE_CMD_IO`, `E_MBX_CLASS_STILLIMAGE_DATA_IO_FAST`, and
`E_MBX_CLASS_STILLIMAGE_DATA_IO`. The VDP worker registers all five. Its
class-`0x15` poller dispatches command `1` by rebuilding a 32-bit value and
passing it to the configuration validator, which uses `MsOS_PA2KSEG1`, has a
fast `0x00030e20` marker path, and then a bounded fallback accepting the
observed `0x00030e1f` revision.

This removes a misleading possible link: MMSDK's four-byte class-`0x2b`,
command-`0x10` packet belongs to the still-image mailbox branch. No direct
branch, callback relay, message-table translation, or payload conversion from
`0x2b` to VDP class `0x15` was recovered. VMBX functions are implemented in
`libvdplayer.so` with internal queue/mutex state; no separate dynamic provider
or named userspace broker was found in the retained named-library corpus.

The MMSDK media constructor is now a confirmed producer of the stock
VDPLAYER_DATA configuration, but not of a caller-owned VDP input. It calls
`PT_MMAP_GetMminfo`, allocates a 0x190-byte item object, adopts the MMAP CPU
alias from global `+0x144` into `+0x100`, and writes through it up to `+0xffc`,
including the shared marker. The paired physical address is global `+0x140`.
The `0x00030e1f` header is accepted by the validator's bounded fallback; it
does not prove a schema rejection. The PA sender, cache transition, owner, and
destruction contract are still unknown. No packet, address, service, VDEC,
CMA, MMA, MMap, mapping, cache, or TV action was performed. The documented
state machine remains fail-closed for any independent VDEC test.

## Dec 8 — external multimedia source search and the constructor facade

The focused external review is recorded in
[`analysis/research/multimedia-source-catalog.md`](analysis/research/multimedia-source-catalog.md).
It checked the target identifiers `MMDK-01.125.22b856f`, `20200612`,
`163326`, `a1ad0e57`, `LIBCODE:OMX_`, `LIBVER:01.01`, MMSDK API names, public
MStar trees, and third-party projects. No public M7322-compatible source was
found that implements an independent decoder with application-owned input,
isolated hardware resources, and CPU-accessible/releasable decoded frames.
Amazon T31, T1, and T22 remain the three lawful useful references, but they
cover respectively headers/archive, VDEC implementation family, and allocator
semantics rather than the missing target constructor contract.

The historical Chakra3 tree at Toysoft has substantial application-layer
`MApp_VDPlayer` sources and VMBX lifecycle logic, but the reviewed files carry
MStar proprietary/confidential notices and the actual decoder core is linked
as a precompiled archive. It is therefore local comparison evidence only; no
code, data structure, or build material is copied or published. Historical
Napoli, SigmaStar-camera, and bare-metal/bootloader projects are not M7322
multimedia implementations.

Target-only static analysis also establishes that `libmsrv_mmplayer.so` is the
stock direct facade over the MMSDK lifecycle and compressed-input APIs. It
globally reference-counts `MMSDK_Initialize`/`MMSDK_Finalize`, creates and
tracks returned media items with `MediaInstance`, and translates callbacks to
private service events. Its input dequeue wrapper requires an existing item;
its apparent input-buffer release calls `MMSDK_CancelVideoInputBuffer`, not a
decoded-frame release. This makes the facade a useful offline reconstruction
target but rules out treating its exported names as a safe external VDEC API.
No target service, media item, VDEC, OMX, allocator, mapping, or TV operation
was invoked.

The same facade gives the first bounded shape of the private create boundary.
It allocates exactly ten 40-byte `MediaInstance` bookkeeping records, not ten
decoder resources. Its create wrapper passes MMSDK a first temporary with a
64-byte copied prefix, a 16-entry table of 24-byte records, maximum index 15,
and an output pointer. The wrapper's own 176-byte `ST_MEDIA_INFO` copy and
these temporary sizes are observations, not an external ABI or permission to
construct an item. MMSDK selects a private create implementation from those
objects; the resource producer and destructor remain unrecovered.

The target video-create implementation registers VMBX classes `0x2b`, `0x2c`,
and `0x2d` with queue-depth argument 32, enables the mailbox layer, and sends
a four-byte private packet on `0x2b`. Later string recovery identifies that
branch as still-image traffic; it is not the VDP receiver class `0x15` and is
not a demonstrated H.264 handoff. No translation, payload schema, or ownership
link between the classes is recovered. The message path remains
constructor-private and must not be used as an active probe.

MMSDK imports those VMBX routines from `libvdplayer.so`, rather than owning an
independent message provider. `MApp_MediaCodec_Initialize` invokes VMBX init
with observed arguments `(2, 0, 2000)` and starts a global 1-MiB-stack worker;
destruction joins that worker before VMBX deinitialization. This confirms that
MMSDK lifetime reaches global VDP infrastructure and cannot be treated as a
private PIP session.

## Dec 7 — Utopia ABI is a process handle, not a VDEC lease

This static-only result uses the retained target `liblinux.so` and
`utpa2k.ko`, plus public Amazon T1 source at commit
[`30772ada19cadc785c896987c13c026a830b95f6`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6/bootable/bootloader/uboot-mstar/t1/u-boot-2011.06/UTPA2-700.0.x/mxlib).
The reference file `api/vdec_v3/apiVDEC_EX.c` is GPL-2.0-or-later; local SDK
mirrors and target binaries remain unpublished. No target interface was
opened or invoked.

The target `liblinux.so` contains the Utopia user proxy. Its kernel-mode
`UtopiaOpen` opens `/proc/utopia` and sends `UTOPIA_IOCTL_SetMODULE`
(`0xc00c5501`); `UtopiaIoctl` sends `UTOPIA_IOCTL_IoctlMODULE`
(`0xc0085503`); and target disassembly proves that `UtopiaClose` sends
`UTOPIA_IOCTL_CloseMODULE` (`0xc0045504`) before closing the file descriptor.
The target `utpa2k.ko` has the corresponding `utopia_proc_open`,
`utopia_proc_ioctl`, and `utopia_proc_release` handlers, plus
`VDEC_EXRegisterToUtopia`, `VDEC_EX_V2_Open`, `VDEC_EX_V2_IOctl`,
`VDEC_EX_V2_Close`, and `VDEC_EX_adp_Ioctl`. The public framework design
allocates a per-open instance/private record and has shared module/resource
pools; the kernel reference records process-group PID for instances and
currently obtained resources. This identifies the boundary, but neither an
instance nor a file descriptor is a documented exclusive H.264 lease.

Target `libapiVDEC.so` now makes the key narrow conclusion direct rather than
reference-only. `VDEC_EXRegisterToUtopia` creates module `0x1a` with pool 0,
registers exactly one resource with a two-byte private payload, and installs
`VDEC_EX_V2_Open`, `VDEC_EX_V2_Close`, and `VDEC_EX_V2_IOctl`. Its Open obtains
that pool-0 resource, reads its private payload, releases it immediately, then
creates a 44-byte instance-private function-table object. Its Close repeats
the short obtain/read/release sequence before deleting that object. The
matching reference names the two-byte payload as two decoder-in-use bytes, but
the target does not prove that its disabled reference tracking path is active.
Thus the target proves that the resource is not held for the life of a V2
instance; it is not a hardware reservation, stream lease, buffer allocation,
or frame owner.

Actual decoder selection is later performed by `GetFreeStream` against the
global VDEC/HVD/MVD/VPU contexts. The target contains the same registration,
adapter, stream-selection, and named-context families, but no proof that an
external process receives separate resources or may coexist with TVOS. The
retained `GetFreeStream Fail: Not Support Multi Main Stream. i:0` is explained
by the reference VDEC3 check for an already-used logical MAIN stream; it is not
proof of two active decode tasks and is not an acquisition protocol.

The offline trace parser was corrected to preserve event order. It matches a
release only to a preceding `(queue-index, private-token)` acquisition,
reports orphan and duplicate releases separately, accepts reuse only after a
release, and refuses to assign an unlabelled event while sessions overlap. On
`dm_stock2.txt`, session A has 124 matched pairs, two orphan releases, no
duplicate acquisition/release, and no active retained frame at exit. Eleven
unit tests cover ordered pairing, orphan/double release, valid reuse,
missing-security isolation, concurrent routing, truncation, close with live
frames, and post-close events.

## Dec 7 — normalized constructor sessions rule out a multi-instance claim

`scripts/analyze_stock_vdec_trace.py` is an offline parser for the retained
text-only VDEC trace. It neither loads a target binary nor opens any device.
Its complete result for `analysis/logs/dm_stock2.txt` separates three H.264
sessions rather than treating adjacent log lines as concurrent playback.

All three explicitly report `bSecureModeEnable = 0`, stream index 0, source
mode 2, codec type 11, setting `0x7800`, FB `0x09c00000/0x0ac00000`, and VPU
`0x087c0000/0x00300000`. Session A uses a 16-MiB ES range and logs FW/FB/BS/PB
NDEC inputs; B and C use an 8-MiB ES range and log the same `0x4040` VPU task
creation tuple followed by `first frame ready`. A completes exit before B
initializes, and B completes exit before C initializes. The retained fragment
ends before C closes. This proves serial reuse of constructor resources, not
simultaneous H.264 tasks or capacity for an application-owned second stream.

Session A records 124 display acquisitions and 126 releases. Each acquisition
has a later release with the exact same `(queue index, private-data token)`;
the two unmatched releases are orphan events in the retained fragment. The
parser cannot attribute them to a pre-window acquisition, a different session,
or another cause. The two queue indices
alternate evenly, and tokens 1010 through 1019 are reused only after release.
This is direct target evidence for exact token-based constructor ownership. It
does not yield a plane address, CPU mapping, image format, I420 copy API, or
an external release capability.

The log does not contain preset calls, ES-ring writes, NAL units, PTS/DTS
submission, flush, EOF, frame geometry, or a full non-secure control-memory
initialization. Those operations must be treated as unobserved, not absent.
The target's conditional secure branch can no longer be presented as the
cause of the retired ES Reader timeout: successful ordinary sessions do not
enable it. The timeout remains an unresolved retired-prototype symptom with
several non-secure constructor-state prerequisites still missing.

## Dec 7 — standard Linux hardware-decoder audit is negative

The retained target kernel symbol list has no recovered V4L2, media-controller,
videobuf2, or V4L2-M2M symbols. The read-only device inventory had already
established that `/dev/video0` is a static unregistered node. The exact CHiQ
Kconfig is not retained, so absence is reported as an interface result rather
than an assertion about a configuration option.

The closest public comparison is Amazon T31 commit
[`d0011b595354dbb8da1671b61d880a683a4d8873`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/blob/d0011b595354dbb8da1671b61d880a683a4d8873/kernel/mstar/t31/4.9/.config_m7322_SMP_arm_supernova_emmc_nand_utopia2k),
whose M7322 Utopia2K Linux-4.9 configuration sets `CONFIG_MEDIA_SUPPORT` off.
It is a GPL Linux-family reference, not the CHiQ configuration, but agrees
with the target evidence. No V4L2 M2M, V4L2 Request API, Media Controller, or
FFmpeg hardware-device route is supported by current evidence. The installed
GStreamer 0.10 stack and stock OMX core are vendor paths, not replacements for
that missing standard interface.

## Dec 7 — stock local H.264 follows the non-secure VDEC branch

This result separates VPU secure-mode control from the presence of OP-TEE on
the product. It is based on retained stock logs and offline target/source
analysis only; no playback, VDEC, OMX, or TEE transaction was initiated.

`analysis/logs/dm_stock2.txt` contains successful target VDEC activity. At
least three H.264 VDEC initialisations report
`[_MApi_VDEC_EX_V2_IsTaskSecureMode] bSecureModeEnable = 0`, then show codec
type 11, stock FB/ES/VPU ranges, `HAL_VPU_EX_TaskCreate`, repeated
`GetNextDispFrame`, and matching `ReleaseFrame` records. The same retained
boot corpus repeatedly states that `E_MMAP_ID_VDEC_SHARE_MEM` is not needed
because `TEE_ENABLE` is disabled. This is target evidence that the observed
ordinary playback path runs with the VDEC secure flag off. It does not
identify the content source or establish a client-owned session.

The target nevertheless contains a secure branch. When its global VPU
security flag is set, `MApi_VDEC_EX_V2_GetFreeStream` enables MVD/HVD security,
queries the TEE type, and asks OP-TEE for the VPU SHM base before stream
reservation. The public V3 reference initializes both `bSecureModeEnable` and
the user-facing secure flag to false, distinguishes the VPU-security preset
from per-stream `SET_SECURE_MODE`, and makes the TEE branch conditional on the
former. The target has the equivalent branch and flag query, but no static
evidence that a normal constructor AVC path enables it.

The stock OMX core registers both `OMX.MS.AVC.Decoder` and
`OMX.MS.AVC.Decoder.secure`. This proves that the product exposes a separate
component name, not that either component owns a private decoder. Both use the
same in-core VDEC implementation, global stream acquisition, MMap range
registration, `GetNextDispFrame`, and VDEC exit. The `.secure` distinction,
its buffer policy, and whether it activates VPU security have not been
recovered. No application-accessible CPU I420 output or isolated teardown
contract exists in the evidence.

Conclusion: the non-secure path is a real target-supported stock path, while
OP-TEE VDEC setup is optional rather than universally required for local H.264.
It is **not** an independent-VDEC route. The remaining blockers are ownership
of static ranges and shared driver contexts, coexistence with TVOS, cache and
output-plane mapping, exactly-once frame release, and global last-task
teardown. No active test is authorised.

## Dec 7 — ShareInfo is a TEE-provided VPU base, not an application buffer

This finding supersedes the earlier hypothesis that ShareInfo was simply
unregistered or that `0xffffffff` necessarily denoted an invalid CPU mapping.
It is based on static disassembly of the target `utpa2k.ko`, cross-checked
against the retained Utopia V3 source. No target code was loaded or called.

The target `MApi_VDEC_EX_V2_GetFreeStream` (`0x00324238`) has the following
pre-reservation transaction when its global secure-mode flag is set:

1. initialise VDEC shared contexts;
2. call `MDrv_MVD_EnableVPUSecurityMode` and
   `MDrv_HVD_EX_SetVPUSecureMode`;
3. obtain the TEE type; and
4. for OP-TEE, issue the private get-SHM command and pass its three returned
   words to `MDrv_MVD_REE_SetSHMBaseAddr`.

Target `HAL_VPU_EX_REE_SetSHMBaseAddr` stores that base in the VPU global
context. `HAL_VPU_EX_GetSHMAddr` returns it only while the VPU secure-mode byte
is enabled. This matches the close V3 reference implementation, where OP-TEE
returns a base, size, and MIU boundary; it is not an allocation request and
does not transfer ownership to the caller.

The old `vdecprobe` source called `GetFreeStream` before its security preset.
It therefore demonstrably missed the above secure acquisition transaction.
Later HVD initialisation read the untouched/stale VPU-base field and logged
`0xffffffff`. This is a target-proven ordering defect in the retired probe;
it is not a licence to reorder calls because the TEE command, global contexts,
and final task teardown are still constructor-owned.

`HAL_VPU_EX_SetShareInfoAddr` records a per-task base. Its zero-base path
stores `0xffffffff`; `HAL_HVD_EX_GetShmAddr` explicitly recognises that
sentinel. With a valid TEE base it derives the CPU uncached control address as
`ShareInfo + 0x10000` followed by `MsOS_PA2KSEG1`. With the sentinel it uses
the HVD code-buffer base plus `0x100000 + task * 0x100000`, then the same
conversion. `HAL_HVD_EX_InitShareMem` clears 0x2000 bytes at the resulting
address. The fallback is an internal firmware layout, not an authorisation to
map the code buffer or manufacture a control block.

The retained stock playback logs only establish a normal task creation with
stock-provisioned FB, ES, and VPU ranges; none contains a ShareInfo trace that
would identify a reusable allocation owner. The archived failing probe record
is therefore useful only for the call-order comparison.

`MApi_VDEC_EX_V2_PreSetControl(0x2303, ...)` is separately resolved as
`SET_SHAREMEMORY_BASE`. In the V3 reference it forwards only to MVD; the
target dispatcher returns `5` on the rejected HVD path. The public enum names
that value `E_VDEC_EX_RET_UNSUPPORTED`. Thus the historical `0x5` result was
an explicit rejection, not a partially successful registration and not a
valid HVD ShareInfo setup.

The ES Reader timeout remains fail-closed. Its `+0x1005` handshake byte is in
the derived HVD control block, but the valid producer, ownership, cache
protocol, TEE session lifetime, and global VPU teardown contract have not
been recovered. No hardware observation or test is justified.

## Dec 7 — ES Reader is a VPU/HVD shared-byte handshake; no retry is safe

Static disassembly of the target `utpa2k.ko` resolves the three previously
opaque selectors in `HAL_VPU_EX_CheckEsReaderSupport` without assigning
unverified public-source names. `HAL_HVD_EX_GetData(stream, 0x1316)` obtains
the HVD shared-memory address, executes the normal memory-read barrier, and
returns the unsigned byte at `+0x1005`. Its paired host setter,
`HAL_HVD_EX_SetData(stream, 0x1112, value)`, writes the same byte and calls
`MsOS_FlushMemory`. The check skips zero, otherwise polls for state `2` for
one second, then sets the byte to `3`. No target CPU path recovered here
writes state `2`; from the host's perspective the VPU/HVD firmware is the
high-confidence producer, but its exact instruction remains unavailable.

`HAL_HVD_EX_GetData(stream, 0x1315)` instead returns bit 3 of byte `+0xe5a`.
When it is set, the check calls `HAL_EX_ClearTSPInput`, then performs the same
`0x1112 = 3` acknowledgement. It does not retry the state-2 poll. The closest
public Utopia headers do not contain the target's `+0x1005` extension or a
matching selector name, so their enums must not be projected onto this ABI.

The old `vdecprobe` run did reach this late task-start stage but reported a
ShareInfo physical address and offset of `0xffffffff`, followed by the ES
Reader timeout. That record is strong evidence of an invalid or absent shared
control registration; it is not enough to establish the missing operation,
buffer ownership, cache lifecycle, or a safe retry. No active decoder,
middleware, allocation, mapping, or TV operation was performed.

## Dec 7 — VDEC arbitration is global; last task resets the VPU

Static target analysis of `utpa2k.ko`, cross-checked against the public Amazon
T1 VDEC/VPU sources and the retained local Utopia mirror, separates stream
bookkeeping from decoder capacity and ownership. `HAL_VPU_EX_GetFreeStream`
uses a VPU mutex and a 16-entry table. Main/sub requests scan suitable table
entries, MVC reserves entries 0 and 1 together, and generic N requests map to
a fixed table index. HVD obtains a matching HVD slot and rolls the VPU marker
back when the paired acquisition fails. The table has no recovered PID, client
token, or process-specific reference count; it is coordination state.

`HAL_VPU_EX_TaskCreate` uses a global task counter. Its first-task branch
performs VPU firmware/controller and shared-control initialization; a later
task uses per-task hardware setup and existing firmware. `HAL_VPU_EX_TaskDelete`
issues a delete command, clears the selected task, decrements the same counter,
and calls software reset plus global VPU deinit when it becomes zero. This
proves a constructor-managed multi-task model, not safe `Exit` isolation for a
process outside that constructor.

NDEC records main/sub block IDs separately for FB1, FB2, and bitstream ranges,
preventing overlap through global allocator block lists and freeing only IDs
recorded for the departing stream. It has no process-owner field or physical
memory creation step. MBoot creates the MMap layout; `libMMAPInfo`/`PT_MMAP`
later look up metadata, then VDEC/NDEC register or subdivide existing ranges.
A lookup is not a lease.

The historical `ES Reader Check timeout` is now narrowed. After task-command
submission, target `HAL_VPU_EX_CheckEsReaderSupport` polls the shared byte
read by selector `0x1316` for state `2` with a one-second deadline, then
writes its acknowledgement via `0x1112 = 3`. The timeout is a late readiness
symptom, not proof of a CMA, NDEC, or single missing-precondition failure.

MMSDK exposes an internal media-item lifecycle and preview/thumbnail strings,
but no recovered external stream lease or owned-frame export. OMX is likewise
a global-VDEC client, not a session manager. No hardware activity occurred;
the backend remains fail-closed. Full evidence and the five-route decision are
in `analysis/video_decoding/MULTI_INSTANCE.md`.

## Dec 7 — Exact VDEC-tag consumers and target IOMMU gate recovered

The literal tag inventory now covers the local constructor ELF, executables,
kernel modules, extracted firmware inputs, available rootfs archive, and the
Amazon T1/T22/T31 sources. In target-derived executable code,
`libOMX.MStar.so` is the only file containing either `vdec_es` or `vdec_fb`.
The target DT is the configuration source for both tags. The public T22 MMA
test module also contains both literals, but its calls are deliberately test
cases; its `test_reserve_iova(512 MiB)` invocation is commented out. No public
production VDEC source in the available SDK corpus contains either exact tag.

The target OMX results separate output mapping from allocation. The one
`vdec_es` reference belongs to a helper that first calls
`Wrapper_MsVdec_QueryIsSupportIOMMU`. That wrapper is exactly a constant
`false` return on the target build. The false branch logs that MMap does not
support an MMA buffer; the true branch, which is not reached through any
direct static caller, would map an existing address through MPool. It has no
MMA, ION, dma-buf, or TEE import. Thus this literal is neither evidence of a
stock ES allocation nor a usable allocation recipe.

`vdec_fb` is referenced by the target CPU conversion and detile paths. They
MPool-map existing luma/chroma plane addresses, copy or detile them to output
storage, then unmap. The OMX mapping adapter forwards extra arguments, but
the target `liblinux.so:MsOS_MPool_Mapping` consumes only the MIU, address,
size, and mode needed to map a PA/MIU range through `/dev/miomap`; it does not
accept a buffer tag, dma-buf FD, or IOVA. Consequently the string is a
diagnostic/compatibility label and does not establish a VDEC allocation,
ownership transfer, or VPU IOMMU client.

The public M7322 T22 source at commit
[`5254e59183c97588fce38cb64624997c0ec9bb47`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/tree/5254e59183c97588fce38cb64624997c0ec9bb47)
does establish the family MMA model. For an IOMMU tag,
`__mma_alloc_internal` creates an ION dma-buf, obtains its scatter-gather
table, and invokes `mma_tee_map(MMA_ADDR_TYPE_IOVA, space_tag, ...)`; the TEE
interface sends the physical page list, tag, and security attribute to the
TA. This source is dual licensed GPL-2.0-only or BSD-3-Clause. It is a close
reference, not proof that the target's TEE policy, IOVA range, or device
domain is identical.

Target `utpa2k.ko` imports the MMA kernel APIs and contains Utopia wrappers
for allocation, mapping, flushing, IOVA-space reservation, and release. A
relocation-level call graph proves their direct calls remain inside those
generic wrappers and `MsOS_MPool_*`; no direct branch from HVD, MVD, or VPU
code reaches an MMA wrapper. This does not exclude an indirect call, but it
rules out the expected direct VDEC integration in the recovered module. The
target MVD framebuffer command serializes an 8-byte-aligned raw 32-bit
address, and the VPU bitstream setter stores its raw address. The PA/BA helpers
are simple fixed +/-0x20000000 transforms with no IOVA detection. Passing an
IOVA through them would be an unsupported address reinterpretation.

The historical `ES Reader Check timeout` is therefore **not** explained by an
established PA/IOVA mismatch. Such a mismatch remains a plausible historical
hypothesis because the retired probes lacked a constructor-owned memory
contract, but the timeout is still reached later during VPU task readiness.
The independent VDEC backend remains fail-closed. No TV action occurred.

The new read-only helpers are `scripts/inventory_mma_tags.py` for literal tag
locations and the extended `scripts/inventory_cma_calls.py` MMA group for ELF
relocations. Both deliberately distinguish literals/linkage from call-graph
proof. Their offline tests pass.

## Dec 7 — Target MMA tags recovered; IOVA/VPU bridge remains unproven

The locally retained stock `dtb` partition was inspected read-only and
decompiled with `dtc`. Its complete `buf_tag` table has twelve exact string
tags: `vdec_fb`, `vdec_es`, `xc_main`, `mali_gop_dma`, `mali_gop`,
`xc_frc_pq`, `xc_frc_l`, `img_frame`, `jpd_write`, `directfb_frame0`,
`directfb_frame1`, and `xc_hdr`. The two VDEC tags are `heaptype = 0`,
`miu = 0`, with maxima of 236 MiB and 16 MiB. All target tag properties and
limits are recorded in `tools/pip/VDEC_CONTRACT.md`; the DTB itself remains
local and unpublished.

The target table closely matches Amazon T22 M7322
`m7322_Haier_holly.main_dts` at commit
`5254e59183c97588fce38cb64624997c0ec9bb47`; the only observed table
difference is `directfb_frame0` (target 200 MiB, reference 18 MiB). The public
MMA source defines type 0 as IOMMU and creates a system-ION dma-buf followed
by a TEE IOVA mapping. The target kernel has the matching MMA, ION, dma-buf,
TEE-map, and IOVA symbols, which supports the family comparison but does not
prove a byte-identical driver.

This changes the safety decision. A target `vdec_fb`/`vdec_es` allocation must
be treated as an IOVA candidate, not a physical or MIU-bus address. Target
HVD/MVD/VPU code still exposes PA/MIU conversion and address-programming
helpers, but no VPU IOMMU-client binding, dma-buf attachment, or IOVA import
path was found. The DT also contains no IOMMU-client, ION-heap, CMA-pool, or
heap-19 declaration, and its boot arguments contain no `CMA<n>` reservation.
Public T22 examples placing VDEC1 on heap 19 are different product DTS files,
not M7322 target evidence. That absence does not disprove a runtime facility,
but it is insufficient to identify a legal CMA heap or VPU address translation.
No MMA/CMA/VDEC allocation, mapping, ioctl, or TV test was performed.

The target DirectFB devmem plugin has tags and MMA linkage, while reachable
code invokes `dfb_MMA_Alloc`, conversion/MPool mapping, and `dfb_MMA_Free`.
The `dfb_MMA_*` library wrappers dispatch indirectly, so static relocation or
tag-string evidence is not a trace of a particular surface allocation. In
`utpa2k.ko`, the generic `MsOS_MMA_Alloc` wrapper reaches `mma_alloc`/
`mma_alloc_sec`, dma-buf tracking, and global-name export; its release and map
paths reach `mma_free`, `mma_map`, `mma_unmap`, `mma_flush`, and
`dma_buf_put`. No VDEC chain to that generic wrapper is proved.

`scripts/inventory_cma_calls.py` now inventories CMA, MMA, DMA-BUF, and ION
symbol groups and classifies branch relocations separately from PLT linkage
and address-table references. The available stock/OAD corpus has no VDEC,
OMX, or VDP userspace MMA consumer. The complete local rootfs scan adds Mali
DMA-BUF attach/map and ION-allocation branch references, which demonstrate GPU
interop infrastructure but not VPU import. Function pointers and dynamic
lookup are explicitly outside this static method.

The VDEC backend remains fail-closed. A memory runtime layer was intentionally
not introduced because treating an unproven IOVA as an NDEC/HVD address would
weaken the ownership gate. Required evidence is now exact: a target VPU import
or PA-export contract, per-instance VPU/HVD/MVD isolation, cache/completion
ordering, and verified cleanup. CMA heap 19 remains a public-reference value,
not a target identifier.

The CPU-only 16x32 crop detiler was restored to tile-row block copies for Y;
U/V remains a bounded per-tile deinterleave pending a demonstrated NEON
format. A host synthetic benchmark verifies byte-identical output and measured
1080p at 2.95 ms/frame for the retained pixel baseline versus 0.52 ms/frame
for the block-copy path. 32x16 and 32x32 are still not implemented because no
target permutation proof exists.

## Dec 7 — Target Dynamic-CMA callback is NDEC arbitration, not a CMA provider

The live target callback `_VDEC_EX_AllocateCMAActionCallBack` in
`utpa2k.ko` (`0x0030183c`, 2,300 bytes) was disassembled end-to-end. Its call
set takes the VDEC mutex, queries HVD/MVD allocation and release state, obtains
an already registered NDEC buffer record, and reports allocation data/status
back to HVD/MVD. It contains no call to `MApi_CMA_Pool_Init`,
`MApi_CMA_Pool_GetMem`, `MApi_CMA_Pool_PutMem`, or
`MApi_CMA_Pool_Release`. Although those APIs remain imported by the module,
they are not used by this active callback.

This establishes that the target `DYNAMIC_CMA` event does not acquire a new
pool or physical range. It subdivides a previously registered NDEC range.
Consequently it cannot make a process-owned CPU allocation valid, nor grant a
new client a lease over TVOS carve-outs. The independent-allocation blocker is
now precise: a target-supported, isolated CMA/MIU provider and its ownership,
registration, cache, release, and global-VPU coexistence contracts have not
been found.

The target NDEC pre-set switch accepts `0`, `1`, `2`, `3`, `0x100`, `0x101`,
and `0x102`. A nearby MStar VDEC header identifies them as `FB_BASE`,
`FB_MAIN`, `FB_SUB`, `FB_BW`, `BS_BASE`, `BS_MAIN`, and `BS_SUB`; the target
corroborates the numeric switch and uses bases `0`/`0x100` for init-range
registration. The constructor's `0x201` buffer-info value is outside this
NDEC class set, so it cannot be treated as an NDEC type or a heap ID. No TV,
VDEC, OMX, CMA, mapping, callback, or firmware operation occurred.

## Dec 7 — Target MMap runtime IDs and OMX I420 CPU-copy selector

Static target analysis resolved the six MMap IDs used by `MsVdecInit` without
borrowing a public-family enum. Target `libMMAPInfo.so` parses
`config/mmap.ini`, appends the base name of every non-zero `*_ADR` entry in
file order, and returns that zero-based index from `StrToMMAPID`. The target
mapping is: `0x17` `E_MMAP_ID_VDPLAYER_DATA`, `0x18`
`E_MMAP_ID_VDPLAYER_BITSTREAM`, `0x13` `E_MMAP_ID_AVPLAYER`, `0x20`
zero-length `E_MMAP_ID_MAD_COMMON`, `0x14`
`E_MMAP_ID_WIDI_STREAM_BUFFER`, and `0x24`
`E_MMAP_ID_VDEC_BITSTREAM`. All are static MIU0 uncached entries with
`CMA_HID 0`; none is an independently acquired allocation. The exact target
buffer-class values `0x101`, `0x102`, `1`, `3`, and `2` are now correlated to
the numeric NDEC switch and the nearby family enum; `0x201` remains outside
that NDEC class set.

`MS_OMX_VideoDecodeSetConfig` writes the first word of vendor index
`0x7f100000` into component field `+0x2dc`; its value selects opaque record
output when zero and CPU copy when non-zero. In the observed CPU branch,
format argument zero dispatches explicitly to I420, not YV12: Y/U/V planes.
The packed linear YUYV converter samples `Y0 U Y1 V` and retains chroma from
each even luma row. Target `MsVdec_DetileYUV_Neon` also now proves the normal
16x32 layout: luma tiles are 32 contiguous 16-byte rows, and chroma tiles hold
eight interleaved U/V pairs per row. `tools/pip/vdec_output.c` implements
bounded, application-owned reference conversions for both layouts, with
coordinate-pattern tests at 16x2, 640x360, 1280x720, and 1920x1080. It rejects
non-16-aligned tile width/pitch and has no target mapping or driver call.
32x16/32x32 variants, mapping provenance, and cache protocol remain
incomplete, so no VDEC operation is enabled.

The output worker's normal client callback and H.264 cleanup slot have also
been traced, but the transition that schedules every successful copied frame
for `MsVdecFree` still needs exact requeue/flush proof. No TV action occurred.

## Dec 7 — OpenMAX legacy presets, init wire, and output ownership narrowed

Target static analysis recovered the missing enum translation layer. The
legacy `MApi_VDEC_EX_PreSetControl` wrapper calls `utpa2k.ko:FUN_0030a990`
before the V2 dispatcher. Thus OpenMAX legacy `0x230b/0x230c/0x230d/0x230f`
become V2 `0x230c/0x230d/0x230e/0x2310`, and legacy `0x2319`
(`SET_BUFFER_INFO`) becomes V2 `0x231a`. Direct V2 `0x2318` and `0x2319` are
instead `PRESET_STC` and `CAL_FRAMERATE`. This corrects the former assumption
that the raw numbers passed by OMX had direct-V2 meanings.

`MsVdecInit` first passes legacy controls for force-8-bit, MFCodec, VDEC
feature, dynamic CMA, and display path, then looks up MMap IDs `0x17`,
`0x18`, `0x13`, `0x20`, `0x14`, and `0x24`. It supplies 16-byte buffer-info
records `{type, base, size, config}` through legacy `0x2319`. Target V2/NDEC
code registers these as existing ranges; this path contains no demonstrated
per-instance allocation, mapping, or ownership grant. Immediately before
`MApi_VDEC_EX_Init`, OMX copies an exactly `0x8d` packed init record. Its
field order matches legacy `VDEC_EX_InitParam` semantics, and a new passive
`tools/pip/vdec_init_wire.h` checks all demonstrated offsets offline.

Output reconstruction also advanced. `MS_GetNewFrame` owns a `0x278` record;
its stored VDEC frame entries retain `private_data` and `queue_index` at
subrecord offsets `+0x58/+0x5c`. `MsVdecFree` is the only direct
`MApi_VDEC_EX_ReleaseFrame` caller and uses those exact token words before
freeing the record. OMX has both an opaque-record output mode and a checked
CPU-copy/detile mode. The latter is not yet usable: its format selector,
buffer mapping provenance, cache protocol, normal `FillBufferDone` timing,
and independent allocator ownership are still missing. No TV, OMX, VDEC,
CMA, mapping, or firmware action was performed.

## MStar OMX core is not an independent headless VDEC path (2026-12-06)

Static analysis of the stock-matched `libOMX.MStar.so` shows a 42-component
in-core registry including `OMX.MS.AVC.Decoder`. `MSOMXPlugin` opens the core,
resolves MStar OMX wrappers, and calls its initialization. The core directly
uses target MMap/VDEC APIs: it gets a global VDEC stream, initialises VDEC,
gets display frames, and exits VDEC during close. It imports the target MMap,
address-conversion, and cache primitives as well.

Its asynchronous output port makes a headless client structurally plausible,
but it does not prove a client-owned I420/NV12 mapping, plane metadata,
cache/fence synchronization, or an exact `ReleaseFrame` token. No target OMX
call is safe while TVOS owns global decoder state. The offline-only
`tools/omxprobe` mock tests callbacks and buffer ownership without loading any
target binary. Details: `analysis/video_decoding/OMX_IL.md`.

## Stagefright / OMX renderer boundary (2026-12-06)

Static-only analysis corrects the multimedia dependency map. The local
`libstagefrighthw.so` is an `MSOMXPlugin` vendor plugin; the target
`android_mct::OMXVideoRenderer` implementation is in `libmmutils.so`.
`NativeWinSetAllocateFrameBufferCallback` and
`NativeWinSetRenderFrameBufferCallback` feed its private detiler workflow.
The recovered 0x40-byte frame descriptor contains a bus address, dimensions,
pitch, crop, format, continuity flag, and opaque native-buffer bookkeeping;
it has no proven application CPU mapping, EGL image, fence, or release token.
The renderer depends on stock XC/GOP/MVOP display libraries and can initialize
the stock display path before callbacks are invoked.

`MstPlayer` is a private Stagefright-style input/native-window layer, not a
standalone decoded-frame API. The public generic MStar MBX header also cannot
be assigned to the target's private 32-byte VMBX handoff. No active OMX,
VMBX, VDEC, CMA, callback, mapping, or TV test was performed. Details and
public references: `analysis/video_decoding/STAGEFRIGHT_OMX.md`.

## Confirmed network surface

| Port | Service | Status |
|---:|---|---|
| 3697/tcp | MStar WebUI WebSocket | Open |
| 7681/tcp | SRAF/HbbTV WebSocket | Open |
| 56789/tcp | DIAL 2.1 | Open; SmartCenter path returned `404` |
| 56790/tcp | DIAL/UPnP device-description HTTP (`/dd.xml`) | Open; serves the SSDP `LOCATION` descriptor (identified 2026-10-28) |

No SSH, Telnet, or ADB listener was found.

## Finding 2 — Empty root password in the recovered root filesystem

**Severity:** High if a login service or local console is reachable
**Status:** Confirmed in the extracted `v1.1.8` recovery image; not verified against the installed `v1.1.9` image

`rootfs-research/etc/passwd` contains:

```text
root::0:0:root:/root:/bin/bash
```

No `/etc/shadow` file was present in the extracted root filesystem. The image also contains a root shell on `ttyS0` through `/etc/inittab` and a commented `/bin/telnetd -l /bin/sh` startup line. The live TV currently exposes neither TCP/22 nor TCP/23, so this is not a demonstrated LAN login path. It is nevertheless a concrete credential/configuration weakness and would turn any future telnet/serial/console exposure into unauthenticated root access.

TCP/7681 is the HbbTV App2App/Companion Screen service; it is not evidence of a Miracast video-mirroring endpoint. No separate Miracast-specific listener was identified in the tested surface.

## Finding 1 — Unauthenticated LAN access to MStar WebUI API

**Severity:** High  
**Status:** Confirmed

The service on TCP/3697 accepts WebSocket connections from the LAN using:

- `Sec-WebSocket-Protocol: mstar-webui-c2s`
- `Sec-WebSocket-Protocol: mstar-webui-s2c`

It does not enforce the WebSocket `Origin` header. Session validation is bypassed by registering the public, fixed owner URL:

```json
{"sn":0,"name":"RegisterSessionOwner","args":{"url":"file:///index.html"}}
```

Confirmed response:

```json
{"sn":0,"name":"RegisterSessionOwner","args":{"res":0}}
```

After registration, an unauthenticated LAN client can invoke the WebUI API. Confirmed read-only calls include:

- `GetApiVersion` → WebUI API `0.3`
- `GetNetworkInfo`
- `GetAppList`
- `GetSourceList`
- `GetCurrentInputSource`
- `GetUsbInfo`
- `GetUIConfig`
- `GetDtvTime`
- `Echo`

The same sequence was executed from JavaScript inside the TV browser via `ws://127.0.0.1:3697`. The browser identified itself as Chromium `47.0.2526.106`, SRAF `4.0`, OB `v1.1`; the API returned WebUI `0.3`, network status, and `Sraf OpenBrowser`.

State-changing methods exposed by the same API include:

- `OpenApp`
- `OpenNativeUI`
- `SetInputSource`
- `ReturnToInputSource`

`OpenApp` was accepted for `Sraf OpenBrowser`, but arbitrary URL loading through its `deepLink` argument did not occur. Offline disassembly shows special deeplink handling for Netflix, Cobalt YouTube, and YouTube Kids; `Sraf OpenBrowser` is launched from its fixed `Openinet` configuration and ignored the supplied URL. The browser can load a LAN-hosted page and execute JavaScript when navigated manually.

**Impact:** Any host on the same LAN can query TV state and invoke UI/application controls without authentication.

Static inspection of `OpenNativeUI` shows it prepends the fixed `open_from_webui: ` event prefix and forwards the string through APM; no `system`, `exec`, or shell expansion is present in this path. A generic native-command injection is not evidenced.

`GetSymbolAddress` is present in the WebUI binary and internally wraps `dlopen`/`dlsym`, but static inspection of the command-table construction shows exactly 15 registered names: `RegisterSessionOwner`, `Echo`, `GetApiVersion`, `OpenApp`, `GetNFXTiles`, `GetSourceList`, `ReturnToInputSource`, `SetInputSource`, `GetCurrentInputSource`, `GetNetworkInfo`, `GetUsbInfo`, `OpenNativeUI`, `GetAppList`, `GetUIConfig`, and `GetDtvTime`. `GetSymbolAddress`, `LoadSharedObject`, and `UnloadSharedObject` are not registered WebUI commands. The loader is used internally by `TVClient` for a WAN-status symbol lookup. Five read-only remote variants produced no response; the session remained healthy and normal API calls continued to work. No remote shared-object or symbol primitive is confirmed.

## Firmware analysis

### Finding 3 — World-writable root-executed persistence hook

**Severity:** High after any local file-write primitive
**Status:** Confirmed in the recovered `v1.1.8` image; not verified against the installed `v1.1.9` image

`/etc/init.d/rcS` mounts `/Customer` and executes `chmod 777 /Customer`. It then executes `/Customer/bootlogo/FastLogo.sh` as root whenever that path exists, without checking its executable bit. The `/etc/profile` symlink points to `/Customer/profile`, whose root branch runs executable `/Customer/setup.sh`. The same profile checks `/Customer/enable_mount_config_rw` and mounts `CONFIG` read-write when that marker exists. Any unprivileged component able to create or replace files in `/Customer` would therefore gain a root-executed boot hook after reboot/login. No network file-write primitive has been demonstrated and no TV file was modified.

Evidence: [analysis/research/persistence-audit.md](analysis/research/persistence-audit.md).

### Finding 4 — Plaintext private RSA key shipped in rootfs

**Severity:** Medium; impact depends on the consumer
**Status:** Confirmed in the recovered `v1.1.8` image

`/etc/mheg5/m5key.pem` is a world-readable, plaintext 1024-bit RSA private key (`0775`). The consuming MHEG5 component was not included in the extracted tree, so key reuse and forgery impact remain unconfirmed. It is not the firmware-update signing key.

The official recovery package identifies the platform as:

- SoC: MStar/MediaTek `m7322`
- OS: embedded Linux, not standard Android
- Firmware package: `HLS90FJ-V3.12078`
- Package OTA version: `v1.1.8`
- Installed TV version: `v1.1.9`

The recovery package is older than the installed firmware and must not be flashed.

### Embedded key bank

Offline extraction from `analysis/secureboot/partitions/MBOOT.img` recovered only three public RSA keys (`RSAboot`, `RSAimage`, and `RSAupgrade`) plus AES material. All three public keys differ from the public keys bundled with the open-source MStar tool; the corresponding private keys are not present in the TV image. The tool's default private keys therefore cannot produce an update accepted by this MBOOT.

### USB-update feasibility (offline only)

The extracted MStar bootloader (`MBOOT-1106.0.10.402c9561`, dated 2020-04-14) contains a USB update path (`do_usb_bin_check`, `ota_zip_check_usb`, `do_usb_partial_upgrade_to_emmc`) and explicit integrity/authentication routines: CRC checks, SHA-256, RSA-2048, public-key/signature loading, `CheckSignature`, and raw-data/filesystem authentication. This strongly indicates that a modified image would be rejected unless the package format and required authenticity checks are satisfied; the exact acceptance path is not yet fully mapped.

The official `ChiefUpgrade_m7322_dvb.bin` script is a full reflash, not a safe incremental update: it removes and recreates `certificate`, `customer`, `brickbackup`, `brickreserve`, `CONFIG`, `APP`, `MSLIB`, `cusdata`, and other partitions before writing them. Each payload has CRC checks, and protected partitions call `store_secure_info` for signatures. A package assembled from this script cannot be considered non-bricking without an exact matching signer and a validated recovery path.

Offline disassembly also found a command-interpreter boundary in the upgrade handlers. `setUpgradeFileName()` formats `setenv UpgradeImage %s` with a caller-supplied filename and passes the result to the MBOOT command dispatcher; that dispatcher supports command separators (`;`) and variable expansion. The `do_nstar`/`do_bstar`/`do_ostar` handlers then load and execute script lines, but the script path includes `check_script_crc` and filesystem/header validation. This is a credible MBOOT command-injection lead, not a confirmed TV exploit: the automatic USB path still appears to select fixed names such as `/MstarUpgrade.bin`/`ChiefUpgrade_m7322_dvb.bin`, and no USB filename or update package was tested.

The firmware manifest assigns the `UPDATE` hotkey to native apps (`Jarves` and `Topaz`). The boot profile mounts `APP` and `CONFIG` read-only during normal startup. The recovered root filesystem contains `gdbserver`, BusyBox `telnetd`, and `sshd`/`telnetd` account entries, but no standalone `sshd`, Dropbear, or telnet daemon binary was found. `/etc/init.d/rcS` contains the exact commented startup command `/bin/telnetd -l /bin/sh`. Enabling it would require a write or code-execution primitive to change startup state or launch the command; it is not a configuration-only switch.

The writable `/Customer` partition is mounted before application startup. The root profile executes `/Customer/setup.sh` when it is executable, and starts APM using `/Customer/app.cfg`. These are high-value post-exploitation persistence points, but no tested network service provides file upload or arbitrary file-write access to them.

**Assessment:** technically possible only if a valid update package can be produced or an existing authenticity check is bypassed. It is not safe to test by inserting a modified USB package. No package was built or applied.

The official CHiQ service portal distributes firmware by serial number and warns that firmware is intended for troubleshooting; it specifically advises against updating a functioning TV when the available version may be identical or older: <https://aftersales.changhong.cz/firmwaresearch/>.

Relevant components recovered for offline analysis:

- `WebUIService-0.3`
- SRAF Chromium-derived browser
- Cobalt browser using SpiderMonkey 45
- DIAL 2.1 server
- `app.cfg` application manifest

The SRAF browser is launched with `--disable-web-security` only; no explicit `--no-sandbox` or `--disable-seccomp-filter-sandbox` flag is present. Its binary is a 32-bit ARM build identified as `chromium_v47.sraf`, built 2020-05-06 from a custom Seraphic branch. The Linux seccomp sandbox code is present, but runtime sandbox activation is not yet confirmed. The SRAF browser and `Sraf_Monitor` are configured as UID/GID `10020` with `CAP_SYS_NICE` only. Cobalt contains debugger-related code, but no remotely reachable debugger has been confirmed.

`chrome://sandbox` is not available in the TV browser (the browser returned a 404 page), so it cannot be used for runtime sandbox verification.

Static inspection of `sraf_browser_bin` found Chromium DevTools HTTP/WebSocket code and the hard-coded route `:9222/sraf` (`/json`, `/devtools/`, `DevToolsActivePort`). The launch configuration passes no remote-debugging flag, and TCP/9222 currently refuses connections. This is a compiled capability, not an exposed service on the current boot.

A local JavaScript probe also attempted `file:///etc/passwd` and `file:///proc/self/status`. Both returned status `0`, zero bytes, and a network error. No local file content was exposed.

## Current software paths

### Read-only WebUI client (2026-10-23)

Added `mstar_webui/`, a reusable Python client for TCP/3697. It uses the
`mstar-webui-c2s` WebSocket subprotocol, sends the known
`RegisterSessionOwner` request with `file:///index.html`, and exposes only the
eight confirmed getter names. State-changing methods are rejected before a
frame is sent. Timeouts, malformed responses, connection failures, a CLI, and
a local simulated WebSocket server are covered by `tests/test_mstar_webui.py`.
No live TV command was sent during this implementation; the two previously
observed private addresses were unreachable from the current host.

### GTK control dashboard (2026-10-23)

Added `mstar_webui/gtk_app.py` as a structured GTK3 interface with Dashboard,
Apps, Sources, Remote, and Findings tabs. The Apps/Sources actions are fixed,
reversible WebUI calls and require both an explicit control checkbox and a
per-action confirmation. No arbitrary deep-link, native-UI string, key event,
shell command, DIAL request, or exploit payload is accepted. The Remote tab's
direct TCP/3697 key inventory remains reference-only because `KeyMapping.xml`
provides key codes but no verified LAN key-injection command; its separate Home
Assistant image overlay is documented below. See
[analysis/research/remote-control-audit.md](analysis/research/remote-control-audit.md).

### Home Assistant remote bridge (2026-10-23)

The local Home Assistant instance exposes 47 `script.changhong_*` entities,
including power, navigation, source, volume/channel, media, colour, and numeric
commands. The GTK Remote tab discovers these through read-only `GET /api/states`
using the ignored `.env` credentials, then restricts execution to the discovered
entity IDs and `script.turn_on`. Its image mode overlays approximate clickable
zones on a bundled CHiQ replacement-remote reference; the button-grid mode is a
fallback. Sending a command requires a separate Home Assistant control gate and
per-command confirmation; no command was sent during this implementation. The
image provenance and model-mismatch caveat are recorded in
`analysis/research/remote-control-audit.md`.

1. Determine the SRAF renderer sandbox state without triggering an exploit.
2. Review public Chromium 47-compatible bugs for ARM/Linux applicability.
3. Characterize the exposed SRAF/HbbTV WebSocket on TCP/7681.
4. Confirm or reject arbitrary URL launch through the WebUI `deepLink` path.
5. Investigate browser-to-native boundaries only after a credible browser foothold is established.
6. Reverse-engineer the update container and verification flow offline before considering any image modification.
7. Map the native HbbTV/DIAL Binder launch path and determine where URL/security validation is enforced.
8. Verify whether the HbbTV endpoint token generation is predictable without attempting token recovery.
9. Compare the SRAF Chromium fork against its shipped launch arguments; `app.cfg` exposes no shell, Telnet, SSH, or maintenance executable.

## Candidate vulnerability areas

- **WebUI WebSocket:** LAN authentication is already bypassed. The binary contains internal `LoadSharedObject`, `UnloadSharedObject`, and `GetSymbolAddress` helpers backed by `dlopen`/`dlsym`, but the statically constructed 15-entry command table does not include them. The helpers are called from an internal `TVClient` WAN-status path, not from the WebUI dispatcher. No remote shared-object primitive is confirmed.
- **Shell enablement path:** BusyBox provides `telnetd`, and `rcS` includes the exact commented startup command `/bin/telnetd -l /bin/sh`. This is a useful post-exploitation endpoint, not an exploit: no tested LAN API can currently write `/etc/init.d/rcS` or execute an arbitrary program.
- **NetworkService local Binder:** the always-started `NetworkService` binary registers `mstar.networkservice` through the local Binder service manager and contains several `snprintf` → `system()` paths (`ifconfig`, IPv6 route/sysctl, DHCP/DNS helpers). The only `bind()` found is for a Unix-domain `/tmp/wpa_ctrl_<pid>-<id>` control socket used by `wpa_supplicant`; no TCP/UDP listener is present. These remain local Binder/API attack-surface leads, not LAN endpoints; no Binder transaction was sent and no WebUI method exposes them.
- **NetworkService command-injection candidate (offline, 2026-10-22):** `BnNSManager::onTransact()` dispatches transaction `20` (`StartWpaSupplicant`) after only `Parcel::checkInterface`; no caller-UID or permission check is visible. It reads a 256-byte argument and calls the native handler, which validates characters with the generic mode-3 whitelist. That whitelist explicitly accepts `&`, spaces, `/`, `=`, `.`, `_`, `-`, and alphanumerics, then formats `wpa_supplicant %s` and passes it to `system()`. `/etc/cap_control.ini` runs this service as UID/GID `2901` with `CAP_NET_ADMIN`, `CAP_NET_RAW`, `CAP_NET_BIND_SERVICE`, and `CAP_SYS_TIME`, so successful local abuse would be materially privileged even without root. This remains a local Binder candidate: the service is not exposed on the LAN, the browser is a separate UID `10020`, and no transaction was sent. Related `StartWpaCli` transaction `22` also reaches `system("wpa_cli %s")`, but its mode-4 whitelist only exposes a redirection character (`>`), not a demonstrated code-execution path.
- **TvManager Binder shell primitive (offline, 2026-10-22):** `TvManagerService::instantiate()` registers `mstar.TvManager`. `BpTvManager::executeShellCmd(android::String8)` sends transaction `0x53` (83); `BnTvManager::onTransact()` checks only the interface token before dispatching it, with no visible caller-UID or permission check. The service implementation passes the caller-supplied `String8` into `MSrv_Control_common::Command_execv`; the ARM literal table shows it builds `argv = {"sh", "-c", <caller String8>, NULL}`, and that helper forks and calls `execv("/system/bin/sh", ...)`. The service runs inside `tvos` (UID/GID `2900`, with `CAP_SYS_NICE|CAP_SYS_TIME|CAP_WAKE_ALARM|CAP_SYS_BOOT|CAP_KILL`). `WebUIService` links `libtvmanager.so` and runs with supplementary group `2900`, but its registered WebUI command table does not reference `executeShellCmd`; no other extracted executable imports the client method. No LAN-to-Binder path or live transaction was tested. This is a high-value local IPC candidate for shell access, not a confirmed remote exploit.
- **APM/appmgr local execution bridge:** `appmgr` registers the local Binder service `mstar.appmanager`, launches configured applications with `execve`, and uses `system()` for internal maintenance actions such as `cp -f`, mount, and umount. Its launch path also connects to the Unix socket `/dev/shm/BigBang_Socket`; the command buffer is assembled from the static `/Customer/app.cfg` application records and bounded to 5120 bytes before sending. No TCP/UDP listener, WebUI command, or DIAL route reaches this socket, and no arbitrary path or shell command input was identified. This is a post-compromise/local IPC surface, not a usable LAN jailbreak primitive.
- **APM argument path:** `OpenApp` forwards `deepLink` as an application parameter for selected apps. The configured `param_from_argv` targets are `resetNetflix`, `qjyBrowser`, `Vudu`, and `Amazon`; APM uses `execve` for application launch. For these targets the parameter is appended as raw argv text, enabling application-flag injection but not a shell command by itself. No shell binary or command interpreter is registered as an app.
- **SRAF Chromium fork:** Chromium `47.0.2526.106` is very old. Upstream Chrome 47 received dozens of security fixes, including high-severity memory-safety and cross-origin issues; applicability to this custom 2020 ARM fork must be established offline before any browser test.
- **SRAF DevTools:** DevTools support and a `:9222/sraf` route are compiled in, but no launch flag or listener was found. Current probing observed `connection refused`; no debugger protocol was used.
- **Cobalt/HomePortal debug surface:** `vibra_lite` contains WebDriver/remote-debugging settings and a `/tmp/browser_server.socket` debug socket, but the shipped `config.ini`/`app.cfg` sets no remote port and no additional LAN listener was found. This is local IPC/configuration evidence, not a confirmed network entry point.
- **SRAF/HbbTV service (TCP/7681):** `HbbTV.json` explicitly configures WebSocket port `7681`, Wall Clock UDP `7682`, and CSS endpoints `/hbbtv`, `/remote/hbbtv/`, `/css-cii`, and `/css-ts`. Static analysis of `libsraf_hbbtv_wsserver.so` shows path matching for `/css-cii` and `/css-ts`; incoming frame bytes are copied into `std::string` objects and queued to application callbacks, with no parser or authentication in this library. Plain HTTP requests hang; an upgrade outside the registered paths or without a valid path returns `403` from `libwebsockets`. No application frame was sent and the accepted subprotocol is not yet identified.
- **OpusHead truncation corpus (offline, 2026-10-23):** `analysis/video_decoding/media-tests/webm_opushead_truncated_8bytes.webm` contains a WebM/Opus track whose `CodecPrivate` is truncated to the eight-byte `OpusHead` marker. The container is recognized as WebM, while `ffprobe` rejects the intentionally malformed extradata with `Invalid extradata size: 8`. This exercises the suspected short-header boundary at the demux/codec interface without opening the file on the TV; no crash or exploitability conclusion follows.
- **Matroska variant (offline, 2026-10-23):** `analysis/video_decoding/media-tests/mkv_opushead_truncated_8bytes.mkv` carries the same truncated `OpusHead` in a `.mkv` container, which better matches the Matroska/Opus markers found in `libvdplayer.so`. It has not been tested on the TV; rejection would still only show an early format/extradata check.
- **Matroska live result (2026-10-23):** The `.mkv` variant was also rejected with `file not supported`, with no freeze or reboot. The USB media path is closed as a practical trigger for this hypothesis on the tested build.
- **USB media check (2026-10-23):** The GIF, patched-MP4, and truncated-WebM artifacts were each rejected by the TV with `file not supported`; no freeze or reboot occurred. This is consistent with early format/codec rejection, not a confirmed parser result. A known-good MP4 control from the same USB is still required.
- **HbbTV Wall Clock UDP (configured port 7682): confirmed memory-safety bug in the shipped binary:** `SrafCSSWCServer::startWCServer()` zeroes a 128-byte stack buffer, calls `recvfrom(..., 128, ...)`, then passes that buffer directly to unbounded `strcmp()` without adding a NUL terminator. An exactly 128-byte datagram containing no NUL therefore causes an out-of-bounds read and is a credible remote crash/DoS primitive when the listener is exposed. `StringToSrafWCMessage` also ignores the supplied length, but its fixed reads through offset 28 remain within the buffer. This is not evidence of code execution. The extracted image is v1.1.8 while the TV reports v1.1.9; UDP/7682 was closed on the tested boot and no datagram was sent. Detailed evidence: `analysis/research/hbbtv-wallclock-audit.md`.
- **Native HbbTV/DIAL Binder layer:** `libcs.so` registers the local Binder service name `CSS_DIAL_SERVICE_NAME` and exposes `CreateHbbTVApplication`, `SetAppLaunchURL`, `LaunchHbbTVApplication`, status, hide, and stop methods. The native launch wrapper accepts a URL string and forwards it to the WebTV service; no scheme/host validation is visible in this wrapper. The Binder transaction handler visibly checks only the interface token; no caller-UID/permission check was found in this layer. Separate APIs exist to add, remove, or clear the HbbTV security whitelist. This is an offline local attack-surface lead only: Binder is not exposed over the tested LAN ports, deeper WebTV validation is not yet mapped, and no launch call was made.
- **HbbTV DIAL/App2App endpoint (TCP/7681):** unauthenticated `GET /apps/HbbTV` returns the current HbbTV state and exposes a nominally tokenized `ws://.../remote/hbbtv/<token>/` URL. Its CORS response reflects an arbitrary `Origin`; read-only handshakes returned `101 Switching Protocols` with `Origin: https://attacker.example` for both `/remote/hbbtv/*` and `/local/hbbtv/*`, including arbitrary suffixes (`deadbeef`, `random-token`, `foo`). No subprotocol or additional authentication was required. Static analysis of `MediaSyncServer::handlePairingConnection` shows that the routine stores the suffix supplied by the first client and pairs a `local` and `remote` client when both present the same suffix; it does not visibly compare that suffix with the generated `m_local_random`/`m_remote_random` values. When pairing is enabled, `handlePairingMsg` forwards the complete incoming payload to the opposite socket with `lws_write`; no message parser, schema check, origin check, or per-message authorization is visible in this relay path. However, `m_enablePairing` is initialized to `0`, and no write to `1` or setter was found in this library. The binary contains `pairingcompleted`, `local paired`, and `remote paired` responses, but the relay path appears dormant in the tested build. The companion CSS-CII URL was advertised but returned `403` to the same handshake. HbbTV specifies local and remote endpoints to be paired between an HbbTV app and a Companion Screen; accepting both endpoint classes from arbitrary LAN clients is therefore an access-control weakness. Control impact and message authorization remain unconfirmed. Reference: <https://www.etsi.org/deliver/etsi_ts/102700_102799/102796/01.04.01_60/ts_102796v010401p.pdf>.
- **HbbTV endpoint-token generation:** `MediaSyncServer::createRandom()` seeds the process-wide PRNG with `srand(time(NULL))`; its helper hashes successive `rand()` outputs with MD5 and stores the hex digest as the endpoint suffix. MD5 does not add entropy, and second-resolution seeding makes tokens potentially predictable if the process start time and PRNG sequence are known. No token prediction was attempted. The endpoint also accepts arbitrary suffixes at the handshake layer, so token unpredictability is not currently an effective access-control boundary.
- **Live pairing check:** two controlled tests opened simultaneous `local` and `remote` WebSockets with the same attacker-chosen suffix (both connection orders). All four handshakes returned `101 Switching Protocols`; no server frame (`pairingcompleted` or otherwise) and no forced close was observed during a four-second receive window. Dynamic pairing is therefore not confirmed in the current TV state, despite the static relay/pairing logic above. No application payload was sent.
- **Screencast/Miracast:** separate Wi‑Fi Direct/display-casting path; it does not expose a shell, SSH, Telnet, or a confirmed LAN code-execution primitive. Dropped from the shell-access plan.
- **DIAL service (TCP/56789):** `libdialapm.so` hard-codes the Mongoose listener to port `56789` and implements `GET, POST, OPTIONS` under `/apps/`. `GET /apps/YouTube` and `GET /apps/Netflix` return application state without authentication. The status response formats `Access-Control-Allow-Origin: %s` from the request origin; live tests confirmed reflection of arbitrary origins, despite per-application `allowed_origin` entries in `dialappsetting.ini`. This confirms a CORS policy weakness for read-only status endpoints; the separate launch/overflow test is documented below.
- **DIAL Amazon status (read-only, 2026-10-22):** `GET /apps/AmazonInstantVideo` returns `200 OK`, `state=stopped`, and `allowStop=true`. The configured DIAL name is `AmazonInstantVideo` (not `AMAZON`); its launch payload prefix is `--dialpayload` and its allowlisted origin is `atv-ext.amazon.com`. Supplying `Origin: https://attacker.example` still produces `Access-Control-Allow-Origin: https://attacker.example`, confirming the same unauthenticated CORS reflection for Amazon status. No POST, DELETE, or launch request was sent.
- **DIAL payload-length lead (offline):** `dial_start_app` builds the launch argument in a fixed 6144-byte stack buffer using bounded `snprintf`, but several paths add the formatter's would-be output length to the running offset without clamping it to the bytes actually written. A DIAL payload longer than the remaining buffer could therefore make the next `6144 - offset` size calculation underflow and turn a later `snprintf` into an overwrite. The request-body path accepts an 8192-byte working buffer, so the condition appears reachable in principle. This is an unconfirmed crash/code-execution lead; the controlled 3000/4000-byte tests below did not reproduce it.
- **DIAL Amazon launch path (offline, 2026-10-22):** Ghidra decompilation confirms `dial_start_app()` URL-encodes the Amazon payload according to `payload_urlEncoded=1`, appends the configured `--dialpayload` prefix, and then calls `APM_RequestToRunWithParam()` with the resulting argument string when no app-library override is configured. This is an argument-injection surface into the Amazon executable, not a shell invocation; no POST was sent and no launch was attempted during this review.
- **Live overflow attempt:** after reboot, TCP/56789 was reachable. A 7000-byte neutral POST was rejected by the HTTP parser with `413 Request Entity Too Large`. Two accepted Netflix POSTs containing 3000 and 4000 `%` characters returned `201 Created`, started Netflix, and left DIAL/HTTP alive; the applications were then stopped via the normal DIAL `DELETE` route. No crash or service restart occurred. The suspected internal overflow was not reproduced, and no shell or code-execution primitive was obtained.
- Final scan after cleanup: `3697`, `7681`, `56789`, and `56790` open; `22`, `23`, `7682`, and `9222` closed.
- Control-route probes (`/run`, `/hide`, `/dial_data`) were not accepted with safe `GET`/`OPTIONS`/`DELETE` requests; no control-origin bypass has been demonstrated.
- Static DIAL parsing extracts one application path segment and URL-encodes it before `dial_data` file access. No path-traversal primitive was established from this code path.
- **Update parser/bootloader:** high-value offline lead. The filename-to-`setenv` path reaches a shell-like MBOOT dispatcher, and upgrade scripts are executed after CRC/filesystem checks. Reachability from the automatic USB filename scanner and the effect of the current signature checks remain unconfirmed; probing it with a modified package is unsafe. A public older MStar advisory describes a similar USB-upgrade filename command-injection class: <https://seclists.org/bugtraq/2018/May/5>.

No code-execution or persistence payload has been sent, and no persistence has been attempted.

## Safety notes

- No firmware was installed.
- No persistent TV file was modified.
- No destructive command was sent.
- Tests performed against the TV were limited to protocol negotiation, read-only API calls, and reversible `OpenApp` requests.
- HbbTV testing used only handshakes, ping/pong, and one minimal benign App2App text frame; no CSS control frame or HbbTV launch/hide/stop frame was sent. The separate DIAL test used only reversible Netflix start/stop requests.
- All temporary LAN HTTP probe servers were stopped after testing.
- No USB update package was created, inserted, or executed.

## Latest non-destructive network baseline (2026-10-22)

The TV was reachable on the private LAN. TCP `3697` remained open and returned HTTP `403` to non-WebSocket probes. TCP `7681` remained open but behaved as a WebSocket-only endpoint. TCP `7682`, `9222`, `56789`, and `56790` were closed at scan time; the DIAL/HTTP services are therefore state-dependent in this boot. No malformed UDP datagram, WebSocket application frame, DIAL control request, browser exploit, or firmware operation was attempted.

### Active protocol verification

- TCP `3697` accepted the standard `mstar-webui-c2s` and `mstar-webui-s2c` handshakes. `RegisterSessionOwner` succeeded on both channels (`res: 0`). Read-only `GetApiVersion`, `GetNetworkInfo`, `GetCurrentInputSource`, `GetUsbInfo`, and `Echo` calls all returned normally. No state-changing method was sent.
- TCP `7681` returned `101 Switching Protocols` for `/remote/hbbtv/test` and `/local/hbbtv/test` with an arbitrary suffix and no subprotocol. `/hbbtv` returned `403`; this specific handshake check sent no application frame.
- A neutral WebSocket `ping/pong` check succeeded on both `/remote/hbbtv/ping-test` and `/local/hbbtv/ping-test`; both sessions then closed cleanly with code `1000`. No application message was sent.
- One minimal App2App text frame (`{"type":"ping"}`) was sent to `/remote/hbbtv/benign-test`. The TV returned no application message or error during a four-second observation window; TCP `7681` remained open afterward. No paired client was present and no control action was triggered.
- A controlled pairing check opened `/local/hbbtv/pair-probe-2026` and `/remote/hbbtv/pair-probe-2026` simultaneously, then sent the same benign ping from the remote side. Both handshakes succeeded, but the local side received no relayed frame or pairing event. Both sockets closed cleanly; pairing remains unconfirmed/inactive.
- Offline ARM disassembly confirms `MediaSyncServer::onMessage` first calls the pairing relay, then passes the raw frame (length-bounded `std::string`) to registered CSS-CII/TS observers when the socket has a known client ID. The observer handlers perform no visible JSON/schema parsing in this library; they queue the raw bytes to the local event dispatcher. Unknown client IDs and zero-length frames are dropped. This is an unauthenticated raw-message path, but no native action or shell primitive is exposed by the inspected code.
- WebUI read-only enumeration returned one runtime app (`Sraf OpenBrowser`), the configured UI app list (Netflix, Cobalt YTTV, Amazon, widgets, Screen Cast, and Sraf OpenBrowser), and normal input sources. No shell, terminal, maintenance, SSH, or Telnet app was exposed. `GetDtvTime` returned an unset epoch-like value (`1970-01-01`), which is unrelated to shell access.
- A direct remote `GetSymbolAddress` request (using plausible module/symbol fields) produced no response, while a fresh session immediately returned normal `GetApiVersion` and `GetNetworkInfo` responses. This is consistent with the helper being compiled but absent from the registered WebUI command table; no loader or symbol lookup was reached.

After the TV restart, TCP `56789` (DIAL) and `56790` (HTTP companion service) returned to `open`; TCP `3697` and `7681` also remained open. TCP `22`, `23`, `7682`, and `9222` remained closed.

A full TCP scan (`1-65535`, 2026-10-22) confirmed the same four open ports (`3697`, `7681`, `56789`, `56790`); 69 ports were filtered and all remaining ports were refused. No additional remote service was found.

TCP/56790 identifies only as `tcpwrapped`. Read-only requests to `/`, `/apps/`, `/status`, `/json`, `/device`, and `/dial_data` all returned the same `HTTP/1.1 404 Not Found` response (`Error 404: Not Found`). No unauthenticated file, upload, debug, or shell route was identified.

### Static APM/appmgr review (2026-10-22)

`appmgr` exposes the local Binder service `mstar.appmanager`, launches configured applications with `execve`, and contains internal `system()` calls for maintenance commands (`cp -f`, mount, and umount). Its local launch bridge connects to `/dev/shm/BigBang_Socket`; the command buffer is assembled from `/Customer/app.cfg` records and checked against a 5120-byte limit before sending. No network listener or WebUI/DIAL route reaches this Unix socket, and no arbitrary shell input was found. This remains a local/post-compromise surface, not a direct software-only LAN jailbreak path.

### Static HbbTV CSM callback review (2026-10-22)

`libsraf_hbbtv_adaptor.so` exports `Sraf_CSM_LaunchCSApp`, `Sraf_CSM_SetAppLaunchURL`, and related Companion Screen Management functions. `LaunchCSApp` only packages an operation code and invokes a previously registered callback; `SetAppLaunchURL` copies a caller-provided string into a `std::string`. No `system()`, `exec*`, file-write, or shell operation is present in these wrappers.

The only observed `SetAppLaunchURL` caller is an internal JSON/IPC handler in the adaptor (it reads the `app_launch_url` field). The WebSocket implementation is a separate library and has no direct call to these CSM exports; no registration or network path from TCP/7681 to the callback was established. This remains an internal app-control surface, not a demonstrated LAN-to-shell primitive.

The current live check found `3697`, `7681`, `56789`, and `56790` open; `22`, `23`, `7682`, and `9222` closed. Read-only requests to thirteen common paths on `56790` all returned the identical 30-byte `404 Not Found` response. No secondary HTTP, upload, debug, or shell route was identified.

The adaptor also contains SSDP/DIAL discovery constants and UDP `sendto`/`recvfrom` calls, but no TCP listener, dynamic loading of `libcs.so`, or network-to-Binder bridge. This discovery code does not change the conclusion: HbbTV DIAL remains local Binder-only on this firmware.

The current read-only `GET /apps/HbbTV` still reports `stopped`; its advertised remote App2App URL accepts a WebSocket handshake, while the advertised CSS-CII and CSS-TS URLs returned `403`. No application frame or control operation was sent.

### Chromium/SRAF native boundary review (2026-10-22)

`/Customer/app.cfg` launches the browser as:

`--sraf-app=HbbTV --enable-plugin-in-process --disable-web-security`

No `--no-sandbox`, remote-debugging, SSH, Telnet, or shell flag is present. The binary contains Chromium 47 sandbox/zygote code and imports `chroot`, `clone`, `prctl`, `execv`, `execve`, and `system`; these imports are not evidence that page-controlled input reaches a command sink.

The renderer/browser IPC surface includes `FrameMsg_SrafExtensionExecuteRequest` and `_IpcMessageHandlerClass::OnSrafExtensionExecuteRequest`. The browser links `libsrafcustomjs.so` and imports `srafExternInit`, `srafExternFinalize`, and `srafGlobalInitializePerRender`; the library was missing from the initially extracted tree but is present inside `APP.img` and was recovered for offline inspection.

The missing `libsrafcustomjs.so` was recovered read-only from `APP.img` and inspected. It registers two demo classes (`mtvapiA` and `mtvapiB`) with names such as `getIp`, `setNetwork`, `addEventListener`, `setCarBrand`, `getPersonalInfo`, `flyTo`, and `goHome`. Its dynamic imports are limited to C++ runtime, memory movement, time, logging, and pthread functions; it has no `system`, `exec*`, socket, file-open, or file-write import. The custom-JS layer therefore does not expose an obvious shell or persistence primitive.

The visible `SrafPluginUnittest` and `SrafPluginControllerUnittest` objects are test-style wrappers. Their registered names (`add`, `minus`, `trigger`, `getController`, `print`, `printArray`, `printObject`, `printVector`, `hello`, `world`) and inspected ARM bodies operate on counters, strings, V8 objects, and containers. No `system()`, `exec*`, file-write, socket, or update operation is present in these methods. They are not a shell primitive.

`libbrowser_client.so` also exports `detect_process(const char*)`, which formats `ps | grep -c %s` / `ps w|grep -c %s` into a buffer and calls `popen()`. The only observed browser-client call passes the fixed literal `sraf_browser_bin`; no URL, WebSocket field, JavaScript argument, or DIAL value reaches this function in the inspected call path. The duplicate APM-server helper has the same fixed-process-check role. This is a hardening issue and a future audit target, not a demonstrated command-injection route.

The browser's only direct `system()` call is in `sraf::MsgHandleContext::HandleAsyncIPCOnUI(Json::Value)`. Its argument resolves to the fixed literal `./sraf_input_engine &`; the surrounding JSON/UI state selects the asynchronous IME task but does not build the command string. The `execv()` call site similarly forks and launches a locally derived executable path after checking local filesystem state; no page-controlled command string was identified. These native process calls are therefore not a demonstrated JavaScript-to-shell bridge.

The browser configuration disables web-security checks, so a renderer foothold could reach local HTTP/WebSocket services more easily than a normal Chromium page. Existing file-URL probes still returned zero bytes/network errors, and DevTools port `9222` remained closed. No browser exploit, renderer escape, arbitrary native message, or shell/persistence path has been demonstrated. The remaining useful static work is to audit `sraf_js_get_app_user_js` and the `OnSrafExtensionExecuteRequest` dispatcher; sending exploit JavaScript or malformed IPC is not justified by the current evidence.

`libsraf_core.so` exposes `sraf_js_get_app_user_js(std::string&)`. For the active app it loads built-in JavaScript and calls `js_get_custom_bufs`, which constructs resource paths of the form `<resource-dir>/javascripts/<AppID>.dat`; the shipped archive contains encrypted files such as `Twitter.dat`, `Facebook.dat`, and `Picasa.dat`. A separate branch reads a plain file only when the per-app integer setting `EnableCustomPlainJs` is enabled, using the configured `CustomJsPath` value. The only matching shipped configuration is `sraf/config/NRGPortal.json`, where `EnableCustomPlainJs` is `0` and `CustomJsPath` is empty. No network setter for these settings was found. This is a local script-loading/customization feature, not a shell or persistence primitive; even if enabled, the browser reads the file as UID/GID `10020` and does not execute it as a native process.

The shipped `/etc/cap_control.ini` assigns `SrafBrowserEngine` UID/GID `10020` with only `CAP_SYS_NICE`. The boot profile starts `appmgr` in `--enable_no_root` mode when the capability-control setup is present. Therefore a Chromium renderer compromise would, by design, be an unprivileged foothold; a separate local privilege-escalation or appmanager/Binder escape would still be required for root-level persistence or enabling `telnetd`.

The `SrafPluginClient` vtable was also mapped offline. It contains only seven small methods (plus the destructor entries); the ARM bodies are trivial return/initialization stubs and do not call `sraf_config_set_*`, `sraf_ipc_client_*`, `open`, `write`, `system`, or `exec*`. This JS-visible client object does not provide a file-write, configuration-mutation, or command-execution bridge in the shipped browser.

A fresh passive SYN scan found the same service state: `3697`, `7681`, `56789`, and `56790` open; `22`, `23`, `7682`, and `9222` closed. No SSH/Telnet/DevTools listener has appeared.

### External vulnerability research (2026-10-22)

- A public MStar advisory documents command injection through malicious USB-upgrade filenames on some MStar set-top boxes: <https://github.com/Ivan-Markovic/Command-injections-via-USB-upgrade-in-MSTAR-Set-Top-box>. Our firmware contains a related MBOOT/update parser lead, but model-specific applicability is unconfirmed. Testing would require USB insertion and reboot and remains out of scope because of brick risk.
- CHiQ's official service portal requires the device serial number and warns that firmware is intended for repair; no public U43H7L package matching this build was found: <https://aftersales.changhong.cz/de/firmwaresearch/>.

The same portal was queried read-only with the reported device serial on the German, English, French, Czech, and Belgian endpoints. All five returned “software not found for this serial number.” No public package matching `1.0.3.0.20210319160335_5.1.3_CHiQ_U43H7L_v.1.1.9` was located. The serial is intentionally not retained here.

### Exact-version public search (2026-10-22)

Internet Archive metadata searches for `U43H7L`, `HLS90FJ`, `CHIQ_U43H7L`, `JUC7.820.00242703`, and `1.0.3.0.20210319` returned zero items. Chinese repair indexes contain unrelated Changhong packages for other chassis (for example LM38i, ZLH/ZLS, or MT9216); none matches `HLS90FJ-iU`, `m7322`, or the reported 2021 build. These packages must not be treated as interchangeable firmware.

The local official `ChiefUpgrade_m7322_dvb.bin` is an older `v.1.1.8` package for chip `m7322` (the TV reports `v.1.1.9`). Its 64-KiB plain-text MBOOT script contains `force_overwrite`/partition recreation commands for certificate, customer, MBOOT, rootfs, APP, and other partitions, followed by CRC and secure-signature records. It is useful for offline parser comparison only; modifying or installing it would be a full-flash operation, not a safe shell-enablement update.

### Browser source and Prime version search (2026-10-22)

The matching upstream Chromium source is public at the official Chromium mirror, including tag `47.0.2526.106`: <https://github.com/chromium/chromium>, <https://chromium.googlesource.com/chromium/src/%2B/47.0.2526.106/>. This is upstream Chromium only; the TV runs a vendor SRAF/CHiQ fork, and no public source tree or patch set for that fork was found.

Public U43H7L product pages confirm Prime Video support but do not publish an app build number: <https://device.report/chiq/u43h7l>. No public Prime/Amazon package matching this TV or its `v.1.1.9` firmware was found. The exact Prime version therefore requires either a matching firmware filesystem/package or a read-only version display exposed by the TV; current LAN APIs do not expose it.

The exact upstream snapshot is stored locally at `analysis/chromium-47.0.2526.106/`; its compressed archive SHA-256 is `2e6e210860097d25a79015024636ab80a44b5d48abad4389cc6e1c1037133d1f`. The source audit is in `analysis/research/chromium47-source-audit.md`. The large source snapshot is intentionally excluded from Git; only the audit and hash are tracked.

### Safe browser feature probe (2026-10-22)

`analysis/research/probes/chromium47-safe-probe.html` fingerprints the reported Chromium version, PDF MIME/plugin presence, selected JavaScript features, and iframe sandbox API. It performs no file reads, socket/WebSocket connections, PDF loads, malformed input, or persistent change.

The TV-side result reported Chromium `47.0.2526.106`, one browser plugin, `27` MIME types, no exposed `application/pdf` MIME handler, no WebAssembly or Proxy, but Symbol, Uint8Array, WebSocket, postMessage, and the iframe sandbox API. This is a feature fingerprint only.

### Offline Chromium marker audit (2026-10-22)

`analysis/research/probes/chromium47-offline-audit.py` reads the extracted ARM binary without executing it. The target is ELF32 ARM, 36,935,984 bytes, SHA-256 `3dfbd071c242d6fa10e502dd2d1f1e5f79c5f9a99108593fd730a6118897a74c`. Printable markers include `application/pdf`, `PPB_PDF;1`, V8/Blink symbols, and `FrameMsg_SrafExtensionExecuteRequest`; no `WebAssembly` marker was found. The binary contains strings for sandbox command-line switches, including `--no-sandbox`, but `/Customer/app.cfg` does not enable them. These are component/feature markers only and do not establish a reachable vulnerability or exploit path.

### Root console / telnet check (2026-10-22)

The extracted rootfs has a physical serial console configured: `/etc/inittab` respawns `-/bin/sh` on `ttyS0`, and the boot environment sets `console=ttyS0,115200`. This is a UART path, not a LAN service. `/etc/init.d/rcS` contains a commented `/bin/telnetd -l /bin/sh` line, but no `telnetd` binary or BusyBox `telnetd` applet was found in the extracted rootfs; only the BusyBox telnet client is present. No software-only route to enable that shell was identified.

The same browser binary also contains Chromium DevTools protocol code and the `remote-debugging-port` switch. The active `SrafBrowserEngine` entry does not pass that switch, and the TV-side scan found no port `9222`. `OpenApp` exposes only `appName` and `deepLink`; `SrafBrowserEngine` is not marked `param_from_argv=y` in `app.cfg`, so the static configuration gives no supported way to inject a DevTools argument.

### Public board photos (2026-10-22)

Public parts listings identify the U43H7L mainboard as `JUC7.820.00242703 / C430Y19-7N / HLS90FJ-iU`; the photographed board has the same markings and a matching U43H7L label: <https://www.ebay.de/itm/285943464271>, <https://vareza.de/u43h7n-juc7-820-00242703-c430y19-7n-hls90fj-iu-mainboard.html?language=de>. The available top-side photos do not expose a clearly labeled UART header or pad. They confirm board identity only; they do not identify the `UART-TX`/`UART-RX` physical pads.

The available mainboard schematic (`analysis/video_display/schematics/mainboard-page-8.png`, sheet 8/15) marks separate `UART-TX` and `UART-RX` nets next to the HDMI2 block, inside a green `ISP debug` annotation. The arrows point to schematic page 2; they are net cross-references, not HDMI connector pin numbers. This page provides no physical test-pad reference, voltage, or UART ground pin, so the exact board header cannot be identified from the supplied documentation. HDMI2 pins must not be used as UART pins.

### Service-document cross-check (2026-10-23)

No exact U43H7L/JUC7.820.00242703 service manual with a physical pad map was found. Parts listings independently identify the U43H7L board as `JUC7.820.00242703 / C430Y19-7N / HLS90FJ-iU` ([AME](https://www.ame.cz/Elektronika/Dily-pro-TV-LCD-Monitory/Zakladni-deska-main-board/LCD-modul-zakladni-deska-Changhong-Chiq-JUC7-820-00242703-main-board-C430Y19-7N-UHG7LSS01-HLS90FJ-iU-2019-7-17-d26068817), [Vareza](https://vareza.de/u43h7n-juc7-820-00242703-c430y19-7n-hls90fj-iu-mainboard.html?language=de)).

The closest public platform reference is an MSD6886 service manual. It documents an optional factory-menu UART switch (`Factory -> Options -> UART -> on`) and a vendor USB-serial service connection, but it is for another TV model and does not prove the same physical connector or enable state on this CHiQ. The manual also describes DeviceID/password-gated MStar debug tooling, so an exposed UART may still be output-only or gated ([service-manual reference](https://manualzz.com/doc/81046142/hisense-msd6886-service-manual)).

The apparent add-on connector on the photographed board is the white header silkscreened `WiFi`; the detached shielded daughterboard and cable are therefore most likely the WLAN/Bluetooth module, not a general expansion or UART header. No pinout or voltage was found; do not attach a serial adapter to it.

### Neutral WebSocket canary (2026-10-22)

On TCP/7681, a WebSocket handshake to `/remote/hbbtv/safe-canary-20261022` returned `101 Switching Protocols`. One 66-byte masked text frame was then sent: `{"type":"probe","marker":"chiqtvhack-safe-canary","action":"none"}`. The TV returned no application response during a two-second observation window; the client sent a normal close (`1000`). Ports `7681`, `3697`, `56789`, and `56790` remained reachable afterward. No exploit syntax, malformed frame, file path, command, or state-changing control message was sent.

### WebUI/APM deep dive (2026-10-22)

The ARM disassembly reconstructs the WebUI dispatcher as a fixed hash table. `RegisterSessionOwner` is handled separately; the dispatcher contains the other 14 public methods. The strings `GetSymbolAddress`, `LoadSharedObject`, and `UnloadSharedObject` are present only as internal helper/debug strings and are not registered network commands.

`OpenApp(appName, deepLink)` passes the selected application and a length-counted parameter to APM (`APM_RequestToRun`/`APM_RequestToRunWithParam`). The input is built with `std::string`; no shell formatter, `system()`, `exec*`, or fixed-size copy is present in this WebUI path. Netflix, Cobalt YouTube, and YouTube Kids receive fixed prefixes; other app names are resolved by APM's configured application table.

`OpenNativeUI(command)` prepends the fixed event prefix `open_from_webui: ` and sends it through APM event/request APIs. The command length is calculated with `strlen()` and passed as an event size; no shell invocation is present in this function. The shipped UI configuration exposes only `open_miracast: default`, `open_media_player: main`, and `open_settings: default` native actions.

The complete handler review found no WebUI import of `system`, `exec*`, or `popen`. `SendEventToApp()` clears a fixed 0x108-byte APM record, then stores the caller-controlled string pointer and `strlen()+1` in the record; no local length cap is visible. This is a possible APM receiver length/DoS audit lead, not a code-execution primitive. No oversized event was sent.

The destination is the APM default application (`HomePortal`, configured as `/applications/webui/engine/vibra_lite`), not a Unix command interpreter. The event wrapper uses a fixed 0x108-byte stack structure and `APM_SendEventEx`; the only WebUI-side event parser found is for the unrelated `set_focus: ` notification. The HomePortal executable contains generic deep-link/event code but no literal `open_from_webui` handler or shell import; receiver behavior remains unconfirmed without sending a state-changing native-UI request.

`GetAppNameFromUrl()` uses an exact URL-map lookup, not a prefix or wildcard match. The fixed `file:///index.html` owner registration therefore bypasses session ownership but does not provide arbitrary URL-to-app mapping.

A fresh live check confirmed the distinction: `file:///not-mapped.html` returned `res:1`, `file:///index.html` returned `res:0`, and `GetApiVersion` then returned `0.3` on the same connection.

Live read-only verification reached all getter methods normally. A direct `GetSymbolAddress` request produced no response, while a fresh session continued to answer `GetApiVersion` and `GetNetworkInfo`; no remote loader or symbol lookup was observed. The remaining useful WebUI work is receiver-side parsing of the APM `open_from_webui:` event, which requires offline inspection only; no state-changing WebUI method was sent in this review.

### WebUI event receiver audit (2026-10-22)

`SendEventToApp()` creates a fixed 0x108-byte APM record (event type `12`) and calls `APM_SendEventEx` for the configured default app. `OpenNativeUI()` supplies the fixed `open_from_webui: ` prefix and only falls back to `APM_RequestToRun`/`APM_PostEventEx` if that send fails. There is no shell formatter or executable path in this route.

`vibra_lite` has generic Cobalt `OnApplicationEvent()`/`OnDeepLinkEvent()` code and only imports APM input APIs. It contains no `open_from_webui` string and no `system()`/`exec*` import. The shipped HomePortal JavaScript does not register an application/deep-link callback; the platform-side consumer of event type 12 is therefore not identified. No live native-UI event was sent because that would change TV state.

### SRAF APM input bridge audit (2026-10-22)

`libbrowser_client.so` uses a fixed input loop (`APM_WaitInputEvent` -> `APM_HasInputEvent` -> `APM_GetInputNonBlock`) with a 516-byte buffer. It accepts raw input categories `0`, `1`, `3`, `15`, and `17`; other categories are discarded. Accepted records are converted to `SrafInputEvent` key, pointer, or platform data. The converter has no string parsing, file operation, `system()`, or `exec*` call.

This is the SRAF browser input path, not the HomePortal receiver for WebUI event type `12`. It rules out the shared browser input normalizer as a command sink, but does not identify the final event-12 consumer. No live event was sent.

### APM privilege and launch configuration (2026-10-22)

`/Customer/profile` starts `bigbang` with `--enable_no_root` when `/etc/cap_control.ini` is present. The configured identities are `APPMGR` UID/GID `2900` with `CAP_SYS_NICE|CAP_KILL`, `WebUIService`/`HomePortal` UID/GID `2903` with `CAP_SYS_NICE`, and `SrafBrowserEngine` UID/GID `10020` with `CAP_SYS_NICE` only. The active SRAF command line contains only `--sraf-app=HbbTV --enable-plugin-in-process --disable-web-security`.

The only MstarLauncher remote-inspector option is commented out in `app.cfg`; no active launch entry enables it. A browser compromise would therefore still require a separate local privilege or IPC escape before it could reach the APM shell or persistence paths.

### WebUI APM argument-target cross-check (2026-10-22)

`OpenApp` accepts an application name before passing it to APM, so the static `param_from_argv=y` entries were checked against the actual `APP.img`. The configured `RESET_QJY` and `Vudu` executables are absent from the shipped image and appear to be stale configuration; they do not provide a usable launch target. The active `Netflix_resetNetflix` target only implements Netflix reset/cache operations. `AMAZON` is present and accepts application parameters, but its visible command-line markers are app-specific (`--deeplink`, `--dial-payload`, `--js-args`); no shell or executable-path argument is exposed. The binary also contains inspector/WebSocket code and imports `system()`/`popen()`, but no data flow from APM parameters to those calls or active inspector listener was established. This leaves an app-argument launch surface for further offline review, not a demonstrated WebUI-to-shell path.

### Amazon Lua command sinks (2026-10-22)

Static decompilation identifies the `system()` wrapper at `0x00963828` as a Lua `os.execute`-style handler: it obtains argument 1 as a string, passes it directly to `system()`, and returns the status. The `popen()` wrapper at `0x0096294c` matches Lua `io.popen`, including the command string and optional mode. These are real local command sinks inside `ignition`, but no WebUI/JavaScript binding, deep-link conversion, or remote inspector route to the Lua state was established. Treat this as an offline candidate only; no Amazon launch was attempted.

`JSScriptHost::_executeScript()` and `LuaScriptHost::_executeScript()` both resolve a plugin-relative path through `PluginPath::getPath()` before execution; the former invokes the JavaScript engine and the latter calls `LuaState::doFile()`. The JS/Lua bridge found in `JsObjectToLuaTableConverter` converts values but does not execute Lua source. This makes the `os.execute`/`io.popen` sinks local plugin-script capabilities, not a demonstrated remote-WebUI primitive.

### Amazon plugin and OTA trust boundary (2026-10-22)

The APP image contains Amazon Ignition plugins under `/applications/Amazon/plugins`, including Lua/JavaScript sources and per-plugin JSON manifests. The image metadata marks these files owner `10045`, group `2900`, mode `0550`; `/Customer/profile` mounts the APP filesystem read-only during normal boot. This is not an application-writable persistence location.

The OTA framework is present as a dependency and uses a production HTTPS inventory endpoint (`https://softwareupdates.amazon.com/software/inventory/thirdparty`). Downloaded packages are staged under `user://.../workspace/`, then checked by `PackageExpander::_validateSignature()` through `ValidationFacility`; the plugin contains a bundled `internal/assets/ota.pub` public key. `DefaultLuaSignatureValidator::validate()` and `DefaultJsSignatureValidator::validate()` accept only paths in the installed plugin group without text validation; other script paths are passed through `IG01TextValidation`. This makes an unsigned replacement package or user-cache script insufficient by itself.

The shipped Stark app does fetch remote `index.js` over HTTPS and executes it with `eval()`. Its local bootstrap accepts `--js-args="--blastHost=..."`; `_passFlagsToJsEnvironment()` separately exposes `--deeplink`, `--dial-payload`, and `--js-args`.

Static APM disassembly shows `RequestToRunWithParam` passing the caller string through `CheckParameterIsFromArgv` into `ExecuteProgram` (`FUN_0001a0ec`); `FUN_000180f0` appends it raw to the command sent to BigBang, which parses argv and calls `execve`. This creates a credible WebUI-to-Amazon-flag path (not a shell injection); a controlled attempt returned a reversible `OpenApp` response but produced no request to the local HTTP canary, so live exploitability remains unconfirmed.

### Ignition JavaScript file bindings (2026-10-22)

The `Amazon/bin/ignition` binary contains a `fileSystem` namespace with a `getFileContentsAsString` binding. The binding accepts one JavaScript string, obtains the current compartment's extension, and calls `LinuxFileSystemFacade::openFile(path, mode=2)`, `getFileSize(path)`, and `FileHandle::read()`. The reviewed method has no visible `PluginPath` group check or canonicalisation before opening the supplied path. This is a potential arbitrary-file-read primitive for JavaScript running inside Ignition; it is not a shell or write primitive.

`PluginJavaScriptBinder::setFileSystemExtension()` stores the extension at binder slot `this+0x54`; `bindNonStaticExtensions()` conditionally registers that slot and defines its JS function. Static inspection confirms the binding/registration path exists, but does not prove that a remotely supplied Stark script can reach it on this firmware.

The related `network.http.data.createFileConsumer(path)` binding is more restricted. The binary's `PluginFileGroup` table maps group `2` to `USER_VAR` and group `4` to `TEST_DATA`; `HttpResponseConsumerFactory::createFileConsumer()` accepts only those groups and otherwise returns a null consumer. Stark's normal downloader first resolves a basename under `user://.../web-cache/`, so the observed HTTP fetch path is a cache write, not an arbitrary filesystem write.

No JavaScript, file path, or file-read probe was sent to the TV. The prior controlled `--blastHost` attempts produced no local canary request, so the remote reachability of these bindings remains unverified.

### Potential OS-information reads (offline only)

The shipped `/etc/passwd` assigns `AMAZON` and `RESET_AMAZON` UID/GID `10045`. Boot code creates `/Customer/AMAZON`, mounts it separately, and applies mode `0700` plus owner `10045:10045`. If the `fileSystem` binding were reachable from a running Amazon script, likely readable targets would include `/proc/self/status`, `/proc/self/cmdline`, `/proc/self/mounts`, `/etc/passwd`, and Amazon-owned `/Customer/AMAZON/*`. Access to root-only files, other app-private directories, or kernel-sensitive paths would still depend on normal Linux permissions and procfs policy. This remains a static capability assessment; no path was requested from the TV.

### Stark remote-index execution boundary (2026-10-22)

The Stark bootstrap fetches `/index.js`, then executes the response with `eval(indexJsContents)` before calling `BlastIgnition.getBlastConfig()`. It takes the returned `files` array and, when the first entry has `location === 'local'`, immediately calls `launchBlast()`. JavaScript resources are then executed with `include(resource.filepath, true)`; Lua resources are passed to the stylesheet loader. Otherwise the listed resources are downloaded into `user://.../web-cache/` and then included. This means a reachable, attacker-controlled `index.js` would already be arbitrary Ignition-JavaScript execution; the `fileSystem` binding is an additional read primitive, not the first execution step. The exact validation performed by `BlastIgnition.getBlastConfig()` is not present in the extracted Stark scripts, and the `blastHost` route was not live-confirmed.

### Safe `/proc` read probe attempt (2026-10-22)

A temporary local server served an `index.js` that would read only `/proc/self/status` and report the `Uid:` line through a second local request. The WebUI session registered successfully and one `OpenApp(AMAZON, --js-args=--blastHost=...)` call returned `res:0`, but the TV made no request for `/index.js` or `/report`. Later Amazon launches returned `res:4` and `GetAppList` continued to show only `Sraf OpenBrowser`. Therefore no script executed and no OS file was read; the temporary server and probe were removed.

### Reversible DIAL launch/canary test (2026-10-22)

`POST /apps/AmazonInstantVideo` with the neutral body `probe=1` returned `201 Created`; a read-only status check showed `running`. The advertised `DELETE /apps/AmazonInstantVideo/run` route returned `200`, and status returned to `stopped`. A second reversible launch used a local canary `--js-args=--blastHost=http://<local-canary>:8000` while a local server served a no-op `BlastIgnition.getBlastConfig()` definition. The POST again returned `201`, but the server received no `/index.js` request during observation. Amazon was stopped normally afterward. This confirms DIAL can start the app, but does not confirm that the supplied `--js-args` reaches Stark or enables a remote index.

A separate WebUI launch with the same canary was observed for 35 seconds; it returned `res:0`, Amazon reached `running`, and the canary still received no request. The app was stopped via the normal DIAL route.

The user then opened Amazon from the TV UI and confirmed that its interface was visible. During that foreground observation, DIAL still reported `stopped` and WebUI `GetAppList` still returned only `Sraf OpenBrowser`; these status APIs do not reliably track the native Amazon process.

A subsequent normal WebUI relaunch (`OpenApp("AMAZON", null)`) returned `res:0`; the DIAL status immediately reported `running`. No deep-link, payload, or stop request was used in this relaunch.

While Amazon remained in the foreground, a read-only network check found only TCP `3697`, `56789`, and `56790` open; HbbTV TCP `7681` was closed. DIAL `GET /apps/AmazonInstantVideo/run` returned `501`, `/dial_data` returned `403`, and no additional Amazon network route appeared.

### Ignition argument parser cross-check (2026-10-22)

The shipped `utils/commandLine.js` documents the exact syntax `--js-args="--myString=foo"`; `parseArgs()` exposes the inner key through `commandLine.args`. Native `ApplicationJsCompartment::_passFlagsToJsEnvironment()` recognizes `js-args`, `dial-payload`, and `deeplink`, while `setDialPayload()` only stores `commandLine.dialPayload`. The DIAL configuration uses `payload_prefix=--dialpayload` (without the hyphen used by Ignition's registered `--dial-payload` option). A reversible WebUI launch using both quoted and unquoted `--js-args=--blastHost=...` returned `res:0` and started Amazon, but a local canary still received no `/index.js`; the argument-to-Stark path remains unconfirmed.

### Amazon argument surface review (2026-10-23)

The active `[AMAZON]` entry runs `/applications/Amazon/bin/ignition` with `param_from_argv=y`; its static defaults are only `--loglevel=error --amp-log-level=error`. The embedded Ignition parser accepts `--name=value` and bare flags, converting `true`/`false` and numeric strings to native JavaScript values. Local execution of the recovered parser produced the expected values for `--overrideLocale=zz`, `--clearStorage=false`, `--blastHost=http://127.0.0.1:8000`, and benign flags.

Stark consumes only three recognized values from this path: `overrideLocale` filters its error-image list, `clearStorage` controls erasure of Amazon's two storage buckets, and `blastHost` replaces the `/index.js` base URL. The bootstrap then evaluates the fetched `index.js` with `eval()` and can include JavaScript resources. This is a high-value trust-boundary lead, but the prior local-canary launch received no request, so remote reachability is still unconfirmed. `clearStorage=true` was not tested because it is state-changing.

PHP is not part of this firmware path. Browser JavaScript can safely fingerprint APIs and native bridge descriptors, but unbounded fuzzing, malformed WebSocket frames, and crash/RCE payloads were not sent. The useful next step is an offline argument/quoting harness plus at most one benign `overrideLocale` or `clearStorage=false` launch, followed by a normal stop/status check.

A single benign live check then posted `--js-args=--overrideLocale=zz` to DIAL. The endpoint returned `201`, Amazon reported `running`, and the app was stopped through the normal `DELETE /apps/AmazonInstantVideo/run` route (`200`). The final state was `stopped`. This confirms reversible DIAL acceptance and launch of the argument-bearing request, but does not prove that the argument reached Stark or changed its locale handling.

A second benign live check posted `--js-args=--clearStorage=false`; it likewise returned `201`, reported `running`, and stopped normally with `200`. No storage-clearing operation was requested or observed, and the final state was `stopped`.

The remaining transport ambiguity is visible in the recovered configuration: DIAL prefixes Amazon payloads with `--dialpayload`, while Ignition registers/forwards `--dial-payload` (with a hyphen). Therefore a DIAL POST can successfully launch Amazon while the inner `--js-args=...` text is carried under an option Stark does not consume. This is a likely explanation for the successful `201` responses without observable Stark behavior; it is a static inference, not a live argument dump.

A direct WebUI `OpenApp` request then passed `deepLink=--js-args=--overrideLocale=zz` to `appName=AMAZON`. Both WebUI sessions registered with `res:0`; `OpenApp` returned `res:0` and `appName:"AMAZON"`; DIAL reported `running`. The app was stopped through the normal DIAL route (`200`) and ended `stopped`. This confirms the raw WebUI-to-APM launch path, bypassing the DIAL prefix mismatch, but still does not prove that Stark consumed the inner flag.

A fresh direct-WebUI canary used `deepLink=--js-args=--blastHost=http://<local-canary>:8000` while a local server returned only `404`. `OpenApp` returned `res:0`, but the server received no `/index.js` request during observation. Amazon was stopped normally (`200`) and ended `stopped`. No remote JavaScript was served or executed.

### Chromium 47 JavaScript API probe (2026-10-22)

The browser reported Chrome `47.0.2526.106` with `eval`, `Function`, `JSON`, URL objects, Web Storage, iframe sandbox/postMessage, WebSocket, fetch, Promise, and typed arrays available. `Proxy` and WebAssembly were absent. The probe only fingerprinted APIs and sent its text result to the local harness; it did not read files, load PDF data, send malformed input, or persist state. These results identify browser features only.

### Extended Chromium/SRAF memory-only probe (2026-10-23)

The TV loaded the expanded probe and reported successful in-memory `Blob`/`FileReader`, Blob URL create/revoke, base64, `crypto.getRandomValues`, URL edge parsing, and data-iframe creation. `window.chrome` was absent. `mtvapiA` and `mtvapiB` were present as native constructors; their previously known getter methods remained callable, while mutating methods were only enumerated. `sraf_ext` exposed native `send`/`sendSync`, browser/UI/tab/view namespaces, and many command constants; only the existing read-only getters were called. The page opened WebUI TCP/3697 and received an error from HbbTV TCP/7681, with no application frames sent. No file, command, navigation, malformed input, or persistent write was attempted.

### Focused SRAF bridge probe (2026-10-23)

The shorter probe confirmed the same boundary with less noise. `sraf_ext` exposes UI methods such as `load`, `reload`, `stopLoad`, `exitBrowser`, history/bookmark helpers, browser CORS/UA controls, tab creation/destruction/loading, and view controls. `mtvapiA/B` expose native-looking setters and event methods (`setNetwork`, `changeWeight`, `setCarBrand`, `flyTo`, `goHome`), but no file, shell, process, or socket primitive was revealed. These mutators were enumerated only; none was invoked.

The focused probe also instantiated and removed four declared OIPF/HbbTV objects. `application/oipfconfiguration` and `application/oipfapplicationmanager` exposed only a constructor; `application/hbbtvcsmanager` and `application/oipfgatewayinfo` exposed the generic HTML object prototype. No additional native method or OS-facing bridge was reachable through these objects.

The multi-surface extension confirmed in-memory HTML/XML/SVG/CSS parsing, `video`/`audio.canPlayType()` support for common formats, and presence of WebSQL, IndexedDB, and AppCache. URL parsing recognized `file:`, `javascript:`, and `chrome:` strings without navigating to them. No media was loaded, no database was opened, and no persistent or OS-facing operation occurred.

Hidden iframe probes for `chrome://version/`, `chrome://plugins/`, and `chrome://gpu/` all reported a load event, but their document text was empty/inaccessible from the HTTP-origin page. No command line, plugin inventory, GPU detail, file content, or privileged DOM became readable.

### SRAF JavaScript bridge probe (2026-10-22)

The browser exposes `window.sraf` plus global SRAF wrappers and constants. `sraf_ext` contains native `send`/`sendSync` methods and `ui`, `browser`, `tabs`, and `view` namespaces. Read-only calls from the page succeeded: `browser.isEnableCORS()` returned `false`; `ui.getHomepageUrl()` returned an empty string; `ui.getKeyboardStatus()` returned `undefined`. The WebUI WebSocket on TCP `3697` accepted a handshake, while HbbTV `7681` rejected it. No mutating wrapper, command payload, navigation, file access, or persistence operation was invoked. This is a confirmed browser-to-native UI bridge, not yet an OS or shell escape.

### SRAF custom JavaScript extension audit (2026-10-22)

`libsrafcustomjs.so` registers global constructors `mtvapiA` and `mtvapiB`. Their prototypes expose demo methods (`getIp`, `getPersonalInfo`, `setNetwork`, `changeWeight`, `flyTo`, `goHome`, etc.). Safe getter calls returned only demo values (`undefined`, `true,false,true`, and `My Ip <DEVICE_IP>`). The library imports no shell, file, socket, or process-execution APIs, so these objects are not an OS bridge.

The common SRAF JavaScript buffer also contains a dormant `inject_ajax_code()` helper that would append an external HTTP jQuery script, but the extracted buffer contains only its definition; no call site was found. No external script was loaded.

### SRAF custom-script loading audit (2026-10-22)

`libsraf_core.so` resolves custom JavaScript by taking the resource directory, appending `/javascripts/<AppID>.dat`, and either AES-decrypting or reading that file. The shipped APP image contains only four encrypted `.dat` files (`FLINGO`, `Facebook`, `Picasa`, and `Twitter`). The only configuration exposing `EnableCustomPlainJs`/`CustomJsPath` is `NRGPortal.json`, where the feature is disabled (`0`) and the path is empty. No WebUI/DIAL write or download path to these APP resources was found; the image is mounted read-only during normal boot. This is therefore a static resource-loading feature, not a practical network-to-persistent-JS injection path.

An extended APP-image audit recovered `libsraf_core.so`, `libsrafcustomjs.so`,
`libadaptor_ipc.so`, and the HbbTV APM client/server libraries. Decompilation
of `sraf_js_get_app_user_js()` confirms that the plain-file branch is gated by
`EnableCustomPlainJs == 1`, then reads only the configured `CustomJsPath` as
the browser user. The shipped configuration keeps that branch disabled.

The HbbTV APM client/server IPC uses local Unix-domain sockets
(`/domain_data/sraf_apm_named_domain_socket` and
`/OAD/data/seraphic_browser/sraf_named_domain_socket`). The server imports
`dlopen`/`dlsym` and `popen`, but no TCP listener or network-controlled loader
argument was identified; its `detect_process` helper is an internal process
presence check. `libsrafcustomjs.so` itself has no file, socket, shell, or
process-execution imports. These components do not add a LAN-to-shell path.

### SRAF IPC dispatcher audit (2026-10-22)

The stripped browser binary still exposes `sraf::MsgHandleContext::HandleSyncIPCOnUI` and `HandleAsyncIPCOnUI`. The asynchronous dispatcher reads an integer selector, accepts only seven consecutive values (`1001`–`1007`), and routes them to fixed UI virtual methods; the synchronous path handles the same small selector set and serializes the result through the SRAF IPC client. The inspected handlers consume bounded JSON integer fields and call browser/UI objects. No `system`, `exec*`, `popen`, `dlopen`, or `dlsym` import is present in `sraf_browser_bin`, and no file/process primitive is reached from these dispatchers. This confirms that `sraf_ext.send/sendSync` is an IPC-backed browser/UI command bridge, not an exposed shell or library-loader interface.

### Deep JavaScript surface probe (2026-10-22)

`analysis/research/probes/chromium47-js-probe.html` now performs presence-only checks for Web MIDI, PDF MIME handling, IndexedDB, workers, MediaSource, Web Audio, WebRTC, WebCrypto, Service Worker, SharedArrayBuffer, Atomics, canvas/WebGL, and frame/origin state. It also enumerates SRAF command constants and native-looking global function descriptors without invoking them. Existing read-only WebSocket handshakes and SRAF getter calls remain unchanged. No file, PDF, MIDI request, malformed input, command, navigation, or persistent write is attempted.

The TV loaded the updated probe and reported: Web MIDI present; PDF MIME handler absent; IndexedDB, workers, MediaSource, Web Audio, WebRTC, WebCrypto, Service Worker, canvas, and WebGL present; SharedArrayBuffer and Atomics absent. The page was top-level at the LAN HTTP origin. The page exposed SRAF command constants including load/reload/tab/view operations and helper functions such as `sraf_load_url_from_link`, but these were only read through descriptors/source text. The read-only SRAF getters returned the same values as before; the WebUI handshake opened and HbbTV returned an error. No native mutator was called.

### WebUI dynamic-loader call-graph check (2026-10-22)

The only call to `MstarSharedObjectManager::GetSymbolAddress()` in `WebUIService-0.3` is `TVClient::IsWanAvailable(bool&)`. Its arguments are compiled constants: `libnetworkmanager.so` and `_ZN14NetworkManager12GetWanStatusEv`; the returned pointer is stored at `TVClient+0xe0` and called only for WAN-status reporting. No JSON field, WebSocket string, or command-table entry reaches this loader. The generic `LoadSharedObject`/`GetSymbolAddress` helpers therefore remain internal implementation code, and the LAN WebUI still has no confirmed path to arbitrary `dlopen`/`dlsym`, TvManager shell execution, or flash operations.

### SRAF browser-client command bridge audit (2026-10-22)

`libbrowser_client.so` exports `sraf_browser_client_general_cmd(std::string const&)`, but it only forwards the string to `libsraf_client.so`. That library encodes it as a `general_cmd` field and sends it through `libsraf_ipc.so`, which uses local SysV message queues (`msgget`, `msgsnd`, `msgrcv`, `msgctl`), not TCP. The WebUI command table does not register this API, and no LAN-to-IPC route was found.

The same library imports `popen()`, but its only call site is `detect_process()`. It builds fixed process-presence checks (`ps | grep -c %s` / `ps w | grep -c %s`) and the observed caller passes the compiled constant `sraf_browser_bin`; this is not a caller-controlled shell sink. No `system()`/`exec*()` path was found through the browser-client bridge. Detailed evidence is in `analysis/research/browser-client-audit.md`.

### DIAL launcher audit (2026-10-22)

`dialserver` imports `fork()` and `execv()`, but the call is a non-shell helper receiving an executable path and argv vector. The visible main path only creates DIAL, registers the configured applications, starts the server, and calls `run_ssdp()`. `dialappsetting.ini` exposes fixed app names and origins; the Amazon entry has a payload prefix but no executable path. The Netflix payload file is `/dev/shm/dial_argv` (volatile tmpfs). No direct main-path call or network-controlled executable path was established, and no shell import exists. DIAL remains an app-control surface, not a confirmed root execution path. Detailed evidence is in `analysis/research/dial-audit.md`.

### APM `system()` call-site review (2026-10-22)

`appmgr` imports `system()`, but its eight call sites are lifecycle/storage helpers. The embedded command templates are `cp -f %s %s`, `sync`, `mkdir -p`, `mount -o loop`, and `umount`; the surrounding code supplies paths from internal app/config and tmpfs handling. The app configuration's `kill_list_*` values are resolved as registered application names and used for lifecycle control, not concatenated into these shell strings. No `APM_SendEventEx`/WebUI event-data path to `system()` was found in the reviewed call sites. This removes another apparent APM-to-shell shortcut; the remaining event-12 receiver is still unidentified offline.

### USB/media-player surface audit (2026-10-22)

HomePortal maps the `media` input to the native event `open_media_player: main`. `OpenNativeUI()` wraps it as `open_from_webui: ...` and sends it through APM; the reviewed path has no `system()`, `exec*()`, or shell expansion. USB automount mounts `/dev/sd*` under `/usb/sd*` for `vfat`/`ntfs` and does not execute mounted files.

The MSLIB image contains the native media stack (`libvdplayer`, `libmdmpplayer`, `libOMX.MStar`, subtitle and USB mass-storage Binder services). `libvdplayer` exposes demux/parser markers for MP4, ASF, RM, FLV, SWF, OGM, MKV, AVI, TS, MPG, DSS, JPEG/MPO, and subtitles; `media_codecs.xml` advertises MStar AVC/HEVC/MPEG-2/VP8/VP9/VC-1/MJPEG/AVS/AVS2/RealVideo and many audio decoders. The reviewed player library imports file I/O and decoder APIs but no shell execution primitive.

The selected ARM media libraries have no `__stack_chk_fail` reference and no `GNU_RELRO` segment; their `GNU_STACK` is non-executable (`RW`). This is a confirmed hardening weakness in the recovered `v1.1.8` image, not a proven parser overflow or jailbreak. It would make a separately confirmed memory-corruption bug easier to exploit.

This is a credible local native-parser crash/RCE surface, not a demonstrated shell path. A parser compromise would still require a media-process escape and a privilege boundary crossing. The three documented corpus files were later tested manually and rejected before playback. Detailed evidence is in `analysis/research/media-player-audit.md`.

`libmmplayerservice.so` registers a Binder service named `mstar.mmplayer` with media-item creation, file-process callbacks, partial-payload, metadata/thumbnail, subtitle, and shared-memory operations. USB and subtitle services are Binder-only and the reviewed service libraries import no socket or shell execution APIs. This is a sizeable local IPC surface, but no direct LAN path or WebUI Binder transaction was identified.

### DIAL support-library audit (2026-10-22)

The HTTP/DIAL implementation was extracted from the recovered `MSLIB.img` as
[`analysis/dial-libs/libdialapm.so`](analysis/dial-libs/libdialapm.so). It is an
ARM ELF (53,060 bytes) with socket/HTTP and file-I/O imports, but no
`system()`, `exec*()`, `popen()`, or `fork()` imports. Launch handling calls
APM/application callbacks; the payload remains app data/arguments rather than
an executable path or shell command.

The reviewed HTTP body read is limited to 4096 bytes within a larger stack
frame, and parameter construction uses bounded `strncpy()`/`snprintf()` calls.
No direct overwrite, command-execution, or persistent-write primitive was
established. The Netflix payload path is `/dev/shm/dial_argv` (volatile).

Unauthenticated LAN app-control and permissive CORS/Origin handling remain
security weaknesses, but current evidence supports reversible app launch/stop,
not a root shell. No malformed request was sent to the TV.

### DIAL `dial_data` parser candidate (offline only)

The POST `/apps/<app>/dial_data` path reaches `parse_params()`, which allocates
`strlen(token)` bytes and then uses unbounded `sscanf("%[^=]=%s", ...)`. A
token without `=` causes the first conversion to copy its terminating NUL one
byte past the allocation. An ASan harness reproducing the recovered code
confirms the heap-buffer-overflow locally ([harness](analysis/research/dial-parse-harness.c)).

This is a confirmed static memory-safety defect in the recovered DIAL library,
not yet a confirmed TV crash or RCE. Route reachability, allocator layout, and
post-parse use remain unverified. No malformed body was sent to the TV.

Safe live reachability checks using the valid body `a=b` returned `403
Forbidden` for both `/apps/HbbTV/dial_data` and
`/apps/AmazonInstantVideo/dial_data`. The parser was not reached; Amazon
remained stopped and the DIAL service stayed healthy.

### HbbTV `libcs.so` reachability audit (2026-10-22)

The configured HbbTV library [`libcs.so`](analysis/dial-libs/libcs.so) exposes
Binder-only create/launch/stop/status methods. It has no shell/process imports
or TCP listener; its `socket()` use is for local interface discovery. The
configuration sets `auto_register_app=0`, with `/tmp/dial_data` only in that
disabled HbbTV block. This explains the live `403` results and leaves the
`libdialapm.so` parser bug as an offline candidate rather than a reachable
LAN exploit. No Binder call was attempted.

### NetRange/QJY public-surface review (2026-10-23)

Public searches found no NetRange, `QJY NETRANGE`, `qjyBrowser`, or `NETRANGEMMH` CVE/advisory. Public material describes NetRange as a cloud/white-label portal delivered through a TV browser, while Seraphic documents NetRange Portal running on Sraf HTML5 Browser; this points to the browser/SRAF/HbbTV stack as the local attack surface, not a standalone NetRange daemon ([NetRange/ACCESS](https://netrange.com/access-and-netrange-set-new-standards-interacive-entertainment-smart-tvs-launch-integrated-hbbtv), [Seraphic TV Portal datasheet](https://www.seraphic-corp.com/Download.aspx?filer=%2FUpload%2FFile%2F&url=2018-06-29%2F201806291408123092.pdf%7CSERAPHIC_TVPortal_datasheet.pdf)).

The firmware's opaque NetRange hostname resolves to `lb.netrange.com`; plain HTTP returns `403`, while HTTPS requests without a client certificate are rejected. No probing beyond DNS and one header request was performed. No NetRange-specific entry point was identified.

The recovered `MSLIB.img` also contains [`analysis/research/qjy-post-audit.md`](analysis/research/qjy-post-audit.md). `libqjyPost.so` is a telemetry uploader for `app.dcc.ninja`, not the NetRange portal and not a shell bridge. The QJY browser executable itself is missing from the recovered partition set, so its argument parser and native bridge remain the main unresolved QJY-specific items.

The same audit found a conditional QJY telemetry crash candidate: its libcurl write callback treats the response buffer as a NUL-terminated C string and calls `%s`, `strcmp()`, and `atoi()` without using the callback length. A non-NUL-terminated response could trigger an out-of-bounds read, but the endpoint is hard-coded, TLS verification is normally enabled, and no response manipulation or live crash test was attempted.

### Official U43H7L firmware cross-check (2026-10-23)

The existing artifact `artifacts/official/ChiefUpgrade_m7322_dvb.bin` was unpacked offline with an `mscompress7` LZMA extractor. Its reconstructed `APP`, `CONFIG`, `MSLIB`, and `customer` partitions are byte-identical to the previously recovered images (same SHA-256 for each). This confirms the downloaded package is the same firmware image already under analysis, not a newer QJY-enabled build.

The image contains `sraf/bin/sraf_browser_bin` and `libqjyPost.so`, but no `qjyBrowser` executable. `CONFIG` sets `QJY_BROWSER_ENABLE=0`; the remaining qjyBrowser entries in `customer` are commented configuration examples. `SECURE_BOOTING_ENABLE=1`, `ENCRYPTED_NETWORK_UPGRADE_ENABLE=1`, and `OAD_UPGRADE_WITH_USB=0` are also present. The update script removes/recreates partitions, so it was not installed or modified.

### RFS console/telnet configuration audit (2026-10-23)

The official RFS image contains `etc/inittab` with `ttyS0::respawn:-/bin/sh`, so the stock system is configured for an interactive shell on the serial console. `CONFIG` also contains `BOOT_DISABLEUART=0`. This confirms a UART shell path in software, subject to board access and wiring.

`etc/init.d/rcS` contains a commented template line, `#/bin/telnetd -l /bin/sh`, but no `telnetd` executable or symlink was found in RFS; only `usr/bin/telnet -> ../../bin/busybox` is present. The stock image therefore does not expose a network telnet service. No file or firmware modification was made.

### Telnet-enable update feasibility (2026-10-23)

Uncommenting the `rcS` line would not be sufficient: the referenced `/bin/telnetd` is absent, and the BusyBox image has no `telnetd` applet marker. The RFS update is also followed by `store_secure_info ROOTFSSign`; with `SECURE_BOOTING_ENABLE=1`, changing one byte in the SquashFS invalidates the signed partition. A usable update would require the OEM signing key and matching vendor tooling, neither of which is present in the artifact. No modified or flashable update was generated.

The signature records decode as `SECURITY` structures (`ROOTFSSign`, `kernelSign`, and `keySetSign`). The associated `keySet` payload is 0x524 bytes of `0xff`, not a usable private/public key bundle. No OEM private key is present in the firmware artifact.

### Media decoder static review (2026-10-23)

Ghidra ARM analysis mapped `libvdplayer.so` overflow/size-warning strings to parser functions. The reviewed demux, table/LZW, font, RM, and PNG paths contain explicit size checks and error returns; no overwrite or RCE was proven. `libOMX.MStar.so` imports `dlopen`/`dlsym` and unsafe C string APIs, but `MS_OMX_ComponentLoad()` only uses `dlopen()` for a null component callback; built-in codec entries provide callbacks and the recovered path-provider returns zero. No user-controlled library path or LAN bridge was found. These are candidates for further offline call-graph review, not a confirmed exploit. The three documented corpus files were later rejected by the TV before playback.

The highest-priority static candidate is `libvdplayer.so` function `FUN_435a4994`, which handles audio extradata and references the “Audio Specific Config header is too large” diagnostic. Its four-byte length is read by a generic stream helper and the allocation/read helper accepts short lengths if they fit the ring buffer. The `uVar9 == 4` path bounds `local_84` against the normally `0x4000`-byte codec buffer before copying, but a later `local_84 - 0xc` copy has no visible lower-bound check. The data is recognized as an `OpusHead` header; for truncated inputs, the controlling byte is read from stale bytes in the reused buffer. This remains a truncated-header/state-reuse length-underflow hypothesis, not a confirmed crash or RCE.

The GIF initializer `FUN_436007ec` is another candidate: 16-bit width/height fields feed 32-bit products such as `aligned_width * bytes_per_pixel * height` and `stride * height` before buffer checks. A 32768×32768 image at four bytes per pixel wraps the first product to zero. Later resolution checks may prevent impact, so this remains an integer-overflow/size-calculation hypothesis, not a confirmed overwrite. The generated GIF was rejected by the TV before playback.

### Offline GIF edge-case corpus (2026-10-23)

Created [`analysis/video_decoding/media-tests/gif_logical_32768x32768_1px.gif`](analysis/video_decoding/media-tests/gif_logical_32768x32768_1px.gif), a 35-byte structurally valid GIF with a 32768×32768 logical screen and a 1×1 image. `file` and ImageMagick parse it successfully. It was manually tested on the TV and rejected as unsupported.

Created [`analysis/video_decoding/media-tests/mp4_tkhd_32768x32768_16px.mp4`](analysis/video_decoding/media-tests/mp4_tkhd_32768x32768_16px.mp4), a 966-byte MP4 with a normal 16×16 MPEG-4 sample but `tkhd` display dimensions patched to 32768×32768. `file`, `ffprobe`, and `ffmpeg` parse it successfully; the codec stream remains 16×16. This is a container-boundary test artifact, not a confirmed vulnerability trigger; it was manually tested on the TV and rejected as unsupported.

### Wired Ethernet port baseline (2026-10-23)

With the TV reachable over Ethernet, a full TCP connect scan found the same four listeners as the prior Wi-Fi baseline: `3697`, `7681`, `56789`, and `56790`. All other TCP ports were closed or refused. No additional wired-only service was identified.

### TCP/56790 identified as the DIAL device-description listener (2026-10-28)

The previously unidentified `tcpwrapped` service on TCP/56790 was resolved with
read-only HTTP requests. It is the DIAL/UPnP **device-description** host, not a
secondary or companion service:

- `GET http://<tv>:56790/dd.xml` → `200 OK`, `Content-Type: text/xml`, 417 bytes:

  ```xml
  <?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0" xmlns:r="urn:restful-tv-org:schemas:upnp-dd">
   <specVersion><major>1</major><minor>0</minor></specVersion>
   <device>
    <deviceType>urn:schemas-upnp-org:device:tvdevice:1</deviceType>
    <friendlyName>Smart TV</friendlyName>
    <manufacturer> </manufacturer>
    <modelName>U43H7L</modelName>
    <UDN>uuid:5390ff9b-92c0-4e76-9bb1-cddf3da4715d</UDN>
   </device></root>
  ```

- This is the host advertised by the SSDP reply `LOCATION: http://%s:%d/dd.xml`
  string in `libdialapm.so`; the descriptor's `Application-URL` header then directs
  clients to the DIAL REST service. The DIAL REST endpoints live on the separate
  port 56789 (`GET /apps/YouTube` and `/apps/Netflix` → `200` XML there; `404` on
  56790). `dial_data` is served on 56789 (`/apps/YouTube/dial_data` → `403`), not
  on 56790. This is the standard DIAL two-port split (descriptor vs. REST), which
  is why 56790 returns the identical custom `404` body to every other path.

- Both ports return byte-identical error pages (`Error 404: Not Found` / 30-byte
  `text/plain`, no `Server` header), confirming 56790 and 56789 are served by the
  same mongoose instance inside the DIAL subsystem.

- Correction to earlier notes: no extracted binary hard-codes `56789` or `56790`.
  The DIAL port is obtained at runtime (`DIAL_get_port` → `mg_get_listen_addr` on
  the mongoose context). A prior strings scan that appeared to match `56789` was a
  false positive on the `0123456789abcdef` hex table, not a port literal.

- The only mild disclosure is the unauthenticated, stable device `UDN`
  (`uuid:5390ff9b-92c0-4e76-9bb1-cddf3da4715d`) and `modelName`. This is
  by-design DIAL discovery data, not a distinct vulnerability.

### Finding 6 — UART debug console broken out on the HDMI2 connector (2026-10-28)

**Severity:** Local/physical — root shell with no password
**Status:** Confirmed in the OEM main-board schematic; bring-up not yet performed

The Changhong **MSD6886 Main Board VER1.0** schematic (`analysis/video_display/schematics/mainboard-page-8.png`, sheet 8 of 15, dated 2019-06-06) routes the SoC debug UART onto spare pins of the **HDMI2** connector, grouped in a green **"ISP debug"** annotation. This supersedes the earlier note that UART/ISP pads could not be identified from the board photos.

Pin mapping (standard HDMI Type-A numbering, verified against the connector symbol):

| HDMI2 pin | Normal HDMI function | Series R | Debug net | Direction |
|---:|---|---|---|---|
| **2** | TMDS Data2 Shield | RH94 (100 Ω) | **UART-TX** | SoC → host (you receive) |
| **14** | Reserved / N.C. | RH93 (100 Ω) | **UART-RX** | host → SoC (you transmit) |
| **17** | DDC/CEC Ground | — | **GND** | reference |

Because pins 2 and 14 are a TMDS shield and a reserved pin, HDMI2 still works as a normal HDMI input; the UART is only usable when nothing else drives those pins (use a bare HDMI male breakout with the shield pins left floating). The 100 Ω series resistors (RH93/RH94) distinguish the tap from the hard-grounded TMDS shields on pins 5/8/11.

This matches the already-recovered software configuration, which makes the console usable the moment the pins are wired:

- `etc/inittab`: `ttyS0::respawn:-/bin/sh` (interactive shell respawns on the console)
- `CONFIG`: `BOOT_DISABLEUART=0` (UART not fused off)
- `etc/passwd`: `root::0:0:root:/root:/bin/bash` (empty root password)

**Bring-up procedure (non-destructive):**

1. Use a **3.3 V** USB-TTL adapter. Do **not** use 5 V logic — the MStar UART is 3.3 V and 5 V can damage the SoC.
2. Before connecting, power the TV and measure HDMI2 pin 2 to pin 17 with a multimeter: an idle TX line should idle near 3.3 V. Confirm pin 2 has continuity to the RH94 pad and pin 14 to RH93.
3. Wire: adapter **GND ↔ HDMI2 pin 17**; adapter **RX ↔ HDMI2 pin 2 (UART-TX)**; adapter **TX ↔ HDMI2 pin 14 (UART-RX)**. (TX/RX cross over.)
4. Open a terminal at **115200 8N1**, no flow control (`screen /dev/ttyUSB0 115200` or `minicom`).
5. Boot log should appear from MBOOT/kernel; `inittab` then drops an interactive `/bin/sh` as root. No password is set.

Start read-only: confirm the prompt and `id`, capture the boot log, before changing anything on the device.

### Live WebUI→APM argv/param injection map (2026-11-08, confirmed via UART BigBang logs)

`OpenApp(appName, deepLink)` over WebUI TCP/3697 (`scripts/webui_raw.py`) was exercised against every launchable app while the UART console (`analysis/uart_live.log`) recorded the resulting BigBang `receive` lines and APM notifies. Confirmed behavior:

- **AMAZON** (`param_from_argv=y`, `/applications/Amazon/bin/ignition`): `deepLink` text is appended **raw** to argv — verified: `--argv --loglevel=error --amp-log-level=error --js-args=...`. Ignition's native `CommandLine` whitelist accepts ONLY `start-in-background`, `contentTarget`, `deepLinkParameter`, `dial-payload` (all other options, including `js-args`, `deeplink`, `plugin`, `loglevel`, Chromium-style flags → `WARNING.CmdLineParseOptionNotWhitelisted`). Whitelisted values surface to JS as `commandLine.dialPayload` / `commandLine.args.deepLinkParameter`; `contentTarget`/`start-in-background` consumers are in Ignition core (C++). The `--js-args` → `args.blastHost` → remote `index.js` path is therefore **dead via argv** — the earlier canary never fired for this reason. `dial-payload` still reaches `commandLine.dialPayload`, which only the Amazon-hosted `index.js` would consume (HTTPS, not attacker-controlled).
- **Netflix**: deepLink is merged into the launcher's internal param — UART shows `APM_NOTIFY_REQUEST_TO_RUN_WITH_PARAM, input param=source_type=27&<deepLink>,--suspend=false`. Param-format injection surface inside NetflixLauncher (unexplored).
- **Cobalt YTTV**: deepLink is appended to the home URL query — UART shows `Home URL: https://www.youtube.com/tv?<deepLink>` and `Receive param:` same. URL-query injection only; `additionalDataUrl` normally points at `http://localhost:56789/apps/YouTube/dial_data` (DIAL-stored content — see DIAL notes).
- **Sraf OpenBrowser**: deepLink becomes `g_homeUrl`/`Url=` in `Sraf_Monitor` (`AppID=Openinet, Url=<deepLink>`), but the engine always issues `LoadURLForFrame(sraf://web/)` — the injected URL is **not** used as the navigation target. No direct arbitrary-URL load via this path.
- **RESET_QJY** (`param_from_argv=y`, qjyBrowser `-url`), **Vudu**, **QJY widgets**: argv/param injection confirmed in BigBang lines, but launches fail `RequestToRunWithParam ret=-5` (resource ownership, unrelated to the param).
- **Screen Cast**: `res:4` (not launchable by name).

Net result: remote, unauthenticated **argument injection into 4 native apps** is confirmed, but no path yet reaches a shell, a remote script fetch, or a memory-corruption sink. Remaining unexplored sinks: NetflixLauncher param parser, Cobalt `additionalDataUrl`/DIAL `dial_data` content handling, Ignition `contentTarget`/`deepLinkParameter` C++ consumers, and the DIAL `dial_payload` URL-decode path into `APM_RequestToRunWithParam`.

### Continued live probing (2026-11-08, second session)

**Netflix daemon param path (confirmed):** `OpenApp(Netflix, deepLink)` → `NetflixLauncher` merges the string into `source_type=27&<inject>` → `APM_RequestToRunSilentWithParam` → `Netflix_Daemon` (`/applications/Netflix/bin/netflix`, 6 MB, dynsym partially intact). Injected `&key=value` and `,item` segments are forwarded verbatim (verified in UART). The daemon parses `source_type`/`--suspend` into `gSourceTypeParam`/`gSuspendParam` and calls `gibbon_oem_AppendSpecifiedArgv` — remaining items likely become Gibbon (JavaScriptCore) argv consumed by Netflix's remote UI JS. No local shell/script sink found in the launcher; daemon-side parsing is not logged at production verbosity. DIAL `POST /apps/Netflix` stores the body as `dial_data` (fetched twice by the daemon with `Origin: https://www.netflix.com`) — consumed as a pairing code in the standard Netflix flow, no command execution observed.

**OpenNativeUI (confirmed):** accepts only an exact-match command table inside `bin/chicken` (`/applications/bin/chicken`, the default UI app): `open_media_player: main|movie|music|photo`, `open_settings: <~20 variants>`, `open_epg:`, `open_channellist:`, `open_webui:`, `open_miracast:`. Non-matching strings (including `;`, `|`, `$()`, `%00` payloads) are rejected with `Invalid command` — verified live via UART `--GoToCmdScene--command=` logs. UI navigation only, no injection sink.

**chicken USB command script (new lead, physical):** `bin/chicken` references `/usb/sda1/%s` + `changhong_comman.sh` — the MStar factory/service pattern of executing a shell script from USB storage. Same physical-access class as the MBOOT USB-upgrade surface (`/MstarUpgrade.bin`, `auto_update.bin`, filename command injection per public advisory). Requires a USB stick + reboot/service menu; not a remote path.

**chicken autotest mode:** reads `/proc/cmdline` for `autotest=true`; when set, emits AUTO_TEST markers and runs `read_piutimer1` — factory test hooks compiled into production, kernel-cmdline gated (not remotely reachable).

### Updated remote attack-surface verdict

Remote unauthenticated primitives confirmed on TCP/3697 + TCP/56789: app launch with raw argument injection (4 apps), UI navigation commands, DIAL app start/stop with stored `dial_data`. No path to shell, file write, or remote script execution has been confirmed. Remaining unexplored: Netflix daemon param parser internals (needs deeper RE of the 6 MB binary or Gibbon JS), `contentTarget`/`deepLinkParameter` C++ consumers in ignition, HbbTV WS (TCP/7681, closed at test time), and all physical vectors (UART RX, USB upgrade, factory script).

## Unbrick + persistent root shell (2026-11-08, evening session)

### Root cause of the downgrade brick
Flashing `ChiefUpgrade_m7322_dvb.bin` (v1.1.8) wiped/rebuilt `cusdata`, but the
SoC SPI still reports `projectID=73` → `libsysteminfo.so` requires
`/cusdata/config/dataIndex/dataIndex_73.ini`, which only existed in the v1.1.9
cusdata. Result: `SystemInfo` assert → watchdog/recovery loop. The v1.1.8
package only ships `dataIndex_1..63` ("Max ID = 63" in readme.txt).

### U-Boot console (full control, no password)
- `\r` during "Hit any key to stop autoboot" drops to `<< MStar >>#` prompt.
- Working commands: `ext4ls`/`ext4load` (read-only ext4!), `mmc read/write.p[.continue]`,
  `estart` (PHY init), `tftpboot`, `setenv`, `reset`. No `ext4write`, no USB
  host in U-Boot (`usb start` → "No USB is connecting" on all ports).
- `write.p.continue` offset = **512-byte sectors relative to partition**,
  size arg = **hex bytes**. ext4 4K block N → sector N*8.
- TFTP works after `estart` + `setenv ipaddr/serverip/netmask/gatewayip`.
  atftpd on PC (<DEVICE_IP>) serving /srv/tftp.

### Fix applied
Created `dataIndex_73.ini` inside cusdata ext4 (inode 1914, dir block 14380,
data blocks 34805-07) = copy of `dataIndex_10.ini` content. Wrote the 9 changed
ext4 blocks (superblock/GDT, bitmaps, inode table, dir, data) via TFTP payload
+ `write.p.continue`. Verified `ext4ls` → `9976 dataIndex_73.ini`.
TV then booted fully: BIGBANG, chicken, SNAPI, Netflix/Gibbon, network services.

### Remaining issue: panel timing
First-install UI displays but image is shifted/crossed. `dataIndex_10.ini`
selects panel `C430Y19-7N_UHG7LSS01`; variant `dataIndex_48.ini` →
`C430Y19-7N_UCG7LSS01` (internally named `UHG7LSS01_2`, matching the v1.1.9
boot log) also flashed — still offset. Untested: di_33 (UHG7NSS01),
di_41 (UCG7NSS01), di_49. With root shell, `/cusdata` can be remounted rw and
variants iterated live.

### Persistent root shell via customer partition (in progress)
- `etc/inittab` already respawns `/bin/sh` on ttyS0, but **UART RX (pin14) is
  dead in Linux phase** — bytes arrive as `^@`; RX works only in U-Boot
  (kernel likely re-muxes the pin). TX (pin2) fine → logs readable.
- No telnetd/dropbear/nc in firmware; busybox lacks telnetd applet.
  `/bin/gdbserver` and `/sbin/devmem` exist.
- `rcS` executes `/Customer/bootlogo/FastLogo.sh` if present — customer is
  ext4 **RW**, mounted early. Used as persistence hook.
- Built static ARM `bindshell` (TCP:2323 → /bin/sh), injected into
  `customer_mod.img` at `/bindshell` + `/bootlogo/FastLogo.sh`.
- Flashing whole customer partition (0x9600000 B) via 19×8 MiB TFTP chunks +
  `mmc write.p.continue ... customer <sect> <size>` (script:
  `analysis/secureboot/unbrick/flash_customer.py`).

### UART bring-up notes (confirmed live)
- CH340 @115200 8N1, wiring HDMI2: pin2=TV TX→adapter RX, pin14=adapter TX→TV
  RX, pin17=GND. Works perfectly through BootROM/MBOOT/U-Boot.
  Schematic: [analysis/video_display/schematics/schematics_wirering.png](analysis/video_display/schematics/schematics_wirering.png)
- In Linux, console output floods ttyS0 (kernel printk + app logs); input
  path broken — needs pin-mux fix (candidate: `/sbin/devmem` on MSD6886
  GPIO/pinmux registers once shell is available).

## FactoryManager Binder service (mstar.FactoryManager)

`libfactorymanagerservice.so` (MSLIB) exposes the Binder service
`mstar.FactoryManager`; client lib `libfactorymanager.so` exports a
`FactoryManager` C++ class (ctor connects via `android::defaultServiceManager`).

Exported methods include: `enableUart`, `disableUart`, `uartSwitch`,
`getUartEnv`/`setUartEnv(bool)`, `disableWdt`, `setDebugMode(bool)`,
`doReencrypt`, `keyUpgrade(String8&,String8&)`, `storeDbToUsb`, `genInfoList`,
`genCppFile`, `checkHDCP1/2`, `checkWideVine`, `checkPlayready`,
`get/setDemoStatus`, `isAgingModeOn`, `get/setAppStatus`, `stopTvService`,
`getFwVersion(int)`, `getPQVersion(int)`, `getPreTVType`, `getPreAntType`,
`getQmapIpNum`, kernel/system log enable, UART-to-HDMI, RFGain, ATV channel
export/import.

`tools/tvfac/tvfac.cpp` is a minimal ARM client (clang++ cross, no C++ headers
needed — only C headers; mangled names match). Deployed as `/Customer/tvfac`,
run from a root shell. Start with read-only getters (`getUartEnv`,
`getDemoStatus`, `getFwVersion`); state-changing methods (reencrypt,
keyUpgrade, wdt) need explicit user approval. Permission checks inside the
service are not yet audited — treat as local-root-only until proven.

Factory-mode app lives in `bin_chicken` (`FactoryModeApp`/`FactoryModeFrame`,
password cycle check, `KeyupgradeAuto/Force`, `changhong_comman.sh` reference).
`brunkey.sh` + `InterTACa` provision keys via TEE (`/interta/*.ta`) and write
flags at `mmcblk0boot1` offset 24. U-Boot env already has
`factory_poweron_mode direct`.

### FactoryManager service audit (static)
- `libfactorymanagerservice.so` imports `getCallingPid` but **no
  getCallingUid / checkCallingPermission / permission strings** — the Binder
  service appears to perform no caller authorization. Any local process that
  can reach the mdroid Binder can invoke UART/WDT/keyUpgrade/reencrypt.
  Remote reachability is unproven (Binder is local IPC; TCP services are
  separate).
- `enableUart`/`disableUart`/`uartSwitch` map to
  `MSrv_Factory_Mode::SetUart_ONOFF`; `startUartDebug` maps to
  `MSrv_UartDebug::Start(UartDebugMode)` — a dedicated UART debug mode that
  may restore RX in the Linux phase (pin14 currently dead).
- `tvfac` client now also exposes `isUartOn` and `startUartDebug`.
- chicken USB vector: `/usb/sda1/changhong_comman.sh` referenced by
  `bin_chicken` — MStar service pattern (USB stick + factory/service menu).

### chicken USB command script — mechanism confirmed (static RE)
- `bin_chicken` @ 0x5cd514: `sprintf(buf,"/usb/sda1/%s","changhong_comman.sh")`
  then `fopen(path,"rb+")` — existence/open check, called from the IdleApp
  event callback @ 0x5bb8b8. When the file exists, a 320-byte object is
  allocated (ctor @ 0x7ad00) — consistent with a command-script parser.
- Related strings: `--GoToCmdScene--command=%s---`, `Invalid command`,
  `Embedded commands detected in update`, `System command fail`.
- The only `system()` call in chicken is in `MSystem::Initialize` (fixed
  command, unrelated). The DSL is parsed internally, not via shell.
- Requires USB stick + the code path that reaches this check (likely
  factory/service mode or specific UI state — trigger condition TBD).

### factory_poweron_mode env var
- Read inside `FactoryModeFrame::OnNtyKey_..._CommonConfirmDialog_Yes`
  (@ ~0x447028) and compared to `secondary` / `memory` / `direct` — it is a
  power-on-mode selector for the factory page, NOT the factory entry
  mechanism. U-Boot env already ships `factory_poweron_mode direct`.
- Factory entry password still unresolved: `the Passwordcycle == 7`,
  `Passkey`, `m_chPasswd` strings exist but are not referenced through the
  ARM ldr+add-pc pattern (Thumb-2 or alternate addressing — needs a
  Thumb-aware xref pass or Ghidra).

### Factory mode password — SOLVED (Ghidra decompile of bin_chicken)
- Key handler `FUN_00441118` accumulates pressed keys into a std::string at
  `this+0x75c`; counter at `this+0x760`.
- When counter == 7 (`the Passwordcycle == 7` debug print @ 0x444950), the
  entered string is compared (`std::string::compare`) against a constant
  built on the stack: `"3.1415"` (rodata 0x9b90f4) + last char of
  `"Aug 18 2020"` (rodata 0x9b90fc) = **`"3.14150"`** — 7 chars, pi digits.
- On match and `this+0x6e9 != 1`: string cleared, counter reset, then
  `FUN_0044dc50(this,0,0,0)` — believed to open the factory mode UI.
- Keycodes accepted into the password string (verified in disasm
  0x444724-0x4447ac): 0x30-0x39 = ASCII '0'-'9' digit keys; BOTH 0xf042 and
  0xf056 append the '.' character (two different physical keys both produce
  the decimal point — likely OK/Enter-class keys; exact remote labels TBD
  by testing). The compare is an exact std::string match, so the sequence
  is: 3, <dot key>, 1, 4, 1, 5, 0.
- IMPORTANT: the check runs inside the MAIN app key handler
  (FUN_00441118) whenever state +0x6d8 == 0 — i.e. the password can be
  typed directly on the remote during normal UI, no hidden menu needed.
  Wrong 7-key sequences just get cleared; non-matching input is harmless.
- Entry state (`this+0x6d8 == 0` password-prompt mode) is reached from
  elsewhere in the same handler — the trigger combo is still unknown, but
  the password itself is confirmed by construction, not guessed.
- `Please Input PassKey`/`--Passkey` strings belong to a different function
  (FUN_000c135c, early .text — Bluetooth pairing passkey), unrelated.

## Custom-apps feasibility audit (Nov 11, live via bindshell)

### Resources
- CPU: ARMv7/AArch32 Cortex-A53 (part 0xd05), ~1.2 GHz (BogoMIPS 2190),
  NEON+VFPv4+AES/SHA. 624 MB RAM (~360 MB usable incl. buffers+zram 400 MB).
- libc = glibc 2.18 (`/lib/libc-2.18.so`) — standard ARM target; no on-TV
  compiler, cross-compile on PC (static binaries proven: bindshell etc.).
- Writable persistent space: /OAD 513 MB, /cusdata 1.1 GB (remount rw, FREE
  class), /appcache 151 MB, /Customer only 12.7 MB (avoid), tmpfs /tmp+/dev/shm
  300 MB each. Total >1.5 GB usable.

### Verdicts
- Custom apps: YES — root bindshell :2323 / dropbear :22, static ARM binaries,
  autostart via FastLogo.sh or app.cfg auto_start.
- Screen overlay: YES via two paths — (a) `/dev/mem` mmap of XC_MAIN_FB pool
  0x38F82000 (88 MB, mmap.ini) = direct pixel write, no ioctl needed;
  (b) full DirectFB 1.4 stack in /mslib (libdirectfb + mstar_g2 gfx +
  input drivers + wm) = proper multi-window overlay.
- Linux desktop (X11/Wayland): NOT realistic — no server, cross-compiling the
  whole stack for 600 MB RAM; DirectFB is the native UI framework instead.
- Doom: YES — software renderer OK on A53; video via /dev/mem FB or DirectFB
  surface; input via /dev/input/event0 (IR evdev), /dev/uinput, or
  libdirectfb_mstar_networkir.
- Devices: /dev/gop (231,0 root-only), /dev/video0 (81,0), /dev/uinput
  (10,223), /dev/input/event0-3, fb major 29 registered (no /dev/fb0 node).

### Display path reverse-engineering (Nov 11, live)

- `/dev/gop` is a DEAD node: major 231 absent from /proc/devices, open() -> ENXIO.
  Real display access goes through `/dev/fusion/0..7` (major 237) +
  `/tmp/fusion.0.1-4` shared structs + dmabuf surfaces.
- Architecture: apps -> DirectFB 1.4 (libdirectfb_mstar_g2) -> libfusion ->
  fusion server -> GOP scanout. Surfaces are dmabufs mapped via `/dev/miomap`
  (major 179:12, PFNMAP — pagemap shows nothing; mmap offset encodes phys).
- XC_MAIN_FB pool (0x38F82000, 88MB, mmap.ini) = VIDEO DECODE buffers only.
  Verified: whole-pool scan shows surfaces 0-5/10/11/19 churn millions of
  bytes during playback; writes to it never appear on screen. tvsnap reads
  it fine but shows decode frames, not the UI.
- UI framebuffer lives in `directfb_frame0` buf_tag pool = 200MB, MIU0
  (from dtb `buf_tag` node). Other pools: directfb_frame1 18MB,
  mali_gop 200MB (zone1), mali_gop_dma 96MB, xc_frc_l 90MB, xc_main 88MB,
  img_frame 32MB. Pool phys addrs not in mmap.ini — kernel buf_tag allocator.
- `/dev/miomap` regions mapped by MSystem::Run (fusion server, pid ~1303):
  ~24MB+ at VA 0xb3900000-0xb5100000 — likely where scanout surfaces live.
- GPU: ARM Mali Midgard present — /sys/kernel/debug/mali, Mali_PP0-2 regs
  at 0xfd34x000, /dev/shm/dev/mma. Userspace stack COMPLETE in /mslib:
  libMali.so + libEGL.so + libGLESv2.so + libGLESv1_CM.so -> GLES2 hw accel.
- No SDL on TV. No X11/Wayland. DirectFB is the native UI path.
- Process fds of interest: /dev/system, /dev/semutex, /dev/malloc,
  /dev/miomap, /dev/msmailbox, /dev/shm/dev/{ashmem,ion,mma,binder}.

### Tools added (tools/tvfb/)
- tvsnap (static rebuild): PPM screenshot of XC_MAIN_FB decode surface.
  Served via tvremote :5555 /api/snap. NOTE: shows video frames, not UI.
- tvfb: poke XC_MAIN_FB pool (rect/fill/shot per 4MB surface index).
- tvfbsurf/tvfbsurf2: scan pool surfaces for live-churn (decode activity).
- tvgop: /dev/gop probe (dead end, kept for reference).
- tvpagemap: VA->PA translation helper (useless on PFNMAP, kept).
- IMPORTANT: host gcc targets glibc 2.34+; TV has glibc 2.18 -> ALWAYS build
  with `arm-linux-gnueabihf-gcc -O2 -static` for on-TV binaries.
- File transfer to TV: `python3 -m http.server` on PC + `wget` on TV
  (busybox wget works; TV has base64 but no nc-callback convenience).

### Overlay feasibility — revised verdict
- Direct FB poke: DEAD END for UI (XC_MAIN_FB = decode only).
- Realistic overlay paths, ranked:
  1. DirectFB client app -> fusion composites window over UI (proper path,
     needs DFB 1.4 API decls or headers; all drivers present).
  2. EGL/GLES2 surface via Mali (if a platform/display integration exists —
     needs probing libEGL platforms).
  3. Inject frame into fusion protocol directly (complex, last resort).
- Doom: upgraded — GLES2 hw rendering possible (libMali), software fallback
  trivial on A53; input via /dev/input/event0 evdev or /dev/uinput;
  deploy to /OAD (513MB free) or /appcache.
- GPU identified: ARM Mali-470 (UDD r8p0-01rel0). EGL platform =
  `EGL_MST_platform_directfb` (MST extension) — GLES2 renders INTO DirectFB
  surfaces, which fusion composites over the UI. => A single DirectFB or
  EGL-on-DirectFB app gives BOTH overlay AND hw-accelerated rendering.
  This is the canonical path for custom apps (incl. Doom via GLES2).

### DirectFB overlay — WORKING PoC (Nov 11)

`tools/dfbtest/dfbtest2.c` displays a translucent window OVER the live UI.
Verified on screen: red 400x300 ARGB window at 0xCC opacity, DLSCL_SHARED.

Working recipe (non-obvious, do not lose):
- Headers: DirectFB 1.4.3 from snapshot.debian.org (API-compatible with
  TV's 1.4.2). NOTE 1.4.3 API differs from modern DFB: DirectFBInit(int*,char***),
  GetDisplayLayer(dfb,DLID_PRIMARY,&layer), SetColor(r,g,b,a), no Deinit.
- Link dynamically against the TV's OWN libc: /tmp/rfs/root/lib/libc-2.18.so
  (extracted RFS), interpreter /lib/ld-linux.so.3, max GLIBC_2.4 needed.
  Host gcc is hard-float but TV libs are soft-float ABI — works anyway
  because we pass no float args; VFP callee-saved regs are untouched by
  soft-float libc.
- RUNPATH=/mslib for libdirectfb-1.4.so.0.
- RUNTIME REQUIREMENT: LD_LIBRARY_PATH must include /config —
  libMMAPInfo.so lives there; without it DirectFBCreate fails with the
  misleading "Internal bug!" (DFB_BUG). Full vendor path:
  /mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS
- Multi-client DFB confirmed: chicken/tvos, vibra_lite (WebUI), sraf_browser
  (HbbTV) all run libdirectfb+devmem+fusion simultaneously. Shared windows
  composite via fusion — no exclusive lock needed with DLSCL_SHARED.
- Window caps used: DWCAPS_ALPHACHANNEL|DWCAPS_NODECORATION|DWCAPS_NOFOCUS,
  pixelformat DSPF_ARGB, SetOpacity() for translucency.

Next steps unlocked: text/bitmap rendering (IDirectFBFont), input via
IDirectFBInputDevice or /dev/input/event0, animated overlay (Flip loop),
GLES2 apps via EGL_MST_platform_directfb for Doom.
- GOTCHA: window opacity defaults to 0 — a created window is INVISIBLE until
  win->SetOpacity(win, N) is called (N=255 opaque). Per-pixel ARGB alpha in
  the surface ALSO works for translucency (verified: spectrum pattern,
  top half a=110 translucent / bottom a=255 opaque, fullscreen 1920x1080).
- tools/dfbtest/dfbpattern.c: fullscreen test pattern (translucent vs opaque
  halves) — working reference for drawing ops.
- tools/dfbtest/dfbtest3.c: minimal 2-color big-window visibility test.

### Animated rotating-line overlay + performance ceiling (Nov 11)

`tools/dfbtest/dfbanim.c` runs the metroidvania rotating-line engine
(`tools/dfbtest/rotating_line/`, copied from ~/dev/metroidvania) fullscreen:
METROID_HORIZONTAL + FERMAT_HORIZONTAL sections, 8 cells, screen split
translucent vs opaque, FPS counter (font8x8), target 60 fps.

Engine facts learned:
- Logical geometry is 240x160 proto pixels; `proto_signed_side(frame,x,y)`
  classifies any continuous proto coord (<0 one side, >0 other).
- METROID/FERMAT_HORIZONTAL REQUIRE cycles in [7.5,8.5] — other values make
  shape_point return early = dead flat line (this caused "no animation").
- The wave grows over ~5 s (stagger_delay/phase_speed envelope) — it is NOT
  instant; watch a few seconds before judging.
- `proto_animation_tick` clamps dt to 0.1 s internally; at low render fps
  feed it in <=0.1 s chunks or the animation runs slow-motion.
- glibc 2.18 has no clock_gettime64/gettimeofday64 symbols — build with
  -D_TIME_BITS=32 and use gettimeofday.

Measured performance ceiling on the A53 (the important part):
- CPU is NOT the bottleneck for math: fpbench 56M ops/s, sinf 34ns,
  expf 58ns, powf 74ns, floorf 29ns (glibc 2.18 libm is fine).
- Fullscreen DFB surface writes cap at ~19 fps column-major strided,
  ~8 fps row-major contiguous (dfbfill/dfbfill2) — the surface lives in
  uncached/device memory; per-pixel CPU cost + composite path is the wall.
- proto_make_frame ~1.5 ms on ARM for non-parametric formulas; the
  parametric path (FERMAT_HORIZONTAL etc.) is far heavier per frame.
- VERDICT: CPU-rendered fullscreen animation cannot reach 60 fps on this
  stack. Video 4K60 works because VDEC->XC->GOP is pure hardware DMA.
  For 60+ fps custom rendering the path is the Mali-470 GPU:
  libEGL/libGLESv2 + EGL_MST_platform_directfb — render in a shader into a
  DFB surface. That is also the Doom path.
- "Low-level" injection alternative: the scanned UI surface is a dmabuf
  owned by the kernel fusion compositor (/dev/fusion/*); chicken maps it
  as anon_inode:dmabuf. No fixed physical address is published
  (mmap.ini only covers video pools: XC_MAIN_FB 0x38F82000 etc.). Even with
  the address, CPU pixel computation keeps the same ~19 fps ceiling.

## Display timing / 60 fps investigation (RAM-only, non-destructive)

Panel hardware is 60 Hz native — the 50 fps cap is the UI/GOP output timing,
not the panel:

- /config/panel/C490U17-E60-H_G01.ini (active 4K panel): HTotal=4400,
  VTotal=2260, DCLK=600 MHz -> 600e6/(4400*2260) = 60.3 Hz.
- /config/panel/C400F16-E63-C_G01.ini (alt panel): 149e6/(2200*1125)=60.2 Hz.
- m_ucOutTimingMode=2 (E_PNL_CHG_VTOTAL): panel timing FOLLOWS the source
  timing — runs 50 Hz for PAL content, 60 Hz for 60 Hz content.
- MApi_PNL_GetDefVFreq() returned 600 (=60.0 Hz, unit 0.1 Hz).

Utopia/MStar middleware stack — init sequence that WORKS (pnlprobe.c):
  dlopen libMsOS.so, libdrvMMIO.so, libdrvIPAUTH.so (deps), then
  libapiPNL.so, libapiXC.so, libapiGOP.so
  MsOS_Init() -> MsOS_SHM_Init() -> UtopiaInit()
  UtopiaOpen(classID, &inst, 0, 0) returns 0 on success, stores handle.
  Class IDs: GOP=5, XC=8, PNL=12.

Blocker: all _U2 API functions and GOP_GetPanelTiming need per-module init
(MApi_PNL_Init* chain, MApi_XC_Init(cb,arg), MApi_GOP_Init) with arguments
that chicken passes at boot. Calling MApi_XC_Init_U2(inst,0,0) crashes
after printing the version banner (NULL config deref).

Next target: libpicturemanager.so (chicken's own API layer) exports
  PictureManager::PictureManager()          (ctor, _ZN14PictureManagerC1Ev)
  PictureManager::panelInitial(String8)
  PictureManager::getCurrentTimingId()
  PictureManager::GetSupportedTimingListCount()
  PictureManager::GetSupportedTimingList(St_Timing_Infos*)
  PictureManager::lockOutputTiming(int) / unlockOutputTiming()
  PictureManager::setResolution(int8) / getResolution()
  PictureManager::setOsdResolution(int,int)
Only ~101 undefined syms (android binder/utils) — resolvable via existing
/mslib + /lib paths. If we can construct PictureManager we can enumerate
timings and possibly lock a 60 Hz output timing at runtime.

Other findings:
- DirectFB exposes NO mode/refresh control (EnumVideoModes empty,
  0 output descriptions, SetVideoMode has no refresh arg).
- /Customer/factory.db = factory calibration only (PanelType FALL-HD), no
  timing settings. svcmgr/xtest need chicken's service context.
- Kernel module utpa2k implements MApi_*/MDrv_*; /proc/kallsyms readable.

## PictureManager service breakthrough (11 Nov, pmprobe.c)

chicken does NOT host the timing service — `tvos` (pid varies) hosts
`libpicturemanagerservice.so` = binder service `mstar.IPictureManagerService`.

Client path that WORKS (no chicken init needed):
  dlopen libmdroid.so, libtvoscommon.so, libpicturemanager.so
  PictureManager::connect() -> fills a client object (sp<PictureManager>)
  then call methods directly on it:
    GetSupportedTimingListCount() -> 4
    getCurrentTimingId()          -> 51
    GetSupportedTimingList(buf)   -> ST_TIMING_INFO entries, 10 bytes each:
      +0 u16 width, +2 u16 height, +4 u16 vfreq(Hz), +6 u8 flag, +8 u16 id
    lockOutputTiming(int EN_TIMING) / unlockOutputTiming()
    getResolution(), setOsdResolution(w,h), forceFreerun(b,b), etc.

Decoded live list: id18=1920x1080@60, id51=3840x2160@60 (CURRENT output),
id58, id210(default/invalid marker 0xd2).

Timing enums (libmsrv_common ConvertTimingEnumToDisplayRes / ToStruct):
  0xa01 -> display mode 51 = 3840x2160@60   (XC output, current)
  0xa02 -> mode 52 = 3840x2160@50
  0xa00/0xa03 -> mode 48 = 3840x2160@30(?!)
  0x601 -> mode 18 = 1920x1080@60
  unknown -> 210 (0xd2) = invalid

Live state read from tvos memory (/proc/PID/mem, read-only):
  libMStarSDK.so maps at fixed vaddr base 0x42f10000 (prelinked).
  mapi_timing_transform_container::m_pInstance @ 0x43393028 -> heap obj.
  container+0x10 = 3D transform, +0x0c = normal transform.
  normal transform object: type0->[+0x10], type1->[+0x0c] = EN_MAPI_TIMING.
  Both outputs currently 0xa01 (4K60).
  MSrv_Video object found by scanning heap for vptr 0x44bf8ed8
  (_ZTV10MSrv_Video+8, libmsrv_common base 0x44a78000):
    +0x48 = cached OSD timing (EN_OSD_OUTPUT_TIMING, currently 0=unset)
    +0x4c/+0x50 = OSD resolution (currently 0)
  GetSocOutputTiming->container type0, GetXcOutputTiming->type1,
  GetOcOutputTiming->type2 (unsupported -> 0xc00).

lockOutputTiming(int) service path: PictureManagerService::Client ->
MSrv_Video::SetOutputTiming(EN_TIMING,1) -> container LockOutput(type0)+
SetOutput(type0,timing)+SetTiming() -> hardware. Affects SOC output plane.
unlockOutputTiming -> MSrv_Video::LockOutputTiming(0).

Experiment: lock 0xa01 then restore 0xa03 — API accepted (ret=0) but new
DFB clients failed to init while locked (mode switch breaks surface
creation). chicken re-asserts timing afterwards (container back to 0xa01).

## DFBCreate breakage (unresolved, 11 Nov evening)

After the timing experiment + an HDMI input switch, ALL external DFB
clients (dfbegl2, egltest, dfbanim, dfbtest2) fail at DirectFBCreate with
"Internal bug!" while chicken UI keeps working. Persists across TV reboot
and across chicken kill/restart (appmgr respawns it, new pid).

Kernel log during failure:
  [GE HAL]: [GE_Init] VCmdQSize = 0x0 < GE_VCMDQ_SIZE_MIN = 0x1000
  -> libdirectfb reads mst_ge_vq_phys_addr/len from /config/directfbrc
     (both =0, file is read-only ext4, unchanged since 2020).
  Same VCmdQSize=0 errors appear at boot (15s/17s/98s) from system
  processes -> pre-existing condition, chicken works around it.
  GE_Init treats it as soft-fail (resets state, continues).

/config/directfbrc is ro; candidate fix = bind-mount a modified copy with
real ge_vq values (needs valid phys addr/len - untested, risky).

Open question: what made external DFB clients work earlier today and not
now. Not input source (fails on TV UI home too), not OOM (173MB free),
not persistent file writes (factory.db/customer.db untouched;
user_setting.db mtime = normal chicken saves).

## RESOLVED: external DFB clients + 60 fps path (2025-11-11)

### Root cause of "DirectFBCreate: Internal bug!"
The TV's `/config` directory provides `libMMAPInfo.so` (and related
customer libs) that `libdfbinfo`/`libdirectfb` dlopen at create time.
Running test binaries with only `LD_LIBRARY_PATH=/mslib:/mslib/utopia`
made DirectFBCreate fail AFTER the reboot (earlier runs worked because
the process environment happened to include more paths). Fix: use
chicken's full environment:

  LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS

(`bootlogo_dfblayer=2`, RUNLEVEL, MSLIB_PATH etc. are NOT required;
LD_LIBRARY_PATH alone is sufficient.)

### SSH access
- `ssh -i ~/.ssh/tv_chiq_key root@<DEVICE_IP>` works (key auth).
- No sftp-server on TV: push files via `base64 | ssh 'base64 -d > f'`.
- `/etc` is read-only squashfs; root password changed to `<PASSWORD>` via a
  RAM-only bind-mount of a patched /etc/passwd (lost on reboot).

### Display layers (DFB)
`dlblayers` enumerates 3 layers:
  DLID 0 PRIMARY : 1920x1080  (~30 fps effective - composited by chicken UI)
  DLID 1         : 1280x720  (60 fps - real hardware plane)
  DLID 2         : 1280x720  (~198 fps - not vsync'd, likely not scanned out;
                   log says "Ignore layer:2, GOP:1")

`dfbegl2 <seconds> <viewport> <dlid>` now takes a DLID argument.
Measured on DLID 1: steady 59.9-62.0 FPS (vsync-locked at 60 Hz).
This is the 60 fps path for custom rendering: render into a window on
DLID 1 instead of DLID_PRIMARY.

### Tools added
- tools/dfbtest/memscan.c - scan /proc/PID/mem for a pointer value
  (vtable object locator; rebuilt as memscan_sf)
- /tmp/mstrace (local /tmp/mstrace/mstrace.c) - minimal ptrace syscall
  tracer for the TV (open/ioctl/mmap logging)
- /tmp/dlblayers.c - DFB layer enumerator
- pmprobe modes: query/lock/unlock OutputTiming via PictureManager binder

### Still open
- DLID 1 is 1280x720 only; whether it can be configured to 1080p is
  untested (probably fixed by hardware plane).
- chicken's own UI still renders through DLID 0 at ~30 Hz effective;
  our overlay on DLID 1 is independent of it.
- Whether the earlier ~50 fps cap on DLID 0 was the same composite
  bottleneck (likely yes - chicken restart changed the effective rate
  from ~50 to ~30, possibly following a 50 Hz PAL default vs other state).

## 60 fps investigation — continued (2025-11-11, session 2)

### Confirmed measurements (DLID_PRIMARY = only visible DFB layer)
- DLID 0 PRIMARY 1920x1080 SHARED: ~30-32 fps flips (stable, vsync-locked).
  Same rate with chicken killed -> NOT chicken's composite loop.
  Same rate during HDMI 60 Hz playback -> does NOT follow video timing.
- DLID 1 (1280x720) SHARED: renders ~60 fps but INVISIBLE (opaque red
  fill test, both on home portal and during HDMI playback).
- DLID 2 (1280x720): ~198-200 fps, also invisible; log says
  "Ignore layer:2, GOP:1" -> layers 1/2 are not routed to scanout.
- DLSCL_EXCLUSIVE on DLID 0: 174 fps uncapped but INVISIBLE.
  DLSCL_EXCLUSIVE on DLID 1: ~200 fps, invisible.
  -> exclusive mode bypasses the visible composite entirely.

### Working hypothesis
The visible UI/OSD plane runs at ~30 Hz (matches SOC timing 0xa03 =
mode 48 = 3840x2160@30 seen earlier in MSrv_Video transform). The panel
itself is 60 Hz (GOP out id 51 = 4K60). Our DFB window flips are
vsync-locked to the OSD plane rate.

Earlier in the day the same DLID0 path measured ~48-52 fps -> the OSD
plane rate is NOT fixed; it changed after the chicken restart
(possibly follows some timing state that reboot will restore).

### Dead ends this session
- PictureManager::lockOutputTiming -> binder call HANGS the service
  (pmprobe stuck inside call; unlock from another client recovers).
  Too dangerous, abandoned.
- forceFreerun(b1,b2) all combos: ret=1, no effect on flip rate.
- getReproduceRate = 0 (video scaling, unrelated).
- Direct calls into libMStarSDK (mapi_timing_transform_container::
  SetOutput, mapi_video::SetOSDCOutputTiming) blocked by endless
  dependency chain (RSA_size -> ServiceGetEnv -> binder libs).
  SetOSDCOutputTiming accepts EN_MAPI_TIMING 0xa00-0xa04 and forwards
  to container SetOutput with output types 2/3/4 (the OSDC planes).
- /config/model/Customer_1.ini has an empty [OSDC] section - the
  OSDC config block exists but is empty on this unit.

### Env fix (important)
DFB create requires chicken's LD_LIBRARY_PATH incl. /config
(libMMAPInfo.so). Without it: "DirectFBCreate: Internal bug!".
Working env:
  LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS

### New tools
- pmprobe modes: query/lock/unlock/fr(b1,b2)/osdres(a,b)/rep
- osdprobe.c - DFB init + libMStarSDK container probe (blocked on deps)
- dlvis.c - opaque fill visibility test per DLID
- dfbegl2_l - dfbegl2 with <dlid> argv[3]
- dfbegl2x - dfbegl2 with DLSCL_EXCLUSIVE
- /tmp/mstrace - ptrace syscall tracer (static ARM)

## EGL/GLES visibility root cause + working mire (2025-11-11, session 3)

### THE bug: zero-size viewport
`dfbegl2 <secs> <vw> <dlid>` parsed argv[2] unconditionally:
`vw=atoi(argv[2]); vh=vw*9/16;` — passing `0` for "fullscreen" produced
`glViewport(0,0,0,0)`. EVERY EGL test that session rendered into an empty
viewport -> "nothing on screen" regardless of stacking/EGL path. This single
bug invalidated ~2h of visibility debugging (RaiseToTop, stacking classes,
native window order, Flip calls were all red herrings).
Fixed: `if(a>0){ vw=a; ... }` — 0/negative now means fullscreen.

### Confirmed working recipe (VISIBLE rainbow mire, ~30 fps)
- Window on DLID_PRIMARY (1920x1080), DLSCL_SHARED, ARGB,
  DWCAPS_ALPHACHANNEL|NODECORATION|NOFOCUS.
- `win->SetOpacity(255)`, `RaiseToTop`, `SetStackingClass(DWSC_UPPER)` once.
- A SINGLE RaiseToTop at startup is enough for the EGL window path —
  verified 20 s visible without periodic raises (the earlier "needs
  <=200 ms re-raise" result applied to the CPU-fill dlvis window only;
  EGL surfaces apparently keep their stacking).
- EGL: `eglGetDisplay(NULL)` is the ONLY accepted native display
  (dfb/layer/win/surf all rejected). `eglCreateWindowSurface` accepts ONLY
  `IDirectFBSurface*` (our win->GetSurface result); win/dfb/NULL rejected.
- `eglSwapBuffers` alone presents correctly — do NOT add a manual
  `surf->Flip()` after it (double flip breaks presentation).
- `eglSwapInterval(dpy,0)` removed; default interval gives ~30-35 fps
  vsync-locked to the OSD composite. Uncapped swaps (~318 fps) are only
  reachable via bogus native-window paths that never reach scanout.
- Shader: rainbow via 256x1 LUT texture + 3-digit seven-segment FPS counter
  drawn in GLSL (upper area). Alpha 0.85 currently.

### libMali.so / EGL internals (reversed)
- libEGL.so -> libMali.so has UNDEFINED `DirectFBCreate`/`DirectFBInit`:
  the vendor EGL implements `__egl_platform_*_directfb` and manages its OWN
  DirectFB connection (`global_dfb_handle`).
- Platform enum for directfb = 0xffff or 0x3ff1
  (`__egl_get_platform_type` returns type 6).
- `eglGetPlatformDisplayEXT` exported; `eglCreatePlatformWindowSurfaceEXT` too.
- `dfb_memory_open` (called from `_mali_base_common_mem_open`, lazy GPU init)
  does DirectFBInit+DirectFBCreate; result slot: *(base+0x177da8) =
  &global_dfb_handle @ base+0x179d38; IDirectFB* = *(base+0x179d38).
  Still NULL after eglInitialize+context attempt — init is deferred until
  first real surface/present.
- `window_valid_directfb` calls native_window vtable+0x18 for w/h (1..4096).
- `window_compatible_directfb` checks surface caps [obj+0x6c]&4 and
  pixelformat against a whitelist (0x21179e, 0x2114612/13, 0x418c04,
  0x200801, 0x211780).

### Dead ends confirmed
- glReadPixels 1920x1080 RGBA on Mali-470: ~2.5 s/frame — GPU->CPU
  readback path is dead for realtime use.
- EGL-on-`win` native window: ~318 fps uncapped but renders offscreen,
  never scanned (all variants invisible even with chicken killed).
- DLSCL_EXCLUSIVE: uncapped fps, bypasses composite -> invisible.
- DLID 1 (~60 fps) / DLID 2 (~198 fps): render fine, never routed to
  scanout on the home portal ("Ignore layer:2, GOP:1").
- /Customer/dcc.db move/regenerate: no effect on fps or visibility
  (restored original afterwards).
- dwlvis opaque-red visibility test remains the fastest way to check
  whether a DFB window reaches the screen.

### Current state
- Mire visible at ~30 fps stable (was ~50 earlier — OSD composite rate
  varies with chicken/UI state; still investigating the timing link).
- dfbegl3.c = experiment to hijack EGL's own dfb handle (unfinished,
  handle still NULL at window-creation time — chicken-and-egg).

## FPS unlock hunt — systematic test log (2025-11-11, session 3/4)

Goal: recover the ~50 fps seen once (~15:45) toward 60. Every test below
ran the VISIBLE EGL mire path (`eglGetDisplay(NULL)` +
`eglCreateWindowSurface(IDirectFBSurface*)`, single RaiseToTop, alpha
0.42, shader rainbow+counter) unless noted. Result column = measured
`FPS=` from the binary unless noted.

### Reproduction / baseline
| Test | Result |
|---|---|
| Old binary `dfbegl2_sf_dl` (15:45, the ~50 fps build) | 30.0 — not source drift |
| Clean reboot, only /tmp binaries gone | 30.0 |
| Binary moved to `/Customer/dfb2` (persistent) | 30.0 — tmpfs/RAM not a factor |
| Portal home screen | 30.0 |
| HDMI input 2560x1440@59.96 (PC) | ~22 variable — video pipe contention, worse |
| HDMI input, moving video playing | 30.0 |
| Half-resolution viewport (`vw` scaled) | ~52 — GPU fill cost matters at margin only |
| Shader alpha forced opaque (binary patch 0.42→1.00) | 30.0 — alpha blend not the throttle |

### Persistent-state suspects (all reverted, no effect)
| Test | Result |
|---|---|
| `mv /Customer/dcc.db` aside + `dcc_enable.txt` aside, reboot | 30.0 (both files regenerate on boot) |
| `user_setting.db` inspected | normal user settings, not timing-related |
| `customer_mod.img` (9 Nov) comparison | no dcc.db there; dcc.db created later by svcmgr |

### OSDC / timing ioctl path
| Test | Result |
|---|---|
| `UtopiaIoctl(inst,0x11b,&600)` — SetOutVfreqx10(600) | ret=0, still 30.0 |
| Full sequence 0x11a InitSetting + 0x11b freq + 0x11c Control(0) | all ret=0, still 30.0 |
| tvos timing transform RAM patch (+0x04 0xa00→0xa01) | no change; restored |
| `GetOutput`/`SetOutput` disasm of transform | SetOutput is a STUB for OSDC types — transform only drives SOC/XC |
| `MApi_XC_Init_U2` | segfaults (unknown callback args) |
| `MHAL_SC_get_osdc_tgen_*` direct MMIO reads | crash without mapping |

### DirectFB / fusion options (`--dfb:` args, parsed by DirectFBInit)
Config file `/config/directfbrc` (ro) is loaded by libdirectfb; these
were overridden per-process:
| Option | Result |
|---|---|
| `mst_enable_gevq=enable` | invalid value (yes/no only) |
| `mst_enable_gevq=yes` | ~15 fps — worse (frame queue halves throughput) |
| `mst_layer_buffer_mode=0` / `=2` | 30.0 |
| `mst_gop_interlace_adjust=yes` | ~30 (brief dip only) |
| `mst_force_wait_vsync=no` | ~30 |
| `mst_debug_gopc=yes` | log: "Ignore layer:2, GOP:1"; still 30 |
| `mst_gfx_gop_index=0..3` | 30.0 all |
| `mst_osd_to_ve=yes` | 30.0 |
| `mst_gfx_width=3840 mst_gfx_height=2160` | 30.0 |
| `mst_show_fps=yes` | accepted, no log change |

### Layer / window variants
| Test | Result |
|---|---|
| DLID 1 (`argv[3]=1`) | window 1920x1080, 30.0 |
| DLID 2 | "Ignore layer:2, GOP:1", invisible |
| `SetStackingClass(DWSC_UPPER)` | removed — no fps change (visibility unaffected on EGL path) |
| Periodic `RaiseToTop` every 5 frames | removed — single raise suffices, still 30 |
| Pure DFB `surf->Flip` bench (no EGL) | **874 fps uncapped** — but async queue, not scanout proof |
| `eglSwapInterval(0)` | uncapped ~318 fps via bogus path, never reaches scanout |

### Process tracing (mstrace ptrace, arg-dump v3)
- chicken (pid 1305): ~28k syscalls, uniform density; utopia ioctls all on
  fd 22 req `0xc0085503` = `UtopiaIoctl` → kernel gets `{cmd,argptr}`
  (8 bytes). cmds seen: dword0 ∈ {0x1,0x4,0x6,0xc,...}. No burst on source
  switch → chicken does NOT modeset; kernel handles it.
- APPMSG (pid 1205, owns /dev/fusion/0 + utopia fds 9,17-21): only binder
  ioctls during HDMI↔portal switches → not the modeset owner either.
- tvos (pid 1232): binder ioctls only.
- Conclusion: display modeset on source change is KERNEL-side; userspace
  never re-sends timing.

### Hardware facts established
- Panel C490U17-E60-H_G01: **3840x2160**, HTotal 4400, VTotal 2260,
  DCLK 600 MHz → ~60.3 Hz native. OSD block is 1920x1080 (`osdWidth/Height`).
- **`m_ucOutTimingMode=2` = E_PNL_CHG_VTOTAL — panel timing FOLLOWS THE
  SOURCE by adjusting VTotal.** Leading hypothesis for the ~50 fps event:
  the active source was ~50 Hz that day → whole pipe (video+OSD) ran 50.
- `EGL_MST_platform_directfb` extension present; `eglGetPlatformDisplayEXT`
  exported; `__egl_platform_swap_buffers_directfb` calls a DFB surface
  vtable fn (Flip) — i.e. EGL swap == DFB flip; the 30 Hz wait is inside
  the flip/scanout path, not EGL itself.
- `/config/directfbrc` notable opts: `mst_layer_default_width/height=
  1280x720`, `mst_gfx_*`, `mst_gop_*`, `mst_osd_to_ve`, `mst_enable_dip`,
  `bootlogo_dfblayer=2` env on chicken/APPMGR.
- Untested: feeding the TV a true 50 Hz HDMI mode (1080p50/720p50) to
  confirm source-following; `/config` is read-only so panel ini can't be
  edited in place (would need CONFIG partition work = PATCH AUTH).

### OSDC timing discovery (session 4) — likely root cause of the 30 fps cap
- Reversed `mapi_video::SetOSDCOutputTiming(EN_MAPI_TIMING)` in
  `libMStarSDK.so` (0x43196950): the OSDC output timing is derived from the
  video output timing enum:
  - `0x600-0x607` (1080p family) → `MApi_XC_OSDC_InitSetting(mode=2)` +
    `SetOutVfreqx10(600)` → OSDC runs at **60 Hz**
  - `0x900-0x903` and **`0xa00-0xa05`** (includes mode 0xa01 = current
    3840x2160@60 output) → `InitSetting(mode=3/4)` + `SetOutVfreqx10(300)`
    → OSDC runs at **30 Hz**
- i.e. MStar deliberately halves the OSDC rate for 4K outputs. Our visible
  DFB primary layer composites through this path → hard 30 fps ceiling.
  This also explains why ~50 fps was seen before: the output timing must
  have been different then (non-4K mode → OSDC at higher rate).
- `MApi_XC_OSDC_InitSetting(a,b,&ctrl)` sends ioctl `0x11a` with a 16-byte
  arg `{a, b, ctrl_ptr, 0}`; `ctrl` = `MS_XC_OSDC_CTRL_INFO` (~8 bytes)
  filled from the model ini `[OSDC]` section (cusdata Customer_1.ini:
  Clk_En=1, Bypass=0, InvAlpha=1, HsyncVfde=0, HfdeVfde=1, Lpll_type=45).
  `SetOutVfreqx10(v)` → ioctl `0x11b`, arg = **pointer to u16** (NOT the
  value — earlier probe passed 600 directly = wrong). `Control(x)` →
  ioctl `0x11c` with `{x,0}` = commit.
- `getOSDCinfo` reads the [OSDC] ini via `mapi_syscfg_fetch` vtable+0x194.
- New tool `tools/dfbtest/osdcprobe.c` (`/Customer/osdcprobe`): full
  Utopia stack init (libMStarSDK deps + GOPRegisterToUtopia +
  UtopiaOpen(8)) then raw ioctls 0x11a/0x11b/0x11c.
- Tests run:
  - `osdcprobe` (probe): ioctl 0x11b ret=0 (read probe no-op).
  - `osdcprobe 600` (vfreq only, no init): ret=0, mire still 30.0 fps.
  - `osdcprobe 3 600` (InitSetting mode3 + vfreq600 + commit): all ret=0,
    mire still **30.0 fps** → either kernel ignored the write (second
    Utopia client vs chicken's owning instance) or our DFB layer does not
    composite through OSDC.
  - Restored stock: `osdcprobe 3 300` (all ret=0).
- Config provenance resolved: `/config/sys.ini` →
  `gModelName="/cusdata/config/model/Customer_1.ini"` — the ACTIVE model
  is the cusdata one (18426 B, md5 ad395f...), NOT `/config/model/
  Customer_1.ini` (13812 B). Panel inis also differ cusdata vs /config
  but only in gamma/color tables — timing identical. "Serial number
  unavailable" at boot = eeprom (24c64, TypeID=6) read issue, likely
  pre-existing, unrelated to FPS.
- `mst_show_fps=yes` logs only our swap rate (~30), not per-layer hw rate.
- Next untested idea: force the whole output timing to a non-4K mode
  (PictureManager `lockOutputTiming` to mode 18 = 1920x1080@60, previously
  hung the service — retry carefully or via source switch to a 1080p
  mode) → OSDC would then run at 600 → potentially ~60 fps mire.

## FPS UNLOCKED — 60 fps visible on DLID 1 (session 4, breakthrough)

- **`/Customer/dfb2_60`** = `dfbegl2` variant, launched as
  `dfb2_60 SECONDS 0 1` (argv[3]=1 → DLID 1). Renders the translucent
  rainbow + FPS counter at **60.0 fps stable** (measured swap_ms=0.0,
  real scanout rate) and is **visible on screen, BELOW the chicken menu
  overlay** (correct z-order: video < mire < OSD menus).
- DLID 0 (primary, 1920x1080) remains capped ~30 fps; DLID 1
  (1280x720-class layer) runs the full 60 Hz composite rate. The earlier
  "invisible" DLID results were the zero-size viewport bug — after the
  fix DLID 1 is both visible AND at full rate.
- On a busy video source (live TV channel) the rate drops (~20-50 fps,
  pipeline contention) — same behavior class as DLID 0, just with a
  higher ceiling.
- Shader fix required for this path: the rainbow LUT texture and the
  ternary-chain `hsv2rgb` both produced solid RED on this build —
  replaced with a cosine palette `0.5+0.5*cos(h*rad + vec3(0,2.094,4.189))`
  and **removed the `u_res` dependency** (`hue = mod(fc.x*0.25 -
  u_time*80, 360)`); `u_res` was evaluating to 0 → division by zero →
  NaN → red. Solid-green test proved the EGL path itself was fine.
- `eglSwapBuffers` returns in ~0 ms (async); the frame cap lives in the
  GPU command queue / scanout of the layer, not in swap.
- OSDC side-note (probably unrelated to our layer): 4K output forces
  OSDC vfreq=300 (30 Hz) by design via `SetOSDCOutputTiming`; raw
  ioctls 0x11a/0x11b/0x11c accepted but did not change our rate —
  chicken's instance likely owns that state.
- Build recipe (works): direct gcc, NOT build_sf.sh:
  `arm-linux-gnueabihf-gcc -O2 -D_TIME_BITS=32 -I/tmp/DirectFB-1.4.3/include
   -I/tmp/DirectFB-1.4.3/lib -I. -I/usr/include/EGL -I/usr/include/GLES2
   -o out dfbegl2.c tvstart.c -Wl,--dynamic-linker=/lib/ld-linux.so.3
   -Wl,--allow-shlib-undefined -L/tmp/mslib -L/tmp/mslib/utopia
   -L/tmp/rfs/root/lib -Wl,-rpath,/mslib -ldirectfb-1.4 -lfusion-1.4
   -ldirect-1.4 -lEGL -lGLESv2 -lz -ldl -lpthread -lrt
   /tmp/rfs/root/lib/libm-2.18.so /tmp/rfs/root/lib/libc-2.18.so`

## DLID1 frozen-after-reboot investigation (post-reboot session)

- Enumerated display layers via GetDisplayLayer(0..15): only **3 layers** (idx 0,1,2).
  All report type=0x7 (GRAPHICS|VIDEO|STILL_PICTURE), caps=0x30104f, name="Input 0",
  level=0, regions=0, **sources=0**, clip=0. No selectable sources on any layer.
- GetConfiguration: layer0 = 1920x1080, layers1&2 = 1280x720, fmt=4295684 (ARGB),
  **buffermode=2 (DLBM_BACKVIDEO)**, options=0x1 (ALPHACHANNEL), src=0, surface_caps=0.
- buffermode override tests on layer 1 (SetCooperativeLevel ADMINISTRATIVE +
  TestConfiguration/SetConfiguration, DLCONF_BUFFERMODE only):
  - bm=8 (TRIPLE): test=OK set=OK, swap ~60fps, **still frozen on screen**.
  - bm=16 (WINDOWS): Not supported (failed=0x8).
  - bm=4 (BACKSYSTEM): **crashed the display stack -> TV rebooted**. Do NOT retry.
- Kernel log on each app exit: "XC Exited / utopia_delete_xc_instance_table
  instance_count=0" — our DFB client is the last XC user; driver powers down.
- Conclusion so far: layer accepts swaps at 60fps but frames never reach
  scanout -> layer likely bound to video-input pipeline ("Input 0") that only
  composites when an A/V source is active. Next: test with live HDMI video
  playing, and check whether layer index != DLID arg mapping matters.

### flip_blit / buffermode results (same session)

- `--dfb:mst_layer_flip_blit=0` on layer1: **animation VISIBLE** (~6-17fps,
  swaps block on real scanout; user reported frames "accumulating" = queued).
  Confirms layer1 composites our windowstack when flips go through the
  synchronous blit path instead of the async video-plane flip.
- `mst_layer_flip_blit=1`: erratic 3-18fps, nothing visible.
- `mst_layer_flip_blit=2`: no output (likely invalid value).
- bm=8 TRIPLE accepted but still frozen; bm=16 unsupported; bm=4 BACKSYSTEM
  crashed display stack -> reboot.
- Layer index 2 also accepts ~120fps swaps, frozen.
- NOTE: argv[2] size arg only shrank GL viewport, NOT the DFB window
  (still 1280x720) -> blit cost unchanged. Window-size override added next.

### DLID1/2 deep-dive results (continued)

- Only 3 display layers exist (idx 0,1,2); all "Input 0", sources=0,
  buffermode=BACKVIDEO(2), options=ALPHACHANNEL(0x1). L0=1920x1080, L1/L2=1280x720.
- `GetCurrentOutputField` -> -1 (unsupported). `SetFieldParity` -> Access denied
  (needs admin coop level).
- buffermode via SetConfiguration (ADMINISTRATIVE): TRIPLE(8) accepted but still
  frozen; WINDOWS(16) unsupported; BACKSYSTEM(4) CRASHED display -> reboot.
- `--dfb:mst_gwin_disable=1`: 60fps swaps, still frozen.
- `--dfb:mst_gop_interlace_adjust=0`: no effect (still 30 on L0).
- Coop levels on L1: EXCLUSIVE(1) -> 120fps swaps frozen; ADMIN(2) -> 87fps
  swaps frozen. Field parity irrelevant.
- `--dfb:mst_layer_flip_blit=0` on L1: **visible animation ~6-17fps** (sync blit
  path, frames "accumulate"); =1 erratic 3-18fps; L2 unaffected (120fps frozen).
- Window-size arg now shrinks real DFB window (was viewport-only before);
  640px window + flip_blit=0 -> ~298fps swaps, animation unusable (queue backlog).
- RAM patch applied to chicken pid: libMStarSDK.so SetOSDCOutputTiming 4K branch
  `mov r0,#300`@0x431969ec -> `mov r0,#600` (OSDC vfreq 30->60 on next modeset).
  Source change done, L0 still 30fps -> either fn not recalled on source switch
  or OSDC is not our layer0 path. Patch is runtime-only, harmless, reverts on
  reboot. NOTE: /proc/pid/mem writes to .text work (no COW issue observed).
- osdcprobe extended: ioctl 0x1be (PCMonitor VFreqx1KNoDelay) replayed on own
  XC instance, all a0/a1 combos ret=0 out=0 (wrong struct guess, abandoned).
- Conclusion: L1/L2 are video-input planes that only composite our windowstack
  through the slow sync-blit path (~13fps) or not at all. L0 remains the only
  viable visible path at 30fps. The single earlier 60fps-visible L1 success
  remains unexplained (possibly an active video input driving the plane).

### Output-timing lock retry (same session)

- Verified UtopiaOpen(8) IS the correct XC module (MApi_XC_Init uses r0=8).
- `pmprobe k4k 0` + `pmprobe lock 0x600` (held) + user source change:
  lockOutputTiming ret=0 but CurrentTimingId stayed 51 (4K60). The held lock
  also WEDGED the PictureManager service (subsequent queries hung until the
  lock process was killed; service recovered, timing still 51).
- Restored keepScalerOutput4k2k(1). Conclusion: lockOutputTiming cannot change
  the output timing on this firmware; the 4K output is fixed by the panel path.

### PATCH AUTH manual procedure (verified this session)

- Console drops to `<< MStar >>#` automatically at boot now (user-side UART
  config) — no spam needed.
- Verified patch in-place: `md.l 0x2354a71c 2` before = `E59FC3F0 E92D4EF0`,
  after mw.l x2 = `E3A00000 E12FFF1E` (Secure_doAuthentication -> return 0).
- `boot` and `run bootcmd` alone FAIL ("can't get kernel image") — must use
  the FULL BOOT sequence/button, not plain bootcmd.
- autopatch bug found: scan_uboot_rx matches ANY "MStar"/">>#" in UART RX,
  including kernel logs -> fired during kernel boot, commands eaten, patch
  NOT applied. autopatch=0 now; do it manually at prompt.
- Post-boot /dev/mem @0x2354a71c shows original prologue again (DRAM reused).

## Vendor/app traffic blocking (session 5)

- User request: cut ALL vendor + preinstalled-app traffic. Chose
  "vendor blacklist only" (streaming/other traffic untouched).
- Existing state: `/Customer/hosts` (symlinked from /etc/hosts) already had a
  debloat blocklist -> `0.0.0.0` entries for netflix/amazon/primevideo/
  youtube/google/aliyun domains. `/Customer/iptables` = standalone
  iptables v1.8.11 (legacy); busybox has NO iptables applet.
- iptables quirk: needs `XTABLES_LOCKFILE=/tmp/xtables.lock` AND the lock
  file to exist (`touch /tmp/xtables.lock`); `/run` is not writable.
- `/Customer/vendorblock.sh` created: appends `0.0.0.0` hosts entries for
  vendor domains (aftersales.changhong.cz, changhong.com, mstar.net,
  foxxum.com, softwareupdates.amazon.com, device-metrics-us-1.amazon.com)
  and adds iptables OUTPUT DROP rules for resolved real IPs (skips
  blackholed/loopback/reserved).
- Wired into boot: `/Customer/vendorblock.sh` appended to
  `/Customer/bootlogo/FastLogo.sh` (rcS executes FastLogo.sh every boot —
  same hook that launches bindshell/sshd).
- DNS note: resolver is pi-hole @<DEVICE_IP> — vendor domains already
  resolve to 0.0.0.0 upstream; TV-side hosts entries are the on-device
  guarantee (covers DoH/hardcoded-resolver clients bypassing pi-hole).
- iptables IP rules currently empty (all vendor names blackholed upstream);
  layer kept for hardcoded-IP vendor clients.
- UART clue: `###ACTIVATE### TTL interval ... client PTK_Changhong` =
  LMS/portal activation beacon (aftersales.changhong.cz family) — now
  blackholed.

## Build environment restore (session 5, /tmp wipe recovery)

- /tmp was cleaned -> /tmp/rfs, /tmp/mslib, /tmp/DirectFB-1.4.3 lost.
- Restore script: `tools/dfbtest/setup_build_env.sh` (idempotent).
  - /tmp/rfs/root -> symlink to rootfs-research (has lib/libc-2.18.so,
    ld-2.18.so, libm-2.18.so).
  - /tmp/mslib -> pulls ONLY the needed .so from TV:/mslib over SSH
    (`ssh -i ~/.ssh/tv_chiq_key root@TV cat /mslib/<f>`; TV has NO
    sftp-server so plain scp fails — use ssh cat).
    Libs: libdirectfb-1.4.so.0.2.0, libfusion-1.4.so.0.2.0,
    libdirect-1.4.so.0.2.0, libEGL.so, libGLESv2.so, libGLESv1_CM.so,
    libz.so.1 + dev symlinks for -l flags.
  - /tmp/DirectFB-1.4.3 -> headers from GitHub DirectFB/directfb master
    (1.7-era; API-compatible for our 1.4-style usage). Missing generated
    headers recreated by hand: lib/direct/build.h and
    include/directfb_build.h copied from build-android/ variants.
- Build recipe verified working (see script tail / session-4 note):
  plain arm-linux-gnueabihf-gcc + tvstart.c, NOT build_sf.sh.
- Rebuilt dfbegl2.c -> deployed to /Customer/dfb2_60 (71488 bytes,
  md5 1dd43e67ab06521abd2532ff64d8aeee). /Customer persists across
  reboots -> mire binary is now persistent on the TV.
- Run: `LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS /Customer/dfb2_60 <secs> 0 <dlid>`

### WARNING: DirectFB 1.7 headers are NOT ABI-safe (session 5)

- Headers pulled from GitHub DirectFB/directfb master = 1.7-era. They
  COMPILE dfbegl2.c fine but the resulting binary SEGFAULTS on the TV
  (struct layout / interface differences vs the real 1.4.3 headers).
- The known-good binary is tools/dfbtest/dfb2new (built 21:44 with the
  original 1.4.3 headers before /tmp was wiped) -> deployed as
  /Customer/dfb2_60, verified 30 fps on DLID0.
- setup_build_env.sh still restores the 1.7 headers for reference, but
  DO NOT rebuild dfb binaries with them until real DirectFB-1.4.3
  headers are obtained (sourceforge mirrors were unreachable).

### RESOLVED: real DirectFB-1.4.3 sources recovered (session 5)

- The 1.4.3 sources were a full tarball extracted in /tmp (lost on wipe).
  Recovered from snapshot.debian.org: package directfb 1.4.3-1 orig
  tarball -> /tmp/DirectFB-1.4.3 (real 1.4.3 tree incl. systems/,
  lib/direct headers — no hand-made build.h needed).
- Rebuilt dfbegl2.c with real headers -> byte-identical to the known-good
  dfb2new (md5 9352fb9e5cbce1da2ef9df59d98bbb17), verified 30 fps DLID0
  on TV. Deployed as /Customer/dfb2_60 + local copy tools/dfbtest/dfb2_60.
- setup_build_env.sh now fetches the snapshot.debian.org tarball and
  verifies via DIRECTFB_MICRO_VERSION=3 in configure.in.
- The GitHub 1.7 headers remain ABI-incompatible (segfault) — do not use.

### ROOT CAUSE of the frozen mire (session 5, solved)

- Symptom: rainbow visible but FROZEN, FPS counter ~30, swaps advancing.
  Same on DLID0 and DLID1, persisted across reboots and source changes.
- NOT the hosts blocklist, NOT nscd, NOT the binary content per se:
  the OLD dfb2 (dfbegl2_sf_dl, build_sf.sh soft-float build) animated
  fine on the same boot -> system was healthy.
- ROOT CAUSE = BUILD RECIPE: binaries built with plain
  `arm-linux-gnueabihf-gcc` (hard-float, links cross gcc's own crt/libc
  mix) swap EGL frames but the scanout never updates -> frozen first
  frame. The working recipe is `build_sf.sh` (-mfloat-abi=softfp,
  -nostdinc, explicit /tmp/rfs/root/lib/{ld,libc,libm}-2.18.so,
  custom tvstart _start).
- Verified: current dfbegl2.c built via build_sf.sh -> animates.
  Deployed as /Customer/dfb2_60 (md5 498bd07bad11d3716beca9deed63401c)
  + local tools/dfbtest/dfb2_60.
- build_sf.sh needs /tmp/DirectFB-1.4.3/lib/gnu/stubs-soft.h (minimal
  stub recreated; armel-cross sysroot no longer required for our code).
- The earlier "direct gcc works" note in session 4 was WRONG — that
  binary probably also froze; only sf builds were ever confirmed animated.

### DLID1 60 fps CONFIRMED reproducible (session 5, end)

- Re-ran `dfb2_sf 5 0 1` (soft-float build, current dfbegl2.c):
  DLID1 = 1280x720 window, steady 59.9-62.0 FPS, VISIBLE animated
  rainbow + counter, below chicken OSD. Same as the original
  breakthrough — fully reproducible now.
- CONCLUSION on DLID1 "frozen" saga: every post-success DLID1 test ran
  the BROKEN gcc-direct binary (frozen scanout). The layer itself was
  fine all along; "Input 0"/sources=0 was a red herring for OUR use —
  it composites DFB windows normally at 60 Hz.
- Working invocation: `dfb2_60 SECONDS 0 1` (DLID1, ~60 fps) or
  `dfb2_60 SECONDS 0 0` (DLID0, ~30 fps). Binary must be build_sf.sh.

## Encrypted-partition entropy analysis (session 5)

Goal: find which partitions are really encrypted (vs just signed) before
looking for a crypto bug. Method: per-partition Shannon entropy on
samples (head/middle/tail 1MB) of analysis/dump/mmcblk0.bin, partition
offsets from analysis/research/eMMC_partitions.xlsx (512B sectors).

### Results

- REALLY ENCRYPTED (high entropy, no structure):
  - **KL** (kernel, p10, 12MB): ent=6.66, pure ciphertext from byte 0 —
    no header/magic at all. Decrypted by U-Boot readKL/bootKL -> key in
    DRAM during boot.
  - **armfw** (p14, 64KB): ent~8.0 (NuttX coprocessor fw).
  - **RTPM** (p9, 1MB): ent=7.64 — expected (anti-rollback).
  - **optee** (p13): ent=3.57 — mixed zeros + random zones.
- READABLE despite "signed": RFS (hsqs squashfs magic present — entropy
  is just compression), APP/MSLIB/CONFIG/cacert/certificate (ext4),
  customer/cusdata/APPCACHE/oad (ext4), dtb (d00dfeed), MBOOT/MPOOL/
  MBOOTBAK (structured binary).
- CONCLUSION: decryption attack surface = KL + armfw (+RTPM/optee).
  Everything else is plaintext on eMMC.

### Attack plan (ranked)

1. Observe plaintext: kernel decrypted by U-Boot lands at 0x20208000 —
   dump that region post-decrypt (insert md/mw between bootKL decrypt
   and bootm jump) -> recover kernel WITHOUT breaking crypto.
2. Find key: disassemble U-Boot readKL/decrypt path (same method as
   Secure_doAuthentication @0x2354a71c), patch to log key or scan DRAM
   for AES key schedules.
3. U-Boot image itself is in mmcblk0boot0.bin (2MB, readable) — analyze
   readKL/decrypt locally first.
- Dead ends: TEE/RPMB keys are hardware-bound; eFuse-held keys would
  need physical glitching.

## KL decryption path — MBOOT static analysis (session 5)

MBOOT partition (p1, dump 0x200000-0x500000) = real bootloader
("MBOT-1106.0.10.402c9561"). Code blob: dump 0x208200 -> VA 0x23500000
(delta +0x232F7E00). U-Boot env in MPOOL reveals bootcmd:
  mmc read.p 0x23000000 dtb 0x100000
  mmc read.p 0x22000000 KL 0x8D8C98
  bootm 0x22000000
HW AES buffer: E_MMAP_ID_HW_AES_BUF_ADR=0x3F700000 (2MB).

Decrypt chain (VAs):
- DecryptKernelImage      0x23544A54 — dispatcher: bl 0x2354B650 selects
  path (probably OP-TEE presence check)
- BySecureProcessor       0x23544724 — mailbox cmds via 0x2354A39C/
  0x2354A554 (op=3, 16B) + 0x2367B1E0; secure world does the AES
- ByHouseKeeping          0x235448DC — SW AES path:
    builds 16B key via 0x235441C0(op=3) then calls 0x23540E54 (AES)
- Key getter 0x235441C0: index 3 -> copies 16 bytes from DRAM struct
  0x23C49E34+0x410 = **0x23C4A244** ; index 4 -> +0x420 = 0x23C4A254.
  => KL AES key is NOT in the image — it lives in a runtime DRAM
  struct filled during secure init (MPOOL/keybank). Readable at the
  U-Boot prompt with: md.l 0x23c4a244 4
- U-Boot cmd table (dump 0x44F670, stride 0x1c): readKL->0x2354746C,
  bootKL->0x23547634, SecureBootCmd->0x235477A4, mmc->0x23556038.
- bootKL calls 0x2354BF48 (generic helper, many callers — not
  KL-specific). DecryptKernelImage has no direct BL callers in blob
  (likely blx/register or called from outside extracted range).

### Runtime experiment (needs U-Boot prompt, i.e. reboot + keypress)
1. mmc read.p 0x22000000 KL 0x8D8C98   # does .p decrypt?
   md.l 0x22000000 8                    # kernel magic? (zImage 0x016f2818
                                        #  @+0x24, uImage 0x27051956)
2. md.l 0x23c4a244 8                    # housekeeping AES key candidate
   md.l 0x23c49e34 80                   # whole key struct
3. readKL / bootKL manual variants.
If (1) yields plaintext kernel -> KL recoverable without breaking
crypto; if (2) yields a stable 16B key -> offline AES decrypt of the
KL partition possible (mode TBD: AES-ECB strings suggest ECB,
IV/key-wrap details in 0x23540E54).

## KL RECOVERED — decrypted kernel captured from DRAM (session 6)

**Result: `analysis/secureboot/partitions/KL_decrypted.bin` = the KL partition in
clear (0x8D8C98 bytes, entropy ~5.96 vs ~8 ciphertext).**

How it was found:
- Kernel cmdline reveals `LX_MEM2=0x37100000,0x21E00000` — a ~35 MB
  reserved region starting at 0x37100000 that survives the Linux boot.
- Two-phase U-Boot experiment (custom ARM stub uploaded via `loads`,
  run with `go`, results table at 0x23300000, scanned via `md.l`):
  baseline scan BEFORE `readKL KL` vs second scan AFTER showed 6 new
  LINX hits at 0x37100020..0x379620a0 = "Linux version 4.9.44" strings.
- The plaintext is a **raw kernel image with an MStar header** —
  NOT a uImage/zImage (no standard magic), which is why every earlier
  post-boot magic scan missed it.
- Header at +0x00: `03 00 03 00`, VA pointers `0xC5500008/0xC5500018`,
  version string `Linux-4.9.44+` at +0x20, ARM code from +0x60.
- `readKL KL` output lands at 0x37100000 and persists after boot =>
  simply `dd if=/dev/mem bs=4096 skip=$((0x37100))` from Linux
  recovers it — no U-Boot needed on subsequent boots.
- KL partition size 0x8D8C98 == image extent (last nonzero @0x8d8c9f).

Stub details (tools/, git-ignored): klscan.c built ARM-mode
(`-marm`), loaded by `loads` at real addr 0x46400000 (SREC metadata
0x23200000 is ignored), returns via compiler epilogue `pop {pc}`.
UART console = ttyS0 @ 0xfd201300 (16550, 115200) — usable for future
binary exfil at U-Boot if needed.

Still encrypted/unknown: armfw (64 KB), RTPM, optee payload,
cacert/certificate internals. Housekeeping AES key slots at
0x23C4A244/0x23C4A254 did NOT decrypt KL offline (ECB/CBC tried) —
secure-processor path was used.

---

## Utopia / PNL / XC / GOP bring-up (custom rootfs, 2025-11-12)

Goal: bring up panel pixels on custom rootfs via the vendor Utopia stack
(libapiPNL/XC/GOP/GFX + utpa2k.ko), WITHOUT the stock TV app.

### Working pieces (validated on TV)
- `/init` fixed: misc dev nodes created BEFORE `insmod utpa2k.ko`
  (mma_open fail gone; kernel PNL/XC/GOP init logs clean).
- p21 `/mslib` = full copy of stock p18 mslib (452 files) + custom libs;
  p18 no longer mounted in custom init.
- DirectFB 1.4.3 (`dfbmini`) loads, MStar gfx driver activates
  (`USE THE GFX : MSTAR_G2`, `SetGOPDst`), Utopia shared-mem init runs.
- `UtopiaInit()` + manual `PNLRegisterToUtopia/XCRegisterToUtopia/
  GOPRegisterToUtopia/GFXRegisterToUtopia` then `UtopiaOpen` returns
  working module instances (PNL=12, XC=8, GOP=5, GFX=7 classIDs).
  NOTE: `UtopiaInit` alone does NOT auto-register; `/config/utopia.conf`
  MODULE_* flags only enable module loading inside UtopiaInit — the
  Register calls are still required (verified: without them UtopiaOpen
  returns 1 / NULL instance).
- Real `libapiPNL.so.orig` restored on TV at /mslib/utopia/.
  PNL shim approach (20 stubs + g_IPanel vtable of 29 fn ptrs) reached
  DirectFB init but produced garbage geometry -> heap abort in cleanup.

### Reverse-engineered facts
- `MApi_PNL_GetDstInfo(void **instance, void *param_block)` — arg1 is a
  param struct (36B kernel-side `spt_stPNL_GetDstInfo`), NOT a raw output
  buffer. Kernel handler cmd 0x10 fills 26B: 6xu32 panel timings + 2xu8.
- Panel timing from /config/panel file: 3840x2160@60, HTotal=4400,
  VTotal=2260, DCLK=594MHz.
- `PNLOpen(void **inst_ptr)` — arg0 = POINTER to the UtopiaOpen instance
  (disasm: `ldr r0,[r6]`). It calls UtopiaInstanceCreate(404) +
  UtopiaInstanceGetPrivate. Passing instance by value OR NULL crashes.
  Passing &instance_holder STILL crashes: r7=1 at PNLOpen+0x58
  (`ldrne r1,[r7]`) — UtopiaInstanceGetPrivate returns error code,
  i.e. the UtopiaOpen module instance lacks the private data PNLOpen
  expects. The correct instance type for the API layer is still unknown.
- `MDrv_PNL_Init(instance)` exported by libapiPNL; crashes with
  priv=NULL on a plain UtopiaOpen instance (needs API-level private).
- `MApi_XC_Init_U2(inst, NULL)` segfaults; with zeroed buffer it enters
  PNL path and hits kernel PNL mutex timeout (PNL kernel state not init).
- `XC_adp_Init` DID create a kernel XC instance
  (`utopia_create_xc_instance_table pInstance=c56de580`) but subsequent
  `MApi_XC_GetMirrorModeTypeEx` reports "No instance existed" -> missing
  `MApi_XC_Init` bind with valid stPanelInfo.

### DirectFB failure chain (with real libapiPNL now restored)
DirectFBCreate -> gfx driver -> XC_adp_Init -> XC instance created ->
GetMirrorModeTypeEx "No instance existed" -> init fails ->
dfb_core_destroy -> free() of garbage ptr in IDirectFB -> SIGABRT.
Root cause is still the missing `MApi_XC_Init`/PNL-init step.

### Next approach (decided, not yet tried)
STOP blind RE. On STOCK, LD_PRELOAD a logger .so that hooks
UtopiaOpen/MApi_*/PNLOpen/XC functions and logs every call + args ->
captures the EXACT init sequence chicken/tvos performs -> replay it
verbatim in the custom rootfs. Alternative: run the stock init binary
itself in custom.

### Files
- tools/pnlshim/pnlfull.c — Utopia bring-up probe (build via
  tools/dfbtest/build_sf.sh, soft-float, nostdlib)
- analysis/stock/mslib/utopia/libapiPNL.so.orig — pristine PNL lib (backup)
- analysis/video_decoding/cores/Coredump.pnlfull — core of PNLOpen crash

---

## utlog.so capture — REAL stock Utopia sequence obtained (2025-11-13)

### What worked
- `app.cfg` on /Customer (rw, APM-managed) supports per-app `envvN=KEY=VAL`
  — injected `envv1=LD_PRELOAD=/OAD/utlog.so` into [tvos], [Jarves],
  [Chicken] sections -> next stock boot ran tvos with our logger.
- `analysis/video_display/utlog_stock_boot1.txt` = 56k lines captured from tvos (pid 1305):
  MsOS_Init -> MsOS_SHM_Init -> UtopiaInit -> UtopiaModuleCreate/Register
  (GOP/GFX/PNL/XC) -> MApi_XC_Init (line ~1266) -> repeated
  MApi_PNL_GetDstInfo with REAL args (inst ptr + param struct).
- This is the ground-truth choreography to replay in the custom rootfs.

### What broke (incident)
- `/Customer/app.cfg` ended up 0 bytes at some point during the crash
  cycle -> appmgr assert `data_dir must be specified` -> system hang ->
  U-Boot loop. Restored from app.cfg.bak via custom rootfs shell.
- utlog.so crashed some process with `undefined symbol: dlsym` —
  processes without libdl.so.2 loaded cannot resolve our dlsym calls.
  tvos itself NEEDED libdl so it logged fine, but another preloaded
  process died. ALSO tvos took a SIGSEGV mid-capture (possibly a WRAP1
  edge case: >4 stack args, double return, or varargs function).

### utlog.so fixes needed before next run
- Replace `dlsym` with `__libc_dlsym`/`__libc_dlopen_mode` (exported by
  libc-2.18 GLIBC_PRIVATE, always loaded) -> removes libdl dependency.
- OR lazy-resolve via dlopen("libdl.so.2") guarded by NULL check.
- Audit WRAP1 list for >4-param / struct-return / double-return funcs.
- Consider gating interposition behind `getenv("UTLOG")` to allow
  selective enable per process.

### Files
- tools/utlog/utlog.c + build.sh (soft-float -nostdlib, validated under
  qemu + TV ld.so 2.18)
- analysis/video_display/utlog_stock_boot1.txt — the capture
- analysis/stock/stockbin/ — chicken, tvos, libMStarSDK*.so,
  libdevice_customer.so (fetched from stock)

## Cold-boot failure — persistence audit (2026-11-13)

### Symptom
True cold boot (unplug/replug) fails while warm `reset` + manual `fullboot`
succeeds. UART shows:

```
[ERROR] Secure_doAuthentication: Authentication Fail!!
[ERROR] IsImageRight: Auth. CONFIG FAIL
[ERROR] do_bootlogo: Panle is not ready
[ERROR] do_backLigth_on: do Panel init first!!
```

then a warmboot loop back to U-Boot. The TV DOES reach the `<< MStar >>#`
prompt on cold boot, so MBOOT completes enough to load U-Boot — the failure
is at the MBOOT bootlogo / KL-stub panel check stage.

### Everything we changed that PERSISTS across a power cycle

| Change | Where | Persisted via | Cold-boot relevance |
|---|---|---|---|
| `bootcmd` = `panel_pre_init;SecureInit;readArmFw;readOptee;readKL;panel_post_init;bootKL` | U-Boot env (eMMC) | `saveenv` (today) | Only runs IF U-Boot stage reached; warm-reset verified → stock boots. Original was `mmc read.p 0x23000000 dtb 0x100000; mmc read.p 0x22000000 KL 0x8D8C98; ; ; bootm 0x22000000` |
| `dbtable 1` executed | MBOOT panel DB blocks in eMMC | command itself | Rebuilt table from current /cusdata panel ini — did NOT cure the symptom |
| `dataIndex_73.ini` added (= copy of dataIndex_10.ini, panel C430Y19-7N_UHG7LSS01) | cusdata p19 (ext4, patched via `mmc write.p.continue`) | eMMC write | **Prime suspect**: MBOOT builds cold-boot panel timing from this file; wrong panel variant → "Panel is not ready" |
| `dataIndex_48.ini` variant (panel C430Y19-7N_UCG7LSS01) | cusdata p19 | eMMC write | Alternate panel ini also present |
| customer partition fully reflashed | p? customer (0x9600000) | TFTP + `mmc write.p.continue` | Contains bindshell + FastLogo.sh + vendorblock — userspace only, cannot affect MBOOT panel init |
| Firmware downgrade v1.1.9 → v1.1.8 | KL/RFS/etc via official package | official upgrade path | Predates tonight; stale-dbtable theory came from this |
| `/Customer/app.cfg` | customer partition | restored from `.bak` | Was 0 bytes during crash cycle → appmgr assert; now 1033 lines, verified |
| `utlog.so` | customer partition | deleted | No preload remains |
| `/OAD` p21 contents (KL_pristine.bin, custom rootfs) | p21 ext4 | eMMC write | Inert — only used when custom boot is explicitly invoked |

### NOT persisted (RAM-only, gone on reboot)
- Every `setenv bootargs ...` used for custom/p21 boots — verified in
  session log: only `bootargs` was ever setenv'd without saveenv, and
  today's `saveenv` wrote only the new `bootcmd`.

### Analysis
- `BOOTLOGO_IN_MBOOT` bootarg → the failing `do_bootlogo`/`do_backLigth_on`
  run in the MBOOT stage, BEFORE U-Boot. That is why changing `bootcmd`
  cannot fix cold boot: the panel check fails upstream of anything
  U-Boot can do.
- `panel_pre_init` DOES succeed when run manually at the U-Boot prompt
  (`MsDrv_PNL_Init`, `MHal_PNL_Init_MOD Vx1 1 division`, clean return) —
  panel hardware responds; the cold-boot failure is config/timing, not
  dead hardware.
- `dbtable 1` rebuilt the MBOOT table from the SAME cusdata panel ini
  that is the prime suspect — a rebuild from bad source data reproduces
  the same bad table.
- `panel_path=/` in generated bootargs is EMPTY — possibly MBOOT failing
  to resolve the panel ini path, consistent with a cusdata/dataIndex
  mismatch.
- `Secure_doAuthentication CONFIG fail` may be an independent blocker
  (CONFIG partition auth after downgrade) rather than panel-related.

### Next hypotheses to test (in order)
1. At U-Boot: `ext4ls mmc 0:19 /config/dataIndex/` + `ext4load` the active
   panel ini and compare with `analysis/secureboot/unbrick/cusdata_v118_orig.img`
   (pristine v1.1.8 cusdata we still have). If dataIndex_73.ini content
   mismatches the physical panel variant, replace it or restore pristine.
2. Check env `db_table=1` flag semantics — may force MBOOT down the
   dbtable path that is now stale/bad.
3. Verify whether cold boot reaches U-Boot BEFORE the panel errors or
   only after — determines if MBOOT panel init is the true first failure.
4. Reverting `bootcmd` to stock `mmc read.p...bootm` is safe to try as an
   isolation test (warm boot then needs manual `fullboot` again).

### Current TV state
Stock userspace UP after warm `reset` with the new bootcmd
(SrafAdaptor/HbbTV/appmgr active on UART). Cold boot still broken.

### SSH comparison results (2026-11-13, stock userspace)

- `/cusdata/config/dataIndex/dataIndex_73.ini` is a **byte-identical copy
  of dataIndex_48.ini** (md5 3052b91d565e4a824ca36ca5f6a6a69e), NOT of
  dataIndex_10.ini (b89f21ad2bcbc3479d5e24462ae06cbd as documented).
- dataIndex_10 → panel `C430Y19-7N_UHG7LSS01.ini`;
  dataIndex_48/73 → `C430Y19-7N_UCG7LSS01.ini` whose INTERNAL
  `m_pPanelName = C430Y19-7N_UHG7LSS01_2` — the variant that matched the
  v1.1.9 stock log. dataIndex_73 therefore points at the correct panel.
- diff(dataIndex_10, dataIndex_48) = ONLY panel-variant paths (panel ini,
  PQ dir, ColorMatrix, GAMMA_BIN x4, ColTemEx, NLA). All UCG7LSS01 files
  verified present on the TV (panel/, pq/, GAMMA_BIN/, ColTemEx/, NLA/).
- Kernel side resolves fine: dmesg shows
  `[Load PQ] Panel index=2, Source index=73` and
  `MApi_XC_Init_U2 ... eLPLL_Type=51`.
- `/proc/cmdline` still has `panel_path=/` (empty, generated by MBOOT).
- The two panel inis differ substantially (m_bPanelDualPort 0 vs 1,
  VTotal max 2790 vs 2360, DCLK 594 vs other, on/off timings) — a wrong
  pick would give no/garbled image, but index=2 resolution suggests the
  current pick is right.

### Autoboot does NOT appear to run bootcmd (key evidence)

- In the failed post-saveenv boot cycle, UART shows
  `Hit any key to stop autoboot: 0` → partition scans →
  `Secure_doAuthentication CONFIG fail` → `do_bootlogo: Panle is not
  ready` → warmboot — with ZERO output from
  `panel_pre_init`/`SecureInit`/`readArmFw`/`readOptee`/`readKL`/`bootKL`.
- `printenv bootcmd` returns the new sequence and `saveenv` reported
  "128 blocks written: OK", so the env IS persisted — yet autoboot
  behaves identically to before the change.
- Earlier `panel_pre_init`/`bootKL` lines in the session log are all
  tvtool-sent `[>>>]` fullboot commands, not autoboot.
- Working hypothesis: this MStar U-Boot's autoboot runs a built-in
  boot path (partition scan → KL load → KL-stub auth/bootlogo/panel
  check) and ignores or bypasses `bootcmd`. If confirmed, the persisted
  bootcmd change is inert and should be reverted to stock to keep the
  env clean.
- Definitive test pending: at U-Boot prompt, `reset` without tvtool
  interference and check whether autoboot prints `panel_pre_init`.

## Cold-boot fix attempt — dataIndex_73 content corrected (2026-11-13, bis)

- `dbtable 1` verbose output revealed MBOOT **requires**
  `config/dataIndex/dataIndex_73.ini` (projectID=73 read from EEPROM,
  `set cusdata_projectid=73 to bootargs OK`). Without it:
  `ext4filesize mmc fail` → `get logo_size fail` → `dbtable init fail`.
  The kernel also hard-requires it: repeated
  `dataIndex path = /cusdata/config/dataIndex/dataIndex_73.ini`.
- Removing the file (trying to restore "pristine" v1.1.8 cusdata, which
  has NO dataIndex_73) broke stock userspace: `tvos` assert
  `SystemInfo::LoadModuleIniFile()` → chicken/TimerManager crash loop.
  dataIndex_73 is effectively mandatory on this unit.
- Live `dataIndex_73.ini` was byte-identical to `dataIndex_48.ini`
  (panel `C430Y19-7N_UCG7LSS01.ini`, internal name `UHG7LSS01_2`) —
  likely written by `payload2_di48.bin` during earlier experiments,
  NOT the documented intent (copy of dataIndex_10 / UHG7LSS01).
- FIX APPLIED: `dataIndex_73.ini` = copy of `dataIndex_10.ini`
  (md5 b89f21ad2bcbc3479d5e24462ae06cbd, panel `C430Y19-7N_UHG7LSS01.ini`).
- `dbtable 1` re-run: resolves `Half panelConf.ini path -->
  /cusdata/config/panel/C430Y19-7N_UHG7LSS01.ini`, completes without
  `dbtable init fail` (some optional files still miss: RGBW/3D/music —
  benign, also missing for other panels).
- Stock booted clean afterwards (SrafAdaptor/HbbTV up).
- Pending: real cold unplug/replug test. If MBOOT panel check was
  failing on the UCG7LSS01_2 variant, UHG7LSS01 should cure it.
- If cold boot still fails with UHG7LSS01, next candidates:
  compare UHG7LSS01.ini vs UCG7LSS01.ini timing fields used by MBOOT
  (DCLK/total timing), or dump MBOOT's own panel-init code path
  (pre-U-Boot "BIN1_32bit mode" stage).

## Cold-boot RE deep-dive — autoboot path decoded (2026-11-13, ter)

### Panel-ready mechanism (U-Boot DRAM disasm)
- "Panle is not ready" check = byte flag at **0x23c4a578** (must ==1).
  Only writers: panel_init family (0x2354df88 → strb 1 at 0x2354e114),
  reachable ONLY via U-Boot commands `panel_pre_init`/`panel_init`/
  `panel_post_init` — NEVER called by the autoboot path.
- Panel init validates panel info struct (dims 3840x2160 check),
  calls PLL config (type 51) then low-level init 0x23581894.

### Autoboot = `bootcheck` (fn 0x2351a5d0)
- Reads env: `upgrade_status`, `upgrade_mode`, `force_upgrade`,
  `dont_overwrite` (prints "enable dont overwrite function").
- WDT flag → "Boot Check: Reboot by WDT".
- Selector 0x2351a184: helper 0x23580bdc reads a "dynamic IR" record
  {u8 type, u32 code, u16 key} (consumed once, byte flag cleared),
  matches against a 5-entry x 40-byte table (0x2351083c loader),
  returns index → 14-case jump table at 0x2351a77c.
- Cases run U-Boot commands: `dc tee_mode`, `custar`, `costar`,
  `costar updatelogic`, `cnstar`, `ota_zip_check`, `usb_bin_check`,
  `setenv UARTOnOff on`+saveenv, `setenv BootlogoFile`, `ble_init 1`,
  `mmc erase.p misc`.
- `bootcheck` run manually at prompt: prints preamble + keypad poll
  `fore uup u8KeyPad_KeyVal [0xFF]` then RETURNS to prompt — it does
  not continue into the boot dispatch when invoked as a command.

### BrickTerminator
- `do_BrickTerminator_Main: status: 0xFF, Count :15` persists across
  warm reboots — boot-failure counter (SPI @0x173E00 per bootargs
  BRICK_TERMINATOR_SPI_STATUS_OFFSET, and/or brickreserve p8).
- `BrickTerminator` U-Boot cmd exists (fn 0x2354c4b8, takes numeric arg).

### MBOOT reflash experiment
- `analysis/secureboot/partitions/MBOOT.img` (git history) = same version
  (U-Boot 2011.06 Jun 04 2020, MBOT-1106.0.10.402c9561).
- Live p1 CRC32 (U-Boot algo) before AND after
  `mmc write.p.continue 0x40000000 MBOOT 0 300000` (6144 blocks OK)
  = **016133CA identical** → backup == live content → reflash no-op.
- MBOOT vs MBOOTBAK differ in code region (different firmware revs —
  expected after v1.1.9→v1.1.8 downgrade).
- TFTP gotcha hit again: `serverip` env must be set
  (`setenv serverip <DEVICE_IP>`, `setenv ipaddr <DEVICE_IP>`)
  and chunks must be `sudo cp`'d to `/srv/tftp/` before tftpboot.

### Open hypotheses for cold-boot panel failure
1. SPI/eMMC brick counter (Count:15) forces a boot path that skips
   panel init — try `BrickTerminator` cmd or clearing SPI 0x173E00.
2. "dynamic IR" record selects wrong boot case on cold boot
   (AC-on vs warm state) — dump the 5-entry IR table + helper state.
3. Panel driver probe in "Driver Init" stage fails on cold power
   (timing) — panel ini power-on delays in cusdata.
4. KL stub (not U-Boot) owns the failing check — needs KL disasm.

## Cold-boot ROOT CAUSE FOUND + FIXED (2026-11-13, final)

### CRC audit results (live vs Nov 8 dump, `analysis/research/part_hashes_nov8.txt`)
- **Identical**: MBOOT, MBOOTBAK, brickbackup, RTPM, KL, dtb, RFS, optee,
  armfw, cacert — all signed/boot partitions untouched.
- **Differed**: MPOOL, certificate, customerbackup, brickreserve, CONFIG.
  brickreserve = brick counter (expected). certificate/customerbackup/
  CONFIG diffs consistent with the v1.1.9->v1.1.8 official downgrade.

### MPOOL = the culprit
- Live vs dump: only **1323 bytes** in 4 regions:
  `0x2c` (dbtable checksum), `0xec02` (panel timing record),
  `0x1e0000`+`0x1f0000` (redundant U-Boot env backups).
- Panel record @0xec00: live had UCG timings (HTotal 4560/4240,
  VTotal 2790/2200, DCLK 594) matching current dataIndex_73, dump had
  UHG (4500/4300, 2360/2160, DCLK 600); count field 0x14 vs 0x34 and
  per-record checksums also differed -> the repeated `dbtable 1`
  rebuilds during the HDMI3 session left a truncated/inconsistent
  dbtable in MPOOL secure storage.
- MBOOT reads this table for cold-boot panel init (BOOTLOGO_IN_MBOOT)
  -> garbage timings -> "Panle is not ready" loop. Warm boot skips it.

### Fix (VALIDATED — true cold boot repaired, display correct)
1. U-Boot prompt: `tftpboot 0x24000000 MPOOL_dump_nov8.bin` +
   `mmc write.p.continue 0x24000000 MPOOL 0 200000`
   (or `tvctl.py flash MPOOL <img>`, img <=4MB in /srv/tftp).
2. `dbtable 1` at U-Boot prompt — rebuilds dbtable from CURRENT cusdata
   (dataIndex_73 -> C430Y19-7N_UCG7LSS01.ini). Required: the restored
   dump table carries stale UHG timings -> superimposed/shifted image
   without this step.
3. `reset` -> unplug/replug cold boot works.

### If it recurs
Reflash MPOOL from `analysis/backups/MPOOL_dump_nov8.bin` (Nov 8 known-
good) then `dbtable 1`. Do NOT reflash MBOOT — it was byte-identical.
Avoid repeated `dbtable 1` runs; each rebuild rewrites the MPOOL table.

### Side observations
- `dbtable 1` output shows `parseMirro Mode fail` — panel ini
  MIRROR_VIDEO value rejected by parser; watch if mirror artifacts
  reappear.
- `dbtable 1` must run at the U-Boot prompt BEFORE autoboot; typed late
  (userspace) it is silently swallowed.
- Env audit clean: only `bootcmd` customized, UART vars intact.
- No SPI in boot chain: mask ROM -> eMMC boot0/1 (BOOT1.BIN) -> BL3 ->
  MBOOT -> U-Boot. BOOT1.BIN = eMMC boot1 preloader payload from the
  official package script (`mmc write.boot 1`), NOT SPI flash.

## HDMI3 input-path RE — menu->MAPI->port RESOLVED (2026-11-13, quater)

### Live control channel confirmed

The MStar WebUI JSON-RPC on TCP/3697 (Finding 1) is fully usable from the
LAN for real input switching — no UART, no reboot:

- `scripts/webui_raw.py <host> SetInputSource inputSource="hdmi N"` ->
  `{"res":0}`; `GetCurrentInputSource`/`GetSourceList` are read-only.
- Client lib already in repo: `mstar_webui/` (client.py, control.py,
  cli.py `python3 -m mstar_webui.cli <host>`).
- `WebUIService-0.3` pulled read-only -> `analysis/stock/stockbin/`.

### Kernel-side observation technique

`Hal_SC_mux_dispatch src_port=X, dest_port=Y` and
`** TMDS switch to port N source 0` in `dmesg` reveal the physical
route taken per switch. GOTCHA: the dmesg ring buffer was FULL, so
`dmesg | wc -l` stays constant and line-count watchers never fire —
run `dmesg -c` first to drain it, then poll `dmesg` directly.

### Definitive HDMI mapping (measured, this board)

| WebUI name | XC src_port | MAPI idx | SDK enum   | HDMI RX/TMDS |
|------------|-------------|----------|------------|--------------|
| hdmi 1     | 80 (DVI0)   | 24       | HDMI2      | 0            |
| hdmi 2     | 81 (DVI1)   | 25       | HDMI3      | 1            |
| hdmi 3     | 83 (DVI3)   | 26       | HDMI4      | 3            |

- src_port = port fed to the scaler crossbar = `GetInputMuxInfo`
  table port of the MAPI source (libsysteminfo.so, 45x12-byte table).
- Port 83 is unique to MAPI 26 -> menu "hdmi 3" IS MAPI_INPUT_SOURCE_
  HDMI4 (=26), NOT HDMI3(=25). The menu labels are sequential
  loop-counter strings (GetSourceList `sprintf("hdmi %d", counter)`),
  shifted one vs the SDK enum names.
- MAPI 23 (HDMI) unused (table port 0); MAPI 27 (HDMI_MAX->DVI2=82)
  disabled. Physical jack "HDMI3" is wired to RX block 3; RX2 skipped.
- dest_port 1 then 20 = main + sub scaler windows fed by the same src.

### Source of truth order

Trust `src_port`/`TMDS port` kernel logs > mux table > WebUI display
names. Full chain documented in `analysis/video_decoding/HDMI3_RE.md`.

## 2025-11-13 — h3probe + kernel tracing session

- `tools/h3probe` (committed 37d73af34): custom ARM binary drives XC
  input path with zero stock services — MsOS_Init -> UtopiaInit ->
  UtopiaOpen(module 8) -> UtopiaIoctl(23,{src,win}). Verified: kernel
  prints MApi_XC_SetInputSource old->new src; SC mux + TMDS dispatch.
- Freeze after bare cmd-23: suspected tvos state conflict, NOT missing
  kernel steps (kernel MApi_XC_SetInputSource handles full switch).
- Kernel tracing recipe (kprobes on utopia_proc_ioctl / str_ioctl)
  documented in analysis/video_decoding/HDMI3_RE.md — captures {inner_cmd, params[4]}
  per ioctl with comm+timestamp. Stock switch path still not isolated:
  no cmd-23/burst visible; likely non-utopia channel or noise-hidden.
- Device inventory: /proc/devices 147=XC 148=system 156=ir 158=malloc
  176=miomap 181=semutex; /dev/system used by svcmgr/Jarves/WebUISer.
- Auto-return: no-signal HDMI source -> TV returns to last good ~48s.

## dfb2_60 CLI options + help (2026-11-30)

- `dfbegl2.c` now has explicit options: `--time/-t SEC`, `--width/-w PX`,
  `--dlid/-d N` (0=1080p@~30, 1=720p@60, -1=list layers), `-i/--info`,
  `-p/--parity`, `-b/--buffermode` (bm=4 still crashes), `-c/--coop`,
  `-h/--help`. **No args = help** (exit 1); `-h` = help (exit 0).
- Legacy positional form unchanged: `dfb2_60 SECS WIDTH DLID INFO PARITY BM COOP`.
- `--dfb:*` args pass through to DirectFBInit untouched.
- Rebuilt via `build_sf.sh` (soft-float — still mandatory) and deployed
  to `/Customer/dfb2_60` (md5 483f40d03ad03e371205cdcb2dbe5abc, old kept
  as `/Customer/dfb2_60.old`). Verified on TV: `-h` prints help,
  `-t 8 -d 1` ran 8 s @60 fps and exited cleanly.
- Build env fix: `/mslib/libEGL.so`, `libGLESv2.so`, `libGLESv1_CM.so` are
  ALL symlinks to `libMali.so` on the TV — `.buildenv/mslib` now holds the
  real `libMali.so` + alias symlinks (setup_build_env.sh updated; the old
  loop produced broken circular links when the pull partially failed).

## IR remote hijack — evdev grab PROVEN (2026-11-30)

- IR receiver = evdev `/dev/input/event0` ("MStar Smart TV IR Receiver",
  phys /dev/ir). ONLY reader = `tvos` (PID varies, fd -> event0).
  `/dev/ir` char node exists (156,0, group svcmgr) but no process holds it.
- `tools/evgrab/evgrab.c` (static ARM, deployed `/Customer/evgrab`):
  reads input_event, `-g/--grab` = EVIOCGRAB exclusive (stock UI gets
  NOTHING until exit — verified: reactions stopped while grabbed),
  `-s/--snoop` observe-only, `-n N` exit after N events, `-t SEC` timeout.
  Device path accepted anywhere in argv. Restore stock = just exit/close.
- Event format per press: `MSC code=4 value=<raw IR scancode>` then
  `KEY code=<linux keycode> value=1 press / 2 repeat / 0 release` + SYN.
  The MSC scancode is the ideal bind key (unique per physical button);
  KEY code is the normalized value chicken consumes.
- First grab test: 15 distinct buttons captured (scancodes
  4243203-4243295 range -> KEY codes 4-7,73,79,82,106,108,109,174,
  392,468,469,471). Full remote dump still TODO (press every button).
- Power key NOT yet observed — likely handled by RC core before evdev;
  verify separately (careful: it powers the TV off).
- tvctl.py `sh` gotcha: NEVER put single quotes inside the command —
  tvtool wraps it in '...' for ssh and it breaks. Push a script with
  `put` + run `sh /tmp/x.sh` for anything non-trivial.

## IR full remote dump — ALL 49 buttons captured (2026-12-01)

- Labeled full-remote capture under EVIOCGRAB: 49 distinct scancodes,
  sequential 0x40bf00..0x40bf5f (one per physical button, stable).
- **POWER works**: KEY_POWER(116) via evdev; grab blocked stock power-off
  (TV stayed on). Power IS bindable for a custom menu.
- Full table in analysis/input/ir_keymap.md. Bind by keycode (semantic),
  scancode as secondary ID.
- After dump: `killall evgrab` restored stock IR instantly (verified).

## IR keymap COMPLETE — all 49 buttons labeled (2026-12-01)

- Labeled passes via evgrab grab + user-ordered presses identified every
  button: digits, ENTER, EPG, KP9=settings/params, MUTE, P.MODE(F5),
  POWER, MENU(KP1), SOURCE(FN_F3), INFO, LIST, arrows, VOL/CH,
  backspace(KEY_BACK), back(KEY_EXIT), PAUSE, RGBY, << / |<< / >>| / >>
  (REWIND / KEY_RO=prev / KEY_102ND=next / FORWARD), PLAY/STOP,
  record, PAGEUP=Netflix, PAGEDOWN=YouTube, FN_F6=Browser, KP0=Prime,
  S.MODE(KEY_AUDIO), USB(FN_F4), I/II(FN_F1).
- analysis/input/ir_keymap.md is the authoritative table.

## irserv - IR grab+proxy daemon (2026-12-01)

- `tools/irserv/irserv.c` (static ARM, `/Customer/irserv`): EVIOCGRABs
  /dev/input/event0, clones its EV_KEY bitmap into a /dev/uinput virtual
  device "irserv-remote" (lands on next free eventN), forwards all
  KEY+SYN+MSC events EXCEPT the menu key (default 104=KEY_PAGEUP=
  Netflix, scancode 0x40bf58). Menu key press toggles `/Customer/dfb2_60
  --time 0 --dlid 1` (720p60 mire, infinite); second press SIGTERMs it.
  While the overlay runs ALL keys are swallowed (stock muted).
- tvos picks up the uinput device ONLY if it exists before tvos's
  one-shot input scan (~3-4 s after boot) -> irserv must start FIRST
  in FastLogo.sh with no delay + `mknod /dev/uinput` fallback (module
  autoloads on open). Killing tvos = watchdog FULL reboot, no rescan.
- Device name MUST stay distinct ("irserv-remote"): cloning
  "MStar Smart TV IR Receiver" made tvos dedup to event0 only.
- FUNCTION KEYS FIXED via DirectFB per-device keymap: stock
  `/config/directfbrc` + `mst_InputDevice[irserv-remote]=
  /Customer/irservkeymap`, bind-mounted over /config/directfbrc by
  FastLogo.sh retry loop (/config mounts later than FastLogo).
  Keymap format = BTirkeymap: `keycode 0x<hw> = <DFB symbol> =
  0x<MVK>`; symbol names must exist in libdirectfb's table
  (TTX/UPDATE/MIX/MTS/REVEAL/PIP/DIAL_NFLX/DIAL_YTTV/...).
  Without it linux_input classifies the device as generic keyboard
  -> KP1 "types a 1", function keys dead.
- VERIFIED on cold boot: every button works through the proxy,
  overlay toggles + mutes stock correctly.
- Full writeup: analysis/input/IRSERV.md. Escape hatch:
  `killall irserv; touch /tmp/irserv.off` (tmp cleared on reboot).

## audio - speaker playback works (2026-12-01)

- TV speaker driven through ALSA card 0 "MStarMADNo00" (MPEG Audio
  Decoder), 8 mad_pcm devices; playback device = hw:0,0.
- WORKING recipe: stock `/mslib/gstreamer-0.10/bin/gst-launch-0.10`
  with `audiotestsrc wave=sine freq=440 ! audio/x-raw-int,rate=48000,
  channels=2 ! alsasink device=hw:0,0` (+ LD_LIBRARY_PATH/GST_PLUGIN_PATH
  = /mslib:/mslib/gstreamer-0.10, GST_REGISTRY=/tmp/gstreg.bin).
  Verified: 440 Hz sine heard on top speaker.
- Direct libasound from our own binaries CRASHES in snd_pcm_open
  (ld.so dl-minimal realloc assertion) - use gst-launch instead, or
  raw /dev/snd ioctls if revisited. Details: analysis/audio_play/AUDIO.md.
- gst-launch cold start ~1-2 s (plugin scan); for key-click latency
  keep a persistent pipeline or pre-generate wav files.

## audio - hardware MP3 decode RE: status + blocker (2026-12-01)

- Goal: offload MP3 decode to the MStar MAD DSP via libapiAUDIO
  (utopia) instead of software libmad (CPU-bound, stutters).
- Probe `tools/audhw/audhw.c` (ARM soft-float, links libapiAUDIO +
  libapiXC + libMsOS + libdrvMMIO ...). Working init sequence:
  `MsOS_Init()` -> `MDrv_MMIO_Init()` +
  `MDrv_MMIO_GetBASE(&b,&s,0x0102)` (MS_MODULE_AUDIO, /dev/miomap
  major 176) -> `DIPOpen(&inst,NULL)` -> `MApi_AUDIO_WritePreInitTable()`
  -> `MApi_AUDIO_GetDspMadBaseAddr(0/1/2)` = 0x7ca0000/0x7ca0000/0x7040000
  -> `MApi_AUDIO_SetDspBaseAddr(idx,0,madBase)` ->
  `MApi_AUDIO_Initialize()` (ret 0) -> `MApi_AUDIO_SetSystem(0x05=MP3)`
  -> `GetDecSysSupportStatus(MP3)=1` -> `MApi_AUDIO_DecoderLoadCode()`=1.
  Run with ALL /mslib/utopia/*.so in LD_PRELOAD (libapiXC needs
  g_IPanel etc; plain LD_LIBRARY_PATH is not enough).
- ES feeding (UNI path) WORKS mechanically:
  `MApi_AUDIO_CheckInputRequest(&waddr,&wbytes)` returns a DSP write
  address inside UNI_ES ring (phys 0x7eb0000, size 0x20000); write MP3
  data at waddr via /dev/mem mmap, then
  `MApi_AUDIO_SetCommAudioInfo(INFO_Set_UNI_ES_Wptr, fed % bufsize, 0)`
  (wptr is a ring OFFSET not an address), `MsOS_FlushMemory()`.
  Addresses advance through the ring = DSP consumes data.
- ~~BLOCKER: OpenDecodeSystem returns -1~~ RESOLVED 2026-12-01 late:
  the decode session is NOT opened via OpenDecodeSystem — the working
  path is the U-Boot "melody" sequence (PLAYFILE + DEC1_MMTag +
  SendIntrupt DSP_DEC 0xE0) feeding ES through the classic
  CheckInputRequest/SetInput loop on DEC1. See analysis/audio_play/AUDIO.md
  "Path A" for the full recipe. Remaining issue: audio glitches
  (start/end artifacts), volume now handled via MMIO pre-init snapshot.
- `MApi_AUDIO_UNI_CheckDecodeDone/UNI_SetOutput/UNI_Get_OutPCMLevel`
  return nothing useful while no session is open.
- Other exports worth trying next: `MApi_AUDIO_Ring_DataTransfer/
  RingTask` (audioRingTask struct: u32ReqAddr/u32ReqSize +
  u32RetAddr1/2 + u32RetSize1/2 + u8RingStatus - the proper ring API),
  `MApi_AUDIO_SourceConnect`, `MDrv_AUDIO_SetPlayFileFlag`,
  `MApi_AUDIO_SetDecodeSystem/StartDecode/SetDecodeCmd`,
  `MApi_AUDIO_MM_CheckPlayDone`, `HAL_AUDIO_*` layer.
- Kernel side to RE next: utpa2k ioctl handler for the decode-open
  command (why -1), required AudioDecStatus_t field values,
  AUDIORegisterToUtopia/UtopiaModuleRegister flow.

## audio - mpg123 software decode WORKS (2026-12-01)

- `tools/mpgdec/` : libmpg123 1.32.5 built from source for ARM
  soft-float (configure with plain arm-linux-gnueabihf-gcc to get
  config.h, then `make src/libmpg123/libmpg123.la CFLAGS="-O2
  -mfloat-abi=softfp -nostdinc -I<armel-cross includes> ...
  -D_FILE_OFFSET_BITS=64"`), linked with devkitARM
  arm/v5te/softfp/libgcc.a + TV libc-2.18/libm (custom _start like
  other tools). mpgdec.c: feed API, converts SIGNED_32->S16.
- VERIFIED: skrillex_128b.mp3 (960931 B, ~60 s) -> 10.4 MB s16 stereo
  44100 Hz PCM with real audio content (RMS ramp verified).
- glibc-2.18 quirks: no `stat64` export (shim via __xstat64(1,...)),
  no libmad-style fast path; mpg123_format_all() required
  (format_none = no formats allowed); NEW_FORMAT must be skipped via
  continue; enc=4480=MPG123_ENC_SIGNED_32.
- Playback of resulting WAV via gst chain stalled (>5 min for 59 s
  audio) - audioresample 44.1->48k too slow under load 8.5, or device
  state issue after audhw runs. UNRESOLVED - retry with shorter file /
  check gst-launch CPU.

## audio - HW MP3 decode WORKS + volume solved (2026-12-01, late)

- **DSP bus addr -> CPU phys = +0x20000000** (MsOS_PA2BA, found via
  HAL_DEC_R2_Get_SHM_INFO2 -> MsOS_PA2KSEG1). All CheckInputRequest /
  GetCommAudioInfo addresses are DSP bus addrs; /dev/mem needs the
  +0x20000000 translation. Writing the raw DSP addr silently no-ops.
- Working path = U-Boot melody flow on DEC1 (NOT OpenDecodeSystem,
  NOT MM2 AES, NOT esBuf_* info types — those are static config):
  STOP(30ms) -> reset DEC1_BufferAddr(0x0A)=0x210000 -> MMFileSize ->
  PLAYFILE(5)/PLAYFRAME(9) -> DEC1_MMTag(0x0B)=1 -> SendIntrupt(0,0xE0)
  -> loop CheckInputRequest/SetInput at cpu=waddr+0x20000000.
- MMFileSize(0x05) is a SIZE CLASS (FILE_SIZE enum: 64KB=6,
  256=7, 512=8) controlling request granularity: cls=6 -> 64KB
  requests (ring wraps -> glitches), cls=7 -> 2048B requests paced
  by decoder. Match it to st_size.
- Zero ES ring (CPU 0x27eb0000,128KB) + whole UNI_PCM ring
  (Get_UNI_PCM_Base=0x40/Size=0x41, ~1MB) BEFORE PLAYFILE/IRQ;
  skip ID3v2 (seek first 0xFF Ex sync); pad last wbytes block with
  zeros; FileEndDataHandle(0)+FileEndNotification at EOF; drain on
  ADEC1_pcmBuf_level(0x83).
- **Volume**: T3 paths 0x30-0x35 reset to ~0xc00 by Initialize/
  DecoderLoadCode. HAL_SOUND_GetAbsoluteVolume crashes pre-init, but
  the MMIO regs are readable via /dev/mem at audio base (GetBASE
  0x0102): HAL_AUDIO_ReadByte(reg) -> byte offset
  2*(reg+0x10000)-(reg&1); T3 pairs hi=0x2d01+2i/lo=0x2d00+2i,
  vol=((hi&0x7f)<<8)|(lo>>5). Snapshot BEFORE Initialize, restore
  after DecoderLoadCode via SetAbsoluteVolume+SetMute. Real system
  volume observed: 0x3e07 (very low). user_setting.db Volume is NOT
  the UI volume.
- Ghidra: /home/wozt/ghidra-projects/utpa2k (utpa2k.ko analyzed,
  not stripped) + /home/wozt/ghidra-projects/audiodsp
  (libapiAUDIO.so; decomp_*.txt — all MApi_AUDIO_* are ioctl proxies,
  real logic in kernel/libdrvAUDIO).
- OPEN: audio glitches (0.5s intro fragment, mid skip, end stutter).

## sdk/ — appliance SDK folder (2026-12-01)

- `sdk/` = documented end-to-end pipeline: UART/U-Boot -> payload ->
  /OAD install -> SSH/persistence -> display 720p60/1080p30 -> HW
  audio -> IR bridge -> stock telemetry/app-restore blocking ->
  cross-compile env. 11 docs + dropin configs + oad-tree manifest.
- Key correction recorded: 192kbps MP3 plays CLEAN through audhw —
  earlier "glitches" were the ffmpeg-encoded 128k TEST FILE
  (Xing/Info header frame decoded as audio by MAD DSP + 60s abrupt
  cut). audhw now skips Xing/Info frames like ID3v2.
- dropin/: runaudhw.sh, sbin-blockstock.sh (hosts blackhole for
  app.dcc.ninja/aftersales.changhong.cz/softwareupdates.amazon.com/
  netrange.com + iptables best-effort), etc-hosts-blocklist.txt.

## Audio volume — RESOLVED (2026-12-01, evening)

- **Root cause of "volume ramps to 100 / too loud"**: the MAD DSP
  **AutoVolume (AGC)** was enabled — on quiet content (classical MP3)
  it keeps raising gain continuously. Fix: `MApi_AUDIO_EnableAutoVolume(0)`
  after `SetSystem`, before playback. Track then holds system volume.
- **Real volume chain (from TVOS source MSrv_SSSound.cpp /
  mapi_audio_customer.cpp)**: remote vol → AudioManagerService →
  `MSrv_SSSound::SetVolume(u8Vol 0-100)` → NLA curve
  (`GetNLASetting(EN_NLA_VOLUME, inputSrc)` +
  `Sound_NonLinearCalculate_100`) → `mapi_audio_customer::
  SetAbsoluteVolume(path, percent, reserve)` → `u8Volume[percent]`
  table (or custom `VolumeCurve_t` from syscfg if enabled) →
  `MApi_AUDIO_SetAbsoluteVolume(path, int, fra)` ioctl 0x29 → DSP.
- **Path enum (drvAUDIO_if.h)**: T3 paths 0x30-0x35 = AUOUT0-3/I2S/
  SPDIF, 0x36=I2S2, 0x37=HDMI, 0x38=LR; speaker = board-dependent
  (monet: AUOUT1=0x31). On this TV the live paths seen via
  `HAL_SOUND_GetAbsoluteVolume` are 0x31, 0x34, 0x3a (others 0xc07
  reset). NOTE: GetAbsoluteVolume reads T3 path regs only — it does
  NOT reflect every gain stage; values frozen during playback unless
  stock re-applies volume.
- **HAL_SOUND_GetAbsoluteVolume decode (libdrvAUDIO.so @0x3cca0)**:
  path-7 jump table; e.g. 0x31 → regs 0x2d03(hi)/0x2d02(lo),
  vol=((hi&0x7f)<<8)|(lo>>5). Some paths read DSP SRAM via
  HAL_MAD2_Read_DSP_sram instead of MMIO.
- **/dev/mem mmap of audio MMIO appears frozen** (volmon recorded
  zero changes over 11 min incl. playback+remote presses) — do NOT
  rely on direct MMIO reads for live state; use HAL/MApi APIs.
  /dev/mem read() is blocked by STRICT_DEVMEM anyway.
- **evinject works on stock**: writing KEY events to /dev/input/event0
  reaches tvos (vol-/vol+ pair = net-zero recalibration that makes the
  stock stack re-apply its volume curve over our decoder's regs).

## Audio volume — MATCHES TV setting (2026-12-01, late evening)

- **MMIO snapshot/restore was the wrong approach**: pre-init T3 reg
  contents don't reflect the effective programmed volume → playback
  louder than the OSD setting. Replaced by replicating the stock
  chain's final step.
- **NLA volume curve is LINEAR by default**: `m_stDefaultNLAtbl` /
  `m_stDefaultAtvNLAtbl` in libmsrv_system_database.so are exported
  .data symbols — 144-byte MS_NLA_SETTING per input source
  (4B header + 7 MS_NLA_POINT×20B); EN_NLA_VOLUME=0 →
  {0,25,50,75,100} = identity. GetNLASetting indexes
  `*(this+0xea38) + srcIdx*144 + eIndex*20 + 4`; cusdata may override
  via LoadCusdataNLA.
- **UI volume source of truth**: `tbl_SoundSetting.Volume` in
  /Customer/user_setting.db (SQLite, 0-100, matches OSD; was 6 during
  tests). Earlier note claiming it "is NOT the UI volume" was wrong.
- **Working recipe** (audhw argv[4] = UI percent 0-100):
  `u8Volume[pct]` (mapi_audio_customer.cpp table) →
  `MApi_AUDIO_SetAbsoluteVolume(path, u16>>8, u16&0xFF)` +
  `SetMute(path,0)` on ALL T3 paths 0x30-0x35. Verified live:
  `HAL_SOUND_GetAbsoluteVolume` reads back `0x3a00` = u8Volume[6]
  on every path; loudness matches stock playback; remote vol keys
  keep working (same regs, same API path).
- u8Volume[] is steep at the bottom: pct 1→0x4700, 6→0x3A00,
  50→0x1402, 100→0x0C00.

## TV shell quirks (2026-12-01)

- stock rootfs busybox lacks `pkill`/`pgrep`/`nohup`/`sqlite3`/`awk`;
  kill by `ps` + `kill -9 <pid>` (ps output columns are non-standard —
  match the trailing command name).
- `tvctl.py sh "..."` mangles complex quoting (pipes, quotes) — push
  a script via `tvctl.py put` and run `sh /Customer/x.sh` instead.
- user_setting.db is SQLite but no sqlite3 binary on TV — pull it
  with `tvctl.py get` and read it on the host (python3 sqlite3).

## MP3 playback volume — confirmed working end-to-end (2026-12-01, night)

- **Live NLA table found in tvos memory**: `nlascan`/`nladump`
  (tools/audhw/) scan `/proc/<pid>/maps`+`mem` of the tvos process
  (sole holder of libmsrv_system_database.so). Runtime MS_NLA_SETTING
  structs live around tvos VA ~0x14eb578; the VOLUME curve (first
  MS_NLA_POINT) is LINEAR {0,25,50,75,100} = identity, matching
  `m_stDefaultNLAtbl`. No cusdata override active on this unit.
- **Remote volume keys write ONLY paths 0x31 and 0x34** (speaker +
  I2S-ish), not all T3 paths — observed `vol:` traces show writes like
  0x1b02/0x2404 (= u8Volume[~30-45]) while other paths keep audhw's
  value. Path 0x3a also showed non-default values in volscan.
- **Service-side volume cache can be stale**: the first remote vol
  press after audhw start applies the AudioManagerService cached
  value (~30-40%), not `tbl_SoundSetting.Volume` — audible "jump".
  After that, vol-/vol+ step normally from the cache and the db
  `Volume` column follows the service writes. Net-zero evinject
  (vol- then vol+) is a candidate auto-recalibration to force the
  service to re-apply its own value at audhw start.
- **Working recipe confirmed by ear**: audhw argv[4] = UI percent
  0-100 → `u8Volume[pct]` → `MApi_AUDIO_SetAbsoluteVolume` +
  `SetMute(0)` on paths 0x30-0x35, plus `MApi_AUDIO_EnableAutoVolume(0)`
  (AGC was pumping gain on quiet material). Playback starts at the
  TV's current volume setting; remote keys remain functional.

## audhw runs on STOCK rootfs too (2026-12-01, night)

- `clairvol.sh` / `runaudhw.sh` work identically on the stock
  squashfs boot (`mmcblk0p12`) — audhw9 only needs `/mslib/utopia`
  libs, `/dev/miomap`+T3 regs, and `/Customer` (p5), all present on
  stock. No custom /init required. Useful for quick audio tests
  without rebooting to custom.

## Stereo verified on HW MP3 path (2026-12-01, night)

- Generated `/tmp/stereo_lr_test.mp3` (host) from clair.mp3: 60 s of
  Clair de Lune alternating 5 s LEFT-only / 5 s RIGHT-only / 5 s
  stereo, 4 cycles (48 kHz s16 -> lame 128k). Pushed to
  `/Customer/stereo_lr_test.mp3`, played via
  `runaudhw.sh /Customer/stereo_lr_test.mp3 uboot 8`.
- **Both channels audible** — L-only, R-only and stereo phases all
  heard on the TV speaker; no channel loss in the MAD DSP decode or
  the AUOUT path. Speaker is effectively mono-summed but stereo
  content is preserved end-to-end.

## Video decode recon — first pass (2026-12-01, night)

- gst `mdmp` element (MStar Digital Media Player, all-in-one
  demux+decode) reaches PLAYING on /Customer/bun_dem.mp4 (H.264 720p
  + AAC) but SIGSEGVs at 0x4 feeding decode data; playbin route fails
  earlier at MM_CreateMediaItem (binder -> mstar.mmplayer service).
- The mmplayer service is NOT a standalone daemon — loaded inside
  `tvos` (PID 1331) and `chicken`. Our client calls get rejected.
- Full plugin env documented in analysis/video_decoding/VIDEO.md (LD_LIBRARY_PATH
  needs /mslib/utopia + /config + /Customer + /mslib/TLS).
- No qtdemux/h264parse in gst — containers/codecs handled inside
  mdmp. Next: RE libmmplayerservice client registration or find the
  direct libmdmpplayer API (non-binder path).

## SDK gap-fill session (2026-12-01, night)

- **Video recon**: see analysis/video_decoding/VIDEO.md — gst `mdmp` element parses
  H.264 MP4 and reaches PLAYING, dies at MM_CreateMediaItem (binder
  service inside tvos rejects bare clients). Next: RE
  libmmplayerservice registration or direct libmdmpplayer API.
- **App template**: `sdk/template/` — self-contained soft-float app
  (hello.c + shim.c + Makefile + deploy.sh). VALIDATED: built and
  ran on TV ("hello world" over SSH). Link-order gotcha: objects
  must precede libs with -nostdlib.
- **Rootfs image build**: `scripts/build_oad.sh` — mkfs.ext4 -d
  under fakeroot → build/oad.img (144M real / 580M), uid0 verified
  via debugfs. Flash: `tvctl.py flash oad build/oad.img`.
- **Fast update path VALIDATED**: on stock, p21 mounts rw at /OAD
  (/dev/shm/by-name/oad) — push files straight into the rootfs,
  reboot custom. No reflash for deltas. Documented in sdk/03 §3.5.
- **Hardware recon (stock)**: WiFi = USB RTL8761BU dongle (wlan0/
  ap0/p2p0 present, unconfigured, librt_wifi_ctrl.so); USB mass
  storage /dev/sd*; NO /dev/watchdog; RAM 623MB (~34MB free),
  4x ARMv7.
- **Boot incident**: warm `reboot` on stock landed in MBOOT panel
  loop ("do Panel init first!!") — recovered by cold power-cycle;
  gocustom then worked but SSH on custom rejected keys (root cause
  not yet found — /root/.ssh perms suspected). tvtool restart resets
  the g_mboot_loop safety counter.

## Incident: MBOOT cold-boot loop after tvos ptrace freeze (2026-12-02)

- `gdbserver --attach` to tvos froze the firmware → warm reboot →
  MBOOT "Panel is not ready" loop (only cold power-cycle + U-Boot
  `fullboot` recovered userspace).
- MPOOL restore (Nov-8 dump) + dbtable alone did NOT fix cold boot:
  the restore reverted MPOOL env backups to pre-fix values.
- **Root cause**: `partial_partition=ON`→OFF in MPOOL env backups
  (0x1e0000/0x1f0000) — MBOOT needs ON to mount the right partitions
  for cold-boot panel init.
- **Fix**: U-Boot `setenv partial_partition ON` + good `bootcmd` +
  `saveenv` → true cold boot validated.
- certificate partition diff = KeyStatus.ini HDCP/Widevine counters
  only (normal DRM use) — benign, not corruption.
- RULE: never ptrace system processes; after MPOOL restores, audit
  env backups.

## Finding: MBOOT "Panel init first!!" loop SELF-HEALS via brickreserve (2026-12-02)

- Empirical (user-observed): if the TV is left looping in MBOOT
  `Panle is not ready` / `do Panel init first!!`, after enough failed
  passes (~15, matching the BrickTerminator counter) the panel state is
  restored automatically and the NEXT cold boot works normally.
- Mechanism: `brickreserve` (p8) + `BrickTerminator` count the failed
  boots and restore a known-good panel/boot record once the threshold is
  hit — the "brick" is often TRANSIENT, not permanent.
- Combined with the `partial_partition` root cause above: the loop can be
  triggered by (a) bad MPOOL env backups (partial_partition OFF), or (b)
  transient panel state after a kernel/display crash (utpa2k PNL oops,
  gdbserver freeze). Case (b) self-heals via brickreserve; case (a) needs
  the env fix.
- PRACTICAL RULE: before reflashing anything for a panel loop, just WAIT
  through ~15-20 MBOOT cycles (or cold power-cycle a few times) — the
  brickreserve restore may fix it for free. Only escalate to U-Boot
  `fullboot` / MPOOL / partition restore if it does NOT recover.
- brick count seen live: `do_BrickTerminator_Main ... Count :14/15` then
  `status 0xF1` — consistent with a countdown to auto-restore.

## Recovery 2026-12-02 (night) — customer wipe via USB flash + full mods restore

### What happened
- TV self-healed the MBOOT panel loop via brickreserve (~15 passes) —
  see finding above. cusdata/dataIndex_73 was INTACT all along.
- `customer` (p5) was found STOCK from factory (no /bootlogo, no mods)
  → the ChiefUpgrade USB flash HAD run and recreated customer.
- Restored entry point by flashing `customer_live_mod_clean.img`
  (Nov-11 mods image) via U-Boot TFTP: chunks already in /srv/tftp,
  `tvctl.py flash customer <img>` (5×32MB chunks, 0x40000000).
  Gotcha: running tvtool build names chunks `<base>_img_NN` (.img→_)
  — must `sudo cp /tmp/chiq_tftp/* /srv/tftp/` with matching names,
  and re-`setenv ipaddr/serverip/netmask` after every U-Boot reset.

### Dec-1 mods overlay (via SSH once bindshell was back)
- Built `/tmp/customer_mods.tar` from `analysis/oad_deploy/Customer/`
  (synced live mirror) + tools binaries (dfb2_60, dfb2i, evgrab,
  tvinput, tvfac, tvsnap, gstprobe) + recreated `vendorblock.sh`
  (hosts 0.0.0.0 + iptables OUTPUT drop for vendor domains).
- Pushed via `tvctl.py put` → `tar xf` in `/` → chown root:root.
- Result: FastLogo.sh (Dec-1) + irserv + directfbrc bind-mount +
  vendorblock + new sshd/ttylink/bash.bin all active after reboot.

### TWO post-restore fixes (both documented incidents recurring)
1. **SSH lockout** — oad_deploy `sshd/passwd` root pw_shell was
   `/Customer/sshd/bash` → dropbear `invalid shell` reject (stock has
   no /etc/shells). Fixed to `/bin/sh` on TV AND in oad_deploy source.
   Also `umount /etc/passwd && mount --bind` needed after sed (bind-
   mount pins old inode). Password "<PASSWORD>" hash was already correct.
2. **bash missing** — `customer_live_mod_clean.img` dropbear predates
   the Nov-13 `/tmp/b` patch → sessions got busybox `/bin/sh -i`.
   Re-applied: `printf ' /tmp/b ' | dd of=/Customer/dropbear bs=1
   seek=125637 conv=notrunc` (rodata `exec /bin/sh -i` →
   `exec /tmp/b  -i`), mv into place, `killall dropbear` (start.sh
   watcher restarts it). `/tmp/b` = bash.bin copy, ensured by start.sh.
   **PATCHED BINARY SAVED: `analysis/backups/dropbear_patched_tmpb.bin`**
   — flash THIS to /Customer/dropbear after any customer restore.

### State now
- stock p12 boot, panel OK (dataIndex_73 + brickreserve healed),
- SSH :22 (key + password "<PASSWORD>", real bash via /tmp/b),
- bindshell :2323, irserv running (uinput proxy + mire),
- vendorblock + debloat hosts active.

### irserv → JSON key bindings (same night)
- `tools/irserv/irserv.c` rewritten: single hardcoded menu key →
  `/Customer/irserv_keys.json` flat map `{"keycode": "command line"}`.
  File re-parsed on EVERY bound-key press (live edit, no restart);
  running children keep pids across reloads, removed bindings get
  their child SIGTERMed. Per-key child slots (max 16), each child
  gets LD_LIBRARY_PATH + own log `/tmp/irserv_<code>.log`.
  Missing JSON → built-in default `104 -> dfb2i`. Args: `-j/--json`,
  `-n/--dry-run`, `-l/--ldpath` (old `-m/-k` dropped).
- Deployed binary execs `/Customer/dfb2i` (the OLD deployed binary
  still called `/Customer/dfb2_60` — stale mirror bug, fixed by
  rebuilding + syncing tools/irserv/irserv AND oad_deploy copy).
- `/Customer/irserv_keys.json` shipped with all 4 app buttons
  (Netflix 104, YouTube 109, Browser 471, PrimeVideo 82) → dfb2i as
  placeholder; swap paths per app. NOTE: same binary on 2 keys =
  2 processes (per-key slots).
- Build: `arm-linux-gnueabihf-gcc -O2 -static -o irserv_new irserv.c`;
  deploy via `tvctl.py put` + `mv` (ETXTBSY on running proc) +
  `killall irserv` (FastLogo.sh respawns in ~3 s).

### /Customer full → crash loop → customer partition REFLASH (same night)
- `/clair.mp3` (9.1MB) was `mv`'d into `/Customer` → truncated 7.9MB
  copy filled the 143MB partition to **0 bytes free** → tvos abort on
  sqlite `SQL_SetU32 ... database or disk is full` (tbl_ADCAdjust),
  Chicken crash on `DATADIR=/Customer/apps/Chicken/nvm`, watchdog
  boot-loop. No SSH/bindshell — only U-Boot.
- U-Boot ext4 is READ-ONLY (no ext4write/ext4rm; ext4ls/ext4load/
  ext4filesize work). Raw `mmc read` of metadata proved unreliable —
  inode surgery abandoned. USB host dead in U-Boot (EHCI inits, VBUS
  unpowered — documented).
- **Fix: rebuilt customer image locally** = `customer_live_mod_clean`
  base + full Dec-1/2 overlay (tar extract merged to partition ROOT —
  the tar's `Customer/` prefix IS the mountpoint, do not nest it),
  NEW irserv (JSON build md5 32f5bde3), PATCHED dropbear
  (ef573393), sshd/passwd shell=/bin/sh, NO clair.mp3. e2fsck clean,
  7.7MB free. Flashed via tvctl chunked TFTP (`customer_v2_img_00..04`,
  32MB chunks @0x40000000, `mmc write.p.continue`). Backup:
  `analysis/backups/customer_mods_v2_20261202.img`.
- GOTCHA: running tvtool names chunks `<base>_img_NN` (`.img`→`_img`,
  e.g. `customer_v2_img_00`) — the .c source's clean_base_name strips
  the extension but the BINARY keeps it as `_img`. TFTP serves
  /srv/tftp; atftpd must be running BEFORE tftpboot.
- U-Boot env does NOT persist ipaddr/serverip across sessions — set
  `ipaddr <DEVICE_IP> serverip <DEVICE_IP> netmask 255.255.255.0
  gatewayip <DEVICE_IP>` before flashing. `reboot` is NOT a U-Boot
  command — use `reset`.

### Big-storage architecture: loop-mounted ext4 images (same night)
- Partition survey: /cusdata 1.2GB (1.1GB free, mounts **RO** — needs
  `mount -o remount,rw`), /OAD 555MB (513MB free, RW), /Customer 143MB
  (95% full). `/` is squashfs RO — no /media, cannot create mountpoints
  at top level; `/home` exists (empty) and accepts mounts.
- **Kernel has NO MD/RAID and NO device-mapper** (/proc/mdstat absent,
  no dm in /proc/misc) — RAID-across-images impossible. Loop IS
  supported (/dev/loop0-9, loop-control, busybox losetup, /sbin/mke2fs
  real e2fsprogs!). /dev is RO (no /dev/zero — use /dev/urandom ~35MB/s
  or sparse `dd seek`).
- Created on TV: `/cusdata/chiq.img` = 1GB ext4 (loop→`/home`,
  contains `chiq/` + `media500/` dirs) and `/OAD/chiq500.img` = 500MB
  ext4 (→`/home/media500`). Both NON-sparse per user request.
- `/home/chiq/` = full copy of our toolkit (29 items, 12MB): irserv,
  bindshell, dropbear+keys, sshd/ tree, all tools (dfb2i, ev*, tv*,
  apm*, audhw, iptables, netfilter.sh...). `/home/media500/clair.mp3`
  = permanent media store (was /tmp, died on reboot).
- **FastLogo.sh rewritten** (backup FastLogo.sh.bak): waits /cusdata +
  /OAD mounts → `remount,rw` both (cusdata is RO by stock!) → losetup -f
  + mount images (3 retries) → `pick()` helper prefers /home/chiq,
  falls back /Customer per-file → same services as before.
- `sshd/start.sh` now SELF-LOCATING (`BASE=${0%/*}` — busybox has NO
  dirname applet, `cd --` also failed; `${0%/*}` works). Deployed to
  BOTH /home/chiq/sshd/ and /Customer/sshd/.
- `/Customer/irserv_keys.json` stays THE config (absolute default path
  in irserv — one source for both copies). /home/chiq copy removed.
- Verified after reboot: loop0→/home, loop4→/home/media500 mounted by
  FastLogo; irserv pid from /home/chiq; bindshell :2323; dropbear
  :22 from /home/chiq (SSH key+pass+bash OK); vendorblock hosts OK.

### /Customer cleanup (post image-mount)
- Removed all duplicated tools from /Customer (audhw, dfb2i/dfb2_60
  mires, ev*, tv*, apm*, iptables 2.5MB, dropbearkey...): they live in
  /home/chiq now. /Customer = minimal fallback only: bootlogo/
  FastLogo.sh, bindshell, sshd/, dropbear+host keys, irserv,
  irserv_keys.json, directfbrc, vendorblock.sh, netfilter.sh.
- 95% -> 89% used (15MB free). Stock app .img files (NETFLIX 69MB,
  YTTV 45MB) are the real space hogs — untouchable.
- irserv_keys.json commands now point to /home/chiq/dfb2i (mire only
  exists there). irserv hot-reloads JSON per keypress — no restart.

### sshd/start.sh ensure() bind-mount stacking bug (fixed)
- `/etc/hosts` is a symlink -> `/Customer/hosts`: `mount --bind` lands
  on the RESOLVED path, so `grep " /etc/hosts " /proc/mounts` never
  matched -> ensure() re-bound every 10s -> 30+ stacked bind mounts
  (visible as repeated /dev/loop0 lines in df). Harmless but leaky.
- Fix: check `grep -qE " /etc/hosts | /Customer/hosts "` (both names).
  Busybox has NO `seq`, NO `dirname` — use `${0%/*}` and POSIX loops.
  Killing the orphaned watcher: `ps | grep start.sh` -> kill pid,
  relaunch script (old code stays in memory otherwise).

### phoneblock: stock phone-home blocker (same night)
- Goal: kill external connections of INTERNAL stock services while
  keeping internet + LAN for us. Kernel has NO owner match
  (`xt_owner` module absent) -> per-uid iptables impossible.
- `tools/phoneblock/phoneblock.c` (~250 lines, static ARM): every 5s
  parses /proc/net/tcp, maps socket inodes -> pids via /proc/*/fd,
  classifies owner as STOCK if uid!=0 (all service accounts) OR
  uid==0 with exe under /applications//mslib/. External destinations
  only (private/loopback/link-local/multicast skipped, TCP only,
  remote port 53 skipped) -> `iptables -A PHONEBLOCK -d ip -j DROP`.
- Verified live: caught 54.251.233.137 (AWS/cloud, telemetry) and
  198.38.121.146 within seconds of boot; SYN_SENT stock conns die,
  LAN + our SSH unaffected. Deployed to /home/chiq AND /Customer
  (fallback), iptables restored to /Customer (2.5MB) for fallback.
  FastLogo.sh launches `"$(pick phoneblock)"` -> per-file fallback.

### Ctrl+C broken in dropbear sessions -> ttylink VINTR emulation
- Kernel has NO devpts/pty support at all (/proc/filesystems lacks
  devpts, mount devpts -> "No such device", no legacy ptys) ->
  ttylink-ng runs shells over plain pipes, so '^C' arrived as a
  literal 0x03 byte and no SIGINT was ever generated.
- Fix in analysis/ssh/sshd/ttylink.c: child does setpgid(0,0); input loop
  strips 0x03 bytes and kill(-child, SIGINT) per byte (a real tty's
  ISIG would eat the byte). Verified: `while true;do echo tick;sleep
  1;done` stops cleanly on Ctrl+C, prompt returns.
- NOTE: dropbear has `/Customer/sshd/ttylink` HARDCODED (strings in
  binary) -> the /Customer copy is the one that runs even when the
  image is mounted; both copies updated anyway (md5 f2c27384).
  Existing sessions keep the old ttylink -> reconnect to get fix.

### ttylink v2: virtual termios stack (ioctl emulation)
- Kernel has no pty support at all, so dropbear pipe-mode shells got
  plain pipes: no termios ioctls (ENOTTY), no ISIG, no line discipline.
- v2 architecture (analysis/ssh/sshd/):
  * termshim.so - LD_PRELOAD'ed into the child by ttylink (env
    LD_PRELOAD + TL_FD=ctl pipe fd). Intercepts TCGETS/TCSETS*/
    TIOCGWINSZ/TIOCSWINSZ, keeps a virtual termios, reports every
    change to ttylink ('T','L',type,len hdr + payload).
  * ttylink applies the reported termios: ISIG (^C/^\/^Z ->
    SIGINT/SIGQUIT/SIGTSTP to child pgrp), IXON (^S/^Q), ICRNL,
    full ICANON editing (VERASE utf-8 aware, VKILL, VWERASE,
    VREPRINT, VLNEXT, VEOF) + ECHO emulation; non-canonical bytes
    pass through (bash readline raw mode). Output honors OPOST/
    ONLCR/ONLRET/OCRNL/OLCUC. Falls back to v1 dumb mode if the
    .so is missing.
- TV constraints discovered:
  * userland is SOFT-FLOAT EABI + glibc 2.18 -> .so must be built
    -mfloat-abi=soft (hard-float rejected by ld.so) AND freestanding
    (-nostdlib, raw svc 0 syscalls, own memcpy/memset, environ via
    dynamic symbol) because libc 2.18 lacks dlsym@2.34 AND does not
    export cfsetispeed/cfsetospeed (their JUMP_SLOTs made preload
    fail). Build: analysis/ssh/sshd/build.sh (+ softinc/gnu/
    stubs-soft.h stub for missing soft-float headers).
  * -fno-builtin REQUIRED: gcc turned our memset loop into a
    recursive call to itself -> stack overflow segfault.
  * bash (/tmp/b) and busybox are STATIC -> LD_PRELOAD never applies;
    they keep ttylink's default cooked termios (ICANON|ISIG|ECHO),
    which is the correct dumb-terminal emulation for them. stty
    still says "Inappropriate ioctl" on static busybox - cosmetic.
    Dynamic children DO get the shim and their termios is honored.
- Deployed: /Customer/sshd/{ttylink,termshim.so} +
  /home/chiq/sshd/{ttylink,termshim.so}. ttylink md5, termshim.so
  md5 24ff8114. dropbear hardcodes /Customer/sshd/ttylink.

### ttylink v2 fix: dumb-pipe fallback restores TAB completion
- Symptom: TAB/autocompletion dead in SSH. Cause: bash (/tmp/b) is
  STATIC -> LD_PRELOAD/termshim never loads -> no ctl reports ->
  ttylink stayed in default ICANON mode -> TAB (0x09) buffered until
  Enter instead of reaching bash immediately (v1 forwarded raw).
- Fix: poll timeout 300ms waiting for first ctl record; if none
  arrives the child tree is static -> shim_mode=0 -> v1 dumb-pipe
  semantics (passthrough + 0x03->SIGINT + ONLCR). Dynamic children
  that DO report termios keep full emulation. Deployed md5 da3d78ed.
- NOTE: ttylink is hardcoded /Customer/sshd/ttylink in dropbear;
  "Text file busy" on redeploy -> write /tmp + mv (new inode).

### Cold-boot incident (resolved): partial_partition=OFF
- Symptom: cold boot -> MBOOT "Panle is not ready" loop, never
  reached kernel; U-Boot bootcmd (broken-by-design `mmc read.p...;
  ; ; bootm`) then failed "can't get kernel image" (KL on eMMC is
  ciphertext - secparts/KL.bin == readKL capture, NOT uImage; only
  KL_pristine.bin/bootKL decrypts it).
- Root cause: env var partial_partition had reverted to OFF (same
  as Nov-13 incident - MBOOT needs it ON to mount panel/cusdata
  partitions). Something reset env (MPOOL env backups mechanism).
- Fix applied at U-Boot: setenv partial_partition ON + saveenv,
  then manual sequence panel_pre_init;SecureInit;readArmFw;
  readOptee;readKL;panel_post_init;bootKL -> Linux booted, all
  services up (loop images, phoneblock, sshd, irserv, bindshell).
- TODO: bootcmd env may be truncated ("panel_pre_init") from an
  earlier setenv where ';' split commands - verify next U-Boot
  session; normal boot bypasses U-Boot anyway.
- "timemanager" = /mslib/libtimermanager.so + libtimemanagerservice.so
  (MStar middleware, dlopen'ed on demand, ITimerManagerService binder
  iface) - research ongoing for phone-home bypass.

### envfix: persistent partial_partition=ON guardian (2026-12-03)
- Why: partial_partition flips OFF during boot (MBOOT contains
  DisablePartialAuthentication/EnablePartialAuthentication doing
  setenv+saveenv, plus BrickTerminator backup_env/RestoreEnv that
  snapshots env into MPOOL @ +0x1e0000/+0x1f0000). OFF at cold boot ->
  cusdata not mounted -> "Panle is not ready" warmboot loop.
- Env block format (verified): FOUR copies total, all inside the
  MPOOL eMMC partition (p2 @ 0x500000): live pair @ 0x674000/0x684000
  (= MPOOL 0x174000/0x184000) + rescue pair @ 0x6E0000/0x6F0000
  (= MPOOL 0x1e0000/0x1f0000, what BrickTerminator RestoreEnv can
  restore FROM). Each copy = crc32(4B LE) + data(0xFFFC), stride
  0x10000. Data = "name=value\0" entries zero-padded. CRC = zlib
  crc32 over full 0xFFFC data area. Linux access: /dev/mmcblk0 node
  (b 179 0).
- tools/envfix/envfix.c: parses all 4 copies (2 regions x 2), verifies stored CRC,
  round-trip serialization check (aborts if vars don't reproduce
  byte-exact), rewrites partial_partition=ON preserving all other
  vars/order, recomputes CRC, backs up original 0x20000 to
  /home/chiq/envfix_backup.bin, writes both copies. --check = RO.
  Static ARM, tested locally against real dump (OFF->ON fix verified,
  new CRC == original 0x078316dc when value already ON).
- Deployed: /home/chiq/envfix + /Customer/envfix; device node
  /home/chiq/mmcblk0 (persistent ext4) + /tmp/devx fallback.
- FastLogo.sh: creates mmcblk0 node, runs envfix once + watchdog loop
  every 60s (log /tmp/envfix.log). pick() fallback -> works without
  /home image too.
- envfix v2 patches ALL FOUR copies (live + rescue pairs) - a stale
  OFF rescue backup could otherwise re-poison the live env via
  BrickTerminator RestoreEnv. Verified on TV: --check reads all 4,
  all CRC ok, all ON. Local test: OFF->ON on all 4, CRCs recomputed
  match originals.
- Env backups saved: analysis/env/backups/emmc_env_0x674000_20261203.bin
  + mpool_envbackups_20261203.bin.
- NOTE: fw_env.c (u-boot tools/env) NOT usable - its write path does
  MTD ioctls (MEMERASE) that fail on eMMC block device, and its
  redundant-env layout expects crc+flags+data which does NOT match
  this MStar format (crc+data only, no flags byte).

### envfix v3: db_table=1 enforcement (read-only dbtable)
- Root cause of panel-record corruption found in SDK sources
  (MstarApp/src/bootlogo/MsBootLogo.c do_dbtable_init): env
  `db_table` absent or 0 -> write_dbtable() REBUILDS the panel/logo/
  music record into MPOOL every call; db_table=1 -> read_dbtable()
  (no writes). Live env pair had NO db_table var -> write path was
  armed; rescue pair already had db_table=1.
- envfix now enforces REQUIRED_VARS = {partial_partition=ON,
  db_table=1} on all 4 copies; missing vars are APPENDED (round-trip
  check still guards existing vars). Deployed + executed on TV:
  live pair patched (db_table=1 added, crc f164f531), rescue pair
  already OK. --check rc=0 on all 4. Backup /home/chiq/envfix_backup.bin.
- Effect: write_dbtable can no longer trigger via env -> MPOOL panel
  record frozen -> Nov-13 corruption vector closed. Only remaining
  trigger = explicit manual `dbtable 1` at U-Boot (documented, avoid).

### uartlog: UART logging library for our services (Dec 3)
- Goal: live-debug our apps on the UART cable. Each service logs
  colorized timestamped lines to /dev/ttyS0 (console=ttyS0,115200).
- tools/uartlog/uartlog.h = header-only lib: ulog_init() +
  ulog(tag,fmt,...)/ulogc(bg,tag,fmt,...). Format per line:
  ESC[48;5;N m ESC[K (full-width bg bar) + black timestamp [HH:MM:SS]
  [tag] msg + reset. Palette UL_BG_* : rose(default)/cyan/yellow/
  green/purple/orange/blue/red. No-op if ttyS0 unavailable.
- tools/uartlog/ulog.c = CLI for shell scripts: `ulog [-b color]
  <tag> <msg...>` (colors: rose cyan yellow green purple orange blue
  red or raw "48;5;N").
- Wired: FastLogo.sh emits a colored banner per service at boot
  (ul() wrapper no-ops if ulog missing -> failback safe). phoneblock
  logs startup (orange) + every new DROP IP; envfix logs only on
  action (fix/abort/write-fail, rose - no 60s spam); irserv routes
  its whole logmsg() to UART cyan.
- Deployed: /home/chiq + /Customer for ulog/phoneblock/envfix/irserv;
  FastLogo.sh updated. Verified live: colored bars visible on UART.

## TimerManager "Fail to connect" — RESOLVED (not a network issue)

- `/mslib/libtimermanager.so` + `libtimermanagerservice.so` are **Binder
  IPC libs**, not a daemon: `mstar.ITimerManagerService` is hosted inside
  **tvos** (`TimerManagerService::instantiate`, pid under svcmgr).
  chicken is the CLIENT ("Fail to connect to TimerManager service.").
- Local IPC only — phoneblock cannot block it. The error is a **boot
  race**: chicken connects before tvos finishes service instantiation,
  then retries/succeeds.
- The on-screen error seen during the cold-boot incidents was a
  *symptom* of `partial_partition=OFF` (missing cusdata/panel data →
  degraded tvos/chicken init), not an independent fault. envfix covers it.
- Verified live: tvos pid running under svcmgr, 0 TimerManager errors
  in /tmp/db.log, chicken (MSystem::Run) sleeping normally.
- No bypass needed — nothing to bypass. If it ever wedges, restarting
  tvos via svcmgr re-registers the service.

## partial_partition OFF flip — ROOT CAUSE IDENTIFIED (SDK source)

Source: `analysis/sdk/mstar-mboot/MstarApp/src/secure/MsSecureBoot.c`
(strings in MBOOT.bin match verbatim → same build).

Boot flow (`FileSystem_Authentication`, runs every boot):
- Authenticates only `{"RFS","MSLIB","APP"}` — stock signed partitions,
  NOT our mods (customer/cusdata are not in the list).
- `partial_partition=ON` → `IsDoingPartialAuthentication()` TRUE →
  `IsImageRight()` checks only ONE **random** sub-image per partition
  (`partition_num = getRandNum() % numOfSubImage`) — fast boot.
- `OFF`/absent → checks ALL sub-images (full auth).
- On `Secure_doAuthentication` failure (RSA verify + SHA256 memcmp of
  the image bytes read back from storage):
  `DisablePartialAuthentication()` → `setenv OFF` + **`saveenv`**
  (persists!) → return -1 → `Secure_HaltCPU()` (boot_error.jpg + hang).
- After all partitions pass → `EnablePartialAuthentication()` → ON.

So the OFF flip = a **transient authentication failure** on a randomly
picked sub-image: bad eMMC read (this 4 GB chip is old), DMA/cache
glitch, or RSA-engine hiccup — NOT a software trigger we control.
Once OFF is saved, the next boot's panel/cusdata mount path breaks
("Panle is not ready") → warmboot brick loop until env is repaired.

envfix remains the correct mitigation (repairs all 4 env copies post-
boot). There is no user-side way to prevent the transient failure;
the only stronger fix would be patching MBOOT (signed — not feasible).

## MMPlayerService client path — major progress (video decode via service)

Goal: play video into our own surface via the stock MMPlayer stack.

Architecture discovered:
- chicken movie playback = `MSrv_MediaBrowser` (libmsrv_mmbrowser_ipc,
  linked) -> `MSrv_MediaFilePlayer` -> `MSrv_MM_PlayerInterface`
  (libmsrv_mmplayer_ipc.so, binder transport) -> `mstar.mmplayer`
  binder service hosted inside **tvos** (it dlopens
  libmsrv_mmplayer_ipc.so).
- tvos ALSO hosts the legacy AppIpc/shm `MMPlayerService`
  (libmmplayerservice.so) used by gst `mdmp`/`playbin2` — same backend
  (vdplayer/mmsdk), same service log prefix.
- gst path works up to `MM_CreateMediaItem`:
  `filesrc ! typefind ! mdmp` crashes in `prebufferSpy` unless a
  `playbin2` ancestor exists; `playbin2 uri=file://...` reaches PLAYING,
  service accepts client (`MM_Initialize OK`), then fails:
  `[ERR][PT_Display_InitializeEx] InitializeDisplayPath FAIL` ->
  `MM_CreateMediaItem Fail: Invalid argument` (was ENOENT once).
- Root cause candidate: `PT_Display_InitializeEx` (libmmsdk_porting,
  runs in tvos) calls `MSrv_Control::GetCurrentInputSource()` and
  requires STORAGE(34) or RVU(41). tvos's per-process MSrv_Control
  mirrors the SYSTEM input source, which chicken sets to STORAGE via
  `TvManager::setInputSource` (binder `mstar.TvManager`) when entering
  the media file selector (call site inside
  `DMPFileSelectorFrame::ProcessDMFileSelectFrameEvent`). Our gst
  client never sets it -> display path init fails -> CreateMediaItem
  fails downstream.
- EINVAL is probably a cascade of the same display-path failure, not a
  media-info problem: service `Client::MM_CreateMediaItem` just
  forwards ST_MEDIA_INFO to `MSrv_MM_PlayerInterface`.

Tool built: `tools/setsrc/` — calls `TvManager::setInputSource(int)`
via dlopen (TvManager ctor + binder). First version HUNG (no binder
threadpool -> TvManager::connect() registers ITvManagerClient, service
may call back synchronously -> deadlock -> WDT reboot). v2 adds
`ProcessState::self()->startThreadPool()` + step prints. UNTESTED.

Pending test sequence (when TV usable):
1. `setsrc 25` (HDMI3, sanity: prints current source, binder works?)
2. `setsrc 34` (STORAGE)
3. `gst-launch playbin2 uri=file:///Customer/usb/sda1/test.mp4`
4. `setsrc 25` restore
Watch: does screen show video (probably on TV's own display path, not
our DF surface yet — window/rect still to be specified via
MM_SetDisplayRectangle or UN_MM_INTERFACE_INIT).

Open questions:
- Does EINVAL persist after input source fix?
- Which surface does the service render into by default (full screen?
  does it need SetDisplayRectangle/window handle)?
- Chicken's `MM_Interface_Init(UN_MM_INTERFACE_INIT)` /
  `ST_MEDIA_BROWSER_INIT` struct layout not yet RE'd (large Init in
  libmsrv_mmbrowser_ipc) — may carry the DF window/native window id.

## 2026-12-04 — video display path cracked: dfbvideosink "surface" property

- Working decode confirmed: with chicken's USB **file selector** open
  (system input source = STORAGE), `gst-launch playbin2
  uri=file:///Customer/usb/sda1/test.mp4` decodes fully
  (init-ok/playing-ok/decode done/EOS) — audio heard, no image.
- `libgstmdmp` `mdmp` element: decoder-style, src pads `video_src`
  (video/x-raw-yuv ANY) + `audio_src` (audio/x-raw-int). playbin2
  autoplugs `dfbvideosink` (only videosink on the box).
- `dfbvideosink` (custom MStar, libgstdfbvideosink.so, Thumb-2) has a
  **`surface` GObject property = gpointer = IDirectFBSurface***
  (g_value_get_pointer, stored at obj+0x1f0). When set, the sink Locks
  it and memcpy's decoded frames into it ("memcpy to an external
  surface subsurface"), so **the surface pixel format must match the
  negotiated caps fourcc** (I420/YV12/NV12/NV21/NV16/YUY2/UYVY/ARGB
  all mapped to DSPF_*).
- Without a foreign surface the sink creates its own window on the
  video-capable layer (log: "layer 2 Gwin") which sits BEHIND the
  chicken DF UI -> audio OK, image invisible. That is why nothing
  showed.
- `MDMP_SetDisplayRectangleEx` works (verified X/Y/W/H reaching
  service) but positions the SERVICE-side plane, not the gst client
  path — irrelevant once frames go to our surface.
- `rect-video-mute` defaults TRUE on mdmp; `media-type-hint` Movie=2,
  `app-type-hint`/`apptype-hint-string` exist (values still unknown).

Tool built: `tools/dfbplay/` — playbin2 + PAUSED autoplug discovery of
`mdmp0`/`dfbvideosink0`, reads negotiated caps (width/height/fourcc)
from the sink pad, maps fourcc->DSPF_*, creates OUR OWN DF window +
surface at (x,y) on a selectable layer (auto order 2,0,1,3..15),
Injects the surface into the sink via `surface` prop, then PLAYING.
Usage: `dfbplay <uri> [x y] [layer] [pixfmt]`. UNTESTED on TV.

## Dec 5 — dfbplay validated end-to-end (service display path)

The `dfbvideosink surface=` injection turned out to be a dead end for
YUV->RGB: the sink only memcpy's raw frames (no colorspace conversion),
and DF cannot scan out I420 anyway. The WORKING architecture:

- `video-sink=fakesink` (env DFBVID=fakesink) discards gst frames; the
  decoded video is shown by the SERVICE display plane instead, placed at
  our coordinates via mdmp props `rect_x/rect_y/rect_width/rect_height/
  rect_set` + `rect_video_mute=0` (set for the first ~2 s of playback).
- Our own DF window stays on top as the overlay UI layer.
- `MM_CreateMediaItem` is refused unless system input source == STORAGE
  (34): dfbplay reads/restores it through TvManager. GOTCHA:
  `TvManager::setInputSource*` are STATIC — first arg is the source
  value, NOT a `this` pointer (passing an object ptr gave "value too
  high"). dfbplay saves `getCurrentInputSource()`, switches to 34 before
  pipeline start, restores it on exit and on SIGINT/SIGTERM.
- mdmp never posts a bus EOS (it renders via the service); end-of-stream
  is detected by polling playbin2 position vs duration
  (gst_element_query + GST_FORMAT_TIME) every ~500 ms.
- File location is irrelevant to the service as long as the path is
  readable (`/home/media500/test.mp4` works; USB stick not needed).
- Verified: 3/3 consecutive runs clean, rect 640x360@100,100 and
  1280x720@0,0 both smooth, EOS -> setInputSource(25) -> "good bye".
- UART noise during playback ([VIDEO][DEBUG] getVideoDelay / "Update
  FW_DS zoom info" / DS:ADDR=0x88CD700 scaler writes) is stock tvos
  debug logging, not an error.

## Dec 5 — Native PIP/POP boot-provisioning audit

Read-only live inspection and static comparison established that the native
PIP path cannot be safely revived by calling an exported XC or Binder method.

- Active `/config/mmap.ini` reserves primary VDEC bitstream
  (`0x08c00000`, `0x01000000`), primary VDEC framebuffer (`0x09c00000`,
  `0x0ac00000`), and `XC_MAIN_FB` (`0x38f82000`, `0x05800000`), but has no
  `E_MMAP_ID_XC_SUB_FB`, `E_MMAP_ID_XC_SUB_FRCM_FB`,
  `E_MMAP_ID_VDEC_SUB_FRAMEBUFFER`, or `E_MMAP_ID_VDEC_SUB_BITSTREAM`.
- Reference `PIP_ENABLE=1` code fills XC init-data SUB fields from those
  MMAP identifiers, tests `u8MaxWindowNum >= 2`, then initialises both
  windows before source switching.  It also routes `EnablePipMM(main, rect)`
  as `EnablePipTV(main, STORAGE, rect)` through pair-policy, PQ/DMS, player,
  and teardown logic.
- TVOS maps the deployed PipManager client/service, Control, and MStarSDK
  libraries.  PipManager exposes a complete Binder surface
  (`enablePipMm/Tv`, `enablePopMm/Tv`, disable/query/window methods), while
  the deployed Control library has no exported high-level PIP/POP control
  entry points.  Low-level `libapiXC.so` still exports SUB APIs, but XC is
  exclusively open in TVOS.
- The source SDK tree is a useful behavioural reference, not a build match:
  its default configuration itself sets `PIP_ENABLE=0` and
  `TRAVELING_ENABLE=0`.  It cannot be copied into the deployed firmware
  without an exact product configuration, generated memory map, ABI audit,
  and boot integration.

No PIP activation test was run.  It would violate the known-safe boundary:
the previous SUB-window test panicked because the exact required resources
are absent.  See `analysis/video_display/PIP.md` for the resulting strategy
decision.

## Dec 5 — mmap.ini ownership and reservation chain confirmed

Read-only source, binary, and live-kernel inspection separates the two
different uses of `mmap.ini`:

- **MBoot is the boot-time parser and layout authority.** Its MStar source
  (`MstarApp/src/MsMmap.c`) mounts `CONFIG`, reads `mmap.ini`, and parses
  the `E_*_ADR` / `E_*_LEN` definitions.  Its environment code can convert
  `E_LX_MEM` and `E_LX_MEM2` into `LX_MEM` and `LX_MEM2` boot arguments.
  The running unit has exactly those arguments:
  `LX_MEM=0x5400000` and `LX_MEM2=0x37100000,0x21e00000`.
- **Linux does not parse the text file.** The stock kernel has
  `LX_MEM_setup` and `LX_MEM2_setup` handlers and accepts the boot-supplied
  RAM banks.  Its MStar MIOMAP/MPOOL/SYS and Utopia drivers provide the
  physical-memory mapping and media-buffer mechanisms used after boot.
- **TVOS parses the file only as metadata.** `/config/libMMAPInfo.so`
  exports `MMAPInfo::Init`, `MMAPFileParser`, and `get_mmap`; its parser
  returns the static physical addresses for TVOS/MStarSDK.  The MMSDK
  `PT_MMAP_Initialize` path performs the same lookup.  Neither reserves
  RAM or changes the kernel map.
- **"U-Boot" is not a separate runtime owner here.** MBoot is the
  MStar/U-Boot-derived boot component that performs the relevant work;
  ordinary U-Boot environment edits cannot add a post-boot XC/VDEC region.

The VDEC primary buffers are below the Linux RAM banks, while the active
`XC_MAIN_FB` range (`0x38f82000`, `0x05800000`) falls inside the visible
`LX_MEM2` System-RAM bank.  `/proc/iomem` does not expose a distinct XC
child reservation there.  That range therefore must be treated as an
already-owned fixed MStar media region, not as free RAM: ownership/mapping
is mediated by the vendor kernel stack and existing TVOS XC instance.

An LD_LIBRARY_PATH/LD_PRELOAD or private `mmap.ini` overlay could only
spoof a lookup result.  It cannot create a MBoot layout, establish kernel
ownership/CMA state, re-run the singleton XC initialisation, or compile in
the `PIP_ENABLE` Control lifecycle.  Supplying an invented SUB address
would risk DMA into kernel pages or an existing media region; VDEC may also
reject it because its allocator requires registered/CMA-backed buffers.
Consequently, a temporary userspace overlay is not a safe or sufficient
route to native PIP.  No files on the TV, eMMC partitions, firmware, or
runtime services were modified during this audit.

## Dec 5 — Custom PIP: mdmp/appsink is a control path, not VPU frame export

The custom VPU-to-GPU PIP direction remains valid, but `mdmp` is not its
frame provider. Ghidra analysis of `libgstmdmp.so` found that its
GStreamer source-pad path allocates capped synthetic buffers and pushes
them with `gst_pad_push`; it does not map a VDEC frame buffer or transfer
a hardware-surface descriptor. That explains why `mdmptap` sees only two
I420 preroll/notification buffers instead of a video-rate stream.

`libgstdfbvideosink.so` does not implement a separate MStar frame-receive
mechanism. Its `show_frame` path accepts the same normal `GstBuffer` and,
when given a foreign DirectFB surface, locks it and copies the buffer with
`memcpy`. Changing the sink cannot export frames that remain inside the
MMPlayerService display path.

A control experiment rebuilt `mdmptap`, deployed it only to `/home/chiq`,
and ran it with `NOSWITCH=1`, no TVOS RAM patch, and no physical-memory
operation. With HDMI3 unchanged, `MM_CreateMediaItem` was refused and
appsink received zero buffers; the process exited cleanly and the kernel
log had no panic/OOPS/segfault marker. This proves the current service
client remains admission-coupled to source/display state while preserving
the primary HDMI path.

The Mali-470 stack advertises `EGL_KHR_image`, `GL_OES_EGL_image`,
`GL_OES_EGL_image_external`, `EGL_MST_platform_directfb`, and the private
`EGL_MST_image_native_buffer`; its build is explicitly a DirectFB/DMA-BUF
variant. These capabilities do not yet provide zero-copy because mdmp does
not yield a compatible native-buffer descriptor. The next target is the
service/vdplayer presentation callback or a supported VDEC/CMA frame API.
Do not start the reusable PIP library before that producer and its buffer
lifetime are validated.

## Dec 5 — MMPlayer buffer-info IPC is metadata only

Static Ghidra tracing established the complete route for
`MM_GetVideoDataBufferInfo`: MMPlayer client -> Binder transaction `0x18` ->
TVOS `MSrv_MM_PlayerInterface` -> `MMSDK_ES_GetDataBufferInfo`. The client
sends only an item identifier and selector; the reply is one `int32` value
and a status code. The service limits selectors to values below 20. This ABI
has no buffer descriptor, fd, EGL/DirectFB object, fence, or lifecycle
operation, so it cannot directly export decoded frames to the Mali GPU.

The selector semantics and player implementation remain under static
analysis. No query was sent to the TV: a scalar that happens to resemble an
address would not authorise physical mapping or establish buffer ownership.

`libvdplayer.so` provides corroborating evidence: its normal state machine
calls `MApi_VDEC_EX_GetDecFrameInfo` and `MApi_VDEC_EX_GetDispFrameInfo`,
then records only presentation metadata in service state. It does not hand a
frame object to a client. `libapiVDEC.so` nevertheless exports V2 frame-info
operations alongside explicit release, capture, and display functions. That
direct API family is now the primary static RE target; it must use its own
initialised buffers and release protocol, never a service-owned frame.

The direct VDEC path now has a concrete ownership lead. V2
`GetDispFrameInfo` builds a caller descriptor from the HVD/MVD/MJPEG backend;
V2 `ReleaseFrame` verifies stream, buffer index, and frame identity, tracks
references, then invokes the appropriate hardware free-frame call. The
missing pieces are V2 frame acquisition, descriptor layout, cache/import
semantics, and successful independent decoder initialisation. No live VDEC
API call or frame mapping was performed.

## Dec 5 — VDEC V2 requires CMA-owned shared memory before frame work

`MApi_VDEC_EX_V2_Init` was rechecked against `libapiVDEC.so`: its first
argument is the SDK `VDEC_EX_V2_StreamId *`, with the packed id at offset 4.
The former interpretation that the signature was incompatible with `sid *`
was incorrect. The actual blocker is the allocation context: the initializer
sets up VPU tasks and calls `MsOS_PA2KSEG1`, so the CPU/VPU shared region must
be allocated and registered for this process, not merely named by a fixed PA.

`MApi_CMA_Pool_Init` in `liblinux.so` is the candidate supported mechanism.
It uses `/dev/cmapool` ioctl `0xc0285000` and registers a successfully mapped
pool with `MsOS_MPool_Add_PA2VARange`; `GetMem`/`PutMem` use
`0xc0205002`/`0xc0185003`. This is the correct category of mechanism for a
future standalone VDEC allocator. Pool selection and the complete request
layout are still incomplete, so no call was made on the TV.

The V2 frame acquisition descriptor used by the library is packed to 42 bytes
and carries `private_data` at offset 34 plus `queue_index` at offset 38.
`ReleaseFrame` validates both against the acquired stream. A native Mali image
needs a different, private versioned descriptor and does not accept a VDEC
frame record directly. These findings rule out raw PA import and any attempt
to release a service frame.

## Dec 5 — CMA pool ABI is recoverable; standalone ownership is not yet proven

`liblinux.so` defines the observed `/dev/cmapool` request envelopes: INIT
`0xc0285000`/40 bytes, GET_MEM `0xc0205002`/32 bytes, PUT_MEM
`0xc0185003`/24 bytes, and RELEASE `0x40045004`/4 bytes. Init copies a
returned pool handle to caller offset 28. With its map flag set, it maps the
returned pool range and registers it through `MsOS_MPool_Add_PA2VARange`; the
matching release removes that mapping and unmaps it. GetMem always requests
`0x1000` alignment and exposes a returned driver word only when its result
flags carry bit 2.

Those facts are insufficient to make an allocation safe. The stock driver
source is not present, so the pool ID namespace, flag meanings, output-word
meaning, allocation ownership, and cache synchronization rules remain
unknown. In particular, the returned word is not proven to be a PA or a CPU
mapping. The wrapper supplies no per-allocation cache maintenance.

The stock VDEC module confirms that its dynamic-CMA lifecycle is driver-led:
it receives allocation/release data from HVD/MVD callbacks and uses internal
buffer classes 1 (main) and 3 (backward). These are not demonstrated
`/dev/cmapool` pool IDs. Thus direct CMA wrapper calls cannot currently be
used to cure `ES Reader Check timeout`; they could create an unrelated or
incorrectly synchronized allocation. An offline-only ABI checker now asserts
the recovered layouts and request marshalling; it has no device I/O. No
hardware test, allocation, VDEC init, MMPlayerService access, or physical
mapping was performed.

## Dec 6 — public MStar source corpus and CMA headers located

The Amazon OSS kernel organisation was enumerated. Its T31 repository is the
primary public M7322/Linux 4.9 reference: it contains the exact M7322
Supernova/Utopia2K configuration, `hal/m7322`, M7322 DTS variants, and the
complete `drv/cma_pool/mdrv_cma_pool.c`. It also contains JVC
`MTCMSD6886` DTS overlays, a strong MSD6886-family lead rather than a CHiQ
board match. T22, T1, and MT9022 source trees were collected locally only for
cross-generation comparison and are excluded from Git/publication.

T31 omits the private CMA headers, but T22 Linux 4.9 supplies
`mdrv_cma_pool_io.h` and `mdrv_cma_pool_st.h`. Their New-Utopia 32-bit
`cma_heap_info` (40 bytes), `cma_alloc_args` (32 bytes), and
`cma_free_args` (24 bytes) layouts derive the same ioctl values and word
positions observed in target `liblinux.so`. This upgrades the CMA wrapper
layout to a strong ABI match. It does not show the target's dynamically
configured heap IDs, VDEC callback installation, or cache/VPU handoff, so it
does not unblock an ES Reader retry.

The central index and confidence-ranked subsystem reports are in
`analysis/research/source_inventory/`. This was a static collection and
comparison only: no TV connection, test, firmware change, or source build
occurred.

## Dec 6 — correction: stock kernel is Linux 4.9.44+, not 3.1.10

The source inventory initially confused the CHiQ firmware version with its
kernel version. `analysis/stock/kernel/KERNEL.md` is definitive: the target
reports `Linux version 4.9.44+ #2 SMP PREEMPT` built on 2020-06-24. Amazon
T31 is therefore a substantially stronger kernel-family comparison because
it is also Linux 4.9.44 with M7322/Supernova/Utopia2K configuration. It is
still not an exact CHiQ board/product build.

The inventory was corrected to distinguish actual C/assembly/header material
from Kconfig/Makefile-only directories. In the reviewed T31 branch, XC,
Dolby, and Utopia2K builtin are configuration-only; `ump` is empty. CMA,
MMA, MPool, IOMAP, GFLIP, MAD ALSA, SBoot AESDMA, OP-TEE loader, and vendor
Mali Bifrost contain real source, with their target relevance separately
ranked. No kernel compilation or TV interaction was performed.

## Dec 6 — independent PIP application starts at a safe ownership boundary

Created `tools/pip/` as a modular, fail-closed PIP application scaffold. It
has a strict CLI, an Annex-B H.264 parser, an application-owned CPU frame
queue with release callbacks, diagnostics, a DirectFB diagnostic overlay, and
a VDEC backend gate. The host self-test passed for parsing and queue lifetime;
the TV soft-float ARM build passed as well. No binary was deployed, no TV
operation was run, and the code has no direct CMA/VDEC/MIOMAP/XC/
MMPlayerService call.

`pip --input FILE --inspect` is limited to parsing. A normal input run checks
for SPS/PPS/VCL then fails closed before decoder initialisation. The optional
DirectFB `--overlay-test` only draws a neutral rectangle and has no video
frame or decoder state. This preserves HDMI/XC ownership and prevents a
repeat of the raw-carve-out and incomplete-CMA ES Reader failure. It is an
application architecture step, not evidence that standalone VDEC or VDEC to
Mali interoperability has been solved.

## Dec 6 — ES Reader static reconstruction identifies missing constructor state

The stock `libvdplayer.so` H.264 constructor was traced through the calls
immediately preceding `MApi_VDEC_EX_Init`. It gets a stream, conditionally
issues system preset `0x2202`, invokes internal wrapper selectors `0x300` and
`0x301`, then applies `SetControl(20, ...)`. The wrapper resolves `0x300` to
raw preset `0x2318`; it resolves `0x301` to raw preset `0x2319` only when an
auxiliary framework record is present. The actual target meaning of the two
later raw values is now identified as **legacy** `CAL_FRAMERATE` (`0x2318`)
and `SET_BUFFER_INFO` (`0x2319`), translated to V2 `0x2319` and `0x231a`.
Their target parameter layouts and lifecycle remain incomplete, so neither
may be replayed.

The same call site clears a 0x8d-byte init record and fills it with
`MsOS_VA2PA` results from framework-owned VA/size pairs: firmware/code share
one pair, while frame, bitstream, and driver-process fields use further
pairs. This is a material difference from the retired `vdecprobe`/`v2probe`
tests, which used fixed stock carve-outs and never established the framework
allocation owner, callback state, or CPU/VPU shared-record registration.

Target `utpa2k.ko` supplies another link: its V2 initialisation references
`_VDEC_EX_AllocateCMAActionCallBack` and registers it with mask `0x20000`,
identified in the public M7322 header as `E_VDEC_EX_EVENT_DEC_CMA_ACTION`.
The callback exchanges HVD/MVD allocation/release status and data with the
NDEC allocator. It is a driver-mediated lifecycle, not proof that an
application can select a CMA pool or recreate the callback by hand. The
enabling configuration, target command semantics, allocator owner, and
cache/shared-control protocol remain the blocking evidence. No hardware
test, allocation, or VDEC call was made.

## Dec 6 — offline application-owned I420 renderer passes

`tools/pip` now reads Annex-B input incrementally in 4 KiB blocks rather than
retaining a complete elementary stream. Its parser test covers every two-part
split of a fixture and incomplete/invalid NAL boundaries; its queue test
checks full-queue rejection and exactly-once caller release. The GLES2 path
uses three application-owned I420 planes, safe pitch packing, and a
full-range BT.601 shader. A host EGL pbuffer test compiled the same shaders,
uploaded synthetic Y/U/V planes, drew, and read back the expected neutral RGB
pixel. The soft-float ARM build also passed and has no VDEC, CMA, MPool, or
MMPlayer symbols. No binary was deployed or executed on the TV.

## Dec 6 — target GPU-overlay validation: application-owned I420 only

The independent `tools/pip` ARM binary was deployed only under
`/home/chiq/pip` and run using the established DirectFB/EGL library path. It
does not call VDEC, CMA, MPool, MIOMAP, XC, MMPlayerService, or source-switch
APIs. Its memory is either a bounded `malloc` I420 frame or a raw I420 file
read into that frame; all planes therefore belong to the process.

The target created the DirectFB diagnostic window and EGL 1.4 context, drew
and released each run cleanly. The results reported by the application were:

| Source / conversion | Size | Cadence | CPU | Result |
| --- | ---: | ---: | ---: | --- |
| synthetic I420, BT.601 full | 640x360 | unpaced 45.8 fps | 102.0% | clean |
| synthetic I420, BT.601 limited | 854x480 | unpaced 25.3 fps | 101.3% | clean |
| synthetic I420, BT.709 full | 1280x720 | unpaced 12.4 fps | 101.0% | clean |
| synthetic I420, BT.709 limited | 640x360 | paced 30.1 fps | 67.1% | clean |
| looping raw I420, BT.601 limited | 640x360 | paced 30.2 fps | 9.7% | clean |

The synthetic pattern uses colour bars, a horizontal grey ramp, and a moving
vertical marker, providing a visual check for colour conversion and
orientation. The raw sequence was generated off-target from an I420 test
source and was not committed. The initial incomplete `LD_LIBRARY_PATH` test
was rejected by DirectFB before window creation. No kernel panic, OOPS, or
segfault appeared in the post-run kernel-log checks. A read-only TvManager
query after the runs returned source `25`, confirming HDMI3 remained active.

An old `setsrc` executable was discovered to treat an omitted source argument
as default STORAGE(34), rather than as a query. It briefly selected source 34
and was immediately restored to HDMI3(25). `tools/setsrc` now has an explicit
`--get` query path, which was used for the final source check. Do not invoke
that tool without an explicit source or `--get`.

## Dec 6 — constructor allocation-record ownership is upstream of VDEC calls

Static disassembly of stock `libvdplayer.so` adds a precise ownership link.
Internal routine `0x43588738` accepts a non-null resource-record pointer in
`r0` and stores it in the constructor context at offset `0x324`. It performs
state validation only; it has no CMA/MMA call. It has two direct callers:
`0x4356c6d8`, which supplies an internal framework record, and `0x43576c54`,
which first passes a supplied record through `0x4357f8f0` and `0x4359e8a4`.
The former copies the record's address/length fields into framework state and
derives further subregions; it is consumption/registration, not allocation.

The H.264 constructor later reads this same `context+0x324` record to build
the `MApi_VDEC_EX_Init` structure through `MsOS_VA2PA`. The library import
table contains `malloc`, `realloc`, and `free`, but neither `MsOS_MMA_Alloc`
nor any `MApi_CMA_Pool_*` symbol. Therefore `libvdplayer.so` cannot itself be
the independent CMA provider; the record's producer remains in the upstream
media framework. This eliminates another unsafe hypothesis: fabricating the
record or replaying its consumer routines cannot establish VPU allocation
ownership, CMA callback registration, cache coherency, or release authority.

## Dec 6 — optimized raw-I420 GPU validation and VDEC upstream resource trace

The updated `tools/pip` renderer was built for the target only after its
offline parser/source and EGL tests passed with ASan/UBSan. It keeps texture
storage across frames, uses `glTexSubImage2D`, caches colour uniforms, uses
monotonic scheduling, rejects truncated raw I420 frames, and has no VDEC, CMA,
physical mapping, XC, or MMPlayerService operation.

Short application-owned BT.709 limited raw-I420 runs held 30.1/60.1 submitted
fps with zero late frames at 640x360, 854x480, and 1280x720. The 1280x720/60
run reported 39.3% CPU and 2.302/3.017/0.596/0.136 ms read/upload/draw/swap.
These are application submission timings, not panel-refresh proof. A bounded
640x360 unpaced run reached 142.3 submissions/s but increased RSS from 14.8
to 23.9 MiB in five seconds; unpaced high-resolution and 1080p tests were
therefore not run. Each process exited; HDMI3 read back as source 25, no PIP
process remained, and the kernel tail had no panic, OOPS, or segfault.

Static work also identifies an upstream framework resource stage.
`libmmsdk.so` uses `PT_MMAP_GetBuffer`; the target porting library returns
fixed 0x38-byte MMap metadata records. `libmmsdk` routine `0x450c806c` builds
an aggregate from those records and `0x450c8b74` releases matching slots.
This is not CMA allocation and has not been proven identical to the record
stored in `libvdplayer` context+0x324. The public Amazon T1 callback model
confirms that dynamic CMA additionally requires a proven pool handle, MIU
translation, callback state, ownership, and release accounting. ES Reader
and independent VDEC remain statically gated.

## Dec 6 — correction: `PT_MMAP_GetBuffer` table is photo/XC metadata, not VDEC ownership

The target `libmmsdk.so` aggregate initialised by `0x450c806c` was traced
through the per-slot diagnostics rather than inferred from nearby VDEC
strings. Its ten 0x38-byte records correspond to `E_MMSDK_BUF_PHOTO_*` and
`E_MMSDK_BUF_XC_MAIN_FB` framework resources. The nearby messages saying
`VDEC FRAMEBUFFER in CMA, release it` belong to different code paths in the
same read-only area. This aggregate is therefore not the record passed to the
`libvdplayer` setter at context `+0x324`, and it cannot identify a VDEC CMA
pool or be repurposed as an independent decoder allocation.

Target `PT_MMAP_GetBuffer` populates a 0x38-byte copy of an already-existing
`MMAPInfo` item. The static initializer writes a base address at `+0x00`, a
`MsOS_PA2KSEG1` CPU alias at `+0x04`, a size at `+0x08`, a one-byte
validity/type value at `+0x0c`, and opaque values at `+0x10/+0x14`; it then
copies the complete 0x38 bytes to the caller. This is a static-reservation
lookup and not a safe allocation, map-registration, cache-maintenance, or
release interface.

In contrast, the two target `libvdplayer.so` preparation routines reached
immediately before the `0x43588738` setter (`0x4358687c` and `0x4357f8f0`)
consume a larger caller-owned record. They read at least offsets `+0x0c`
through `+0x28` and conditional fields `+0x14c/+0x150`, then derive internal
subregions and state. Thus the VDEC constructor record cannot be the 0x38-byte
MMap result. Its creator, allocator owner, callback installation, CPU/VPU
cache protocol, and release authority remain unproven. No TV access, CMA/VDEC
call, or allocation was performed.

## Dec 6 — NDEC registration and ES Reader task-start timeout are distinct stages

The new source corpus was kept local and excluded from publication. The Amazon
T1 tree at `30772ada19cadc785c896987c13c026a830b95f6` carries a GPL-2.0-or-later
header in `mxlib/api/vdec_v3/apiVDEC_EX.c`; the jockyw2001 Utopia mirror at
`53ee8cc121a030b8d368113ac3e966b4705770ef` carries an MStar proprietary /
confidential header and was used only as a non-redistributed static reference.

Both references describe NDEC as bookkeeping over already-owned physical
ranges, not an allocator that supplies memory. Their common model has
per-stream frame-buffer and bitstream block identities and a 128-entry block
pool, but their layouts differ: T1 declares 32 allocators, while Utopia declares
34 plus 0x400-byte alignment and extra total-range/search state. The Amazon T1
dynamic-CMA callback is live; the Utopia mirror compiles its apparent callback
to an immediate return. The stock M7322 `utpa2k.ko` differs from the latter: its
`_VDEC_EX_AllocateCMAActionCallBack` is active (2,300 bytes at `0x0030183c`)
and calls HVD/MVD allocation/release state functions plus NDEC buffer lookup.
This establishes family-level structure only, not a compatible target ABI.

The target also follows the newer registration model. In
`MApi_VDEC_EX_V2_Init`, calls at `0x00318298` and `0x003182b4` invoke
`_VDEC_EX_NdecAllocator_RegisterBufferInfoByInitParm` with classes `0` and
`0x100` before the allocator searches for usable ranges. The corresponding
reference logic records the supplied non-zero frame-buffer and bitstream
physical address/size pairs, rejects conflicting previous registrations, and
does not allocate, map, or cache-synchronise memory. Thus the former prototype
did not establish a safe independent allocation merely by reaching V2 init.

The literal `Task %d ES Reader Check timeout` is now traced exactly to
`HAL_VPU_EX_CheckEsReaderSupport` (`0x0036514c`), called by
`HAL_VPU_EX_TaskCreate` (`0x0036b104`) after a VPU task command is issued. It
polls HVD data selector `0x1316` for ready state `2` for up to one second,
calling `MsOS_ReadMemory` between polls. The HVD route reaches it through
`HAL_HVD_EX_InitRegCPU` (`0x003629ec`). Therefore the timeout is a VPU
task-start readiness failure, not a direct CMA callback, frame-acquisition, or
frame-release message. It narrows the missing prerequisites to the complete
pre-task state, but it does not prove a single cause or justify another active
VDEC attempt. No TV access, allocation, mapping, callback registration, or
VDEC call occurred.

## Dec 6 — target VDEC shared-driver contexts and exact M7322 preset labels

Further target-only static analysis changes the safety assessment of a
"separate" VDEC process. `libapiVDEC.so` does not keep the HVD, MVD, and VPU
control state solely in caller memory. Its setup paths issue `MsOS_SHM_GetId`
for named shared objects, first in query mode and then in create mode only when
the object is absent. The target names and requested sizes are `Linux HAL VPU`
(0x1fd), `Linux HVD driver` (0x68e7), `Linux MVD driver` (0xab0), `Linux HVD
HAL` (0x10507), and `Linux MVD HAL` (0x291b). Newly created objects are
zeroed; an existing object is reused. The target creates these contexts through
`HAL_VPU_EX_Init_Share_Mem`, `MDrv_HVD_EX_Init_Share_Mem`,
`MDrv_MVD_Init_Share_Mem`, `HAL_HVD_EX_Init_Share_Mem`, and
`HAL_MVD_Init_Share_Mem` respectively.

This means an application with separately owned CPU buffers can still attach
to global decoder driver state already created by TVOS. It does not establish
an isolated decoder instance, and VDEC initialisation could alter a live VPU
task, firmware state, or HVD/MVD control area. The public GPL Amazon T1 source
confirms the query/create/zero-on-create model but does not make the target
layouts portable. This is now an explicit hard gate: no active VDEC call may
be proposed until target-safe isolation and ownership are proven.

The exact M7322 T31 header `apiVDEC_EX_v2.h` labels **direct V2** control `0x2318` as
`E_VDEC_EX_V2_USER_CMD_PRESET_STC` and `0x2319` as
`E_VDEC_EX_V2_USER_CMD_CAL_FRAMERATE`. Separate target branches in
`MApi_VDEC_EX_V2_PreSetControl` correlate with both values. Later target
analysis established that stock constructors calling legacy EX use translated
values instead; it does not make either direct V2 control callable. Target
parameter structures, predicates, effects, and lifecycle remain incomplete,
so neither control may be replayed.

The target task creator reaches the existing ES-reader readiness check only
after VPU firmware/configuration, CPU setting, command submission, and shared
control-state work. The former one-second `0x1316 == 2` timeout is therefore a
late VPU task-start symptom, not evidence that a single CMA operation was
missing. No TV access, compilation, allocation, mapping, callback
registration, or VDEC API call was performed.

## Dec 6 — multi-instance evidence separates reservation from coexistence

The target has genuine VDEC stream-arbitration code. `utpa2k.ko` exports
`MApi_VDEC_EX_V2_GetFreeStream` at `0x00324238` (size `0x538`),
`MDrv_HVD_EX_GetFreeStream` at `0x0033afec`, `MDrv_MVD_GetFreeStream` at
`0x0033681c`, `HAL_VPU_EX_GetFreeStream` at `0x003658f0`, and its rollback at
`0x00365b0c`. The V2 routine serializes and routes selection to HVD, MVD, or
MJPEG. The HVD route uses VPU allocation and rolls it back on a later failure.
The generic-N VPU bookkeeping scans 16 entries before marking one occupied.

This must not be reported as sixteen hardware H.264 decoders. The exact M7322
T31 header instead declares `VDEC_EX_V2_MAX_DEC_NUM 2`; both facts are
configuration/bookkeeping evidence, not target runtime capability. Target
V2/exit paths also enter security/TEE-related handling and can reach HVD/MVD
exit plus `HAL_VPU_EX_TaskDelete`. A free-stream request is consequently part
of a live state machine, not a read-only capability query or a safe way to
discover whether TVOS left capacity unused.

The shared-context interpretation was also made precise. Target userspace
`liblinux.so` implements `MsOS_SHM_Init` (`0x41d2eca4`), `GetId`
(`0x41d2eed4`), and a success-only `FreeId` (`0x41d2f558`). It uses a named
`ShareMemoryMutex` on `/dev/semutex`; SHM-size ioctl `0x8004530b`; mapping
ioctls `0x5302` and `0x5308`; and `mmap`. Its `0x7f90` shared header has 480
0x44-byte name records, exact-size matching, and 8-byte payload alignment.
By contrast, target `utpa2k.ko` exports another `MsOS_SHM_*` implementation
at `0x4bec`/`0x4ca8`/`0x4ea4`; its mutexed 480-entry registry allocates and
frees kernel memory. Static evidence does not join any particular entry across
these layers. A same-name attachment is thus not a transferable ownership
lease, and userspace `FreeId` cannot clean up TVOS-owned state.

The M7322 T31 archive was examined only as relocatable ARM objects. It has
symbol and relocation information but no recovered debug section. Its
free-stream and task functions depend on the same mutex/VPU lifecycle shape as
the target, while their sizes differ substantially, proving family similarity
without ABI compatibility.

Finally, the target middleware graph provides a concrete next static target:
`libmmsdk.so` directly needs `libvdplayer.so`, imports
`MApp_MediaCodec_Initialize` and `MApp_MediaCodec_Destroy`, and contains
VDP/VDEC resource-class names. It is a stronger candidate for the missing
resource-record producer than raw VDEC. This does not identify the producer
yet, nor does the existing scalar `MM_GetVideoDataBufferInfo` IPC export a
frame. No VDEC, CMA, IPC, mapping, or TV action was performed.

## Dec 6 — constructor middleware handoff narrows the VDP record producer

Static analysis of the target stock libraries now links the VDP record stored
at `libvdplayer.so` decoder-context `+0x324` to the constructor middleware.
For media type 2, `MMSDK_CreateMediaItem` reaches its private video-create
path, constructs framework resource state from `PT_MMAP_GetBuffer` metadata,
allocates a 0x190-byte media configuration, and enables VMBX handling. The
MMAP lookup returns copied 0x38-byte metadata for existing reservations; it is
not a CMA allocator and is not the VDP record itself.

On the VDP side, target receiver `FUN_43568320` consumes VMBX class `0x15`.
For message type 1, it reconstructs a 32-bit value and passes it to
`FUN_4356ebcc`, which treats it as a physical address through `MsOS_PA2KSEG1`.
That routine has an exact marker-present fast path for header `0x00030e20`
and marker `0x5a5aa5a5` at word index `0x3ff` (byte offset `+0xffc`), followed
by a bounded fallback accepting the later-observed `0x00030e1f` revision before
internal VDP setup.
`FUN_4356bee0` then supplies the resulting static VDP record to
`FUN_43588738`, which stores it at context `+0x324`. The precise mailbox
schema, full shared-configuration layout, allocation source, cache protocol,
and teardown remain unknown; none may be inferred or replayed.

`MApp_MediaCodec_Initialize` and `Destroy` were also resolved as global
VMBX/worker lifecycle operations with no media-resource argument. They do not
construct a decoder or establish application buffer ownership. The native
window path is mediated by a private `OMXVideoRenderer` in
`libmmsdk_mmp.so`; although allocation/render callback wrappers exist, the
leaf `libstagefrighthw.so` and descriptor/fence/release ABI are absent from the
local corpus. Therefore there is still no sanctioned VDEC frame export or
`EGL_MST_image_native_buffer` contract. No TV, VDEC, CMA, mapping, IPC, or
renderer callback operation was performed. Full evidence:
`analysis/video_decoding/MIDDLEWARE.md`.

## Dec 7 — physical-memory provider audit: CMA has no local owner; MMA is real but unqualified

`scripts/inventory_cma_calls.py` was added as a read-only reproducible
inventory. It scans ELF symbol tables and relocations in a directory or tar
rootfs, classifying branch relocations separately from address-table
references. Running it over `analysis/stock`, `analysis/oad_deploy`, and the
local full rootfs found no direct user-mode call to
`MApi_CMA_Pool_{Init,GetMem,PutMem,Release}`. The only definitions are the
Utopia wrappers in `liblinux.so`/`libMsOS.so`; the only non-wrapper target
references are four `R_ARM_ABS32` export slots in `utpa2k.ko`. The target
dynamic-CMA callback was already shown not to call those slots. This rules out
the available local constructor corpus as a reusable CMA-pool owner.

The closest public M7322 T22 4.9 implementation confirms why that distinction
matters. `CMA_POOL_IOC_INIT` resolves an already boot-created ION heap using
`ion_get_heap_dev(client, 1 << heap_id)`. `ALLOC` requires a caller-selected,
8-KiB-aligned heap offset and length and reserves it via
`dma_alloc_at_from_contiguous`; it does not select a heap or find an arbitrary
free range. Allocation ownership is tracked by process group-leader PID and
is reclaimed through FREE, RELEASE, or fd close. The 4-KiB wrapper alignment
does not override the driver's 8-KiB validation. No target heap ID, target
heap configuration, or target CMA driver availability was assumed, and no
device operation occurred.

MMA is materially different. The target kernel has the MMA allocator, ION
bridge, dma-buf exporter, cache flush, IOVA, DT buffer-tag parsing, and TEE
authorization symbols; target Utopia exposes the matching `MsOS_MMA_*`
wrappers. The stock DirectFB devmem plugin actually has JUMP_SLOT calls for
the complete MMA lifecycle. The public T22 MMA source resolves a configured
buffer tag to heap/MIU policy, allocates a dma-buf-backed ION object, and
returns either a CMA PA or IOVA. It also exposes a CPU cache flush ioctl.
That proves a graphics physical-memory path, not VPU interoperability: no
target VDEC tag/table, address-space acceptance, cache handoff, or isolation
from TVOS's global HVD/MVD/VPU objects is known. MMA remains static research
only and must not be queried with invented tags.

The application-owned 16x32 reference detiler was also strengthened without
touching hardware: it now accepts separate storage, visible, and crop geometry
and verifies an 854x480 crop in an 864-wide tiled surface. A manually supplied
single-tile I420 vector supplements the existing generated coordinate tests.
32x16 and 32x32 are still deliberately unsupported until target micro-kernel
permutations are recovered. See `tools/pip/VDEC_CONTRACT.md`.

## 2026-12-09 — ch-emulator: full boot chain to U-Boot console

The QEMU emulation of the M7322 boot chain now reaches the stock U-Boot
console prompt (`<< MStar >>#`). Working end-to-end: sboot.bin (AArch32,
SRAM 0x1fc00000) -> eMMC partition scan -> TEE loader (DRAM, decrypted) ->
BDMA memcpy (keybank) -> RSA header auth -> AES body decrypt -> RPMB
anti-rollback (CMD18/25 + HMAC-SHA256, verified) -> `smc` -> BL31/armfw
(AArch64 EL3, emulated SMC->AArch64 switch) -> OP-TEE -> U-Boot.

Two emulation bugs fixed this session:
- BDMA engine (`__BDMA_MIU0Copy2MIU0`) implemented: src/dst/len regs +
  fire bit, copies via bus addresses (PA = bus - 0x20000000). Without it
  `_gTEEKeybank` stayed zeroed -> AUTH_ARMFW_FAIL.
- STR/cold-boot flag: firmware's `is_str` actually reads u16 at RIU
  0x1F001CE0 (not the SDK's 0x1F0072C8) and tests `& 0xF000 == 0xF000`.
  Returning 0 there forces cold boot so armfw/optee bodies are loaded.

CPU identification: the application cores are **Cortex-A55**
(/proc/cpuinfo: implementer 0x41, part 0xd05, variant 0x1, rev 0;
MIDR_EL1 ~= 0x410fd050, masked 0x4100D050 matches armfw cpu_ops table).
The emulator runs an AArch32 CPU model (cortex-a15) for the sboot stage,
so AArch64 ID regs (MIDR_EL1/MPIDR_EL1, S3_0_C0_C0_x) are unregistered;
QEMU now serves MIDR_EL1=0x410fd050 and MPIDR_EL1 directly so BL31's
cpu_ops lookup succeeds (was: ASSERT cpu_helpers.S:58, get_cpu_ops==0).

Known remaining gaps: "Optee OS is not running" (BL31 does not complete
the OP-TEE handoff), I2C/SWI2C and display unimplemented, CustomerKeyBank
secure auth fails (needs real secure services). Real DRAM is 2048 MiB
(DRAM Channel 0); emulator currently runs -m 1024M.

## Dec 26 - AVC hardware overlay on HDMI3

After limiting submission lead, all 691 sampled pictures matched in order
before the windowed probe crashed in a free path. The renderer's clean EOS
was not evidence of decoder cleanup. A subsequent no-input lifecycle test
passed. The 300-frame fullscreen test (opacity 204, `--audio-duration 10`)
matched 300 sampled hashes, displayed 298, dropped two and freed the OMX
handle. The last periodic video delta was -407 ms. Unlike the previous
software stress test, this was 30 fps, not 60. See OMX_IL.md section 10.
The operator confirmed that the transparent fullscreen test worked on
HDMI3. The command and validation criteria are in tools/pip/HARDWARE_PLAYER.md.

Offline replay with `tools/pip/check_omx_trace.py` accepted the 300-picture
trace and correctly rejected the truncated 691/899 trace. The instrumented
ARM builds add monotonic stage timings and explicit decoder EOS accounting.
They were cross-built locally, not used for those historical measurements.

## 2026-12-27 - PiP heap binding

The short warm-up plus probe-only NOW build still crashed around frame 290.
With no VDEC opened, `LD_DEBUG=bindings` showed all four application heap
functions going to the loader's bootstrap allocator. Moving libc ahead of
ld-2.18 in the soft-float link redirected all four to libc.so.6 on target.
This explains the dl-minimal.c assertion without assuming repeated PLT
resolution. See `tools/pip/HARDWARE_PLAYER.md` for the reproduction.

## 1080p60 PiP — presentation-path investigation (2026-12-27 evening)

### Measurements that decide the architecture

| Experiment | Result |
|---|---|
| OMX decode-only 1080p60, ThumbnailMode 0 (no CPU extraction) | **60.4 fps** (300 frames in 4.97 s), clean teardown |
| OMX + vendor CPU detile to I420, output discarded | ~41 fps ceiling — vendor conversion is the cost |
| NEON row-major tile→YUY2 pack replacing vendor detiler (byte-exact vs FFmpeg) | 120 frames in 1.99 s ≈ 60 fps when output is cheap |
| DirectFB window **direct ARGB full-frame CPU write + flip**, no GE | **59.2-59.4 fps** on DL0 and DL1, opacity 178 and 255 — scanout/composition CAN do 1080p fullscreen 60 fps with alpha |
| Same + GE YUY2→ARGB blit per frame | 42 fps (both layers) — GE conversion pass is the bottleneck |
| GE blit-only throughput | 130 fps, but flip waits for GE completion (~16 ms latency) — pipelining cannot fix without a second scanout target |
| YUY2/NV12/NV16/UYVY/RGB565 window surfaces | rejected by window manager on both layers — ARGB only |
| Direct-write bench **while VDEC decodes concurrently** | drops to 51-56 fps — DDR bandwidth contention is real |
| Full pipeline (VDEC + parallel NEON CSC→ARGB direct write) | ~30 fps; flip blocks ~27 ms, CSC 5.7 ms parallelized over 3 cores |

Conclusion: memory bandwidth is the wall. 1080p60 through graphics overlays
needs ~1.5-2 GB/s sustained (VDEC tiles + CSC + ARGB write + compositor read
+ scanout) on top of decode traffic. The only correct answer is zero-copy:
VDEC framebuffer → MVOP hardware video plane, exactly what the stock player
does. CPU must not touch pixels.

### Zero-copy facts established this session

- `libdrvMVOP.so` on TV exports full `MDrv_MVOP_*_V2` API; exact-match
  M7322 headers exist at `analysis/sdk/amazon-mstar-t22/.../M7322/include/drvMVOP.h`.
- `MVOP_TileFormat` includes `E_MVOP_TILE_16x32` — the VDEC tiled layout.
  MVOP reads VDEC tiles natively: no detiling needed at all.
- `MVOP_INPUT_DRAM` (MCU control mode) lets the caller push frame buffer
  base addresses (`MDrv_MVOP_SetBaseAdd_V2`); `MVOP_INPUT_DMS_DRAM` and a
  persistent kernel thread `DMS_SetMVOP_Tas` exist on this firmware.
- XC input routing table (HDMI3_RE.md): source STORAGE→port 100 MVOP,
  STORAGE2→101 MVOP2, SCALER_OP→102 MVOP3. HDMI uses DVIx ports.
- The scaler (XC) input mux is owned exclusively by tvos
  (`UtopiaOpen XC` fails from a second process) — the key obstacle for
  routing MVOP to screen ourselves.
- Open question: whether the VDEC driver feeds MVOP by itself in
  ThumbnailMode 0 or whether the middleware does it.

### NEON CSC implementation (kept, validated)

`tools/pip/fhd_csc.c`: fused detile+BT.709-limited YUV→ARGB in NEON,
band-parallel over 3 worker threads (5.7 ms/frame at 1080p). Output matches
FFmpeg swscale within ±1 LSB. `tools/pip/fhd_ge.c` drives a DL1 overlay
window at 70% opacity directly (no GE pass). ~30 fps end-to-end — kept as
the fallback path. `tools/pip/fhd-av.sh` runs it with audio via pcmplay.

## 1080p60 layer-direct path — breakthrough measurement + blocking mystery (2026-12-27 late evening)

### The target measurement (validated)

Layer-direct scanout (no window manager): fullscreen 1920x1080 layer surface
on DLID1, layer resized via DLSCL_ADMINISTRATIVE, `layer->GetSurface()` +
direct ARGB writes + flip:

```
layer-direct opacity=255 write+flip fps=59.96
layer-direct opacity=178 write+flip fps=59.96   <- 70% opacity at full rate
layer-direct opacity=178 flip-only fps=59.96
```

Flip is vsync-locked at 60 Hz. Alpha blending is hardware-free at scanout on
this path — the WM compositing cost disappears. THIS is the correct final
architecture for 1080p60+opacity. Bench: `tools/pip/lbench.c` (binary lbench
on TV). WARNING: the scanout keeps reading the framebuffer after process
death — always clear+flip+opacity 0 before exit (`lhide` binary on TV does
this). The "green diagonal bands" incident was the bench's own test pattern
plus missing cleanup, not a geometry bug.

### The blocking mystery (UNRESOLVED)

Any omx-fhd build that uses the layer-direct path crashes with SIGFPE
(integer div-by-zero, core dumped) seconds after decode starts, BEFORE the
first output frame completes. Proven not-caused-by: surface usage
(GE_SKIP_SURFACE crashes too), cooperative level (GE_DROP_SHARED crashes
too), layer resize, layer opacity, init ordering (lazy ge_open after decode
start crashes identically), allocator binding order (malloc/calloc/realloc
verified bound to libc.so.6). The window-based build omx-fhdw with identical
decode path runs clean — the delta is inside fhd_ge.c but the crash survives
even when ge_open does almost nothing beyond DirectFBInit+GetDisplayLayer(1)
+ADMINISTRATIVE+resize+SetOpacity. Core analysis (gdb-multiarch, cores land
in /Customer/usb/sda1/core_dump.PID.gz — pull + zcat): crash in
libpthread-2.18 text region, r11=0xf4240 (1000000), corrupt stacks — looks
like a timing division in vendor/display interaction. UNRESOLVED — next
step: gdbserver live catch of the SIGFPE for a real backtrace (gdbserver
exists at /bin/gdbserver on TV; gdb-multiarch is installed locally).

### Window-path performance analysis (omx-fhdw, working but 30 fps)

300 frames / 10.01 s with input paced at 70 fps: per-frame averages
pack(CSC NEON parallel)=5.6ms, wait-for-render-thread=26ms, flip=27ms,
lock negligible. Input pacing is NOT the limiter: backpressure means the
flip dominates. Standalone window flip bench does 64 fps at opacity 178, so
the in-pipeline flip inflation (15.6 -> 27 ms) is bandwidth contention plus
the double-buffer vsync death spiral (CSC completion misses every other
vsync and the pipeline phase-locks at 30 Hz). Fix directions, in order of
promise: (1) solve the layer-direct SIGFPE — the layer path has no WM and
flips at vsync exactly; (2) triple buffering or CSC/write overlap so flip
never waits for content; (3) reduce CSC bandwidth further.

### Operational notes

- `lbench`/`lhide`/omx-fhdw binaries on TV in /home/chiq/pip;
  sources: tools/pip/lbench.c, tools/pip/fhd_ge.c (instrumented layer
  version, env switches GE_SKIP_SURFACE/GE_SKIP_RESIZE/GE_SKIP_OPA/
  GE_DROP_SHARED + lazy open), tools/pip/fhd_ge_win.c (working window
  version backup).
- matrix.sh/matrix2.sh on TV run crash matrices; cleanup rule: EVERY test
  must hide the layer (./lhide) even on failure — matrix scripts do this.
- SSH/tvctl got very slow (>10s per exec) when the TV is busy; batch
  commands and use long timeouts.

### SIGFPE root cause narrowed (late evening, cont.)

- ARM has no hardware integer-divide trap: the crash is `raise(SIGFPE)` from
  the aeabi div-by-zero helper. Core registers prove it: r7=268 (tgkill),
  r1=pid, r2=8 (SIGFPE), r11=1000000 — vendor code divides 1000000 by zero.
- Prime suspect: `fps_q16=0` in the OMX port config (never set by the probe).
  Fix attempted: `xFramerate = fps_in << 16` on both ports in omxprobe.c —
  INEFFECTIVE, the vendor reads back 0 (ignores or overrides SetParameter).
  Still worth pursuing: find where the vendor actually takes its timing
  (maybe the input timestamps or a dedicated MS extension config).
- IMPORTANT PROGRESS: with the fix build, frames DID reach the layer —
  the user saw a static image, meaning the layer-direct scanout path
  displayed decoded video for the first time before the crash hit. The path
  itself is proven end-to-end; only the vendor timing division blocks.
- The crash is probabilistic — single passing runs (omx-fhdw window test)
  prove nothing. Any future validation needs repeated samples.
- Next steps ordered: (1) disassemble libMStarSDK/libOMX around timing math
  to find the division — grep for xFramerate usage or 1000000 constant
  (0xf4240) in libOMX.MStar.so locally; (2) try OMX.MS extension configs
  or timestamps as the timing source; (3) gdbserver live backtrace with
  `set sysroot` preloaded libs for speed.

- OPERATIONAL: a stuck DL1 layer scanout (frozen image after crashed test)
  can NOT be cleared by switching HDMI inputs, nor by lhide once GOP is in
  the bad state ("MApi_GOP_Init first" errors) — only a coldboot recovers.
  Prevention is mandatory: every layer test must clear+flip+opacity-0
  before ANY exit path, including crash handlers.

### Interposition result (end of session)

`__aeabi_idiv0`/`ldiv0` interposed in omxshim.so: **SIGFPE eliminated** — no
new core dumps since, and the probe now exits cleanly through the watchdog
path (OMX_STATS printed, clean teardown). BUT the decode now consistently
wedges at frames=0 peak_pending=3 — zero output frames ever produced. Either
(a) the div-by-zero return values corrupt vendor init logic downstream, or
(b) the vendor decode genuinely stalls for another reason and the division
was a symptom not the disease. Next session entry point: compare against
stock-path decode in identical conditions, consider making idiv0 return a
large number instead of 0 (a zero timing divisor often means "compute a
rate" — returning 0 rate may wedge wait loops; huge value may not), or
instrument which division fires by logging in the interposed helper.

## 2026-12-27 (night) — 1080p60 layer-direct player WORKS end to end

### Root causes found and fixed

1. **The "wedge frames=0" was a SIGSEGV in disguise, not a decode stall.**
   With DIV0 logging armed, a run fed 12 frames, produced its first output,
   ran the lazy `ge_open`, entered `MsVdec_DetileYUV_Neon`, and died with
   SIGSEGV inside `csc_rows` NEON stores. Core `core_dump.24658`: fault at
   `vst1.8 [r5]!` writing the DirectFB layer surface.
2. **DirectFB layer surfaces are only mapped while Lock()ed.** `lbench`
   locks/writes/unlocks/flips every frame; `fhd_ge.c` kept the pointer
   from a single init-time Lock and wrote through it forever -> the devmem
   mapping was gone -> SIGSEGV. Earlier "probabilistic SIGFPE" runs were
   the same class of bug surfacing through different timing; the div-by-0
   itself was real but secondary.
3. **libgcc div-by-zero semantics decoded** (libgcc_s.so.1 disassembly):
   `__divsi3`/`__udivsi3`/`__aeabi_*divmod`/`__aeabi_ldivmod` preload a
   saturation value into r0 (r0:r1 for 64-bit) and TAIL-BRANCH to
   `__aeabi_idiv0`/`__aeabi_ldiv0` (weak aliases, one routine -> raise
   SIGFPE). Tail call means `lr` inside the handler is the ORIGINAL
   division call site. The old shim `return rv` therefore already
   returned the saturation value; `omx_shim.c` now logs tag/value/lr for
   the first 64 hits (`GE_IDIV0_RET`/`GE_LDIV0_RET` override the fallback,
   `GE_DIV0_LOG=0` silences). No DIV0 fired in the successful run.
4. **omxprobe.c stall forensics**: every ~250 ms without presented-frame
   progress the loop now write()s `STALL fed= pres= peak= auq= eof= total=
   infree= pace= have= err= ev= empty= fill=` (async-safe, no printf).

### Validated result (video-only, `fhd-ge.sh bench-fhd60.mp4`)

```
OMX_STATS frames=1798 eos=1 peak_pending=12 elapsed_us=30287365
GE frames=1798 geometry=1920,1920,1088,0,0
cleanup wait loaded -> 0 / OMX_FreeHandle -> 0x0 / OMX_Deinit -> 0x0
```

All 1798 frames of the 30 s 1080p60 clip decoded, CSC-converted (NEON,
3-band) and flipped on the DL1 layer surface at opacity 178 (~70%),
~59.4 fps effective, clean OMX teardown. `max_gap_us=29562` once.
Operator confirmed the picture on the TV.

### Fix in `tools/pip/fhd_ge.c`

Per-frame `Lock(DSLF_WRITE)` -> CSC -> `Unlock` -> render-thread `Flip`,
same contract as `lbench`. Surface size/pitch validated at open
(`surf_w>=1920`, `surf_h>=1080`, `pitch>=7680` else clean error).
`ge_close` re-locks, memsets, unlocks, flips, then opacity 0 so the
scanout never displays stale memory after exit.

## 2026-XX fhd-av A/V sync — root causes found (audio speed + start offset)

`tools/pip/fhd-av.sh` + `pcmplay` + `audio_alsa.c` + `fhd_ge.c`.

### Audio "slow" was NOT a slow device

- `hw_ptr` sampling in `/proc/asound/cards` during playback: mad_pcm
  (`hw:0,1` = pcmC0D1p) consumes at ~48.3 kHz under BOTH gst/alsasink
  and our pcmplay ioctl path. Period/buffer/sw_params variations made
  no difference (pcmplay always ~11.1 s wall for 10 s PCM vs gst 9.94 s —
  wall-time artifact of the 32-packet software queue + DSP drain).
- REAL cause of slow/stuttering audio under video load: `audio_thread`
  in `audio_alsa.c` ran at normal priority and was starved by the
  SCHED_FIFO render threads -> constant XRUN/restart (hw_ptr jumping
  backwards). Fix: `pthread_setschedparam(SCHED_FIFO, prio 50)` on the
  audio thread. After fix hw_ptr is monotone ~48.5 kHz, state RUNNING.
- ASRC/resample path in pcmplay was fully abandoned (user: no
  distortion); `PCM_ASRC` defaults to 0.

### Video vsync lock

- `GE_RT=1` (now default, opt-out `GE_NORT`): render/bands/detile threads
  at SCHED_FIFO prio 50 -> flipspan 29.97 s for 1798 frames = 59.937 fps,
  gaps20=0. Without it ~6-8 missed vsyncs per 30 s clip.
- Transparency: `SetOpacity` returns OK but scanout ignores global alpha;
  per-pixel alpha in the CSC framebuffer works. `GEPIX_A` default 178
  (~30% see-through), `GEOPA` default 255.

### A/V start offset — two script bugs, both fixed

1. `fhd-show.log` was never truncated: the OMX_FIRST poll loop saw the
   PREVIOUS run's marker instantly -> gate released at script start,
   audio ~0.5-2 s early. Fix: `: > fhd-show.log` at script top.
2. The poll loop + `echo x >&3` ran BEFORE the omx-fhd decoder was even
   launched: loop timed out at 15 s, gate released, THEN decoder
   started -> audio ~0.76 s before OMX_FIRST. Fix: moved poll+echo
   after `decoder=$!`. Now gate_read returns ~3 ms after OMX_FIRST.

pcmplay gate: `PCM_GATE=<fifo>` blocks on read() until a byte arrives;
fhd-av.sh holds the fifo `exec 3<>` (RDWR, non-blocking both ways) and
writes `x` when OMX_FIRST appears. `PCM_START_DELAY_US` post-gate delay
still available for fine tuning (currently 0).

`fhd_ge.c` logs `flip0=` (first flipped frame, CLOCK_MONOTONIC) in the
GE stats line for offset forensics.

## 2026-12-28 — Unified player `fhd-play.sh` + general-geometry render path

`fhd-play.sh FILE.mp4 [X Y W H ALPHA] [MAX_FRAMES]` replaces the old
pipplay chain for the FHD pipeline: USB lookup (`/Customer/usb/*/chiq-pip/`),
ffprobe parse (vis W×H, coded macroblock-aligned H, fps), ffremux for video
+ ffmpeg s16le for audio, omx-fhd with `GE_BOX`/`GE_ALPHA`, pcmplay gated
on OMX_FIRST. Works for any H.264 MP4, fullscreen or arbitrary box,
per-pixel alpha outside the box.

### General render path (non-1920x1088 sources)

- `fhd_csc.c`: `detile_i420[_rows]` (tiled 16x32 YUV -> linear I420),
  `scale_prep`/`scale_rows` (bilinear I420 scale, dst->src x-mapping tables
  precomputed once per geometry), `csc_rows_lin` (linear I420 -> ARGB NEON).
- `fhd_ge.c`: DLID1 surface stays fullscreen; the "box" is a sub-rect
  written with alpha=0 border. Per-band private detile buffers (NBAND=4),
  each band detiles only the source rows its dst slice needs.
- Border clear is once-per-back-buffer (pointer cache), not per frame —
  saves an 8 MB memset/frame in box mode.
- `omxprobe.c` constraint relaxed: arbitrary coded geometry allowed when
  PIP_FHD_GE is set.

### Env-var trap (cost a debugging cycle)

`export FOO="${FOO:-}"` exports an EMPTY-but-set variable -> `getenv()`
returns non-NULL -> feature toggles like `OMX_NOPACE`/`GE_NORT` get
INVERTED (pacing disabled -> 30 fps file free-runs at ~59 fps). Rule:
never export env vars with empty defaults; export conditionally.

### Throughput on quad Cortex-A5 (m7322, ARMv7)

Decoder is NOT the limit: 1088x1920@60 hits 60 fps even with a 64x64 box.
The scalar bilinear scale is. Measured on 1080x1920->606x1080 box @60:

- baseline general path: ~30 fps (half speed)
- + per-band parallel detile + clear-once: 41.6 fps
- + NBAND=4 + scale tables: 45.4 fps
- + `-O3 -mcpu=cortex-a5` (build_sf.sh): **~53 fps** (pack ~11.6 ms/frame)

Fused single-pass luma scale REGRESSED (48.5 fps) — too many live values
for in-order A5; kept the two-pass t0/t1 version. 60 fps at 2 Mpx source
would need a NEON gather scaler (ARMv7 has no gather) — not worth it.
Budget: ~60 fps holds up to roughly 720p-900p sources in box mode;
1080p60 fullscreen uses the untouched fast path (59.94 fps, 0 gaps).

### Update — tiled-direct scale: 60 fps reached at 1088x1920@60

`scale_rows_tiled()` reads the source straight from the 16x32 tiled
layout using per-pixel precomputed tile byte offsets (tx*/tc* tables in
scale_prep) — the whole detile pass is gone from the hot path (detile
only remains as fallback for sw > 2048). Same bilinear math, identical
output. pack 11.6 -> 8.9 ms/frame; 1080x1920->606x1080 box @60 now runs
at 59.95 fps (3249 frames / 54.19 s, gaps20=95 minor jitter). 720p30 box
unchanged at ~30.6 fps. The earlier two-pass t0/t1 luma loop beats the
fused variant on in-order Cortex-A5 (48.5 vs 53 fps) — keep two-pass.

### Update 2 — NEON scale + packed tables: solid 60 fps

`scale_rows_tiled()` gained NEON paths: luma bilinear via scalar gathers
(4 taps/px, unavoidable on ARMv7 — no gather instruction) feeding
`vqdmulhq_s16` for the (b-a)*f>>16 math; chroma exploits U/V adjacency —
one u16 load per tap yields both components, deinterleaved with
vand/vshrq and recombined via vzip. Packed u32 tap tables (ptx/ptc) cut
table loads in half; the luma gather loop loads the packed offset once
for both src rows. Chroma vertical interp is skipped when fcy==0.
`restrict` on dst/table pointers removes aliasing reloads.

Results on quad Cortex-A5, 1920x1080->1280x720 box @60: 55.8 -> 59.96 fps
(pack ~8.9 ms/frame, ~53% of the 16.6 ms budget). Vertical 1080x1920@60
holds ~59.8 fps. NBAND=4 beats 3 (decoder still gets ~7 ms/frame of
vsync slack). Two-pass t0/t1 luma beats fused scalar (in-order A5).

### Known limit — exact-60 fps content vs 59.94 Hz panel

The DLID1 panel vsync is 59.94 Hz (flipspan 29.97 s / 1798 frames).
Real-world "60 fps" content is almost always 60000/1001 = 59.94 fps and
locks perfectly. Files encoded at exactly 60/1 (rare) play at panel rate
-> ~67 ms/min A/V drift, only visible on long videos. omxprobe fps_in/
fps_out are integers; rational 59.94 would need fixed-point rework.

### Update 3 — player cleanup: OMX_QUIET + TV dir purge

`omx-fhd` ran ~100 diagnostic printf per launch (init steps, per-buffer
allocs, port dumps, cleanup). `OMX_QUIET=1` (set by fhd-play.sh) now
freopens stdout to /dev/null; `OMX_FIRST` and `OMX_STATS` moved to
stderr so the script's gate and stats display still work. pcmplay's
PCMDBG gate traces are behind `PCM_DEBUG`. GE stats (pack/flipspan/
frames) unchanged — once per run, still shown at exit.

TV `/home/chiq/pip/` purged from ~150 files to the 6 runtime files
(ffmpeg, ffremux, omx-fhd, pcmplay, omxshim.so, fhd-play.sh): old
pipplay/mux-inst/omx-inst binaries, .before-* backups, bench logs,
stale fifos, .pcm/.argb/.yuy2 dumps, test mp4s (all on USB already).
/home partition: 310 MB -> 25 MB used.

### Update 4 — 60 fps at any box geometry: triple buffering + selfflip (2026-12-29)

Goal: hold ~60 fps at ANY PiP box size at full quality (no staging).

**Root causes found, in order:**

1. Deep memcpy pipeline deadlock: producer's `while (b < 0)` wait loop never
   rescanned `priv_state[]` after `pthread_cond_wait` — `b` stayed -1
   forever once both ping-pong buffers were busy. Fix: rescan inside the
   wait loop. Also added per-buffer sequence numbers (`priv_seq[]`): the
   consumer must drain lowest-seq ready buffer, otherwise a reused low
   slot jumps ahead of older pending frames -> visible "old frames"/judder.

2. `Flip()` cost is buffermode-dependent. With the default double-buffered
   layer surface, `IDirectFBSurface_Layer_Flip -> dfb_layer_region_flip_update
   -> funcs->FlipRegion` blocks ~13 ms inside the MStar driver. Setting
   `DLCONF_BUFFERMODE = DLBM_TRIPLE` on the layer (accepted: surface caps
   become `0x204` = TRIPLE|VIDEOONLY, 3 rotating buffers) makes Flip()
   return in ~0.1-1 ms — the core rotates buffer indices immediately.

3. With triple buffering the producer can flip its own frame: the callback
   does Lock -> scale+CSC -> Unlock -> Flip() -> return. No consumer
   thread, no ST_WRITE/ST_FULL handshake. Period = render + ~0.2 ms flip.
   This is now the DEFAULT path (`selfflip`), gated on actual
   `DSCAPS_TRIPLE` in surface caps (`GE_NOTRIPLE=1` opts out; falls back
   to consumer-thread flip).

4. Dead ends measured at box 1600x900 (1080p60 source):
   - priv memcpy deep path: ~50-52 fps (consumer copy ~5.5 ms + flip,
     memory-bandwidth bound; threaded copy -> 53 fps, worse contention)
   - GE_PRIVGE StretchBlit priv->surface: 45 fps (GE saturated by scanout)
   - GE_ASYNC ring-buffer offload of the vendor callback: 51 fps — the
     +6 MB/frame ring copy costs more than the ~1.8 ms vendor serialization
     it removes. Kept behind GE_ASYNC, off by default.
   - Flip(region) partial update: 47 fps, reverted.

**Results (bench-fhd60.mp4, alpha 200):**
- 1280x720 box: 60.14 fps
- 1600x900 box: ~55 fps (was 42.4 before this work)

Remaining gap at the largest box: vendor calls `MsVdec_DetileYUV_Neon`
synchronously on its decode thread — our ~16 ms render + ~1.8 ms vendor
serial work = ~18.2 ms period. To hit 60 needs render <= ~14.5 ms.

**Next avenue if more fps needed:** ge_bench shows the GE accelerates
YUY2 blits (~130 fps fullscreen): CPU could detile+scale to YUY2 at box
resolution (~2.9 MB writes instead of 5.8 MB ARGB) and let the GE do
YUV->RGB + display. Open questions: StretchBlit YUV->RGB support,
chroma format (4:2:2 vs current), layer pixel format options.

**New env knobs:** GE_DEEP=1 (old priv memcpy path), GE_HWST=1 (staging
+GE scale, quality loss — opt-in only now), GE_ASYNC=1, GE_SPLITFLIP=1,
GE_PRIVGE=1, GE_NOTRIPLE=1, GE_COPYTHR_OFF=1. Defaults = direct render +
triple buffering + selfflip.

### Update 5 — 60 fps at ANY geometry: buffer-recycle reorder + NEON gather wins (2026-12-29)

Follow-up to Update 4: 1600x900 went 55 -> ~59.9 fps, fullscreen ~60.2.

**What finally worked:**

1. `omxprobe.c`: `FillThisBuffer` (output buffer recycle) now runs BEFORE
   `ge_show()` instead of after. The decode thread no longer starves on
   output buffers during the ~16 ms render; decode overlaps it. The
   buffer memory stays valid for the render because the output pool is
   deeper than one render time. Also removed the `usleep(4000)` after
   each `EmptyThisBuffer` — the `fed < presented + 12` gate already
   paces input; the 4 ms nap was inside the render loop and capped fps.

2. `fhd_csc.c`: new `scale_rows_neon()` — bilinear scale on DETILED
   linear planes instead of tiled-direct gathers. Paired loads: one u16
   load yields both luma taps (adjacent bytes in linear layout), one u32
   both chroma UV pairs; `vmovn_u16` narrows both taps with one NEON op
   (was 16 scalar extracts per 8 px). Each band detiles only its source
   slice (`detile_i420_rows`, ~1.9 ms/band) then scales row-pairs.

3. `fhd_ge.c`: per-band 3-row scale window (`band.win`, ~12 KB, L1-hot)
   replaces the shared global `scl_y`/`scl_uv` planes — `scale_rows_neon`
   indexes dst rows relative to `row0`, so scale+CSC fuse with zero
   global-plane traffic.

**Dead ends this round:** GE_YUY2->ARGB blit converts colors correctly
(yuy2test.c) but `DSBLIT_BLEND_COLORALPHA` darkens RGB and squares the
alpha — cannot stamp constant alpha without quality loss; layer opacity
is ignored by scanout (verified). Async ring-buffer path still broken/
slower. NBAND=3 worse (45 fps). GE_ASYNC off by default.

**Result (bench-fhd60.mp4, alpha 200, 600 frames eos):**
1280x720: 60.16 / 1440x810: 59.98 / 1600x900: 59.88 / 1920x1080: 60.24.
Panel vsync is 59.94 Hz — locked.

**Caveat to verify visually:** early buffer recycle assumes the output
pool depth > render time in frames; if the pool were shallow the decoder
could overwrite planes mid-render (would show as corruption). Watch for
artifacts on real content.

## 2026-12-28 (suite) — near-fullscreen geometry: NN fast path + two real bugs fixed + build flags

**Context:** user asked for 1919x1079 (near-fullscreen, ~2 px off 1920x1080).
Bilinear scale at that size costs ~9.8 ms/band -> 47.9 fps. Added
`scale_rows_nn()` (nearest-neighbor) selected by `scale_prep` when both
dims are within 2% of source (`nn_ok`): ~3.2 ms/band -> 60.1 fps. Visually
indistinguishable at <2% ratio.

**Bug 1 — GCC miscompile (deterministic green/zebra bands).**
`scale_rows_nn` chroma gather wrote `vst1_u16(d16 + x, vld1_u16(c))` on a
local `uint16_t c[8]`; GCC 14 (arm-linux-gnueabihf) emitted a broken
sequence — `vld1.16 {d16}`/`vst1.16 {d16}` moved only 8 of 16 bytes per
iteration while advancing dst by 16, leaving every other 8-byte block
zero (U=V=0 -> green). Fixed with 128-bit `vld1q_u16`/`vst1q_u16`. Verified
byte-exact on TV (nntest3: 0 missing bytes). LESSON: distrust 64-bit
vld1/vst1 on local arrays with this GCC — check disasm.

**Bug 2 — memory visibility (parallel-only bands).** Band workers write
directly into the uncached scanout surface; on ARM weak ordering some
writes were not visible to the GE at Flip when all 4 bands finished
together (sequential GE_SEQ was clean, GE_LATEFILL exonerated the decoder
requeue race). Fixed with ONE `__sync_synchronize()` in `csc_parallel`
after all bands join (per-band barriers cost ~12 fps). With the fast NN
path the barrier is now free at 60 fps.

**Bisection matrix that found them** (env flags GE_NODETILE/GE_NOWIN/
GE_SCALAR/GE_SEQ/GE_NONN/GE_LATEFILL added to fhd_ge.c/fhd_csc.c):
NN->bands always, NEON+window->bands only in parallel, NEON->scl planes
or scalar->clean. Offline replay on real dumped frames (scaletest4,
nntest*) proved the CPU pipeline byte-perfect vs scalar — the bugs were
in codegen and memory ordering, not the math.

**Build flags (build_sf.sh, now default for all tools/pip builds):**
`-flto -ffunction-sections -fdata-sections -funroll-loops` at compile,
`-flto -Wl,--gc-sections -Wl,-O1` at link. Measured on the compute-bound
bilinear path (GE_NONN=1, 1918x1078): 47.9 -> 49.4 fps (+3%). Tried and
rejected: -falign-loops/functions=32|16, -fvect-cost-model=unlimited,
-fschedule-insns2, -fno-plt, -finline-stringops (all neutral or worse),
PGO (dead end: only hard-float libgcov.a exists for arm-linux-gnueabihf,
TV libc is softfp glibc 2.18). Also removed redundant
`#pragma GCC target("fpu=neon")` — `-mcpu=cortex-a5` already sets
__ARM_NEON__.

**Result:** 60.07 fps at 1918x1078 NN, 59.99 at 1600x900, 60.17 re-check.
LTO emits a benign warning: `-mcpu=cortex-a5 conflicts with
-march=armv7-a+fp` (softfp ABI mapping); NEON still generated (262+ NEON
insns in omx-fhd).

## 2026-12-28 (night) — NN scaler default everywhere; dead-path cleanup

User validated nearest-neighbor visually at ALL box sizes, so NN is now
the only default scaler: `scale_prep` sets `nn_ok = !getenv("GE_BILINEAR")`
— bilinear (`scale_rows_neon`) survives solely as `GE_BILINEAR=1` opt-in.
The 1.36 MP threshold and the mild-upscale guards are gone.

Dead code removed: `scale_rows` (scalar), `scale_rows_tiled` + tile
gather tables, `scl_y`/`scl_uv` shared planes, per-band window kept
(12 KB L1). fhd_ge.c 1363 -> 720 lines: async ring, deep/priv
pipeline, hw-stretch staging, copy-thread pool, split-flip thread,
verify mode, GE_SEQ/GE_NODETILE/GE_NOWIN/GE_SCALAR/GE_NONN/GE_NN/
GE_LATEFILL envs all deleted. Bug fixed during rewrite: a local
`int pitch` shadowed the tile-pitch parameter — renamed `spitch`.

Validation sweep (Blackpink "How You Like That" 1080p60 h264+AAC,
1000 frames per geometry, NN path): 640x360 60.02, 960x540 60.06,
1280x720 60.07 (x2), 800x600 60.06, 500x800 portrait 60.06,
1600x900-clamped 60.06, 1918x1078 60.02, 960x540 60.07, 1500x500 60.07,
1720x60 strip 60.06, 300x700 strip 60.07, 1800x60 thin 60.06,
1920x1080 fullscreen 60.05. Panel is 59.94 Hz — locked everywhere.

Note: YouTube rips need AAC audio — the TV ffmpeg cannot decode opus;
remux with `ffmpeg -c:v copy -c:a aac` before pushing.

## Live box resize + GE physical page-flip discovery (2026-12-28, night)

`/tmp/ge-box` ("x,y,w,h") is polled once per frame by `poll_box()` and
takes effect on the next frame — live geometry changes during playback
work: bands re-cut (`gen_cuts`), scale tables re-prepped per frame,
`apply_box()` arms a pending clear of the previous box rect.

Flicker/stale-pixel bug root cause: the GE layer surface presents a
SINGLE fixed CPU virtual address (`Lock` always returned
0x9fcee000-style pointer) while physically cycling ~3 scan pages.
Pointer-based "clear once per back buffer" tracking (the same scheme
as `border_done`) can therefore never reach the other physical pages —
2 of 3 pages kept the old box pixels forever, producing a permanent
ghost that alternated clean/dirty/dirty on screen.

Fix: `pend_frames` window — the old-box rect is memset EVERY frame for
8 frames after each box->box resize (~133 ms, enough for all physical
pages to cycle through the fixed mapping). Rapid successive resizes
union the pending rect so no intermediate box leaves stale pixels.
Fullscreen<->box transitions still use the full `border_clear_once`
path. Verified: 64/64 probe pixels clean across the whole window,
user confirmed no flicker. Debug probe (`/tmp/ge-debug` pixel
sampling) removed after verification.

## DLID1 mode-lock root cause + broker (2026-12-29)

"No ball" regression was NOT code: omx-fhd rebuilt from clean main is
bit-identical to the binary that worked and failed identically.

Root cause: chicken / sraf_browser (HbbTV engine, UART shows
`SRAF_DFB_INFO::using dfb display_layer [1]`, pid 1814) holds DLID1's
MODE lock transiently — `SetConfiguration` -> `DFB_ERR_BUSY "Resource
is locked!"` while active, `regions` stays 0 (mode lock, not region
occupancy). omx-fhd's `ge_open_real` uses ADMINISTRATIVE + one-shot
resize; on failure it silently renders into the native 1280x720
surface, hits `GE surf too small`, and dies video-only (audio plays).

Coop matrix (setcfg probe): SHARED can't configure; ADMINISTRATIVE is
blocked by the transient lock; EXCLUSIVE sets OK but flips are never
composited (1860 frames @59.99fps invisible) — EXCLUSIVE is
config-only, never render, and correlates with the two TV crashes.

Lock is state-dependent: free right after cold boot (PIP verified
working in that window), held once sraf_browser/chicken is active.

Fix: `tools/dlidhold/` boot daemon — ADMIN on layer 1, asserts
1920x1080 + DLBM_TRIPLE, yields (full Release) on pso `.lock` flock /
`/home/chiq/dlid1.d/` lease flocks / regions>0, re-locks ~100 ms after.
omx-fhd skips resize when layer already matches -> no SetConfiguration
-> immune to the lock. See analysis/video_display/DLID1_BROKER.md.

Sequential handoff VALIDATED (same day, post-reboot): dlidhold held
1920x1080 triple; bouncy-ball 59.94fps visible -> psolaunch opened
pso-supervisor+pso-menu (main build) -> `dlidhold: yield (lease/pso)`
-> menu visible -> TERM -> `dlidhold: re-locked` ~100ms -> second
bouncy-ball 59.58fps visible. FastLogo.sh now exports
PATH=/home/chiq/bin and watchdogs dlidhold (/tmp/dlidhold.off kill
switch, 5s respawn).

## Dec 29 — resource/lifecycle audit applied + CRT fx live

- omxprobe.c: SIGTERM/INT/SEGV/BUS handlers installed BEFORE OMX_Init
  (was a wedge window during VDEC init); au_input_thread now joined on
  every exit with au_stop + cond broadcast (full-queue shutdown hang
  fixed); sau_t.acc freed.
- fhd_ge.c: all ge_open_real error paths Unlock/Release dfb+layer;
  OOM path frees det buffers; band threads get bands_stop + join in
  ge_close before surface release.
- fhd-play.sh: cd "$PIPDIR" (was cwd-dependent, broke under setsid);
  TERM->KILL grace 1 s -> 4 s (OMX teardown bound). fhd-av/fhd-ge
  traps now run lhide.
- yuy2test.c / pcmplay.c: missing Release/pip_audio_close added.
- pso-menu: crtfx config object is now functional — scan/vig/lines/
  curve/fringe uniforms on the display blit shader (GLSL barrel warp
  + RGB channel split). Alpha MUST come from the texture tap
  (c.a=g.a) — hardcoding 1.0 made the menu opaque ("bave" report).
  display_effects now binds `program` itself (was relying on call
  order). Defaults when "crt":true: scan .85 vig .425 lines h/3
  curve .35 fringe .03 — all overridable per-key in crtfx.
- psolaunch.c promoted into tools/pso-menu/ (was /tmp-only).
- Method doc: analysis/AUDIT_RESOURCE_LIFECYCLE.md — capture contract
  (broker->SHARED clients->yield->decoder last), release contract
  (reverse order, lhide covers dead-process case), new-software
  checklist, remaining accepted risks.
- Live re-validation: ball->menu->ball->idle, 59.95/60.04 fps EOS,
  zero leftovers.

## Dec 29 (end) — final entry/exit classification + psolaunch fixes

- psolaunch: optional duration arg (`psolaunch config N` -> SIGTERM
  supervisor after N s, clean session end) — timed tests no longer
  need manual kill. Build fixed to arm-linux-gnueabihf-gcc -static:
  the zig/gnueabi dynamic build died instantly on uClibc.
- CRT fx tuned on-device: transparent:false + opacity:100 for
  readability (transparent:true leaves cyber background at hardcoded
  cyber_alpha=25 — too faint); crtfx curve 0.35->0.12 (barrel was
  too oval), fringe 0.015->0.004 (RGB split too strong at edges),
  scan 0.7 vig 0.3 lines 240. Template config.json documents values.
- Full sequence re-validated twice: ball->menu->ball->menu->idle,
  ~60 fps EOS every run, zero leftover processes, dlidhold re-locks.
- analysis/AUDIT_RESOURCE_LIFECYCLE.md now classifies every entry
  method (broker/SHARED/lease/key vs EXCLUSIVE/mode-fight dead ends)
  and every exit path (EOS/TERM/auto-quit/crash vs kill -9 forbidden).

### Dec 29 — autoréparation recovery: customer partition reflashed via tvtool-driven TFTP
- TV self-repair wiped `customer` (p5) + `oad` (p21); `cusdata` (p19)
  survived -> `/home/chiq` (chiq.img loop) fully intact.
- New flasher `analysis/secureboot/unbrick/flash_customer_tvtool.py`:
  drives tvtool ctl socket (/tmp/tvtool.sock) instead of raw tty —
  recv-position tracking (expect matches whole buffer = stale hits).
  150 x 1MiB chunks of backup customer.bin, ~4-15 s/chunk.
- `reset` after flash => `Auth. CONFIG FAIL` loop (PATCH AUTH
  runtime-only + env reset). Recovery: spam -> prompt -> `patch` ->
  `fullboot`; envfix then restored partial_partition=ON permanently.
- tvtool GUI can wedge under flash load (chunk 42 stall, socket dead,
  proc R) — kill + relaunch; per-chunk offsets make resume safe.

### Dec 29 (late) — SSH regression: sshd moved to /home/chiq, dropbear hardcodes /Customer/sshd/ttylink
- Symptom: ssh connects but lands on busybox `-sh`, no bash prompt.
- Root cause: dropbear (patched binary, md5 ef573393 = analysis/ssh/sshd/
  dropbear.patched.bin) execs `/Customer/sshd/ttylink` for interactive
  sessions; the sshd stack had moved to `/home/chiq/sshd` so ttylink
  was ENOENT -> fallback to pw_shell `/bin/sh`. ttylink also dlopens
  `/Customer/sshd/termshim.so` (same breakage).
- Fix: symlinks `/Customer/sshd/ttylink` and `/Customer/sshd/termshim.so`
  -> `/home/chiq/sshd/*` (Customer partition is persistent ext4, 143MB
  @90% — symlinks cost ~0). Mirrored into analysis/oad_deploy/Customer/
  sshd/ so future customer restores keep them.
- Verified: interactive session -> `root@tv:~#` bash via /tmp/b.
- GOTCHA: any future customer reflash wipes the symlinks -> redo them
  (or keep oad_deploy in sync). /tmp/b itself is tmpfs, recreated by
  /home/chiq/sshd/start.sh watcher each boot.

### Dec 30 — second customer self-restore + manual U-Boot TFTP repair
- After the GPU-OC crash -> MBOOT panel loop -> cold boot, the TV booted
  STOCK with `/Customer` (p5) factory-restored: all userspace hacks gone
  (FastLogo.sh, sshd stack, irserv, envfix, phoneblock...). `/home/chiq`
  (chiq.img loop on cusdata p19) SURVIVED intact — all /home/chiq/bin
  binaries (pso-menu/ocd/supervisor, pip tools) were still there.
- Root cause of the wipe: same self-repair as Dec 29 — the platform
  restores `customer` (and previously `oad`) from backup on certain
  crash/boot paths. NOT caused by our writes; p5 is unsigned/free.
- Repair path used (no OAD/custom rootfs, stock boot only):
  1. UART already open via tvtool; `spam on` arms \r spam -> cold boot
     interrupts autoboot -> `<< MStar >>#` prompt caught (prompt=1).
  2. `estart` (U-Boot vendor cmd) brings up EMAC: 100Mbps full-duplex.
     Then MUST `setenv serverip <DEVICE_IP>`, `setenv ipaddr
     <DEVICE_IP>`, `setenv netmask 255.255.255.0` (RAM-only, no saveenv).
  3. Image split into 32MiB chunks named `<base>_XX` where base =
     filename minus extension with '.'->'_'  (customer.bin ->
     `customer_bin_00..04`) in /srv/tftp.
  4. Per chunk: `tftpboot 0x40000000 customer_bin_NN` then
     `mmc write.p.continue 0x40000000 customer <off_hex> <size_hex>`.
     ARG ORDER: addr first, partition SECOND (gotcha — reversed order
     gives "Bad Signature on 0:22"). off/size in hex, off in 512B
     sectors relative to partition start. Last chunk smaller
     (0x1600000). Total must equal partition sectors (307200 for p5).
  5. `reset` (NOT `reboot` — unknown cmd) -> stock autoboot ->
     FastLogo.sh runs -> phoneblock/irserv/sshd back -> SSH .154 OK.
- Auto `tvctl.py flash customer <img>` ALMOST worked but fired tftpboot
  before estart finished ("No ethernet found") and needs chunks named
  `customer_bin_*` — manual per-chunk control was more reliable.
- Post-restore state: /Customer = Dec 29 23:20 backup (all base hacks);
  /home/chiq untouched. Re-deployed pso-menu/ocd/supervisor built
  WITHOUT the GPU throttle + 120s boot-phase (crash suspects), FastLogo
  re-synced to repo canonical (ocboot block stays commented). OC flags
  cleaned; only pso_oc_saved (840/1300) + pso_oc_stock remain ->
  "OC menu only" semantics: OC applies while PSO menu is open, stock
  on exit, nothing at boot.

### Dec 30 — pso-menu perf baseline + baked-bloom experiment (dropped)
- Fresh boot, stock screen-space bloom, pso-bench PSO_BENCH timings:
  user-observed 37-40 FPS depending on content (draw ~2 ms,
  display_frame_gl ~24 ms, total ~27 ms/frame). This is the new
  perf baseline for the menu — the old Oct/Nov binaries measured
  ~20 FPS (display pass ~46-50 ms), so recent renderer work
  (panel cache, render_fast) already halved frame cost.
- Experiment: per-texture baked bloom/glow in glrenderer.c to replace
  screen-space bloom. Worked mechanically (~2x display-pass gain vs the
  OLD binary) but visually bad — halos leaked onto panel render
  targets and atlas glyphs, and the current screen-bloom path turned
  out to cost almost nothing after the renderer optimizations.
  REVERTED uncommitted; no code kept. benchlaunch.c retained as a
  PSO_BENCH launcher (supervisor clearenv() blocks PSO_BENCH otherwise).

### Dec 30 — pso-menu Retro FX + font picker + OC persistence fixes
- Retro FX (popup 14): 7 effects (ambient, flicker, glow line, signal
  dropout, sync jitter, random jitter, ghost) + power-cycle button.
  All off by default = zero cost. Post-pass architecture: composite ->
  retro_fbo -> retro_prog -> screen at 1080p (retro_rw=display_w);
  half-res chain (retro_rw=display_w/2 -> retro2_fbo + blit) exists in
  code, ~2x faster but softer. Shader optimized: band hashes for
  sync/dropout precomputed CPU-side into a 256x1 texture (updated per
  time slot), glow exp() replaced by a 256x1 LUT, flicker is a per-frame
  CPU uniform. Measured: baseline 38.7 FPS / display 21.1 ms; all 7 fx
  @100% 1080p = ~18 FPS / display 49.1 ms (was 63.8 ms before opt).
  Sync jitter has a second slider: pattern hold time in ms (rh4 key,
  retro_hold[4], default 500, range 50-2000).
- IMPORTANT in-shader finding: folding retro code into the composite
  shader kills occupancy on Mali-400 (+13-23 ms even with r_any=0 gate,
  ~55 ms total vs 30). Dedicated post-pass is mandatory.
- Font picker (popup 15): 24 fonts in assets/fonts/, live apply via
  pso_set_font_path, persisted as font_sel (23 = Unifont for CJK).
- HUD stats box now adaptive (pso_ui_text_size) and shows
  "%d° %d.%dGHz %dMHz %ums %c".
- Single instance: menu scans /proc at startup, SIGTERMs any running
  pso-menu and waits for death before DirectFB open.
- h=0 heisenbug root cause: -O3 kept `h` in a callee-saved register
  that libDirectFB/EGL/Mali clobbers without restoring (ABI violation);
  `volatile int h` in display_open fixed it. NOT zombie processes.
- OC persistence bug fixed: steppers wrote only oc_state_save (runtime
  state for ocd); oc_save (memorized /home/chiq/pso_oc_saved) was only
  written by the "Save overclock" button, so "Save settings" + menu
  restart re-applied stale clocks. Steppers now call oc_save too.
- crt toggle (popup 11 "CRT / Sweet Spot FX") was dead UI — the field
  was never read and not persisted. Now saved as "crt" and wired live:
  gates scan/vig/curve/fringe (display_effects re-bake on change),
  default on.
- User's saved session.json (Dec 30) = "sweetspot TV" preset — the
  reference UI state for the menu. Local copies:
  /tmp/fxsweep/sweetspot.json and ~/sweetspot-session.json.
  Retro FX values in it (Dec 30, v3 — all 7 fx on): ambient 45,
  flicker 8, glow 26 (mode=bottom->top, spd 40, wid 50), dropout 50
  (rate 6, density 6, depth 40, fade 96), sync 24 (hold 120 ms),
  jitter 13, ghost 20 — 1080p native chain.

## 2026-12-31 — twitch-app skeleton: display-path bug isolated

First real PSOAPP (`tools/twitch-app/`): Twitch viewer skeleton —
login/browse/player screens, PSO_FD remote input (incl. color buttons
398-401), GE-overlay video via player.c (omx-fhd+ffmpeg port of
fhd-play.sh), token file persistence, .psoapp packaging.

Supervisor patched: apps now get PSO_FD socketpair (F_SETFD cleared so it
survives execve), READY handshake, forwarded "code value" remote
packets; 174 still quits the session. psolaunch accepts non-TTY stdin
lines "code value" for scripted key injection.

Verified working on TV (psolaunch + injected keys): menu -> app ->
READY -> login -> guest -> browse -> local:test plays 1080p60 mp4 via
omx-fhd -> BACK -> quit, EXIT status=0, menu restored.

BUG (open): app shows garbage/frozen screen although the canvas texture
is CORRECT — glReadPixels dump (/tmp/canvas.ppm via TWITCH_DUMP=1 +
pso_gl_dump_canvas in glrenderer.c) shows proper dark UI + panels.
So widgets+glrenderer are fine; the fault is downstream in
display_frame_gl / EGL surface path for the app process. Differences vs
menu still to check: display_set_* init calls (effects/warp/gamma/
scan/fast/retro), pso_panel_material/frame_material/pso_crt/
pso_focus_set init, and whether the app needs the same per-frame
display_* updates. TWITCH_SOLID=1 env forces solid clear (display test),
TWITCH_DUMP=1 dumps canvas after 30 frames. Debug fprintf "twitch:*" on
stderr. Session.json "theme"/"display_path" are read by the app to
match the menu look.

## 2026-12-31 (suite) — twitch-app infini/panel analysis

Two-subagent audit of pso-env compatibility: build flags, upstream src
list, NEEDED libs, supervisor contract — all identical to pso-menu.
Confirmed: canvas FBO content is CORRECT (glReadPixels), so widgets +
glrenderer + composite shader inputs cannot produce the on-screen
infini/garbage — no GL feedback path exists (canvas/fx/lut/rows are
distinct textures, output goes to FBO 0 or scene_fbo only).

Remaining suspects, in order:
1. GE overlay plane left scanning a stale frame over DLID1 (scanout
   keeps last buffer after owner death — same class as the video
   freeze). Mitigation added: app runs lhide at startup.
2. Direct-path layer admin: SetCooperativeLevel/SetConfiguration
   results were unchecked — app could render without scanout. Now
   logged + SetOpacity(255) re-asserted on open.
3. A/B escape hatch: /home/chiq/.twitch-windowed flag file (or
   PSO_DFB_WINDOW env) forces the windowed path — config env whitelist
   only allows LANG/TZ so a file is used.

Panel bug found: pso_panel without pso_panel_material falls back to
crt.scanlines-derived contrast (=0) -> flat invisible panels. App now
sets sweetspot materials (thickness 5, gap 100, contrast 34,
gradient 80, radius 22; frame DOUBLE_CYAN w6 shadow48/75 hi100).

Also fixed: read_menu_session atoi bug (atoi(":14")=0 -> theme and
display_path never parsed); app now parses theme/display_path/
render_fast past the colon and applies display_set_fast(render_fast)
+ display_effects/set_warp/set_gamma identity init like menu.c:369-372.

## twitch-app rewrite to pso-menu standard (66fe964ad) — frozen scanout persists

- twitch.c rewritten as a mirror of menu.c: session.json via jansson, sweetspot.conf via pso_config_load_path, PSO_GLYPH_ATLAS env, menu-exact init order, per-frame opacity theme, footer with pso_control hints + desc marquee, READY after first frame, fps cap by session rate. Browse = pso_scroll_view + pso_button rows (settings-page pattern).
- PROVEN on TV: app runs clean under supervisor — APP_RUNNING -> EXIT status=0 (~21 s, login->guest->browse->video->back->quit), no SIGSEGV, READY handshake OK, "PSO presented 95 frames".
- BUG STILL OPEN: tvsnap of /dev/mem is pixel-identical across browse/video/back snaps — the scanned framebuffer is one frozen garbage frame (the "infinity" artifact). Widget tree is fine; the defect is in the display path: either display_frame_gl composite or the layer handoff. tvsnap proves the SCANOUT is garbage, not just a capture artifact.
- Next suspects: (1) display.c acquire path vs menu's — compare SetConfiguration/SetCooperativeLevel args byte-for-byte; (2) the GL canvas texture binding in display_frame_gl; (3) GE overlay plane left scanning stale frame from a previous video session (lhide runs but verify GE state); (4) run app with session.cyber=0 to bisect cyber vs plain clear.

## pso-hello staged isolation (WIP, uncommitted) — display path VALIDATED

Strategy: twitch-app set aside; minimal tools/pso-hello/ app built as an
exact calque of menu.c — compiles tools/pso-menu/{display.c,glrenderer.c,
render_fast.c} + upstream pso sources DIRECTLY (zero code duplication),
same init order, 1920x1080 canvas, PSO footer, OK/BACK/RED/GREEN exit.

Bugs found & fixed on the way:
- pso-app-* deployed via tvctl put lost +x -> supervisor trusted_binary
  rejected launch ("application unavailable"). chmod 755 after every put.
- Launch key (OK) stays queued on PSO_FD -> app read it as instant quit.
  Fixed: ignore remote input for 800 ms after start.
- APP_RUNNING in session.log is ALSO logged on EOF-before-READY
  (legacy compat, supervisor.c:130) — it does NOT prove READY was sent.
- session.json has NO "transparent" key: transparency is a top-level
  config.json flag (Session.transparent in config.h). Per-app override
  not wired yet.

Bisect result (user-verified on TV):
- clear + single panel = CLEAN (no artifacts)
- + theme/opacity + panels + pso_text + pso_text_wrapped = CLEAN
- full draw WITH pso_controls_marquee + pso_text_aligned = ARTIFACTS
  (noise over whole screen, ~51% px differ from neighbours, frames live)
- Culprit narrowed to marquee or text_aligned; marquee re-added for test.

Conclusion so far: the shared display.c/glrenderer path is fine — the
menu-proven pipeline renders correctly in a minimal app. Artifacts come
from specific widget calls, not from display init/composite/layer.

UPDATE: marquee re-added -> user confirms CLEAN. Culprit eliminated:
pso_controls_marquee is fine. Remaining suspects for the earlier
full-draw artifacts: pso_text_aligned("rendering") or the continuously
moving pso_panel (sinf animation -> panel_cache churn in render_fast.c).
Current committed draw = panels + pso_text + pso_text_wrapped + marquee
only — proven clean on TV.

## pso-app-twitch — footer scrolling text artifact (2026-12-31)

- App displays cleanly with NO footer (panels + pso_text only, transparency on).
- ANY footer with scrolling text breaks the whole screen with an "infinity"
  garbage pattern — tried upstream pso_text_marquee + pso_controls_marquee
  AND a 100% custom reimplementation using only pso_panel/pso_fill/pso_text/
  SDL clip. Same artifacts => not the marquee functions themselves.
- pso-menu uses the same marquee calls fine; pso-hello works with a single
  non-scrolling hint. Difference suspected: text volume / clip / cache path.
- Footer currently disabled in twitch.c draw_frame (`(void)draw_footer`).
- Also fixed earlier: missing pso_input_init, pso_desc_add dangling stack
  pointer (now static pool + pso_desc_reset per frame), transparent flag now
  read from config.json display.* (not session.json).

## pso-app-twitch — footer FIXED (2026-12-31, suite)

- Root cause of "infinity" artifacts: raw `SDL_RenderSetClipRect` calls in
  the footer path corrupt the whole canvas on this SDL2/GLES2/DirectFB
  stack. `pso_scroll_view_begin/end` (which also sets a clip, but through
  `pso_ui_rect` + old-clip intersect) does NOT trigger it — browse screen
  proves the widget path is safe. Upstream `pso_text_marquee` /
  `pso_controls_marquee` use `bounded_clip` -> same raw API -> artifacts.
- Working footer: custom draw in twitch.c `draw_footer()` — scrolling
  description + framed key chips, clipped via two `PsoScrollView`s
  (foot_desc_view / foot_keys_view), scrollbar moved offscreen via
  `view->bar = {-64,-64,8,8}` (pso_scrollbar draws nothing visible).
- ALSO fixed in render_fast.c (shared menu+apps): deferred texture
  destruction — label_impl (128-entry text cache) and cache_drop (64-entry
  panel cache) used to SDL_DestroyTexture immediately on eviction while
  the texture could still be referenced by queued (unflushed) SDL draw
  commands -> dangling texture -> potential garbage. Evicted textures now
  go to a retire ring, destroyed only after >1 s of p->time.
- CLOSED (misdiagnosis): the "intermittent session.assets corruption"
  ((nil) between ui_start and draw_frame) was the same clip/scroll bug
  surfacing as a frame failure — there is no separate heap/BSS bug.
  Debug fprintf's still in twitch.c ui_start/draw_frame/main can be
  removed on next cleanup.
