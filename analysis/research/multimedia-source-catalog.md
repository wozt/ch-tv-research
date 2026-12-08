# External Multimedia Source Catalogue

## Scope, method, and legal boundary

This December 8, 2026 catalogue answers a narrow question: whether a public,
lawfully reusable implementation demonstrates an independent MStar TV VDEC
session with application-owned compressed input and CPU-accessible decoded
frames. It is static research only. No target library was loaded, no MMSDK,
OMX, Utopia, VDEC, CMA, MMA, MMap, or cache operation was invoked, and no TV
operation occurred.

Searches covered GitHub repository metadata and trees, direct exact-name web
queries, Sourcegraph's public global index, and GitLab's public project API.
Exact Sourcegraph searching for `MMSDK_ES_PushPayload` returned no indexed
result. GitHub's unauthenticated code-search endpoint requires authentication,
so it was not used. GitLab's broad `mstar` project result set did not contain a
relevant MStar TV multimedia implementation. These negative results describe
the reviewed public indexes, not all Internet-hosted material.

Third-party trees materialised under `analysis/sdk/` are ignored, local-only,
and never copied into this repository's public publication. A public Git tree
does not override a file-level proprietary/confidential notice.

## Target identifiers and search outcome

The target OMX build metadata identifies `LIBCODE:OMX_`, `LIBVER:01.01`,
`MMDK-01.125.22b856f`, `20200612`, `163326`, and `a1ad0e57`; see
[`OMX_IL.md`](../video_decoding/OMX_IL.md). Exact-name searches did not locate
public C sources, headers, an SDK release, or an application client for those
identifiers, `MMSDK_ES_PushPayload`, `MMSDK_CreateMediaItem`, or
`libvdplayer.so`. This is a material negative result: the current target
MMDK/MMSDK/VDPlayer ABI must be reconstructed from permitted local static
evidence, not substituted with a generationally similar SDK.

## Evaluated corpus

Classification: **A** means a proven, usable implementation on a close
platform; **B** a functional example on a nearby platform; **C** partial,
historical, header, or structural evidence; **D** unrelated or unusable for
the present goal. No source below is an A or B result for M7322.

| Project | URL and reviewed revision | Licence | SoC / generation | Utopia / VDEC evidence | Source and functional sample | Resource management / CPU output | M7322 compatibility and usefulness |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Amazon MStar T31 | [tree](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/tree/d0011b595354dbb8da1671b61d880a683a4d8873), `d0011b595354dbb8da1671b61d880a683a4d8873` | Mixed source notices; relevant M7322 VDEC headers state GPL-2.0-only OR BSD-3-Clause | M7322, Linux 4.9.44 | Utopia2K configuration; VDEC V2 headers and ARM archive | Headers/configuration and `libapiVDEC.a`, not C VDEC userspace or player sample | No demonstrated client allocator, input ownership, frame export, or cache protocol | **C.** Closest public ABI-family evidence; archive and headers cannot establish a safe independent call sequence. |
| Amazon MStar T1 | [tree](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6), `30772ada19cadc785c896987c13c026a830b95f6` | GPL-2.0-or-later for the VDEC source files reviewed | Earlier MStar TV family | UTPA2-700 VDEC V3, HVD/MVD/NDEC/HAL source | Real family implementation, but bootloader SDK context rather than a standalone Linux application | Models NDEC and callback control flow; no M7322-private resource producer or application-owned CPU-frame sample | **C.** Best lawful implementation-family reference, not a drop-in ABI. |
| Amazon MStar T22 | [tree](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/tree/5254e59183c97588fce38cb64624997c0ec9bb47), `5254e59183c97588fce38cb64624997c0ec9bb47` | GPL kernel source | Nearby Linux 4.9 MStar TV family | CMA/MMA driver and headers, not a VDEC application | Kernel allocator/driver source; no independent player | Explains driver-side CMA ownership and alignment only; no VDEC client or decoded-frame export | **C.** Useful to reject guessed allocations; does not provide a VDEC route. |
| Toysoft Chakra3 mirror | [tree](https://github.com/Toysoft/mstar/tree/5d447aa5b54b60ede27d5fda42d481efa4b10ff8), `5d447aa5b54b60ede27d5fda42d481efa4b10ff8` | No repository licence; reviewed files are MStar proprietary/confidential | Historical Chakra MStar platform | Historical VMBX/VDPlayer application layer; build links precompiled VDEC archive | Source has an outer file-player controller (`MApp_VDPlayer`) and demux code, but no decoder-core C source | Documents historical mailbox-driven init/play/stop patterns; no safe CPU-frame export or application-owned VDEC buffers | **C.** Valuable historical boundary evidence only; cannot be reused, published, or treated as M7322 compatible. |
| hradec mstar6a918 | [tree](https://github.com/hradec/mstar6a918/tree/099211277c4144601cde1bee4aa751de185e6b2b), `099211277c4144601cde1bee4aa751de185e6b2b` | No declared repository licence; contains proprietary-labelled headers | Napoli / Linux 3.1.10 historical tree, not the CHiQ Linux 4.9.44+ kernel | VDEC/Utopia declarations and MBX enum values, no recovered player implementation | Kernel/MBoot sources and headers, not Linux multimedia client source | No input/frame ownership or output implementation | **D.** Historical names only; cannot correct or replace the M7322 analysis. |
| jockyw2001 Utopia mirror | [tree](https://github.com/jockyw2001/utopia/tree/53ee8cc121a030b8d368113ac3e966b4705770ef), `53ee8cc121a030b8d368113ac3e966b4705770ef` | Proprietary/confidential MStar-labelled material | Older/mixed Utopia source collection | VDEC Lite/V1/V2/V3, HVD/MVD/HAL paths | Broad implementation reference, including NDEC/callback code | Structural allocator and callback comparison only; no independent target contract | **C.** Local comparison only; never copied or published, and not ABI proof. |
| Yi Hack MStar | [tree](https://github.com/roleoroleo/yi-hack-MStar/tree/d74b11e5fb63bb7ceb6002c525122f081471b1c8), `d74b11e5fb63bb7ceb6002c525122f081471b1c8` | GPL-3.0 | SigmaStar/MStar camera firmware, not a TV platform | Camera MI interfaces, not the TV Utopia/MMSDK chain | Camera-firmware project, no matching TV player path | Different media and memory model; no relevant VDEC frame contract found | **D.** Lawful source but wrong platform and interface. |
| Project Macaw | [tree](https://github.com/Deepak-Kambala/project-macaw/tree/3da147d213beaaea7e30cef99d99dcd8a0f4c5fe), `3da147d213beaaea7e30cef99d99dcd8a0f4c5fe` | No declared repository licence | MSD6306/TSUMV59 non-smart TV bare metal | Historical Utopia/Aeon context, no Linux VDEC client | USB JPEG/MP3-oriented bare-metal project | No Linux allocator, VDEC session, or CPU image export | **D.** Not technically or legally suitable. |
| R0rt1z2 Android bootable MStar | [tree](https://github.com/R0rt1z2/android_bootable_mstar/tree/25fbfedaad370ab6b8fe4e22cae1a49c43b91d21), `25fbfedaad370ab6b8fe4e22cae1a49c43b91d21` | No declared repository licence | Android bootloader source | Bootloader only | No multimedia client or VDEC source found | No relevant ownership/output contract | **D.** Boot path only. |

The two local materialised historical clones are intentionally recorded above
rather than committed. Each of those remotes had only the `master` branch
visible when checked; no alternate branch supplied a closer VDEC client.

## Concrete constructor-client result

Target static analysis adds a new, directly evidenced client layer. The only
local shared object that imports the complete MMSDK lifecycle and compressed
input entry points is `libmsrv_mmplayer.so`. Its C++ facade
`MSrv_MM_PlayerInterface` performs the following owner-mediated work:

1. `MM_Initialize` serializes and reference-counts process-wide MMSDK
   initialization, calls `MMSDK_Initialize`, sets its debug level, and rolls
   back with `MMSDK_Finalize` on failure.
2. `MM_CreateMediaItem` accepts an opaque `ST_MEDIA_INFO` reference, builds a
   larger private temporary configuration, calls `MMSDK_CreateMediaItem`, then
   attempts to register the output item in `MediaInstance` before returning.
   The observed input copy is 176 bytes; that is an observed wrapper copy, not
   a public struct definition. The MMSDK callee receives a 64-byte-prefix
   temporary, a 16-by-24-byte temporary table, maximum index 15, and an output
   pointer. It is an observed private call boundary, not a callable ABI.
3. `MM_PushPayload` first configures a custom ES-header operation and then
   calls `MMSDK_ES_PushPayload`; its 32-bit envelope is at least four readable
   words in this wrapper. The 64-bit entry point has a different opaque
   envelope. Neither observation establishes payload semantics, cache state,
   or completion ownership.
4. `MM_DequeueInputBuffer` requires both a valid registered item and a
   non-null caller pointer before it forwards to `MMSDK_DequeueVideoInputBuffer`.
   `MM_ReleaseInputBuffer` forwards to `MMSDK_CancelVideoInputBuffer`, showing
   that the latter is cancellation/cleanup of an acquired input buffer, not a
   decoded-frame release operation.
5. `MM_DeleteMediaItem` requires a registered `MediaInstance`, calls
   `MMSDK_DeleteMediaItem`, and deinitializes that instance when deletion
   fails. Callback dispatch is item-scoped and turns many MMSDK callback kinds
   into the private `MSrv` event stream; I/O acknowledgement state is held in
   `MediaInstance` until consumed.

This proves that the stock caller owns an additional item registry, callback
dispatcher, and global lifecycle above MMSDK. It does **not** prove that an
outside process is authorized to create an item, define the private input
envelopes, access decoded frames, or safely finalize shared MMSDK state.
The facade allocates ten 40-byte bookkeeping records; that limit is strictly
an application registry capacity and cannot be interpreted as ten decoder
instances or hardware leases.

The target video-create vicinity also registers private VMBX classes `0x2b`,
`0x2c`, and `0x2d` with an observed queue-depth argument of 32 and sends a
four-byte packet on class `0x2b`. A later direct string recovery corrects the
scope of that observation: VDP names these classes
`E_MBX_CLASS_STILLIMAGE_CMD_IO`, `E_MBX_CLASS_STILLIMAGE_DATA_IO_FAST`, and
`E_MBX_CLASS_STILLIMAGE_DATA_IO`; its separate class `0x15` is
`E_MBX_CLASS_VDPLAYER_FS`. No direct `0x2b`-to-`0x15` transition, callback
relay, or payload conversion was recovered. Thus the still-image packet is
not evidence of an H.264 configuration handoff and must not be replayed.

MMSDK does nevertheless write a large related configuration candidate: the
media constructor adopts a pointer already stored at global-object `+0x144`,
stores it at `+0x100`, and writes `0x5a5aa5a5` at candidate offset `+0xffc`.
It writes `0x00030e1f` at offset zero, whereas VDP's recovered marker-present
validator requires `0x00030e20`. This prevents a claim that the candidate is
the physical object passed to VDP; its allocation, PA producer, ownership,
cache transition, and destruction remain target-private.

MMSDK's VMBX symbols are dynamically supplied by `libvdplayer.so`. That
provider's `MApp_MediaCodec_Initialize` calls VMBX initialization with the
observed argument tuple `(2, 0, 2000)`, creates a global worker with a 1-MiB
stack, and its destroy counterpart joins the worker before VMBX
deinitialization. MMSDK is therefore not a self-contained decoder library;
its lifetime reaches the VDP global message layer.

## Best sources and missing components

The three most useful lawful references remain T31 (same M7322 header/archive
family), T1 (readable VDEC/HVD/MVD/NDEC implementation family), and T22
(allocator semantics that rule out guessed CMA usage). They are complementary;
none supplies all of the following missing target-specific components:

- the producer and lifetime of the private VMBX shared configuration consumed
  by `libvdplayer.so`;
- a documented client identity, `ST_MEDIA_INFO` ABI, media-item create/delete
  rollback, and callback descriptor contract;
- a private, application-owned VDEC control/bitstream/frame allocation lease;
- input payload headers, ES ownership until completion, cache handoff, and
  flush/EOF rules;
- CPU mapping, image layout, fence, and release protocol for output frames;
- a coexistence contract for the target-global HVD/MVD/VPU state while TVOS
  keeps HDMI3 active.

Consequently, no complete and suitable public implementation was found. Kodi,
GStreamer, FFmpeg, and standard V4L2 examples cannot fill these vendor-private
interfaces: the target has no demonstrated V4L2 M2M path, and the stock
GStreamer/OMX components still enter the same constructor-owned resources.
SamyGO-style projects may be investigated only for documented standard Linux
interfaces; no authority or relevant MStar MMSDK/VDEC implementation was
found here.

## Viable directions and next static operation

The renderer path remains the only demonstrated application-owned path:
application-owned I420/YUV input to the existing DirectFB/EGL renderer. The
least speculative decoder research direction is to finish the constructor
contract *from the target service outward*: recover the `MediaInstance`
registration and callback input types, then identify the exact producer and
destructor of the VMBX resource record. A direct VDEC or MMSDK call remains
prohibited until that work establishes a private allocation and complete
teardown contract.

The next permitted technical operation is therefore offline only: map the
remaining `MSrv_MM_PlayerInterface` create/delete/callback control flow to the
already documented MMSDK VMBX handoff, and compare the resulting field use
with the target `libvdplayer.so` validator. It must not construct an item,
open a media service, submit an ES buffer, map memory, or touch the TV.
