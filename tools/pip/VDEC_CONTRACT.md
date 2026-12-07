# Independent VDEC Contract: Evidence and Missing Proof

> **Related renderer boundary (Dec. 6, 2026):** `OMXVideoRenderer` is not a
> direct VDEC-frame export. Its stock detiler callback descriptor carries a
> bus address and opaque native bookkeeping, without a demonstrated CPU/EGL
> mapping, fence, or release token. Do not use it to bypass the independent
> VDEC ownership gate. See `analysis/video_decoding/STAGEFRIGHT_OMX.md`.

## Target observations

The target's `libvdplayer.so` H.264 constructor consumes a non-null record
stored in its context at offset `+0x324`. Its observed path converts several
virtual-address fields with `MsOS_VA2PA` before filling VDEC configuration.
Observed field uses include bitstream VA/size at record `+0x30/+0x34`, firmware
or code VA/size at `+0x38/+0x3c`, and frame VA/size at `+0x40/+0x44`.
The legacy `MApi_VDEC_EX_PreSetControl` wrapper does **not** pass every raw
legacy enum value through unchanged. Target `utpa2k.ko` function
`FUN_0030a990` translates the historical EX enum into the V2 enum before its
`UtopiaIoctl` dispatch. Earlier notes incorrectly applied the direct V2 names
to the legacy values used by OpenMAX and VDP. The distinction is now proven:
legacy `0x2318` maps to V2 `0x2319` (`CAL_FRAMERATE`), while legacy `0x2319`
maps to V2 `0x231a` (`SET_BUFFER_INFO`). Direct V2 `0x2318` is
`PRESET_STC`. Neither API variant or parameter may be replayed by this
project.

## OpenMAX legacy-preset translation (static proof, Dec. 7)

`libOMX.MStar.so` calls the **legacy** EX wrapper, not the V2 entry point.
The target mapper and the two M7322 headers give the following exact mapping
for every preset used in `MsVdecInit`.

| Legacy value used by OMX | Target V2 value after mapper | Legacy name / observed argument | Target precondition and result |
|---:|---:|---|---|
| `0x230a` | `0x230a` | `FORCE_8_BITS`; scalar `1` on a conditional path | V2 dispatcher stores a pre-init byte. The condition selecting it is internal to OMX. |
| `0x230b` | `0x230c` | `MFCODEC`; scalar `0` or `2` | V2 dispatcher accepts it only before init and stores configuration. |
| `0x230c` | `0x230d` | `VDEC_FEATURE`; scalar `1` on a conditional path | Target dispatcher logs the V2 feature command and stores a pre-init word. |
| `0x230d` | `0x230e` | `DYNAMIC_CMA`; scalar `1` | Pre-init dynamic-CMA enable. It is not a CMA allocation and does not identify a pool. |
| `0x230f` | `0x2310` | `CONNECT_DISP_PATH`; address of an 8-byte zeroed local record | Pre-init display-path configuration. The target parameter structure is still not fully typed. |
| `0x2319` | `0x231a` | `SET_BUFFER_INFO`; address of a 16-byte `{type, base, size, config}` record | V2 registers an existing range for NDEC/VDEC; it does not allocate or CPU-map it. |

`MsVdecInit` obtains the latter records from `MS_OSAL_MmapGetInfo`, not from a
per-instance allocator. The target parser resolves the observed IDs exactly:
`0x17` is `E_MMAP_ID_VDPLAYER_DATA`, `0x18` is
`E_MMAP_ID_VDPLAYER_BITSTREAM`, `0x13` is `E_MMAP_ID_AVPLAYER`, `0x20` is the
zero-length `E_MMAP_ID_MAD_COMMON`, `0x14` is
`E_MMAP_ID_WIDI_STREAM_BUFFER`, and `0x24` is
`E_MMAP_ID_VDEC_BITSTREAM`. All are MIU0, uncached, boot-time static entries
with `CMA_HID 0`; none is an application allocation. The paired observed type
values are `0x101`, `0x102`, `1`, `3`, `2`, and `0x201` respectively. Their
target enum names are still unknown. These numeric IDs must not be used by an
application: the static lookup proves a stock reservation dependency, not an
allocation right.

The direct V2 dispatcher additionally calls NDEC range-registration helpers
for the relevant type classes. This agrees with the prior target proof that
NDEC records pre-existing physical ranges. It does not show who allocated
them, establish a CPU mapping, or establish cache maintenance.

## Physical-memory provider audit (static only, Dec. 7)

The allocation question was deliberately re-opened upstream of NDEC. The
reproducible command below inspects every extracted ELF in the stock and OAD
trees as well as every ELF member of the local rootfs archive. It reports a
branch relocation as a direct call and an `ABS32`/`GLOB_DAT` relocation as an
address-table reference; it does not execute or load a target binary.

```sh
python3 scripts/inventory_cma_calls.py analysis/stock analysis/oad_deploy \
    tvtree/tv_rootfs_20261203.tar.gz
```

The result contains no user executable or multimedia library that imports a
direct branch to `MApi_CMA_Pool_Init`, `GetMem`, `PutMem`, or `Release`.
`liblinux.so` and `libMsOS.so` *define* the four Utopia wrappers. The only
other references are the four `R_ARM_ABS32` export-table entries in
`utpa2k.ko`; their target callback has already been disassembled and does not
call them. The stock/OAD copies are byte-identical within each wrapper pair.
This establishes an important negative result: the local constructor corpus
does not contain a demonstrated CMA-pool owner for a second VDEC session.
It does not prove that no such client ever existed on another product.

### CMA pool: exact reference contract and target boundary

The closest public M7322 reference is Amazon T22 commit
[`5254e59183c97588fce38cb64624997c0ec9bb47`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/tree/5254e59183c97588fce38cb64624997c0ec9bb47),
Linux 4.9. Its dual GPL-2.0-only/BSD-3-Clause headers define the ABI in
`kernel/mstar/t22/4.9/drivers/mstar2/include/mdrv_cma_pool_{io,st}.h`; the
implementation is
`kernel/mstar/t22/4.9/drivers/mstar2/drv/cma_pool/mdrv_cma_pool.c`. T31
commit [`d0011b595354dbb8da1671b61d880a683a4d8873`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/tree/d0011b595354dbb8da1671b61d880a683a4d8873)
contains a related 4.9 implementation, but it is not byte-identical and is
not treated as a target ABI assertion. T1 commit
[`30772ada19cadc785c896987c13c026a830b95f6`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6)
supplies the older userspace `drvCMAPool.c` reference.

The T22 driver creates `/dev/cmapool`, but `INIT` does **not** create a heap.
It opens `/dev/ion`, resolves the supplied heap number through
`ion_get_heap_dev(client, 1 << heap_id)`, and derives the MIU index, physical
base, and size from that pre-existing heap's `cma_area`. Thus a heap ID is an
ION heap bit index determined by platform boot configuration, not an
application-created pool name. The public M7322 header labels 19 as a VDEC
heap on that reference platform, but no target evidence authorises using 19
or any other number here.

For a valid heap and the same open-file owner, `ALLOC` requires an explicitly
chosen offset and length, both aligned to 8 KiB. It reserves precisely that
range with `dma_alloc_at_from_contiguous`; it is not an allocate-anywhere
interface. The driver's allocation list records the process group leader PID;
`FREE`, `RELEASE`, and file close release only that owner's ranges. The
Utopia wrapper uses a 4-KiB requested alignment, but this is not sufficient:
the driver independently rejects 4-KiB-only offsets or lengths under the
8-KiB policy. The wrapper's optional `MAP_VMA` reserves a process VA range for
the whole heap and maps allocated pages later; it also registers a PA-to-VA
range with MPool. None of those operations grants permission to select a heap
or makes a VDEC resource private.

`CMA_FLAG_CACHED` chooses cached versus write-combined mappings in the
reference driver. Its 4.9 allocation fast path explicitly does not flush the
new allocation; no generic application-side flush sequence is thereby
established. Consequently an allocation proposal must prove the target heap,
the map attribute, producer/consumer cache direction, and close/release order
before it can be tested. No `/dev/cmapool` open, ioctl, mapping, or probe was
performed for this research.

### MMA is a real target allocator, but not a proven VDEC allocator

Unlike CMA-pool calls, the target kernel symbol table contains a complete
MStar Memory Allocator (MMA): allocation, mapping, flush, dma-buf export,
ION bridge, IOVA reservation, DT parsing, and TEE/MPU authorization. Target
`utpa2k.ko` also contains the Utopia `MsOS_MMA_*` wrappers. The stock DirectFB
system plugin `libdirectfb_devmem.so` has actual `R_ARM_JUMP_SLOT` calls to
`MsOS_MMA_Init`, `Alloc`, `map`, `unmap`, `getinfo`, `free`, and `Exit`.
This is a demonstrated constructor allocation/free cycle for graphics
surfaces, not merely an imported symbol.

The T22 MMA source is at
`kernel/mstar/t22/4.9/drivers/mstar2/drv/mma/` (same dual license header in
its UAPI). `MMA_IOC_ALLOC` takes a 16-byte **buffer tag**, length, security
flag, and returns both an address and dma-buf FD. The allocator resolves the
tag with `mma_of_get_buftag_info`, checks its maximum, derives an ION heap and
flags, allocates ION, attaches/maps the dma-buf, then returns either a CMA PA
or an IOVA depending on the tag's heap type. `MMA_IOC_QUERY_BUFTAG` and
`GET_HEAPINFO` expose only configured tags. `MMA_IOC_FLUSH` calls
`Chip_Flush_Cache_Range` for the supplied CPU VA range; it is a CPU cache
operation, not a VDEC completion fence.

The target has IOMMU and dma-buf kernel support, but no evidence identifies
the VPU as an IOMMU client or proves that an MMA address returned for a
graphics tag is meaningful to HVD/MVD. The active target VDEC CMA callback
uses NDEC records and has no `MsOS_MMA_*` call. The target's MMA buffer-tag
table, a valid VDEC-specific tag, its heap/MIU type, and VDEC acceptance of
the returned address are all still unknown. Tags and heap IDs must therefore
not be guessed or queried on hardware.

### Provider and route decision table

| Route | What is proven locally | Missing target proof / result |
|---|---|---|
| A — CMA pool | Utopia wrapper ABI; public T22 driver ownership, 8-KiB range contract, and release model | Target heap ID, heap availability, safe mapping/cache rules, a constructor caller, and VDEC coexistence. Rejected for testing. |
| B — MMA | Target kernel allocator and dma-buf support; DirectFB performs a real graphics allocation lifecycle | Target tag table and VDEC-specific tag; PA versus IOVA semantics for VPU; VDEC import/registration and isolation. Promising evidence, but not testable. |
| C — resource manager | VMBX/constructor handoff exists | No documented service API granting an independent VDEC lease or private allocation. Not a route. |
| D — generic Linux | Kernel dma-buf and ION primitives exist | No userspace heap contract or VPU DMA/IOMMU attachment contract. Not a route. |
| E — existing decoder service | OMX/VDP own a stock global VDEC path | No safe independent session/export/release ABI; shared HVD/MVD/VPU objects remain a hard block. Not a route. |

MPool, MIOMAP, and the six recovered MMap entries remain mapping or
reservation mechanisms, not allocators. They cannot convert an application
range into an owned VDEC resource. The minimum memory size for a standalone
decoder likewise remains unknown: the public API can query frame-buffer use,
but no target-safe call or target sizing formula has yet tied that result to a
private VPU instance. The required next static evidence is the target MMA
buffer-tag configuration and a target VDEC path that accepts a fresh
allocator-owned range without attaching to TVOS global state.

## Recovered 0x8d initialisation wire record (static proof, Dec. 7)

Immediately before `MApi_VDEC_EX_Init`, target `MsVdecInit` clears a local
`0x8d` buffer and copies precisely the first `0x8d` bytes of its prepared
parameter block into it. The field order matches the legacy M7322
`VDEC_EX_InitParam` semantics, with an explicitly packed target wire layout:

| Offset | Size | Demonstrated semantic field |
|---:|---:|---|
| `0x00` | 4 | version |
| `0x04` | 4 | codec type |
| `0x08` | `0x38` | firmware/code/frame/bitstream/driver-process/VLC address-size pairs, debug level, firmware source |
| `0x40` | `0x37` | source mode, timestamp type, MJPEG scale, Annex-B flag, rate/base, eight width/height entries, count |
| `0x77` | 5 | dynamic scaling and error/drop/repeat flags plus threshold |
| `0x7c` | 8 | dynamic-scaling width and height |
| `0x84` | 9 | horizontal/vertical frame-reduction modes and enable flag |

`tools/pip/vdec_init_wire.h` is a passive, explicitly packed C representation
with compile-time checks for every demonstrated sub-layout and offset.
`tools/pip/vdec_init_wire.c` adds only a host offline test. It neither links a
target library nor supplies any address. The public SDK header itself has a
build-dependent packing macro, so its native host `sizeof` is not accepted as
evidence for the target wire ABI.

`libvdplayer.so` imports ordinary heap allocation but no direct CMA pool or MMA
allocation API. It is a consumer, not demonstrated as the allocation owner.

`libmmsdk.so` calls `PT_MMAP_GetBuffer`; the target implementation in
`libmmsdk_porting.so` returns a fixed 0x38-byte MMap metadata record.
`libmmsdk.so` routine `0x450c806c` fills a larger aggregate with such records,
including IDs 26, 7, 6, 4, 0, 2, 5, 3, 1, and 31, and `0x450c8b74` releases
the matching slots. Its caller at `0x450ce540` first allocates 0x24 bytes, then
passes a separate aggregate pointer.

This table is now identified as a photo/XC framework table, not a VDEC
allocation table: its adjacent per-slot diagnostics name `E_MMSDK_BUF_XC_MAIN_FB`
and the `E_MMSDK_BUF_PHOTO_*` classes. VDEC CMA release strings occur in the
same read-only string area but are not evidence that these ten records provide
VDEC storage. The table therefore cannot be used to infer a VDEC pool, a VDEC
record identity, or a valid independent allocation route.

The porting implementation itself establishes only this metadata layout for a
valid static MMap entry: `+0x00` is supplied to `MsOS_PA2KSEG1` and `+0x04`
receives that CPU KSEG1 alias; `+0x08` is the recorded size; `+0x0c` is a
one-byte validity/type field; and `+0x10`/`+0x14` are copied opaque metadata.
The rest of the 0x38-byte record is copied verbatim from the `MMAPInfo` entry.
This describes a lookup of a pre-existing reservation, not an allocation or
cache-coherency contract.

## Target shared driver contexts (static proof, Dec. 6)

The target's VDEC library has another prerequisite that cannot be supplied by
an application-owned CPU allocation. Its HVD, MVD, and VPU setup paths call
`MsOS_SHM_GetId` using the following exact named objects. A first call queries
the object; only an absent object is created and zeroed. An existing object is
used as-is.

| Target setup path | Shared-object name | Requested size | Result established by target binary |
|---|---|---:|---|
| `HAL_VPU_EX_Init_Share_Mem` | `Linux HAL VPU` | `0x1fd` | Global VPU HAL context |
| `MDrv_HVD_EX_Init_Share_Mem` | `Linux HVD driver` | `0x68e7` | HVD driver context |
| `MDrv_MVD_Init_Share_Mem` | `Linux MVD driver` | `0xab0` | MVD driver context |
| `HAL_HVD_EX_Init_Share_Mem` | `Linux HVD HAL` | `0x10507` | HVD HAL context |
| `HAL_MVD_Init_Share_Mem` | `Linux MVD HAL` | `0x291b` | MVD HAL context |

The query/create and zero-on-create control flow is directly observed in the
target. The names and lifecycle model are independently consistent with the
GPL Amazon T1 reference, but the listed target sizes must not be treated as a
portable structure ABI. Most importantly, these objects are named global
driver state: when TVOS has initialised them, another process can attach to
that state. Separate application buffer ownership is therefore insufficient
to establish a separate decoder instance, and invoking VDEC initialisation
could mutate live TVOS VPU/HVD/MVD state. This blocks any active standalone
VDEC proposal until target-safe isolation is demonstrated.

## Shared-memory layers and multi-stream reservation (static proof, Dec. 6)

The target contains **two distinct implementations** named `MsOS_SHM_*`; they
must not be conflated.

* The userspace implementation is exported by target `liblinux.so`:
  `MsOS_SHM_Init` (`0x41d2eca4`), `MsOS_SHM_GetId` (`0x41d2eed4`), and
  `MsOS_SHM_FreeId` (`0x41d2f558`). It creates the named
  `ShareMemoryMutex` through `/dev/semutex`, obtains the platform SHM size
  with ioctl `0x8004530b`, and maps the SHM through ioctl `0x5302`, ioctl
  `0x5308`, and `mmap`. Its header is `0x7f90` bytes, holds up to 480
  0x44-byte name records, and allocates payload offsets on 8-byte boundaries.
  A pre-existing name must have the exact requested size; otherwise the code
  reaches its incompatible-library assertion. On lookup it returns the same
  shared base plus stored offset. It does not increment a per-client reference
  count, and its `MsOS_SHM_FreeId` is a success-only stub.
* Target `utpa2k.ko` separately exports `MsOS_SHM_Init` (`0x4bec`),
  `MsOS_SHM_GetId` (`0x4ca8`), and `MsOS_SHM_FreeId` (`0x4ea4`). Its mutexed
  480-entry registry allocates kernel storage with `kmalloc` or `vmalloc` and
  actually clears and frees a matching entry. Static evidence has not proved
  that any particular userspace named object is the same storage as a
  particular module entry.

This proves cross-process attachment to the userspace contexts, not a
per-client lease or permission to mutate them. In particular, the no-op
userspace release cannot safely unwind state owned by TVOS.

The target module does implement stream arbitration:
`MApi_VDEC_EX_V2_GetFreeStream` (`0x00324238`) serializes access and delegates
to HVD, MVD, or MJPEG free-stream routines. HVD reaches
`HAL_VPU_EX_GetFreeStream` (`0x003658f0`), whose generic-N bookkeeping scans
16 slots and marks a selected slot busy; rollback calls
`HAL_VPU_EX_ReleaseFreeStream` (`0x00365b0c`). This is evidence of reservation
bookkeeping only. It is not proof of sixteen simultaneous H.264 tasks, of a
second legal decoder on this product, or of an application-owned allocation.
The exact M7322 T31 public header instead defines `VDEC_EX_V2_MAX_DEC_NUM` as
two; that compile-time family configuration is not target runtime capability.

Reservation also is not a read-only probe. The target V2 path enters security
and TEE-related branches before it creates or tears down a task, while the
exit path reaches HVD/MVD exit and `HAL_VPU_EX_TaskDelete`. Therefore neither
`GetFreeStream`, release-after-failure, init, nor exit may be called against a
live TVOS process without a complete target ownership and coexistence contract.
See `analysis/video_decoding/MULTI_INSTANCE.md` for the evidence and the
comparison with the constructor middleware route.

## Public-family comparison

Amazon T1 UTPA2 source commit `30772ada19cadc785c896987c13c026a830b95f6`
contains the full `api/vdec_v3/apiVDEC_EX.c` callback model. It is an older
family reference, not a compatibility assertion for the M7322 target. It shows
that dynamic-CMA H.264/HEVC setup registers
`E_VDEC_EX_EVENT_DEC_CMA_ACTION` only when dynamic CMA is enabled. The callback
queries HVD allocation/release state, uses an initialized pool handle, calls
`MApi_CMA_Pool_GetMem`/`PutMem`, translates a MIU offset to a physical address,
and reports that result back to HVD. The NDEC branch uses allocator-owned block
records instead. This establishes that a pool handle, MIU configuration,
allocation ownership, callback lifetime, and release accounting are all
prerequisites; it does not supply their target values.

The same reference shows `GetNextDispFrame` copying decoder frame metadata into
a VDEC display-queue object and `ReleaseFrame` returning its private token to
MVD/HVD before freeing the queue entry. Therefore a future GPU integration must
retain the original decoder token and release it exactly once after GPU access.

## NDEC references and target correlation (static analysis, Dec. 6)

Two reference trees were examined at the exact revisions below. They remain
local, ignored analysis inputs; neither tree nor any source excerpt is part of
this project publication.

| Corpus | Revision | Relevant file | Status used here |
|---|---|---|---|
| [Amazon MStar T1](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6) | `30772ada19cadc785c896987c13c026a830b95f6` | `bootable/bootloader/uboot-mstar/t1/u-boot-2011.06/UTPA2-700.0.x/mxlib/api/vdec_v3/apiVDEC_EX.c` | GPL-2.0-or-later header; family reference only |
| [jockyw2001 Utopia mirror](https://github.com/jockyw2001/utopia/tree/53ee8cc121a030b8d368113ac3e966b4705770ef) | `53ee8cc121a030b8d368113ac3e966b4705770ef` | `UTPA2-700.0.x/modules/vdec_v3/api/vdec_v3/apiVDEC_EX.c` | Proprietary/confidential MStar header; inspected locally only, never copied or published |

The two trees preserve the basic NDEC model: an allocator is a bookkeeping
layer over already-owned physical ranges, with a 128-block pool and per-stream
block identities for FB1, FB2, and bitstream storage. They are not structurally
identical: T1 declares a 32-entry allocator pool, while the Utopia revision
declares 34 entries, 0x400-byte alignment, additional total-range state, and
search-from-tail criteria. Their initialisation merely resets those data
structures and describes the MIU0 and MIU1 address domains; it does not
allocate memory or establish a CPU mapping. Consequently, it is not an
alternative to a demonstrated allocation provider and neither structure may be
used as the target layout without further proof.

The T1 callback body is live and distinguishes an old dynamic-CMA pool route
from an NDEC route. In the NDEC route, HVD returns a buffer class (FB1 or FB2),
an offset, and a length. The callback locates the stream's existing NDEC block,
extends accounting only within that registered range, and reports the result to
HVD/MVD. The HVD buffer class is *not* a CMA heap or pool identifier.

The Utopia mirror contains a materially different build choice: its same
callback is unconditionally compiled as `return` under `#if 1`. Its disabled
body is useful only as a structural reference. The target module proves that it
does not share that disabled behaviour: `utpa2k.ko` has a 2,300-byte active
`_VDEC_EX_AllocateCMAActionCallBack` at `0x0030183c`, with calls to HVD and MVD
allocation/release queries, NDEC registered-buffer lookup, and result/status
setters. This supports a family-level control-flow correspondence, not a
M7322 ABI or HAL compatibility claim.

### Target callback call set and allocation conclusion (Dec. 7)

Disassembly of the whole target callback (`utpa2k.ko`
`_VDEC_EX_AllocateCMAActionCallBack`, `0x0030183c`, 2,300 bytes) now narrows
this conclusion substantially. Its direct external calls are:

1. `MsOS_ObtainMutex` / `MsOS_ReleaseMutex`;
2. HVD/MVD allocation and release status/info queries;
3. `_VDEC_EX_NdecAllocator_GetRegisterBufferInfo` for buffer classes `1` or
   `3`;
4. HVD/MVD allocation-data and completion-status setters.

There is no direct call in that function to `MApi_CMA_Pool_Init`,
`MApi_CMA_Pool_GetMem`, `MApi_CMA_Pool_PutMem`, or
`MApi_CMA_Pool_Release`. The module has unresolved imports for those APIs, but
an import is not a call path: none appears in this active callback's relocation
or call list. On an allocation request, the callback obtains the relevant
already-registered NDEC range, checks the requested offset/length against that
range, creates or extends an NDEC sub-block, then returns the selected physical
range to HVD or MVD. On a release request it resolves the recorded block and
marks the corresponding HVD/MVD release status complete.

Accordingly, **the target active `DYNAMIC_CMA` callback is not an independent
CMA allocator**. It only arbitrates pieces of a range registered earlier by
the VDEC setup. The older T1 non-NDEC branch remains useful to identify the
separate historical pool contract, but it does not demonstrate that this M7322
callback opens a pool or can safely be invoked by a new process. A legitimate
independent allocation path would still have to prove all of the following:

* target-supported pool/heap creation and an assigned handle;
* ownership of the resulting MIU range by this process, rather than a TVOS
  carve-out;
* registration of that exact range before NDEC allocation;
* isolation from the existing global HVD/MVD/VPU contexts; and
* the matching pool and NDEC release path.

None is established. This is a hard no-go for an active VDEC/CMA experiment,
not merely an incomplete convenience wrapper.

The newer Utopia NDEC design also adds explicit registration of init parameters
before it searches or subdivides a range. This is directly corroborated by the
target: inside `MApi_VDEC_EX_V2_Init` at `0x00318298` and `0x003182b4`, it calls
`_VDEC_EX_NdecAllocator_RegisterBufferInfoByInitParm` with buffer classes `0`
and `0x100`, then continues into the NDEC allocation search. The reference
implementation maps those two classes to the supplied frame-buffer and
bitstream address/size pairs, rejects conflicting pre-existing registrations,
and only records non-zero ranges. Thus a successful V2 call requires valid,
owned physical ranges *before* this point; this routine is not a CMA allocator,
does not create CPU aliases, and cannot make a fabricated address safe.

Dynamic-CMA callback registration remains conditional. The T1 reference
registers `E_VDEC_EX_EVENT_DEC_CMA_ACTION` only when CMA is enabled, dynamic
CMA is enabled for the stream, and the codec is H.264 or HEVC. The target has
the corresponding call at `0x0031ad5c`: it passes mask `0x20000`, callback
`_VDEC_EX_AllocateCMAActionCallBack`, and a stream-handle-derived parameter to
`_MApi_VDEC_EX_V2_SetEvent_MultiCallback`. The exact M7322 registration
predicates and callback lifetime still need a direct target trace; the active
callback's NDEC-only behavior is now demonstrated. No event, callback, pool,
or VDEC API has been invoked by this project.

### NDEC classes, ownership, and lifetime

The target pre-set function accepts the numeric set `0`, `1`, `2`, `3`,
`0x100`, `0x101`, and `0x102`; the target code uses `0` and `0x100` when it
registers the init parameter's frame and bitstream ranges. The exact nearby
VDEC header names these values as follows. The names are a strong
target-family correlation, while the target module itself retains only numeric
switches and no enum strings.

| Value | Family enum name | NDEC role | Target evidence |
|---:|---|---|---|
| `0` | `FB_BASE` | frame-buffer class selector | passed to target init-range registration |
| `1` | `FB_MAIN` | main frame-buffer range | accepted by target pre-set; used by target callback |
| `2` | `FB_SUB` | sub frame-buffer range | accepted by target pre-set |
| `3` | `FB_BW` | second/bandwidth-balance frame range | accepted by target pre-set; used by target callback |
| `0x100` | `BS_BASE` | bitstream class selector | passed to target init-range registration |
| `0x101` | `BS_MAIN` | main bitstream range | accepted by target pre-set |
| `0x102` | `BS_SUB` | sub bitstream range | accepted by target pre-set |
| `0x201` | none in this NDEC enum | not an NDEC pre-set class | rejected by the target pre-set switch; its OMX meaning remains separate |

The target's `PreSetBufferInfo` serializes access with the VDEC mutex and
refuses a conflicting re-registration. The reference allocator identifies
allocations per stream as FB1, FB2, and BS main/sub block IDs. It searches only
within a pre-registered range, records the chosen block IDs, and frees those
records in the inverse FB1/FB2/BS order. The target corroborates the same
shape: it validates 128 block IDs and 34 allocator IDs, and its active callback
uses the registered record before publishing an address. This is shared global
bookkeeping, not an ownership boundary between TVOS and a new process.

## ES Reader timeout: exact target chain

The target string `Task %d ES Reader Check timeout` has an exact relocation to
`HAL_VPU_EX_CheckEsReaderSupport` at `0x0036514c` in `utpa2k.ko`. The function
is called from `HAL_VPU_EX_TaskCreate` at `0x0036b104`, after a VPU command has
been issued. For supported stream/codec cases it polls HVD data selector
`0x1316` for state `2` for up to one second, using `MsOS_ReadMemory` between
polls. Its timeout path emits that string. It is therefore a VPU task-start
readiness failure, not a message emitted by CMA allocation, NDEC block
registration, `GetNextDispFrame`, or `ReleaseFrame`.

The HVD path reaches that task creator from `HAL_HVD_EX_InitRegCPU` at
`0x003629ec`; separate MVD and MJPEG task paths also call the same creator.
The precise HVD route is therefore:

`MApi_VDEC_EX_V2_Init` -> HVD initialisation -> `HAL_HVD_EX_InitRegCPU` ->
`HAL_VPU_EX_TaskCreate` -> `HAL_VPU_EX_CheckEsReaderSupport`.

Target disassembly further shows that task creation has already entered VPU
firmware loading/configuration, CPU setting, command submission, and shared
control-state handling before this readiness poll. The timeout is thus late in
a global VPU-task start transaction. It must not be reduced to a CMA allocation
failure or used as a reason to replay the stock task sequence.

This establishes a narrower diagnosis for the former timeout: the old
prototype reached VPU task start without proving all preceding decoder state
and owned buffer registration. It does *not* prove that CMA alone caused the
failure, nor license a retry. The missing target-safe prerequisites remain the
allocation owner, complete init fields/presets, shared-control setup, cache
protocol, callback condition/lifetime, and teardown path.

## Record field table

| Record offset | Size | Observed use | Producer | Consumer | Confidence |
|---|---:|---|---|---|---|
| `+0x30` | 4 | Bitstream virtual address | Internal VDP record after private mailbox configuration handoff | `libvdplayer` constructor | High use; field source unknown |
| `+0x34` | 4 | Bitstream size | Internal VDP record after private mailbox configuration handoff | `libvdplayer` constructor | High use; field source unknown |
| `+0x38` | 4 | Firmware/code virtual address | Internal VDP record after private mailbox configuration handoff | `libvdplayer` constructor | High use; field source unknown |
| `+0x3c` | 4 | Firmware/code size | Internal VDP record after private mailbox configuration handoff | `libvdplayer` constructor | High use; field source unknown |
| `+0x40` | 4 | Frame-buffer virtual address | Internal VDP record after private mailbox configuration handoff | `libvdplayer` constructor | High use; field source unknown |
| `+0x44` | 4 | Frame-buffer size | Internal VDP record after private mailbox configuration handoff | `libvdplayer` constructor | High use; field source unknown |

The precise upstream handoff is now partially demonstrated. `libmmsdk.so`
creates the media session and sends private VMBX packets; `libvdplayer.so`
receiver `0x43568320` reads VMBX class `0x15` and, for message type `1`, passes
a reconstructed 32-bit value to `0x4356ebcc`. That routine consumes it through
`MsOS_PA2KSEG1`, validates a `0x30e20` shared configuration with marker
`0x5a5aa5a5` at word offset `0x3ff`, and derives the internal VDP state.
`0x4356bee0` then supplies the internal static record to setter `0x43588738`,
which installs it at decoder-context `+0x324`.

This establishes a private shared-configuration transaction, not a
caller-owned record. The mailbox schema, full `0x30e20` layout, allocation
source, cache operations, reference/lifetime rules, and teardown path are
still unknown. The record remains demonstrably larger than the 0x38-byte MMAP
lookup result and must not be fabricated from MMAP metadata or arbitrary
memory. Full evidence is recorded in `analysis/video_decoding/MIDDLEWARE.md`.

No allocation API, heap or pool identifier, cache operation, target descriptor
layout, or EGL native-buffer compatibility is yet proven. In particular,
`EGL_MST_image_native_buffer` must not be attempted from guessed VDEC fields.

## ES Reader consequence and hardware-test gate

The earlier `ES Reader Check timeout` is consistent with the prototypes lacking
the constructor's resource registration and ownership chain, but causality is
not proved. The following evidence is required before an active independent
VDEC test can be proposed: target-safe isolation from the named global driver
contexts; target allocator identity; target-safe pool or non-CMA route; full
target structures; callback registration conditions; CPU/VPU cache
synchronization; ES ownership; and exact frame release path.
Until then, `vdec_backend.c` remains fail-closed and no VDEC/CMA call is safe.

## OMX cross-check (static analysis, Dec. 6)

The stock `libOMX.MStar.so` is an additional consumer of the same global VDEC
contract, not an alternative allocation provider. Its `MsVdecOpenInteral`
calls `MApi_VDEC_EX_GetFreeStream`; its initialisation creates a local
`0x8d` VDEC record, applies private presets and MMap-dependent configuration,
then calls `MApi_VDEC_EX_Init`. Its close routine calls `MApi_VDEC_EX_Exit`.
It also imports `PT_MMAP_Initialize`, `PT_MMAP_GetBuffer`, MPool map/unmap,
address conversion, and cache functions.

This independently corroborates that the failed ES Reader prototype omitted
more than an OMX wrapper: the required resource ownership and global VDEC
state precede decoding. `MsVdecDecode` usually copies bitstream input into an
internal ES buffer; an alternate path requests a physical address for an
application input buffer. Neither path permits an arbitrary CPU allocation or
an inferred physical address. `MsVdecGet` calls `GetNextDispFrame` and copies
the result to a private 0x278-byte descriptor. OMX has a structurally proven
CPU-copy/detile branch and its release helper preserves the two VDEC token
words, but the output-format selector, mapping provenance, cache ordering,
normal callback timing, and independent ownership are not established.
Therefore OMX cannot be used to bypass this contract or to perform a
preliminary VDEC test.

See `analysis/video_decoding/OMX_IL.md` for the core, plugin, port, and
lifecycle evidence.
