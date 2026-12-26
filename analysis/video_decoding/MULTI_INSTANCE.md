# VDEC Multi-Instance and Existing-VPU Analysis

## Scope and safety result

This document records static analysis performed on December 6, 2026. No VDEC,
CMA, Utopia, IPC, or physical-memory call was made on the television. The
result is deliberately conservative: the stock stack has stream-reservation
machinery, but the recovered evidence does **not** establish that an external
process may safely reserve, initialise, or destroy a second H.264 decoder
while TVOS owns the VPU.

The immediate practical result is a research priority, not a prototype:
follow the constructor middleware allocation and frame-export path. Do not
call `GetFreeStream` as a capability probe.

## Dec. 9 target configuration update: SUB is not provisioned

Read-only collection of the active product configuration resolves a key
ambiguity left by the generic VDEC symbols. `ProjectRule.ini` sets
`PIP_ENABLE=0` and identifies `XC_SUB_FB`, `VDEC_SUB_BITSTREAM`, and
`VDEC_SUB_FRAMEBUFFER` as the resources the disabled feature would require.
All three are absent from the active `mmap.ini`. The present `VDEC_*_SD`
definitions alias MAIN's PA and length exactly, so they cannot be counted as
separate buffers. The Device Tree has `vdec_es` and `vdec_fb` policy tags but
no SUB equivalents. This is target-product evidence that MAIN/SUB code
presence is not an enabled independent PIP route. Full details are in
`SUB_DECODE.md`; no VDEC capability probe was run.

The first middleware result is now documented in `MIDDLEWARE.md`: the VDP
record is installed after a private MMSDK/VMBX shared-configuration handoff,
not constructed from a caller-owned MMAP record. This strengthens, rather than
relaxes, the no-prototype conclusion in this report.

## Evidence and reproducibility

| Evidence | Exact local input | What it establishes | Limit |
|---|---|---|---|
| Target VDEC module | `analysis/stock/kernel/ko/utpa2k.ko` | Target symbols, call paths, locks, task lifecycle, and NDEC callback presence | Proprietary target binary; never public |
| Target platform library | `analysis/video_decoding/vdec/liblinux.so` | Userspace `MsOS_SHM_*` transport and ownership semantics | Target binary; never public |
| Target middleware | `analysis/video_decoding/mmplayer/libmmsdk.so`, `libvdplayer.so`, and `tvroot/mslib/` | Library dependency graph and resource-class strings | Target binaries; never public |
| Amazon T31 | [M7322 archive and headers](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/tree/d0011b595354dbb8da1671b61d880a683a4d8873/bootable/bootloader/uboot-mstar/t31/u-boot-2011.06/MstarCore/bsp/M7322) at `d0011b595354dbb8da1671b61d880a683a4d8873` | M7322 public API configuration and relocatable-object dependency model | Family reference, not target ABI proof |
| Amazon T1 | [UTPA2 source](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6/bootable/bootloader/uboot-mstar/t1/u-boot-2011.06/UTPA2-700.0.x/mxlib) at `30772ada19cadc785c896987c13c026a830b95f6` | GPL family model for named SHM and HVD/VPU behavior | Older family only |

The local SDK and stock inputs are ignored and excluded from the public
publication. This report contains only independently written observations and
links to public sources.

## 1. Two different `MsOS_SHM` layers

The identical API names do not identify one shared implementation.

### Userspace `liblinux.so`

Target `liblinux.so` exports:

| Function | Address | Observed behavior |
|---|---:|---|
| `MsOS_SHM_Init` | `0x41d2eca4` | Creates `ShareMemoryMutex`, requires at least `0x200000` bytes of platform SHM, then maps the shared table |
| `MsOS_SHM_GetId` | `0x41d2eed4` | Looks up or creates a named entry under that mutex |
| `MsOS_SHM_FreeId` | `0x41d2f558` | Returns success without deleting or decrementing an entry |
| `MsOS_Mapping_SharedMem` | `0x41d299e0` | Uses ioctl `0x5302`, ioctl `0x5308`, then `mmap` |
| `MsOS_CreateNamedMutex` | `0x41d29aa4` | Opens `/dev/semutex` and creates a named ioctl-backed mutex |

`MsOS_GetSHMSize` opens `/dev/semutex` and performs ioctl `0x8004530b` before
the mapping routine uses that descriptor. The shared header occupies `0x7f90`
bytes: it supports 480 records of `0x44` bytes. A record stores a name, an
offset at `+0x34`, size at `+0x38`, one-based ID at `+0x3c`, and a byte at
`+0x40`. Creation uses the first empty record, rejects overrun, records the
requested size, and advances the shared payload offset after 8-byte alignment.

Lookup requires exact name and size equality. A mismatch reaches the target
incompatible-library assertion rather than selecting a compatible subset. A
successful query returns the stored ID, size, and `mapped-base + offset`.
It neither increments the record byte nor implements a meaningful client-side
release. Therefore this is a shared registry and address-transport facility,
not evidence of a per-process ownership lease.

The five VDEC names and requested sizes found in `libapiVDEC.so` are:

| Name | Requested size |
|---|---:|
| `Linux HAL VPU` | `0x1fd` |
| `Linux HVD driver` | `0x68e7` |
| `Linux MVD driver` | `0xab0` |
| `Linux HVD HAL` | `0x10507` |
| `Linux MVD HAL` | `0x291b` |

The public T1 HVD implementation corroborates the intended family behavior:
query the named context, create and zero it only if absent, then use an
existing context as "for another process." It does not prove that the target
layouts, fields, or task policy match T1.

### Kernel `utpa2k.ko`

The target module separately exports `MsOS_SHM_Init` (`0x4bec`),
`MsOS_SHM_GetId` (`0x4ca8`), and `MsOS_SHM_FreeId` (`0x4ea4`). Static control
flow shows a mutexed 480-entry registry, allocation by `kmalloc` for smaller
objects and `vmalloc` for larger objects, zeroing on creation, and actual
entry clearing/freeing on `FreeId`.

These semantics differ materially from the userspace no-op `FreeId`. Static
analysis has not demonstrated a one-to-one binding between one of the five
userspace VDEC objects and one particular kernel registry entry. Treating them
as a single ownership system would be an unsupported inference.

## 2. What stream arbitration proves

Target module symbols establish the following control surface:

| Function | Address | Size |
|---|---:|---:|
| `MApi_VDEC_EX_V2_GetFreeStream` | `0x00324238` | `0x538` |
| `MDrv_HVD_EX_GetFreeStream` | `0x0033afec` | `0x184` |
| `MDrv_MVD_GetFreeStream` | `0x0033681c` | `0x1dc` |
| `HAL_VPU_EX_GetFreeStream` | `0x003658f0` | `0x21c` |
| `HAL_VPU_EX_ReleaseFreeStream` | `0x00365b0c` | `0xf4` |
| `HAL_VPU_EX_TaskCreate` | `0x0036a6f4` | `0xdc4` |
| `HAL_VPU_EX_TaskDelete` | `0x003665bc` | `0x588` |
| `_MApi_VDEC_EX_V2_Exit` | `0x0030b93c` | `0x8d0` |

`MApi_VDEC_EX_V2_GetFreeStream` holds a V2 mutex and routes selection to HVD,
MVD, or MJPEG. HVD in turn uses VPU stream allocation and rolls it back if the
paired step fails. `HAL_VPU_EX_GetFreeStream` serializes access and scans a
16-entry generic-N bookkeeping area before marking a candidate occupied.

This is conclusive evidence that the implementation arbitrates stream IDs. It
does not identify the number of concurrently executable H.264 decoders. In
particular, the exact public M7322 header defines `VDEC_EX_V2_MAX_DEC_NUM 2`,
whereas the target generic-N table has 16 bookkeeping positions. Neither value
alone proves the target product capability, firmware task limit, memory
budget, display routing, or coexistence with a TVOS-owned decode task.

The public header also describes `E_VDEC_EX_USER_CMD_RELEASE_FREE_STREAM` as
the cleanup control for init failure and `E_VDEC_EX_USER_CMD_SET_VPU_SHAREMEM`
as a VPU shared-memory setting. Those declarations show that reservation has
associated setup and rollback state; they are not an ABI recipe for this
firmware.

## 3. Reservation is inseparable from task and security state

The target V2 path contains secure-mode and OP-TEE-related branches before it
reaches HVD/MVD initialisation. Target teardown is not a local ID free: the
exit path can reach HVD/MVD exit and `HAL_VPU_EX_TaskDelete`. The latter
handles global VPU reset/deinitialisation-related work in the family archive
as well as the target module.

A later target relocation trace makes the teardown boundary more concrete.
`_MApi_VDEC_EX_V2_Exit` first updates resource usage and frees the stream
buffer record while holding the VDEC-side mutex, then dispatches to either
`MDrv_HVD_EX_Exit` or `MDrv_MVD_Exit` according to the stream class. The HVD
route waits for its CMA status before exit and may deinitialise VSync.
`MDrv_HVD_EX_Exit` reaches `HAL_HVD_EX_DeInit`, whose direct relocation calls
`HAL_VPU_EX_TaskDelete`; the MVD delete-task route also calls the same VPU
task deletion function. This is target code evidence, not merely a public
family inference.

The exact predicate inside the task-deletion routine that distinguishes a
last-stream shutdown from a per-stream cleanup is still not recovered. It is
therefore unsafe to assume that a second process calling `Exit` only affects
its own stream, even if stream-ID arbitration appears to succeed. The trace
also does not establish a safe reference count shared with TVOS.

The existing ES Reader failure fits this boundary. The target string is in
`HAL_VPU_EX_CheckEsReaderSupport` (`0x0036514c`), called by task creation
after firmware/configuration work, command submission, and shared-control
handling. It waits up to one second for HVD selector `0x1316` to report `2`.
This selector reads the byte at HVD shared-memory `+0x1005`; the paired host
setter `0x1112` writes and flushes that same byte. It is a late task-readiness
failure, not direct evidence of a CMA failure.

Consequently, a free stream ID alone cannot demonstrate that task creation is
safe. It may still require framework-owned memory records, callback state,
security configuration, cache synchronization, and a teardown sequence that
will not affect TVOS.

## 3a. ShareInfo and VPU SHM: recovered target contract

The following target facts are static proofs from `utpa2k.ko`; offsets are
implementation observations, not a portable C structure definition. In
particular, the unaligned global-context fields must never be recreated by an
application.

| Object / field | Target producer | Target consumer and transformation | Status |
|---|---|---|---|
| VPU secure-mode byte, global context `+0xc5` | `HAL_VPU_EX_EnableSecurityMode` | `HAL_VPU_EX_GetSHMAddr` gates its result on this byte | Target-proven |
| VPU SHM base, global context `+0xbd` | `HAL_VPU_EX_REE_SetSHMBaseAddr` after a TEE response | `HAL_VPU_EX_GetSHMAddr`; it is a physical/MIU-family base, not a CPU VA | Target-proven |
| Per-task ShareInfo base | `HAL_VPU_EX_SetShareInfoAddr` | `HAL_VPU_EX_GetShareInfoAddr` | Target-proven |
| HVD shared control block | `HAL_HVD_EX_InitShareMem` zeroes it | HVD data/control and the ES Reader handshake | Target-proven |
| MVD SHM layout | `HAL_VPU_EX_InitMVDSHM` | MVD task-specific state only | Target-proven; distinct from HVD ShareInfo |

`HAL_VPU_EX_SetShareInfoAddr` maps a main task to the first per-task slot and
the sub task to the second. For a nonzero base, the target stores the base for
task 0 and base plus `0x30000` for task 1. Its zero-base path writes the
`0xffffffff` sentinel. `HAL_HVD_EX_GetShmAddr` then makes the distinction
explicitly:

```text
if code_buffer_base == 0: return 0
share = GetShareInfoAddr(stream)
if share != 0xffffffff:
    return PA2KSEG1(share + 0x10000)
return PA2KSEG1(code_buffer_base + 0x100000 + task_id * 0x100000)
```

The value is therefore a sentinel selecting an internal fallback layout; it
is not a valid shared base. `HAL_HVD_EX_InitShareMem` unconditionally clears
`0x2000` bytes through this derived address. The `+0x1005` ES Reader byte and
the `+0xe5a` selector byte are offsets in this HVD block, not in the raw VPU
SHM base. `HAL_VPU_EX_InitMVDSHM` instead prepares MVD-specific regions at
task-relative offsets around `+0x100000` to `+0x11b400`; it neither assigns a
ShareInfo base nor supplies HVD control ownership.

No complete target C structure for `HVD_ShareMem` has been recovered. What is
demonstrated is narrower and more useful: `ShareInfoAddr` itself is a scalar
per-task address slot in the VPU HAL context, while the HVD control structure
begins at the derived address. Its target layout is not interchangeable with
the nearby public `HVD_ShareMem` declarations. Initial value, release, and
cross-process reference count for the VPU-global context remain unrecovered.

The complete target sequence before stream routing is also now recovered:

```text
MApi_VDEC_EX_V2_GetFreeStream
  -> initialise VDEC shared contexts
  -> MDrv_MVD_EnableVPUSecurityMode(flag)
  -> MDrv_HVD_EX_SetVPUSecureMode(flag)
  -> if secure: obtain TEE type
       OP-TEE: private GETSHM command -> (base, size, MIU boundary)
       -> MDrv_MVD_REE_SetSHMBaseAddr(type, base, size, boundary)
  -> reserve HVD/MVD/VPU stream records
```

This is not inferred solely from public source: the target has direct calls
to the secure-mode functions at `0x324274` and `0x324290`, the OP-TEE command
at `0x324684`, and `MDrv_MVD_REE_SetSHMBaseAddr` at `0x3246fc`. The retained
V3 source independently has the same semantic sequence. It also shows why
the historical `vdecprobe` cannot be repaired by a later preset: it acquired
the stream before enabling security, bypassing the required TEE-base
transaction.

### Task-start preconditions and command boundary

`HAL_HVD_EX_InitRegCPU` reaches `HAL_VPU_EX_TaskCreate`; neither function
creates a ShareInfo allocation. `TaskCreate` uses caller-supplied records,
converts selected virtual addresses through `MsOS_VA2PA`, emits several HVD
commands through `HAL_HVD_EX_SetCmd`, and flushes selected command/control
words before later polling the HVD `+0x1005` byte. One MVD-specific branch
calls `HAL_VPU_EX_InitMVDSHM(task, code_base, word)` before the common task
flow. It is not a replacement for the HVD block.

The exact command enum names and full argument-record layout at every
`HAL_HVD_EX_SetCmd` call have not been recovered on the target. For that
reason this report deliberately records only demonstrated selectors such as
`0x303109`, `0x30310a`, `0x303112`, and `0x303113` and does not assign them
public-family names. The demonstrable ordering is: derive/register ShareInfo,
initialise its HVD block, submit command(s) with their required flushes, then
perform the ES Reader state-2/3 handshake. A task may reach the final poll
with the sentinel fallback because no explicit target validation rejects that
fallback before task creation.

### Constructor versus retired probe

| Stage | Constructor/V2 target path | Retired `vdecprobe` | Demonstrated difference |
|---|---|---|---|
| Shared contexts | initialised in `GetFreeStream` | not proven to use same V2 transaction | Missing equivalence |
| Secure configuration | before TEE SHM acquisition | after `GetFreeStream` | Target-proven wrong order |
| VPU SHM base | private TEE response passed to `REE_SetSHMBaseAddr` | no demonstrated response/base installation | Target-proven missing transaction |
| ShareInfo | automatic per-task registration from `GetSHMAddr` | observed sentinel `0xffffffff` | Target-proven divergent state |
| HVD block | derived then zeroed by `InitShareMem` | fallback was reached, ownership unknown | No owned control block |
| `0x2303` | MVD-only supported route | passed for H.264/HVD and returned `5` | Explicit unsupported result |
| TaskCreate / ES Reader | constructor state and buffers | task creation reached, then timed out | Late symptom, not a valid session |
| Teardown | global HVD/MVD/VPU exit path | not a demonstrated matching cleanup | Unsafe to replay |

No direct constructor call to `0x2303` was recovered in the inspected
`libvdplayer`, OMX, and middleware inputs. The target V2/TEE path supplies
the VPU base through a different interface, so absence of that legacy call is
consistent with the constructor path. This is negative static evidence, not
proof that no build variant calls it.

### Memory-object cartography

| Memory object | Allocation/owner evidence | Address domain | May an independent client use it? |
|---|---|---|---|
| Userspace named `MsOS_SHM` context | shared registry | process mapping | No ownership lease |
| Kernel named `MsOS_SHM` context | kernel registry | kernel VA | No external ownership proof |
| VPU HAL global context | Utopia/VDEC global state | kernel memory | No; process-global driver state |
| TEE-returned VPU SHM base | private OP-TEE transaction | physical/MIU family | No; TEE controls lifetime |
| Per-task ShareInfo slot | VPU HAL setup | physical base or sentinel | No independent producer |
| Derived HVD 0x2000 control block | HVD init | PA then KSEG1 CPU mapping | No; address is constructor-derived |
| HVD code buffer | VDEC init record | physical | No static carve-out reuse |
| MVD task SHM | `InitMVDSHM` | task-relative physical layout | No; MVD-only internals |
| NDEC range record | constructor registered ranges | allocator metadata | No physical-memory provider |
| FB/ES/VPU MMap carve-outs | boot layout / stock framework | physical MIU range | No lease or reuse right |

The public reference used for names and control-flow comparison is Amazon T1
commit [`30772ada19cadc785c896987c13c026a830b95f6`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6/bootable/bootloader/uboot-mstar/t1/u-boot-2011.06/UTPA2-700.0.x/mxlib),
in particular `halVPU_EX.c`, `halHVD_EX.c`, and `apiVDEC_EX.c`. It is a public
GPL-family reference, not a claim that the target firmware ABI is identical.
The local Utopia mirror was used only as a non-published comparison input
because it carries proprietary notices.

## 4. M7322 archive comparison

The T31 archive contains separate objects for V2 API, HVD, MVD, and VPU:
`apiVDEC_EX_v2.o`, `drvHVD_EX.o`, `drvMVD_EX.o`, and `halVPU_EX.o` among
others. `halVPU_EX.o` contains a normal symbol table and individual relocation
sections; it has no recovered debug section. Its relocations show:

* free-stream allocation and release call mutex helpers;
* task creation and deletion call VPU state, reset, code-loading, and mutex
  helpers; and
* HVD free-stream routing depends on VPU allocation and release.

Several same-named functions differ in size from the target module. For
example, archive `HAL_VPU_EX_GetFreeStream` is `0x83c` versus target `0x21c`,
and archive `TaskCreate` is `0x17dc` versus target `0xdc4`. The archive is
therefore valuable structural evidence, but cannot supply target structures,
control values, or a runnable sequence.

## 5. Middleware and PiP paths

The target dynamic dependency graph establishes:

```text
TVOS
 ├─ libmmplayerservice / libmsrv_mmplayer
 │   └─ libmmsdk.so
 │       ├─ libmmsdk_porting.so
 │       └─ libvdplayer.so
 └─ libapiVDEC.so and other platform libraries
```

`libmmsdk.so` imports `MApp_MediaCodec_Initialize` and
`MApp_MediaCodec_Destroy` from `libvdplayer.so`, and contains resource-class
names for VDP shared memory, VDEC CPU memory, framebuffers, and stream buffers.
This is strong evidence that the middleware is the high-priority candidate for
the missing resource-record producer or its owner. Follow-up tracing now
establishes that the record stored by the `libvdplayer` H.264 constructor at
`+0x324` is installed after the MMSDK video-create path drives a private VMBX
handoff of a larger shared configuration. It does not establish a callable
`libmmsdk` construction API, the configuration layout, allocation ownership,
or a safe destroy path; see `MIDDLEWARE.md`.

The presently recovered `MM_GetVideoDataBufferInfo` IPC is not a frame-export
route. It passes a media-item ID and selector and returns one scalar plus
status, not a descriptor, file descriptor, fence, release token, or image.
The PiP manager exports traveling/preview callback names, but its dynamic
dependencies do not prove VDEC ownership or application-frame transfer. Its
live route remains excluded because prior native PiP/XC investigation is a
documented unsafe dead end.

## 6. Architecture decision

| Route | Current evidence | Primary missing proof | Decision |
|---|---|---|---|
| A. Direct VDEC multi-instance | Stream reservation and rollback bookkeeping exist | Target-safe allocation, context isolation, task coexistence, cache and frame-release contracts | Do not implement or test |
| B. Constructor middleware | Private VMBX handoff into the internal VDP record is now traced | Complete message/configuration ownership plus a sanctioned decoded-frame export/release interface | Continue static analysis only |
| C. Existing service/PiP IPC | Service and preview controls exist | A descriptor-bearing, owned-frame IPC ABI; safe PIP display path | Not demonstrated; do not invoke |

Route B is preferred for further research because it is the only one already
in the constructor's allocation and player lifecycle. This is not permission
to attach to, control, stop, or introspect TVOS processes. The next acceptable
work is offline cross-reference recovery from middleware factories to the
`libvdplayer` resource-record setter, followed by recovery of a documented
frame-export and release contract if one exists.

## Hardware-test gate

Before a hardware proposal, all of the following must be demonstrated for one
route: allocator/resource ownership, exact coexistence rules, full init and
rollback ABI, CPU/VPU cache protocol, security/TEE requirements, frame
descriptor and fence ownership, exactly-once frame release, and teardown that
cannot reset or free TVOS resources. Until then, the VDEC backend remains
fail-closed. The existing GPU renderer continues to accept only buffers owned
by this application.

## 7. Target stream arbitration and VPU lifecycle (Dec. 7)

This update separates a *stream slot* from a hardware decoder. It is based on
static disassembly of target `utpa2k.ko`, cross-checked against the GPL Amazon
T1 tree at [`30772ada19cadc785c896987c13c026a830b95f6`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6/bootable/bootloader/uboot-mstar/t1/u-boot-2011.06/UTPA2-700.0.x/mxlib)
and the local non-published Utopia mirror. No VDEC, OMX, CMA, MMap, SHM, or TV
operation was performed.

### 7.1 What `GetFreeStream` reserves

Target `HAL_VPU_EX_GetFreeStream` (`0x003658f0`, 0x21c bytes) takes a VPU
mutex and changes a state byte in a 16-entry VPU stream table:

| Request | Selection | Marker | Result |
|---|---|---|---|
| Main | Scan 16 entries for a main-bit ID in `NONE` state | `GET` | matching encoded ID or zero |
| Sub | Scan 16 entries for a sub-bit ID in `NONE` state | `GET` | matching encoded ID or zero |
| MVC | Require entries 0 and 1 unused | `GET_MVC` in both | MVC main-view ID or zero |
| Generic N | Accept only values 3 through 18, bind `N` to entry `N - 3` | `GET` | that entry's ID or zero |

`HAL_VPU_EX_ReleaseFreeStream` maps an encoded ID back to index 0, 1, or an
N-stream low nibble, then clears `GET` or both MVC markers. It is rollback for
a failed paired allocation, not a process ownership release. No PID, client
token, process lease, or process-specific reference count was recovered.

`MApi_VDEC_EX_V2_GetFreeStream` adds another lock and routes H.264/HVD through
`MDrv_HVD_EX_GetFreeStream`; MVD and MJPEG use their own drivers. HVD gets a
VPU slot and a matching HVD slot, rolling the VPU reservation back if the HVD
step fails. It also executes target security/TEE branches before selection.
Thus `GetFreeStream` mutates global state and remains prohibited as a probe.

The 16 generic records do **not** prove sixteen hardware decoders. The closest
public M7322 header exposes `VDEC_EX_V2_MAX_DEC_NUM = 2`, while the family
implementation models main/sub and exclusive MVC. Target firmware capacity,
codec mixing, and concurrent H.264 capacity remain unknown. The supported
conclusion is **16 software records; hardware capacity not demonstrated**.

### 7.2 First task versus later task

The target task creator is `HAL_VPU_EX_TaskCreate` (`0x0036a6f4`, 0xdc4
bytes). Its direct calls establish this state machine:

```text
reserved VPU/HVD stream
  -> take global VPU mutex and derive task offset from stream ID
  -> task count == 0: global VPU/FW/controller/shared-control setup
     task count > 0: per-task hardware setup with already-live firmware
  -> configure share-info, mode, BBU/code/bitstream/frame parameters
  -> issue HVD/VPU create-task command; flush/read controller memory
  -> wait for task-command-ready acknowledgement
  -> run target ES Reader readiness check
  -> record decoder type; increment global task count
```

The target directly calls `MsOS_VA2PA`, `MsOS_PA2KSEG1`, `MsOS_ReadMemory`,
`MsOS_FlushMemory`, `HAL_VPU_EX_IQMem_Init`, `HAL_VPU_EX_InitMVDSHM`, and
`HAL_HVD_EX_SetCmd`; it has no direct MMA-provider call. The GPL family source
corroborates that the first task loads/configures the controller, while a later
task initializes task-local hardware, optionally loads VLC data, and uses the
existing VPU firmware. It also checks a second-task firmware workspace before
the create command. This is constructor coordination, not independent task
creation: target rollback after any pre-increment failure is not reconstructed.

### 7.3 Last-task deletion is global

Target `HAL_VPU_EX_TaskDelete` (`0x003665bc`, 0x588 bytes) sends a
delete-task command, waits for the task state, clears selected task/decoder
state, releases external stream state, and decrements the same global count
under the VPU mutex. Target disassembly directly reaches
`HAL_VPU_EX_ReleaseExtStream`, `HAL_VPU_EX_SwRst`, and `HAL_VPU_EX_DeInit`.

```text
per-stream Exit -> delete-task acknowledgement -> decrement shared task count
  count != 0 -> clear selected share-info; per-task hardware deinit
  count == 0 -> software reset + global VPU deinit + clear all task state
```

The public family source supplies names to the target branches and shows
timeout handling marks firmware state failed. It does not make the target
timeout route safe. Most importantly, a zero transition resets/deinitializes
the VPU. An external process cannot prove that a shared count includes every
TVOS task or that a stale context view cannot corrupt it. Independent `Exit`
is therefore not safe.

### 7.4 Named SHM coordinates, but does not isolate clients

Target userspace has named VDEC/VPU/HVD/MVD shared contexts; the target kernel
has a separate registry whose allocation/free semantics differ. The GPL
reference's `_VDEC_Init_Share_Mem` creates and zeroes `"Linux VDEC driver"` for
a first client, while a later process attaches the existing `VDEC_EX_CTX` and
restores register bases. That context contains `bUsed`, per-stream attributes,
NDEC state, and the API mutex. It is evidence for family cross-process
coordination, not an external-client authorization. Target evidence contains
the same named VDEC context and global registries, but no compatible layout,
PID/client authorization, lease, or safe external constructor is recovered.

### 7.5 NDEC is stream-index allocation, not a new-memory provider

Target V2 initialization mutex-protects NDEC registration/use before task
start. It accepts frame classes 1/2/3 and bitstream classes 0x101/0x102;
OMX's 0x201 is not accepted by that NDEC registration switch. The reference
allocator has one main allocator, a fixed block pool, optional nested
allocators, and one record per stream index:

| Record | Block IDs | Behaviour |
|---|---|---|
| FB1 / `FB_MAIN` | `FB1Main`, `FB1Sub` | Split/record the stream's frame range |
| FB2 / `FB_SUB` or bandwidth | `FB2Main`, `FB2Sub` | Same, optionally second CMA pool |
| BS / `BS_MAIN` or `BS_SUB` | `BS1Main`, `BS1Sub` | Split/record bitstream range |

Blocks are marked allocated, recorded by stream index, and released from those
same IDs; no process field exists. Nested blocks may deliberately subdivide a
parent but cannot be fabricated by a caller. The target dynamic-CMA callback
also consumes these registered per-stream records and reports ranges to HVD;
it does not create physical memory. NDEC can partition constructor-registered
ranges among constructor-managed streams, but cannot grant TVOS reservations
to our process.

### 7.6 Boot ownership and real secondary-feature evidence

```text
MBoot parses CONFIG:mmap.ini and supplies LX_MEM/LX_MEM2 layout
  -> Linux receives RAM banks and vendor MIOMAP/MPOOL services
  -> TVOS/libMMAPInfo and PT_MMAP read metadata
  -> MMSDK/OMX select existing records and VDEC registers ranges
  -> NDEC subdivides registered ranges by global stream index
```

`PT_MMAP_GetBuffer` copies metadata; it never creates a reservation, maps a
new owner, or installs a lease. The known VDPLAYER/AVPLAYER/WiDi/VDEC entries
therefore remain constructor-owned boot reservations.

Static strings identify media/USB/DLNA playback, preview/thumbnail, WiDi, and
legacy PiP control. None proves a separate H.264 decoder beside HDMI3:

| Feature | Evidence | Missing proof |
|---|---|---|
| Media, USB, DLNA | MMSDK/MDMP/media-browser interfaces | Concurrent decode and CPU-frame export |
| Preview, thumbnails | `MM_BeginPreview`, `MMSDK_SetPreviewMode`, `MMSDK_GetThumbnail` | General session API, HDMI3 coexistence, owned frames |
| WiDi | WiDi service strings and WIDI buffer label | Active product support and VDEC allocation route |
| Legacy PiP | Control/pipeline strings; product config says `PIP_ENABLE=0` | Supported lifecycle; this remains an unsafe dead end |

Preview/PiP paths reach stock pipeline/XC display code and are not to be
invoked.

### 7.7 ES Reader condition and architecture decision

`HAL_VPU_EX_CheckEsReaderSupport` is called from target task creation at
`0x0036b104`, immediately after a `HAL_HVD_EX_SetCmd` submission and
`MsOS_ReadMemory`. It derives a task index from the encoded stream ID. In
applicable states it queries HVD selector `0x1316`: zero bypasses the poll;
otherwise it must become `2` within one second. Target `HAL_HVD_EX_GetData`
implements that selector as an unsigned byte at HVD shared-memory `+0x1005`.
The paired setter `0x1112` stores an unsigned byte at the same offset and
flushes memory; success writes `3`. Thus this is a bidirectional CPU/VPU
handshake. No host writer of `2` was recovered, so VPU/HVD firmware is the
high-confidence producer, conditioned on a valid shared-control registration.

Selector `0x1315` is independent: it returns bit 3 of shared byte `+0xe5a`.
When set, task creation calls `HAL_EX_ClearTSPInput` and then still writes
`0x1112 = 3`; it does **not** retry the state-2 poll. The target symbolic names
are unavailable and the closest public headers lack these fields, so the
numeric selectors must not be assigned a reference-source enum name. The
historical invalid ShareInfo address (`0xffffffff`) followed by this timeout
is consistent with missing shared-control registration, but does not prove the
specific omitted action. Allocation ownership, registered ranges, VPU shared
control, cache ordering, source/mode, security, and firmware communication
remain hypotheses, not causes.

The triggering operation is identified only at the safe level supported by the
target: `TaskCreate` invokes `HAL_HVD_EX_SetCmd` with a task-specific selector
and a packed argument containing the task/firmware context, then reads memory
and enters the handshake. The final command's symbolic selector and firmware
handler are not recoverable from the stripped target binary, so they must not
be fabricated from a public HVD variant. The first task additionally takes the
global firmware/controller path; later tasks use existing global state before
their per-task setup. No evidence yet distinguishes their `+0x1005` state
machine or grants safe coexistence with TVOS.

| Route | Evidence | Missing proof | Decision |
|---|---|---|---|
| A. Direct VDEC/new allocation | No target-safe provider | Allocation, cache, task, teardown | Rejected |
| B. Direct VDEC/NDEC | Stream-index subdivision exists | External authorization/ownership | Rejected |
| C. OpenMAX | Correct order and tokens partly known | Stock ownership, global exit, output release | Static reference only |
| D. MMSDK session | Constructor resource path exists | Authorized session, destroy, owned-frame export | Best static-research route |
| E. Existing service | Playback/preview/thumbnail controls | Compressed input plus owned images IPC | Not demonstrated |

No validation protocol is justified. The first required proof is a documented,
externally authorized session/stream lease whose allocation, rollback, and
close cannot alter TVOS's global task count. Until then `tools/pip` accepts
only application-owned I420 frames.

## 8. Utopia module transport and VDEC instance lifetime (Dec. 7)

This section reconstructs the Utopia boundary without calling it. It compares
the retained target `analysis/stock/mslib/utopia/liblinux.so` and
`analysis/stock/kernel/ko/utpa2k.ko` with the GPL Amazon T1 UTPA2 reference
at commit
[`30772ada19cadc785c896987c13c026a830b95f6`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6/bootable/bootloader/uboot-mstar/t1/u-boot-2011.06/UTPA2-700.0.x/mxlib).
The reference supplies architecture, not an M7322 ABI promise. Target
disassembly supplies the target claims below. No target process, device,
ioctl, Utopia module, or VDEC path was touched.

### 8.1 Exact target boundary

| Stage | Target evidence | Operation | Security conclusion |
|---|---|---|---|
| User proxy | `liblinux.so:UtopiaOpen` | Allocates a 16-byte user wrapper; for kernel-mode modules opens `/proc/utopia` and sends `0xc00c5501` (`SetMODULE`) with module ID, version, and attribute pointer | Module open is state-changing; it is not a discovery operation |
| User proxy | `liblinux.so:UtopiaIoctl` | Sends `0xc0085503` (`IoctlMODULE`) with a module command and user argument pointer | The command ABI is adapter-specific, not a generic VDEC ABI |
| User proxy | `liblinux.so:UtopiaClose` | Sends `0xc0045504` (`CloseMODULE`), then closes the descriptor and frees the wrapper | Close reaches module teardown; closing a handle is not harmless rollback |
| Kernel adapter | `utpa2k.ko:utopia_proc_open/ioctl/release` | Stores one adapter record per opened file; `SetMODULE` installs that module's adapter callback, then calls kernel `UtopiaOpen`; `IoctlMODULE` dispatches via that callback; `CloseMODULE` calls kernel `UtopiaClose` | The file descriptor binds a process operation to a kernel instance, but does not prove exclusive hardware ownership |
| User VDEC module | `libapiVDEC.so:VDEC_EXRegisterToUtopia` | Target registration creates module `0x1a`, pool 0, one two-byte resource, and installs the V2 Open/Close/Ioctl callbacks | Its two-byte resource is not held across a V2 instance; this is not a decoder lease |
| Kernel VDEC adapter | `utpa2k.ko:VDEC_EX_adp_Ioctl` (0x21cc bytes) | Validates/copies the VDEC command graph before VDEC V2 dispatch | Private user pointers and layouts must not be fabricated |

The target build strings identify an M7322 `KERN_MODE` UTPA2-700 build. This
matches the user-proxy direction above. It does not show that the recovered
Amazon sources were compiled into the TV, so no reference structure size,
module ID, or VDEC command number may be reused.

### 8.2 Framework objects and identities

The public Utopia design has three separate object levels. Target symbols
cover all corresponding core operations (`UtopiaInit`, `Open`, `Close`,
`Ioctl`, `InstanceCreate/Delete/GetPrivate`, `ModuleCreate/Register/
SetupFunctionPtr`, and `ResourceCreate/Register/Obtain/Release/GetPrivate`).

| Object | Construction/lifetime in reference | Identity/ownership evidence | What it is not |
|---|---|---|---|
| Module | Registered once during `UtopiaInit`; holds Open/Close/Ioctl callbacks and shared module/resource-pool state | Global module ID; target contains `VDEC_EXRegisterToUtopia` | A per-client decoder |
| Instance | Created by the module Open callback; has module-specific private state; destroyed by module Close | The kernel reference records `current->tgid`; target has `UtopiaInstanceGetPid`, PID-root, and instance-table symbols | A hardware-stream lease |
| Resource | Shared-memory private payload in a resource pool; `Obtain` marks it in-use under a semaphore/mutex; `Release` clears it | Reference records the holder PID only while obtained; target exports `UtopiaResourceGetPid` and `UtopiaResourceRelease` | An allocation from CMA/MMA or a VDEC frame buffer |
| `/proc/utopia` file | Kernel adapter private data stores callback plus one current module instance | Linux file descriptor and process context | An authorization boundary separating TVOS from another caller |

Target disassembly proves that its VDEC module follows the same critical
lifetime distinction. `VDEC_EXRegisterToUtopia` registers module `0x1a`, pool
0, and one resource whose private payload is exactly two bytes. Its
`VDEC_EX_V2_Open` obtains that resource, reads its private data, releases it
immediately, and only then creates a `0x2c` (44-byte) instance-private
function-table object. `VDEC_EX_V2_Close` performs the same short
obtain/read/release sequence before deleting the instance. The reference
names its analogous two-byte payload as `u8DecoderInUse[2]`, but the target
does not prove that the reference's disabled tracking branch executes. The
target proof is nevertheless sufficient to reject a pool-resource or instance
as an exclusive decoded-video, hardware, allocation, or frame reservation.

### 8.3 What actually gates a VDEC stream

```text
per-process file descriptor
  -> Utopia adapter instance
  -> VDEC V2 module callback
  -> GetFreeStream global VDEC mutex/context
  -> HVD/MVD selection and VPU stream bookkeeping
  -> task creation, shared control, NDEC range registration, firmware state
```

The Utopia instance is therefore necessary transport in the vendor stack but
is insufficient for an independent decode session. Stream reservation occurs
later and modifies shared VDEC/HVD/MVD/VPU state. The target's last-task
deletion can reset/deinitialize that global VPU state. PID bookkeeping in the
framework cannot repair an application that acquires a global stream and then
causes the count to reach zero while TVOS still depends on it.

The target contains `utopia_proc_release`, but only its exact explicit
`CloseMODULE` path is proven to dispatch module Close from user space. No
assumption is made about cleanup on an abnormal process exit, optional garbage
collection configuration, or recovery of an interrupted VDEC transaction.

### 8.4 Architecture comparison and decision

| Architecture | Acquisition | Isolation | CPU output | Cleanup | Verdict |
|---|---|---|---|---|---|
| Direct VDEC | `GetFreeStream` modifies global VDEC/HVD/MVD/VPU state | No external ownership or coexistence proof | No application-owned frame mapping/release contract | `Exit` can reach global task deletion | Rejected |
| Utopia VDEC | Module `0x1a` creates a `0x2c` private object after a transient pool-0 check | Instance/file identity exists, but resource is immediately released and no stream is owned | No ES/FB/frame allocation or export | Instance delete is distinct from later global VDEC exit | Rejected |
| Utopia VDEC exclusive | No observed public admission, availability event, or durable lease | No proof that HDMI3 leaves VDEC free or that TVOS cannot race | None | No complete outside-client rollback contract | Not testable |
| OpenMAX | `MsVdecOpenInteral` calls global `GetFreeStream` | No independent Utopia owner; imports global MApi VDEC | Stock-owned CPU copy/detile path only | `OMX_FreeHandle` can call global VDEC exit | Static reference only |
| VDPlayer / VMBX | Class `0x15` command `1` accepts a physical configuration address and installs an internal record | The producer, physical backing, cache handoff, and VPU-global isolation are unrecovered; `0x2b` is a separate still-image class | No client-owned frame descriptor, map, fence, or release token | Worker and VDEC teardown are stock-global/private | Static reconstruction only |
| MMSDK | Private item registration and current-item/slot checks | No client authorization or item-ownership contract | No FD, plane mapping, fence, or release token | Private delete/finalize sequence not recovered | Static research only |
| MMPlayerService | Constructor service owns media graph and resources | Service-private, not an external lease | No application-owned decoded-image export | Service lifecycle is private | Do not touch |

The rows distinguish direct target evidence from reference architecture as
described above. They do not prove that no future sanctioned interface exists;
they do prove that none of the recovered paths is a safe test route.

### 8.5 MAIN, SUB, and N-stream finding

The retained message `GetFreeStream Fail: Not Support Multi Main Stream. i:0`
appears before session A's successful retained initialization. The closest
VDEC3 reference searches used stream attributes and rejects another request
whose *original stream* is MAIN; it has a parallel rejection for SUB. That
explains the message as a logical-stream admission conflict. It does not prove
that two hardware tasks were live, that the existing MAIN belonged to the
calling process, or that MAIN may be borrowed after the failure.

The public T1 revision has a different N-stream branch: it asks the driver for
an available N stream and therefore is useful only as a family comparison.
The target's `HAL_VPU_EX_GetFreeStream` generic-N table and HVD/MVD routing
prove bookkeeping, while its runtime capacity and supported combinations are
unrecovered. The only target-log fact is serial reuse of index 0. No MAIN,
SUB, or N-stream configuration is a safe external test.

### 8.6 Independent-session decision

| Required property | Demonstrated? | Consequence |
|---|---:|---|
| Process/file-associated Utopia instance | Yes | Describes transport only |
| Module Close dispatch on the normal explicit path | Yes | Teardown is state-changing |
| PID-tagged framework resources in a close reference | Reference only | Does not establish target VDEC ownership |
| Exclusive VDEC stream lease for an external process | No | Do not call `UtopiaOpen`/`GetFreeStream` |
| Separate VDEC/HVD/MVD/VPU contexts from TVOS | No | Do not initialize or close VDEC |
| Application-owned ES/FB/control allocation and cache contract | No | Do not submit compressed input |
| Owned decoded-frame export/release contract | No | Do not connect VDEC to GLES |

The direct PIP VDEC route remains rejected. The only permitted PIP data path
is application-owned raw I420 to the GLES renderer. Further work may statically
recover constructor ownership and an authorized export contract, but must not
activate Utopia or resurrect `vdecprobe`.
