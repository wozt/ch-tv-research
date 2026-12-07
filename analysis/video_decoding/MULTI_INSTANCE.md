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
It is a late task-readiness failure, not direct evidence of a CMA failure.

Consequently, a free stream ID alone cannot demonstrate that task creation is
safe. It may still require framework-owned memory records, callback state,
security configuration, cache synchronization, and a teardown sequence that
will not affect TVOS.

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
