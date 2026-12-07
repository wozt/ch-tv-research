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

The central static result is that this OMX core calls target VDEC directly;
it does not encapsulate a self-contained allocation contract.

| Core path | Exact observed operation | Safety implication |
|---|---|---|
| `OMX_Init` (`0x44c3ab84`) | calls `MS_OSAL_MmapInit`, then initialises core mutex/refcount/INI state | even core initialisation is not a harmless enumeration call |
| `MsVdecOpenInteral` (`0x44c412c0`) | checks MMap information and calls `MApi_VDEC_EX_GetFreeStream` | acquiring a component reserves global VDEC stream state |
| Open retry | on an initial failure, obtains controls, executes a private cleanup, calls `MApi_VDEC_EX_Exit`, then retries `GetFreeStream` | an exploratory open can reach global teardown |
| `MsVdecInit` (`0x44c43cbc`) | creates an `0x8d` init record, applies VDEC presets including `0x230f`, `0x230b`, `0x230d`, `0x230c`, `0x230a`, and conditionally programs `0x2319` from MMap IDs; then calls `MApi_VDEC_EX_Init` and `Play` | MMap and VDEC global configuration are preconditions, not optional integration details |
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

`MsVdecGet` itself does not call `ReleaseFrame`; the core imports that API and
the later private worker/release path has not yet been completely typed. A
future implementation must retain the original decoder token and prove an
exactly-once release after every CPU/GPU consumer. It must not infer a release
token from the copied `0x278` metadata.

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
coupling. More importantly, no evidence establishes any of these required
properties:

1. an independently owned MMap/CMA/resource-record session accepted by VDEC;
2. an output `pBuffer` layout that is I420/NV12 and CPU mapped to our process;
3. plane strides, offsets, colorimetry, cache invalidate/flush rules, or a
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

1. the full `MsVdecGet` consumer and exact `ReleaseFrame` call site/token;
2. exact port definitions and all vendor extension layouts for AVC output;
3. the constructor-equivalent independent MMap/CMA/resource-record owner;
4. CPU/VPU mapping plus cache and fence ordering for a copied YUV frame;
5. a target-safe proof that an OMX/VDEC instance cannot attach to or tear down
   TVOS global contexts.

Until all five are proven, no `OMX_Init`, component enumeration, handle
creation, VDEC action, or resource allocation is authorised on the TV.
