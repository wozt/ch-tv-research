# MStar OpenMAX IL Core: Static Headless-Decode Assessment

## Scope and safety decision

This report records offline static analysis completed on December 6, 2026.
It concerns the stock MStar OpenMAX core and Stagefright vendor plugin kept in
ignored local analysis inputs. No target library was loaded, no OMX API was
called, and no TV, VDEC, CMA, VMBX, XC, physical mapping, or callback action
was performed.

**Decision: do not run the stock OMX core on the TV.** It is not a headless,
application-private decoder wrapper. Its initialisation enters the target MMap
and global VDEC layers, and its normal close path reaches
`MApi_VDEC_EX_Exit`. An OMX component created in the stock service could thus
reserve, initialise, or tear down global VDEC state shared with TVOS.

The only executable artefact added by this investigation is the entirely
offline `tools/omxprobe` lifecycle model. It does not contain target headers,
does not load a target DSO, and rejects every mode other than `--self-test`.

## 1. Corpus, provenance, and build identity

| Item | Offline evidence | Result |
|---|---|---|
| OMX core | `analysis/oad_deploy/mslib/libOMX.MStar.so` | 32-bit ARM EABI5 shared object, stripped |
| Stock origin | read-only listing of preserved `MSLIB.bin` | `libOMX.MStar.so`, stored size 855,824 bytes |
| Hash | local mirror and streamed MSLIB member | both SHA-256 `ab58adf6f2dcb2013c31bffbc921e5b13707b9a814c19f20f73977374c40e675` |
| Embedded build metadata | `.mmodule_version` and `.mmodule_omx_version` | `LIBCODE:OMX_`; `LIBVER:01.01`; build hash `a1ad0e57`; build date `2020061216`; tag `MMDK-01.125.22b856f`; version `20200612`; sub-version `163326` |
| Stagefright plugin | `analysis/oad_deploy/mslib/libstagefrighthw.so` | separate ARM vendor plugin, stock-MSLIB hash matched in `STAGEFRIGHT_OMX.md` |

The core declares `DT_NEEDED` for `libvsyncbridge.so`, `librt.so.1`,
`libpthread.so.0`, `libc.so.6`, `libm.so.6`, `libiniparser.so`,
`libtee_mm.so`, `libteec.so`, `libmmutils_log.so`, and `libgcc_s.so.1`. It has
no `RPATH` or `RUNPATH`. It does not declare a VDEC DSO in `DT_NEEDED`, but
has unresolved direct VDEC/MMap/MsOS imports. Dynamic linker scope in the
stock process must provide those functions; loading it in a new application
cannot be assumed to provide either their symbols or a safe independent state.

The core exports both standard `OMX_*` symbols and MStar-prefixed wrappers:
`OMX_Init`, `OMX_Deinit`, `OMX_ComponentNameEnum`, `OMX_GetHandle`,
`OMX_FreeHandle`, `OMX_GetRolesOfComponent`, `OMX_GetComponentsOfRole`, and
the corresponding `MS_OMX_*` entries. The MStar wrappers resolved by the
plugin are not proof that the standard and MStar contracts can be mixed with a
different core version.

## 2. Component registry and factory model

`FUN_44c3aa8c` returns **42** and `FUN_44c3aaa8(index)` addresses a registry
entry with a stride of `0x588`. The name begins at the entry base, an optional
DSO path is consulted at `+0x80`, and a factory pointer is fetched by
`FUN_44c3ab24`. The path helper (`FUN_44c3ab00`) returns zero for the recovered
entries. `MS_OMX_ComponentLoad` therefore invokes an in-core factory instead
of opening a per-codec DSO. It allocates a `0x58` component object, invokes the
factory, and validates the component function table before returning it.

`OMX_GetHandle` requires a core initialisation, output-handle pointer,
component name, and callback table. It scans this registry, constructs a
`0x18c` loaded-component wrapper, calls the in-core factory, installs
`SetCallbacks`, and adds the wrapper to the global loaded list. This is a
normal IL callback model, but it is not resource isolation.

The 42 registered entries are statically accounted for by the built-in
initializers below. This is a static registry reconstruction, **not** a call
to `OMX_ComponentNameEnum` on the TV.

| Family | Component names |
|---|---|
| AVC / HEVC | `OMX.MS.AVC.Decoder`, `OMX.MS.AVC.Decoder.secure`, `OMX.MS.MVC.Decoder`, `OMX.MS.HEVC.Decoder`, `OMX.MS.HEVC.Decoder.secure`, `OMX.MS.HEVCDV.Decoder` |
| MPEG and legacy video | `OMX.MS.MPEG1.Decoder`, `OMX.MS.MPEG2.Decoder`, `OMX.MS.M4V.Decoder`, `OMX.MS.H263.Decoder`, `OMX.MS.DIVX311.Decoder`, `OMX.MS.DIVX412.Decoder`, `OMX.MS.FLV.Decoder` |
| Other video | `OMX.MS.RV.Decoder`, `OMX.MS.VC1.Decoder`, `OMX.MS.WMV3.Decoder`, `OMX.MS.VP8.Decoder`, `OMX.MS.VP9.Decoder`, `OMX.MS.VP9.Decoder.secure`, `OMX.MS.AV1.Decoder`, `OMX.MS.AV1.Decoder.secure`, `OMX.MS.AVS.Decoder`, `OMX.MS.AVS2.Decoder`, `OMX.MS.MJPG.Decoder` |
| Audio decoders | `OMX.MS.AAC.Decoder`, `OMX.MS.AC3.Decoder`, `OMX.MS.AC4.Decoder`, `OMX.MS.ADPCM.Decoder`, `OMX.MS.AMR.Decoder`, `OMX.MS.DTS.Decoder`, `OMX.MS.DRA.Decoder`, `OMX.MS.FLAC.Decoder`, `OMX.MS.LPCM.Decoder`, `OMX.MS.MPEGH.Decoder`, `OMX.MS.MP3.Decoder`, `OMX.MS.OPUS.Decoder`, `OMX.MS.Passthrough.Decoder`, `OMX.MS.RA.Decoder`, `OMX.MS.VORBIS.Decoder`, `OMX.MS.WMA.Decoder` |
| Remaining entries | `OMX.MS.ARENDERER`, `OMX.MS.FAKE.Decoder` |

Recovered role strings include `video_decoder.avc`, `video_decoder.mvc`,
`video_decoder.hevc`, `video_decoder.hevcdv`, `video_decoder.mpeg1`,
`video_decoder.mpeg2`, `video_decoder.mpeg4`, `video_decoder.h263`,
`video_decoder.divx311`, `video_decoder.divx412`, `video_decoder.flv`,
`video_decoder.rv`, `video_decoder.vc1`, `video_decoder.wmv3`,
`video_decoder.vp8`, `video_decoder.vp9`, `video_decoder.av1`,
`video_decoder.avs`, `video_decoder.avs2`, and `video_decoder.mjpg`.
Recovered MIME strings include `video/avc`, `video/hevc`, and the matching
family formats. String presence alone does not establish a component's runtime
availability on the product; the table/factory analysis is the evidence for
the 42 entries above.

## 3. Stagefright plugin bridge

`android_mct::MSOMXPlugin` in `libstagefrighthw.so` is a narrow dynamic
bridge, not a decoder. Its constructor calls:

```text
dlopen("libOMX.MStar.so", RTLD_NOW)
dlsym("MS_OMX_Init")
dlsym("MS_OMX_DeInit")
dlsym("MS_OMX_ComponentNameEnum")
dlsym("MS_OMX_GetHandle")
dlsym("MS_OMX_FreeHandle")
dlsym("MS_OMX_GetRolesOfComponent")
MS_OMX_Init()
```

It stores the function pointers in the plugin object. Its instance creation
forwards name, callbacks, application data, and output component pointer to
`MS_OMX_GetHandle`; instance destruction forwards to `MS_OMX_FreeHandle`.
The destructor calls `MS_OMX_DeInit` before `dlclose`. Its role method follows
the conventional two-pass role-count/allocation query.

This exact pattern agrees with the public Android vendor-plugin interface: an
`OMXPluginBase` supplies component construction, destruction, enumeration,
and role lookup, and `OMXMaster` forwards a selected component to that plugin.
It establishes the ABI ancestry only, not a compatible target implementation.

* [AOSP OMXPluginBase interface](https://android.googlesource.com/platform/frameworks/native/+/42805fd05078ba2b884224810cd43b5d642238c2/include/media/hardware/OMXPluginBase.h)
* [AOSP OMXMaster plugin dispatch](https://android.googlesource.com/platform/frameworks/av/+/e14c028ff7e1166d35768e3be4ee6cd14c5ff8fa/media/libstagefright/omx/OMXMaster.cpp)
* [Comparable open vendor bridge with the same core-function pattern](https://android.googlesource.com/device/samsung/crespo/+/refs/heads/ics-plus-aosp/libstagefrighthw/SEC_OMX_Plugin.cpp)

## 4. H.264 component and standard IL buffer boundary

`MS_OMX_H264Dec_ComponentInit` at `0x44c6b63c` accepts the normal and secure
AVC names, calls the generic video-decoder initializer, creates two `0x6c`
port records, assigns port indexes 0 and 1, and installs the generic component
methods. Its observed initial geometry fields are `0xb0` by `0x90`; its input
side carries an observed `0x180000` default storage value, while the other
port carries `0x9480`. Those offsets have not been independently typed as a
portable `OMX_PARAM_PORTDEFINITIONTYPE`, so this report deliberately does not
label them as width, buffer size, or buffer count.

`MS_OMX_FillThisBuffer` at `0x44c59edc` checks the component's state and
validates a client `OMX_BUFFERHEADERTYPE` on **port 1**. It finds a registered
buffer entry, enqueues a 12-byte work item with opcode `0x7f000003`, buffer
index, and header pointer, and posts the worker semaphore. This proves an
asynchronous output-client queue. It does not prove that `pBuffer` receives
CPU-addressable I420 planes.

The standard header defines `pBuffer`, `nAllocLen`, and `nFilledLen`, plus
`EmptyBufferDone` and `FillBufferDone`; the target follows the callback/queue
shape but may add target-private port parameters and extensions. The stock
binary additionally has strings for `OMX.MS.index.ThumbnailMode`,
`OMX.MS.index.describeColorAspects`, and
`OMX.MS.index.describeHDRStaticInfo`. Their parameter layouts are not yet
recovered.

* [OpenMAX IL core/header definitions in AOSP](https://android.googlesource.com/platform/frameworks/native/+/jb-dev/include/media/openmax/OMX_Core.h)

## 5. What the component actually does with VDEC

### Secure versus ordinary AVC: target evidence and limit

The component registry contains both `OMX.MS.AVC.Decoder` and
`OMX.MS.AVC.Decoder.secure`, but target static analysis currently proves only
that both names enter the same in-core AVC factory and global VDEC lifecycle.
It has not recovered a separate firmware image, allocator, TEEC session,
output-plane policy, or CPU-frame ABI for the `.secure` name.

Retained stock VDEC logs provide stronger evidence about ordinary playback
than component-name inference: successful H.264 task creation and repeated
frame acquire/release records report `bSecureModeEnable = 0`. Product boot
logs also say `TEE_ENABLE disable` when declining `VDEC_SHARE_MEM`. Therefore
OP-TEE is not demonstrated as mandatory for ordinary stock H.264 playback on
this target. It remains available as an opt-in VPU-control branch, distinct
from DRM service activity elsewhere in the product.

This distinction does not make `OMX.MS.AVC.Decoder` safe to load in an
application. Its ordinary path still reserves global VDEC streams, consumes
static MMap records, and exits through global VDEC cleanup. The target has no
recovered public ownership boundary that would let a second client obtain,
map, copy, and release non-protected frames without affecting TVOS. Treat the
normal component as an observed constructor client, not as a reusable API.

### Architecture decision after the non-secure finding

| Candidate | What the evidence establishes | Decision |
|---|---|---|
| Direct non-secure VDEC | It is a real stock path, but it shares static MMap ranges, VPU state, NDEC/resource records, and global final teardown. | Reject for a concurrent independent instance. |
| Constructor secure VDEC | The target has an OP-TEE-controlled VPU branch, but no client-owned secure lease, buffer export, or teardown contract is recovered. | Reject; do not infer a TEE protocol. |
| Stock OMX normal AVC | The normal component is an existing caller, yet enters the same global VDEC core and cleanup. | Reject as an isolation mechanism. |
| MMSDK/VDPlayer route | Recovered resource records and ownership remain constructor-private; no external lease API is demonstrated. | Reject unless a documented, application-owned session is recovered. |
| Software decode plus the existing application-owned GLES upload | It avoids VDEC/TEE/global media ownership. Its target performance is unmeasured in this investigation. | Only safe functional fallback; benchmark separately before selecting it. |

The next permitted work is passive reconstruction of the constructor's
resource ownership and lifetime, or an offline software-decoder benchmark.
Neither conclusion authorizes loading OMX, opening a VDEC stream, calling
OP-TEE, or reusing any TVOS allocation on the target.

### Target MMA tag handling is a disabled compatibility branch

Static cross-references of the target OMX core recover two distinct uses of
the target MMA names. The `vdec_es` string belongs to an IOMMU ES helper, but
its first effective condition is the core's
`Wrapper_MsVdec_QueryIsSupportIOMMU`, which is a constant-false function in
this target build. The disabled branch would MPool-map an existing ES address;
it neither allocates MMA memory nor imports a dma-buf. The helper has no
direct static caller. Its paired close-time release helper is also stopped by
the same false gate.

The `vdec_fb` string instead occurs in the CPU conversion/detiling paths.
Those paths MPool-map existing decoder luma/chroma plane addresses, copy or
detile them into OMX output storage, and unmap the CPU alias. The target MPool
implementation maps a PA/MIU range through `/dev/miomap`; it has no tag,
dma-buf, IOVA, or TEE parameter. A tag occurrence therefore does not establish
that the OMX component owns an MMA allocation or that its VDEC addresses use
IOMMU translation.

This target-specific result supersedes the earlier possibility that OMX could
be a sanctioned IOMMU/VDEC bridge. It remains unsafe to call OMX: it enters
global VDEC state, and the disabled helper cannot be used to fabricate an
independent allocation path. The full address-domain evidence is maintained in
`tools/pip/VDEC_CONTRACT.md`.

The central static result is that this OMX core calls target VDEC directly;
it does not encapsulate a self-contained allocation contract.

| Core path | Exact observed operation | Safety implication |
|---|---|---|
| `OMX_Init` (`0x44c3ab84`) | calls `MS_OSAL_MmapInit`, then initialises core mutex/refcount/INI state | even core initialisation is not a harmless enumeration call |
| `MsVdecOpenInteral` (`0x44c412c0`) | checks MMap information and calls `MApi_VDEC_EX_GetFreeStream` | acquiring a component reserves global VDEC stream state |
| Open retry | on an initial failure, obtains controls, executes a private cleanup, calls `MApi_VDEC_EX_Exit`, then retries `GetFreeStream` | an exploratory open can reach global teardown |
| `MsVdecInit` (`0x44c43cbc`) | creates an `0x8d` init record, applies legacy EX presets including `0x230f`, `0x230b`, `0x230d`, `0x230c`, `0x230a`, and conditionally programs legacy `0x2319` from MMap IDs; then calls `MApi_VDEC_EX_Init` and `Play` | the target wrapper translates legacy `0x2319` to V2 `0x231a` (`SET_BUFFER_INFO`); MMap and global VDEC configuration are preconditions, not optional integration details |
| `MsVdecDecode` (`0x44c52618`) | normally copies compressed input into VDEC-owned ES storage, pushes the decode queue, and fires decode; another branch obtains a physical address from an application buffer | ordinary arbitrary user memory is not demonstrated as a valid zero-copy input buffer |
| `MsVdecGet` (`0x44c4b01c`) | calls `MApi_VDEC_EX_GetNextDispFrame` and copies a target display descriptor into a private `0x278` record; fields include frame addresses, dimensions, and format/metadata | this is an internal frame descriptor, not a demonstrated application YUV mapping |
| `MsVdecClose` (`0x44c4a364`) | calls `MApi_VDEC_EX_Exit`, frees private state, and can invoke OP-TEE/SVP cleanup branches | `OMX_FreeHandle` is not safe to test beside TVOS without isolation proof |

The core imports `MApi_VDEC_EX_GetESBuff`, `GetESWritePtr`, `GetESReadPtr`,
`EnableESBuffMalloc`, `PushDecQ`, `FireDecCmd`, `GetNextDispFrame`,
`ReleaseFrame`, `Flush`, `Init`, `Exit`, `PT_MMAP_Initialize`,
`PT_MMAP_GetBuffer`, `MsOS_MPool_Mapping`, `MsOS_MPool_UnMapping`,
`MsOS_PA2KSEG0`, `MsOS_PA2KSEG1`, `MsOS_VA2PA`, `MsOS_Dcache_Flush`, and
`MsOS_FlushMemory`. It also imports secure/XC functions. This establishes that
cache and address conversion are part of the stock contract, but static
analysis has not recovered an independent client-side cache sequence or a safe
CPU mapping for the output descriptor.

## 5.1 Recovered preset and MMap contract

The legacy API arguments in `MsVdecInit` are translated by
`utpa2k.ko:FUN_0030a990` before reaching the direct V2 dispatcher. This
resolves a prior documentation error: legacy `0x2319` is
`SET_BUFFER_INFO`, mapped to V2 `0x231a`; it is not V2 `CAL_FRAMERATE`.
The direct V2 values `0x2318` and `0x2319` remain `PRESET_STC` and
`CAL_FRAMERATE`, respectively. The other observed legacy-to-V2 translations
are `0x230b -> 0x230c` (MFCodec), `0x230c -> 0x230d` (VDEC feature),
`0x230d -> 0x230e` (dynamic CMA), and `0x230f -> 0x2310` (display path).

For `SET_BUFFER_INFO`, OMX passes 16-byte records containing a type, base,
size, and zero configuration word. They originate in `MS_OSAL_MmapGetInfo`
for IDs `0x17`, `0x18`, `0x13`, `0x20`, `0x14`, and `0x24`; observed type
values are `0x101`, `0x102`, `1`, `3`, `2`, and `0x201`.

The target `libMMAPInfo.so` and target `config/mmap.ini` resolve those
numbers exactly. `MMAPFileParser` appends the base name of every non-zero
`*_ADR` definition to the ID table in parse order; `StrToMMAPID` returns that
zero-based position. This is a runtime table, not the incompatible short enum
in the public T31 SBoot header. The observed pairings are:

| MMap ID | Buffer-info type | Target config entry | Static configuration |
|---:|---:|---|---|
| `0x17` | `0x101` | `E_MMAP_ID_VDPLAYER_DATA` | MIU0, uncached, 4 KiB aligned, `0x00600000` bytes, `CMA_HID 0` |
| `0x18` | `0x102` | `E_MMAP_ID_VDPLAYER_BITSTREAM` | MIU0, uncached, 4 KiB aligned, `0x00800000` bytes, `CMA_HID 0` |
| `0x13` | `1` | `E_MMAP_ID_AVPLAYER` | MIU0, uncached, 4 KiB aligned, `0x01940000` bytes, `CMA_HID 0` |
| `0x20` | `3` | `E_MMAP_ID_MAD_COMMON` | MIU0, uncached, zero configured length, `CMA_HID 0` |
| `0x14` | `2` | `E_MMAP_ID_WIDI_STREAM_BUFFER` | MIU0, uncached, 4 KiB aligned, `0x00080000` bytes, `CMA_HID 0` |
| `0x24` | `0x201` | `E_MMAP_ID_VDEC_BITSTREAM` | MIU0, uncached, 1 MiB aligned, `0x01000000` bytes, `CMA_HID 0` |

The target NDEC pre-set switch accepts frame classes `1` (family `FB_MAIN`),
`2` (`FB_SUB`), and `3` (`FB_BW`), plus bitstream classes `0x101`
(`BS_MAIN`) and `0x102` (`BS_SUB`); it registers the init parameter through
base selectors `0` (`FB_BASE`) and `0x100` (`BS_BASE`). These labels come from
a nearby MStar VDEC header, while the target module corroborates the numeric
switches but retains no enum names. `0x201` is not accepted by that NDEC
switch, so it must not be assumed to name a second VDEC bitstream class or a
CMA heap. Its separate OMX/legacy interpretation remains unresolved.
`get_mmap` rejects a zero-size entry, so `MAD_COMMON` cannot be treated as
usable memory without tracing the caller's optional/error handling. Every row
is a boot-time static reservation, not an OMX or application allocation.

This is a static MMap lookup and range registration path. No
`PT_MMAP_GetBuffer` call is observed in `MsVdecInit`, no allocator call is
observed in this path, and no VMBX import is present in the OMX core. The first
two entries nevertheless bind OMX to constructor VDP carve-outs; absence of a
VMBX import is therefore not independence from existing platform state. This
proves neither that the MMap reservations are application-owned nor that OMX
is isolated from the existing global VPU state.

## 5.2 Recovered output and release path

The output worker calls a codec-specific function through context slot
`+0x41c`. For H.264, that function calls `MS_GetNewFrame`, which allocates a
private `0x278` record and fills it through `MsVdecGet`. `MsVdecGet` calls
`MApi_VDEC_EX_GetNextDispFrame`; it retains the two tail token words copied
from the packed VDEC descriptor at offsets `+34` (`private_data`) and `+38`
(`queue_index`) in each `0x60`-byte subrecord, at offsets `+0x58/+0x5c` of
the first subrecord.

`MS_GenerateOutputData` then has two demonstrated output modes:

| Mode selector | Output behaviour | Ownership result |
|---|---|---|
| zero | requires at least `0x278` bytes and copies the private record itself | the client sees opaque metadata, not a CPU YUV image |
| non-zero | requires mode `2` and an output buffer whose length exactly equals the calculated frame size; invokes YUYV-to-YUV420 conversion or `MS_OSAL_DetileYUV420` | a CPU-copy output route exists structurally, but mapping provenance, cache ordering, and the selector's safe use remain untyped |

`MS_OMX_VideoDecodeSetConfig` recognizes the vendor configuration index
`0x7f100000` and stores its first 32-bit value at component offset `+0x2dc`.
Every recovered video-codec worker passes that value to `MS_GetNewFrame` and
`MS_GenerateOutputData`; zero selects the opaque-record branch and non-zero
selects CPU copy. The symbolic extension name and parameter validation for
this raw index are not recovered, so it must not be sent by this project.

The observed CPU branch passes a final format argument of zero to
`MS_OSAL_ConvertYUYVtoYUV420` and `MS_OSAL_DetileYUV420`. Their target
wrappers dispatch zero to `MsVdec_ConvertYUYVtoI420`, `MsVdec_DetileYUV420`,
and `MsVdec_BlankCropAreaI420`; one selects the distinct YV12 functions. The
demonstrated CPU layout is consequently I420: Y, then U, then V. It does not
carry demonstrated colorimetry or range metadata. The linear converter uses
packed `Y0 U Y1 V` pairs and retains chroma from every even luma row.

`tools/pip/vdec_output.c` implements a bounded, CPU-owned linear
YUYV-to-I420 staging primitive and a reference reconstruction of the normal
16x32 tiled layout. Static decompilation proves that each 16x32 luma tile is
32 contiguous 16-byte rows, and that each chroma row stores eight interleaved
U/V pairs; the reference copies luma rows and deinterleaves those pairs to
I420. It validates range sizes and rejects non-16-aligned width/pitch. Offline
coordinate-pattern tests cover a partial-height image plus 640x360, 1280x720,
and 1920x1080. It has no MPool, VDEC, physical-address, or driver call.
The 32x16 and 32x32 variants, source mapping provenance, and cache protocol
remain unsupported; this routine cannot be passed a decoder-owned surface.

The only direct call to `MApi_VDEC_EX_ReleaseFrame` in this core is
`MsVdecFree` (`0x44c4d534`). It locks the stream, iterates the retained frame
count at record `+0xc8`, restores each descriptor's two token words from
`record + index * 0x60 + 0x58/+0x5c`, and invokes `ReleaseFrame`. Codec
cleanup wrappers, including the H.264 path at `0x44c66d4c`, then free the
`0x278` record. H.264 component deinitialisation calls this wrapper for a
pending record at context `+0x338` before `MsVdecClose`.

The normal worker is now also partly typed. It invokes the codec-specific
producer at component slot `+0x41c`, then `FUN_44c62a18` transfers the prepared
output header to `FUN_44c622dc`, which invokes the client output callback
through slot `+0x1d4`. H.264 component initialization installs
`FUN_44c695a4` in the later cleanup slot `+0x448`; that function calls
`MsVdecFree` and then frees the `0x278` record. `MS_DataReset` reaches that
slot only for a non-null internal pending-record field. This proves the normal
callback and H.264 cleanup handlers, but not which client buffer-return or
queue transition populates that pending field for every success, flush, and
error case. The record must therefore stay private to an independently owned
stream until every release path is proven exactly once.

## 5.3 Address conversion and cache evidence

`MsVdecDecode` obtains decoder-provided ES addresses, converts those physical
addresses through `MsVdecPA2VA`/`MsOS_PA2KSEG1`, copies compressed bytes, then
pushes/fires the decoder queue. Its alternate path asks
`MS_OSAL_GetPhyAddrFromMemory` for the caller buffer; this is not a general
user-pointer-to-DMA authorization. The core also imports `MsOS_VA2PA`, MPool
mapping/unmapping, `MsOS_MPool_Dcache_Flush`, and `MsOS_FlushMemory`.

The directly recovered VDEC wrappers are only `MsVdecVA2PA` -> `MsOS_VA2PA`
and `MsVdecPA2VA` -> `MsOS_PA2KSEG1`. The identified MPool D-cache wrapper is
used by internal detile support, but this pass did not establish its direction,
range, or the complete sequence around the CPU-copy mode. Consequently no
cache operation, physical address conversion, or mapping sequence may be
reused by `tools/pip`.

## 6. Headless output verdict

The OMX component has an output port and callback queue, so **a headless
configuration is structurally plausible**. It is not yet demonstrated as a
safe application pipeline:

```text
compressed client bytes -> stock ES buffer / registered physical input
                       -> global VDEC -> private display descriptor
                       -> private OMX worker -> unknown final output/release path
```

Neither a `NativeWindow` nor `OMXVideoRenderer` is required by the recovered
core functions above, but excluding them does not remove VDEC/MMap/global-SHM
coupling. The recovered CPU-copy branch means a CPU output mode is no longer
explicitly excluded; it remains unsafe to use. No evidence establishes any of
these required properties:

1. an independently owned MMap/CMA/resource-record session accepted by VDEC;
2. the exact selector/format semantics for the CPU-copy output buffer;
3. plane strides, offsets, colorimetry, mapping provenance, cache
   invalidate/flush rules, or a
   fence;
4. the callback-to-`ReleaseFrame` token relationship and exact-once lifetime;
5. coexistence of a second component with stock TVOS VDEC contexts.

Accordingly, zero-copy EGL native-buffer import is blocked. A controlled copy
is blocked as well until a valid CPU mapping, byte layout, cache operation,
and post-copy release path are demonstrated. This strengthens, rather than
replaces, the existing independent-VDEC gate in `tools/pip/VDEC_CONTRACT.md`.

## 7. Offline executable model

`tools/omxprobe` models only the lifecycle that is safe to test without the
target:

```text
Loaded -> Idle -> Executing -> Idle -> Loaded
client input -> component -> EmptyBufferDone -> client input
client output -> component -> FillBufferDone -> client output
```

Its unit test verifies invalid transition rejection, no double queue, callback
ownership return, and refusal to leave `Executing` while a buffer is queued.
The tool intentionally has no `dlopen`, no target path argument, no SSH, and
no device operation. It is a regression harness for future client ownership
logic, not an OpenMAX hardware probe.

## 8. Public-source search and next static work

The local Amazon MStar T1 and T31 reference trees were searched for exact
`OMX.MS.AVC.Decoder` and `MS_OMX` implementations. No matching OpenMAX core
or component source was recovered in the inspected GPL trees; their VDEC/NDEC
sources remain useful only for the already documented VDEC allocation model.
The stock core must therefore remain an ABI target reconstructed from the
target binary, not a source-compatible build target. Third-party SDK mirrors
remain local and are not published.

Before a hardware proposal can be submitted, static work must demonstrate:

1. the final successful `FillBufferDone` consumer and exact-once release timing
   (the direct `ReleaseFrame` call site and token tail are now recovered);
2. exact port definitions and all vendor extension layouts for AVC output;
3. the constructor-equivalent independent MMap/CMA/resource-record owner;
4. CPU/VPU mapping plus cache and fence ordering for a copied YUV frame;
5. a target-safe proof that an OMX/VDEC instance cannot attach to or tear down
   TVOS global contexts.

Until all five are proven, no `OMX_Init`, component enumeration, handle
creation, VDEC action, or resource allocation is authorised on the TV.

## 9. OMX is a resource client, not a secondary-session manager (Dec. 7)

The recovered lifecycle rules out a common interpretation. `OMX_Init` and
`OMX_Deinit` manage core state; `OMX_GetHandle` and `OMX_FreeHandle` manage
component objects; `MsVdecOpenInteral` acquires a global VDEC stream;
`MsVdecInit` consumes pre-existing MMap records and registers their ranges;
and `MsVdecClose` reaches VDEC exit. The core has retries and close/reopen
error paths, but no independent allocator or externally visible lease manager.

For `OMX.MS.AVC.Decoder`, this is arbitration over global VDEC state, not a
mode that joins TVOS's session. No target proof exists for second-instance
admission, client identity, a process-safe reference count, a new NDEC range,
an owned output surface, or a close that cannot become the VPU last-task
close. The disabled IOMMU helper only removes one unproven input-memory path.

OMX is retained solely as a static reference for wire layout, preset order,
CPU-copy logic, and frame-token handling. It must not be instantiated as a
resource-management test before a constructor-approved stream/session lease
proves allocation and teardown isolation.

## 10. Controlled on-target probe breakthrough (Dec. 26, 2026)

The earlier sections were written when only static analysis was allowed. The
user subsequently explicitly requested a hardware-decoding prototype even if
runtime patching became necessary. A controlled probe was therefore executed
only in a self-spawned process. No stock process was attached, patched, or
asked to change the input source/display path.

### 10.1 Working library closure for OMX enumeration

The stock OMX library cannot be loaded with only its `DT_NEEDED` closure in a
fresh process. The following preload order resolved the missing symbols and
allowed non-destructive enumeration, handle creation/destruction, port queries,
and `OMX.MS.index.ThumbnailMode` configuration:

```text
/mslib/libcrypto.so
/mslib/libstagefrighthw_dip.so
/mslib/utopia/libMsOS.so
/mslib/utopia/libdrvMVOP.so
/mslib/utopia/libdrvPQ.so
/mslib/utopia/libapiVDEC.so
/mslib/utopia/libapiXC.so
/mslib/utopia/libapiPNL.so
/mslib/libmmsdk_porting.so
```

`LD_LIBRARY_PATH` also included `/mslib`, `/mslib/utopia`,
`/mslib/gstreamer-0.10`, `/config`, `/mslib/DLNA`, `/applications/Vudu/lib`,
and `/mslib/TLS`. `libcrypto.so` supplies `EVP_aes_128_ecb` for
`libMStarSDK.so`; `libmmsdk_porting.so` supplies the `PT_MMAP_*`, thread, and
configuration-entry symbols; `libstagefrighthw_dip.so` supplies
`IsSupportDIPMFDec`.

With this closure the target successfully enumerated 42 OMX components,
created and freed `OMX.MS.AVC.Decoder`, read both port definitions, resolved
`OMX.MS.index.ThumbnailMode` to `0x7f100000`, and accepted `SetConfig` values
1 and 2. For the default 176x144 port, setting the mode populated stride and
slice-height fields. No display-plane or input-source change occurred during
these probes.

### 10.2 Additional runtime preconditions found by gdb

The first transition to Idle crashed in `UtopiaOpen` because its global private
pointer was null. A gdbserver session attached only to the self-spawned probe
showed the exact chain:

```text
UtopiaOpen
libapiVDEC.so
MApi_VDEC_EX_PregetCapability
MsVdecQueryMultiDecodeVersion
MsVdecOpenInteral
MsVdecOpen
MS_OMX_ComponentStateSet
```

The missing preconditions were:

1. `MsOS_Init()` before using process-shared MsOS/SHM primitives;
2. `UtopiaInit()` after `MsOS_Init()`;
3. `libstagefrighthw_dip.so` for the lazily bound `IsSupportDIPMFDec` symbol.

After adding those calls, the component completed `Loaded -> Idle` and
`Idle -> Executing`, accepted five 1.5 MiB input buffers and four
1280x720 I420 output buffers (1,382,400 bytes each), and accepted all four
initial `FillThisBuffer` calls. This is the first controlled evidence that the
OMX CPU-copy path can be instantiated without touching the scaler/display
plane.

`IsSupportDIPMFDec` calls `MApi_XC_GetChipCaps`. Without an XC instance it
prints a stock warning and returns false; this warning alone was not the first
crash. Initializing XC is deliberately avoided because the goal is to keep the
decoder independent from the display pipeline.

### 10.3 Current failure and resource wedge

The first experimental decode run crashed after the initial output buffers
were queued. Subsequent runs fail earlier while transitioning to Idle with
OMX event error `0x80001000` (`OMX_ErrorInsufficientResources`). Static
analysis of `MsVdecOpenInteral` shows that OMX already attempts the recovery
sequence after an unsuccessful `MApi_VDEC_EX_GetFreeStream`:

```text
MApi_VDEC_EX_GetControl(stream, 0x1004/0x1005, private)
MApi_VDEC_EX_Exit(private)
MApi_VDEC_EX_GetFreeStream(...) retry
```

That recovery now also fails. The most plausible interpretation is that the
crashed first decoder run left the process/global VDEC stream or VPU state
wedged. This is not yet proven by a driver-level dump. Do not keep retrying the
same path: each crash can make recovery less deterministic. A controlled TV
reboot or a proven VDEC process/resource reset is required before another
hardware decode attempt.

This failure does not invalidate the CPU-copy architecture. It does establish
a strict development rule: future prototypes must be debugger-catchable on the
first decode attempt, must limit input to one access unit until the first
`FillBufferDone`, and must never be killed while a VDEC stream is owned unless
there is no other recovery option.

### 10.4 Probe input format caveat

The current probe input is a simple Annex-B H.264 stream generated with x264.
The splitter supports the common one-VCL-NAL-per-frame layout. The first
access unit groups SPS/PPS/SEI/IDR; later access units are single VCL NALs.
Multi-slice streams and AVCC/MP4 conversion are not implemented yet. This is a
probe limitation, not evidence about OMX capability.

### 10.5 First verified AVC pixels (Dec. 26, 2026)

After recovery, the self-spawned probe reached normal teardown. Three
independent issues affected the earlier results:

- Initialize MsOS, MPool, MMIO and Utopia before opening the decoder. Map
  the ES reservation uncached (type 1). Missing ES translation previously
  produced a null destination in the compressed-data copy.
- Submit Annex B at `pBuffer` with offset zero. The copy at `0x44c406d4`
  uses the original pointer and length. Adding 32 bytes of padding truncated
  every packet. A successful input callback does not prove decoding.
- The detiler at `0x44cd3ab0` uses `MsOS_MPool_PA2KSEG0` for both planes.
  Mapping the framebuffer with type 1 produced full-length, all-zero
  buffers. Type 0 produced correct pixels. A cumulative checksum had
  disguised identical zero buffers; the probe now hashes each frame separately.

First-frame I420 MD5 matched independent FFmpeg decoding for both the
720p30 single-slice test pattern (`02bae04ba7383104d56d5686e5f20588`)
and the USB music clip (`d6a5aac9bd2832f93aa42dd374d52bb0`). The pattern
returned 120 distinct sampled checksums plus a separate empty EOS.
These observations do not establish isolation from concurrent stock
media sessions. The mappings are specific to this TV and boot layout.
Do not use the stock display path or terminate an active decoder.

Probe flag 4 writes complete I420 frames to fd 3 instead of dumping the
first three frames. Connect it to the existing `pip --gpu-test --raw-i420 -`
reader with `3>&1 >decoder.log 2>&1` on the producer, keeping stock library
logs out of the pipe. Use `LD_PRELOAD` only on the decoder. The USB test
uses a separate static FFmpeg build with the MOV demuxer, H.264 muxer and
`h264_mp4toannexb` filter, `-map 0:v:0 -c:v copy`, and a temporary compressed
Annex-B file. No software video decoder, audio, or MP4 timestamp tracking
is involved in that first test. This is a fixed-rate experiment, not a general player.

### 10.6 Backpressure and audio

The initial video-only test showed macroblocking and stutter despite no
OMX errors: 890 outputs for 899 pictures and only 128 sampled hashes found
in the decoded reference. The old loop fed input as long as buffers came
back, starving output handling. Submit at most one AU per iteration with
at most 12 outstanding pictures, then drain output. The first 90 sampled
hashes matched FFmpeg in order with this change. Compare against
`-fps_mode passthrough` to avoid reference frame duplication.

For the A/V test, pipe fd 3 into `tvmp4mux-pip "$mp4" 1280 720 30
--video-stdin | ./pipplay --x 64 --y 64 --width 640 --height 360`.
Only the audio child uses the local FFmpeg decoder. The video input is
external so muxer teardown never sends signals to the OMX process.
