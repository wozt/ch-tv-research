# GPU, UMP, EGL, and Buffer Sharing

The reviewed T31 `drivers/mstar2/drv/ump/` directory contains no C source,
header, Makefile, or Kconfig, so it is not evidence of an UMP implementation.
T31's vendor tree does contain actual Mali Bifrost kernel C source at
`vendor/mediatek/proprietary_tv/apollo/linux_core/misdk/mali_bifrost_kernel/`:
its Midgard KBase files include memory, MMU, DMA-BUF lock, sync-file, fence,
and protected-mode code. Its product configs target M7632 Supernova, a later
GPU generation, and are not a source match for the target Mali-470.

The target `libMali.so` independently shows a Mali-470 DirectFB/DMA-BUF build
and `EGL_MST_image_native_buffer` support.

No public T31 tree reviewed here contains the matching target Mali userspace
driver, its private native-buffer descriptor ABI, or a VDEC-to-EGL fence
contract. The target library's native-image analysis remains authoritative for
that ABI. UMP source is therefore a **partial source reference**, not a
zero-copy implementation recipe.

Any VPU/GPU transfer remains blocked on a standalone, owned VDEC allocation
and a proven cache/fence lifecycle. No raw PA import is authorised.
