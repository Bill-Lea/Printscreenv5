# M1 — Engine API Investigation

**Report-only.** No code modified. Date: 2026-12-18.
Scope: pinned CommonLib headers (`build/_deps/commonlibsse-src`, commit e7863a7) and the current acquisition code (`PanoramaCapture.cpp`). Per spec §30 rule: never invent APIs; anything not verifiable in the pinned headers is explicitly marked UNVERIFIED.

## 1. Available engine mechanisms (verified against pinned headers e7863a7)

| Mechanism | Location | Assessment |
|---|---|---|
| `PlayerCamera::ToggleFreeCameraMode(bool a_freezeTime)` | `PlayerCamera.h:145` | **Primary candidate.** This is the engine's own `tfc` free-camera-with-frozen-time toggle. The panorama already pushes `kFreeCameraState`; the freeze variant is the engine-native way to halt actor/sim updates while the free camera keeps rendering. Screenshots under `tfc`-freeze demonstrably keep presenting in vanilla, so presentation is expected to continue — but this MUST be T1.x-measured in-game (the run-6 lesson: never trust metadata readbacks over the pixel-hash gate; the definitive proof is that consecutive DD frames differ). |
| `BSTimer::SetGlobalTimeMultiplier(float, bool)` + `QGlobalTimeMultiplier` | `BSTimer.h` | SGTM route. Setting the multiplier to ~0 slows game-time-driven animation. Drawbacks: affects audio pitch, does not cover wall-clock-driven shaders (water, wind, TAA jitter), and its interaction with `useGlobalTimeMultiplierTarget` (refreshed every frame from `bChangeTimeMultSlowly`) needs verification. Secondary/fallback candidate. |
| `RE::Main` RUNTIME_DATA `freezeTime` / `freezeNextFrame` (offsets 0x16/0x17) | `Main.h:93` | Raw bit writes into `Main`. Semantics undocumented; `freezeTime` likely the engine's internal halt used by load screens — too close to full render freeze (exactly what run 6 proved fatal). **Not recommended.** |
| `BSScript::IFreezeQuery::GetIsFrozen()` | `IFreezeQuery.h` | Script-system freeze query only; not a world-freeze control. Not relevant. |
| `UI::GameIsPaused()` | `UI.h:84` | Readback only (already used for the inverse check — the current code verifies the game is *not* paused before capture). |

## 2. Verification discipline

The distinction that governs this whole investigation:

- **Verified (in pinned headers):** the declarations and locations above — `ToggleFreeCameraMode` exists at `PlayerCamera.h:145`; `BSTimer` global-time-multiplier functions exist; the `Main` runtime-data freeze bits exist at `Main.h:93`; `IFreezeQuery::GetIsFrozen()` exists.
- **Assumed (needs in-game measurement):** that `ToggleFreeCameraMode(true)` keeps the Desktop Duplication presentation loop alive while halting actor/sim updates. Vanilla `tfc` behavior suggests it does, but the run-6 lesson is explicit — never trust a mechanism "working" because the function is called or because readbacks look right; the definitive proof is measured pairwise pixel-hash deltas across consecutive DD frames plus fixed actor positions. Everything in the "assumed" row is therefore **UNVERIFIED until T1.x measurement**.
- **Explicitly not recommended:** undocumented memory/bit manipulation (`Main::freezeTime`) without demonstrated technical justification, per the assignment's constraints.

## 3. What freeze will and will not stop (engine-behavior analysis)

| Simulation/render class | Expected under `ToggleFreeCameraMode(true)` | Basis |
|---|---|---|
| NPC movement / AI-driven actor updates | Stopped | This is the `tfc 1` freeze variant's known vanilla behavior; still to be measured at the position-probe level |
| Physics-driven change | Stopped (game-time driven) | Same; measure |
| Quest/game-time timers | Stopped | Game-time driven; measure |
| Character animation (idle loops) | Stopped or converged (game-time driven) | Measure |
| Water/wind/particle animation | **Partially** — game-time-driven parts stop; wall-clock shader parts remain | Spec §4.5 warning; needs measurement to split |
| TAA accumulation / temporal rendering | **NOT stopped** (wall-clock driven) | Spec §4.5 warning, confirmed by run-7 measurement (~0.195 disagreement on static terrain) |
| Auto-exposure / eye adaptation | **NOT stopped** (measured 0.60–1.28 gain span) | Run-7 measurement |
| Rendering / presentation | Expected to continue under `tfc`-freeze | **UNVERIFIED** — T1.x gate requirement (Hazard A) |
| Free-camera rotation & positioning | Continues (the panorama already drives `kFreeCameraState`) | Existing Phase-1 verified pure-pivot implementation |

## 4. Readback / verification surfaces available

- `BSTimer::QGlobalTimeMultiplier()` — readback for the SGTM route (restore verification).
- `UI::GameIsPaused()` — inverse check (already in use); confirms the freeze is NOT a menu pause.
- Per-frame metadata `simulationFrozen` (§24 spec) — declared in spec, currently unimplemented; recommended as the reporting surface for freeze requested / verified / refused-with-reason.
- Actor position sampling (player, follower, nearby NPCs) before/during/after freeze — the definitive behavioral probe for the test plan (see `M1_Test_Plan.md`).

## 5. Gaps requiring runtime answers

- Whether `ToggleFreeCameraMode(true)` can be engaged while the plugin's own `kFreeCameraState` push is active, or whether the plugin should drive the freeze variant directly instead of pushing the plain free-camera state.
- Whether the SGTM route's `useGlobalTimeMultiplierTarget` refresh loop fights a plugin-set multiplier to zero.
- Whether a frozen scene starves the render-stagnation gate (Hazard B — TAA convergence on a static scene) — see `M1_Open_Questions.md`.

<!-- project: path:C:\Users\willi\.openclaw\workspace_dev -->
