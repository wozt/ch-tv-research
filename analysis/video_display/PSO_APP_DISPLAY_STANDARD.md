# PSO App Display Standard (proven on TV, 2026-12-31)

Validated twice on hardware: `tools/pso-hello` (minimal) and
`tools/twitch-app` (full app) both render a clean 1920x1080 PSO-style UI
with working transparency and remote control. This document is the
contract every `pso-app-*` must follow.

## 1. Audit — hello vs twitch display paths

| Aspect | pso-hello | pso-app-twitch | Verdict |
|---|---|---|---|
| display.c / glrenderer.c / render_fast.c | compiled directly from `tools/pso-menu/` | local copies (menu + `display_release/resume`) | twitch needs release/resume for DLID1 handoff — see §7 |
| Init order | menu-exact | menu-exact | OK |
| `pso_input_init(&input, NULL)` | yes | yes (was missing — caused footer artifacts) | mandatory |
| Cyber / glyph atlas / CRT / scanlines / warp FX | none | none (removed) | mandatory off |
| Transparency source | session.json `transparent` (fallback 1) | config.json `display.transparent` | use config.json — see §5 |
| Footer | 2 panels + `pso_text` + `pso_controls_marquee` (1 hint, no scroll) | custom scroll footer via `PsoScrollView` clip | see §6 |
| `pso_desc_*` registry | unused | reset per frame + static string pool | see §6 |
| Launch-key ignore window | ~800 ms | same | mandatory |
| Exit keys | OK / BACK / RED / GREEN | same | mandatory |

## 2. Build rules

- Compile `tools/pso-menu/{display.c,glrenderer.c,render_fast.c}`
  **directly** — never copy them into the app dir. `build.sh` pattern:
  see `tools/pso-hello/build.sh`.
- Link the upstream PSO sources
  (`buildenv/pso/upstream-*/src/{core,widgets,control_icons,i18n,
  ui_navigation,ui_feedback,ui_settings,ui_window,theme_file,crt,layout,
  input,config,text,extra,image,filter,cyber,retro_settings,
  terminal_stub}.c`) + `glrenderer.c` on TV.
- TV flags: `-DPSO_TV -fPIC -pie -Wl,-T,arm.ld -include glshim.h`,
  patchelf `libEGL.so` + rpath `/mslib` (copy from hello build.sh).
- Output binary: `/home/chiq/bin/pso-app-<name>`, mode **755**
  (`trusted_binary` in config.c requires `S_ISREG` + owner + `X_OK`).

## 3. Init order (exact, mirrors menu.c)

```
read_session()          /* config.json supervisor.assets + display.*,
                           session.json look knobs */
load_preset()           /* <assets>/presets/sweetspot.conf via
                           pso_config_load_path; font_path from
                           session.font_sel + font_files[] */
SDL_Init(VIDEO|TIMER)
pso_input_init(&input, NULL)        /* BEFORE anything uses bindings */
kill stale pso-app-<name> instances  /* /proc scan, like menu */
display_open(w, h, layer=1)          /* 1920x1080 native */
display_effects(0,0,h/3,0,0,0)       /* ALL zeros: no scan/vig/curve/
                                       fringe/bloom — lines arg is inert
                                       when scan=0 */
display_set_warp(preset.warp_x/1e4, preset.warp_y/1e4, preset.corner/1e4)
renderer = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED)
ui = pso_create(renderer, font_path, PSO_SS_FONT_SIZE)
pso_get_theme -> initial_theme; panel/frame materials from preset
pso_crt(ui, (PsoCrt){0})             /* CRT OFF */
pso_focus_set(ui, 5)
```

## 4. Frame loop (exact)

```
pso_desc_reset()          /* EVERY frame, before widgets — mandatory */
pso_begin(ui, t)          /* t = SDL_GetTicks()/1000.0 */
theme reload on session.theme change + pso_theme_opacity wrap
SDL_SetRenderDrawColor(r,0,0,0, transparent?0:255); SDL_RenderClear
widgets (pso_panel / pso_text / pso_text_wrapped / pso_button /
         pso_scroll_view / custom footer)
pso_end(ui)
SDL_RenderPresent(renderer)
display_frame_gl(pso_gl_canvas_texture(renderer), w, h)
/* READY byte to supervisor only AFTER first successful frame */
```

## 5. Transparency

- Source of truth: `config.json` → `display.transparent`
  (unpacked by `tools/pso-menu/config.c:92`). session.json has no such
  key — do not read it there.
- Implementation: alpha-0 `SDL_RenderClear` when enabled; panels/text
  keep their own alpha via `pso_theme_opacity`. Verified: background
  shows whatever is behind DLID1.
- If the layer behind shows garbage, the fix is cleaning that plane
  (see `tools/pip/lhide`), NOT disabling transparency.

## 6. Widgets — proven vs forbidden

PROVEN on TV (used by hello/twitch, clean):
`pso_panel`, `pso_panel_styled`, `pso_text`, `pso_text_wrapped`,
`pso_button`, `pso_scroll_view_begin/end`, `pso_fill`, `pso_image`,
`pso_controls_marquee` with few non-scrolling hints.

FORBIDDEN — produces screen-wide "infinity" artifacts on the
SDL2/GLES2/DirectFB stack:
- **Raw `SDL_RenderSetClipRect`** anywhere in app code. The upstream
  `bounded_clip()` helper (used by `pso_text_marquee`,
  `pso_controls_marquee` when scrolling, `pso_text_aligned`,
  `pso_text_ellipsis`, `pso_text_wrapped` clip paths) hits the same bug —
  avoid those widgets for clipped/scrolling content.
- Clipping MUST go through `pso_scroll_view_begin/end` — the only clip
  path verified clean (browse screen). See `draw_footer()` in twitch.c:
  two `PsoScrollView`s, `view->bar = {-64,-64,8,8}` to hide the scrollbar.
- `pso_desc_add()` stores the string POINTER, not a copy
  (render_fast.c). Never pass stack buffers — use literals or a static
  pool, and call `pso_desc_reset()` every frame.

## 7. DLID1 ownership (apps that play video)

- UI owns DLID1 via `display_open`; before launching omx-fhd the app
  must `display_release()` (keeps DFB client, frees layer/surface/EGL).
- After the player exits: `display_resume(w,h,layer)` re-acquires,
  then redraw UI. Never two renderers on DLID1 at once.
- TECH DEBT: `display_release/resume` currently live only in
  `tools/twitch-app/display.c`. They belong in `tools/pso-menu/display.c`
  so every app shares them — do that when touching the menu next.

## 8. Supervisor integration

- config.json `apps[]` entry: strict schema (id/enabled/position/name/
  description/icon/category/executable/arguments/cwd/environment/
  requires/grace_ms/on_exit — no extra fields).
- executable must be `/home/chiq/bin/dfb2i` or under
  `/home/chiq/bin/pso-app-`; cwd `/home/chiq`.
- session.json: `cell` + `focus` + `selected` point at the app.
- PSO_FD protocol: ignore remote keys for ~800 ms after start (the OK
  that launched us is forwarded into our socket).
- Exit keys: OK, BACK, RED, GREEN → clean `APP_STOPPING → EXIT`.

## 9. Known open bugs

- Raw `SDL_RenderSetClipRect` corruption — root cause inside SDL2
  render queue / GLES2 backend not yet isolated; workaround = scroll_view.
- Earlier "intermittent `session.assets` corruption" observations were a
  misdiagnosis: the same clip/scroll bug can surface as a frame failure or
  early exit. With the footer fix in place there is no separate memory
  bug — do not chase heap/BSS overflows for it.
