# Test Matrix

All host tests are offline and own their inputs.

```sh
bash build_offline_test.sh /tmp/pip-offline-test
/tmp/pip-offline-test
bash build_egl_offline_test.sh /tmp/pip-egl-offline-test
/tmp/pip-egl-offline-test
CC=clang CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer' \
  LDFLAGS='-fsanitize=address,undefined' \
  bash build_offline_test.sh /tmp/pip-offline-asan
ASAN_OPTIONS=detect_leaks=1 /tmp/pip-offline-asan
```

The offline test covers the incremental Annex-B parser, queue ownership,
BT.601/BT.709 and full/limited-range reference maths, linear YUYV-to-I420,
an independent hand-written single-tile I420 vector, 16x32 tiled-YUV420-to-I420
coordinate patterns at 16x2, 640x360, 1280x720, and 1920x1080, a cropped
854x480 visible image in an 864x480 storage surface, plane order and bounds,
the GPU source reader, normal EOF, loop rewind, truncated-frame rejection,
and every colour-bar animation offset. The EGL
pbuffer test exercises padded planes, repeated uploads, resizing, and shader
colour conversion without DirectFB or a TV.

The detiler benchmark is also host-only. It fills application-owned synthetic
16x32 tiles, compares the retained pixel-loop baseline to the block-copy crop
path byte-for-byte, and prints milliseconds/frame, FPS, output throughput, and
a checksum. It cannot access VDEC, MMA, CMA, DirectFB, or a TV:

```sh
bash build_detile_bench.sh /tmp/pip-detile-bench
/tmp/pip-detile-bench
```

The benchmark covers 640x360, a cropped 854x480 image in 864x480 storage,
1280x720, and 1920x1080. It is a CPU throughput comparison, not a decoder or
panel-performance measurement.

On-target GPU validation is limited to the built ARM binary, `/home/chiq/pip`,
and application-owned raw I420 files. Before and after every run, query HDMI3
read-only with the project's guarded `setsrc --get`; do not switch source as a
test step. Stop the test immediately if DirectFB/EGL becomes unstable or the
TV reports an OOPS, panic, or visual corruption. VDEC/CMA testing is excluded.
