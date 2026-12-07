# PIP Architecture and Safety Boundary

## Active GPU path

`pip --gpu-test` owns every byte it displays. `gpu_test.c` either creates an
I420 colour-bar frame or reads a complete I420 frame into one `malloc` buffer.
`renderer_dfb.c` creates the established DirectFB surface and `renderer_egl.c`
uses GLES2 to upload Y, U, and V planes and draw RGB into that surface. The
renderer never receives a physical address, a VDEC frame descriptor, an EGL
native MStar image, or a TVOS-owned allocation.

The CPU producer -> GLES upload -> DirectFB/EGL surface path is deliberately
independent of video decoding. It is the only PIP rendering path enabled on a
TV today.

`vdec_output.c` adds offline staging operations that can later sit between a
demonstrated CPU-readable output and the renderer: bounded linear YUYV422 and
the statically reconstructed 16x32 tiled YUV420 layout to tightly packed
I420. They accept only application-owned CPU ranges. They do not establish a
VDEC mapping, cache operation, or frame-release rule; 32x16 and 32x32 tiled
formats remain unsupported.

## Inactive decoder path

`vdec_backend.c` is a fail-closed placeholder. It does not open a decoder,
map memory, issue a CMA ioctl, invoke `MApi_VDEC_EX_Init`, or submit ES data.
The application still parses Annex-B incrementally (`video_parser.c`) and
tracks app-owned frames (`frame_queue.c`) offline, but no parser output reaches
hardware.

The gate may only be removed after the target-specific allocation ownership,
registration, CPU/VPU cache handoff, decoded-frame import or copy, and release
contracts have all been demonstrated. See `VDEC_CONTRACT.md`.

## Ownership rules

1. The raw reader and synthetic generator own their storage until renderer
   shutdown.
2. The renderer owns only its OpenGL objects and reusable CPU pitch-packing
   buffers.
3. A future decoder must own every allocation it registers. It must not borrow
   MMPlayerService, `libvdplayer`, XC, CMA, or another process's buffers.
4. A decoded frame, if ever enabled, must be released to its decoder only
   after the GPU no longer reads it. No current code implements that handoff.

There is no native MStar PIP, XC SUB framebuffer, source switch, physical
mapping, CMA pool, or `EGL_MST_image_native_buffer` path in this tool.
