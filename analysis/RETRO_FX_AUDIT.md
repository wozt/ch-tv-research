# Retro FX audit — proto-pso-menu vs TV pso-menu

Date: 2026-12-30. Reference: `/home/wozt/dev/proto-pso-menu` (upstream
prototype, same codebase as `buildenv/pso/upstream-e3116ec7db33f3e1cf13f167e38e99135d6a4ab4`).

## Architecture difference

- **Proto**: `src/gles.c` (PsoGles) owns the GL context; CRT = tuned
  "Dogway" shader (`shaders/zfast_crt_geo_tuned*.glsl`) + optional
  `retro_fx.inc.c` post-process chain on top.
- **TV menu**: `tools/pso-menu/display.c` owns EGL/GLES2 directly
  (DirectFB layer, no SDL window); composite shader does warp/vignette/
  scanlines/fringe/bloom/gamma in one pass + a 1/8-res bloom chain.
  `glrenderer.c` is a custom SDL_Renderer shim feeding the canvas texture.

Nothing from `retro_fx.inc.c` / `PsoGlesTuning` is wired into the TV
build: `retro_settings.c` is compiled (defaults/normalize/active) and
`retro_shaders.inc.h` is already vendored in `tools/pso-menu/`, but no
code includes the shaders and `gles.c` is not in the build.

## What the TV display.c already covers

| Proto feature | TV equivalent |
|---|---|
| warp_x / warp_y / corner | `display_set_warp` (barrel + corner clip) |
| vignette | `display_effects` vig term |
| gamma | `display_set_gamma` + 256-entry LUT |
| scanlines / beam | `display_set_scan` (sinusoidal) |
| curve (barrel amount) | `display_effects` curve term |
| bloom (fixed radius/threshold) | `ensure_bloom` brightpass+blur @1/8, every other frame |
| fast render mode | `display_set_fast` (720p intermediate) |
| (extra) chromatic aberrure | `fringe` radial CA — proto n'a pas ca |

## Missing — PsoGlesTuning layer (12 params, tuned Dogway shader)

Port = extend the composite/FX GLSL in display.c (dogway_beam +
aperture-grille functions, ~80 lines of shader):

- `sharpness`
- `phosphor`
- `compensation`
- `flicker` (temporal brightness wave — ours is random flicker in retro, different)
- `virtual_lines` (beam line count)
- `cross_strength`, `cross_frequency`, `cross_softness`
  (aperture-grille cross-hatch mask — ours "lines" is 1-D scanlines only)
- Warp() in tuned shader is richer than our 2-term barrel (check
  `zfast_crt_geo_tuned_alpha.glsl` lines ~34-48 for the full function)

## Missing — PsoRetroFx post-process (~20 effects, 37 params)

Engine = `retro_process()` in `src/retro_fx.inc.c` (119 lines):
scene capture (glCopyTexSubImage2D) -> brightpass blur H/V (bloom +
halation) -> history ping-pong (persistence) -> one big final composite.
Shaders already vendored: `tools/pso-menu/retro_shaders.inc.h`.

Per-effect status vs TV menu:

| Effect (params) | Status |
|---|---|
| bloom_radius, bloom_threshold | partial — ours fixed (radius ~4 src px, threshold 0.5 luma, HUD cut-out) |
| halation | missing |
| persistence, decay_ms | missing (phosphor trails — needs history FBO ping-pong) |
| ghost, ghost_px | missing (1-frame ghost, cheap — single tap in final pass) |
| noise, grain, noise_rate | missing (hash noise in final pass) |
| glow, glow_speed, glow_width | missing (moving horizontal light bar) |
| sync, sync_rate, sync_px | missing (per-band horizontal jitter) |
| rgb, rgb_x, rgb_y | missing (lateral RGB shift — ours is radial CA, different look) |
| bleed | missing (chroma bleed / luma-luma separation) |
| jitter, jitter_px/ms/rate | missing (random horizontal jumps, CPU-side timing) |
| flicker, flicker_rate | missing (random brightness flicker) |
| ambient | missing (brightness floor lift) |
| reflection, reflection_size | missing (glass reflection blob) |
| mask, mask_type, mask_pitch | missing (extra aperture grille: RGB triad / slot / line) |
| interlace | missing (alternate-line flicker) |
| roll, roll_speed | missing (vertical frame roll) |
| breathing | missing (center-luma brightness pump) |
| dropout, dropout_rate | missing (horizontal band dropouts) |
| power_cycle | missing (power on/off collapse animation) |
| quality | n/a — our `display_set_fast` covers the same role |

Not ported (probably irrelevant on TV): `native_contour` CRT bezel/frame
+ mouse hitbox (desktop window chrome), `PsoPostFx` legacy modulation
texture (superseded by the GLES path), desktop-alpha plumbing.

## Integration plan (phased)

**Phase A — engine, no UI.** Port `retro_process` into display.c:
- reuse existing FBO infra; add 2 history textures + reuse/extend the
  1/8-res chain for blur (or keep retro's own 5-texture set at
  `quality` divisor — proto default 4 = 480x270, cheap on Mali-400)
- new `display_set_retro(const PsoRetroFx *)` API; menu.c feeds it from
  preset/session values; shaders come from the vendored
  `retro_shaders.inc.h`
- risk: final-pass shader is ~90 lines GLSL with ~30 uniforms — port
  verbatim, it is self-contained
- perf guess: +3-8 ms/frame at quality=4 (measure with pso-bench)

**Phase B — UI.** menu.c settings page "Retro FX" grouped like the
proto tree (Light & phosphor / Analog signal / Color & optics /
Glass & raster / Signal instability). ~40 STEP controls in demo/menu.c
FX_* pages are the reference. Persist in session.json + expose the
most useful subset first (mask, rgb shift, noise, halation,
persistence, glow bar, jitter).

**Phase C — tuning layer.** Port PsoGlesTuning params into the
composite shader (sharpness/phosphor/compensation/flicker/
virtual_lines/cross_*) — cheaper than retro FX, mostly uniform adds.

## Validation

- `tools/pso-menu/benchlaunch` (PSO_BENCH) for frame timings
- `--gl-fx-smoke` equivalent: preset all effects ~30% and eyeball via
  tvsnap screenshots
- Watch Mali-400 fill-rate: retro final pass is fullscreen at native
  res; quality divisor keeps aux passes cheap
