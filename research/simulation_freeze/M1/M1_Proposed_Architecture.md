# M1 — Proposed Architecture (SimulationFreezeController)

**Report-only.** No code modified. Date: 2026-12-18.
Scope: recommended architecture for a simulation-freeze component integrated with the existing `PanoramaCapture.cpp` acquisition path. Conceptual operations only — no implementation in this phase.

## 1. Component: SimulationFreezeController

Conceptual interface (assignment-mandated naming):

    SaveState()
    Freeze()
    VerifyFrozen()
    Restore()
    IsFrozen()

These are conceptual operations, not requirements to implement code.

## 2. Recommended design

### Internal state management
- One controller instance per capture session (mirrors the `PanoramaUIGuard` / `PanoramaCamera` RAII guard pattern already proven in the codebase).
- Saved state: current free-camera/freezeTime mode, `QGlobalTimeMultiplier()` value (if the SGTM fallback is engaged), and a `frozenVerified` flag with refusal reason.
- Idempotent `Restore()` — safe to call more than once (destructor + explicit call), matching the existing guards' teardown discipline.

### Freeze sequencing (start of acquisition)
1. Existing sequence unchanged through the unpause step: `ClosePausingMenus()` → `IsGamePausedCached()` loop → confirmed unpaused (§3 of the existing-implementation analysis).
2. **Then** engage `PlayerCamera::ToggleFreeCameraMode(true)` (primary; SGTM=0 fallback only if T1.x measurement shows freezeTime insufficient).
3. `VerifyFrozen()`: actor-position probes (player, follower, nearby NPCs) sampled over a few presented frames + `UI::GameIsPaused()` still false (proves it is a sim freeze, not a menu pause).
4. Report outcome into per-frame metadata §24 `simulationFrozen`: freeze **requested / verified / refused-with-reason** — never silently default (wires up the currently-dead spec field).

### Verification methods
- Primary: actor world positions sampled across N presented frames during freeze (tolerance per the test plan, preliminary 1 game unit).
- Secondary: presentation-continues proof — pairwise pixel-hash deltas across consecutive DD frames either differ or stabilize in the TAA-convergence pattern (NOT zero-delta, which would indicate Hazard A).
- Readbacks (`QGlobalTimeMultiplier`, pause checks) are secondary evidence only — run-6 lesson: never trust readbacks over pixel-hash measurement.

### Restoration sequencing (end of acquisition)
- Existing order (§19/§12.4.4) extended: camera → **sim freeze restore** → UI. The controller's `Restore()` inserts between camera and UI restore.
- Restore exactly what was changed and nothing else: toggle freezeTime back off, restore saved time multiplier (if used). Do not touch pause states, AI states, or camera modes the plugin did not modify — the design must not change states established by other Skyrim systems or mods.
- Failure-safe teardown: RAII destructor covers user cancellation, capture failure, camera failure, and plugin exceptions; Papyrus interruption is covered because restore is native-side RAII, not dependent on Papyrus continuation.

### Diagnostic logging
- Log freeze engage, verification result (with measured deltas), any refusal reason, and restore completion — same log style as the existing gates (`RENDER_STAGNATION`, `PIVOT_DRIFT` produce structured fail reasons).

## 3. Required gate redesign: freeze-aware stagnation mode (Hazard B)

The current render-stagnation gate (identical hash to previous frame → fail) will false-fail a correctly frozen scene once TAA converges. In freeze mode the gate must:

- Compare against a **baseline frame captured before freeze** rather than the immediately-previous frame, **or**
- Require **N consecutive identical frames** (N > 1, tunable) rather than one pair to declare stagnation.

The choice must be driven by the T1.x measurement of pairwise hash deltas on a frozen scene; the gate hashes only the first 1 MiB of pixels, so measured TAA behavior determines whether single-pair comparison survives at all.

## 4. Keep freeze and sync separate (spec §4.5)

- The settle interval (250 ms) and `AcquireNextFrame`-new-frame confirmation are unchanged by freeze; the deferred settle-frames-vs-presented-frames item (§12.4.3) should land alongside this work but is a separate mechanism.
- No global disabling of rendering mods (§12.3); ENB/CS remain documented limitations.

## 5. Threading / engine-thread requirements

- `ToggleFreeCameraMode`, `BSTimer` calls, and `UI` queries are engine-state mutations and must occur on the thread the existing capture path already uses for these operations — the controller must be driven from the same call site as `PanoramaCamera` aiming (no new threads, no cross-thread freeze toggles).
- All engine reads/writes in `Freeze()`/`VerifyFrozen()`/`Restore()` happen inside the existing per-orientation sequencing, never concurrently with it.

## 6. Interaction with PanoramaScanner

- The controller brackets the whole capture group (or per the future request semantics of `PanoramaRequest::freezeSimulation`), engaged after unpaused-verification, released in the reverse RAII order.
- `VerifyBeforeFrame` / per-frame validation is unchanged; the controller adds only a pre-frame sim check and a metadata write per frame (`simulationFrozen`).

## 7. Expectation setting (restated)

This controller is a *repeatability* win (NPCs/physics/quest change removed), not a visual-quality fix. The measured seam/grid causes (TAA ~0.195 disagreement, exposure drift 0.60–1.28, overlays) are wall-clock/render-time driven and remain the §12.3 render-target backend / temporal-median capture's job. Priority call for Bill: visual quality → render-target backend first; deterministic captures → M1 freeze is cheap and worth doing first.

<!-- project: path:C:\Users\willi\.openclaw\workspace_dev -->
