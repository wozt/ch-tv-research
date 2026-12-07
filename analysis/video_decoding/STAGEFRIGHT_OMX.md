# Stagefright, OMXVideoRenderer, MstPlayer, and VMBX Boundary

## Scope and safety result

This report records static, offline analysis completed on December 6, 2026.
It uses local firmware extracts and a local deployment mirror as evidence;
those target binaries remain ignored and are not published. Public sources are
used only as family references. No TV connection, VPU/VDEC/CMA/VMBX operation,
physical mapping, OMX call, or callback registration was performed.

The result corrects the prior middleware report: the local
`libstagefrighthw.so` is an OpenMAX plugin, not the implementation of
`android_mct::OMXVideoRenderer`. The renderer is implemented by
`libmmutils.so`. This exposes a substantially more precise callback and frame
descriptor contract, but it does not make the stock path safe for an external
application. The renderer owns a MStar detiler, native-window slots, and a
stock display path which reaches XC/GOP/MVOP dependencies.

There is no safe VDEC, OMX, MstPlayer, renderer-callback, or VMBX prototype at
this point. The application-owned raw-I420 GLES path remains the only approved
video-input path.

## 1. Library inventory and dependency graph

| Library | Evidence | Conclusion |
|---|---|---|
| `analysis/oad_deploy/mslib/libstagefrighthw.so` | ARM ELF; SHA-256 `83c78ce70a2cbdcde45332698d82f797643472dda47039cfe8b4cf917192c441`; exact match for `MSLIB.bin:/libstagefrighthw.so`; exports `android_mct::MSOMXPlugin` and `android_mct::createOMXPlugin()` | Hardware OMX plugin only; it does not define `OMXVideoRenderer` |
| `analysis/oad_deploy/mslib/libmmutils.so` and `analysis/video_decoding/mmplayer/tvroot/mslib/libmmutils.so` | SHA-256 `fdfa74c30b23c248d490b3389c8fd31aa796073a4b41a05ef67910110dc8a75d`; exact match for `MSLIB.bin:/libmmutils.so`; defines `OMXVideoRenderer`, `OMXCodec`, `GraphicBufferMstar`, and `Detiler` | Actual renderer implementation |
| `analysis/oad_deploy/mslib/libmmsdk_mmp.so` and local target copies | SHA-256 `31f5ee1c3d0da079afe0276ad254824a8c5128b0b893e37bb4f36199d99b1a01`; exact match for `MSLIB.bin:/libmmsdk_mmp.so` | MMSDK native-window wrapper layer |
| `analysis/oad_deploy/mslib/libmmp.so` | SHA-256 `bc3dad4cd09c012fef7b0f7356d906fed8b0371cc7da32dbfec6a3d8699638f1`; exact match for `MSLIB.bin:/libmmp.so`; exports `android_mct::MstPlayer` | Private player/input layer |

The rootfs archive exposes `libmmp.so`, `libmmsdk_mmp.so`, and
`libmmutils.so`, but not `libstagefrighthw.so` at those paths. A read-only
`7z` listing of the preserved ext4 `MSLIB.bin` image proves all four paths
above, and streaming each file from that image produces the listed hashes.
The deployment-mirror copies are therefore exact MSLIB matches, not a
same-name compatibility assumption.

`libmmsdk_mmp.so` has `DT_NEEDED` entries for `libmmp.so` and
`libstagefrighthw.so`, no RPATH/RUNPATH, and no recovered `dlopen` pathname.
It imports the `OMXVideoRenderer` constructor, whereas
`libstagefrighthw.so` does not export it. `libmmp.so` needs `libmmutils.so`,
which exports that missing constructor. Normal dynamic-linker scope can
therefore resolve the import through `libmmutils.so`; the exact process load
flags/order have not been observed and must not be assumed.

`libmmutils.so` needs `libOMX.MStar.so`, `libcapturemode.so`,
`libstagefrighthw_dip.so`, `libapiXC.so`, `libapiGOP.so`, `libapiPNL.so`,
`libdrvVE.so`, `libdrvMVOP.so`, and `libapiGFX.so`, among other runtime
libraries. That dependency set proves that the renderer is connected to the
stock display stack, rather than to an application-private GLES surface.

The included `scripts/elf_middleware_inventory.py` provides a repeatable,
read-only inventory of ELF dependencies, search paths, hashes, demangled
symbol rows, and selected cross-library symbol matches. It never loads an
input target library.

## 2. AOSP comparison: ancestry, not ABI compatibility

The target namespace is `android_mct`, not AOSP `android`, and both
`OMXVideoRenderer` and `MstPlayer` are MStar additions. Their presence beside
`OMXCodec`, `OMXClient`, `MetaData`, `MediaSource`, and legacy native-window
hooks places the code in the older Stagefright/OMXCodec lineage. This is a
structural comparison only; the precise Android tag and target ABI are not
established.

AOSP documents `libstagefrighthw.so` as the vendor OMX plugin loaded by
`OMXMaster`; it locates `createOMXPlugin`, which agrees with the target
plugin's exports. AOSP `OMXCodec::Create` accepts an `ANativeWindow` and
enables graphic buffers on its output port. The target replaces the ordinary
Android consumer with MStar `OMXVideoRenderer`/`Detiler` behavior. The
standard native-window contract requires dequeue, queue/cancel, ownership
tracking, and synchronization; it cannot be replaced by retaining an address
from a callback.

* [AOSP OMXMaster vendor-plugin loader](https://android.googlesource.com/platform/frameworks/av/+/b46eb8d9f8bff2e6ddec1902acc9d2ad65147d68/media/libstagefright/omx/OMXMaster.cpp)
* [AOSP legacy OMXCodec creation and hardware-framebuffer guard](https://android.googlesource.com/platform/frameworks/base/+/7840055/media/libstagefright/OMXCodec.cpp)
* [AOSP ANativeWindow ownership and queue/cancel contract](https://android.googlesource.com/platform/system/core/+/38b340a52f8e864650db8bae1eb88d5c00485db0/include/system/window.h)

## 3. OMXVideoRenderer object, callbacks, and descriptor

The `OMXVideoRenderer` constructor derives from `OMXRenderer` at offset zero
and embeds an `ANativeWindow` object at `+0xe4`. Its primary C++ vtable begins
at `0x44e93c20` in this stock build; its first entries are renderer destructors
and inherited `RefBase` hooks. The embedded native-window object has a
distinct vtable. The constructor creates a `DetilerImpl`, initializes three
`GraphicBufferMstar` slots, zeroes callback/context fields at `+0x2c0`,
`+0x2c4`, and `+0x2c8`, and starts in render mode `3`.

The two `NativeWin*` callback wrappers lock their wrapper, require initialized
state, and dispatch through the private native-window table. The corresponding
renderer hooks are exact:

```text
allocate hook -> getSelf(window)->SetFrameBuffer_AllocateCallback(callback)
              -> renderer + 0x2c4 = callback
render hook   -> getSelf(window)->SetFrameBuffer_RenderModeCallback(callback)
              -> renderer + 0x2c8 = callback
```

Texture-mode dispatch stores a private callback context at `+0x2c0`; operation
`0x68` enables a texture-mode byte and `0x69` clears it and selects mode `3`.
The wrappers are consequently not a standalone callback API.

For a non-native detiler buffer, `queueBuffer` performs this sequence:

1. look up one of the renderer's three `GraphicBufferMstar` slots;
2. decide whether detiling and the stock display path are active;
3. initialize `ST_FRAMEBUFFER_INFO` and prefill dimensions/format;
4. call the mutable allocation callback; its integer return value is ignored;
5. complete crop information, let the private `Detiler` process the
   descriptor, then call the render callback with a const descriptor;
6. retain the stock buffer in renderer state until its private release path.

The status checker requires the render callback, and for a non-native path
also requires the allocation callback. This is evidence that the mutable
callback is intended to populate a buffer description, not evidence that the
caller owns the resulting buffer or can retain it. `dispatchFreeVideoTexture`
releases native buffers only through `Detiler::PutBuffer`; no caller-facing
release callback, fence contract, or reference transfer has been recovered.

`ST_FRAMEBUFFER_INFO` is zeroed over `0x40` bytes. Its verified fields in this
build are:

| Offset | Field / meaning | Evidence |
|---:|---|---|
| `0x00` | 64-bit bus address | Filled from `PT_MsOS_PA2BA`; it is not a CPU pointer |
| `0x08` | buffer size (`u32`) | Debug dump and native-buffer fill |
| `0x0c` / `0x10` / `0x14` | width / height / pitch (`u32`) | Debug dump and fill routine |
| `0x18` / `0x1a` / `0x1c` / `0x1e` | crop left / right / top / bottom (`u16`) | Debug dump and crop calculation |
| `0x20` | renderer color/format value (`u32`) | Detiler fill routine |
| `0x24` | physical-contiguity indicator | Debug dump and fill routine |
| `0x28..0x3f` | native buffer-manager bookkeeping | Copied from `MstarBufferItem`; names and ownership remain unknown |

No verified field describes I420 planes, per-plane strides/offsets, an EGL
image, a dma-buf FD, a synchronization fence, or a release token. The vendor
"get native buffers" operation writes a `0x98`-byte result: a leading value
`3` plus three opaque `0x30`-byte records copied from renderer state. The
records have neither a recovered layout nor a proven lifetime. They are not
compatible with `EGL_MST_image_native_buffer` by available evidence.

The renderer can call `MS_Video_Disp_Flip` or initialize its display path
before it reaches the callbacks. Installing a callback to observe the
descriptor could therefore touch the stock display pipeline and is prohibited
while HDMI3/TVOS is active.

## 4. MstPlayer and VMBX results

`libmmp.so` exports construction/destruction plus `setNativeWindow`,
`setDataSource`, `prepare`, `start`, `stop`, `pushESPayload`,
`dequeueVideoInputBuffer`, `cancelVideoInputBuffer`, and `flushESData`. This
confirms a private compressed-input player surface, not a documented external
decoder API. The two short input-buffer methods traverse private state at
player `+0x28`, then an internal object at `+0x48`, and translate any non-zero
lower-layer result to `0x80000000`. They do not expose allocation provenance,
packet-size ownership, timestamps, or a release guarantee. `flushESData`
takes a private mutex and issues a private control through further state;
`setNativeWindow` is valid only in an internal state and dispatches to a
private vtable slot.

The public Amazon T31 tree contains the generic MStar `MBX_Msg` definition in
`bootable/bootloader/uboot-mstar/t31/u-boot-2011.06/MstarCore/bsp/M7332/include/drvMBX.h`.
It is a packed mailbox message with role, type, control, class, index,
parameter count, ten parameter bytes, and two status bytes. It also exposes
`MDrv_MBX_SendMsg`/`RecvMsg`. No source or header named `MDrv_VMBX_*` was
found in the available Amazon T1/T22/T31 sources. The target's observed
32-byte VMBX envelope and class-`0x15` handoff cannot be equated to this
generic MBX format. The producer of the `0x30e20` configuration, its cache
maintenance, acknowledgement, and destroy sequence remain unrecovered.

* [Amazon T31 generic `drvMBX.h`](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/blob/d0011b595354dbb8da1671b61d880a683a4d8873/bootable/bootloader/uboot-mstar/t31/u-boot-2011.06/MstarCore/bsp/M7332/include/drvMBX.h)

## 5. Architecture decision

| Route | Demonstrated fact | Blocking ownership/safety gap | Decision |
|---|---|---|---|
| A. `MstPlayer` + native window | Private input/player methods and a Stagefright-style OMX path | No independent OMX resource session or decoded-frame release contract | Reject for active testing |
| B. MMSDK + `OMXVideoRenderer` | Exact callback storage, detiler descriptor, and stock display dependencies | Caller cannot prove buffer, fence, cache, or teardown ownership; path can touch XC/MVOP | Reject for active testing |
| C. Direct VDEC | Global SHM/VPU/VDP prerequisites and VMBX handoff have been traced | Independent VDEC/VMBX allocation, cache, lifetime, and frame-release contract absent | Reject for active testing |
| D. Vendor OMX plugin | The exact plugin/core bridge, 42 built-in components, VDEC stream acquisition/init/frame retrieval/exit, output-port queue, retained release-token tail, and a CPU-copy/detile branch are recovered | No independent VDEC session, output format selector/layout, mapping provenance, cache/fence protocol, normal callback timing, or coexistence proof | Reject for active testing |

The next permitted work is static: recover the OMX private worker's complete
frame-release call path, then connect it to the constructor-side allocation
registration. A copy to application-owned I420 requires an explicitly valid
CPU mapping plus a proven post-copy release; zero-copy requires a
target-supported native-handle/EGL-image and fence ABI. Neither prerequisite
is currently present. The detailed core analysis is in `OMX_IL.md`.
