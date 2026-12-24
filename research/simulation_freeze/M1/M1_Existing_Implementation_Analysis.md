# M1 — Existing Implementation Analysis

**Report-only.** No code modified. Date: 2026-12-18.
Scope: spec §4.5 (Frozen Simulation), §12.1.4 (settle), §12.2 (sync), §12.3 (Image Consistency), §19 (game-state restore); current acquisition code (`PanoramaCapture.cpp`); pinned CommonLib headers (`build/_deps/commonlibsse-src`, commit e7863a7).

## 1. Nomenclature note

"M1" does not appear in the spec, the implementation plan, the phase reports, or the risk register. This report interprets it conservatively as the **simulation-freeze / world-stabilization workstream** — the first unimplemented item of Phase 4's deferred list (Acquisition Report §3: "§12.3 image consistency … NOT addressed in this phase"). If Bill means a different milestone, these findings still stand on their own.

## 2. What the spec requires (§4.5 + §12.3)

- The subsystem **shall attempt** to freeze the relevant game simulation during acquisition ("attempt", not "guarantee").
- **Simulation freezing and rendering synchronization are explicitly separate operations.** The spec warns that freezing simulation does NOT freeze shaders, weather, water, particles, or temporal rendering effects (TAA, auto-exposure).
- `PanoramaRequest::freezeSimulation = true` (§8.1) and per-frame metadata `simulationFrozen` (§24) exist in the spec but are **not consulted anywhere in the current code** — grep of `src/Panorama/` finds no freeze/simulation write path. The field is declared, never acted on.
- §12.3 lists the consistency enemies (TAA, auto-exposure, motion blur, DoF, vegetation, water, weather, particles, CS, ENB, resolution scaling) and forbids globally disabling rendering mods without authorization.

## 3. What the code actually does today (verified in PanoramaCapture.cpp)

The current pipeline solves the **opposite failure first**: it guarantees the game is *not* frozen, because a paused game freezes the world render (run-6 verified lesson: byte-identical frames while camera-state math keeps updating).

### Execution sequence at acquisition start

1. `PanoramaUIGuard` — hide + readback verify + frame-approximated settle.
2. `ClosePausingMenus()` via `UIMessageQueue::kHide` (engine's own close path), then `IsGamePausedCached()` loop (2 s budget) → else `GAME_PAUSED`. `UI::GameIsPaused()` is the engine's own count of open pausing menus; the sink's cache is healed from it.
3. Per-orientation: aim (pivot, verified pure-pivot Phase 1) → 250 ms settle → `VerifyBeforeFrame` → `AcquireNextFrame` (Desktop Duplication, returns only on a **newly presented** frame — this is the §12.1 step-5 confirmation) → camera sampled at acquire time → client-region crop → validation.
4. **Render-stagnation gate:** pixel hash of each cropped frame; identical hash to previous frame → `RENDER_STAGNATION` fail. Legit identical frames are impossible in a live scene (TAA/water/animation always vary).
5. **Pivot-drift gate:** position sampled each frame, > 0.01 units from base → `PIVOT_DRIFT` (§4.2).

### What is present vs. missing

Present: pause-menu handling, presentation-based sync, stagnation detection, pivot stabilization, UI/HUD contamination guards, static-overlay auto-masking.

Missing: a deliberate *simulation-only* freeze (NPCs, physics, wind animation, quest timers) that leaves the render loop presenting. There is no write path for `freezeSimulation`; no AI suspension; no game-time manipulation.

### Missing restoration paths (relative to a future freeze)

Restore order already conforms (§19/§12.4.4: camera → sim → UI). Adding sim freeze inserts one more restore step between camera and UI. The RAII guard pattern (`PanoramaUIGuard`, `PanoramaCamera`) is the template; idempotent restore is required. Today no sim-state save/restore exists because no sim state is modified.

## 4. Key finding: the two "freeze" hazards are in direct tension with current gates

**Hazard A — freeze must not stop presentation.** The Desktop Duplication backend captures the *composited desktop*. Any freeze mechanism that halts frame presentation produces byte-identical captures → the stagnation gate correctly fails the run (`RENDER_STAGNATION`). Therefore a menu-pause-style freeze is architecturally unusable with this backend, and candidate mechanisms must be validated specifically for "sim frozen, presentation continues".

**Hazard B — a successful sim freeze may starve the stagnation gate.** The gate assumes "a live scene can never produce identical frames: TAA/water/animation always vary." With the simulation truly frozen, the dominant remaining variance is TAA jitter and shader time (wall-clock, not game time). If TAA converges on a static frozen scene, consecutive frames could legitimately become near-identical and the gate could false-fail (`RENDER_STAGNATION` on a healthy frozen-sim run). The gate's hash is also only over the first 1 MiB of pixels, so small TAA differences may or may not flip it — **this interaction must be measured before shipping any freeze**, and the gate will likely need a freeze-aware mode (e.g. compare against a *baseline* frame captured before freeze, not the previous frame; or require N consecutive identical frames rather than one pair to declare stagnation).

## 5. What freeze does and does not fix (spec §4.5 warning, confirmed by measurement)

Run-7 overlap disagreement on *static terrain* was ~0.195 linear mean (TAA accumulation + animation), and per-frame eye-adaptation gains spanned 0.60–1.28 across 18 frames. Both effects are driven by render/wall-clock time, not simulation time. A sim freeze removes NPC movement, physics, and quest-driven change — real wins for repeatable captures — but it will NOT remove the TAA grid or exposure drift. The authoritative fix for those remains the §12.3 capture-side work (render-target backend / K-frame temporal median per orientation), exactly as recorded in the stitching report. Gain-compensation already ruled exposure out as the grid's cause, which further points at temporal accumulation.

## 6. World-stabilization inventory (what stabilizes what)

| Instability class | Current mitigation | Residual after M1 freeze sim |
|---|---|---|
| Camera pivot motion | Free-camera pure-pivot (Phase 1 T1.5, <1e-5) + per-frame drift gate 0.01 | None — solved |
| UI/HUD contamination | Group-level `showMenus` hide + per-frame verify + re-hide budget | None — solved (MCM self-close is by design) |
| Pause-induced frozen render | Unpause step + stagnation gate | Solved, but **conflicts with any freeze** (Hazard A/B) |
| Presentation-latency desync (frame ≠ requested orientation) | 250 ms settle + stitch-from-actual-metadata; §12.2 true sync deferred | Bounded, not solved; render-target backend is the structural fix |
| NPC/actor/physics change | **None today** | **Removed by M1 sim freeze** (the actual M1 win) |
| TAA accumulation, auto-exposure | 250 ms settle (partial); Brown-Lowe gain comp (exposure only) | **Not addressed by sim freeze** — needs §12.3 backend/median |
| Water/wind/particle animation | None | Partially reduced (game-time-driven parts); wall-clock shader parts remain |
| Out-of-process overlays | Static-overlay auto-mask (≥4 frames, ≥0.75 luma, identical coords) | Unchanged; render-target backend removes the class |

## 7. Sequence summary (start and end of acquisition today)

**Start:** UIGuard hide → close pausing menus → verify unpaused (2 s budget) → per-orientation aim → settle → verify → acquire-on-new-frame → crop → validate (stagnation + pivot drift).

**End:** RAII restore in reverse (camera state → UI/menus). No sim state is touched, so no sim restore exists today — the freeze design (see `M1_Proposed_Architecture.md`) must add the save/verify/restore path with idempotent restore and failure-safe teardown for cancellation, capture failure, and plugin exceptions.

<!-- project: path:C:\Users\willi\.openclaw\workspace_dev -->
