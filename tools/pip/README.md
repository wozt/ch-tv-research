# Independent PIP Prototype

`pip` is the safety-gated application skeleton for the independent
VDEC-to-GPU PIP path. It is not the native MStar PIP implementation and does
not use XC SUB, source switching, MMPlayerService, `/dev/cmapool`, VDEC,
MIOMAP, or physical-address mapping.

The current executable has three deliberately separate paths:

- `--self-test` validates the incremental Annex-B H.264 parser, an
  application-owned CPU frame queue, and reference BT.601 YUV-to-RGB math
  entirely offline.
- `--input FILE --inspect` parses an Annex-B elementary stream only.
- `--overlay-test` opens the already-established DirectFB overlay mechanism
  and draws a neutral diagnostic rectangle. It has no decoder or video frame.

A normal `--input FILE` run parses the stream then fails closed before VDEC
initialisation. The gate remains until a standalone target-specific VDEC
allocation, HVD/MVD callback, CPU/VPU cache handoff, frame acquisition, GPU
completion, and release contract is demonstrated.

`renderer_egl.c` is a real GLES2 I420-to-RGB path for three
application-owned CPU planes. It does not import VDEC buffers, physical
addresses, MMPlayerService buffers, or `EGL_MST_image_native_buffer` objects.
Use the separate host-only pbuffer test to exercise the exact shader and
texture-upload code with synthetic data:

```sh
./build_egl_offline_test.sh /tmp/pip-egl-offline-test
/tmp/pip-egl-offline-test
```

Build an ARM soft-float executable with:

```sh
./build.sh /tmp/pip
```

No TV deployment or runtime test is part of this prototype. See
`analysis/video_decoding/VIDEO.md` and `analysis/video_display/PIP.md` for
the evidence and remaining blockers.
