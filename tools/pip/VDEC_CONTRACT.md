# Independent VDEC Contract: Evidence and Missing Proof

## Target observations

The target's `libvdplayer.so` H.264 constructor consumes a non-null record
stored in its context at offset `+0x324`. Its observed path converts several
virtual-address fields with `MsOS_VA2PA` before filling VDEC configuration.
Observed field uses include bitstream VA/size at record `+0x30/+0x34`, firmware
or code VA/size at `+0x38/+0x3c`, and frame VA/size at `+0x40/+0x44`.
The constructor selects raw controls `0x2318` or `0x2319` under conditions not
yet fully recovered. Those raw controls must not be replayed by this project.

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

## Record field table

| Record offset | Size | Observed use | Producer | Consumer | Confidence |
|---|---:|---|---|---|---|
| `+0x30` | 4 | Bitstream virtual address | Unknown | `libvdplayer` constructor | High use, unknown producer |
| `+0x34` | 4 | Bitstream size | Unknown | `libvdplayer` constructor | High use, unknown producer |
| `+0x38` | 4 | Firmware/code virtual address | Unknown | `libvdplayer` constructor | High use, unknown producer |
| `+0x3c` | 4 | Firmware/code size | Unknown | `libvdplayer` constructor | High use, unknown producer |
| `+0x40` | 4 | Frame-buffer virtual address | Unknown | `libvdplayer` constructor | High use, unknown producer |
| `+0x44` | 4 | Frame-buffer size | Unknown | `libvdplayer` constructor | High use, unknown producer |

Two target preparation paths, `0x4358687c` and `0x4357f8f0`, accept a richer
caller-owned record and copy its fields into `libvdplayer` framework state
before the setter at `0x43588738` receives the same pointer. They read fields
through at least `+0x150`; observed inputs include `+0x0c`, `+0x10`, `+0x14`,
`+0x18`, `+0x1c`, `+0x20`, `+0x24`, `+0x28`, and, on a conditional path,
`+0x14c/+0x150`. The record is therefore demonstrably larger than the 0x38-byte
MMap lookup result. Its exact type, creator, allocation authority, and field
semantics remain unknown. In particular, it must not be fabricated from a
static MMap result.

No allocation API, heap or pool identifier, cache operation, target descriptor
layout, or EGL native-buffer compatibility is yet proven. In particular,
`EGL_MST_image_native_buffer` must not be attempted from guessed VDEC fields.

## ES Reader consequence and hardware-test gate

The earlier `ES Reader Check timeout` is consistent with the prototypes lacking
the constructor's resource registration and ownership chain, but causality is
not proved. The following evidence is required before an active independent
VDEC test can be proposed: target allocator identity; target-safe pool or
non-CMA route; full target structures; callback registration conditions;
CPU/VPU cache synchronization; ES ownership; and exact frame release path.
Until then, `vdec_backend.c` remains fail-closed and no VDEC/CMA call is safe.
