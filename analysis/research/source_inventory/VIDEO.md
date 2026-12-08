# Video Decode and Transport Sources

## Evidence boundary

The target's locally retained `libvdplayer.so`, `libapiVDEC.so`, and
`utpa2k.ko` remain the authoritative evidence for CHiQ behaviour. Public
trees establish implementation-family models only. None supplies a proven
drop-in VDEC ABI, pool identifier, shared-memory layout, firmware address, or
safe runtime procedure for this TV.

Target static analysis establishes that the constructor supplies a larger
framework resource record before `MApi_VDEC_EX_Init`; dynamic allocation is
mediated by HVD/MVD callback paths in `utpa2k.ko`, using internal buffer
classes rather than arbitrary userspace CMA pool IDs. The target also creates
or reuses named global MsOS shared-memory contexts for HVD, MVD, and VPU.
Thus guessed CMA allocation cannot solve the ES-reader timeout, and a process
with its own CPU buffers is not necessarily an independent decoder instance.

## Reproducible public corpus

| Corpus | Exact revision examined | Relevant material | Evidence category and limits |
|---|---|---|---|
| [Amazon MStar T1](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t1/tree/30772ada19cadc785c896987c13c026a830b95f6) | `30772ada19cadc785c896987c13c026a830b95f6` | `UTPA2-700.0.x/mxlib/api/vdec_v3/apiVDEC_EX.c`, `drv/hvd_v3/`, `drv/mvd_v3/`, `hal/maserati/vpu_v3/` | GPL-2.0-or-later implementation-family source. It validates the NDEC, HVD/MVD callback, named-SHM, firmware/task, and ES-reader sequence models; it is not M7322 ABI proof. |
| [Amazon MStar T31](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t31/tree/d0011b595354dbb8da1671b61d880a683a4d8873) | `d0011b595354dbb8da1671b61d880a683a4d8873` | `MstarCore/bsp/M7322/include/apiVDEC_EX.h`, `apiVDEC_EX_v2.h`, and `M7322/lib/libapiVDEC.a` | Exact M7322 headers and an ARM static archive, not recovered C implementation. The **direct V2** header labels `0x2318`/`0x2319` as `PRESET_STC`/`CAL_FRAMERATE`; target branch correlation supports those direct-V2 names, not legacy EX wrapper values or parameter compatibility. Header licence: `GPL-2.0-only OR BSD-3-Clause`. |
| [Amazon MStar T22](https://github.com/Amazon-OSS-Kernels/android_kernel_mstar_t22/tree/5254e59183c97588fce38cb64624997c0ec9bb47) | `5254e59183c97588fce38cb64624997c0ec9bb47` | CMA headers and Linux 4.9 driver-side context | CMA wrapper/driver family reference; no target VDEC userspace source was located in the examined paths. |
| [jockyw2001 Utopia mirror](https://github.com/jockyw2001/utopia/tree/53ee8cc121a030b8d368113ac3e966b4705770ef) | `53ee8cc121a030b8d368113ac3e966b4705770ef` | `modules/vdec_v3/api/vdec_v3/apiVDEC_EX.c` and related HVD/MVD/HAL paths | Proprietary/confidential MStar-labelled material; inspected locally for structural comparison only, never copied or published. Its CMA callback build choice differs from the target. |
| [Toysoft Chakra3 mirror](https://github.com/Toysoft/mstar/tree/5d447aa5b54b60ede27d5fda42d481efa4b10ff8) | `5d447aa5b54b60ede27d5fda42d481efa4b10ff8` | Historical application-layer `MApp_VDPlayer` C sources, VMBX headers, share-memory declarations, demux sources, and build rules that link a precompiled `libapiVDEC.a` | The tree contains a substantial outer file-player controller, but its source files carry proprietary/confidential notices and the decoder core is an archive rather than C source. It is an historical protocol/lifecycle reference only, not a redistributable or M7322-compatible decoder implementation. |
| [Moonlight issue 501](https://github.com/moonlight-stream/moonlight-qt/issues/501) | Public issue log, not source | LG MStar VDEC log ordering | Logs show share-memory and external-port controls preceding V2 init on a different LG platform. They are corroborative observations only: no LG address, command parameter, or runtime sequence may be applied to CHiQ. |

The public [Amazon Fire TV source notice](https://www.amazon.com/gp/help/customer/display.html?nodeId=G2PQRQ3JZ7FF6XGJ) is the upstream publication directory. Other searched material was deliberately ranked lower: `kjjeon/backuptest` is an MSD8834 UI backup project with no relevant VDEC implementation found; the `linux-chenxing` and zybuluo material identifies historical MStar/SigmaStar build-tree names but provides no M7322 VDEC source. These are not treated as compatibility evidence.

## Concrete target correlations and remaining gap

Target `utpa2k.ko` has an active 2,300-byte
`_VDEC_EX_AllocateCMAActionCallBack`, whereas the examined Utopia revision
compiles its apparent callback to an immediate return. Target V2 initialisation
registers supplied frame and bitstream ranges with NDEC before allocator
searches; this records pre-owned physical ranges and does not allocate or map
them. Target task creation reaches `HAL_VPU_EX_CheckEsReaderSupport` only
after VPU firmware/CPU/task setup and command submission. Its one-second poll
of HVD selector `0x1316` is therefore a task-start readiness check, not a
frame or CMA-pool error.

No exact target resource-record producer, allocator owner, shared-context
isolation mechanism, cache protocol, frame descriptor layout, or EGL native
buffer/fence contract has been recovered. V2 frame acquisition/release and GPU
interoperation remain static-only research. Confidence: **strong target binary
observations plus partial family-source corroboration**.

## Dec. 6 addendum — archive evidence and the multi-instance boundary

The T31 M7322 archive `MstarCore/bsp/M7322/lib/libapiVDEC.a` was examined as
relocatable ARM objects, not treated as source. `halVPU_EX.o` has a symbol table
and per-function relocation sections (but no debug section). Its
`HAL_VPU_EX_GetFreeStream`, `ReleaseFreeStream`, `TaskCreate`, and `TaskDelete`
relocations use the same synchronization and task-management dependency shape
as the target. Its function sizes differ materially from `utpa2k.ko`, so it is
family evidence rather than a binary-compatible implementation.

The target resolves the crucial userspace `MsOS_SHM_*` implementation in
`liblinux.so`, through `/dev/semutex`, platform ioctls, and `mmap`; the target
module exposes another kernel-local implementation with a different free
semantic. The exact relationship between those layers has not been recovered.
This is why named shared contexts demonstrate attachment, but not a safe
second-client ownership model. Full evidence is recorded in
`analysis/video_decoding/MULTI_INSTANCE.md`.
