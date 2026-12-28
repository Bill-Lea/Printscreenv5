# PrintScreenV5 — M2 Freeze Simulation Implementation (Diagnostic-First)

**CLOSED — M2.2 finalization complete; M2.4 default flip.** Date: 2026-12-19 (M2.2);
M2.4: 2026-12-21. Follows
`pipeline_output\Printscreenv5\M1_Freeze_Assessment.md` (recommendations 1-3).
Two in-game verification runs drove two fixes (M2, then M2.1); the M2.2
close-out (this build) sets the final gates based on the verified evidence.

## M2.5 (2026-12-24): freeze always on

Supersedes the setting described below. The M2.4 default flip only reached new
installs, because a saved `PanoramaFreezeSim` = 0 still won.

- The MCM toggle, the MainQuest property, and the JSON key are gone;
  `StartPanorama` always passes True. An old JSON key is ignored.
- `Engage()` makes sure `Main::freezeTime` is set; frames are verified against
  the free camera AND that flag.
- Fixed: cancel and error paths restored the camera first and then called
  `ToggleFreeCameraMode(false)`, which toggles the free camera back ON.
  `Release()` is now idempotent and always runs before the camera restore.
- The panorama's .json reported `simulationFrozen: true` unconditionally; it
  now reflects the per-frame checks.
- The after-sweep actor probe now runs before the release, not after it.

In-game verification pending.

## What was implemented

`ToggleFreeCameraMode(true)` simulation freeze behind a `freezeSimulation` flag,
with actor-position diagnostics. **M2.4: the Papyrus-side default is now
TRUE for new installs** (`PanoramaFreezeSim = True` in
`Printscreen_MainQuest_Script.psc`) — the M2.2-verified freeze is the safe
default. Persisted user settings still win: the JSON load path uses a `-1`
sentinel and only overwrites on a real stored value, so an existing
`PanoramaFreezeSim` key (0 or 1) keeps the user's choice, and a missing key
(now only on fresh installs) gets the new default. The C++ `Config::
freezeSimulation` default remains false — the native default never gates the
mod behavior since the Papyrus layer always passes its property explicitly.
The stagnation gate is enforcing in all modes (M2.2).

### New module: `src/Panorama/PanoramaFreeze.h/.cpp`

Engine bridge for the freeze + diagnostics. §30 discipline: only pinned-header
APIs (`PlayerCamera::ToggleFreeCameraMode(bool)`, `IsInFreeCameraMode()`,
`ProcessLists::ForAllActors`, `TESObjectREFR::GetPosition()`/`formID`).

- `Engage()` — the M2.1 ordered engage (below) on the main thread;
  **observes** the state after every step. Never assumes success.
- `Release()` — `ToggleFreeCameraMode(false)`.
- `SampleActors(max)` — position probe of up to N actors via `ForAllActors`.
- `CompareActors(before, after, tol)` / `SampleJson(probe)` — engine-free,
  independently testable (matched by formID; reports matched/moved/max
  displacement).

### M2.1 ordered engage (supersedes the M2-era toggle + reacquire)

The first in-game run (2026-12-18, below) exposed the root defect:
`ToggleFreeCameraMode(true)` is a TOGGLE — called while the manually pushed
`kFree` state was active it DROPPED free mode instead of freezing time
(verified: `freeStateDropped: true`, 25/32 actors moved). M2.1 restructured
`Engage()` into an ordered, atomic main-thread sequence that runs BEFORE
`PanoramaCamera::Acquire`:
1. Snapshot the ORIGINAL pivot + true forward (world.rotate column 0) from
   the live WorldRootCamera BEFORE any state change.
2. Drop any active free state (ours or the user's console `tfc`).
3. `ToggleFreeCameraMode(true)` from the NORMAL state — the engine's own
   "tfc 1" path, so the time-freeze flag is set on the state it enters.
4. Re-seed that state with the original pivot (the toggle enters unseeded,
   like PushCameraState — Phase 2 run-2 verified).
`Acquire` then takes ownership of the already-frozen free state (no-op push,
re-seed from the live camera == the same pivot). `ReacquireAfterExternalDrop`
and the `FREEZE_REACQUIRE_FAILED` code were removed in M2.1 — the engage
order is correct now. Per-frame `simulationFrozen` metadata re-verifies at
every frame (`freezeEngaged && IsFreeCameraMode()`), never assuming from
engage time.

### `PanoramaCapture` (spec §12 + §4.5 + §24)

- `Config::freezeSimulation` (default false).
- Engage BEFORE camera acquire (M2.1 order: the freeze owns the free state
  first, then Acquire takes ownership of it); actor probe BEFORE engage
  (baseline).
- **Stagnation gate is ENFORCING in freeze mode again (M2.2)**: the
  observe-only phase (M2/M2.1) existed to answer Hazard B without
  false-failing a working freeze. The 2026-12-19 run answered it: with the
  freeze genuinely engaged the DD backend presented distinct frames every
  capture (`stagnationStreakMax: 0`), so identical hashes are a reliable
  frozen-render signal in freeze mode too. `RENDER_STAGNATION` is fatal for
  all runs again.
- Per-frame metadata now carries **`simulationFrozen`** (§24) — true only when
  the freeze call executed AND the state stayed/re-owned, never silently defaulted.
- Failure paths (incl. exceptions) always release the freeze; success releases
  it after the sweep, before camera restore.
- `FREEZE_REACQUIRE_FAILED` existed in M2 only; removed in M2.1 with the
  reorder (the engage sequence cannot drop the state anymore).
- Writes **`<basePath>\Diagnostics\FreezeDiag.json`** (§9.2 discipline —
  assumed AND measured):
  `freezeRequested`, `freezeCallExecuted`, `stillFreeCameraAfterToggle`,
  `freeStateDropped`, `engagementError`, actor counts/matched/moved/
  `actorMaxDisplacement`, `stagnationStreakMax`, `stagnationGateMode`,
  full `actorsBefore`/`actorsAfter` probes.

### Wiring (C++ default-off; Papyrus default-on since M2.4)

- `PanoramaController::Request::freezeSimulation` → capture config; completion
  payload gains `freezeSimulationRequested`, `freezeDiagnostics`,
  `freezeCallExecuted`, `freeStateDropped`; warning
  `SIMULATION_FREEZE_NOT_ENGAGED` when the call did not execute.
- `TakePanorama(..., Bool FreezeSimulation = False)` native + `.psc` declaration.
- `PanoramaFreezeSim` MainQuest property, JSON-persisted (`PanoramaFreezeSim`
  key, a stored value always wins; missing key = new-install default, True
  since M2.4).
- MCM Panorama page: new **"Freeze simulation (NPCs/physics)"** toggle with
  honest info text (does NOT fix TAA/exposure; writes FreezeDiag.json).

## Build + deploy history

- **M2 build** (2026-12-18 16:21): SHA256
  `FB04C33908D5CBFB95E0ED343E5F64262F0C78030EF2857E6871CC6926A8B111`;
  Papyrus 7/7 compiled + deployed (16:22). Superseded.
- **M2.4 Papyrus rebuild** (2026-12-21): recompiled the two changed scripts
  (`Printscreen_MainQuest_Script.psc`, `Printscreen_MCM_Script.psc`) —
  default flip + OutputWidth density info text — and deployed the fresh
  `.pex` files (see M2.4 deploy note below). No C++ changes; the M2.2 DLL
  remains current.

**M2.4 deploy record** (2026-12-21 17:23 CST): Papyrus batch compile
`7 succeeded, 0 failed` (all seven scripts, per compiler summary line);
`Printscreen_MainQuest_script.pex` (26,873 bytes) and
`Printscreen_MCM_script.pex` (32,832 bytes) copied to
`C:\Modding\Mo2\Mods\Printscreen\Scripts\` (timestamps verified 17:23).
In-game verification of the new-install default is pending the next test
run; a fresh-install check should show the MCM toggle ON by default, and a
profile with a stored `PanoramaFreezeSim` value must keep that value.
- **M2.1 build** (2026-12-19): SHA256 `7A8CC9D6…` (engage reorder + honest
  metadata; no Papyrus changes). Superseded.
- **M2.2 build** (2026-12-19 15:56, CURRENT): SHA256
  `7511333C54638E17F160A062A1FB38D3E4E24A7931DD3449270C0E8169FE5B64`,
  3,868,672 bytes, deployed to
  `C:\Modding\Mo2\Mods\Printscreen\SKSE\Plugins\Printscreen.dll`.
  5-unit tolerance + enforcing stagnation gate; no Papyrus changes
  (already-deployed `.pex` files remain valid).

## In-game verification history (both runs, evidence-based)

### Run 1 — 2026-12-18 23:37 (M2 build): FAILED, "freeze-did-not-take"

`C:\Pictures\test\Masterstroke\Panorama_20261218_233714_621\Diagnostics\FreezeDiag.json`

- `freezeCallExecuted: true` but `stillFreeCameraAfterToggle: false`,
  `freeStateDropped: true` — the toggle was called while our pushed `kFree`
  state was active, so it INVERTED the mode (console-tfc toggle semantics)
  instead of freezing time.
- Consequence: no freeze. 25 of 32 matched actors moved beyond the 0.01
  tolerance; `actorMaxDisplacement: 1468` units (NPCs walking freely).
- Presentation was healthy (`stagnationStreakMax: 0`, all frames distinct,
  clean stitch) and the pivot was preserved by the M2-era reacquire path —
  the run completed and produced a panorama, but of a LIVE world.
- Metadata bug exposed: `simulationFrozen` reported `true` from call
  execution, not verified state.

**Root cause → M2.1 fix:** the ordered engage (above). `simulationFrozen`
made honest (per-frame re-verification).

### Run 2 — 2026-12-19 15:20 (M2.1 build): SUCCESS, freeze verified

`C:\Pictures\test\Masterstroke\Panorama_20261219_152015_018\Diagnostics\FreezeDiag.json`

- `stillFreeCameraAfterToggle: true`, `pivotSeeded: true`,
  `freeStateDropped: false` — the ordered engage entered free camera WITH
  frozen time on the first try.
- **Hazard A closed:** presentation continued under the genuine freeze — all
  frames captured normally, `stagnationStreakMax: 0` (every frame distinct).
- **Freeze effectiveness:** all 32 sampled actors matched before/after; 16
  moved beyond the 0.01 tolerance but only by residual **idle drift**:
  `actorMaxDisplacement: 2.92` units (vs 1468 unfrozen). No actor walked,
  no physics chain ran — the world was genuinely frozen; tfc-freeze simply
  does not pin actors to sub-unit positions.
- Per-frame `simulationFrozen: true` honestly.

**Decision (Bill, M2.2 close-out):** accept the ~3-unit residual idle drift
as in-spec for the freeze's purpose (repeatability: no NPC/physics change in
stitch overlaps). Tolerance raised from 0.01 to **5.0 units** — wide enough
for the verified drift, orders of magnitude below any real unfreeze.

## M2.2 close-out (this build)

1. **Actor-movement tolerance: 5.0 units** — `PanoramaFreeze.cpp`
   `kActorToleranceDefault` and the `CompareActors` call in
   `PanoramaCapture.cpp` (rationale above).
2. **Stagnation gate returned to ENFORCING for freeze runs** — the
   2026-12-19 run answered M1 Hazard B (frames stay distinct under a genuine
   freeze), so `RENDER_STAGNATION` is fatal in all modes again.
   `stagnationGateMode` in FreezeDiag.json now reports `enforcing-freeze`.
3. Docs updated with both verification runs (this file).

Remaining known limitations (unchanged):
- Residual idle drift up to ~3 units is NOT pinned by tfc-freeze (accepted).
- Freeze does NOT fix the TAA grid (~0.195 overlap disagreement), exposure
drift (0.60-1.28 gains), or screen overlays — those remain gated on the
§12.3 render-target backend / temporal median work.

## How to verify a freeze run (ongoing)

After a freeze run, check `Diagnostics\FreezeDiag.json` (enable "Keep source
images" so Diagnostics survives success):
- `stillFreeCameraAfterToggle`, `pivotSeeded`: true → engage sequence OK.
- `actorsMovedBeyondTolerance` counts against the 5-unit tolerance:
  0 (or a small residual) → frozen; tens/hundreds → investigate.
- `actorMaxDisplacement` ≤ ~3 → idle drift (expected); ≥ ~10 → suspicious;
  hundreds+ → unfreeze (would have shown 1468+ class values).
- `stagnationStreakMax` = 0 → presentation healthy (now a hard gate again).
- `simulationFrozen` true in each `Source\FrameNNNN.json`.

## Expectations (unchanged from M1)

Freeze improves repeatability (NPCs/physics); it does NOT fix the TAA grid
(~0.195 overlap disagreement), exposure drift (0.60-1.28 gains), or overlays.
Those remain gated on the §12.3 render-target backend / temporal median.
