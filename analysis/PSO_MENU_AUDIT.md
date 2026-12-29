# PSO Menu on CHiQ M7322 - Phase A audit

This is a baseline and a proposed port, not a deployment record. No TV
configuration, input service, boot script or graphics process was changed.

## Source baseline

Local HEADs matched `git ls-remote <remote> HEAD` during inspection:

| Tree | Revision | Role |
| --- | --- | --- |
| ch-tv-research | `138c025a57edc1660e890f29b81fb4c884680927` | Independent public export (`public-repo`) |
| chiqtvhack | `42744c3c51d97061bb096f87bed12de7fa625503` | Working repository, deployment mirrors and private build inputs |
| proto-pso-menu | `e3116ec7db33f3e1cf13f167e38e99135d6a4ab4` | Upstream Meson project, 1.0.0-rc1 |

`git status -sb` and `git diff --stat` were clean in all three trees before
this report. The public and working copies of `tools/irserv/irserv.c` and
`tools/dfbtest/dfb2i.c` match. The public `analysis/input/irserv/FastLogo.sh`
is historical, **not** the installed hook. The private deployment mirror
matches the live script and bindings. Do not edit the generated public tree
as the source of truth. Future integration needs explicit publication rules
and a clean public-tree build test. Never export a TV sysroot or binary.

## What to port

| Upstream location | Finding |
| --- | --- |
| `meson.build`, `examples/tv-launcher/main.c:218-348` | `pso-tv-launcher` is a real executable target, not the demo and not an installed TV backend. It owns initialization, events, drawing, pacing and shutdown. |
| `demo/main.c`, `demo/menu.c`, `demo/preset.c` | Separate showcase. Do not use it as the launcher. |
| `src/app_runtime.c`, `include/pso_app.h` | Optional `pso-app` library with init/event/draw/shutdown callbacks, texture cache and integer preferences. It owns an SDL window; the launcher has not migrated to it. |
| `src/core.c`, `render.c`, `widgets.c`, `layout.c`, `ui_*.c` | Real SDL renderer, cached SDL_ttf text, materials, cards, controls, focus scopes, windows, settings and feedback. Keep these. `pso_focus_index` and `pso_focus_set` expose focus. |
| `src/input.c`, `examples/tv-launcher/main.c:276-303` | SDL keyboard/controller/pointer input, held-key repeats and launcher-specific shortcuts. Adapt only event delivery and remote hints. Do not map Netflix to the launcher's Page Up shortcut. |
| `src/native_window.c`, `desktop_alpha.c`, `gles.c` | Desktop window movement/activation, X11/XRender alpha and `SDL_GL_*` context/swap calls. A native EGL context is not a drop-in SDL window. |
| `presets/sweetspot.conf`, `sweetspot_ui.h`, `sweetspot_palette.h` | Factory material, opacity (88), geometry, typography and palettes. Sweet Spot is a preset, not a missing `.theme` file. There are 15 theme choices and ten TSV language catalogs. |
| `examples/tv-launcher/app_registry.h`, `app_manager.h`, `package_job.h` | 6x3 cards/page, up to 16 pages; editable pipe-delimited registry with arguments, positions, favorites, context dialogs, keyboard and package jobs. Stock entries target desktop programs. |
| `examples/tv-launcher/settings_store.h` | V6 settings save via temporary file and rename under `SDL_GetPrefPath`. Includes favorite IDs and visual settings but not current page, selection or focus. No durability barrier. |
| `include/pso_process.h`, `main.c:72-91` | `posix_spawn` with inherited environment; launcher minimizes after launch, can reactivate by PID, polls children without preserving exit cause. This lifecycle violates exclusive display ownership. |
| `tools/pso-package`, `PSO_PACKAGE.md` | Python helper, ZIP manifest format 1, asynchronous jobs, rollback markers. `armv7l` checks do not prove float ABI, interpreter or symbol compatibility. Payload hashes are not publisher authorization. |

Pin a tracked-only source export under `third_party/proto-pso-menu` or an
equivalent reproducible import. Keep adaptations in a separate TV target,
with a small, reviewable interface to the upstream launcher's page/draw
logic. Do not copy local builds or `assets/local`. Keep GPL-3.0-only
`LICENSE`, `REUSE.toml`, `THIRD_PARTY_NOTICES.md`, shader notices, OFL font
licenses and Kenney CC0 attribution; inventory redistributed SDL, font and
image dependencies separately. Review distribution terms before shipping a
linked binary. The publisher's own-source policy requires an explicit
decision about vendored dependencies versus a pinned fetch.

## Physical TV observations

Read using `tools/tvtool/tvctl.py exec` and `get` only. No event injection,
process restart, driver change, USB write or reboot. The hardware was
already running; boot timing was not measured.

* Linux 4.9.44+, BusyBox `init` PID 1. Four online cores, ARM implementer
  0x41 part 0xd05 (Cortex-A55), **32-bit armv7l** execution environment,
  NEON and VFPv4. Linux reported 623724 KiB total, 397888 KiB available
  at sampling time. This does not measure installed DRAM.
* `readelf` on the actual `dfb2i`: little-endian ELF32 ARM EABI5 soft-float
  calling convention, VFPv3-D16, `/lib/ld-linux.so.3`, RUNPATH `/mslib`.
  NEEDED: `libdirectfb-1.4.so.0`, `libEGL.so`, `libgcc_s.so.1`,
  `ld-linux.so.3`, `libm.so.6`, `libc.so.6`. glibc 2.18, not uClibc.
* `/mslib/libEGL.so` and `libGLESv2.so` alias `libMali.so`. Its matching
  local copy identifies M7322, Mali-470 MP Utgard, GLES 2.0, EGL 1.4,
  `EGL_MST_platform_directfb`. Loaded module version
  `r8p0-01rel0-9556701.20190926`. MP count not established. DirectFB
  `libdirectfb-1.4.so.0.2.0`; use existing 1.4.3 headers, not 1.7.
* No GCC/G++, cc, ld, Make, CMake, Meson, Ninja, pkg-config, Python,
  readelf or file on PATH. No standard include directories. No SDL2 or
  SDL2_ttf in checked `/lib`, `/mslib`, `/usr/lib`, `/usr/local/lib`,
  `/home/chiq/lib` listings. FreeType `libfreetype.so.6.11.2`, libpng12
  and zlib exist; do not assume compatibility with a new SDL2_ttf build.
* `/home/chiq/bin` exists, no PSO binary or `/Customer/pso-menu` found.
  Space at inspection, KiB available: `/Customer` ext4 9500 (93% used),
  `/home` loop ext4 863372, `/home/media500` loop ext4 470488, USB
  `/Customer/usb/sdb1` VFAT 4718980. Rediscover mounts every time.
  Use VFAT only for optional archives/logs, not trusted executables,
  POSIX links or essential state. No dependency on removable storage.

Local/TV MD5 comparisons for identifying copies only, not authentication:

| Item | Matching digest |
| --- | --- |
| Live `/Customer/bootlogo/FastLogo.sh` and deployment mirror | `5857e8a89d057218ce5e79131b3e9fb4` |
| Live `/Customer/irserv_keys.json` and deployment mirror | `09ee2cf760ec4aa1ff129c47a0cb7488` |
| Live `/home/chiq/irserv` and `tools/irserv/irserv` | `d505dcf53c38bfefe1f867f5ab1a617f` |
| Live `/home/chiq/dfb2i` and pulled audit copy | `e7d4e84c2b9a45378eb89c558e1db23a` |
| libc, DirectFB, Mali vs local build inputs | `9b1c1c889584954b93afe1d6069b6fd4`, `43cba8fecc6b95d924f52e748bbea43d`, `e3e02233cec55d6e3eab3984adac9042` |

## Boot and input constraints

The full live `FastLogo.sh` first waits for backing mounts, attaches the
home images and prefers `/home/chiq` over `/Customer`. It starts the
DirectFB configuration bind retry in parallel and starts the irserv
respawn loop without a new sleep (3 s retry, `/tmp/irserv.off` override).
Other services and the existing environment guardian follow. Leave this
hook untouched. The documented early tvos input scan makes live replacement
of the grabbed device unsafe. Current `/proc` shows one `/home/chiq/irserv`
with `event0` and `/dev/uinput` open; `irserv-remote` is event1, tvos has
both open, and the live DirectFB configuration references `/Customer/irservkeymap`.

The live JSON binds **104, 109, 471 and 82** independently to
`/home/chiq/dfb2i --time 0 --dlid 1`. `/Customer/dfb2i` does not exist.
The hardcoded missing-file fallback is therefore not a recovery mechanism.
Verified keymap: up/down/left/right 103/108/105/106, OK 28, BACK 158,
EXIT 174, Netflix 104. The historical capture in `analysis/input/ir_keymap.md`
maps Netflix to `0x40bf58` (KEY_PAGEUP); no fresh raw capture. Labels
for 158/174 on this remote are backspace/back; verify ergonomics physically.

`tools/irserv/irserv.c:86-96,105-193,296-347`:

1. Writes the last press/repeat to `/tmp/irserv_key` by rename. No release,
   sequence number or queue. Reopening this file per frame is not reliable
   navigation. Keep the interface for the pattern.
2. Reloads bindings on a press of an **already bound** key. It tracks one
   child per key, not per executable. Bound presses still execute while
   unbound input is muted. Changing 104 alone permits concurrent graphics.
3. A second press sends SIGTERM and **blocks in waitpid**. Ignoring it
   during an app would freeze the proxy. Exited children are normally
   collected on another input event. Device FDs are not marked close-on-exec
   in this path. Prevent propagation into a new supervised session.

Recommended: preserve irserv as sole grab owner. Add a narrowly scoped,
optional session route in the existing service, not another daemon or
device. Use a nonblocking local socketpair to the on-demand supervisor;
forward ordered press/release/repeat and a separate toggle command.
Bounded queues need an explicit held-key reset on loss/disconnect.
Reap without blocking input. Arbitrate **all four** graphics bindings,
including direct legacy launches while PSO is closed. Do not change their
normal idle actions unnecessarily. Keep the current file channel in parallel.
Do not hot-restart irserv; test the protocol off-device first. Activation
of any new service binary needs a separately planned normal boot.

## Pattern and exclusive handoff

`tools/dfbtest/dfb2i.c:511-744` creates a shared-layer ARGB, no-focus,
undecorated, alpha-capable DirectFB window, gets its surface, chooses
RGBA8 EGL ES2, draws shaders and generated bitmap/font panels, and swaps.
No external media, audio or application children in this source. It polls
the key file every eight frames and displays changes. With `--time 0`
there is no timed exit. BACK/EXIT do not exit. SIGTERM does not run a
custom cleanup handler. The normal path detaches EGL, destroys the surface
and releases DirectFB references but lacks explicit context destruction.
The binary imports agree on the surface/termination calls; this is not
proof of a reproducible source build.

Preserve the original binary. Build an opt-in supervised variant from the
same source, with a signal-safe stop flag, normal render-loop exit and
complete teardown on success and failure. Do not replace the render engine.
First registry entry: `interactive-test-pattern`, **Interactive Test Pattern**,
`Interactive TV test pattern and diagnostics`, original argument vector
`["--time","0","--dlid","1"]`. Validate any new variant against the original
before enabling it. Default Netflix in the pattern requests a graceful
return to PSO (same button that currently ends the pattern). Make ignore
an option only with another working exit route. No toggle during transitions.

Proposed supervisor `/home/chiq/bin/pso-supervisor`: singleton lock,
private IPC, child readiness and deadlines. No DirectFB/EGL handles.
`MENU_RUNNING -> APP_STARTING -> APP_RUNNING -> APP_STOPPING ->
MENU_RESTORING -> MENU_RUNNING`. Menu commits state, sends only a registered
ID, destroys graphics and exits. Require matching request **and** successful
`waitpid` before exec. Abort on save failure, abnormal menu exit or canceled
handoff. Resolve validated IDs into fixed absolute paths, separate argv,
working directory and filtered environment; no shell or PATH search. Close
unrelated FDs. Monitor the owned child/group, distinguish exec failure,
exit and signal, apply bounded grace then targeted escalation. On crash
require that the group has exited and graphics can be reacquired; on
failure back off, cap retries and restore stock input. A reaped PID alone
does not prove vendor compositor cleanup. Never start a second renderer
to test availability while the first is alive.

## Graphics, configuration and deployment proposal

* Keep SDL2 software rendering on a tightly packed RGBA32 surface and the
  original widgets. Supply SDL2, SDL2_ttf and compatible font dependencies
  privately; add SDL2_image for Kenney PNG prompts or use the existing
  fallback until available. No SDL evdev grab, X11, PTY or gamepad scan.
  Use native DirectFB/EGL for presentation, not an assumed SDL video driver.
  Keep the 1920x1080 logical layout; start with a 1280x720 physical surface
  on layer 1, verify actual layer dimensions, and measure before enabling
  effects. One 720p RGBA upload is 3.52 MiB (~211 MiB/s at 60 Hz before
  rasterization). Avoid GPU readback. Start with Cyber and CRT off.
* The desktop launcher clears opaque black when alpha is unavailable.
  Replace this decision, not the visual design. Check alpha-aware window,
  EGL config, transparent clear, channel ordering, straight vs premultiplied
  blending and scanout over moving content with 0/50/100% patches. An
  alpha-capable config or passing Mesa test is not proof of TV transparency.
  Adapt `pso_gles_composite_overlay` context ownership before CRT; limit
  it to the PSO UI texture. Check math-library behavior on target.
* The default DejaVu path is absent. Package an explicit licensed font and
  test text metrics, clipping and CJK fallback. Set a deterministic atlas:
  the host resolved an untracked local reference even with `--assets`.
  Use the tracked procedural atlas, never the local reference.
* Keep `/home/chiq/bin/pso-menu` and `/Customer/pso-menu/config.json`.
  Reserve `/Customer/pso-menu/` for configuration and its backup only.
  Store all PSO assets, fonts, themes, presets, shaders and private libraries
  under `/home/chiq/lib/pso-menu/releases/<version>/`. Resolve them through
  `/home/chiq/lib/pso-menu/current`, an atomically switched symlink on
  the same filesystem. A tracked asset/preset/theme/shader export
  occupied 12952 KiB on the host, beyond current Customer headroom. Measure
  target block consumption before deployment. Store durable session state,
  bounded logs and binaries on `/home`; refuse activation if mounts or
  release files are missing. Never rely on the current directory.
* One versioned JSON authority for general/render options, key policy and
  repeats, application metadata/eligibility/argv/env, supervisor paths,
  deadlines and recovery limits. Keep runtime state separate: page, grid,
  stable app ID, focus, section and preferences. Validate types, ranges,
  sizes, duplicate keys/IDs, canonical paths and allowed executables.
  Project the binding from validated config rather than maintaining two
  independent policies. On invalid input do not launch. Explicit disable
  restores legacy behavior. Back up the previous valid file, write a
  same-directory temporary file, check writes, fsync, rename and sync the
  directory. Never restore a pending launch from persisted UI state.
* Use tvtool/tvctl for staging, validation and rollback, with corresponding
  GTK controls. `sdk/template/deploy.sh` copies directly and executes;
  it is not an atomic installer. `tools/dfbtest/setup_build_env.sh` uses
  direct SSH and resets paths; it was not run. Prepare each filesystem
  independently, activate validated releases last, keep the previous
  release and exact bindings. Do not run the Python package helper on this
  TV. Initially verify/stage trusted packages on Debian; keep arbitrary
  executable editing disabled in the TV manager.

## Verification and next gates

Debian 13 x86_64: GCC/G++ 14.2, `arm-linux-gnueabihf-gcc` 14.2 (cross
G++ not on PATH), Make 4.4.1, CMake 3.31.6, Meson 1.7, Ninja 1.12.1,
Python 3.13.5, QEMU ARM 10.0.13. Host SDL2 2.32.4, SDL2_ttf 2.24.0,
EGL 1.5, GLES pkg-config 3.2. Upstream `cross/aarch64-linux-gnu.ini` is
wrong for the target. Use `build_sf.sh` and `tvstart.c` as ABI references,
not as proof of a complete SDL sysroot. Verify target relocation, TLS,
math, pthreads, time/stat ABI and GLIBC symbol versions for every library.

* Fresh out-of-tree Meson host build with `-Dterminal=disabled
  -Ddesktop_x11_alpha=disabled`: 10/10 passed (`tv-launcher-smoke`,
  `tv-launcher-gles-smoke`, `tv-launcher-foundations`, `tv-icon-cards`,
  `tv-i18n`, `tv-settings-registry`, `input-adapter`, `process-lifecycle`,
  `package-job-protocol`, `pso-package-format`). Smoke suppresses launches.
* Repeated SDL dummy and Xvfb Mesa GLES 2.0 smoke with tracked Rajdhani
  and explicit procedural atlas: both passed. Not a visual fidelity test.
* ARM GCC syntax checks of existing `dfb2i.c` (softfp) and `irserv.c`
  passed. No ARM PSO link, emulator run, physical PSO rendering, remote
  interaction, handoff, crash test, cold boot or deployment performed.
* Ignored local artifacts: `buildenv/pso-host.LrIOSy/` (build, test log,
  tracked asset export), `buildenv/pso-audit.PZAD6g/dfb2i` (private copy).

Phase B: specify protocol, transition table, configuration and rollback
invariants, including rapid key presses and missing storage. Phase C:
prove target ABI and a single visible Sweet Spot launcher, navigation,
alpha and clean exit before enabling the shortcut. Phase D: validate
exclusive handoff, repeated returns, crash and invalid configuration.
Phase E: expand settings, package integration and measured UI-only effects.
No changes to firmware, tvos, video playback or experimental animations.
