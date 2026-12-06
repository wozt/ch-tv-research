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
not legal target IDs. The target Linux 3.1.10 configuration, live heap table,
HVD/MVD callback registration, and cache handoff are not proven. `cmapool`
source is consequently a **strong ABI match**, while live allocation authority
remains unproven. The related T1 3.10 headers are older variants and omit the
newer PA-info/kernel-user-VA ioctls; they are not used to define the target.
