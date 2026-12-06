# Memory, CMA, MIU, and Mapping Sources

T31 contains the public MStar CMA driver:
`kernel/mstar/t31/4.9/drivers/mstar2/drv/cma_pool/mdrv_cma_pool.c`. Its
`/dev/cmapool` ioctl dispatch matches the envelopes observed in target
`liblinux.so`: INIT `0xc0285000`, ALLOC `0xc0205002`, FREE `0xc0185003`, and
RELEASE `0x40045004`. The related public Utopia header in the same source
tree supplies the `CMA_Pool_*` structures and flags; target wrapper field
layout matches it under ARM EABI.

The missing private ABI headers were found in the nearby T22 Linux 4.9 tree:
`drivers/mstar2/include/mdrv_cma_pool_io.h` and `mdrv_cma_pool_st.h`.
They name the target-compatible `cma_heap_info`, `cma_alloc_args`, and
`cma_free_args` layouts and derive the exact ioctl values. On 32-bit
New-Utopia, their 40/32/24-byte layouts exactly explain the target binary:
heap ID/flags/MIU/bus/MIU-offset/length/VMA for init; offset/CPU VA/length/
alignment/heap/flags for allocate; and heap/offset/length for free.

The source establishes the allocation rules: heap selection is runtime/boot
configuration dependent, offsets and lengths require 8 KiB alignment (and
may require 1 MiB under MIU-slit configuration), and CPU VA output requires
an established VMA plus `CMA_FLAG_VIRT_ADDR`. Cached versus write-combined
mapping is an attribute, not a complete CPU/VPU synchronisation contract.

The public VDEC heap constants (including historical ID 19) are candidates,
not legal target IDs. The target Linux 4.9.44+ configuration, live heap table,
HVD/MVD callback registration, and cache handoff are not proven. `cmapool`
source is consequently a **strong ABI match**, while live allocation authority
remains unproven. The related T1 3.10 headers are older variants and omit the
newer PA-info/kernel-user-VA ioctls; they are not used to define the target.

## Configuration versus compiled code

The T31 M7322 configuration explicitly has `CONFIG_MSTAR_M7322=y` and
`CONFIG_MP_CMA_PATCH_LX_MEMORY_ALIGN_TO_8K_CHECK=y`, while both generic
`CONFIG_CMA` and `CONFIG_ION` are unset. It nevertheless enables the MStar
driver-buffer and Utopia-to-kernel CMA patches. Therefore the presence of
generic ION source in `drivers/staging/android/ion/` is not evidence that the
M7322 configuration compiled or used it; it is only a comparison source.

The library wrapper's fixed `0x1000` alignment field is an ioctl request
member, not permission to submit 4 KiB-sized extents. `CMA_Pool_Alloc()` in
the MStar driver separately rejects offsets and lengths that are not 8 KiB
aligned, and can impose 1 MiB alignment where MIU-slit support is selected.
Both statements are simultaneously true. A target allocation must satisfy the
driver's stronger policy, not only the wrapper's 4 KiB field.

Target kallsyms provides independent evidence for the same memory families:
MIOMAP, MPOOL (including cache flush), MMA, GFLIP, and standard DMA-BUF/ION
symbols. This does not turn a public driver into a target allocation contract.
