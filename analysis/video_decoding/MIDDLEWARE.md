# Constructor Middleware: VDP Resource Handoff and Renderer Boundary

## Scope and safety result

This report records a static-only reconstruction of the stock multimedia
middleware, updated on December 8, 2026. The target inputs are local stock-library
copies under \`analysis/video_decoding/mmplayer/\`; they are not published. No
TV connection, media IPC, VDEC/CMA call, physical mapping, or service-owned
buffer access occurred while producing this report.

The result closes the immediate source question for the shared configuration:
MMSDK obtains the existing `E_MMAP_ID_VDPLAYER_DATA` static reservation through
the porting/MMAP stack. Its embedded porting record carries both a physical
address and the CPU KSEG1 alias of that same reservation. VDP receives a
physical address over its private mailbox, converts it to KSEG1 itself, and
reads the resulting configuration. This does **not** make the reservation
caller-owned: its full message schema, cache policy, exclusion protocol, and
teardown remain unrecovered. There is therefore no safe standalone VDEC
prototype and no permitted active VDEC test. The December 8 pass additionally
disproves an earlier implied `0x2b`-to-`0x15` VMBX route: those are distinct
named mailbox classes, and the retained static corpus contains no demonstrated
translation between them.

## Dec. 9 update: complete porting dispatch and narrowed mailbox sender

The 42-entry `PT_MMAP_Initialize` dispatch has now been extracted directly
from the target ARM branch table at ELF VA `0x460f7320`, rather than inferred
from a public header. It confirms the previously recovered ID 13 association
with `E_MMAP_ID_VDPLAYER_DATA` and its `0x4610aab8` private 0x38-byte record.
It also identifies the separate VDEC CPU, frame-buffer, bitstream, share-memory,
XC, AVPlayer, and GPU/DIP record destinations. Cases which retain the initial
`E_MMAP_ID_INVALID` name are explicitly represented as such; a non-null BSS
record pointer is not treated as a valid reservation. The complete table and
the distinction between target observations and reference configuration files
are in `MEMORY_MAP.md`.

A complete direct-call scan of the MMSDK retry sender at `0x450b0684` found
13 call sites. Its three byte arguments are demonstrably class, command, and
payload length before it calls `MDrv_VMBX_SendMsg`. Direct class-`0x15` callers
use commands `0x72`, `0x64`, `0x61`, `0x62`, `0x63`, `0x73`, `0x27`, and
`0x74`, never command `1`; the other direct calls are still-image traffic.
The target retained dynamic-media corpus has one importer (`libmmsdk.so`) and
one implementation (`libvdplayer.so`) of `MDrv_VMBX_SendMsg`. This narrows the
missing class-`0x15`/command-`1` producer to an indirect, early-init, internal
queue, or unretained-code route. It does not prove that no producer exists and
does not authorize a synthetic send.

## Evidence map

| Component | Static evidence | Established fact | Boundary that remains unknown |
|---|---|---|---|
| \`libmmsdk_porting.so\` | \`PT_MMAP_Initialize\`, \`PT_MMAP_GetBuffer\` | Resolves porting ID 13 to \`E_MMAP_ID_VDPLAYER_DATA\`, caches a 0x38-byte record, and exposes its physical and KSEG1 forms | It does not allocate CMA memory, grant an ownership lease, or establish cache state |
| \`libmmsdk.so\` | Global initializer, \`MMSDK_CreateMediaItem\`, VMBX wrappers | Allocates/zeros a 0x940-byte global object; obtains the VDPLAYER_DATA record and writes the media-session configuration through its CPU alias | Private session/message layouts, mailbox sender, and destruction order |
| \`libvdplayer.so\` | VMBX receiver, \`FUN_4356ebcc\`, \`FUN_43588738\` | Receives a physical configuration address, maps it with \`MsOS_PA2KSEG1\`, and installs an internal record at context \`+0x324\` | All fields, allocation owner, cache synchronization, and lifetime |
| \`libmmsdk_mmp.so\` | \`NativeWin*\` wrappers | Bridges MMSDK to a private \`OMXVideoRenderer\` | Callback descriptor ABI, fences, buffer ownership, and release procedure |
| \`libmmutils.so\` | \`OMXVideoRenderer\`, \`Detiler\`, \`GraphicBufferMstar\` | Implements the renderer and reaches stock XC/GOP/MVOP display dependencies | No caller-owned frame export, fence, or release contract |
| \`tvroot/mslib/libmmp.so\` | \`android_mct::MstPlayer\` symbols | Supplies compressed-input and Android-native-window plumbing | It does not expose a documented client-owned decoded-frame API |

## A. MMAP bridge and exact meaning of MMSDK `+0x144` (Dec. 8)

The relevant MMSDK global pointer slot is at target virtual address
`0x45169630` in `libmmsdk.so` `.bss`. Its unnamed initializer allocates
`0x940` bytes with `PT_MsOS_AllocateMemory`, stores the result in that slot,
and calls `memset(..., 0, 0x940)`. It maintains a separate initialization flag
and reference count, and the finalizer joins/destroys initialized resources,
frees the object, and clears the slot. This establishes that `+0x144` begins
as zero and is populated by a later initializer path rather than by the
global allocator.

`MMSDK_CreateMediaItem` passes that global object to its internal MMAP setup
helper. The helper calls `PT_MMAP_GetBuffer(13, global + 0x140)`. The target
porting library maps numeric porting ID 13 to the exact string
`E_MMAP_ID_VDPLAYER_DATA`. On its first use, `PT_MMAP_Initialize` loops over
42 porting IDs; for each it resolves the string through
`MMAPInfo::GetInstance()`, `MMAPInfo::StrToMMAPID`, and
`MMAPInfo::get_mmap`. Target `libMMAPInfo.so` contains the parser plus literal
paths `/config/mmap.ini` and `/config/mmaps.ini`. This is a stock static-MMAP
lookup, not CMA/MMA allocation.

The porting initializer writes a private 0x38-byte destination record. Its
first fields are proven directly by instructions:

| Offset from `global + 0x140` | Proven transformation | Use in MMSDK/VDP |
|---:|---|---|
| `+0x00` | MMAP source-record word `+0x04` | Physical address of VDPLAYER_DATA |
| `+0x04` | `MsOS_PA2KSEG1(record + 0x00)` | CPU KSEG1 alias; this is global `+0x144` |
| `+0x08` | MMAP source-record word `+0x08` | Size value |
| `+0x0c`, `+0x10`, `+0x14` | Copies/derivations from source offsets `+0x15` and `+0x0d` | Untyped private control values |

The source `MMAPInfo::get_mmap` implementation validates a non-`0xffffffff`
address at source `+0x04` and a nonzero size at `+0x08`; it searches packed
source entries by ID. The retained target code does not establish semantic
names for its later packed fields, so no C structure is asserted beyond the
observed offsets.

The media constructor loads `global + 0x144`, stores it at `global + 0x100`,
and then writes its large configuration via the latter. It writes the marker
at configuration `+0xffc` and header `0x00030e1f` at `+0x00`. Conversely, the
VDP class-`0x15`, command-`1` receiver supplies a physical value to
`MsOS_PA2KSEG1` and validates the mapped configuration. Its exact
`0x00030e20` plus-marker path is a fast path; the following bounded legacy
range includes `0x00030e1f`, so the prior claim that the one-unit difference
alone proves rejection is withdrawn.

This establishes address correspondence, not a usable interface. The direct
MMSDK call-site scan finds no class-`0x15`, command-`1` call to its generic
sender; observed class-`0x15` sends use other commands. The physical-address
emitter, lock/cache transition, allocation authority, and teardown owner
remain unknown. Nothing here authorizes mapping the physical address, using
the static reservation, or submitting VDEC work from our application.

## A. VMBX classes, dispatch, and the removed false link (Dec. 8)

The VMBX implementation is exported by the target `libvdplayer.so`, not by a
separate dynamic MBX library. Its dynamic dependencies are only `libtee_mm.so`,
`libgcc_s.so.1`, and libc. `MDrv_VMBX_Init`, registration, enable, send,
receive, clear, status, and deinitialization are all defined in that DSO. The
implementation creates mutex-protected internal queues and copies bounded
messages; `MDrv_VMBX_Init` is called by `MApp_MediaCodec_Initialize` with
`(2, 0, 2000)`. This establishes a local queue implementation. It does **not**
establish that every eventual transport action is confined to one process or
that no opaque lower-level transport exists; it does establish that no separate
dynamic VMBX provider or named userspace broker was found in the retained
named-library corpus.

The VDP worker setup at `0x43564a24` registers five class values. The adjacent
read-only strings identify their roles exactly:

| Class | Target string | VDP setup / consumption | Conclusion |
|---:|---|---|---|
| `0x15` | `E_MBX_CLASS_VDPLAYER_FS` | Registered by the VDP worker; polled by `0x43568320` | Its command `1` path reconstructs a 32-bit value and passes it to the shared-configuration validator. |
| `0x16` | `E_MBX_CLASS_VDPLAYER` | Registered by the worker; callback registration depends on a runtime slot | Callback target and traffic are not recovered. |
| `0x2b` | `E_MBX_CLASS_STILLIMAGE_CMD_IO` | Registered by the worker and by the MMSDK still-image path | This is a still-image command class, not evidence of a VDP configuration message. |
| `0x2c` | `E_MBX_CLASS_STILLIMAGE_DATA_IO_FAST` | Registered by the worker; callback registration depends on a runtime slot | Still-image fast-data role; callback target is unknown. |
| `0x2d` | `E_MBX_CLASS_STILLIMAGE_DATA_IO` | Registered by the worker | Still-image data role. |

`libmmsdk.so` does register `0x2b`/`0x2c`/`0x2d` at queue depth 32 and sends a
four-byte `0x2b` command `0x10` packet in the nearby still-image branch. The
names above remove the former inference that this packet was an intermediate
H.264 or VDP configuration transaction. No direct branch, callback-table
entry, mailbox relay, or payload conversion from `0x2b` to class `0x15` was
found. Class `0x15` is used elsewhere by MMSDK for numerous commands, but the
static pass has not identified a class-`0x15`, command-`1` send whose four-byte
payload is proven to be the physical configuration address consumed by VDP.

The two private wrappers also recover an internal envelope boundary, solely
for analysis of the target binaries:

| Layer | Recovered fields | Limit |
|---|---|---|
| MMSDK retry sender at `0x450b0684` | A local 24-byte record has a leading internal word; class, command, and length occupy subsequent byte fields; payload is copied after them before `MDrv_VMBX_SendMsg`. | Not a public VMBX ABI. The first word and status/error semantics are not typed. |
| VDP receive wrapper at `0x4356a7b0` | Receives a class with its internal high-bit flag, then produces a compact record where bytes `+1`, `+2`, and `+3` are class, command, and length, followed by payload. | The high bit, queue selection, and receiver-side status fields are private implementation details. |
| VDP class-`0x15` poller at `0x43568320` | Dispatches on compact-record byte `+2`; command `1` reconstructs four payload bytes as one 32-bit input. | Endianness is visible in the reconstruction, but the producer and ownership of the resulting value remain unknown. |

No packet is replayed, no address is fabricated, and these observations do not
authorize use of the private functions.

## 0. Normalized non-secure H.264 trace (target log, Dec. 7)

`analysis/logs/dm_stock2.txt` contains three serial H.264 initializations.
This section distinguishes what the retained target log proves (`[T]`) from
static reconstruction (`[D]`) and from information that remains absent
(`[U]`). The log is a partial debug trace, not an API trace: an absent line
does not prove an absent call.

| Session | Target-log interval | Proven initialization facts | Proven output/close facts | Limits |
|---|---|---|---|---|
| A | 46.532066 to 54.826972 s | `[T]` stream index 0, source mode 2, H.264 codec 11, secure flag 0, setting `0x7800`, FB `0x09c00000/0x0ac00000`, ES `0x08c00000/0x01000000`, VPU `0x087c0000/0x00300000`. NDEC logs also name PB `0x08ac0000/0x00060000`. | `[T]` 124 `GetNextDispFrame` records, 124 matching later releases, then exit complete. | `[U]` no task-create line, frame geometry, ES submission, or preset calls are logged. |
| B | 55.074179 to 65.772606 s | `[T]` same index, mode, codec, flag, setting, FB, and VPU; ES is `0x08c00000/0x00800000`; the VDEC output line adds driver-process `0x08c00000/0x0000f000`. Task `0x4040` is created with command `0x40102`, argument `0x00100000`, BBU ID 0, offset 0. | `[T]` `first frame ready`, then exit complete. | `[U]` this verbosity level contains no get/release or submission lines. |
| C | 66.013590 s to end of retained trace | `[T]` same configuration and task-create tuple as B; `first frame ready` is logged. | `[T]` no close is retained. | `[U]` the trace ends before a lifetime conclusion is possible. |

The two completed sessions are ordered, not concurrent: A's `Exit Done` is at
54.826972 s, before B starts at 55.074179 s; B's is at 65.772606 s, before C
starts at 66.013590 s. All three use stream index 0 and the same FB/VPU
ranges. The trace therefore **does not demonstrate two simultaneous decoder
tasks**, resource partitioning between clients, or a spare independent
stream. The initial `GetFreeStream Fail: Not Support Multi Main Stream` in A
is an admission failure for the then-current main-stream state, not evidence
that two main streams coexist.

### Frame ownership visible in session A

`[T]` The frame log records two alternating display-queue indices,
`0x50000` and `0x50001` (62 acquisitions each). The retained private-data
tokens range from 1010 through 1019. Every one of the 124 acquisitions has a
later release with the identical `(queue index, private-data token)` pair. Two
additional releases have no preceding matching acquisition in the retained
ordered fragment. They may reflect an acquisition outside the retained window
or a missing log line; the fragment cannot safely attribute them. The last
retained acquisition is released during exit. This is strong evidence for
exact token return in the constructor path, but it does not expose plane
addresses, frame dimensions, an image mapping, or a client-transfer rule.

The successive PTS values in the acquisition records are normally separated
by 6030 units, while wall-clock log timestamps are roughly 65 ms apart. The
PTS timebase and source content are not recorded, so this is not reported as
a video frame rate. No `PushDecQ`, `FireDecCmd`, ES write, NAL, SPS/PPS,
flush, or EOF event appears in the retained trace. Compressed-input
submission cannot be reconstructed from this log alone.

### What the trace changes about the ES Reader diagnosis

`[T]` All three ordinary H.264 initializations report
`bSecureModeEnable = 0`, and B/C reach task creation plus first-frame-ready.
`[D]` The private OP-TEE transaction is conditional on the separate global
secure-VPU branch. It cannot be a prerequisite demonstrated by these
non-secure sessions. The retired prototype's secure call order remains an
invalid experiment, but it is **not** a demonstrated cause of the ES Reader
timeout on the ordinary constructor route.

The remaining valid conclusion is narrower: task creation needs correctly
registered constructor control state, resource records, and global driver
state; the trace does not identify their allocation owner or the firmware
condition that produces ES Reader state 2. No secure-mode, OP-TEE, CMA, MMA,
or IOMMU action follows from this analysis.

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
construction route beginning at \`0x450cedc4\`. The direct observations in
that route are MMAP-information collection, allocation of a 0x190-byte
per-item object, adoption of a pre-existing global pointer, and initialization
of fields through that pointer. They do not establish that the object itself
is physically backed, is a VDP input, or owns any decoder range.

The generic MMSDK sender initializes a private mailbox envelope locally,
copies a caller-supplied payload into it, and retries \`MDrv_VMBX_SendMsg\` for
up to two seconds. This describes an internal wrapper, not a public protocol.
In particular, the nearby branch that registers classes \`0x2b\`, \`0x2c\`, and
\`0x2d\` with queue depth 32 and sends four bytes using class \`0x2b\`, command
\`0x10\`, is now classified by the VDP class strings as **still-image traffic**.
It is not a demonstrated substep of H.264 session construction and not a
transition into the VDP class-\`0x15\` receiver. No complete packet schema,
sender-to-receiver connection, or ownership of the resulting configuration has
been recovered. These private classes and wrappers are not safe discovery
probes or application message IDs.

The \`MMSDK_CreateMediaItem\` path also depends on the wider MMSDK object graph,
including initialization and media-item lifetime handling. Calling the helper
or fabricating its input from an application would skip ownership and teardown
that the target uses internally.

### VDPLAYER_DATA configuration built by MMSDK (superseded boundary update)

The media-type-2 construction route beginning at `0x450cedc4` first calls
`PT_MMAP_GetMminfo` and allocates a separate 0x190-byte per-item object. The
former call only copies the current `MMAPInfo::get_mminfo()` snapshot (seven
32-bit fields and one byte in the observed target implementation); it neither
allocates a decoder resource nor returns an ownership lease. The 0x190-byte
allocation is likewise a normal MMSDK heap object, not the large shared
configuration.

The later MMAP pass resolves the pointer's origin. The helper has already
filled `global + 0x140` using porting ID 13 (`E_MMAP_ID_VDPLAYER_DATA`): its
physical address is at `+0x140` and `MsOS_PA2KSEG1(physical)` is at `+0x144`.
The route stores that CPU alias at `+0x100` before constructing fields through
it. The constructor writes at least the following shared-configuration fields:

| Target write | Direct observation | What it proves | What it does not prove |
|---|---|---|---|
| `[VDPLAYER_DATA + 0xff4]`, `[VDPLAYER_DATA + 0xff8]` | Values are copied from global offsets `+0x6b8` and `+0x6c0`. | MMSDK propagates pre-existing resource information into the static reservation. | Field types, ownership, or CMA/MMA backing. |
| `[VDPLAYER_DATA + 0xffc] = 0x5a5aa5a5` | Literal store at `0x450cef8c`. | The marker is shared with the VDP validator's marker-present format. | That the caller may use the reservation. |
| `[VDPLAYER_DATA + 0] = 0x00030e1f` | Literal store at `0x450cef98`. | This construction branch labels the observed configuration revision. | The complete schema or lock/cache contract. |

The initial exact `0x00030e20` comparison is followed by a bounded legacy
range that includes `0x00030e1f`. The one-unit difference therefore does not
prove rejection. MMSDK is a content producer for the stock VDPLAYER_DATA
reservation, but neither this fact nor the address correspondence supplies an
application-owned allocation, the class-`0x15` command-`1` physical-address
emitter, cache synchronization, exclusion, or teardown contract.

## 3. Exact handoff into the VDP record

The receiving side in \`libvdplayer.so\` is now partially resolved:

1. \`FUN_43568320\` reads VMBX class \`0x15\`. For its message type \`1\`, it
   reconstructs a 32-bit value from the received bytes and passes it to
   \`FUN_4356ebcc\`.
2. \`FUN_4356ebcc\` immediately passes that value to \`MsOS_PA2KSEG1\`; the value
   is therefore consumed as a physical address. It has a fast marker-present
   check for header \`0x00030e20\` at byte offset \`+0\` and marker
   \`0x5a5aa5a5\` at word index \`0x3ff\` (byte offset \`+0xffc\`), followed by
   a bounded fallback accepting the observed \`0x00030e1f\` revision.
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
MMAP VDPLAYER_DATA physical address + CPU KSEG1 alias
                                  | (private physical-address emitter unknown)
                                  v
VDP class 0x15, command 1 -> PA2KSEG1 -> validated VDP configuration
  -> internal VDP record -> decoder context +0x324 -> VDEC setup
\`\`\`

The following are deliberately **not** inferred: that an application may use
the VDPLAYER_DATA reservation; the complete \`0x30e20\` layout; the VMBX
header, routing, or authorization fields; whether its storage is CMA, a boot
reservation, or another framework object; CPU/VPU cache operations; and the
reference-counted destroy path. Any of those gaps is sufficient to prohibit
reproducing the transaction.

## 4. \`MApp_MediaCodec\` is process infrastructure, not stream construction

The target exports \`MApp_MediaCodec_Initialize\` and
\`MApp_MediaCodec_Destroy\` from \`libvdplayer.so\`. Static reconstruction shows
that the initializer has no media-resource argument: it calls VMBX init with
observed arguments \`(2, 0, 2000)\`, creates a global worker with a 1-MiB
stack, and waits for its start state. The destroy routine signals and joins
that worker before VMBX deinitialization. \`libmmsdk.so\` has an explicit
dynamic dependency on \`libvdplayer.so\`; its VMBX imports resolve to this
provider rather than to an independent MMSDK implementation. MMSDK calls this
pair as part of its broader media lifecycle and performs cleanup when
initialization fails.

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
| Global setup | VDP accepts a validated `0x30e20` configuration after a private class-`0x15` transaction; its association with the MMSDK candidate is not demonstrated | `OMX_Init` enters `MS_OSAL_MmapInit`; no VMBX import is present | manually initialised libraries or performed an ABI-only audit | neither prototype supplied a constructor-owned resource chain |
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

## 7.1 Reconstructed lifecycle state machine and decision gate (Dec. 8)

The following is a state machine for the stock path, not an implementation
recipe. “Confirmed” means direct target log or disassembly evidence;
“hypothesis” identifies a plausible connection that remains unproved; and
“unknown” is deliberately not filled with a guessed ABI.

| State | Transition / required artifact | Evidence status | Independent-session and HDMI3 consequence |
|---|---|---|---|
| 1. Process initialization | MMSDK global initialization, then VDP VMBX worker initialization | **Confirmed** as stock global infrastructure | It shares process-global VMBX lifecycle; no private session lease is returned. |
| 2. Media-item creation | MSrv constructs private temporaries; MMSDK allocates a 0x190-byte item object | **Confirmed** | Outer `MediaInstance` registration and caller authorization remain private. |
| 3. Resource reservation | Static MMAP metadata is consulted; a large candidate configuration adopts a pointer already in a global object | **Confirmed** for consultation/adoption; **unknown** for reservation/allocation owner | No application-owned control, ES, FB, or VPU reservation is shown. |
| 4. VDP/VDEC initialization | VDP receives a class-`0x15` command-`1` 32-bit physical input, validates its configuration, and installs an internal record | **Confirmed** for the receiver; **unknown** for sender, backing, and exact MMSDK linkage | The global HVD/MVD/VPU initialization and coexistence protocol are not recoverable from this boundary. |
| 5. H.264 submission | Constructor-specific input methods eventually feed stock decoder storage | **Confirmed** only as private MMSDK/OMX entry families; payload ownership and cache handoff are **unknown** | Do not submit ES from an application. |
| 6. Frame-ready notification | Stock logs show first-frame-ready and the display/frame path exists | **Confirmed** for stock events | No external frame callback or application-visible descriptor is demonstrated. |
| 7. Frame acquisition | `GetNextDispFrame` returns stock queue index/private token pairs | **Confirmed** from trace | It is not a CPU mapping, GLES import, or ownership transfer. |
| 8. Mapping and synchronization | Stock DSOs contain PA/KSEG, MPool, and cache helpers | **Confirmed** that helpers exist; **unknown** for this configuration and output-frame sequence | No arbitrary PA conversion, mapping, or cache operation is allowed. |
| 9. Frame release | Each retained stock acquisition is later matched by the same queue/token pair in `ReleaseFrame` | **Confirmed** for stock trace | Exact token return is required, but no client transfer/release point is known. |
| 10. Flush and stop | Stock APIs and cleanup paths exist | **Confirmed** only as private/global paths | A stop or last-task transition can alter shared VPU state; not a harmless rollback. |
| 11. Delete/finalize | MSrv/MMSDK delete and global VDP worker destruction paths exist | **Confirmed** as separate stock calls; ordering against every VDEC allocation is **unknown** | No independent destruction contract; concurrent TVOS/HDMI3 safety is not demonstrated. |

The state machine has two hard, independent gates before any future active
test: a demonstrably private physical-memory/control-resource provider with
complete cache and release rules, and a coexistence contract proving that
global VDEC/HVD/MVD/VPU teardown cannot disturb TVOS while HDMI3 is active.
Neither gate is currently met. The existing application-owned I420-to-GLES
renderer remains the only approved output path.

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
  -> MMSDK_CreateMediaItem (media type 2 construction route)
       -> MMAP metadata + 0x190 item object + related configuration candidate
       -> [unknown sender/PA producer/ownership transition]
VDP class 0x15, command 1
  -> validates a 0x30e20 configuration
  -> installs its internal record and enters VDEC
Stock lifecycle also contains Play / Stop / DeleteMediaItem
  -> MApp_MediaCodec_Destroy / MMSDK_Finalize
```

The diagram intentionally does not draw an arrow from the MMSDK candidate to
the VDP input: marker similarity alone is insufficient, and the recovered
header words differ by one. No export was found that returns a client-owned VDEC stream lease, frame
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
| `MMSDK_DequeueVideoInputBuffer` / `MMSDK_CancelVideoInputBuffer` | Both reject slot 0 and slots above 9, reject null required pointers, verify that the slot's registered item is the current item, then call distinct private-item virtual methods (vtable offsets `+0x68` and `+0x6c`). | Input descriptor layout, token ownership, valid state, cache operation, and whether arbitrary Annex-B input is accepted. |
| `MMSDK_ES_PushPayload` / `MMSDK_ES_PushPayload64` | Both apply the same 1--9 slot and current-item checks before private dispatch. The 32-bit form's debug path reads four 32-bit fields at offsets 0, 4, 8, and 12 of its non-null payload pointer; the 64-bit form has a different opaque envelope. | Payload layout/semantics, timestamp units, ownership until consume/cancel, and VDEC stream association. |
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

### 9.1 Compressed-input exports: recovered calling boundary, not a usable ABI

Target ARM disassembly narrows the four exports without inventing parameter
types. `MMSDK_ES_PushPayload` receives a slot in `r0` and one required pointer
in `r1`; `MMSDK_ES_PushPayload64` has the same two-register entry boundary.
`MMSDK_DequeueVideoInputBuffer` uses `r0`, `r1`, and `r2`, while
`MMSDK_CancelVideoInputBuffer` uses `r0` and `r1`. The first register is
zero-extended and only values 1 through 9 are admitted. Each wrapper checks
that the slot has an object and that it is the active MMSDK item before it
reaches the private implementation. These facts are target proof only of
dispatch eligibility; they do not assign a type or an ownership rule to the
pointer registers.

The two queue/cancel wrappers resolve a private item and invoke separate
virtual callbacks. The queue callback receives the two caller-supplied
pointer/register values after object resolution; the cancel callback receives
its one pointer/register value. Neither wrapper dereferences the client
descriptor itself, so its size, fields, allocation domain, cache handoff, and
the exact meaning of a success return cannot be recovered here. The PushPayload
debug branch confirms that its payload points to at least four readable
32-bit fields in that diagnostic path, but logging is not a stable ABI.

This establishes a strict owner-mediated gateway rather than a standalone ES
submission interface. In particular, a valid numeric slot is insufficient:
the slot must already be registered to the framework's current private item.
No target evidence connects an outside process to that registration, proves a
client-created item is authorized, or proves a submitted payload is owned only
until a documented completion/cancel event. These exports remain static
research subjects and are not integrated into `tools/pip`.

### 9.2 The stock service facade adds a lifecycle boundary (Dec. 8)

Further target-only disassembly identifies `libmsrv_mmplayer.so` as the local
direct caller of the complete MMSDK lifecycle and compressed-input entry
points. Its `MSrv_MM_PlayerInterface` facade is not a thin exported alias.
`MM_Initialize` serializes and reference-counts process-wide initialization,
calls `MMSDK_Initialize`, configures its debug level, and rolls back through
`MMSDK_Finalize` if initialization fails. `MM_Finalize` decrements the same
global lifetime and only reaches `MMSDK_Finalize` at the terminal count; it
can clear the facade's `MediaInstance` registry. It is consequently not a
client-scoped cleanup primitive.

`MM_CreateMediaItem` builds a large private temporary configuration before
calling `MMSDK_CreateMediaItem`, then attempts to record the output item
through `MediaInstance::InitItem` before returning its status. The observed
wrapper copies 176 bytes from its opaque `ST_MEDIA_INFO` argument, but that
copy does not establish a public structure layout. `MM_DeleteMediaItem` first
resolves the same item registry, calls `MMSDK_DeleteMediaItem`, and invokes
`MediaInstance::DeinitItem` on its observed nonzero-return branch. This proves
an additional owner and rollback layer above MMSDK; it does not authorize an
outside process to manufacture an item.

The two layers also expose a concrete but deliberately bounded wire boundary.
The facade constructs four arguments for `MMSDK_CreateMediaItem`: a first
temporary object whose first 64 bytes are copied by MMSDK, a second temporary
table containing 16 records of 24 bytes, a constant maximum index of 15, and
an output-item pointer. MMSDK scans that table, copies the first 64-byte
object locally, and dispatches on fields in it before its private media-create
implementation. The facade independently allocates exactly ten 40-byte
`MediaInstance` records. Each record contains an opaque item pointer, a media
type word, a 24-byte I/O-ack area, and a one-byte I/O return state. These sizes
and counts are disassembly observations, not externally usable definitions or
decoder-capacity evidence. In particular, ten bookkeeping slots do not prove
ten VDEC instances.

The facade also establishes the purpose of the similarly named input calls.
`MM_DequeueInputBuffer` requires a registered item and a non-null caller
pointer before forwarding to `MMSDK_DequeueVideoInputBuffer`.
`MM_ReleaseInputBuffer` validates the item and buffer, but forwards to
`MMSDK_CancelVideoInputBuffer`, not a display-frame release. The wrapper is
therefore evidence for an owner-mediated compressed-input buffer lifecycle,
not an output image API. Its callback handler resolves the item and maps many
MMSDK callback kinds into the private `MSrv` event stream; I/O acknowledge
state is stored in `MediaInstance` until it is consumed. The callback payload
types, completion rule, and external authorization remain unknown.

This client is the strongest current path for reconstructing the constructor
contract offline, but it does not change the hardware-test decision: creating
an item, calling MMSDK, or using the input-buffer calls would enter global
stock infrastructure without a demonstrated private allocation or teardown
contract.

## 10. Resource provider, control memory, and submission verdict (Dec. 7)

The successful non-secure trace identifies *which ranges were consumed*, not
an application-visible provider. The following table deliberately separates
these facts.

| Region / state | Evidence | Owner/allocation conclusion | Return/lifetime conclusion |
|---|---|---|---|
| FB | `[T]` all sessions use `0x09c00000/0x0ac00000`; `[D]` VDP converts a framework record's frame VA/size into the init record. | The provider remains upstream of VDP. Reuse after serial exits is consistent with a static reservation, not a per-client lease. | `[T]` A frees NDEC blocks during exit; no caller-visible FB return API is recovered. |
| ES | `[T]` A uses 16 MiB and B/C 8 MiB at the same base; B/C also report a 0xf000 driver-process subrange at that base. `[D]` OMX writes only into VDEC-provided ES storage before queue/fire. | No independent ES allocator or zero-copy user-buffer import is demonstrated. The physical numbers are historical stock data, never application parameters. | `[U]` the log contains no input-ring write/read, full, EOF, or flush event. |
| VPU firmware/work area | `[T]` all sessions use `0x087c0000/0x00300000`; A logs the adjacent PB range. `[D]` VDP gets code VA/size from its private resource record. | The framework supplies a pre-existing resource record; neither VDP nor NDEC is the demonstrated allocator. | `[D]` last-task VPU teardown is global, so a private client lifetime is unproved. |
| HVD/VPU control memory | `[D]` HVD/VPU use named global contexts and a task-associated shared-control address; `[T]` B/C complete normal task creation without the secure flag. | No log or static path identifies a non-secure application-owned control-memory provider. It must not be fabricated from the VPU range. | The firmware-produced ES Reader transition and control-cache protocol remain unrecovered. |

For session A, the logged VPU, PB, ES, and FB intervals do not overlap; VPU
ends where PB begins, while the 16-MiB ES interval ends exactly where FB
begins. This is a useful description of the constructor layout, not a
permission to recreate it. The logs do not establish how the framework avoids
overlap across processes, and B/C serial reuse does not establish a
multi-client allocator.

The constructor's static pre-init evidence is similarly bounded. VDP first
obtains a stream, conditionally applies system control `0x2202`, uses private
wrappers that may issue legacy `0x2318`/`0x2319`, applies stream control 20,
then prepares the 0x8d init record. OMX independently demonstrates a larger
legacy preset set and its translation. `dm_stock2.txt` logs none of those
calls, so it cannot identify a minimum non-secure preset sequence. The preset
tables in `tools/pip/VDEC_CONTRACT.md` are a reference for static analysis,
not an executable recipe.

The exact output relation is stronger than the input relation: target OMX
retains the two VDEC token words and `MsVdecFree` restores them immediately
before `ReleaseFrame`; the target log shows the same queue-index/private-data
pairs returning. This still does not expose a frame copy. The CPU-copy branch
needs a valid owner, CPU mapping, cache direction, output-buffer selector, and
callback/requeue timing, none of which is supplied by the trace. There is no
legitimate I420-export interface recovered for an external client.

## 11. Standard Linux interface audit (Dec. 7)

No standard hardware-decode interface is established for this target. The
retained target kernel symbol list has no `v4l2`, `video_device`,
`v4l2_m2m`, `vb2`, or media-controller symbol, and the previously inspected
`/dev/video0` node is static with no registered driver
(`analysis/video_decoding/HDMI3_RE.md`). The target's exact Kconfig is not
retained, so this is not a claim about a hidden build option.

The closest public reference is Amazon's Linux-4.9 M7322 Supernova Utopia2K
configuration at commit
[`d0011b595354dbb8da1671b61d880a683a4d8873`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/blob/d0011b595354dbb8da1671b61d880a683a4d8873/kernel/mstar/t31/4.9/.config_m7322_SMP_arm_supernova_emmc_nand_utopia2k).
Its GPL-2.0 Linux tree sets `CONFIG_MEDIA_SUPPORT` off. It is a close
same-family reference, not proof of the CHiQ configuration; nevertheless it
matches the target's lack of a recovered V4L2/media UAPI. No V4L2 M2M, V4L2
Request API, Media Controller, or FFmpeg hardware-device route can therefore
be proposed.

The installed GStreamer 0.10 stack does not change that result. Its former
MDMP/sink experiments are already disproved as a continuous VPU-frame export
in `DEADEND-MISTAKE.md`, and no MStar V4L2 or FFmpeg hardware-acceleration
plugin was found in the local corpus. OpenMAX remains a global VDEC client,
not a standard Linux isolation layer.

### Current hardware-test decision

No legitimate independent session has been recovered. `MMSDK_*` offers the
only plausible constructor-facing lifecycle and compressed-input names, but
the required client authorization, parameter ABI, resource lease, isolated
teardown, and owned-frame export are all missing. The next concrete work is
offline typing of the MMSDK input functions and their caller/return paths;
even a typed input API is insufficient unless it also leads to an owned output
and release contract. There is no safe first-frame VDEC procedure to submit
for approval yet.

## 12. Reproducible offline evidence commands (Dec. 8)

The following commands inspect only the locally retained, ignored target
libraries. They do not execute a target binary, contact the TV, open a device,
or create a media item. Addresses are load addresses from the exact copies
identified by the SHA-256 values in the local research journal.

```sh
arm-linux-gnueabihf-objdump -s \
  --start-address=0x4361b4e8 --stop-address=0x4361b560 \
  analysis/video_decoding/mmplayer/libvdplayer.so

arm-linux-gnueabihf-objdump -d \
  --start-address=0x43564a24 --stop-address=0x43564b10 \
  analysis/video_decoding/mmplayer/libvdplayer.so

arm-linux-gnueabihf-objdump -d \
  --start-address=0x43568320 --stop-address=0x43568750 \
  analysis/video_decoding/mmplayer/libvdplayer.so

arm-linux-gnueabihf-objdump -d \
  --start-address=0x450cedc4 --stop-address=0x450cf000 \
  analysis/video_decoding/mmplayer/libmmsdk.so

readelf -d analysis/video_decoding/mmplayer/libvdplayer.so
readelf -Ws analysis/video_decoding/mmplayer/libvdplayer.so | grep MDrv_VMBX
```

The expected observations are the five class-name strings, the worker's five
registrations, the class-`0x15` command dispatch, MMSDK's pre-existing
`+0x144` pointer adoption, and the marker/header stores. A change in the
binary hash or any of these observations invalidates the address-specific
conclusions and requires a fresh static analysis; it must not be “repaired” by
an active VMBX experiment.
