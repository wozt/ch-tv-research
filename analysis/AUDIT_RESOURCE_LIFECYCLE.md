# Resource capture + render lifecycle audit

Method-level audit of how our software acquires shared TV resources
(display layers, decoder, overlay, audio) and how every start/stop path
must leave the machine clean. Validated live on the U43H7L
(2026-12-29): ball -> menu -> ball -> idle, zero leftovers.

Scope: `tools/pip/*` (omx-fhd PIP pipeline), `tools/dlidhold`,
`tools/pso-menu` (supervisor + menu), `tools/dfbtest` probes.
Layer-specific broker detail lives in
`analysis/video_display/DLID1_BROKER.md`; this file is the *method*.

## 1. Resource domains and their owners

| Resource | Kernel/vendor object | Contention rule | Our handle |
|---|---|---|---|
| DLID1 scanout layer | DirectFB display layer 1 | One ADMINISTRATIVE config owner; everyone else SHARED windows | `dlidhold` broker (boot) |
| VDEC/OMX decoder | `libOmxCore` + vendor kernel threads | One decoder instance per process; **kill -9 wedges VDEC threads permanently** | `omx-fhd` (omxprobe.c) |
| GE overlay surface | DFB surface on DLID1 + band threads | Must hold layer lock while Locked; OOM/error paths must Unlock+Release | `fhd_ge.c` inside omx-fhd |
| Audio out | ALSA `pcmC0D1p` via `pip_audio` | Single writer; `pip_audio_close` drains+releases | `pcmplay` |
| ES/AU fifos | `fp-v-*.fifo`, `fp-a-*.fifo` | Per-run unique names; must be unlinked on exit | `fhd-play.sh` |
| PSO session | `/home/chiq/pso-menu/.lock` flock | flock held for whole session = lease signal | `pso-supervisor` |
| Generic lease | `/home/chiq/dlid1.d/<role>` flock | Any held flock = exclusive DLID1 request | any tool |

## 2. The capture contract (start)

Order matters — capture top-down, render bottom-up:

1. **Broker first** (boot): `dlidhold` takes DLID1
   `DLSCL_ADMINISTRATIVE` at 1920x1080 triple-buffer before chicken /
   sraf_browser can lock the mode. Launched from `FastLogo.sh` with
   `LD_LIBRARY_PATH` set.
2. **Clients attach SHARED**: omx-fhd and pso-menu never call
   `SetConfiguration` when the layer is already at target mode — they
   detect `lc.width==W` and skip. chicken/sraf keep working because
   SHARED windows coexist with an ADMINISTRATIVE holder.
3. **Yield, don't fight**: when a lease appears (`.lock` flock, any
   file in `dlid1.d/`) or `regions>0`, `dlidhold` does a *full layer
   Release* within ~100 ms and re-locks after. No mode fighting, no
   EXCLUSIVE anywhere (EXCLUSIVE = accepted configs but **frozen
   scanout** — measured dead end).
4. **Decoder last**: OMX init happens only after display resources
   are held, so a decoder failure never strands a locked layer.

## 3. The release contract (stop)

Every exit path — EOS, SIGTERM, error, OOM — must run the same
teardown in reverse order:

1. Stop producers (ffmpeg/ffremux) -> fifos hit EOF.
2. `omx-fhd`: `g_quit`/`done` -> exit decode loop -> **normal OMX
   teardown** (Idle -> Loaded -> FreeHandle -> OMX_Deinit). NEVER
   SIGKILL: it wedges VDEC kernel threads permanently.
3. GE: `ge_close` -> stop+join band threads -> Unlock surface ->
   Release surface -> Release layer -> Release dfb. Every error path
   in `ge_open_real` must Unlock/Release what it already took.
4. `lhide` (script level): clear GE layer + restore opacity — covers
   the case where the process died before `ge_close` ran.
5. `pcmplay`: `pip_audio_finish` -> drain -> `pip_audio_close`.
6. `fhd-play.sh` trap: TERM all children -> **4 s grace** (two 1.5 s
   OMX `wait_state` bounds + margin) -> KILL only as last resort ->
   `lhide` -> unlink fifos -> remove pidfile.
7. `dlidhold`: re-locks automatically once leases/regions clear.

Signal rules:

- Handlers install **before** OMX init (`omxprobe.c` main, before
  `OMX_Init`) — a TERM during init used to hard-kill mid-VDEC-init.
- `SIGTERM`/`SIGINT` = graceful (`g_quit` -> normal teardown).
- `SIGSEGV`/`SIGBUS` = `on_crash_signal`: async-safe `write`+`_exit`
  only — there is NO safe in-handler DFB/OMX cleanup; `lhide` in the
  script covers the visible part.
- `au_input_thread` is joined on every exit; `au_stop`+cond broadcast
  guarantee it cannot block on a full queue during shutdown.

## 4. What was broken and is now fixed (this session)

| # | Defect | Fix |
|---|---|---|
| 1 | `fhd-play.sh` used `./omx-fhd` with caller cwd -> "not found" under setsid | `cd "$PIPDIR"` added; fhd-ge/fhd-av already did this |
| 2 | TERM->KILL grace 1 s < worst-case OMX teardown | raised to 4 s |
| 3 | fhd-av/fhd-ge traps lacked `lhide` | added |
| 4 | omxprobe: signal window before init; au thread unjoined; `on_au` could hang on full queue at shutdown | handlers moved pre-init; join added; `au_stop`+broadcast on all exits; `sau_t.acc` freed |
| 5 | fhd_ge.c: locked-surface leak on OOM; `ge_open_real` error paths leaked dfb/layer; band threads never stopped | Unlock/Release on all paths; `bands_stop`+join in `ge_close` |
| 6 | yuy2test.c: no cleanup | Release calls added |
| 7 | pcmplay.c: `pip_audio_close` skipped on malloc/submit error | close added on both paths |
| 8 | pso-menu CRT: `crtfx` parsed but dead; effect invisible; alpha killed by shader rewrite | `crtfx.{scan,vig,lines,curve,fringe}` wired; shader keeps texture alpha; defaults curve=0.35 fringe=0.03 |
| 9 | `display_effects` set uniforms on whatever program was current | `glUseProgram(program)` inside |

## 5. Rules for new software (checklist)

Before shipping anything that touches the display or decoder:

- [ ] Never `SetConfiguration`/`DLSCL_EXCLUSIVE` on DLID1 — attach
      SHARED, or take a lease in `/home/chiq/dlid1.d/` if you truly
      need the whole layer.
- [ ] Every `Lock`/`GetSurface`/`SetConfiguration` error path Releases
      everything acquired so far (reverse order).
- [ ] Threads: stop flag + cond broadcast + join on ALL exits,
      including the ones where the queue is full.
- [ ] Signal handlers before vendor init; SIGTERM graceful, SIGKILL
      forbidden on anything holding VDEC.
- [ ] Script wrapper: `trap cleanup EXIT INT TERM`, TERM->wait->KILL
      escalation >= 4 s for OMX clients, `lhide` after decoder death,
      unique fifo names + unlink.
- [ ] Verify: after EOS *and* after mid-run TERM, `ps` shows zero
      leftovers and `dlidhold` logs `re-locked`.

## 6. Known remaining risks (accepted / open)

- SIGSEGV inside vendor NEON detile has no in-process recovery —
  fast `_exit` + `lhide` is the mitigation; a wedged GOP still needs
  coldboot. Documented, not fixable in-process.
- `fhd_ge_win.c` persistent-Lock pattern is a proven-fatal backup
  file — do not build/shipped.
- pso-menu standalone (`psolaunch`) has no remote-key path — the
  "menu stays open" behaviour is by design; production quit goes
  through supervisor session end.
- `dlid1.d` lease creation is implemented broker-side; pso currently
  signals via its `.lock` flock only (works — `yield (lease/pso)`).
