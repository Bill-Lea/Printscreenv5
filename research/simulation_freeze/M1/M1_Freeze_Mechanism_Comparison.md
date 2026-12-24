# M1 — Freeze Mechanism Comparison

**Report-only.** No code modified. Date: 2026-12-18.
Scope: candidate mechanisms measured against the pinned CommonLib headers (commit e7863a7) and the Desktop Duplication capture backend's constraints. Per spec §30: no invented APIs; unverifiable behavior is marked UNVERIFIED.

## 1. Comparison table

| Mechanism | Primary purpose | Expected effect | Risks |
|---|---|---|---|
| **Free camera freezeTime** (`PlayerCamera::ToggleFreeCameraMode(true)`, `PlayerCamera.h:145`) | Camera-related time freezing (engine `tfc 1`) | Halts actor/sim updates while the free camera keeps rendering; presentation expected to continue | Incomplete simulation freeze (wall-clock shaders/TAA continue); "presentation continues" is UNVERIFIED until measured against the DD backend (Hazard A) |
| **Global time multiplier = 0** (`BSTimer::SetGlobalTimeMultiplier`, `BSTimer.h`) | Stop game-time progression | Slows game-time-driven animation/NPC movement to a standstill | AI may continue processing (game-time-scaled, not necessarily halted); audio pitch side-effects; does not cover wall-clock shaders; `useGlobalTimeMultiplierTarget` refresh interaction UNVERIFIED |
| **AI suspension** (individual actor) | Stop NPC decision processing | Halts actor AI updates individually | Actor state restoration risk; no verified supported global mechanism found in the pinned headers — **UNVERIFIED** as a route; high per-actor complexity; not recommended for M1 |
| **Timer pause** (`Main` RUNTIME_DATA `freezeTime`/`freezeNextFrame`, `Main.h:93`; menu-pause style) | Suspend timer-driven processing | Full halt — including presentation | Rendering/camera interference: run-6 proved a render-freezing pause yields byte-identical DD frames → `RENDER_STAGNATION` by design. **Not recommended.** |
| **Combined approach** | Comprehensive simulation freeze | Freeze-time + (optional) SGTM=0 layered; presentation-only systems left alone | Interaction between systems; stagnation-gate redesign required (Hazard B); restore sequencing complexity |

## 2. Per-mechanism detail (assignment checklist)

### 2.1 Free camera freezeTime
1. CommonLib class: `RE::PlayerCamera`.
2. Function/property: `ToggleFreeCameraMode(bool a_freezeTime)`.
3. Header location: `PlayerCamera.h:145`.
4. Documented: declared in pinned CommonLib headers (verified).
5. Behavior known or requires experimentation: **requires experimentation** — vanilla `tfc` behavior strongly suggests sim-halt with continued presentation, but the DD-backend interaction is UNVERIFIED and is the primary T1.x measurement.
6. Suitable for PrintscreenV5: **Yes — primary candidate.** The panorama already drives `kFreeCameraState`, making this the native extension of the existing camera path.

### 2.2 Global time multiplier = 0
1. Class: `RE::BSTimer`.
2. Function/property: `SetGlobalTimeMultiplier(float, bool)` / `QGlobalTimeMultiplier()`.
3. Header location: `BSTimer.h`.
4. Documented: declared in pinned headers (verified).
5. Known/experimental: **requires experimentation** — `useGlobalTimeMultiplierTarget`/`bChangeTimeMultSlowly` per-frame refresh interaction UNVERIFIED.
6. Suitable: **Secondary/fallback** — audio pitch and incomplete coverage (AI continues; wall-clock shaders unaffected) limit it.

### 2.3 AI suspension (per-actor)
1. Class: no verified supported global AI-suspension API found in the pinned headers.
2. Function/property: **UNVERIFIED** — do not invent.
3. Header location: n/a.
4. Documented: no.
5. Known/experimental: requires investigation beyond M1 if pursued.
6. Suitable: **Not recommended for M1** — high complexity, actor-state restoration risk, and freezeTime covers the same need natively.

### 2.4 Timer pause (menu-pause style / `Main::freezeTime`)
1. Class: `RE::Main` RUNTIME_DATA.
2. Property: `freezeTime` / `freezeNextFrame` (offsets 0x16/0x17).
3. Header location: `Main.h:93`.
4. Documented: declared but semantics undocumented.
5. Known/experimental: raw bit-writes; behavior likely matches the engine's load-screen full halt — which run 6 proved produces byte-identical frames.
6. Suitable: **No.** Architecturally incompatible with the DD backend (Hazard A) and uses undocumented memory manipulation.

### 2.5 Combined approach
1. Classes: `PlayerCamera` + `BSTimer` (+ existing `UI` readbacks).
2. Functions: `ToggleFreeCameraMode(true)` + optional `SetGlobalTimeMultiplier(0)`.
3. Locations: `PlayerCamera.h:145`, `BSTimer.h`.
4. Documented: both declared in pinned headers.
5. Known/experimental: layering interaction requires measurement; freeze-mode stagnation-gate behavior (Hazard B) must be re-validated.
6. Suitable: **Recommended only after the single-mechanism T1.x measurements** — do not combine until each layer's presentation behavior is individually verified.

## 3. Decision

The single recommended candidate is **`ToggleFreeCameraMode(true)` engaged after the existing unpause step**, validated measurement-first (see `M1_Test_Plan.md`), with SGTM=0 held in reserve as a fallback. Timer-pause and `Main` bit-writes are rejected (Hazard A); per-actor AI suspension is rejected for M1 (complexity, no verified API). Any chosen mechanism must pass the two-hazard test: presentation continues (Hazard A) and the stagnation gate does not false-fail on a correctly frozen scene (Hazard B — gate redesign documented in `M1_Proposed_Architecture.md`).

<!-- project: path:C:\Users\willi\.openclaw\workspace_dev -->
