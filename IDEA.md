# IDEA.md — Custom userland layer for the CHiQ U43H7L

Long-term vision: a real "distribution" experience on the TV — custom
launcher, native apps (games, emulators, tools), while KEEPING the stock
TV functions (3x HDMI inputs, tuner, OSD menus, remote).

## What cannot be replaced (and does not need to be)

- Kernel + drivers: HDMI capture, tuner, audio, WiFi — all in the
  kernel/mslib, already working, signed partitions anyway.
- `chicken` (Jarves/MSystem): the vendor compositor + TV UI — sources,
  tuning, OSD, remote handling. Killing it means re-implementing all of
  that through the proprietary MStar APIs — weeks of RE work.

## Target architecture: custom layer on top of the intact base

```
kernel + mslib + chicken (untouched — keeps HDMI, tuner, menus, remote)
        |
        +-- /Customer (persistent, ours)
              +-- FastLogo.sh   = our init hook (already in place)
              +-- launcher      = custom DirectFB app (missing)
              +-- apps          = ARM binaries (games, emulators, tools)
              +-- net/persist   = vendor block, services
```

## Missing pieces (gap list)

1. **Launcher/UI** — the main missing piece:
   - ilixi compositor, or a custom LiTE-based app, or minimal custom UI
     (DFB/EGL mechanics already proven at 60 fps on DLID1).
   - Runs on DLID1 under the chicken OSD.

2. **Input arbitration** — the delicate point:
   - Remote keycodes go to the system; chicken consumes them.
   - Our apps must read `/dev/input` WITHOUT stealing keys from chicken,
     or a "custom mode" where our launcher grabs keys and calls MStar
     APIs itself (`SetInputSource`, volume — already used via WebUI).

3. **Packaging pipeline** — a distro needs app deployment:
   - ARM build -> push to `/Customer` or `/applications` (check free
     space on each partition).
   - App manifest format (script/binary + icon + metadata for launcher).

4. **Audio** — never verified: ALSA -> HDMI out. Check libasound in
   rootfs and test a beep.

5. **Persistence/startup** — `FastLogo.sh` is already our init hook;
   extend it into a real custom rcS (service ordering, launcher autostart).

6. **TV mode vs custom mode** — two philosophies:
   - HYBRID (recommended): chicken keeps sources/menus, our launcher
     coexists -> HDMI + native TV menus preserved 100%.
   - REPLACEMENT: kill chicken, our UI does everything via MStar APIs —
     the real "distro" but requires re-implementing tuning/EPG/OSD.

## Verdict

A real Buildroot/Yocto-style distribution = NO (signed kernel, MStar
blobs, chicken dependency). A complete "custom userland layer" = YES —
~60% of the infrastructure already exists: init hook, SSH/bindshell,
working ARM binary, 60 fps layer, network block.

## Suggested roadmap

1. Minimal launcher (icons -> launch our apps) proving custom menu
   coexists with chicken.
2. First real app: Doom (id Tech 1) — proves game loop, input, audio,
   60 fps rendering on DLID1.
3. Emulators (snes9x/GBA trivial, PCSX-ReARMed PS1 next).
4. Video pipe: PC ffmpeg -> h264 -> TV GStreamer/OMX decode -> DFB
   surface (also covers desktop streaming + local playback).
5. X11-on-TV via Xvfb + framebuffer->DFB bridge (~30 fps, real desktop)
   or ilixi/LiTE if a maintained UI is preferred over custom.

## Dead ends confirmed (do not retry blindly)

- Wayland: no DirectFB/DRM backend on this platform — dead end.
- XDirectFB: exists but abandoned since ~2007, only if X11 apps needed.
- Xvfb+bridge: feasible but software-rendered, ~20-30 fps at 720p.
- Sunshine/Moonlight: best quality but needs VAAPI-class decoder —
  our VDEC is MStar OMX, would need custom client work.
