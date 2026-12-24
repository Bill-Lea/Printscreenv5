# M1 — Simulation Freeze & World Stabilization: Executive Summary

**Report-only.** No code modified. Date: 2026-12-18.
Scope: spec §4.5 (Frozen Simulation), §12.1.4 (settle), §12.2 (sync), §12.3 (Image Consistency), §19 (game-state restore); current acquisition code (`PanoramaCapture.cpp`); pinned CommonLib headers (`build/_deps/commonlibsse-src`, commit e7863a7).

## Current problem

NPC followers continue moving during panorama acquisition despite the existing attempt to freeze the game. Successive screenshots contain different character positions, corrupting the panorama. The spec's freeze fields (`PanoramaRequest::freezeSimulation`, §24 `simulationFrozen` metadata) are **declared but never consulted** — grep of `src/Panorama/` finds no freeze/simulation write path.

## Principal findings

1. **M1 nomenclature:** "M1" does not appear in the spec, implementation plan, phase reports, or risk register. This assessment interprets it conservatively as the simulation-freeze / world-stabilization workstream — the first unimplemented item of Phase 4's deferred list (Acquisition Report §3: "§12.3 image consistency … NOT addressed in this phase").
2. **Spec posture (§4.5 + §12.3):** the subsystem *shall attempt* a freeze ("attempt", not "guarantee"); freeze and render synchronization are explicitly separate operations; the spec warns freezing simulation does NOT freeze shaders, weather, water, particles, or temporal rendering effects (TAA, auto-exposure).
3. **What the code does today:** the pipeline solves the *opposite* failure first — it guarantees the game is *not* paused (because a paused game freezes the world render, run-6 verified lesson). Pause-menu handling, presentation-based sync, stagnation detection, and pivot stabilization are all in place; a deliberate *simulation-only* freeze is missing.
4. **Engine candidates (verified against pinned headers e7863a7):** `PlayerCamera::ToggleFreeCameraMode(bool a_freezeTime)` (PlayerCamera.h:145) is the primary native candidate; `BSTimer::SetGlobalTimeMultiplier` is the fallback. `Main::freezeTime` bit-writes and `IFreezeQuery` are not suitable.
5. **Two hazards unique to the Desktop Duplication backend (§5 of this report):**
   - **Hazard A:** any freeze that halts frame presentation produces byte-identical captures → the stagnation gate correctly fails the run (`RENDER_STAGNATION`). Menu-pause-style freezes are architecturally unusable.
   - **Hazard B:** a *successful* sim freeze may starve the stagnation gate — if TAA converges on a static frozen scene, consecutive frames could legitimately be near-identical and the gate could false-fail a healthy frozen-sim run.

## Probable causes of follower movement

- The freeze path is simply unimplemented: `freezeSimulation` is declared in the spec and never acted on.
- The current design deliberately *unpauses* before capture (correctly, per run-6) and has no mechanism that stops NPC/actor/physics/quest updates while rendering continues.
- Time-multiplier or menu-pause style freezing, the only mechanisms previously considered implicitly, are incompatible with the DD backend (Hazard A), so the freeze must be simulation-scoped only.

## Recommended approach

Treat M1 as a **measurement-first phase** (T1.x style): before any implementation, run an in-game diagnostic that engages `ToggleFreeCameraMode(true)` after the existing unpause step, captures N consecutive DD frames, and reports pairwise pixel-hash deltas plus actor positions. Pass criterion: presentation continues while actor positions stay fixed. Then:

- Redesign the stagnation gate for freeze mode (baseline-compare or N-consecutive-identical criterion) so a working freeze doesn't false-fail (Hazard B).
- Wire the declared spec fields (`freezeSimulation`, `simulationFrozen`) to report requested / verified / refused-with-reason.
- Keep freeze and sync separate (§4.5); settle interval and new-frame confirmation unchanged.
- Insert the sim restore step between camera and UI in the existing RAII-guard restore order (§19/§12.4.4); idempotent restore required.

## Major risks

- **Freeze-induced render stagnation** (Hazard A): the capture backend only returns on newly presented frames; a freeze that stops presentation deadlocks or fails the run.
- **Stagnation-gate false failure** (Hazard B): interaction between the pixel-hash gate and a converged static scene must be measured before shipping any freeze; the gate hashes only the first 1 MiB of pixels, so small TAA differences may or may not flip it.
- **Expectation mismatch:** freeze-sim improves *repeatability* (NPCs/physics) but does NOT fix the known visual-quality blockers — TAA accumulation (~0.195 overlap disagreement on static terrain), exposure drift (per-frame eye-adaptation gains 0.60–1.28), overlays. Those are wall-clock/render-time driven and remain the §12.3 render-target backend / temporal-median capture's job. Priority call for Bill: visual quality → render-target backend outranks sim freeze; deterministic test captures → M1 freeze is cheap and worth doing first.
- Per §12.3: no global disabling of rendering mods; ENB/CS remain documented limitations.

## Companion documents

- `M1_Existing_Implementation_Analysis.md` — source-code investigation of the current acquisition path.
- `M1_Engine_API_Investigation.md` — verified CommonLib APIs vs. hypotheses.
- `M1_Freeze_Mechanism_Comparison.md` — candidate mechanisms and expected behavior.
- `M1_Proposed_Architecture.md` — controller design and integration strategy.
- `M1_Test_Plan.md` — measurement-first test procedures and acceptance criteria.
- `M1_Open_Questions.md` — unresolved questions requiring runtime testing.

<!-- project: path:C:\Users\willi\.openclaw\workspace_dev -->
