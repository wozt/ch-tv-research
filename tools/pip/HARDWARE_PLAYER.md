# Hardware PiP on HDMI3 - CHiQ U43H7L

## Dec 27 follow-up: allocator binding and direct MP4 playback

The earlier lazy-binding explanation is superseded. The TV uses glibc
2.18. `LD_DEBUG=bindings` on the previous probe (even with `-z now`)
showed **malloc, calloc, realloc and free bound to /lib/ld-linux.so.3**.
The soft-float link put the loader before libc. Its weak bootstrap
allocator is not a general-purpose heap: realloc expects the last block.
This can fail even without concurrent lazy resolution. Neither an 8-AU
warm-up nor immediate binding of the executable fixed playback. The
warm-up is no longer used.

`build_sf.sh` now links libc before the loader. All four bindings were
verified on the TV against `/lib/libc.so.6` with the usual preload,
`LD_DEBUG=bindings` and `./omx-inst 2 /nonexistent/no-video` (intentional
input open failure before VDEC). Never enable binding traces during playback.

Build from the repo root into a fresh directory, not over tracked binaries:

```sh
out=$(mktemp -d)
tools/pip/build_hardware_player.sh "$out"
```

Use the resulting `omx-inst`, `mux-inst`, `pipplay-fast` with the current
`pip-video.sh`, existing `omxshim.so`, `ffremux` and audio `ffmpeg`.
The probe alone uses `-z now`; do not export `LD_BIND_NOW`. The mux ends
when stdin video drains, rather than playing audio under a frozen overlay.
Confirm `OMX_STATS eos=1`, matching decoded/input counts, successful Idle,
Loaded, FreeHandle and Deinit, `MUX_STATS`, and `PIPLAY exit` separately.
The input rate now drives pacing and timestamps. Opaque 1280x720 windows
with 1280x720 input allow 60 fps. Other configurations use a 30 fps cap.
`PIP_MAX_FPS=30` or `60` overrides presentation only, not decode. Do not
infer presentation throughput from the declared frame rate; compare shown
frames to elapsed time and check A/V lag.

Target commands (run one at a time from `/home/chiq/pip` via `tvctl.py exec`):

```sh
./pip-video.sh blackpink-hylt-720p30-24m.mp4 0 0 1920 1080 242
./pip-video.sh /home/chiq/pip/pip-test-native60.mp4 320 180 1280 720 255
```

| Test | Decoder | Player |
| --- | --- | --- |
| 720p30 USB reference, fullscreen, original renderer | 5503/5503, EOS, 184.00 s | 5503 shown, 0 dropped, worst A/V delta -352 ms |
| Same, renderer rebuilt with libc first | 5503/5503, EOS, 183.92 s | 5503 shown, 0 dropped, worst A/V delta -267 ms |
| 720p60 excerpt, native opaque window | 1802/1802, EOS, 30.12 s | 1802 shown, 0 dropped |
| 720p60 full clip, native opaque window | 10922/10922, EOS, 182.11 s | 10922 shown, 0 dropped, A/V delta -51 to +125 ms |
| 720p60 excerpt, fullscreen at 30 fps | 1802/1802, EOS, 30.35 s | 901 scheduled and shown, 0 dropped, A/V delta -81 to +116 ms |

All reached Loaded, FreeHandle and Deinit with zero OMX errors.
The first run's shell audio warning was false: the last queued byte count
was zero but 8,807,236 audio sample frames were emitted. Check cumulative
`MUX_STATS audio_samples` instead.

Do not enable DirectFB `DWOP_SCALE` to stretch a 720p surface to fullscreen:
that experiment presented only 725 of 1802 frames at a 60 fps target.
The raw two-frame loop benchmark measured 30.3 fps with window scaling,
40.6 fps with ordinary GLES fullscreen and 132.5 fps at native size. These
are application throughput measurements, not physical panel refresh rates.

## Historical measurements (before the allocator fix)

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

## Vendor decoder stability: the burst-feeding race (2026-12-27)

After the ping-pong milestone, long playback was unreliable: the probe
segfaulted mid-stream with the crash inside the vendor OMX worker thread
(`ld-2.18.so` memcpy/free, corrupted registers - heap corruption). A full
day of bisection established:

- Crash probability scales with input submission burstiness, not with the
  stream, the fps, the bitrate or the encoding parameters (all bisected:
  identical x264 settings crash on one file and survive on another, and
  the same file crashes or survives depending on run conditions).
- Every printf/scan removal made things WORSE, not better: the accidental
  per-frame logging throttled input submission, hiding the vendor race.
  This is a classic heisenbug - the 30 fps successes happened with the
  slow build, not because 30 fps is inherently safe.
- Once the decoder wedges, kernel driver tasks (`VDEC_EX_Task`,
  `DMS_SetMVOP_Task`) stay in uninterruptible D state and every following
  run degrades. They cannot be killed (kernel threads do not take
  signals, even as root) and `delete_module` hangs on the wedged threads -
  only a reboot recovers the VDEC.
- Frame timestamps must match the real input rate: they were hardcoded
  to 30 fps spacing (`fed * 33333`) which is wrong for any other rate.
  `omxprobe` now takes `fps_in`/`fps_out` arguments and performs rational
  frame decimation (accumulator pattern) when presenting high-rate
  content at 30 fps.

**Fix:** smooth the input submissions. `omxprobe.c` sleeps 2 ms after
every `EmptyThisBuffer` so the vendor ES path never receives bursts.
Do NOT reduce the input lookahead below ~12 frames - with B-frame
reordering the decoder needs that depth before it starts producing
output (lookahead 4 deadlocks: audio plays, video never starts).
Validation: skrillex-full-720p30.mp4 played end to end, 5841/5841
frames shown, 0 dropped, 0 OMX errors.

Operational rules:

- `pip-video.sh` kills leftover pipeline processes at startup and on exit
  (crashed runs otherwise hold the GPU/ALSA/decoder), extracts Annex-B
  into `/home/chiq/pip` (fast local storage; USB extraction slows startup
  enough to skew the mux clock), and cleans its temp file on exit.
- Never feed content faster than ~30 fps presentation in fullscreen:
  the graphics plane tops out at ~33 fps and needs jitter margin.
- If a run freezes mid-playback (probe dead), cold-boot before further
  testing; the VDEC does not recover on its own.
- Keep `/home/chiq/pip` small: old `.i420` test files and logs accumulated
  to 400 MB and filled the partition once (extraction failed mid-run).

## 2026-12-27 (evening) — streaming mp4 + linker race findings

### Streaming mp4 playback (WORKING)
The probe (`omx-inst`) now ingests Annex-B progressively from a fifo fed by
ffremux — no extraction file, constant memory for any duration, near-instant
startup. mp4 files play directly. Implementation: `sau_*` streaming AU
splitter in omxprobe.c (byte-exact vs the old batch splitter), bounded 8-deep
AU queue + input thread, fifo created with `mknod ... p` (busybox has no
mkfifo). ffmpeg build on TV lacks the pipe: protocol — use fifos, not stdout.

### The ld.so heap corruption (root cause candidate for OMX probe crashes)
Crash evidence: `ld.so: realloc assertion failed` — the dynamic linker's
internal allocator is NOT thread-safe. Lazy PLT resolution in concurrent
threads (vendor worker + main + input thread) corrupts it. Correlates with
bitrate: more calls/sec = more collision probability. Mitigation:
`LD_BIND_NOW=1` — but it exposes genuinely-undefined symbols in vendor libs
(libMStarSDK: Service*Env family, android::String8; libmmsdk_porting.so:
many C++ mapi symbols). Stubs for the Service*/String8 families are in
omx_shim.c. INCOMPLETE: more undefined symbols remain in libmmsdk_porting
(40+ _Z symbols; must only stub those not resolvable from the full preload
set — careful, wrong stubs interpose on real implementations).

### Known failure of the theory
Lazy binding cannot explain LATE crashes (frame 4000+, minutes in): each
symbol resolves once. Either a second mechanism exists, or vendor threads
keep hitting fresh code paths. OPEN.

### Bitrate survival map (single samples, noisy)
2.0/2.4 Mbps capped: full passes. 2.45+: mid-late death. 3.3+: early death.
6M: instant. All deaths cluster in vendor OMX worker; wedge vs segfault.

### LD_BIND_NOW bring-up progress (incomplete)
Preload chain now: libjpeg.so, libsqlite3.so, libmsrv_common.so +
stubs in omx_shim.c: ServiceGetEnv/SetEnv/SaveEnv/AddBootArgs/DelBootArgs/
InitializeEnv, android::String8 ctor×2/dtor, APM_RequestToRegisterEnv.
Remaining blockers (in order seen): MSrv_Network_Control symbols in
libmsrv_dvb.so, likely more after. NOTE: these libs are not functionally
needed by the probe — an alternative to endless stubs: keep lazy binding
but do a single-threaded warm-up decode of a few frames at process start,
resolving hot-path symbols before worker threads spawn. Untested.

### NEXT: decode watchdog (frame skip on stall)
If `presented` stalls >500ms while input remains, treat the in-flight frame
as poisoned: stop feeding it, flush/requeue input buffers, resume at next AU.
Cost: 1-2 skipped frames vs full freeze. Also pairs with the graceful-quit
SIGTERM path (committed) — kill -9 wedges VDEC kernel threads permanently.
