# M1 — Test Plan (Measurement-First Simulation Freeze)

**Report-only.** No code modified. Date: 2026-12-18.
Scope: repeatable experimental procedures to validate candidate freeze mechanisms against the Desktop Duplication backend and the existing capture gates, before any implementation.

## 1. Test environment

- Player character standing in an outdoor environment.
- One active follower near the player.
- Several nearby NPCs (moving, not sandboxed into total stillness).
- Standard mod configuration (no rendering-mod disabling — §12.3 forbids it without authorization).

Primary measurement: **actor world positions before, during, and after each test**, preliminary positional tolerance **1 game unit** (tunable per measurement).

## 2. T1.x — Free camera freezeTime (`PlayerCamera::ToggleFreeCameraMode(true)`) — PRIMARY

- **What is changed:** after the existing unpause step (menus closed, `IsGamePausedCached()` false), engage `ToggleFreeCameraMode(true)`.
- **What remains operational (hypothesis to verify):** free-camera rotation/positioning, rendering/presentation, Desktop Duplication capture.
- **What is measured:** (a) pairwise pixel-hash deltas across N consecutive DD frames; (b) per-frame camera readbacks; (c) actor positions (player, follower, NPCs) sampled across the same frames.
- **How success is determined:** presentation continues (hashes differ, OR stabilize in a TAA-convergence pattern — not zero-delta) while actor positions stay fixed within tolerance.
- **State restoration:** `ToggleFreeCameraMode(false)` (or restore saved mode) + re-sample actor positions; verify they resume or remain coherent; verify `UI::GameIsPaused()` stayed false throughout.

## 3. T2.x — Global time multiplier = 0 (`BSTimer::SetGlobalTimeMultiplier(0)`)

- **What is changed:** SGTM set to 0 (save `QGlobalTimeMultiplier()` first).
- **What remains operational:** rendering (hypothesis: SGTM does not stop presentation); audio continues but pitch-affected (note as side-effect).
- **What is measured:** same as T1.x plus: whether NPC movement halts or merely slows; whether `useGlobalTimeMultiplierTarget` refresh fights the 0 (sample the multiplier readback across frames).
- **How success is determined:** actor movement stopped within tolerance AND presentation alive AND multiplier readback stable at 0.
- **State restoration:** restore saved multiplier; verify readback matches; check follower resumes normal behavior.

## 4. T3.x — AI suspension (per-actor)

- **What is changed:** nothing — **UNVERIFIED route, no API found in pinned headers**. Only investigate if T1.x/T2.x fail: first establish (via header inspection plus runtime probing) whether any supported suspension exists. Do not manipulate undocumented offsets.
- **How success is determined:** n/a until an API is verified.
- **State restoration:** n/a.

## 5. T4.x — Timer pause (menu-pause style / `Main::freezeTime`)

- **What is changed:** nothing — already effectively characterized by run 6: a render-freezing pause yields byte-identical DD frames → `RENDER_STAGNATION` by design.
- **What is measured (confirmation only, from existing run-6 data):** byte-identical frames while camera-state math keeps updating.
- **How success is determined:** it cannot succeed with this backend — recorded as rejected-by-architecture (Hazard A).
- **State restoration:** n/a (not executed).

## 6. T5.x — Combined freezing (freezeTime + SGTM=0)

- **What is changed:** both mechanisms engaged together (only after T1.x and T2.x individually pass).
- **What is measured:** same as T1.x plus multiplier stability plus layering side-effects (audio, animation residual).
- **How success is determined:** presentation alive + actors frozen + clean restore of both saved states.
- **State restoration:** reverse-order restore; verify both readbacks.

## 7. T6.x — Stagnation-gate interaction (Hazard B — mandatory for every passing mechanism)

- **What is changed:** mechanism from the passing test held for a long freeze window (≥ 30 s) with the camera static.
- **What is measured:** whether consecutive frame hashes converge to identical on a frozen scene, and after how many frames; whether the current gate (single-pair compare, first 1 MiB of pixels) would false-fail.
- **How success is determined:** the measurement defines the freeze-aware gate parameters (baseline-compare vs N-consecutive-identical, and the N value). No freeze ships without this.

## 8. Acceptance criteria summary

| Criterion | Threshold / evidence |
|---|---|
| Actor positions fixed during freeze | ≤ 1 game unit drift (player, follower, NPCs) across the freeze window |
| Presentation continues | consecutive DD frames captured; hashes differ or converge per TAA pattern (not instantaneous zero-delta) |
| Not a menu pause | `UI::GameIsPaused()` false throughout |
| Clean restore | saved states restored and verified by readback; follower/NPC behavior resumes coherently |
| Gate compatibility | freeze-aware stagnation parameters defined from T6.x measurement |
| Report discipline | assumed vs measured behavior reported separately per §9.2 for every test |

## 9. Separate acceptance questions (recommended, alongside positions)

- **Animation:** do idle/body animation loops halt with game-time stopped, or only at frame level? (Measure actor bone/root positions, not just the actor origin.)
- **Physics:** do dropped/havok objects freeze? (A dropped object is a useful probe.)
- **Environmental effects:** water, wind vegetation, particles — split game-time-driven (expected to stop) from wall-clock shader parts (expected to continue). These need separate acceptance criteria from actor position (they are *allowed* to continue per spec §4.5; the criterion is only that the class is characterized so expectations are honest).

<!-- project: path:C:\Users\willi\.openclaw\workspace_dev -->
