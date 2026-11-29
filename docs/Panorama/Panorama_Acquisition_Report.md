# Panorama Acquisition Report

**Phase 4 deliverable** — spec §12
**Spec:** v1.1 · **Date:** 2026-11-26 · **Status:** CLOSED — run 7 passed the Phase 4 exit gate.

## 0. Run 6 Results (first in-game capture)

The first real run produced a **perfect metadata set** and **byte-identical
PNGs** — the latter being the defect, not a fluke:

- **Self-test (Phase 2 exit gate): CLOSED.** `passed: true`, max orientation
  error 0.0104° (gate 0.05°), zero pivot drift, UI held through the sweep.
- **Metadata:** 18/18 frames, camera position locked to the same point across
  all frames, rotation matrices stepping exactly through the plan grid
  (yaw 0→150 in 30° steps × pitch rows +10/−10/−30), `showMenus:false`
  throughout, FOV 80° measured live (user's in-game FOV).
- **Defect:** all 18 PNGs byte-identical (same MD5) — the rendered view never
  followed the camera. Root cause: the capture starts from the MCM, a
  **pausing menu**. `ShowMenus(false)` (UIController::HideAll) only stops
  menu/UI rendering; it does NOT close the menu stack or unpause the game.
  Under pause, `FreeCameraState::Update()` still runs (hence perfect camera
  state metadata) but the world render is frozen — Desktop Duplication
  faithfully captured the same frozen frame 18 times.

### Run 7 (exit gate): PASSED

Unpause fix + stagnation gate verified in-game: MCM closed itself, HUD hid,
the camera sweep was visible, 18/18 frames captured with distinct pixel
content (per-frame hashes all unique; 4.4–5 MB PNGs vs the frozen run's
byte-identical 1.6 MB), camera position locked across all frames,
rotation stepping exactly through the plan, UI held and restored.
**Phase 4 closed.**

### Run-6 fixes (deployed 17:23, SHA 35743543…)

1. **Unpause before sweeping:** after the UI guard acquires, the capture
   closes every open pausing menu via `UIMessageQueue::AddMessage(kHide)`
   (the engine's normal menu-close path, same as the menu's own Exit
   button), waits up to 2 s, and fails with `GAME_PAUSED` if the game is
   still paused. Note: the MCM is expected to close when its own option
   handler triggers the capture — that's now part of the design, not a bug.
2. **Render-stagnation gate:** every frame's pixels are hashed; a hash
   identical to the previous frame fails the run with `RENDER_STAGNATION`.
   A genuinely identical frame is impossible during a live sweep (TAA,
   animation, water, lighting always vary). A frozen render can never
   silently pass again.
- CommonLib note: SE `IMenu` carries no name member (VR only); menu
  enumeration goes by name via `UI::GetMenu` + `OnStack()`, using the
  same menu-name set as `MenuEventSink` (now exposed via
  `MenuEventSink::GetPauseOrInputMenus()`).

## 1. What Was Implemented

- `src/Panorama/PanoramaCapture.h` / `.cpp` — the acquisition controller:
  - **Capture sequence (§12.1):** UI guard acquire (hide + verify + settle) BEFORE
    any camera movement → per orientation: `AimTo` → settle wait → per-frame UI
    verify (§12.4.3, rehide budget) → frame acquire → camera metadata sample at
    acquire time → image validation → PNG encode + JSON metadata write → next.
    After the last orientation: camera restore FIRST, then UI restore (§12.4.4/§19).
  - **Reuse (§12):** `FrameAcquirer` (Desktop Duplication), `StillEncoder` (PNG),
    `GameCamera` (live FOV), `UIController`/`MenuEventSink` via `PanoramaUIGuard`,
    `PanoramaCamera` (Phase 2), `PanoramaScanPlanner` (Phase 3), `CancellationToken`.
  - **Async model:** `Start()` spawns a worker (Phase 2 lesson: never block the
    main thread during a sweep — the camera matrix only refreshes on rendered
    frames). All engine touches marshal via `GameThread::RunOnMainThread`.
  - **Output layout (§23):** `<basePath>\Source\FrameNNNN.png` + `FrameNNNN.json`,
    `<basePath>\Diagnostics\ScanPlan.json`. Existing files are never silently
    overwritten (`OUTPUT_DIR_NOT_EMPTY`).
- **Per-frame metadata (§8.2):** frame id, timestamp, width/height, camera world
  position, orientation quaternion (Shepperrd from the measured column-basis
  rotation matrix), rotation matrix, view matrix (unscaled world→camera),
  projection matrix (convention-B tangents, D3D depth range), effective
  hfov/vfov, near/far, intrinsics (fx/fy/cx/cy), scan-relative yaw/pitch,
  viewport, pixel format, backend, `showMenus` readback at acquire time.
- **Papyrus bindings:** `PanoramaCaptureStart(hCov, vCov, overlap, settleMs, basePath)`
  + `PanoramaCapturePoll()` — same async start/poll pattern as the self-test.
- **MCM:** "Run Phase 4 Test Capture (180×60)" button on the Panorama Debug
  page; base path = user's configured screenshot folder + `Panorama001`.

## 2. §12.2 Synchronization (documented approach + caveat)

`AcquireNextFrame` only returns when the compositor presents a NEW frame —
a successful acquire IS the "newly rendered frame is available" confirmation
(§12.1 step 5); no fixed sleep is accepted as synchronization. The residual
caveat is documented in the header and here: Desktop Duplication cannot
guarantee the presented frame corresponds to the *requested* orientation
(presentation latency, DWM composition). Mitigation: the settle interval
(250 ms default) bounds the mismatch, and per-frame metadata records the
ACTUAL camera state at acquire time — Phase 5 stitches from actuals, not
requests. A future render-target backend (§12) removes the caveat; true
frame-identifier sync (§12.2 "investigate") is deferred to that backend.

## 3. Deferred Items (spec-compliant)

- **§12.3 image consistency** (TAA, auto-exposure, motion blur, vegetation
  animation): NOT addressed in this phase. Nothing is disabled globally (per
  spec). The 250 ms settle mitigates temporal effects; the residual
  inconsistency set is to be documented after the first real capture run.
- **§12.4.5 out-of-game overlays** (ENB/ReShade/Steam overlays): captured by
  Desktop Duplication; documented limitation, future backend removes it.
- **§12.5 player model hiding:** `hidePlayerModel` not yet implemented; the
  nadir region will be treated as uncovered in Phase 5 (coverage mask) per
  the spec's fallback. Needs a verified CommonLib mechanism before enabling.
- **Settle-frames vs settle-ms:** still time-based (§12.4.3 wants presented-
  frame counting; T1.7 measurement pending). The UI guard's settle is frame-
  approximated; per-orientation settle is 250 ms.

## 4. Engineering Notes

- `NiCamera` frustum lives in `GetRuntimeData2()` (not RUNTIME_DATA) — the
  pinned header splits runtime data blocks; Phase 1's calibration path was
  the correct reference.
- `RE::UI::IsShowingMenus()` is a singleton member call.
- `EncodeResult` is a struct (`success`/`error`), not an enum.
- Papyrus string literals: raw `\` is a lexer error (mismatched character);
  backslashes must be doubled (cost one compile cycle on the MCM info text).
- `util::` namespace for UTF conversion helpers (not `stringutils::`).
- CMake glob re-ran (CONFIGURE_DEPENDS) and picked up the new module without
  manual reconfigure — the Phase 2 build fix working as intended.

## 5. Deployed

- `Printscreen.dll` 1,333,760 bytes, SHA `FC70BB28…`, 2026-11-26 15:23
- All 7 Papyrus scripts recompiled (7/7) and deployed to MO2.

## 6. In-Game Validation Procedure (exit gate)

1. Launch via MO2, load in-world, close the console. Ensure the screenshot
   Path is configured (MCM Settings page).
2. MCM → PrintScreen → Panorama Debug → **Run Phase 4 Test Capture (180×60)**.
3. Expected: HUD hides, MCM closes, camera sweeps a 6×4 grid (~24 frames,
   ~15-30 s), everything restores, message box reports SUCCEEDED with the
   frame counts.
4. Inspect `<Path>\Panorama001\`: 24 PNGs + 24 JSONs in `Source\`,
   `ScanPlan.json` in `Diagnostics\`.
5. Send me: the message-box result, whether the sweep was visible, and (if
   it failed) the `error` code. Spot-check: open 2-3 PNGs — the orientations
   should differ per frame; open one JSON — quaternion/matrix fields filled,
   `showMenus:false`.

## 7. Next Phase

**Phase 5 (CPU Stitching):** `PanoramaCPUStitcher` — inverse equirect reprojection
from the actual per-frame metadata, feather blend, coverage mask; synthetic
tests (§27.1) + RMS ≤ 0.5 px gate. Consumes exactly the `Source\` + metadata
this phase produces.
