# TASK: unified MP4 PiP player (video+audio sync, single binary)

## Validated state (2026-12-26 evening, LIVE on real TV)
- `pip --gpu-test --raw-i420 -` streaming over ssh: **19.4fps cpu 5.8% on real TV over HDMI3** — user confirmed visually.
- `pip --gpu-test --raw-i420 /home/chiq/pip/chiq-test-640x360-10s.i420 --loop` plays test video fine.
- Emulator fix b0fffe6 (client-memory vertex arrays) was required — done, pushed.
- CLEAN EXIT still missing: killing pip leaves artifacts/black window; implement proper teardown (egl destroy, window destroy, DirectFB release) + SIGTERM/SIGINT handler.

## Software implementation status (2026-12-26)

A local-TV software MP4 pipeline is now validated: USB MP4 -> on-TV static
ffmpeg decode -> `tvmp4mux` paced CHP1 mux -> `pipplay` GLES/ALSA playback.
It is not a single executable and it is not hardware decode, but it is real
local MP4 playback with synchronized audio. Measured results, commands,
quality tradeoffs, and current limitations are documented in
`tools/pip/SOFTWARE_PLAYER.md`.

## GOAL
Single binary `pipplay` (extend tools/pip): plays an MP4 file (or network stream) with video AND audio in sync, video in the PiP overlay window, **audio to TV speakers by default**.

## Constraints / facts
- No ffmpeg on TV; cross-build static or use libav* — heavy. BETTER: decode on the HOST with ffmpeg, stream BOTH raw I420 video + raw PCM audio interleaved over ONE ssh/tcp pipe with timestamps; TV-side player just presents. Host-side protocol = simple, TV-side = thin. This matches the validated 19fps streaming path.
- Alternative harder path: full on-TV decode with static ffmpeg build.
- Audio output: TV speakers default. audhw currently broken at startup: `symbol lookup error: /mslib/utopia/libapiXC.so: undefined symbol: g_IPanel` even with full stock LD_LIBRARY_PATH — needs LD_PRELOAD of panel lib or rebuild/link fix. pip-audio.log (Dec research) shows MP3→PCM decode worked (mad/auddec path, okF=383) but pcmW=0 pcmOut=0 — PCM never reached hardware output. MUST reverse how tvos feeds UNI_PCM/ADEC1 to speakers. Check tools/pip/audio research files, analysis/audio_play/ docs.
- A/V sync: presentation timestamps in the stream protocol; audio is master clock (continuous), video frames dropped/duplicated to match.
- Language: repo files in ENGLISH.

## Architecture proposal
```
host: ffmpeg -i in.mp4 → demux+decode → muxed pipe protocol:
  [MAGIC][type][pts_ms][len][payload]  type=video-i420|audio-pcm-s16le-48k|eos
tv:   pipplay reads stdin/tcp, feeds existing GLES2 I420 renderer (video)
      + audio writer thread (PCM → UNI_PCM/ADEC path from audhw research)
```
Then iterate: reduce ssh overhead with raw TCP listener on TV if needed.

## Emulator-first rule
Test everything in ch-emulator QEMU first (boot62 env), real TV only after.
