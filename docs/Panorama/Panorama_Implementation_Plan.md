# Panorama Implementation Plan

**§30.1 initial deliverable** — companion to `Panorama_Repository_Audit.md`
**Spec:** v1.1 · **Date:** 2026-11-25 · **Author:** 2Bob

## 1. Phase Ordering (spec §29)

| Phase | Scope | Exit gate |
|---|---|---|
| 0 — Repository Audit | Done (see audit) | This document set |
| 1 — Camera Calibration | `PanoramaCalibration` diagnostic: requested FOV vs actual projection; read `NiCamera::worldToCam`, frustum, viewport; derive fx/fy/pp; in-game diagnostic dump | `Panorama_Calibration_Report.md` with measured values; §10.1 facility tested |
| 2 — Camera Control | `PanoramaCamera` + `PanoramaGameState` + `PanoramaUIGuard` + player-model hiding; push free-camera state; verify fixed optical center ≤0.01 units, orientation error ≤0.05° | Controlled yaw/pitch/roll with UI hidden throughout; position-deviation measurements |
| 3 — Scan Planner | `PanoramaScanPlanner`: orientations, spherical footprints, overlap metric, coverage validation, `ScanPlan.json` | Coverage validation passes for all §5.1 presets |
| 4 — Acquisition | `PanoramaCapture`: group-level UI guard, settle frames, per-frame UI verification, frame sync, source metadata | Validated source-image set; game state restored |
| 5 — CPU Stitching | `PanoramaStitcher`/`PanoramaCPUStitcher`/`PanoramaBlender`: equirect inverse reprojection, feather blend, coverage mask | Synthetic tests (§27.1) + RMS ≤0.5 px |
| 5.1 — Edge Fill | OpenCV dep, port of PFMV2 `49cda772` edge-fill files, `PanoramaEdgeFill` adapter | §27.1 edge-fill tests; port report |
| 6 — GPU | Compute-shader backend vs CPU reference | Documented tolerance |
| 7 — Extended | Full spherical, poles, cylindrical, rectilinear, tiling | Acceptance table |
| 8 — Papyrus/MCM | `TakePanorama` + supporting natives, `PrintScreenPanoramaComplete`, properties, MCM page, hotkey, busy interaction rules (§20) | Exactly one event per accepted request; no regressions |
| 9 — Viewer Integration | BackdropPanoViewer validation | Viewer compatibility confirmed |
| 10 — Release | Regression, memory, docs | §28 table green |

Each phase = reviewable patch + build. Phases 1–3 are pure inspection/math (no engine writes except Phase 2 camera state), so they carry no risk to existing functionality. The first engine-mutating phase is 2.

## 2. Module Map (audit §15 reuse assignments)

- **Engine-free math** (`PanoramaScanPlanner`, `PanoramaProjection`, `PanoramaCPUStitcher`, `PanoramaBlender`, types): only DirectXMath + std. Independently testable; linked into a standalone test target. No `RE::` includes.
- **Engine boundary**: `PanoramaCalibration` (reads `Main::WorldRootCamera()`, `PlayerCamera`), `PanoramaCamera` (writes via game-thread task), `PanoramaGameState`, `PanoramaUIGuard` (wraps `UIController`+`MenuEventSink`), `PanoramaCapture` (drives `FrameAcquirer` directly — never `RunStill`).
- **Controller**: `PanoramaController` state machine (spec §20 states), own worker thread(s), token-based cancellation, busy arbitration vs `CaptureSession` (§20).
- **Edge fill** (Phase 5.1): ported files isolated in `src/Panorama/EdgeFill/`; OpenCV types never cross into `PanoramaTypes.h` (audit §10 confirms `EdgeFillParams.h` is OpenCV-free and mirrorable).

## 3. Key Design Decisions Carried From the Audit

1. **Camera mode:** push `PlayerCamera` free-camera state (`kFreeCameraState`) for the panorama; its `translation` + yaw/pitch `rotation` members give fixed-position rotation. Phase 1 measures; Phase 2 verifies optical-center fix and restores the previous state (§4.2).
2. **Projection ground truth:** `RE::NiCamera::worldToCam[4][4]` + `RUNTIME_DATA2::viewFrustum` (`fLeft/fRight/fTop/fBottom/fNear/fFar`) + `port` (NiRect) from `Main::WorldRootCamera()`. No projection-matrix field exists (audit item 14.3), so calibration derives intrinsics from frustum + port, cross-validated against requested FOV and captured images.
3. **Frame sync:** `FrameAcquirer::AcquireNextFrame` returns only on a newly composited frame; settle-frames policy calibrated in Phase 1 (question 16.4).
4. **UI:** group-level `PanoramaUIGuard` (RAII, idempotent restore), single acquisition callback after last frame, per-frame `IsShowingMenus()` verification, re-apply budget 2, `UI_SUPPRESSION_FAILED`/`UI_VISIBILITY_CHANGED` per §12.4.
5. **Sequence protocol:** panorama keeps its own sequence counter; same `seq*10+status` packing; new event name; `ClassifyWorkerResult` extended with warning statuses (3+) per §21.2 — packing stays float-exact.

## 4. Risk Summary (details in Risk Register)

Highest risks: (R1) free-camera optical-center drift, (R2) frame-camera sync mismatch, (R3) overlay contamination (unfixable with Desktop Duplication — documented), (R4) OpenCV size/threads, (R5) Papyrus busy-arbitration regressions. All have mitigation paths; none block Phase 1.

## 5. Build & Test Strategy

- No CMake changes until Phase 5.1 (glob build picks up new files; audit §13). Phase 6 adds HLSL compile.
- Standalone synthetic test target (`tests/Panorama/`) from Phase 5 onward links math modules only. Phase 1–3 verification uses diagnostic dumps + a small math self-check compiled into the plugin behind a config flag.
- Every phase built with `build.ps1` presets (`release`) before review; build output filtered per AGENTS.md.
