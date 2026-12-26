# Independent PIP Prototype

See [Hardware PiP on HDMI3](HARDWARE_PLAYER.md) for the separate OMX
probe, audio muxer and transparent fullscreen test on the U43H7L.

`pip` is the safety-gated application skeleton for the independent
VDEC-to-GPU PIP path. It is not the native MStar PIP implementation and does
not use XC SUB, source switching, MMPlayerService, `/dev/cmapool`, VDEC,
MIOMAP, or physical-address mapping.

The current executable has three deliberately separate paths:

- `--self-test` validates the incremental Annex-B H.264 parser, an
  application-owned CPU frame queue, bounded linear YUYV-to-I420 staging, and
  reference BT.601 YUV-to-RGB math entirely offline.
- `--input FILE --inspect` parses an Annex-B elementary stream only.
- `--overlay-test` opens the already-established DirectFB overlay mechanism
  and draws a neutral diagnostic rectangle. It has no decoder or video frame.
- `--gpu-test` renders an application-owned I420 frame through GLES2. Without
  `--raw-i420`, it generates animated colour bars, a grey ramp, and a moving
  marker. With `--raw-i420 FILE`, it reads an I420 sequence into the same
  owned buffer. `--source-width`, `--source-height`, `--matrix 601|709`,
  `--range full|limited`, `--fps N`, and `--loop` select its input conversion
  and timing. It accepts no physical address, VDEC descriptor, or borrowed
  media buffer.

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

`vdec_output.c` is an offline CPU staging primitive, not a decoder backend.
It converts application-owned linear `Y0 U Y1 V` images and the statically
reconstructed 16x32 tiled YUV420 layout to tightly packed I420. The tiled
entry point separately validates storage pitch/height and visible crop
geometry, so a 854-pixel image stored in an 864-pixel tiled surface is not
silently treated as tightly packed. Both paths validate dimensions, byte
counts, and non-overlap before writing. They have no VDEC, MPool, cache,
physical-address, or platform call. The 16x32 routine deliberately rejects
storage widths and tile pitches not divisible by 16; 32x16 and 32x32 target
layouts remain unsupported.

`detile_bench.c` compares the prior pixel-loop crop reconstruction with the
current tile-row block-copy implementation over application-owned synthetic
data. It has no hardware linkage:

```sh
bash build_detile_bench.sh /tmp/pip-detile-bench
/tmp/pip-detile-bench
```

Build an ARM soft-float executable with:

```sh
./build.sh /tmp/pip
```

For the constrained target graphics validation, run only with the established
DirectFB/EGL library path and only from our writable `/home/chiq/pip`
directory. A representative owned-buffer test is:

```sh
pip --gpu-test --width 640 --height 360 --matrix 709 --range limited \
    --fps 30 --duration 10
```

The raw-I420 mode needs explicit matching source dimensions:

```sh
pip --gpu-test --raw-i420 clip.i420 --source-width 640 --source-height 360 \
    --loop --matrix 601 --range limited --fps 30 --duration 10
```

`--raw-i420 -` reads exact I420 frames from standard input with the same fixed
application-owned frame buffer. It accepts short pipe reads internally but
rejects an EOF in the middle of a frame; `--loop` is intentionally rejected
for a stream. This permits an external producer such as FFmpeg without
placing a long raw video on the TV. `--gpu-finish` is a diagnostic mode that
calls `glFinish` per frame to test whether unbounded driver work is causing
RSS growth; it is not a normal playback mode.

These commands are GPU-only and do not authorize a VDEC/CMA test. See
`ARCHITECTURE.md`, `GPU_BACKEND.md`, `TESTING.md`, `BENCHMARKS.md`, and
`VDEC_CONTRACT.md` for the local implementation and evidence boundaries.
The cross-project investigation is recorded in `analysis/video_decoding/VIDEO.md`
and `analysis/video_display/PIP.md`.
