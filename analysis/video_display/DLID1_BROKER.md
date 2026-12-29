# DLID1 broker + resource/lifecycle audit (Dec 29)

Method audit requested after the "no ball" regression and the two TV
crashes during pso-menu experiments. Covers: who really owns DLID1,
how the new broker distributes roles, what the lifecycle audits found,
and the workflow dead-ends that must not be repeated.

## 1. Who owns DLID1 — established facts

DLID1 is the 60 Hz hardware overlay plane (native mode **1280x720**,
scalable to 1920x1080). It is shared infrastructure, not ours:

| Client | Evidence | Behaviour on DLID1 |
| --- | --- | --- |
| chicken (stock UI) | UART `[SRAF_DFB_INFO::using dfb display_layer [1]]` was sraf_browser pid 1814; chicken pid 1460/1461 | Holds the **mode lock** transiently: `SetConfiguration` returns `DFB_ERR_BUSY "Resource is locked!"` while it is active, free after cold boot or when idle. `regions` stays 0 — it is a *mode* lock, not region occupancy. |
| sraf_browser (HbbTV engine) | UART log, pid 1814, `CreateWindow` on layer 1 | Creates windows/regions on DLID1 for portal UI. Active use => `regions > 0`. |
| tvos / WebUIService | `ps` | DFB clients on other layers; not observed on DLID1. |
| omx-fhd (PIP) | our code | Wants ADMIN + 1920x1080 + TRIPLE once at `ge_open_real`, then SHARED rendering with per-frame Lock/Flip. |
| pso-menu | our code (main) | SHARED window + EGL swap. WIP branch had an EXCLUSIVE direct-layer experiment — **never visually validated, do not ship**. |
| dlidhold | `tools/dlidhold/` | The broker described below. |

### Cooperative-level matrix (measured with `setcfg` probe)

| SetCooperativeLevel | SetConfiguration 1080p | Result |
| --- | --- | --- |
| SHARED (0) | denied / access | cannot configure |
| ADMINISTRATIVE (2) | **locked** while chicken holds the mode | `DFB_ERR_BUSY` |
| EXCLUSIVE (1) | **OK** | takes the mode — but see below |

EXCLUSIVE caveat (confirmed twice): a client flipped 1860 frames at
59.99 fps while holding EXCLUSIVE and **nothing was composited** —
scanout did not route the layer. Treat EXCLUSIVE as "config-only,
never render". The two TV reboots during testing correlate with
EXCLUSIVE + yield races; do not hold EXCLUSIVE while other clients
exist.

## 2. The broker: `tools/dlidhold/dlidhold.c`

Single daemon, started early by FastLogo.sh (must beat tvos/sraf
init). Singleton via `/home/chiq/dlidhold.lock` flock.

State machine, ~10 Hz:

- **hold**: ADMINISTRATIVE on layer 1, assert 1920x1080 + DLBM_TRIPLE,
  drift-check every ~1.5 s.
- **yield** (full `layer->Release`, coops/config are per-handle) when
  ANY of:
  - `pso_session_active()` — flock probe on `/home/chiq/pso-menu/.lock`
    (supervisor holds it for the whole menu session; file persists so
    only a failed `LOCK_EX|LOCK_NB` counts);
  - `lease_held()` — any file in `/home/chiq/dlid1.d/` whose flock is
    held by another process;
  - `regions > 0` on the layer (stock OSD, sraf_browser windows).
- **re-lock** ~100 ms after the last yield reason disappears;
  `acquire()` retries ADMIN for ~1 s per attempt because chicken may
  transiently hold admin.

### Role table (who may use DLID1, and how)

| Role | Mechanism | Needs yield? |
| --- | --- | --- |
| PIP video (omx-fhd) | SHARED client; `ge_open_real` skips resize when layer is already 1080p | No — works under the broker's held mode |
| pso-menu session | supervisor `.lock` flock | Yes — full yield, sequential not parallel |
| dfb2i / ad-hoc DFB tests | drop `/home/chiq/dlid1.d/<name>` + `flock(LOCK_EX)` for the test duration | Yes — lease protocol |
| stock UI (chicken/sraf) | unmanaged; detected via `regions > 0` | We yield to it automatically |
| future apps needing a mode change | take a lease first, then `SetConfiguration` while we are yielded | Yes |

Lease protocol for new code:

```c
int fd = open("/home/chiq/dlid1.d/myapp", O_CREAT|O_RDWR, 0600);
flock(fd, LOCK_EX);          /* broker yields within ~100 ms */
usleep(200000);              /* let the yield land before SetConfiguration */
/* ... use layer ... */
/* process exit drops the flock -> broker re-locks by itself */
```

Crash-safe by construction: the kernel releases flocks on death; a
stale lease *file* without a holder is not a lease.

Shutdown: restores layer to stock 1280x720 before releasing.

## 3. Lifecycle audit results (tools/pip + tools/pso-menu)

Full detail in the session audit; distilled here.

### Clean / reference implementations

- `fhd-play.sh`: the reference orchestrator — `trap cleanup EXIT INT
  TERM`, TERM→KILL escalation, **always `lhide` after teardown**,
  singleton pidof guard, fifo lifecycle complete.
- `renderer_egl.c`, `renderer_dfb.c`, `pipplay.c`, `pip.c`,
  `audio_alsa.c` (normal paths): full release chains, bounded waits.
- pso-menu on **main**: SHARED window + EGL swap only; no
  SetConfiguration/EXCLUSIVE anywhere; SIGKILL-safe by design
  (fusion reaps windows). `.lock` flock is session-scoped and
  crash-safe.

### Top wedge risks (ranked)

1. **SIGSEGV inside `MsVdec_DetileYUV_Neon`/band CSC while the layer
   is live** — no in-process handler; `lhide` cannot recover a wedged
   GOP => coldboot. Mitigation today is external only.
2. **`kill -9` on omx-fhd** — FIXED: fhd-play.sh grace is now 4 s
   (>= two 1.5 s OMX `wait_state` bounds + margin); omxprobe still
   documents that SIGKILL wedges VDEC kernel threads permanently.
3. **`fhd_ge_win.c` persistent surface Lock** — the pattern already
   proven fatal (findings: mapping valid only while locked). File is
   a backup but still buildable; do not ship.
4. **Signal-handler install window** in omxprobe.c — FIXED: handlers
   (TERM/INT graceful, SEGV/BUS async-safe `_exit`) install before
   `OMX_Init`.
5. **Locked-surface leak on OOM** in fhd_ge.c — FIXED: Unlock/Release
   on all `ge_open_real` error paths; `ge_close` stops+joins band
   threads before releasing the surface.
6. `ge_open_real` error paths leak dfb/layer handles — FIXED (same
   change as 5).
7. `yuy2test.c`: zero cleanup — FIXED (Release calls added).
8. `fhd-av.sh`/`fhd-ge.sh`: cleanup traps lacked `lhide` — FIXED.
9. `au_input_thread` never joined / `infd` left open — FIXED (join +
   `au_stop` broadcast on every exit; `sau_t.acc` freed).

### pso-menu specific

- `supervisor.c` `clearenv()` (line 53) means **no env var can reach
  the menu child** — any display option must go through `config.json`.
  The WIP `PSO_WINDOW`/`PSO_DIRECT` knobs are unreachable in
  production; the direct-layer path was never visually validated and
  is quarantined on `wip/dec29-ge-720p-fallback`.
- Supervisor is **session-scoped** (spawned by irserv on the Netflix
  key, exits when the session ends). It cannot be the always-on layer
  owner — that is why the broker is a separate boot daemon and the
  supervisor only holds a *lease* (its `.lock` flock).

## 4. Method dead-ends hit this session (do not repeat)

1. **Rebuild-from-HEAD proved non-regression**: omx-fhd rebuilt from
   clean `main` produced the identical binary that "worked yesterday"
   and it failed the same way => environmental/state cause, not code.
   Rule: when a "regression" appears, diff the *environment* (layer
   config, lock holders, running processes) before touching code.
2. **Invisible != not rendering**: the 720p fallback rendered 60.16
   fps while producing zero visible output; 1860 EXCLUSIVE flips were
   likewise invisible. Frame counters prove the render path, never
   the scanout path — visibility needs a human or a pixel probe.
3. **Two crashes, one pattern**: both TV reboots happened while an
   EXCLUSIVE client and the broker fought over DLID1. Rule: never
   hold EXCLUSIVE while another DFB client exists; yield fully
   instead.
4. **UART is printk, not a shell**: with SSH down there is no
   recovery path short of physical reboot. dropbear dying twice in
   one session is itself a symptom worth a watchdog note (FastLogo
   could respawn it).
5. **WIP contamination**: pso-menu display experiments rode along on
   the GE fallback branch; deployed WIP binary was invisible for
   unknown reasons and cost a debugging cycle. Rule: one concern per
   branch; never deploy an unvalidated render path.
6. **stage.py `/home` mount check** failed once (tvctl exec check) —
   transient; retry before assuming deploy failure.

## 5. Validation log (Dec 29, post-reboot)

Sequential handoff verified live on the TV:

1. `bouncy-ball.sh bp-hylt-1080p60-aac.mp4 20` -> 1260 frames,
   59.94 fps, visible. omx-fhd skipped its resize (layer already
   1080p under the broker).
2. `psolaunch` -> pso-supervisor + pso-menu (main build, window
   path) -> `PSO-T ready`, menu visible; dlidhold logged
   `yield (lease/pso)` via the `.lock` flock probe.
3. `kill -TERM` supervisor -> session drained -> dlidhold logged
   `re-locked` ~100 ms later.
4. Second bouncy-ball run -> 1260 frames, 59.58 fps, visible.

FastLogo.sh now exports `PATH=/home/chiq/bin:...` and supervises
dlidhold with a `/tmp/dlidhold.off` kill switch (same pattern as
irserv). dlidhold itself retries `DirectFBInit` for 30 s so early
boot ordering is safe.

## 6. Open items

- [ ] Confirm dlidhold autostart on next cold boot (FastLogo wiring
      deployed, not yet exercised across a reboot).
- [x] Sequential validation: bouncy-ball -> pso-menu -> bouncy-ball.
- [ ] pso-menu stage.py retry with the main-branch build (manual
      `put` of `buildenv/pso/tv/bin/` was used instead).
- [x] fhd-play.sh TERM->KILL grace raised to 4 s.
- [x] omxprobe signal handlers installed before OMX init; SEGV/BUS
      async-safe handler present.
- [x] fhd_ge.c OOM/error-path leaks + band-thread stop/join fixed.
- [x] yuy2test.c / pcmplay.c / fhd-av.sh / fhd-ge.sh cleanup fixed.
- [x] `psolaunch` promoted to `tools/pso-menu/psolaunch.c`.
- [x] Second full cycle re-validated (ball 10 s -> menu ~13 s ->
      ball 10 s -> idle): 59.95/60.04 fps EOS, zero leftover
      processes, `dlid1.d` empty, dlidhold re-locked.
- [ ] Reconcile DEADEND-MISTAKE.md OMX/VDEC section with the now-live
      omxprobe loader (audit flagged doc/code drift).
- [ ] findings.md drift: NBAND is 4 (doc says 3); `flip0=` log gone.
