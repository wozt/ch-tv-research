# irserv — IR sniff+grab daemon, JSON key→program bindings (SOLVED 2026-12-01, JSON since 2026-12-02, SNIFF MODE since 2026-12-29)

> **2026-12-29 — SNIFF MODE (current).** The uinput proxy path broke: tvos
> classified `irserv-remote` as a generic keyboard and the
> `mst_InputDevice` keymap stopped producing MVK_* actions (every key
> collapsed to RC key 5 / wrong app launches). event0 injected directly
> kept working — so irserv now runs **ungrabbed**: tvos reads the real
> remote natively (stock key path always correct), and irserv only
> `EVIOCGRAB`s **while a bound program or PSO session runs** (stock
> muted, keys still reach overlays via `/tmp/irserv_key` + session
> socket). No uinput device, no keymap, no directfbrc bind needed.
> Sections below describe the OLD proxy architecture — kept for history;
> the "three hard-won facts" about tvos input scan still apply if the
> proxy path is ever revived.

How the CHiQ remote is hijacked for a custom overlay (mire/menu) while
tvos keeps working, and how function keys were fixed via a DirectFB
per-device keymap binding.

## Architecture

```
IR receiver ──evdev──> /dev/input/event0 "MStar Smart TV IR Receiver"
                            │ EVIOCGRAB (only irserv holds it)
                            ▼
                     /Customer/irserv (PID ~5779)
                            │ filters keys listed in
                            │ /Customer/irserv_keys.json (toggles a
                            │ program per key), forwards the rest
                            ▼
                     /dev/uinput -> /dev/input/event1 "irserv-remote"
                            │
                            ▼
                     tvos reads BOTH event0-grab? NO — grab starves
                     stock; tvos reads event1 (opened at boot scan)
```

- `tools/irserv/irserv.c` — static ARM binary, deployed `/Customer/irserv`.
  - `EVIOCGRAB` on event0 (exits if grab fails → single instance).
  - Creates uinput device named **`irserv-remote`** with a *sparse*
    EV_KEY bitmap (only the ~45 keycodes of the remote) + EV_MSC +
    EV_REP, so MSC scancodes are forwarded too.
  - Forwards EV_KEY/EV_SYN/EV_MSC/EV_REP verbatim, EXCEPT keycodes
    listed in the JSON bindings file (below): their press toggles the
    bound program (SIGTERM if running, else fork+exec) and all their
    events are swallowed. While ANY bound program runs, ALL keys are
    swallowed (stock muted) until it exits.
  - `mknod /dev/uinput` fallback if the node is missing (module
    autoloads on open); retries on event0/uinput open (~3 s).
  - Escape hatch: `killall irserv; touch /tmp/irserv.off`
    (flag persists until reboot; /tmp is tmpfs).

## JSON key bindings (`/Customer/irserv_keys.json`)

Flat JSON object, `"keycode": "command line"`. Key = evdev keycode
(decimal); value = command split on whitespace into argv (no quoting
support). The file is **re-read on every bound-key press** — edit it
live, no restart needed. Running children keep their pid across
reloads; a binding removed from the file has its child SIGTERMed.
Each child gets `LD_LIBRARY_PATH` (see `-l/--ldpath`, default covers
mslib/directfb/gstreamer) and its own log `/tmp/irserv_<keycode>.log`.
Missing file → built-in default `104 -> /Customer/dfb2i --time 0
--dlid 1`. `-j/--json` overrides the path, `-n/--dry-run` proxies
without launching.

| Button | Keycode | Current binding |
|---|---|---|
| Netflix | 104 | `/Customer/dfb2i --time 0 --dlid 1` |
| YouTube | 109 | same (placeholder — swap path) |
| Browser | 471 | same (placeholder — swap path) |
| Prime Video | 82 | same (placeholder — swap path) |

Note: bindings are per-key slots — two keys pointing at the same
binary spawn TWO processes. Give each app button its own binary.

Deployed copy mirrored in `analysis/oad_deploy/Customer/irserv_keys.json`

- Persistence: `/Customer/bootlogo/FastLogo.sh` starts irserv
  **first, no delay** (respawn loop, 3 s) — the uinput device must
  exist BEFORE tvos scans `/dev/input/event*` at ~3–4 s after boot.
  `sleep 1` was tried; final = launch immediately.

## The three hard-won facts

1. **tvos scans inputs once, very early (~3–4 s), and never rescans.**
   Only tvos (PID ~1308) holds evdev fds; chicken/appmgr do not.
   Killing tvos triggers a watchdog FULL reboot — no hot rescan.
   => the uinput device MUST exist before that scan. Late start =
   proxy writes into the void (verified: events arrive on event1
   but nothing reacts).

2. **Device name must be DISTINCT, not cloned.** With the uinput
   name = "MStar Smart TV IR Receiver" (exact clone), tvos opened
   only event0 (dedup by name?) and ignored event1. With
   "irserv-remote" it opened BOTH. Do not "fix" the name back.

3. **linux_input classifies by capability popcount**, not name:
   keyboard/mouse/joystick/usbir slots (DIDTF_*). Our device lands
   in a non-IR class → tvos treats keys as generic keyboard
   (KP1 → "types a 1") → function keys dead. mstarir claims ONLY
   event0 (first caps match, stops scanning).

## The fix: mst_InputDevice keymap binding

DirectFB core parses `mst_InputDevice[NAME]=/path/keymap` from
`/config/directfbrc` (config callback `FUN__mst_InputDevice`,
16 slots name→path). `libdirectfb_mstar_linux_input.so` loads a
per-device keymap via `dfb_input_load_physical_device_keymap`
for keyboard AND usb-ir classes — the file format is the
BTirkeymap one:

```
keycode 0x<linux_keycode_hex> = <DFB_SYMBOL_NAME> = 0x<MVK_keyid>
```

- Middle column = DFB symbol name — MUST be a real name from the
  `KeyIdentifierNames` table inside libdirectfb-1.4.so
  (digits `0`-`9`, `ENTER`, `UP/DOWN/LEFT/RIGHT`, `PAGE_UP/DOWN`,
  `KP_0..9`, `F1..F12`, plus TV names: `TTX`, `UPDATE`, `MIX`,
  `MTS`, `REVEAL`, `PIP`, `CHANNEL_RETURN`, `DIAL_NFLX`,
  `DIAL_YTTV`, `CUSTOM0..36`, `RED/GREEN/YELLOW/BLUE`, …).
  `UNKNOWN` is NOT valid — entries get rejected.
- Third column = MVK_* key id (same space as `/cusdata/config/ir/
  mufirkeymap`). Values pulled from mufirkeymap — see
  `analysis/input/ir_keymap.md` "Stock function names" table.
- BTirkeymap stock example: `/cusdata/config/ir/BTirkeymap`
  (bound to `MTKRC` = Bluetooth remote, same mechanism).

### Deployed files

| File | Role |
|---|---|
| `/Customer/irservkeymap` | 49-entry keymap (all remote buttons) |
| `/Customer/directfbrc` | stock directfbrc + `mst_InputDevice[irserv-remote]=/Customer/irservkeymap` |
| FastLogo.sh bind-mount | `/config` mounts AFTER FastLogo runs → retry loop `while ! grep -q " /config " /proc/mounts; sleep 0.1` then `mount --bind /Customer/directfbrc /config/directfbrc`, all before tvos DirectFBInit |

`/cusdata` and `/config` are read-only ext4 (CONFIG partition) —
hence the bind-mount trick; the keymap itself lives in writable
`/Customer`.

### Verified working (cold boot)

All keys through the proxy: digits, arrows, OK, vol/ch, menus,
apps (Netflix/YouTube/Browser/Prime), colors, media, SOURCE/TTX,
P.MODE, S.MODE, USB, I/II. Overlay toggles on Netflix button,
mutes stock while running, restores on exit.

## Dead ends (do not retry)

- **Sparse vs full KEY bitmap**: changed nothing for classification
  (popcount still lands same class). Sparse kept anyway (cleaner).
- **Cloning device name/bus/vendor/product**: broke everything —
  tvos dedups on name, only event0 survives.
- **Injecting into event0 via write()**: EVIOCGRAB filters
  injections too — dead end.
- **Waiting for tvos hotplug**: it never rescans; only cold boot.
- **mstar_networkir driver** (`/dev/shm/socket_server`): inactive
  on this firmware — abandoned.
- **`/dev/ir`**: kernel IR path used by appmgr KEYD thread +
  `/config/mufirkeymap` — SEPARATE from DFB input; tvos does not
  read it. UART spam "can not load keymap /config/mufirkeymap to
  MSTARIR device" is this unrelated path.
- **dfbinputs tool** (`tools/dfbtest/dfbinputs.c`): DFB client
  enumeration fails with "Create: Internal bug!" while tvos owns
  the DFB instance — cannot introspect live devices this way.

## Key facts for future work

- evdev nodes: event0 = real IR, event1 = irserv-remote
  (event2/3 appear transiently — other virtual devices).
- `tools/evcap` (ARM static) dumps EVIOCGBIT caps; irserv and
  event0 have IDENTICAL caps (`EV=100013`).
- UART log shows DFB debug via `direct_debug_redirect_to_tmpfile`.
- Build: `tools/dfbtest/build_sf.sh` (soft-float) for DFB clients;
  plain gcc freezes scanout. `tools/dfbtest/dfbinputs.c` = DFB
  input enumerator (works only when no other DFB master runs).
- webui input source: `python3 scripts/webui_raw.py <tv_ip>
  SetInputSource inputSource="hdmi 3"` (see analysis/video_decoding/HDMI3_RE.md).

## Interactive mire `dfb2i` (2026-12-01)

`tools/dfbtest/dfb2i.c` — clone of `dfbegl2` (rainbow + procedural
7-segment FPS) plus:

- resolution label next to FPS (`%dx%d`, 256x24 bitmap, scale 2)
- center panel 512x160: icon + key name + `KEY <n>` fed by irserv via
  `/tmp/irserv_key` (decimal keycode, polled every ~8 frames)
- launched via the JSON binding for key 104 (Netflix) in
  `/Customer/irserv_keys.json`; all keys still swallowed while it runs
- **verified on TV (Dec 1)**: every remote key updates the center panel
  (icon + name) correctly; orientation fixed per pitfalls below

Build/deploy:

```sh
cd tools/dfbtest && ./build_sf.sh dfb2i dfb2i.c \
  -ldirectfb-1.4 -lfusion-1.4 -ldirect-1.4 -lEGL -lGLESv2 -lz \
  -ldl -lpthread -lrt -lgcc_s
tvctl.py put tools/dfbtest/dfb2i /Customer/dfb2i.new
tvctl.py sh 'mv /Customer/dfb2i.new /Customer/dfb2i; chmod +x /Customer/dfb2i'
```

### Orientation pitfalls (verified on TV, do not regress)

- **Textures are sampled `(u, 1.0-v)`** in the fragment shader —
  `u` direct, `v` flipped. `(1-u,1-v)` mirrors text horizontally
  ("NETFLIX" -> reversed), plain `(u,v)` renders it upside-down.
  Shapes drawn by coordinates (triangle test arrow) confirmed `u`
  must NOT be flipped.
- **`font8x8_basic.h` is stored LSB-left**: `bmp_text` must test bit
  `(1<<col)`, NOT `(0x80>>col)`. MSB-first renders every glyph
  mirrored ("E" -> "Ǝ") while shapes stay correct — this is why the
  FPS counter is procedural seven-segment, not a texture font.
- The rainbow/FPS/panel-bg are procedural or symmetric, so only the
  text textures showed the problem.
