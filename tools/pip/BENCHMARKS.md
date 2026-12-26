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

## Dec. 7 host CPU detiler result

`build_detile_bench.sh` was run locally with application-owned synthetic tiles.
Each optimized result matched the retained per-pixel crop baseline checksum.
The figures are CPU-only and are not TV, VDEC, DMA-BUF, or GPU measurements.

| Visible geometry | Storage / crop | Pixel baseline | Block-copy crop | Relative reduction |
|---|---|---:|---:|---:|
| 640x360 | 640x360 / 0 | 0.272 ms/frame | 0.055 ms/frame | 79.8% |
| 854x480 | 864x480 / x=2 | 0.481 ms/frame | 0.099 ms/frame | 79.4% |
| 1280x720 | 1280x720 / 0 | 1.106 ms/frame | 0.216 ms/frame | 80.5% |
| 1920x1080 | 1920x1080 / 0 | 2.916 ms/frame | 0.518 ms/frame | 82.2% |

The optimized luma path copies tile-row fragments with `memcpy`; the chroma
path keeps a bounded U/V deinterleave. No NEON implementation is added because
the target 32x16 and 32x32 permutations are not yet demonstrated.

## Dec. 26 software MP4 playback measurements

The local TV software path was measured with the compressed MP4 read from USB,
not with SSH raw-video streaming. Details and commands are in
`tools/pip/SOFTWARE_PLAYER.md`.

| Case | Result |
|---|---|
| 720p60 H.264 decode only, no scaling | 1.45x realtime |
| Same with `-skip_loop_filter all` | 2.13x realtime |
| Decode + default scaler to 854x480@60 | 0.90x realtime |
| Decode + `fast_bilinear` to 854x480@60 | 1.57x realtime |
| 854x480@60 in 640x360 PiP, 10 s | 600/600 shown, 0 dropped |
| 854x480@60 in 640x360 PiP, 30 s clip | 1802/1802 shown, 0 dropped |
| 720p60 output fullscreen, opacity 204, 30 s | 819/1802 shown, 983 dropped |

The first OOM failure was allocator fragmentation in `pipplay`, not a decoder
or USB bandwidth limit. Reusing one video-packet buffer fixed it.
