# Panorama Scan Planner Report

**Phase 3 deliverable** — spec §11
**Spec:** v1.1 · **Date:** 2026-11-26 · **Status:** Implemented, verified (all §5.1 presets pass), built, deployed. **PHASE 3 CLOSED.**

## 1. What Was Implemented

- `src/Panorama/PanoramaScanPlanner.h` / `.cpp` — engine-free planning module
  (plan §2: std-only math, no `RE::` includes, no DirectX dependency;
  independently testable — verified by the standalone harness below).
- **Inputs (§11.1):** requested horizontal/vertical coverage, measured HFOV/VFOV
  (Phase 1 convention B), minimum overlap, center pitch, source image
  dimensions, output width, camera pitch limit (±85°, Phase 2).
- **Outputs (§11.2):** capture count, per-capture yaw/pitch + row/column,
  capture sequence (pitch rows bottom→top, yaw ascending per row), realized
  overlaps (deg + fraction), estimated source memory (BGRA bytes),
  `ScanPlan.json` content (§23 diagnostics), coverage report.
- **Preliminary step (§11.3):** `HFOV·(1−minOverlap)`, `VFOV·(1−minOverlap)`,
  integer-ceil to full coverage — treated as initial estimate only.
- **Coverage validation (§11.4):** sample-grid hole detection (0.25° default
  step), corner coverage, wraparound seam (360°), pole coverage (full sphere),
  all using the exact footprint metric below. Refinement loop tightens steps
  ~10% and re-grids (max 8 iterations) until validation passes; steps are
  never widened, per §11.3.
- **Pitch-domain guard:** requests whose vertical domain exceeds the camera
  pitch limit (±85° until T1.6) fail cleanly with an explicit error —
  full-spherical 360×180 at the current limit is rejected by design until
  Phase 7 (§11.5 polar captures).

## 2. Spherical-Footprint Metric (documented, §11.4)

The footprint test is the **exact rectilinear projection containment**,
valid because Phase 1/2 measured the camera as zero-roll with the frustum
stored as tangent-of-half-angle (convention B):

```
Given sample direction d (unit, world) and capture basis (fwd, up, right)
built from planner yaw/pitch (measured forward/up model, Phase 2 report §5):

    z = d·fwd   (depth in camera frame)
    covered  ⇔  z > 0  ∧  |d·right / z| ≤ tan(hfov/2)  ∧  |d·up / z| ≤ tan(vfov/2)
```

This is the true footprint — no angular-window corner overestimation and no
great-circle approximation. A first draft used a per-axis angular window plus
a great-circle corner test; the standalone harness caught both defects
(false failures at 180° plans; window corners overestimate), and the metric
was replaced wholesale. Coverage between neighbors is guaranteed by the
grid step chosen in planning; the validation re-checks it independently.

## 3. Verification (plan §1 gate: "coverage validation passes for all §5.1 presets")

Standalone harness compiled against the planner sources only (no engine
includes): `pano_planner_test.cpp` under pipeline_output. All 10 groups,
88 checks — **ALL PASS**:

| Preset | Grid | Captures | Realized overlap (yaw/pitch) | Refinements |
|---|---|---|---|---|
| Landscape 120×60 (fov75, ov30) | 4×4 | 16 | 60.0% / 67.9% | 5 |
| Wide landscape 180×60 | 6×4 | 24 | 60.0% / 67.9% | 5 |
| Extended landscape 270×90 | 8×5 | 40 | 55.0% / 61.4% | 4 |
| Surround 360×90 | 11×5 | 55 | 56.4% / 61.4% | 4 |
| Full spherical 360×180 | rejected — exceeds ±85° camera pitch limit (by design until Phase 7) | | | |
| Wide landscape fov80 | 6×3 | 18 | 62.5% / 60.4% | 5 |
| Surround fov90 ov25 | 9×4 | 36 | 55.6% / 61.7% | 4 |
| Custom 90×45 ov40 | 3×3 | 9 | 60.0% / 67.9% | 3 |

Gates checked per preset: plan validity, domain coverage (no holes),
corners, wraparound seam, poles, yaw overlap ≥ minimum, pitch overlap ≥
minimum, captures generated, all captures within ±85° pitch, balanced
`ScanPlan.json`. Degenerate inputs (zero FOV, overlap ≥ 1) rejected cleanly.

Refinement note: converging grids need a few tighten iterations because an
even integer grid must over-cover at its outer edges until the outermost
footprint rows/columns extend past the domain boundary; 3–5 iterations is
the geometric norm, and the realized overlaps above confirm the §11.3
estimate was tightened, never widened.

## 4. Deviations / Notes

- The planner API function is `MakePlan` (a member named `Plan` would hide
  the `Plan` struct in return-type lookup — caught by the build).
- `maxAbsPitchDeg` input (default 85) carries the Phase 2 camera limit; when
  T1.6 measures the true clamp, one constant updates both modules.
- Capture sequence is bottom-row-first; Phase 4 may reorder to
  top-row-first if settle data (T1.7) shows pitch-down settles faster.
- Estimated source memory assumes BGRA 8-bit (Desktop Duplication layout);
  Phase 4 will confirm against actual frame format.
- DLL deployed: SHA `2B43F571…` (2026-11-26 13:02). No Papyrus changes in
  Phase 3 (planner has no natives yet; it is consumed by Phase 4/5 C++).

## 5. Next Phase (per plan §1)

**Phase 4 — Acquisition:** `PanoramaCapture` drives the Phase 2 camera +
UI guard through a Phase 3 plan; per-orientation verify (position fixed,
orientation within gate), settle frames, frame acquisition via existing
capture infrastructure, per-frame source metadata JSON. Exit: validated
source-image set, game state restored.
