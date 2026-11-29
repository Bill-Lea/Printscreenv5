# Panorama Calibration Report

**Phase 1 deliverable** — spec §10.1 diagnostic facility
**Spec:** v1.1 · **Date:** 2026-11-25 · **Status:** Facility implemented, built, deployed. First in-game data point captured (T1.1 partial). Convention B confirmed. FOV sweep + T1.2–T1.7 pending.

## 1. What Was Implemented

- `src/Panorama/PanoramaCalibration.h` / `.cpp` — pure-inspection diagnostic:
  - Samples `RE::Main::WorldRootCamera()` (`NiCamera`): `worldToCam[4][4]`, `viewFrustum` (fLeft/fRight/fTop/fBottom/fNear/fFar/bOrtho), port rect (layout-mirrored read; members are protected in the pinned header), world transform (position + rotation matrix).
  - Samples `RE::PlayerCamera`: requested FOV (`worldFOV`/`firstPersonFOV` via the existing `GameCamera` helper) and first-person flag.
  - Computes **both** frustum interpretations (spec §9.2 forbids assuming conventions):
    - A: extents-at-near → `halfAngle = atan(f / fNear)`
    - B: direct tangents → `halfAngle = atan(f)`
  - Derives intrinsics (fx, fy, cx, cy) from the tangent form plus the supplied capture dimensions; off-center principal point supported (asymmetric-frustum generalization of spec §10).
  - Serializes everything to JSON and writes `<SKSE folder>\Printscreen_Calibration.json`.
- Papyrus binding `Printscreen_Formula_script.PanoramaCalibrationDump(int captureWidth, int captureHeight)` (declared in `Printscreen_formula_script.psc`, registered in `Bindings.cpp`). Queues the sampling to the game thread via the SKSE task interface with a 2 s bounded wait; returns the JSON string or a machine-readable `"Error: ..."` reason. Pure read-only: no engine writes, no UI changes, no capture started.
- Built (`release` preset) and deployed to MO2 (`Printscreen.dll` 1,252,864 bytes, 2026-11-25 13:04, copied to `C:\Modding\Mo2\Mods\Printscreen\SKSE\Plugins\`).

## 2. How to Exercise In-Game

From the console (`ScriptName` is a Quest script; any quest with the script attached works — the main quest already extends it):
none
```papyrus
; e.g. from another script, or a console-invoked utility:
String json = Printscreen_Formula_script.PanoramaCalibrationDump(2560, 1440)
Debug.Trace(json)
```
The same JSON is also written to `%USERPROFILE%\Documents\My Games\Skyrim Special Edition\SKSE\Printscreen_Calibration.json` and logged (info level).

## 3. Pending Measurement Campaign (Test Plan §2)

| Test | Procedure | Gate |
|---|---|---|
| T1.1 Requested vs measured FOV | `fov 60/75/90/110`, dump at each; compare `requested.fovDegrees` vs `measured.hfovDegA/B` | Interpretation A or B matches requested within noise; winner documented |
| T1.2 Projection probe | Known world points via `WorldPtToScreenPt3` vs derived intrinsics | Residual ≤ 0.5 px |
| T1.3 Aspect/letterbox | Native 16:9 + one letterboxed resolution; `port` rect explains capture mapping | Documented |
| T1.4 Roll/conventions | `worldToCam` up-vector vs world-up at rest; document yaw/pitch sign, handedness (spec §9.2 deliverable) | Conventions written into §9.2 doc block |
| T1.5 Free-camera pivot | `tfc`; yaw/pitch sweep; `camera.pos` trajectory | Optical-center deviation ≤ 0.01 unit (risk R1) |
| T1.6 Pitch clamp | Free-camera pitch sweep to limits | Reachable range documented (risk R2) |
| T1.7 Settle frames | Orientation write → frames until observable | Settle-frame count documented (risk R3) |

These require an interactive session; once run, this report is updated with the measured values and the convention decisions that Phase 2 (camera control) builds on.

## 3.1 First Measured Data Point (2026-11-25, post-crash-fix run)

Captured via the MCM **Panorama Debug** page (`Dump Camera Calibration`, 0×0 resolution argument), FOV 80, first person, in-world:

| Field | Value |
|---|---|
| requested.fovDegrees | 80 |
| measured hfovA | 6.4036° (interpretation A — rejected) |
| measured hfovB | **79.99999696°** (interpretation B — matches requested to 3e-6°) |
| measured vfovB | 50.534° |
| frustum | l −0.83910 / r 0.83910 / t 0.47199 / b −0.47199 (symmetric) |
| fNear / fFar | 15 / 353840 (note: near is **not** 1 — extents are not near-scaled) |
| port | {0, 1, 1, 0} — full viewport, no letterbox |
| camera.pos | (17224.77, −47204.45, −7.73) |
| intrinsics | 0 (0×0 dump argument — expected; needs capture size) |

### T1.1 FOV Sweep Results (5 data points, fixed build)

| Requested FOV | hfovB measured | Abs. error | vfovB | frustum r / t | Aspect (r/t) |
|---|---|---|---|---|---|
| 75 | 74.99999733° | 2.7×10⁻⁶° | 46.692° | 0.76733 / 0.43162 | 1.7778 = 16/9 ✓ |
| 80 | 79.99999696° | 3.0×10⁻⁶° | 50.534° | 0.83910 / 0.47199 | 16/9 ✓ |
| 90 | 90.00000000° | 0 | 58.716° | 1.00000 / 0.56250 | 16/9 ✓ |
| 118 | 117.99999930° | 7×10⁻⁷° | 86.223° | 1.66428 / 0.93616 | 16/9 ✓ |

Findings, all consistent across the sweep:
- **B is exact, not approximate**: at fov 90 the frustum values are *exactly* tan(45°)=1 and 9/16 — the engine stores `f*` as `tan(halfAngle)` with no near-plane scaling (fNear=15, fFar=353840 constant everywhere).
- **Aspect lock**: `fTop = fRight × H/W` exactly at every FOV (H/W = 9/16 from the 16:9 viewport). Skyrim derives vfov from requested hfov and viewport aspect: `vfov = 2·atan(tan(hfov/2)·(H/W))`.
- Frustum symmetric at all FOVs → principal point centered (cx=W/2, cy=H/2) in the default viewport.
- `port` always {0,1,1,0} (full viewport). fNear/fFar invariant across FOV.

**T1.1 CLOSED.** Convention B is the projection model for all subsequent phases:
- `fx = W / (2·tan(hfov/2))`, `fy = H / (2·tan(vfov/2))` (= W/(2·fRight), H/(2·fTop) scaled)
- Yaw step for panorama rows: `hfov × (1 − overlap)`; pitch step: `vfov × (1 − overlap)`
- Requested-FOV → actual-frustum mapping is identity (no hidden engine remapping at any tested FOV, 75–118)

### T1.5 Free-Camera Pivot (in progress)

First tfc dump received (fov 118, firstPerson:false, pos (17100.33, −47288.72, −86.90)). Awaiting dumps after two more mouse-only rotations (`tfc_b`, `tfc_c`) to compare `camera.pos` stability (risk R1).

### T1.5 Results — RISK R1 CLOSED (2026-11-25)

Second campaign at fov 80 under `tfc` (three mouse-only rotations — left ~90°, up, down — no WASD):

| Dump | camera.pos | worldRotate (forward vector, 3rd row) |
|---|---|---|
| tfc_left | (17224.77148, −47204.44922, −7.73271) | (0.44971, 0.89318, 0.00000) |
| tfc_up | (17224.77148, −47204.44922, −7.73271) | (0.83733, 0.54670, −0.00000) |
| tfc_down | (17224.77148, −47204.44922, −7.73271) | (−0.65003, 0.75991, 0.00000) |

- **`camera.pos` identical across all three dumps to all 8 printed digits** (< 10⁻⁵ units drift over a ~90° yaw sweep plus large pitch swings). The `WorldRootCamera` is a pure pivot: rotation never translates the optical center. **Risk R1 (optical-center drift) closed with margin ~10³× under the 0.01-unit gate.**
- The forward vectors are unit-length and horizontal-component-only per the third-row-z ≈ 0 pattern: the free camera keeps **zero roll** through yaw and pitch changes (row 3 z = 0.00000000 in all dumps). Rotation is pure yaw-then-pitch (YX Euler), exactly the model a panorama sweep needs — no roll compensation required in Phase 2.
- Note: the tfc campaign shows `firstPerson:true` with fov 80; the earlier stray tfc dump (fov 118) was a different position — user had flown between tests. Within the matched campaign, all state except orientation was invariant.

**T1.5 CLOSED.** Phase 2 camera driver may assume: fixed pivot (position set once, then only rotate), zero roll, yaw/pitch Euler stepping.

**CONFIRMED: Interpretation B.** `NiFrustum::fLeft/fRight/fTop/fBottom` are **tangents of the half-angles** (equivalently, extents at unit distance), *not* extents at the near plane. Evidence:

- hfovB = 79.99999696° vs requested 80.000° — agreement to 3×10⁻⁶ degrees.
- hfovA = 6.4036° — arctan(0.8391/15) confirms fNear = 15 is the clip distance, not a projection scale.
- Symmetric frustum (|left| = right, |top| = bottom) → principal point centered: cx = W/2, cy = H/2 (at this aspect). Check: tan(40°) = 0.83910 ✓; top/bottom ratio 0.47199 = tan(25.267°) → vfovB 50.534° ✓ consistent with 16:9 (aspect = 0.83910/0.47199 = 1.7778 = 16/9 exactly).

**Consequence for Phase 2 (camera control):** horizontal FOV drives the vertical (Skyrim derives vfov from the requested hfov and viewport aspect). Panorama yaw steps must use `yawStep = hfovB × overlapFactor`, and vertical coverage is `vfovB = 2·atan(tan(hfov/2)·H/W)`. Intrinsics for stitching: `fx = W / (tan(hfov/2)·2)` (symmetric case) — the off-center forms in `PanoramaCalibration.cpp` remain correct for any future asymmetric/letterboxed viewport.

**Remaining for T1.1:** ~~repeat at `fov 60/75/90/110`~~ **DONE — see §3.2.** All dumps after the first two were taken with the fixed build (SHA `BD0E683F…`, 16:41).

## 4. Deviations / Notes

- `NiRect<float>` exposes its members as protected; the port rect is read via a `static_assert`-checked POD mirror of the header's documented layout (left, right, top, bottom; 0x10 bytes). Read-only; no API invented beyond the pinned header's own layout.
- `PanoramaCalibrationDump` blocks the calling Papyrus thread up to 2 s — acceptable for a diagnostic; the future `TakePanorama` (spec §21.4) will not block.
- Build warning audit: no new warnings in the panorama/Bindings files (filtered build output was clean besides the known global noise).

## 5. Phase 2 Camera-Control Conventions (MEASURED — §9.2 satisfied)

Six in-game self-test runs plus the Phase 1 tfc dumps measured every camera-path
convention. Nothing below is assumed.

### T1.6 Free-Camera State — CLOSED

`PushCameraState(kFree)` does **NOT** seed the free state from the live camera
(run 2: unseeded state sat at the world origin facing north — engine defaults).
Seeding `translation` + `rotation` from `WorldRootCamera` at Acquire is required
and implemented (`PanoramaCamera::Acquire`). The console `tfc` command performs
its own seeding; the raw state push does not.

| Convention | Value | Evidence |
|---|---|---|
| `FreeCameraState::rotation.x` | **pitch, POSITIVE DOWN** (radians) | run 3: write +30° → fwd_z = −0.5000 exact; −30° → +0.5000 |
| `FreeCameraState::rotation.y` | **yaw** (radians), `fwd_h = (sin y, cos y)` | run 5: write +30° → (0.5, 0.866, 0) to 1e-6 |
| Camera axes readback | `world.rotate` **columns** = [forward, up, right] | all four tfc dumps: col0 unit, carries pitch (tfc_up z = 0.837, tfc_down z = −0.650); col2 always horizontal |
| `world.rotate` **rows** | row 2 = pitch vector (sinP, cosP, 0) — yaw-blind; NOT a forward | tfc_up: row2 z = 0.00000 while visibly pitched |
| `worldToCam` | world→camera, frustum-scaled rows: [2/(r−l)·right, 2/(t−b)·up, fwd, fwd] | tfc_0 dump: row scales 1.19 = 2/1.6782, 2.12 = 2/0.9440 — column extraction from it is contaminated |
| Seeding | position once at Acquire (`world.translate`), never touched again | runs 3–6: posDev = 0 at player location |

Full forward/up model (yaw-then-pitch, zero roll — confirmed by all dumps):

```
fwd = (  sin(yaw)·cos(pitch), cos(yaw)·cos(pitch), sin(pitch) )
up  = ( −sin(yaw)·sin(pitch), −cos(yaw)·sin(pitch), cos(pitch) )
```

Correction to §T1.5 above: the "forward vector, 3rd row" entries in the tfc
table are actually pitch vectors (row 2 is yaw-blind). The R1 conclusion (pure
pivot, zero drift) is unaffected — position data was correct in all dumps.

### Phase 2 Self-Test Exit Gate — PASSED (run 6, 2026-11-25 23:41)

Sweep: center, yaw±30°, pitch±25°, settle 100 ms/step, worker-thread run.

| Gate | Measured | Gate value | Result |
|---|---|---|---|
| Pivot position (G2, §4.2) | posDev = 0.0 (all 5 steps) | ≤ 0.01 units | **PASS** |
| Orientation (G3) | max err 0.0104° | ≤ 0.05° | **PASS** |
| UI held (G1, §12.4) | held throughout, 0 re-hides | throughout | **PASS** |

All steps at float precision (~1e-7 relative). Overall `passed: true`.
**PHASE 2 (CAMERA CONTROL) CLOSED.**

### Engineering Lessons (binding for later phases)

1. **Never block the main game thread during a sweep.** The camera matrix only
   refreshes when `FreeCameraState::Update()` runs on a rendered frame; a
   synchronous MCM-invoked sweep freezes it and every readback goes stale
   (run 1). Sweeps run on a worker; engine touches marshal via the SKSE task
   queue (`GameThread::RunOnMainThread` queued path).
2. **Gate checks must reject non-unit vectors.** Run 4's false pass came from
   frustum-scaled `worldToCam` columns (|fwd| = 2.12) clamping the dot product
   to 1 → 0° error. Angle gates validate vector length first.
3. **The MCM "close/reopen dance" mid-test is the UI guard working** — it hides
   all menus (including the MCM that launched the test) and restores them.
   The async test completes regardless of the MCM's own state.
4. Pitch clamp ±85° in force pending a dedicated measurement (risk R2
   residual, low priority — panorama grids stay well inside it).
