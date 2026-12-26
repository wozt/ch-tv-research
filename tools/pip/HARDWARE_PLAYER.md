# Hardware PiP on HDMI3 - CHiQ U43H7L

On December 26, 2026, the operator confirmed that the transparent
fullscreen overlay worked on the real TV. The test ran for **10 seconds**
with audio, without switching the main source to STORAGE. The decoder
produced 720p video; GLES scaled it to 1920x1080. This was not a 1080p
decode or a 60 fps test.

## What ran on the TV

```text
USB MP4 -> ffremux (stream copy) -> temporary Annex-B H.264 file
        -> omxprobe-pip (MStar OMX/VDEC, ThumbnailMode 2)
        -> I420 on fd 3 -> tvmp4mux-pip -> CHP1 -> pipplay -> GLES2/DirectFB
USB MP4 -> FFmpeg (AAC to PCM) -> tvmp4mux-pip              -> ALSA
```

The TV handled both branches locally. No raw video crossed SSH. The
hardware decoder is in the separate probe, not in `pip` or `pipplay`.
The overlay uses opacity 204/255 (80% opaque, 20% transparent).

## Measured results

| Test | Decoder output | Renderer and teardown |
| --- | --- | --- |
| 640x360 at (64,64), A/V | 691 sampled hashes matched in order before failure | 691 shown, 0 dropped; probe crashed around 23 s despite clean player exit |
| 1920x1080 at (0,0), A/V, opacity 204 | 300/300 sampled hashes matched in order, 0 OMX errors | 298 shown, 2 dropped; Loaded transition and FreeHandle succeeded |

The last fullscreen clock sample showed video 407 ms behind audio.
The clip is 30000/1001 fps; the probe assigns synthetic timestamps and
the muxer schedules 30 fps. Original MP4 timestamps are not preserved.
The first decoded frame matched FFmpeg byte-for-byte by MD5; subsequent
checks sampled one byte per 4096 bytes, not every pixel. Neither check
measures physical display timing.

## Reproducing the short test

These are target-shell commands for the existing deployment, run through
`tvctl.py exec`. Verify the USB mount first (`sda1` on this run). Use only
the tested memory layout and clip, with no competing media session.
The probe uses shared decoder resources. Do not kill it during playback,
attach to stock processes, or use the MMPlayer `NOSWITCH` path.

```sh
cd /home/chiq/pip || exit 1
mp4=/Customer/usb/sda1/chiq-pip/first-of-the-year-clip-30s.mp4
test -r "$mp4" || exit 1
export PATH=/home/chiq/pip:$PATH
export LD_LIBRARY_PATH=/mslib:/mslib/utopia:/mslib/gstreamer-0.10:/config:/mslib/directfb-1.4-0/inputdrivers/:/mslib/DLNA:/applications/Vudu/lib:/mslib/TLS

# Prepare once. Use a fresh name if the source changes.
./ffremux -nostdin -n -v error -i "$mp4" -map 0:v:0 -c:v copy \
  -bsf:v h264_mp4toannexb -f h264 equinox-usb.264 || exit 1

# Repeat from here with the same prepared file and environment.
LD_PRELOAD=/mslib/libmmsdk_porting.so:/mslib/libcrypto.so:/mslib/utopia/libapiPNL.so:/home/chiq/pip/omxshim.so \
  ./omxprobe-pip 2 equinox-usb.264 2 1280 720 300 4 3>&1 >omx-full.log 2>&1 |
  ./tvmp4mux-pip "$mp4" 1280 720 30 --video-stdin --audio-duration 10 2>mux-full.log |
  ./pipplay --x 0 --y 0 --width 1920 --height 1080 --opacity 204 >gpu-full.log 2>&1
grep -E 'decode summary|cleanup wait loaded|OMX_FreeHandle|OMX_Deinit' omx-full.log
tail -3 mux-full.log
grep 'PIPLAY exit' gpu-full.log
```

Keep `3>&1` before the log redirections: fd 3 carries pixels, while
vendor messages go to the log. A successful pipeline exit only reports
the last process. Verify decoder cleanup separately. For the successful
short run, `fill=301` included one empty end-of-stream callback.

## Why the image improved

- Submit Annex B at byte zero. The proposed 32-byte prefix truncated input.
- Use the uncached stream mapping and the cached framebuffer mapping
  expected by the stock detiler. A full buffer length alone did not prove
  that any pixels were copied.
- Feed at most one access unit per iteration and limit outstanding pictures
  to 12. The earlier loop starved output handling and produced macroblocks.

The splitter assumes one VCL NAL per picture. Long playback, arbitrary MP4
inputs, and synchronization remain unvalidated. See the
[OMX investigation](../../analysis/video_decoding/OMX_IL.md#105-first-verified-avc-pixels-dec-26-2026)
for the mapping details and failure history.

## How the hardware path was isolated

1. **Separate decoding from display.** The stock MMPlayer display path
   reconfigures the main scaler. Keeping the logical HDMI input selected
   did not preserve its picture. Instead, open `OMX.MS.AVC.Decoder` in a
   separate process and let the existing DirectFB window composite the
   result. The process-local shim reports no DIP MFDec support so the
   decoder does not need to initialize XC to query this capability.
2. **Check lifecycle before input.** Resolve the vendor libraries, initialize
   MsOS, MPool, MMIO and Utopia, then set `OMX.MS.index.ThumbnailMode`
   (`0x7f100000`) to 2. Check both ports. The normal descriptor is 632
   bytes; the tested planar output is 1280 x 720 x 3/2 = 1,382,400 bytes.
   Request Idle, allocate five inputs and four outputs, wait for Idle,
   enter Executing and queue the output buffers. Check teardown with no
   input, then with one picture, before attempting a sequence.
3. **Follow ownership, not just return codes.** `EmptyBufferDone` means
   OMX returned an input buffer, not that a picture exists. Tracing our
   own process showed successful `MsVdecPushInQueue` and `MsVdecDecode`
   calls while `MS_GetNewFrame` still returned zero. Inspecting the ES
   copy showed why padding the start and keeping the same length was
   wrong. Separately, the detiler could return without writing pixels
   if either cached plane translation failed. Check actual bytes before
   requeuing each output. Never pass a physical address directly to GLES.
4. **Keep the consumer in the loop.** The producer writes a complete
   picture before returning its buffer to OMX. A slow muxer can block this
   write. The 12-picture bound limits input lead; it is not a guarantee
   that a stream with dropped pictures will drain. The muxer prebuffers
   250 ms of video and targets 170 ms of additional audio lead. It emits
   CHP1 packets with synthetic video PTS and sample-count-based audio PTS.
5. **Check every exit.** Drain until an EOS output (possibly empty), then
   request Idle and Loaded, free the buffers during the Loaded transition,
   free the handle and deinitialize OMX. A pipe EOF from a crashed producer
   can still lead to normal muxer and player exits.

## Instrumented builds and interpretation

From the repository root, with the local soft-float build environment:

```sh
(cd tools/dfbtest && ./build_sf.sh /tmp/omx-instrumented ../pip/omxprobe.c -lpthread -ldl -lgcc)
arm-linux-gnueabihf-gcc -O2 -static -s -Wall tools/pip/tvmp4mux.c -o /tmp/mux-instrumented-arm
tools/pip/build_pipplay.sh /tmp/pipplay-instrumented
```

These builds are separate from the original on-TV measurements. They
require the same shim and remuxed input. The logs stay separate from pixel
and audio data. Use fresh log names for each run. Monotonic timestamps
are local to the TV boot; divide probe microseconds by 1000 to align them
with muxer and player milliseconds. Do not compare PTS to wall time.

| Log | Measurement | Interpretation |
| --- | --- | --- |
| `omx-full.log` | `OMX_FIRST`, `OMX_PIPE`, `OMX_STATS` | Startup from the feed loop, time between dequeued pictures, pending high-water mark, and fd 3 write times. Gaps include consumer stalls, not just VDEC time. Pipe samples every 30 pictures and on writes over 50 ms. |
| `mux-full.log` | `MUX_VIDEO`, `MUX_STATS` | Queued complete pictures including the current one, queued PCM bytes, schedule lateness before emission and time writing CHP1. Audio samples count stereo sample frames. A long write suggests downstream backpressure. |
| `gpu-full.log` | `PIPLAY_STAGE`, `PIPLAY_STATS` | Last draw's upload/render/swap timings, mean and maximum draw wall time, min/max video PTS minus clock, and number of frames using the monotonic fallback instead of ALSA. Negative delta means late video; the player drops below -500 ms. |

For example, correlate a large OMX gap with fd 3 writes first. If those
writes also stall, inspect the muxer's output writes and player draw
times before attributing the gap to the decoder. At 30 fps the frame
budget is 33.3 ms. These timings overlap; do not sum them as serial costs.

## Offline verification

Use the exact MP4 that produced the Annex-B file. Pull the decoder log
through `tvctl.py get` and run on the host with FFmpeg and ffprobe:

```sh
python3 tools/pip/check_omx_trace.py omx-full.log first-of-the-year-clip-30s.mp4 --frames 300
```

The checker decodes a reference **on the host only**, preserving frame
order without duplicating pictures. It checks the index, length, corruption
flag and per-picture sampled hash, then requires EOS, input completion
and successful teardown markers. It returns nonzero on incomplete traces.
The expected count must come from the requested test, not from the last
logged picture. Reference checks do not validate the panel or speakers.

Replay results: `300/300` matches and complete teardown for fullscreen;
`691/899` matches and missing EOS/cleanup for the interrupted windowed run.
The crash dump showed a `free` path, not enough evidence to identify the
allocation responsible. The instrumentation does not fix that crash.

## Fullscreen 1080p performance investigation (Dec 26 late)

Controlled measurements with `--gpu-test` and instrumented binaries:

| Configuration | fps | upload ms/frame | render ms/frame |
| --- | --- | --- | --- |
| 1080p fullscreen, original single textures | 18 | 47.8 | 1.2 |
| 1080p fullscreen, uploads skipped entirely | 37 | 0 | 21.0 |
| 1080p fullscreen, ping-pong texture sets | 36 | 8.2 | 13.3 |
| 1080p source in a small 640x360 window | 74.8 | 6.8 | low |

Conclusions:

- The hardware decoder is not the limit: it decoded all 1798 frames of
  the 1080p60 clip with zero errors, spending most of the elapsed time
  waiting on pipe backpressure.
- The limit is the graphics-plane memory path: updating the texture the
  GPU is still sampling serializes upload behind render completion.
  Alternating two texture sets per frame (`texture_set` ping-pong in
  `renderer_egl.c`) restores overlap and doubles throughput.
- Even with zero uploads, fullscreen rendering caps near 37 fps, so
  1080p60 cannot be presented at full rate on this path. 720p fullscreen
  and 1080p at half rate (30 fps) fit the budget.
- The redundant per-frame fullscreen `glClear` was removed when the
  viewport covers the whole window; no measurable gain by itself.
- Per-pixel-alpha window caps (`DWCAPS_ALPHACHANNEL`) are now only
  requested when opacity is not 255; no measurable gain either.
- `omxprobe` flag bit 0 decimates output to half rate (even frames only)
  for clean 30 fps presentation of 60 fps content. First 30 fps test
  produced no frames at all (fill=0 after 12 inputs) — unresolved;
  verify VDEC state after interrupted runs before retrying.
