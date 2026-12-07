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
uses NDEC records and has no `MsOS_MMA_*` call. Tags and heap IDs must not be
guessed or queried on hardware.

### Target MMA buffer-tag configuration and address boundary (static proof, Dec. 7)

The locally retained stock `dtb` partition is target-derived evidence and is
not distributed. It was decoded read-only with `dtc`; its `buf_tag` node has
the following complete child table. MMA looks up a tag as an exact child-node
name (`mma_of_get_buftag_info`); there is no numeric tag ID in this ABI.
`heaptype`, `miu`, `normal_zone`, and `max_size` below are the only properties
present. In particular, the target table has no address range, alignment,
cache mode, device allow-list, secure flag, or heap-number property.

| Target tag | `heaptype` | MIU / zone property | Maximum | T22 M7322 comparison |
|---|---:|---|---:|---|
| `vdec_fb` | 0 | `miu = 0` | 236 MiB | Same name/properties/size in Haier M7322 DTS |
| `vdec_es` | 0 | `miu = 0` | 16 MiB | Same |
| `xc_main` | 0 | `miu = 0` | 88 MiB | Same |
| `mali_gop_dma` | 0 | `normal_zone = 0` | 96 MiB | Same in the closest public variant |
| `mali_gop` | 0 | `normal_zone = 1` | 200 MiB | Same in the closest public variant |
| `xc_frc_pq` | 0 | `miu = 0` | 15 MiB | Same |
| `xc_frc_l` | 0 | `miu = 0` | 90 MiB | Same |
| `img_frame` | 0 | `miu = 0` | 32 MiB | Same |
| `jpd_write` | 0 | `miu = 0` | 4 MiB | Same |
| `directfb_frame0` | 0 | `miu = 0` | 200 MiB | Same tag/type, but public Haier variant has 18 MiB |
| `directfb_frame1` | 0 | `miu = 0` | 18 MiB | Same |
| `xc_hdr` | 0 | `miu = 0` | 48 MiB | Same |

The close public comparison is
[`m7322_Haier_holly.main_dts`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/blob/5254e59183c97588fce38cb64624997c0ec9bb47/kernel/mstar/t22/4.9/arch/arm64/boot/dts/m7322_Haier_holly.main_dts),
whose comments identify `heaptype = 0` as `HEAP_TYPE_IOMMU`. The authoritative
semantic definition is in its
[`mma_api.h`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/blob/5254e59183c97588fce38cb64624997c0ec9bb47/kernel/mstar/t22/4.9/drivers/mstar2/drv/mma/mma_api.h):
`IOMMU = 0`, `CMA = 1`, `NON_MMA = 2`. The target kernel exports the matching
`mma_of_get_buftag_info`, `__mma_alloc_internal`, `mma_ion_get_id_flag`,
`mma_tee_map`, `mma_map_iova`, and IOVA-space functions. This is a strong
source/ABI correlation, not proof that every target implementation detail is
byte-identical to T22.

Under that public implementation, an IOMMU tag selects the system-ION heap,
creates a dma-buf, attaches it to the MMA device, maps its scatter-gather
table, and invokes `mma_tee_map(MMA_ADDR_TYPE_IOVA, ...)`. It returns that
IOVA, whereas only the CMA branch derives a PA from `sg_phys`. Consequently a
fresh target `vdec_fb` or `vdec_es` allocation must be treated as an **IOVA
candidate**, never as a PA or MIU bus address. Whether the target kernel makes
the same return-path choice is not safely testable without an allocation, so
the conclusion remains conditional on the close source correlation.

The target DT has no IOMMU-client, IOVA, ION-heap, CMA, or CMA-pool node, and
its boot arguments contain only the target `LX_MEM` declaration rather than a
`CMA<n>=...hid=...` reservation list.
This absence does not disprove runtime IOMMU support: MMA's public path uses
TEE mapping. It does establish that the DT itself cannot provide a VPU device
ID, an IOVA translation, a cache attribute, a contiguity guarantee, or a
permission to use a tag. Target HVD/MVD/VPU code still exposes
`MsOS_VA2PA`, `HAL_MsOS_MPool_PA2BA`, `HAL_MsOS_MPool_BA2PA`,
`HAL_MVD_SetFrameBuffAddr`, and `HAL_VPU_EX_SetBitstreamBufAddress`; no
target VPU dma-buf attach/map call or VPU IOMMU-client binding is established.
An IOVA must not be passed through any of those PA/BA paths.

### Exact tag consumers and the target OMX IOMMU gate (static proof, Dec. 7)

The exact-tag corpus search is now reproducible without loading any target
object:

```sh
python3 scripts/inventory_mma_tags.py \
  analysis/stock analysis/oad_deploy analysis/firmware \
  analysis/sdk/amazon-mstar-t1 analysis/sdk/amazon-mstar-t22 \
  analysis/sdk/amazon-mstar-t31
python3 scripts/inventory_cma_calls.py --group mma \
  analysis/stock/kernel/ko/utpa2k.ko
```

The first tool reports literals only; the second reports ELF relocation kinds.
Neither claims that a literal or a relocation executed. Direct disassembly and
cross-references of the reported target locations establish the following.

| Item | Observed consumer | What it does | What it does not prove |
|---|---|---|---|
| `vdec_es` | target `libOMX.MStar.so` IOMMU ES helper | Would MPool-map an already stored ES address | MMA allocation, dma-buf ownership, or VPU IOMMU access |
| `vdec_fb` | target OMX YUYV conversion and YVU420 detile paths | MPool-maps already returned luma/chroma planes, CPU-copies/detiles, then unmaps | Framebuffer allocation or a GPU/VPU import contract |
| both tags | public T22 `mma_test.c` | test allocations, cache mapping, and an optional 512 MiB `vdec` IOVA-space example | a production VDEC client or target runtime behaviour |
| both tags | target / public M7322 DT | MMA buffer-tag configuration | an allocation, client binding, or address domain |

The target implementation of `Wrapper_MsVdec_QueryIsSupportIOMMU` is a
constant-false return. It is checked before the `vdec_es` helper can call
`MsOS_MPool_Mapping`; the helper has no direct static caller in this DSO.
`MsVdecClose` only reaches the matching release helper, which is stopped by
the same false gate. This is evidence for a compiled but disabled OMX IOMMU
compatibility branch, not evidence that the branch is a safe feature to
enable. No target library imports MMA, ION, dma-buf, or TEE APIs from this
OMX DSO.

For `vdec_fb`, target OMX's mapping adapter forwards more arguments than the
underlying target `liblinux.so:MsOS_MPool_Mapping` consumes. The underlying
implementation takes the MIU, address, size, and mode, uses `/dev/miomap`,
and records the CPU mapping. It receives neither a tag nor a dma-buf FD. The
tag argument therefore does not select an MMA heap; it cannot convert a
frame-plane PA into an IOVA mapping.

The target `utpa2k.ko` does import `mma_alloc`, `mma_alloc_sec`, `mma_map`,
`mma_unmap`, `mma_flush`, `mma_reserve_iova_space`, and related APIs. The
module's direct relocations resolve to its generic `MsOS_MMA_*` wrappers:
allocation records a dma-buf and global name, mapping/importing tracks a
CPU VA, flushing calls `mma_flush`, and cleanup releases the dma-buf/mapping.
The only direct branch to `MsOS_MMA_map` from outside that wrapper group is in
the generic MPool VA-to-PA support. No direct branch relocation from an HVD,
MVD, or VPU function reaches any `MsOS_MMA_*` entry. Indirect calls cannot be
excluded by this method, but no tag string, VDEC-specific callback, or direct
integration point has been recovered.

The M7322 public source explains why this distinction matters. In
[`mma_core.c`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/blob/5254e59183c97588fce38cb64624997c0ec9bb47/kernel/mstar/t22/4.9/drivers/mstar2/drv/mma/mma_core.c),
an IOMMU tag allocates ION/dma-buf storage and calls
`mma_tee_map(MMA_ADDR_TYPE_IOVA, ...)`; its
[`mma_tee_inf.c`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/blob/5254e59183c97588fce38cb64624997c0ec9bb47/kernel/mstar/t22/4.9/drivers/mstar2/drv/mma/mma_tee_inf.c)
passes a physical scatter-gather page list, the optional space tag, and the
security bit to the TEE. The same source documents named IOVA-space reservation
and gives VDEC/512 MiB as an example, but its test invocation is commented
out. There is no target proof of a matching VPU client/domain or TEE policy.

### Address-domain evidence in target VDEC code (static proof, Dec. 7)

The target PA/BA helpers are concrete, not semantic aliases:

| Function family | Recovered operation | Consequence |
|---|---|---|
| `HAL_MsOS_MPool_PA2BA` | adds `0x20000000` | PA-to-bus conversion only; no domain check |
| `HAL_MsOS_MPool_BA2PA` | subtracts `0x20000000` | bus-to-PA conversion only; no domain check |
| `MsOS_VA2PA` | queries the tracked MPool CPU mappings | requires a registered CPU mapping; it is not an IOVA translation |
| `HAL_MVD_SetFrameBuffAddr` | requires 8-byte alignment and serializes the supplied raw 32-bit address into the MVD command | it does not attach a dma-buf, consult TEE, or classify IOVA |
| `HAL_VPU_EX_SetBitstreamBufAddress` | stores the supplied raw address in per-stream VPU state | it does not translate or validate an MMA allocation |

These observations neither prove nor disprove that another setup layer gives
the VPU an IOMMU context. They do prove that no caller may infer that PA/BA or
VA/PA helpers accept an MMA IOVA. This is a hard stop for the independent
backend until a target-supported VDEC resource path provides the exact address
domain, cache handoff, VPU domain, and teardown contract.

### DirectFB MMA lifecycle and static inventory (static proof, Dec. 7)

`libdirectfb_devmem.so` contains the target strings `directfb_frame0` and
`directfb_frame1` and imports the full `MsOS_MMA_*` family. Its relocations
show both PLT entries and address-table entries, but a `JUMP_SLOT` is linkage
only, not runtime proof. Separately, reachable code calls `dfb_MMA_Alloc`,
then performs the constructor address conversion, MIU lookup, MPool mapping,
and non-cached PA-to-VA mapping; its teardown reaches `dfb_MMA_Free`.
The `dfb_MMA_*` wrappers in `libdirect-1.4.so.0.2.0` dispatch via a callback
table, so this analysis does **not** prove which DirectFB surface selects which
tag at runtime or the final ioctl arguments.

The target `utpa2k.ko` provides a concrete wrapper reference:
`MsOS_MMA_Alloc` branches to an internal allocator wrapper, which calls
`mma_alloc` or `mma_alloc_sec`, obtains a dma-buf reference, exports a global
name, and records the allocation under a mutex. The observed cleanup paths
call `mma_free`, `dma_buf_put`, and remove the tracking record; mapping and
unmapping reach `mma_map`/`mma_unmap`, while another path reaches
`mma_flush`. `MsOS_MMA_Init` and `MsOS_MMA_Exit` themselves are success stubs
in this module. This is a genuine target-side allocation ownership model, but
the wrapper is generic Utopia infrastructure; no VDEC call chain to it has
been proved.

`scripts/inventory_cma_calls.py` is now a generic, read-only ELF/archive
inventory. It distinguishes `branch-relocation`, `plt-linkage`, and
`address-reference`; each is static linkage evidence, never a runtime trace,
and function-pointer or `dlsym` resolution remains outside its scope. The
reproducible command below found MMA users only in the Utopia libraries, the
DirectFB devmem plugin, and `utpa2k.ko`. The complete local rootfs scan also
finds static DMA-BUF attach/map and ION allocation branch relocations in the
Mali module, which is GPU evidence rather than a VPU import contract. No
VDEC/OMX/VDP user was found in the available stock/OAD/rootfs corpus.

```sh
python3 scripts/inventory_cma_calls.py --group cma --group mma --group dma-buf \
  --group ion analysis/stock analysis/oad_deploy > /tmp/allocator-inventory.tsv
```

### CMA pool 19 and VDEC compatibility decision (static proof, Dec. 7)

The public T22 CMA driver has per-process heap records and validates both
offset and length at 8 KiB. It tracks allocations and frees them at explicit
release or file close. Its reference heap number 19 is therefore a
platform-specific configuration value, not a VDEC ABI constant: public T22
examples assigning `hid=19` to `VDEC1` belong to other product DTS files, not
the M7322 target table. The target DT has no CMA-pool/ION heap declaration,
no `CMA<n>` boot argument, and no heap 19; the available target configuration
and static callers do not demonstrate its creation, size, owner, or a safe
free-range selection. This is an absence of target evidence, not evidence that
the kernel cannot have a runtime CMA heap. Heap 19 must not be queried or used.

NDEC accepts registered PA-oriented ranges and only subdivides them. MMA's
target VDEC tags point to the IOMMU route under the public M7322 contract, and
no bridge from a returned MMA dma-buf/IOVA to an NDEC registration or a
HVD/MVD VPU address register is proved. In addition, HVD/MVD/VPU context names
are globally shared with TVOS. MMA therefore does **not** satisfy the required
independent VDEC memory contract today. A `vdec_memory` runtime layer has not
been added: modelling a possible IOVA as an accepted VDEC address would make
the backend less safe. It may be introduced only after a target VPU import or
PA-export contract, per-instance isolation, cache handoff, and teardown are
all demonstrated.

For a DMA-BUF CPU mapping in the public MMA source, `mma_map` performs
`dma_buf_begin_cpu_access` before `kmap`, and `mma_unmap` performs `kunmap`
then `dma_buf_end_cpu_access`; `mma_flush` explicitly cleans/invalidates a
CPU range. Those operations say nothing about decode completion. The required
future sequence remains: owned allocation -> demonstrated VPU-address import
-> CPU-to-VPU cache handoff for bitstream -> VPU completion/event ->
VPU-to-CPU cache handoff for frame -> GPU completion -> exactly-once
`ReleaseFrame` -> allocation release. Neither `FillBufferDone` nor a cache
flush is a substitute for the VPU/GPU completion edge.

### Provider and route decision table

| Route | What is proven locally | Missing target proof / result |
|---|---|---|
| A — CMA pool | Utopia wrapper ABI; public T22 driver ownership, 8-KiB range contract, and release model | Target heap ID, heap availability, safe mapping/cache rules, a constructor caller, and VDEC coexistence. Rejected for testing. |
| B — MMA | Target DT tags; target kernel MMA/dma-buf/IOVA symbols; DirectFB lifecycle; public M7322 type-0 IOMMU route | Target VPU IOMMU client or PA export, HVD/MVD dma-buf import/registration, cache/completion handoff, and isolation. Rejected for testing. |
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

> **Revision from the retained successful target trace (Dec. 7, 2026):** this
> section describes the retired prototype's secure-mode path and the target's
> conditional secure branch. `dm_stock2.txt` proves that ordinary constructor
> H.264 instead runs with `bSecureModeEnable = 0`, reaches VPU task creation,
> and reports first-frame-ready. Therefore the private OP-TEE transaction is
> not an established prerequisite for non-secure playback and is excluded from
> this project's future work. The old prototype's ordering was invalid, but it
> is not a demonstrated explanation for the non-secure ES Reader timeout.
> Valid remaining gates are constructor resource ownership, global-context
> coexistence, registered shared control memory, cache ordering, and complete
> cleanup.

### ShareInfo precondition and retired-prototype comparison (static proof, Dec. 7)

The target contains the missing setup transaction *inside*
`MApi_VDEC_EX_V2_GetFreeStream`, before it selects a decoder stream. With its
secure-mode flag set, it calls `MDrv_MVD_EnableVPUSecurityMode`,
`MDrv_HVD_EX_SetVPUSecureMode`, obtains TEE information, sends the OP-TEE
get-SHM request, and passes the resulting `(type, base, size, MIU boundary)`
to `MDrv_MVD_REE_SetSHMBaseAddr`. The target call sites are `0x324274`,
`0x324290`, `0x324684`, and `0x3246fc` respectively.

The old `tools/vdecprobe/vdecprobe.c` called `GetFreeStream` first and only
then enabled VPU security. It therefore skipped the demonstrated transaction.
This directly explains why a later HVD init could observe an uninitialised or
stale VPU shared-memory base. It does **not** make call reordering safe: the
transaction is a private TEE protocol over global VPU state, and its response
ownership, cache attributes, session lifetime, and teardown remain unknown.

The target `HAL_VPU_EX_GetSHMAddr` returns the VPU global-context word at
`+0xbd` only if the byte at `+0xc5` is enabled. `HAL_VPU_EX_SetShareInfoAddr`
stores that result per task. `HAL_HVD_EX_GetShmAddr` then maps either
`ShareInfo + 0x10000` or, for exact sentinel `0xffffffff`, the internal
fallback `code_base + 0x100000 + task_id * 0x100000`, through `MsOS_PA2KSEG1`.
`HAL_HVD_EX_InitShareMem` clears 0x2000 bytes at the derived HVD block.
Consequently `0xffffffff` is a recognized fallback selector, not proof of an
application-owned physical address; the HVD block must never be mapped or
manufactured by this project.

Legacy preset `0x2303` is `SET_SHAREMEMORY_BASE`, but its target dispatcher
routes the supported case to `MDrv_MVD_SetShareMemoryBase`. The public V3
implementation explicitly returns unsupported for HVD. The historical return
`0x5` is `E_VDEC_EX_RET_UNSUPPORTED`; it was an explicit rejection, not a
partly completed HVD registration. No `0x2303` retry or alternative parameter
format is authorised.

The target string `Task %d ES Reader Check timeout` has an exact relocation to
`HAL_VPU_EX_CheckEsReaderSupport` at `0x0036514c` in `utpa2k.ko`. The function
is called from `HAL_VPU_EX_TaskCreate` at `0x0036b104`, immediately after
`HAL_HVD_EX_SetCmd` and `MsOS_ReadMemory`. For supported stream/codec cases it
polls HVD data selector `0x1316` for state `2` for up to one second, using
`MsOS_ReadMemory` between polls. Target `HAL_HVD_EX_GetData` reads selector
`0x1316` as an unsigned byte at HVD shared memory `+0x1005`; its matching host
setter, selector `0x1112`, writes and flushes that same byte. Success writes
`3`. No host write of `2` was found, so VPU/HVD firmware is the
high-confidence producer once shared control has been registered. Its timeout
path emits that string. It is therefore a VPU task-start readiness failure,
not a message emitted by CMA allocation, NDEC block registration,
`GetNextDispFrame`, or `ReleaseFrame`.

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

This establishes a narrow diagnosis for the **retired secure experiment**: it
reached VPU task start without proving its preceding decoder state and owned
buffer registration. It does *not* identify the cause of the ordinary
non-secure timeout, prove that CMA alone caused any failure, or license a
retry. The missing target-safe prerequisites remain the allocation owner,
complete init fields/presets, shared-control setup, cache protocol, callback
condition/lifetime, and teardown path.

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

The earlier `ES Reader Check timeout` remains an incomplete retired-prototype
observation, not a validation gate with a single known fix. Successful
non-secure constructor sessions show that a TEE session is not required for
ordinary H.264. An active independent VDEC test would still require target-safe
isolation from named/global driver contexts, an application-owned allocation
provider, complete constructor-equivalent resource registration, CPU/VPU cache
synchronization, ES ownership, and exact frame release plus last-task teardown
behavior. Until then, `vdec_backend.c` remains fail-closed and no VDEC/CMA
call is safe.

## Multi-instance arbitration conclusion (static-only, Dec. 7)

Target `utpa2k.ko` has multi-stream bookkeeping, not an application ownership
API. `HAL_VPU_EX_GetFreeStream` serializes and marks one of 16 generic VPU
table records; HVD pairs its own slot with that VPU slot and rolls it back on
failure. `HAL_VPU_EX_TaskCreate` uses a first-task global firmware/controller
path and a later per-task path. `HAL_VPU_EX_TaskDelete` decrements the same
global count and, on zero, reaches software reset and global VPU deinit.

NDEC tracks blocks by global stream index, never PID or external client. It
only subdivides constructor-registered ranges. MMap reservations are created
by MBoot's boot layout; TVOS/MMSDK later look them up as metadata, while
VDEC/NDEC register and subdivide them. Lookup never transfers ownership.

The target ES Reader timeout is a post-command HVD/VPU readiness poll:
selector `0x1316` reads shared byte `+0x1005`, which must become `2` within
one second, then the host writes `3` through selector `0x1112`. Selector
`0x1315` is bit 3 at separate offset `+0xe5a`; it only causes TSP input to be
cleared before the same acknowledgement. The firmware instruction producing
state `2` and all target preconditions remain unrecovered, so this is a
late-init symptom rather than proof of a specific allocator failure.

The backend remains deliberately narrow:

```text
application-owned I420 producer -> bounded frame queue -> GLES renderer
```

No VDEC, NDEC, CMA, OMX, MMSDK, VMBX, MMap, physical-address, or stock-frame
path is enabled. `MULTI_INSTANCE.md` has the evidence and architecture choice;
no hardware protocol is justified yet.

## Utopia transport gate (static-only, Dec. 7)

The target's VDEC V2 path is not a direct userspace function-call ABI. Target
`analysis/stock/mslib/utopia/liblinux.so` is a Utopia proxy: for kernel-mode
modules it opens `/proc/utopia`, uses `SetMODULE` (`0xc00c5501`) to create a
kernel module instance, passes subsequent module calls through
`IoctlMODULE` (`0xc0085503`), and target disassembly shows that its normal
close first issues `CloseMODULE` (`0xc0045504`). The target kernel has the
matching proc handlers and VDEC adapter (`VDEC_EX_adp_Ioctl`), so the adapter
remains a mandatory pointer-validation/marshalling boundary.

This does not make the three ioctl encodings an interface for this project.
Their VDEC command numbers and nested structures remain private; the user
proxy passes caller pointers into a module-specific adapter. Target
`libapiVDEC.so` directly confirms the same distinction for its V2 module:
`VDEC_EXRegisterToUtopia` registers module `0x1a`, pool 0, and a single
two-byte resource; its Open obtains/releases that resource before creating a
44-byte instance-private function-table object, and its Close performs the
same short obtain/release before deletion. It therefore neither holds a pool
resource across the instance lifetime nor supplies an ES, FB, or frame
allocation. The GPL family reference names a similar payload, but its source
ABI must not be used as a target ABI. Hardware stream selection happens later in
`GetFreeStream` against global VDEC/HVD/MVD/VPU contexts. Target symbols prove
the same stages exist but do not grant an application an exclusive session,
separate resource pool, or safe abnormal-exit cleanup.

Accordingly `vdec_backend.c` must not open `/proc/utopia`, replay Utopia
ioctls, call VDEC V2 directly, or translate the constructor VDEC adapter into
an application ABI. The direct backend stays fail-closed. See
`analysis/video_decoding/MULTI_INSTANCE.md` for the complete target/reference
comparison and process/resource risks.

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
