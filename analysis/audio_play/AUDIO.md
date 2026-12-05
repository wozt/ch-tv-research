# AUDIO — playing sound on the TV speaker

Verified working 2026-12-01: a sine beep through the top speaker.

## What exists on the TV

- ALSA card 0 only: `MStarMADNo00` ("MStar-MPEG-Audio-Decoder-No_00"),
  8 PCM devices (`/proc/asound/pcm`): `mad_pcm` 00-00..00-07, mixed
  playback/capture. Speaker playback = `hw:0,0` (pcm0p) — verified.
- `/mslib/libasound.so.2.0.0` (alsa-lib) + gst-alsa plugin +
  `libgstaudio-0.10` in `/mslib/gstreamer-0.10/`.
- `/mslib/gstreamer-0.10/bin/gst-launch-0.10` exists on the TV.
- `libaudiomanager.so` / `libaudiomanagerservice.so` = MStar routing
  layer used by stock apps; NOT needed for raw ALSA playback.

## Working recipe (verified)

```sh
export LD_LIBRARY_PATH=/mslib:/mslib/gstreamer-0.10
export GST_PLUGIN_PATH=/mslib/gstreamer-0.10
export GST_REGISTRY=/tmp/gstreg.bin
/mslib/gstreamer-0.10/bin/gst-launch-0.10 \
    audiotestsrc wave=sine freq=440 \
    ! audio/x-raw-int,rate=48000,channels=2 \
    ! alsasink device=hw:0,0
```

- Pipeline reaches PLAYING; ~3 s sine @440 Hz heard on the speaker.
- Some plugins fail to load (missing `libMMAPInfo.so`, `libdrvMVOP.so`)
  — harmless warnings, core elements + alsasink are fine.
- gst-launch startup takes ~1-2 s (plugin scan) — ok for beeps,
  keep one pipeline alive for low-latency/key-click sounds.

## Output devices (verified 2026-12-01)

All on card 0 (MStarMADNo00, mad_pcm). Playback-capable:

- `hw:0,0` (pcm0p) — SOUND, but appears MONO/SUMMED: hard-panned
  L-only / R-only tests are indistinguishable. Probably a mixed
  down output (or the MAD test path).
- `hw:0,1` (pcm1p) — SOUND, TRUE STEREO confirmed: 10 s L-only then
  10 s R-only 440 Hz test gives clearly different sides. This is
  the right device for speaker playback.
- `hw:0,2`, `hw:0,3` — do NOT exist for playback ("No such file").
- Remaining nodes are capture-only.
- Driver logs "Target channel mode is 2" @48 kHz for stereo input.
- TVOS volume DOES apply to this path (verified: lowering remote
  volume reduces our playback level).

## MP3 playback (verified)

TV ships `libgstmad.so` but `libmad.so.0` was missing → we compiled
it ourselves (libmad 0.15.1b, ARM soft-float, `-DFPM_ARM -DFPM_DEFAULT`,
`-nostdlib -shared`, linked against TV libc-2.18) and pushed it to
`/Customer/libmad.so.0` — add `/Customer` to LD_LIBRARY_PATH.

Working MP3 pipeline (~8 s verified, full 3:38 track played):

```sh
export LD_LIBRARY_PATH=/Customer:/mslib:/mslib/gstreamer-0.10
export GST_PLUGIN_PATH=/mslib/gstreamer-0.10 GST_REGISTRY=/tmp/gstreg.bin
/mslib/gstreamer-0.10/bin/gst-launch-0.10 \
    filesrc location=/Customer/track.mp3 ! id3demux ! mp3parse ! mad \
    ! audioconvert ! audioresample \
    ! audio/x-raw-int,rate=48000,channels=2 \
    ! alsasink device=hw:0,1
```

- Parser element is `mp3parse` (NOT `mpegaudioparse` — that's the
  plugin .so name).
- WAV equivalent (no decoder needed): `filesrc ! wavparse !
audioresample ! audioconvert ! audio/x-raw-int,rate=48000,channels=2
! alsasink device=hw:0,1` — `audioresample` is REQUIRED (wavparse
outputs 44100 Hz, audioconvert does not resample).
- `decodebin` does NOT work for mp3 (no autoplug of mad+parse).
- Files on TV for testing: /Customer/skrillex.mp3, skrillex_6s.wav,
  skrillex_full.wav, stereo_test*.wav, left10.wav, right10.wav.

## Dead end: direct libasound from our own binaries

`tools/audiotest/audiotest.c` links the TV's `libasound.so` and crashes
inside `snd_pcm_open` on ANY device (even `default` with a minimal
`ALSA_CONFIG_PATH`):

```
Inconsistency detected by ld.so: dl-minimal.c: 136: realloc:
Assertion `ptr == alloc_last_block' failed!
```

- Not config-related (minimal asound.conf reproduces it).
- Probably libasound's internal `dlopen`/TLS usage hitting our
  `-nostdlib` `_start` shim (tvstart.c) — DirectFB apps survive because
  they never dlopen through the same path, or gst binaries bring their
  own full crt startup.
- Workaround used instead: gst-launch-0.10 (stock binary, correct init).
- If revisited: either fix our crt startup (proper TLS/init_array) or
  skip libasound and write raw `/dev/snd/pcmC0D0p` ioctls.

## Files

- `tools/audiotest/audiotest.c` + `build.sh` — direct-ALSA probe
  (crashes on TV, kept for reference / future raw-ioctl rewrite).
- `/Customer/minalsa.conf` — minimal ALSA config test file.
- Deployed: `/Customer/audiotest` (69072 B, ELF ARM soft-float).

## MP3 decode quality problem + two paths (2026-12-01, evening)

Symptom: `mad` (libmad) playback works but STUTTERS on 192 kbps —
libmad is precise-but-heavy, ~20-25% CPU on gst-launch alone on this
loaded system (load ~8.5), not enough headroom. 128 kbps is slightly
better but still rough.

### Path A — hardware MP3 decode via MAD DSP (WORKS, glitches TBD)

Probe: `tools/audhw/audhw.c` (build: `bash build.sh` in tools/audhw,
push to `/Customer/audhwN`, run via a runner .sh that LD_PRELOADs
**all** `/mslib/utopia/*.so` — a subset crashes `libapiXC.so` on
`g_IPanel`). Full ~3.5 min track decodes in real time; `okFrmCnt`
climbs ~33 fps, `errFrmCnt=0`, PCM ring fills with real audio.

#### THE key discovery — DSP bus address vs CPU physical

All addresses returned by `CheckInputRequest`/`GetCommAudioInfo` are
**DSP bus addresses**, not CPU physical. Translation (found via
`HAL_DEC_R2_Get_SHM_INFO2` → `MsOS_PA2KSEG1`/`MsOS_PA2BA`):

```
cpu_phys = dsp_addr + 0x20000000        # MsOS_PA2BA
```

Writing via `/dev/mem` at the raw DSP address silently fails (reads
back 0xDEADBEEF). Writing at `+0x20000000` works — that region is
real RAM (and writing garbage there once soft-rebooted the TV —
be careful).

#### Working init sequence (mode `uboot`)

```
MsOS_Init -> MDrv_MMIO_Init -> MDrv_MMIO_GetBASE(&b,&s,0x0102)
-> DIPOpen -> WritePreInitTable
-> SetDspBaseAddr(0/1/2, 0, GetDspMadBaseAddr(...))  # 0x7ca0000 x2, 0x7040000
-> [MMIO volume snapshot — see below]
-> MApi_AUDIO_Initialize()
-> output routing: SetInputPath(0,DVB_INPUT->MAIN=4),
   SetInternalPath(4, 0..5)   # INTERNAL_PCM -> AUOUT0-3/SPDIF/I2S
-> MDrv_AUDIO_DecoderLoadCode() -> SetSystem(MSAPI_AUD_DVB_MP3=5)
-> volume restore/apply (see below)
-> MApi_AUDIO_MM2_initAesInfo(AU_DEC_ID1)
-> U-Boot DEC1 sequence:
     SetCommand(STOP); sleep 30ms          # STOP needs settle time
     SetCommAudioInfo(DEC1_BufferAddr=0x0A, 0x210000, 0)  # reset ES ring
     SetCommAudioInfo(MMFileSize=0x05, cls, 0)            # see below
     SetCommand(PLAYFILE=5)   # or PLAYFRAME=9 for ES stream mode
     SetCommAudioInfo(DEC1_MMTag=0x0B, 1, 0)
     MApi_AUDIO_SendIntrupt(0 /*DSP_DEC*/, 0xE0)
```

Feed loop (real-time, paced by the decoder):

```
MApi_AUDIO_CheckInputRequest(&waddr,&wbytes)   # classic path -> DEC1 ES
if req:  cpu = waddr + 0x20000000
         mmap /dev/mem at cpu, read() file bytes into it
         MApi_AUDIO_SetInput(); MsOS_FlushMemory()
EOF: pad final partial wbytes block with zeros, then
     MApi_AUDIO_FileEndDataHandle(0); MApi_AUDIO_FileEndNotification()
drain: poll GetCommAudioInfo(ADEC1_pcmBuf_level=0x83) until <=0
```

- Skip ID3v2 first: seek to first `0xFF 0xEx` frame sync before feeding.
- Zero the whole ES ring (DSP 0x7eb0000-0x7ecffff = CPU 0x27eb0000,
  128 KB) **and the whole UNI_PCM ring** (Get_UNI_PCM_Base=0x40 /
  Size=0x41, CPU = base+0x20000000, ~1 MB) BEFORE the PLAYFILE/IRQ —
  kills stale audio from previous runs/TV audio.
- `MMFileSize` (info 0x05, enum FILE_SIZE) is a **size class**, not
  bytes: 64KB=6, FILE_SIZE_256=7, FILE_SIZE_512=8. It controls request
  granularity: cls=6 -> 64 KB requests dumped at once (ring wraps,
  glitches); cls=7 -> **2048-byte requests** paced by the decoder
  (clean streaming). Use cls matching st_size.
- DEC1 ES ring: BufferAddr offset 0x210000, two 64 KB slots at DSP
  0x7eb0000/0x7ec0000 alternating.

#### Volume — SOLVED (stock API chain replicated)

T3 output paths are 0x30-0x35 (AUOUT0..SPDIF). `Initialize` /
`DecoderLoadCode` reset their regs to ~0xc00 (loud).

**What does NOT work**: snapshotting the raw T3 volume regs
(0x2d00-0x2d0b @ audio_base+0x25A00) before init and writing them back
after `DecoderLoadCode`. The pre-init register contents do not reflect
the volume the system actually programmed through the driver stack —
result: playback louder than the TV setting.

**What works**: replicate the stock chain's final step exactly.

Stock chain (TVOS=1, `MSrv_SSSound::SetVolume` →
`mapi_audio_customer::SetAbsoluteVolume`):

```
UI volume (0-100, = tbl_SoundSetting.Volume in user_setting.db)
  -> NLA curve EN_NLA_VOLUME for current input source
     (default = LINEAR {0,25,50,75,100} = identity;
      verified in libmsrv_system_database.so m_stDefaultNLAtbl /
      m_stDefaultAtvNLAtbl — 144-byte MS_NLA_SETTING per input source,
      cusdata may override via LoadCusdataNLA)
  -> u8Volume[percent] table (mapi_audio_customer.cpp)
  -> MApi_AUDIO_SetAbsoluteVolume(path, int=u16>>8, fra=u16&0xFF)
  -> ioctl -> kernel -> DSP
```

`audhw` argv[4] = UI volume percent 0-100 (`-1` = legacy MMIO restore,
deprecated). With arg>=0 it calls `MApi_AUDIO_SetAbsoluteVolume` +
`SetMute(0)` on **all** paths 0x30-0x35 (speaker path is board-defined;
monet SDK uses AUOUT1=0x31). Readback via `HAL_SOUND_GetAbsoluteVolume`
then shows e.g. `0x3a00` = `u8Volume[6]` on every path — identical to
what the stock stack programs, and remote vol keys keep working live.

Note `u8Volume` is steep at the bottom: percent 1 -> 0x4700,
6 -> 0x3A00, 50 -> 0x1402, 100 -> 0x0C00.

#### Still open

- VALIDATED 2026-12-03: full-track playback of clair.mp3 (9.1 MB,
  ~10 min) via runaudhw.sh auto volume — fed=100%, okF=13079, errF=0,
  clean self-exit (DECCMD_STOP + ExitAudioSystem), no leftover process.
- `audhw` argv[5] = max duration seconds (0 = whole file); exits by
  itself with DECCMD_STOP + ExitAudioSystem. SIGTERM/SIGINT/SIGHUP also
  trigger the same clean early-stop path (no FileEnd, ~1.5 s drain).
  NEVER kill audhw mid-play externally — that left the MAD DSP in
  PLAYFILE state and froze the TV (2026-12-03 incident).
- Audio glitches: ~0.5 s stale fragment at start (reduced from ~2 s by
  full-ring zeroing), random mid-track skip. (The "tadadada" heard at end of
  Clair de Lune playback was the music itself, not a glitch.)
  ES feed is complete (`fed`=file size, `okF`≈all frames, `errF`=0,
  pcm drains to 0). Suspects: decoder bit-reservoir on ring wrap,
  residual PCM mid-ring, EOF padding semantics.
- Ghidra project `/home/wozt/ghidra-projects/utpa2k` has utpa2k.ko
  analyzed (10 MB, not stripped — kernel-side ioctl handlers
  AUDIOIoctl/AUDIO_adp_Ioctl decompilable on demand).
- libapiAUDIO.so decompiled output:
  `/home/wozt/ghidra-projects/audiodsp/decomp_libapiAUDIO.so.txt`
  (all MApi_AUDIO_* are thin UtopiaIoctl proxies — real logic is in
  utpa2k.ko / libdrvAUDIO.so).

### Path B — mpg123 software decode (WORKS, playback TBD)

`tools/mpgdec/`: libmpg123 1.32.5 cross-built soft-float
(tools/mpgdec + /tmp/mpg123-1.32.5 build tree). Decodes
skrillex_128b.mp3 (~60 s) to correct s16 stereo 44.1 kHz PCM fast
(NEON paths enabled). Remaining: glitch-free playback — gst WAV chain
stalled once (audioresample too slow under load?), retry with shorter
clips / direct /dev/snd writer / mpg123 own output module.

## Volume — final model (2026-12-01, updated)

- Disable AGC: `MApi_AUDIO_EnableAutoVolume(0)` right after SetSystem —
  otherwise the DSP auto-leveler pumps gain up on quiet MP3s (sounded
  like "volume stuck at 100").
- Stock volume path: remote → AudioManagerService → MSrv_SSSound::
  SetVolume → NLA curve (linear by default) → u8Volume[percent] →
  MApi_AUDIO_SetAbsoluteVolume(path,int,fra). Speaker path is
  board-defined (AUDIO_T3_PATH_* 0x30+); read back with
  HAL_SOUND_GetAbsoluteVolume.
- UI volume source of truth: `tbl_SoundSetting.Volume` in
  /Customer/user_setting.db (SQLite, 0-100 scale — matches OSD).
  `tools/audhw/getvol` reads it live (libsqlite3, read-only open);
  runaudhw.sh vol arg "auto" (default) uses it, explicit 0-100 or -1
  overrides.
- DO NOT restore raw T3 MMIO regs — they don't carry the effective
  volume. Always go through MApi_AUDIO_SetAbsoluteVolume.
- Optional recalibration: inject KEY_VOLUMEDOWN(114)+KEY_VOLUMEUP(115)
  into /dev/input/event0 ~15 s after decoder load — stock stack
  re-applies its own volume over the shared regs (net-zero change).
