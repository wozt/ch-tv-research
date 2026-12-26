# M7322 Video Memory Map and MMSDK Porting Inventory

## Scope and safety result

This is a static reconstruction made on December 9, 2026 from retained target
logs and target binaries. It did not open a device node, map a physical range,
invoke MMAP/MMA/CMA/VDEC/VMBX, or contact the television. Target binaries and
the local SDK trees are excluded from public publication; this document and
the offline parsers are our own work.

An MMAP entry describes a boot-time reservation. It is not evidence that the
range is unused, CPU-mapped to this process, dynamically allocatable, cache
coherent, or owned by an application. In particular, a `CMA_HID` value or a
`CMA` memory-type flag does not turn a static entry into a safe CMA allocation.

## 1. Address domains

| Domain | Meaning in this report | Conversion evidence | Not interchangeable with |
|---|---|---|---|
| Physical address (PA) | Address passed in target MMAP/VDEC/VMBX records | `PT_MMAP_Initialize` copies source `+0x04`; VDP command 1 accepts one | Linux user VA or an ownership handle |
| CPU KSEG1 alias | Uncached CPU alias computed from the PA | `MsOS_PA2KSEG1(PA)` is written to porting-record `+0x04` | PA, MIU bus address, or a portable mmap result |
| MIU placement | Memory-controller selection from MMAP metadata | Target parser copies untyped MIU/control data; selected target entries are documented as MIU0 | A physical-address offset unless the platform conversion is proven |
| Linux virtual address | Process mapping returned by a specific kernel/driver API | Not recovered for a caller-owned VDEC surface | KSEG1 alias or PA |

The target `PT_MMAP_GetBuffer` 0x38-byte copy establishes only PA, KSEG1, and
size at offsets `+0x00/+0x04/+0x08`. Its remaining control fields are not
given speculative types here.

## 2. Target video reservations with concrete evidence

The following ranges recur in a retained successful stock H.264 trace. They
are stock reservations used by the constructor path, not candidates for this
project to map or reuse.

| Role / symbol | PA | Length | Alignment | Observed users | Lifetime / owner |
|---|---:|---:|---|---|---|
| `E_MMAP_ID_VDEC_CPU` | `0x087c0000` | `0x00300000` | not recovered from retained target file | VPU code buffer in stock VDEC init | Static boot reservation; stock VDEC/VPU |
| `E_MMAP_ID_VDEC_SHARE_MEM` | `0x08ac0000` | `0x00060000` | not recovered | NDEC PB/driver-process buffer; VDEC control | Static boot reservation; stock VDEC/VPU |
| `E_MMAP_ID_VDEC_BITSTREAM` | `0x08c00000` | `0x01000000` | `0x00100000` in target MMAP observation | H.264 ES/bitstream input | Static boot reservation; stock decoder input |
| `E_MMAP_ID_VDEC_FRAMEBUFFER` | `0x09c00000` | `0x0ac00000` | not recovered | Stock decoded-frame backing | Static boot reservation; stock VDEC/display |

The live target configuration collected read-only on December 9 corrects an
earlier overstatement: the four primary rows are **not all adjacent**. CPU
ends at `0x08ac0000`, share memory ends at `0x08b20000`, and the numeric gap
`0x08b20000..0x08c00000` has no named entry in this parsed configuration. The
gap is not free memory. Bitstream ends exactly at framebuffer start
`0x09c00000`. The active file also defines `VDEC_BITSTREAM_SD` and
`VDEC_FRAMEBUFFER_SD`, but both are exact aliases of their primary counterparts
(same PA, length, MIU, cache mode, and layer-2 alternative); they are not
second allocations. The retained target configuration observation for the
VDEC bitstream entry says MIU0 and uncached; no general PA-to-MIU bus
conversion is asserted here.

The target `libMMAPInfo.so` parser and retained target configuration analysis
also establish these static rows used by the OMX/MMSDK path:

| Runtime MMAP ID | Symbol | Size | Stated target attributes | Directly demonstrated consumer |
|---:|---|---:|---|---|
| `0x17` | `E_MMAP_ID_VDPLAYER_DATA` | `0x00600000` | MIU0, uncached, 4 KiB aligned, `CMA_HID 0` | MMSDK porting ID 13; VDP shared configuration |
| `0x18` | `E_MMAP_ID_VDPLAYER_BITSTREAM` | `0x00800000` | MIU0, uncached, 4 KiB aligned, `CMA_HID 0` | OMX static registration only |
| `0x13` | `E_MMAP_ID_AVPLAYER` | `0x01940000` | MIU0, uncached, 4 KiB aligned, `CMA_HID 0` | OMX static registration only |
| `0x20` | `E_MMAP_ID_MAD_COMMON` | zero | MIU0, uncached, `CMA_HID 0` | Optional lookup; rejected by `get_mmap` when size is zero |
| `0x14` | `E_MMAP_ID_WIDI_STREAM_BUFFER` | `0x00080000` | MIU0, uncached, 4 KiB aligned, `CMA_HID 0` | OMX static registration only |
| `0x24` | `E_MMAP_ID_VDEC_BITSTREAM` | `0x01000000` | MIU0, uncached, 1 MiB aligned, `CMA_HID 0` | OMX static registration only |

The raw target `mmap.ini` that produced the latter retained observations is
not kept as a publishable worktree file. The only local `mmap.ini`/`mmaps.ini`
files currently available to the new parser are two identical third-party
reference configurations under ignored `analysis/sdk/graciezhou-test/`.
They are parsed only as a syntax and overlap reference; their addresses,
heaps, and MIU topology are not attributed to the CHiQ target.

## 3. MMAP dependency graph

```text
boot MMAP configuration
  -> libMMAPInfo: parser / numeric runtime-ID table
  -> libmmsdk_porting: name -> cached 0x38 record
       PA (+0x00), KSEG1 (+0x04), size (+0x08)
  -> libmmsdk global +0x140
       -> MMSDK writes stock VDPLAYER_DATA through +0x144 alias
       -> unresolved class 0x15 / command 1 producer
  -> libvdplayer command-1 receiver
       -> PA2KSEG1 -> private VDP configuration install
```

The arrow into the VDP receiver proves an address correspondence, not an
allocation or a permitted handoff. The missing VMBX producer and the cache,
exclusion, and destruction protocol remain hard blockers.

## 4. All 42 MMSDK porting IDs

`libmmsdk_porting.so` dispatches IDs 0 through 41 through an ARM branch table
at target ELF VA `0x460f7320`. The extracted name is the exact string supplied
to the resolver by that case. `default/invalid` means the case leaves the
function's initial `E_MMAP_ID_INVALID` string in place; it does not identify a
real target reservation. A dash means the case sets no BSS record pointer.

| ID | Resolver string | BSS 0x38 record VA | Decoding / rendering relevance |
|---:|---|---:|---|
| 0 | `E_MMAP_ID_PHOTO_DISPLAY` | `0x4610a9a0` | Photo path only |
| 1 | `E_MMAP_ID_PHOTO_MPO_INTER` | `0x4610a5a8` | Photo path only |
| 2 | `E_MMAP_ID_PHOTO_INTER` | `0x4610a7a8` | Photo path only |
| 3 | default/invalid | `0x4610a8f8` | No valid resolver name recovered |
| 4 | `E_MMAP_ID_JPD_WRITE` | `0x4610ab98` | JPEG/photo path |
| 5 | `E_MMAP_ID_PHOTO_INTER` | `0x4610a650` | Photo path only |
| 6 | `E_MMAP_ID_JPD_READ` | `0x4610ad20` | JPEG/photo path |
| 7 | `E_MMAP_ID_PHOTO_SHAREMEM` | `0x4610ae38` | Photo path only |
| 8 | default/invalid | `0x4610a930` | No valid resolver name recovered |
| 9 | `E_MMAP_ID_VDPLAYER_BITSTREAM_EXT` | `0x4610ad90` | VDP-related; no independent client use proven |
| 10 | `E_MMAP_ID_VDPLAYER_SUBTITLE_BITSTREAM_BUFF` | `0x4610a7e0` | VDP subtitle support |
| 11 | `E_MMAP_ID_VDPLAYER_BITSTREAM` | `0x4610a618` | VDP input support; static only |
| 12 | `E_MMAP_ID_COPROCESSOR` | `0x4610ac08` | Coprocessor; consumer not recovered |
| 13 | `E_MMAP_ID_VDPLAYER_DATA` | `0x4610aab8` | **Confirmed MMSDK media-item configuration** |
| 14 | `E_MMAP_ID_MM_DIVX_FONT_TBL` | `0x4610ab60` | Subtitle/font support |
| 15 | `E_MMAP_ID_MM_SUBTITLE_BUFFER` | `0x4610a770` | Subtitle support |
| 16 | `E_MMAP_ID_DMX_SECBUF` | `0x4610a6c0` | Demux security buffer; no client contract |
| 17 | `E_MMAP_ID_MAD_DEC` | `0x4610a5e0` | Audio decoder support |
| 18 | `E_MMAP_ID_VDEC_CPU` | `0x4610aa80` | VPU code reservation; stock only |
| 19 | `E_MMAP_ID_VDEC_FRAMEBUFFER` | `0x4610a688` | Decoded-frame backing; stock only |
| 20 | `E_MMAP_ID_VDEC_SUB_FRAMEBUFFER` | `0x4610aa48` | Sub decode/display path not recovered |
| 21 | `E_MMAP_ID_VDEC_MVC_FRAMEBUFFER` | `0x4610ac78` | MVC path not recovered |
| 22 | `E_MMAP_ID_VDEC_FRAMEBUFFER_SD` | `0x4610a968` | SD path not recovered |
| 23 | `E_MMAP_ID_VDEC_BITSTREAM` | `0x4610abd0` | Static ES backing; stock only |
| 24 | `E_MMAP_ID_VDEC_SUB_BITSTREAM` | `0x4610ab28` | Sub stream not recovered |
| 25 | `E_MMAP_ID_VDEC_MVC_BITSTREAM` | `0x4610a700` | MVC stream not recovered |
| 26 | `E_MMAP_ID_XC_MAIN_FB` | `0x4610ace8` | XC display; prohibited for PIP |
| 27 | default/invalid | `0x4610a738` | No valid resolver name recovered |
| 28 | `E_MMAP_ID_VDEC_GN_IAP` | `0x4610a9d8` | VDEC generic-N support; role unresolved |
| 29 | `E_MMAP_ID_TTX_VE` | `0x4610aa10` | Teletext/video-engine support |
| 30 | default/invalid | — | No record |
| 31 | default/invalid | — | No record |
| 32 | `E_MMAP_ID_VDEC_FRAMEBUFFER_BALANCE_BW` | `0x4610adc8` | VDEC bandwidth balancing; no client contract |
| 33 | `E_MMAP_ID_VDEC_SHARE_MEM` | `0x4610ac40` | VDEC shared control; stock only |
| 34 | `E_MMAP_ID_XC_DS` | `0x4610acb0` | XC display; prohibited for PIP |
| 35 | default/invalid | — | No record |
| 36 | `E_MMAP_ID_XC_DOLBY_HDR` | `0x4610ad58` | XC/HDR path; no client contract |
| 37 | default/invalid | `0x4610ae00` | No valid resolver name recovered |
| 38 | default/invalid | — | No record |
| 39 | default/invalid | — | No record |
| 40 | `E_MMAP_ID_AVPLAYER` | `0x4610a818` | OMX static registration only |
| 41 | `E_MMAP_ID_GPU_DIP_MEM` | `0x4610aaf0` | GPU/DIP path; no client contract |

Only ID 13 is traced end-to-end to a known MMSDK object field and consumer.
The dispatcher table proves name/record associations; it does not prove that
all records resolve, are allocated, or are used in each playback session.
HVD/MVD/VPU initialization additionally has kernel-side NDEC and shared-state
requirements, so it cannot be reduced to this MMAP table.

## 5. VMBX result and independent-session decision

The closed static direct-call set in target `libmmsdk.so` contains 13 calls to
its retry sender at `0x450b0684`. The wrapper serializes caller arguments as
class byte, command byte, length byte, and copied payload before invoking
`MDrv_VMBX_SendMsg`. Direct sites include still-image class `0x2b`, and class
`0x15` commands `0x72`, `0x64`, `0x61`, `0x62`, `0x63`, `0x73`, `0x27`, and
`0x74`; none supplies command `1`. Dynamic-symbol scanning of the retained
media corpus finds `MDrv_VMBX_SendMsg` only as an import of `libmmsdk.so` and
an implementation in `libvdplayer.so`.

This narrows the missing producer but does not prove it absent: it can be an
indirect call, a constructor/early-init route, a private internal queue
producer, or code outside the retained dynamic-link corpus. No message is
replayed and no static reservation is touched.

| Candidate architecture | Static result |
|---|---|
| A. Existing media interface | No documented interface yields an owned VDEC session or decoded-frame export. |
| B. VDEC plus dynamic allocation | Dynamic CMA/MMA contracts and VPU-context setup are still incomplete; static MMAP regions are not substitutes. |
| C. Global arbitration/isolation | Stream bookkeeping exists, but an external exclusive lease and last-task-safe teardown are not proven. |
| D. Impossibility | Not proven. The absence of a recovered route is not hardware impossibility. |

The only currently permitted PIP path remains application-owned I420 through
the DirectFB/EGL renderer. A future backend must acquire an authorised
application-owned allocation/session, establish cache and VPU synchronization,
obtain an owned image descriptor plus exact-once release callback, and prove
that destruction cannot tear down TVOS VPU state before any active VDEC test.

## 6. Reproducible offline tooling

`scripts/mmap_memory_map.py` parses a supplied local `mmap.ini`, preserves
unknown metadata, and reports only same-MIU numeric interval overlaps. It
never accesses hardware and warns by design that an overlap is not free space.
`scripts/extract_mmsdk_mmap_ids.py` takes an offline ARM ELF plus an explicit
branch-table VA and emits the table above. Both scripts are analysis aids, not
runtime platform interfaces. `tests/test_mmap_memory_map.py` covers parsing,
alignment, CMA flags, zero-sized entries, and same-MIU overlap detection.
