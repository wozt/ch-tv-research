# Software MP4 PiP player

This document describes the validated local-file software playback path for the
CHiQ U43H7L. It is independent from SSH streaming: the MP4 remains compressed
on USB storage and is decoded on the TV itself.

## Architecture

```text
MP4 (H.264/AAC) on USB storage
  -> static ffmpeg running on the TV (video decode)
  -> static ffmpeg running on the TV (audio decode)
  -> tvmp4mux (paced CHP1 raw I420 + PCM muxer)
  -> pipplay
       -> GLES2 I420 renderer in a DirectFB overlay window
       -> raw ALSA PCM on /dev/snd/pcmC0D1p
```

The audio path writes PCM only. It does not change the system volume, mixer
setting, mute state, or input-source configuration. `tvmp4mux` applies a
software `-5 dB` PCM gain by default before playback.

`tvmp4mux` deliberately does not use `ffmpeg -re`. Both ffmpeg decoders run as
fast as the CPU allows, while the muxer owns the presentation clock. It keeps
bounded raw-video and audio buffers, prebuffers approximately 250 ms, emits
audio up to 170 ms ahead into the player queue, and emits video at its PTS.
This prevents short decode/render jitter from starving ALSA.

## Files

- `tools/pip/tvmp4mux.c` — local TV muxer, statically linked for the TV.
- `tools/pip/pipplay.c` — CHP1 player, GLES2 video and ALSA audio.
- `tools/pip/audio_alsa.c` — direct ALSA PCM backend using ioctls.
- `tools/pip/stream_mp4.py` — older host-side muxer used for SSH streaming tests.
- `tools/pip/build_pipplay.sh` — soft-float TV build for `pipplay`.

## Typical command on the TV

```sh
export LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS
export PATH=/home/chiq/pip:$PATH

/home/chiq/pip/tvmp4mux \
  /Customer/usb/sdb1/chiq-pip/first-of-the-year-clip-30s.mp4 \
  854 480 60 --scale |
  /home/chiq/pip/pipplay --x 64 --y 64 --width 640 --height 360
```

Fullscreen with 80% opacity:

```sh
/home/chiq/pip/tvmp4mux \
  /Customer/usb/sdb1/chiq-pip/first-of-the-year-clip-30s.mp4 \
  1280 720 60 --scale |
  /home/chiq/pip/pipplay --x 0 --y 0 --width 1920 --height 1080 --opacity 204
```

`--opacity` accepts `0..255`; 255 is opaque. The opacity is applied to the
DirectFB overlay window. Opacity 128 and 204 were both visually validated over
HDMI3.

## Decode/scaling performance measured on the TV

Source: `skrillex-720p60-10s.mp4`, H.264 1280x720 60 fps + AAC.

| FFmpeg path | Result |
|---|---:|
| 720p decode, no scaling, default loop filter | about 1.45x realtime |
| 720p decode, no scaling, `-skip_loop_filter all` | about 2.13x realtime |
| 720p decode + default scaler to 854x480@60 | about 0.90x realtime |
| 720p decode + `fast_bilinear` scaler to 854x480@60 | about 1.57x realtime |

The default scaler was too slow and produced exactly the observed buffer
pattern: playback started correctly, the video buffer drained after a few
seconds, audio continued, then the remaining video flushed at end-of-stream.
`fast_bilinear` is therefore the current software scaling mode. It is a
quality/performance tradeoff; the hardware decoder remains the correct path
for high-quality fullscreen playback.

## Validated playback results on the real TV

### 480p60 PiP, 10-second 720p60 source

Command mode: 1280x720 60 fps MP4 decoded on TV, scaled to 854x480@60 with
`fast_bilinear`, displayed at 640x360 in the top-left corner.

- 600/600 frames shown
- 0 dropped frames
- clean end-of-stream
- stable process memory, approximately 13-17 MiB RSS during playback
- no system-volume modification

### 480p60 PiP, 30-second music-video clip

Source: `first-of-the-year-clip-30s.mp4`, 1280x720 29.97 fps H.264/AAC,
fps-converted to a 60 fps presentation stream.

- 1802/1802 frames shown
- 0 dropped frames
- clean end-of-stream
- audio continuous after the paced-muxer redesign

### Window-size matrix, 480p60 software stream

| Overlay size | Frames shown | Dropped | Result |
|---|---:|---:|---|
| 640x360 | 600/600 | 0 | stable |
| 854x480 | 565/600 | 35 | usable but limited |
| 1280x720 | 428/600 | 172 | render-limited |
| 1920x1080 fullscreen | 311/600 | 289 | heavily render-limited |

The decoder was not the limiting factor in this matrix; GLES texture upload,
fragment output, and window composition become the bottleneck as the overlay
grows.

### Fullscreen transparent stress test

Source: 30-second 720p music-video clip, fps-converted to 720p60 output,
fullscreen 1920x1080, opacity 204.

- 819/1802 frames shown
- 983 dropped frames
- approximately 27 fps effective presentation
- playback reached end-of-stream cleanly
- transparency over HDMI3 visually validated

This is useful as a stress/overlay proof, not as a quality target. The result
confirms that fullscreen 720p60 is beyond the practical software-rendered path
on this TV.

## Memory-stability fix

An earlier version allocated a fresh large buffer for every video packet.
Small audio allocations reused parts of recently freed large blocks, fragmenting
the allocator until `pipplay` was killed by the kernel OOM killer at roughly
300 MiB anonymous RSS. `pipplay` now keeps one persistent video-packet buffer
and reuses it for every frame. The 480p60 test then stayed around 13-17 MiB
RSS and completed cleanly.

## Current limitations

- This is software decoding, not hardware VDEC decoding.
- `-skip_loop_filter all` reduces CPU cost but can reduce H.264 deblocking
  quality.
- `fast_bilinear` scaling is lower quality than the default scaler.
- Fullscreen and large-window rendering are limited by the GLES/DirectFB path.
- Audio/video presentation is stable enough for the validated PiP use case,
  but there is still room for a more exact video scheduling queue.
- The pipeline is `ffmpeg + tvmp4mux + pipplay`, not a single executable.
