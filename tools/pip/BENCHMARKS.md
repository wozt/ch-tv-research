# GPU Benchmark Method

The program reports presentation submissions per second, process CPU fraction,
read/upload/render/swap CPU-wall timings, late frames, RSS, and reusable
staging-buffer size. These are not measurements of physical panel refresh or
GPU execution completion.

Use short, application-generated raw I420 clips. Run each size at 30 and
60 FPS, then once with `--fps 0` (unpaced), in this order: 640x360, 854x480,
1280x720, then 1920x1080 only if the prior run is stable. A representative
command is:

```sh
pip --gpu-test --raw-i420 clip-640x360.i420 --source-width 640 \
  --source-height 360 --loop --matrix 709 --range limited --fps 30 --duration 20
```

The original GPU validation predates texture-storage reuse, so only raw-I420
results taken with this revision are suitable for measuring the upload-path
change. Synthetic tests include CPU image generation and must be labelled as
such. Record the command, source dimensions, requested rate, source state,
summary line, and any visible colour or orientation finding.

No benchmark may use VDEC output, CMA memory, a physical mapping, or a buffer
owned by TVOS.
