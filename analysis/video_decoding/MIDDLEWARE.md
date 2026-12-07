# Constructor Middleware: VDP Resource Handoff and Renderer Boundary

## Scope and safety result

This report records a static-only reconstruction of the stock multimedia
middleware on December 6, 2026. The target inputs are local stock-library
copies under \`analysis/video_decoding/mmplayer/\`; they are not published. No
TV connection, media IPC, VDEC/CMA call, physical mapping, or service-owned
buffer access occurred while producing this report.

The result closes an important ambiguity: the pointer stored by
\`libvdplayer.so\` at decoder-context offset \`+0x324\` is not a caller-created
CMA allocation and is not one 0x38-byte MMAP record. It is an internal VDP
record built after a mailbox handoff of a larger, pre-existing shared
configuration. The full message schema, ownership, cache policy, and teardown
remain unrecovered. There is therefore no safe standalone VDEC prototype and
no permitted active VDEC test.

## Evidence map

| Component | Static evidence | Established fact | Boundary that remains unknown |
|---|---|---|---|
| \`libmmsdk_porting.so\` | \`PT_MMAP_GetBuffer\` | Returns a copied 0x38-byte MMAP metadata record for an existing reservation | It does not allocate CMA memory, grant an ownership lease, or establish cache state |
| \`libmmsdk.so\` | \`MMSDK_CreateMediaItem\`, \`videoCreateMedia\`, VMBX wrappers | Creates the media-session configuration and drives mailbox infrastructure | Private session/message layouts and their destruction order |
| \`libvdplayer.so\` | VMBX receiver, \`FUN_4356ebcc\`, \`FUN_43588738\` | Receives a physical configuration address, maps it with \`MsOS_PA2KSEG1\`, and installs an internal record at context \`+0x324\` | All fields, allocation owner, cache synchronization, and lifetime |
| \`libmmsdk_mmp.so\` | \`NativeWin*\` wrappers | Bridges MMSDK to a private \`OMXVideoRenderer\` | Callback descriptor ABI, fences, buffer ownership, and release procedure |
| \`libmmutils.so\` | \`OMXVideoRenderer\`, \`Detiler\`, \`GraphicBufferMstar\` | Implements the renderer and reaches stock XC/GOP/MVOP display dependencies | No caller-owned frame export, fence, or release contract |
| \`tvroot/mslib/libmmp.so\` | \`android_mct::MstPlayer\` symbols | Supplies compressed-input and Android-native-window plumbing | It does not expose a documented client-owned decoded-frame API |

## 1. MMAP records are inputs, not VDEC allocations

\`PT_MMAP_GetBuffer(itemId, destination)\` in the target porting library lazily
initializes its MMAP registry, looks up the requested item, and copies a fixed
0x38-byte record to \`destination\`. The established fields are an existing base
address, its KSEG1 CPU alias, recorded size, a validity/type byte, and opaque
metadata. The registry source is \`MMAPInfo\`; the routine does not call a CMA
allocator or create a new mapping on behalf of the caller.

\`libmmsdk.so\` uses these records while assembling framework resource sets. At
least one target resource label is directly tied to this path:
\`E_MMSDK_BUF_VDPLAYER_SHAREMEMORY_EXT\` is looked up with item ID \`0x25\`.
That proves that VDP-related static reservations enter the middleware through
MMAP lookup. It does not identify every resource ID, establish that a given
record is privately usable by an application, or make its addresses valid
inputs to an independent VDEC call.

## 2. Media-session construction reaches a mailbox, not a public VDEC ABI

For media type \`2\`, \`MMSDK_CreateMediaItem\` reaches the internal
\`videoCreateMedia\` routine (\`FUN_450cedc4\`). Its observed order is:

1. obtain MMAP information and construct the framework resource set;
2. allocate a 0x190-byte per-media configuration owned by the MMSDK media
   item;
3. register and enable private VMBX handling; and
4. submit private VMBX packets through an internal retrying wrapper.

The wrapper initializes a mailbox envelope locally, copies a caller-supplied
payload into it, and retries \`MDrv_VMBX_SendMsg\` for up to two seconds. One
video-create call sends a four-byte payload with private header values
including \`0x2b\` and \`0x10\`. This is evidence of a protocol transaction, not
enough evidence to assign field names or replay the packet.

The \`MMSDK_CreateMediaItem\` path also depends on the wider MMSDK object graph,
including initialization and media-item lifetime handling. Calling the helper
or fabricating its input from an application would skip ownership and teardown
that the target uses internally.

## 3. Exact handoff into the VDP record

The receiving side in \`libvdplayer.so\` is now partially resolved:

1. \`FUN_43568320\` reads VMBX class \`0x15\`. For its message type \`1\`, it
   reconstructs a 32-bit value from the received bytes and passes it to
   \`FUN_4356ebcc\`.
2. \`FUN_4356ebcc\` immediately passes that value to \`MsOS_PA2KSEG1\`; the value
   is therefore consumed as a physical address. It validates a shared
   configuration of size \`0x30e20\` and a marker at word offset \`0x3ff\`
   (\`0x5a5aa5a5\`) before deriving internal state from it.
3. The VDP initialization paths \`FUN_4356bee0\` and \`FUN_43576708\` use the
   resulting internal static record. A direct reference trace locates that
   record at module virtual address \`0x436478b8\` in this stock-library build.
4. \`FUN_4356bee0\` calls \`FUN_43588738\` with that record. The latter stores
   its argument in the decoder context at \`+0x324\` and performs state checks;
   it does not allocate the record.

The VDEC constructor subsequently consumes the installed record, including
the observed bitstream, code, and frame VA/size pairs, and translates them via
\`MsOS_VA2PA\`. This establishes the real direction of dependency:

\`\`\`text
MMAP reservations -> MMSDK media item -> private VMBX transaction
  -> physical shared configuration (0x30e20, marker validated)
  -> internal VDP record -> decoder context +0x324 -> VDEC setup
\`\`\`

The following are deliberately **not** inferred: the complete \`0x30e20\`
layout; the VMBX header, routing, or authorization fields; whether its storage
is CMA, a boot reservation, or another framework object; CPU/VPU cache
operations; and the reference-counted destroy path. Any of those gaps is
sufficient to prohibit reproducing the transaction.

## 4. \`MApp_MediaCodec\` is process infrastructure, not stream construction

The target exports \`MApp_MediaCodec_Initialize\` and
\`MApp_MediaCodec_Destroy\` from \`libvdplayer.so\`. Static reconstruction shows
that the initializer has no media-resource argument: it creates global VMBX
infrastructure and a worker thread, then waits for its start state. The
destroy routine signals and joins that worker and deinitializes the VMBX
layer. \`libmmsdk.so\` calls this pair as part of its broader media lifecycle and
performs cleanup when initialization fails.

Consequently, a successful bare call to \`MApp_MediaCodec_Initialize\` would not
create a decoder, allocate a bitstream/frame buffer, register CMA callbacks,
or provide a frame output. It would only enter shared stock infrastructure.
It must not be used as an active probe or as an application API.

## 5. Renderer path: descriptor recovered, contract still unsafe

\`libmmsdk.so\` loads \`libmmsdk_mmp.so\` for native-window integration. The
previous attribution was incorrect: \`libstagefrighthw.so\` is a small OMX
plugin (\`MSOMXPlugin\`/\`createOMXPlugin\`), while \`libmmutils.so\` implements
\`OMXVideoRenderer\`. The latter depends on stock XC/GOP/MVOP display libraries.

The exact callback slots and the 0x40-byte \`ST_FRAMEBUFFER_INFO\` descriptor
are now statically recovered. Its verified fields include bus address, size,
width, height, pitch, crop, format, and a physical-continuity flag. The final
0x18 bytes are opaque native-buffer-manager data. No I420-plane layout,
EGLImage, native handle, fence, release token, or ownership transfer has been
found. The renderer can initialize/flip the stock display path before it calls
the callbacks, so the callbacks remain prohibited as active probes.

\`MstPlayer\` in \`libmmp.so\` offers compressed-input methods such as
\`pushESPayload\`, \`dequeueVideoInputBuffer\`, and \`cancelVideoInputBuffer\`,
and attaches an Android native window through \`setNativeWindow\`. These are
input and surface-presentation mechanisms, not proof that decoded images can
be borrowed by an external GLES client. No target-safe relationship to
\`EGL_MST_image_native_buffer\` has been established. The full evidence is in
\`STAGEFRIGHT_OMX.md\`.

## 6. Consequences and next static work

The current evidence rejects two unsafe approaches:

* synthesizing the \`+0x324\` record from MMAP metadata or arbitrary memory;
* calling \`MApp_MediaCodec\`, \`MMSDK_CreateMediaItem\`, \`NativeWin*\`, or VMBX
  helpers directly from an application while TVOS owns the service stack.

Before a future VDEC or GPU-export proposal, static evidence must establish:

1. the full VMBX message and \`0x30e20\` configuration ownership/lifetime;
2. the exact allocation source and CPU/VPU cache synchronization for every
   VDEC input/output region;
3. isolation from the global VPU/HVD/MVD shared contexts already used by TVOS;
4. the \`OMXVideoRenderer\` callback descriptor, native-buffer ownership,
   synchronization fence, and exactly-once release contract; and
5. a target-supported way to create and destroy the entire media session
   without using TVOS-owned buffers or services.

Until all five are demonstrated, the only valid GPU input remains frames
allocated and owned by this application. The existing raw-I420 renderer stays
separate from stock VDEC output.

## 7. Constructor/OMX/prototype comparison (static proof, Dec. 7)

The two constructor paths share the VDEC API but do not share an allocation
contract. The comparison below is chronological; a difference is not treated
as the cause of the historical ES Reader timeout unless the target code proves
that role.

| Stage | VDP (`libvdplayer.so`) | OMX (`libOMX.MStar.so`) | Retired `vdecprobe` / `v2probe` | Consequence |
|---|---|---|---|---|
| Global setup | private media-session/VMBX transaction produces a validated `0x30e20` configuration and an internal record | `OMX_Init` enters `MS_OSAL_MmapInit`; no VMBX import is present | manually initialised libraries or performed an ABI-only audit | neither prototype supplied a constructor-owned resource chain |
| Stream | obtains a stream as part of constructor state | `MsVdecOpenInteral` calls `GetFreeStream`, with retry/exit logic | historical probe called `GetFreeStream` directly | stream reservation is global state, not capability discovery |
| Memory source | VDP consumes a record installed at context `+0x324`; upstream producer remains private | `MsVdecInit` looks up existing MMap IDs and registers ranges | fixed carve-out addresses and dynamic MPool mappings | the latter fabricated neither allocation ownership nor registration authority |
| Pre-init controls | system and private wrapper presets precede init | legacy EX controls are translated into V2 controls, including dynamic-CMA and buffer-info registration | guessed control values and structures | OpenMAX proves an order, but its reservations remain stock-owned |
| Init record | constructor converts framework VA fields to PA and fills the 0x8d wire record | builds the same-sized 0x8d wire record from its prepared state | hand-filled SDK structure with stock addresses | the wire shape alone does not grant valid address ownership |
| Task startup | enters VDEC through global driver contexts | calls `MApi_VDEC_EX_Init`, then post-init controls, ES-buffer malloc, and Play | reached VPU task startup and timed out | target timeout occurs late, after firmware/shared-control work |
| Input | constructor-specific producer | normally writes VDEC-provided ES storage, then queues/fires | copied bytes into an arbitrary carved-out alias | a CPU pointer is not automatically VDEC ES ownership |
| Output/release | stock presentation remains private | preserves descriptor tokens, and releases through `MsVdecFree` | acquired/released manually without a demonstrated matching owner | application code needs an owned stream and exact-once tokens |
| Teardown | private lifecycle | release residual frames, `Exit`, and possible secure cleanup | attempted release/exit against guessed stream state | close may alter global VPU state and is not a harmless rollback |

The former `ES Reader Check timeout` is therefore narrowed to a missing
pre-task contract: valid allocation ownership, registered ranges, full
pre-init controls, shared global context coexistence, and cache protocol were
all absent or unproven in the old path. The timeout itself is still not proof
that any single missing item caused the failure.

## 8. Session-management and secondary-feature audit (Dec. 7)

The target exports a complete-looking MMSDK lifecycle:
`MMSDK_Initialize`, `MMSDK_CreateMediaItem`, `MMSDK_Play`, `MMSDK_Stop`,
`MMSDK_DeleteMediaItem`, and `MMSDK_Finalize`, with preview and thumbnail
operations. This is constructor infrastructure, not a recovered public client
contract.

The qualified static lifecycle is:

```text
MMSDK_Initialize
  -> MApp_MediaCodec_Initialize (global VMBX worker/infrastructure)
  -> MMSDK_CreateMediaItem (media type 2 video path)
       -> MMAP metadata/resource set + 0x190 media configuration
       -> VMBX registration/enable + private messages
       -> VDP validates 0x30e20 shared configuration
       -> VDP installs its internal record and enters VDEC
  -> Play / Stop -> DeleteMediaItem
  -> MApp_MediaCodec_Destroy / MMSDK_Finalize
```

No export was found that returns a client-owned VDEC stream lease, frame
descriptor, plane mapping, fence, or release token.
`MMSDK_DequeueVideoInputBuffer` and `MMSDK_CancelVideoInputBuffer` concern
compressed *input* buffering, while the known data-buffer IPC returns scalar
information rather than an image. Guessing a media item, VMBX packet, or
0x30e20 configuration would skip the constructor's ownership and teardown.

Target strings also prove preview/thumbnail code (`MM_BeginPreview`,
`MM_StopPreview`, `MM_StartThumbnail`, `MMSDK_SetPreviewMode`, and
`MMSDK_GetThumbnail`). They route through MMPlayerService, the pipeline
manager, and stock display/XC code. The product configuration reports
`PIP_ENABLE=0`; neither this nor DLNA/WiDi/media-browser strings demonstrates
a secondary H.264 task, HDMI3 coexistence, isolated resources, or an
image-export ABI. These are research targets, not APIs to call.

The next acceptable middleware proof is narrower than replaying
`MMSDK_CreateMediaItem`: a documented client identity/authorization, complete
create/delete ownership, and an owned-frame export/release interface. Without
all three, an MMSDK route cannot progress to hardware validation.

## 9. MMSDK and MMPlayerService boundary: what the exported API does prove

The target `libmmsdk.so` export table contains the following entry points. The
table records direct static evidence, rather than treating export names as a
complete or supported application ABI. The library is stripped, so the exact C
prototypes, opaque item layout, callback ABI, and failure codes are not yet
recoverable from symbols alone.

| Entry point | Directly observed local behaviour | What remains unproved |
|---|---|---|
| `MMSDK_Initialize` | Initializes MMSDK process state, including porting memory state and synchronization objects; the wider initialization path uses `MApp_MediaCodec_Initialize`. | Caller identity, required application type/configuration, and whether an independent process is authorized. |
| `MMSDK_CreateMediaItem` | Media type `2` reaches `videoCreateMedia`, constructs a 0x190-byte item configuration, consults MMAP metadata, and drives private VMBX setup. | Item parameter layout, resource owner, session identifier semantics, and rollback contract. |
| `MMSDK_Play` / `MMSDK_Stop` | Validate and dispatch through the private media-item implementation. | State transition values, notifications, and whether either operation alters TVOS display or VPU-global state. |
| `MMSDK_DeleteMediaItem` | Destroys the private item through its implementation. | Ordering against VDEC task exit, buffer release, VMBX unregister, and failure recovery. |
| `MMSDK_Finalize` | Reaches porting-memory finalization and process-level cleanup after item teardown. | Whether it is safe while any stock client, item, worker, or VPU task exists. |
| `MMSDK_DequeueVideoInputBuffer` / `MMSDK_CancelVideoInputBuffer` | Dispatch input-buffer requests to the private item/player object. | ES buffer descriptor, token ownership, valid state, cache operation, and whether arbitrary Annex-B input is accepted. |
| `MMSDK_ES_PushPayload` / `MMSDK_ES_PushPayload64` | Exported compressed-input submission paths exist. | Payload structure, timestamp units, ownership until consume/cancel, and VDEC stream association. |
| `MMSDK_GetThumbnail` / `MMSDK_SetPreviewMode` | Exported thumbnail/preview controls coexist with pipeline, display/XC, and JPEG-encoder dependencies. | Decode engine, source format, pixel format, output buffer owner, callback, and a client-owned image export. |

`libmsrv_mmplayer.so` imports this MMSDK API and is the local engine layer.
`libmmplayerservice.so` imports its preview/thumbnail methods
(`MM_BeginPreview`, `MM_StopPreview`, `MM_StartThumbnail`, and
`MM_StopThumbnail`), while the client-side Binder library resolves the
`mmplayer` service (`mstar.IMMPlayerService` / `mstar.IMMPlayer`). This proves
a service/client split, but not a generic headless-decode service: the only
recovered video-buffer Binder query returns two scalar `int32` values and no
file descriptor, image, mapping, fence, or release token.

The static thumbnail evidence is consequently negative for the current goal.
The presence of `PT_encodeJpeg` and display/pipeline dependencies makes a
stock-owned preview/capture pipeline plausible, but neither establishes that a
thumbnail is hardware-decoded nor exposes application-owned YUV/RGB pixels.
No thumbnail, preview, MMSDK, Binder, VMBX, or service action may be used as a
probe until its complete session and output-ownership contract is recovered.

The targeted public-source check was also negative: exact searches for
`HAL_VPU_EX_CheckEsReaderSupport`, `MMSDK_DequeueVideoInputBuffer`, and
`MMSDK_GetThumbnail` returned no publicly indexed implementation or client
sample. The local public-reference corpus remains limited to structural
comparison: [Amazon MStar T1](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1)
and the local-only Utopia mirror are not evidence that their private HVD or
MMSDK ABI is compatible with this M7322 firmware.
