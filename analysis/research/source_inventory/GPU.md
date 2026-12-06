# GPU, UMP, EGL, and Buffer Sharing

T31 includes `drivers/mstar2/drv/ump/`, which is relevant to the kernel-side
Mali/UMP memory lineage. Its vendor tree also includes a Mali Bifrost kernel
package for M7632 Supernova configurations; that is a later GPU generation,
not a match for the target Mali-470. The target `libMali.so` independently shows a
Mali-470 DirectFB/DMA-BUF build and `EGL_MST_image_native_buffer` support.

No public T31 tree reviewed here contains the matching target Mali userspace
driver, its private native-buffer descriptor ABI, or a VDEC-to-EGL fence
contract. The target library's native-image analysis remains authoritative for
that ABI. UMP source is therefore a **partial source reference**, not a
zero-copy implementation recipe.

Any VPU/GPU transfer remains blocked on a standalone, owned VDEC allocation
and a proven cache/fence lifecycle. No raw PA import is authorised.
