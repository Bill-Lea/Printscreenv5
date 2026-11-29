# Panorama Test Plan

**§30.1 initial deliverable** — maps spec §27 to concrete, phased tests
**Spec:** v1.1 · **Date:** 2026-11-25 · **Author:** 2Bob

## 1. Test Layers

| Layer | When | Requires Skyrim | Harness |
|---|---|---|---|
| L0 — Math self-checks | Phase 1–3 | No | Diagnostic code path compiled into the plugin (config-gated), invoked via console/log; standalone test target from Phase 5 |
| L1 — Synthetic geometry (§27.1) | Phase 3, 5, 5.1 | No | Standalone test target linking math modules only |
| L2 — In-game integration (§27.2) | Phase 2, 4, 5.1 | Yes | Manual + diagnostic dumps (`Diagnostics\`, JSON metadata, logs) |
| L3 — Regression (§27.3) | Every phase touching shared code; full sweep Phase 8, 10 | Yes | Manual checklist + existing Papyrus scripts |

## 2. Phase 1 — Calibration Tests (L2, diagnostic-driven)

- T1.1 Requested FOV vs measured: set `fov 60/75/90/110` via console; dump requested vs `worldToCam`-derived vs frustum-derived HFOV/VFOV. Expect agreement within measurement noise; report deviations (feeds §10.1).
- T1.2 Projection probe: place known screen points, project with `WorldPtToScreenPt3`; compare against our derived intrinsics; residual ≤ 0.5 px.
- T1.3 Aspect/letterbox: test 16:9 native, plus one letterboxed resolution; `port` rect must explain captured-image mapping.
- T1.4 Roll: verify zero-roll rest camera has up ≈ world-up in `worldToCam`; document sign conventions (§9.2 deliverable).
- T1.5 Free-camera probe: `tfc`; rotate; dump pivot trajectory across yaw/pitch sweep — optical-center deviation ≤ 0.01 unit (risk R1 measurement).
- T1.6 Pitch clamp: sweep pitch in free camera to limits; record reachable range (risk R2).
- T1.7 Settle calibration: queue an orientation write; measure how many `AcquireNextFrame` frames elapse until the new orientation is observable in metadata (risk R3).

**Exit:** `Panorama_Calibration_Report.md` contains all measured values + documented conventions.

## 3. Phase 2 — Camera Control Tests (L2)

- T2.1 Yaw/pitch/roll sweeps with fixed position; position deviation log ≤ 0.01 unit per §28.
- T2.2 Orientation accuracy: commanded vs read-back ≤ 0.05°.
- T2.3 Full state restoration: camera state, FOV, simulation, player-model culling, `showMenus` — each restored to pre-request values on every exit path (success, cancel, failure).
- T2.4 UI guard (§12.4): HUD fully visible before → zero UI pixels in any probe frame; `tm` off before → stays off after; console `tm` during acquisition → re-hide + re-capture or `UI_VISIBILITY_CHANGED`; pausing menu → cancel + full restore; QuickLoot popup → continues, popup absent from frames.
- T2.5 Player model: 1st person arms hidden; 3rd person body hidden; restored after.

## 4. Phase 3 — Planner Tests (L1)

- T3.1 Preset plans: each §5.1 preset produces full coverage of the angular domain, ≥ minimum overlap (spherical-footprint metric), no holes, wraparound continuity at 360°, corner coverage.
- T3.2 Negative: invalid coverage (>360° h / >180° v equirect), overlap ≥ 100%, zero-coverage planner input → explicit planner errors (`SCAN_COVERAGE_FAILED`).
- T3.3 Memory estimate present in `ScanPlan.json` (risk R12).

## 5. Phase 5 — Synthetic Stitching Tests (L1, §27.1 list)

All cases from spec §27.1: single-image reprojection; 2-image horizontal; 2-image vertical; yaw+pitch; partial spherical; full spherical; pole coverage; 360° wraparound; nonzero initial roll; noncentral principal point; missing source (planner-rejected or hole-classified); invalid projection. Acceptance: RMS ≤ 0.5 px against the known synthetic environment (§28).

## 6. Phase 5.1 — Edge-Fill Tests (L1 + L2, §27.1 edge-fill list)

- T6.1 Synthetic holes: border, polar cap, interior (dropped frame), crossing the 360° seam. Only coverage-mask holes modified; unfilled pixels bit-identical; seam continuous.
- T6.2 Dark fully-covered scene: nothing filled (brightness-heuristic check).
- T6.3 Over `edgeFillMaxPercent`: fill skipped, warning reported, unfilled output written.
- T6.4 `EdgeFill=false` with holes: output unchanged, alpha 0 at holes.
- T6.5 In-game full spherical with pitch-limited nadir: honest reporting in metadata (`edgeFill` block §24).

## 7. Phase 8 — Papyrus/MCM Tests (L2/L3)

- T7.1 One `PrintScreenPanoramaComplete` per accepted request, correct seq/status packing; late-event filtering works.
- T7.2 `TakePanorama` returns immediately; unsupported format rejected in start result; never blocks VM.
- T7.3 Cancellation in every state incl. `EdgeFilling`; cooperative; resources released.
- T7.4 Busy arbitration: `TakePhoto` during panorama → busy rejection; panorama during `TakePhoto` → rejected; no silent cancels (§20).
- T7.5 JSON settings: existing user file with missing panorama keys loads without reset; each new key takes its default (§21.3); bools persisted as ints.
- T7.6 MCM: flags set in `Add*Option`; Edge fill toggle bound; no HUD-hiding control; hotkey unbound by default.
- T7.7 §27.3 regression: stills, animated, video, encoders, existing hotkey/MCM unchanged.

## 8. Phase 10 — Final Acceptance Sweep

Full §28 table executed and recorded; environment matrix (interior, exterior, mountain, sky, water, vegetation, CS configs, FOV values, resolutions) per §27.2; memory profile for the largest preset; regression sweep; docs published.

## 9. Recording Rules

- Every L2 test records: request params, scan plan, per-frame metadata (incl. `showMenus` readback), logs, coverage stats — the §23 `Diagnostics\` layout.
- Failures: log + `Panorama.log` + issue entry in the phase report; no gate pass with undocumented failure (§30.15).
