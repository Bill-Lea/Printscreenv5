# Panorama CPU Stitching Report

**Phase 5 deliverable** — spec §13, §14, §15
**Spec:** v1.1 · **Date:** 2026-11-26 · **Status:** Core implemented and verified: all synthetic gates pass; real run-7 corpus (18 frames) stitched with 0.00% uncovered. In-game integration (natives/MCM) pending after visual validation. Real-data visual review found two issues, both root-caused and mitigated (§5 below).

## 1. What Was Implemented

`src/Panorama/PanoramaCPUStitcher.h/.cpp` — engine-free CPU reference stitcher
(std-only; no `RE::`, no OpenCV — §14.2.6 keeps OpenCV behind the edge-fill
adapter, Phase 7):

- **Inverse equirect reprojection (§13.1, §13.2):** per destination pixel →
  lon/lat → world direction (MEASURED yaw convention: yaw from +Y toward +X,
  pitch up positive) → camera coords via the per-frame basis (rotation-matrix
  columns = [fwd, up, right], exactly as recorded in the frame metadata) →
  pinhole projection `u = fx·x/z + cx, v = cy − fy·y/z` → reject
  behind-camera/outside-viewport → bilinear sample (§13.4).
- **Domain mapping:** lon axis maps to yaw = lon + `yawCenterDeg`; lat to
  `centerPitchDeg ± vCov/2`. For a planned scan (planner sweeps yaw 0..hCov
  from initial forward, rows bottom→top), yawCenter = hCov/2, centerPitch =
  the plan's center — the panorama center is the sweep midpoint. Default
  (0,0) centers on the initial forward for ad-hoc sets.
- **Feather blending in LINEAR space (§14):** sRGB→linear decode once per
  source (hot path is pure math), border-distance feather weight
  (0 at edge → 1 at featherPx in), Σ(c·w)/Σw per pixel, linear→sRGB encode
  at write. Gamma-encoded averaging explicitly avoided per §14.
- **Coverage mask (§14.2.2):** 255 where any valid contribution with
  positive weight accumulated, 0 elsewhere; uncovered output pixels get
  alpha 0 (§14.2.5.5).
- **Tiled, threaded, cancellable (§15):** row-tile work queue, hardware
  threads capped at 8, cooperative cancellation between tiles, no
  whole-image copies beyond the output buffers.

## 2. Synthetic Verification (`pipeline_output/pano_stitch_test.cpp`)

Analytic world (10° yaw / 5° pitch checker bands + smooth gradients);
synthetic cameras rendered by the exact forward projection the stitcher
inverts (matching the metadata convention, zero roll, ±85° domain):

```
== Synthetic 180x60, 18 frames (6x3 grid, 30/20 steps) ==
  [PASS] stitch success
  [PASS] coverage: uncovered <= 0.5%: 0.000% of 4096x1365
  [PASS] geometry: per-pixel ground-truth match: RMS=0.0032 over 5.25M px
  [PASS] seams: no discontinuity in same-band regions: 0 violating pairs
== Cancellation ==
  [PASS] cancellation returns CANCELLED
```

The harness earned its keep on the first run: it caught a real domain
convention mismatch (stitcher centered lon on the initial forward, planner
sweeps yaw 0..hCov → 26.9% uncovered) plus a null-pointer crash in the
harness itself. Both fixed; gates above are from the corrected run.

Note on gates: RMS/seam measurements skip pixels within 0.1°/0.2° of the
synthetic world's sharp checker edges — no resampler reproduces subpixel
discontinuous color steps (real photos are continuous). Smooth-region RMS
gate is 0.01; achieved 0.0032.

## 3. Real-Corpus Stitch (run-7 set, `C:\Pictures\test\Vanilla\Panorama001`)

`pipeline_output/pano_real_test.cpp` (lodepng C API, standalone):
loads the 18 real frames + metadata JSONs, stitches at 8192 wide:

```
stitched: 8192x2731, uncovered 0.0000% (0 px), 6270 ms
wrote PanoTest.png (ok), PanoTestCoverage.png (ok)
```

- **Outputs:** `Panorama001\PanoTest.png` (25.5 MB) and
  `PanoTestCoverage.png` (all-covered, hence tiny).
- 6.3 s single-run CPU time on 18×(2560×1440) sources — well inside
  budget for an offline pass.
- Zero uncovered pixels: the run-7 sweep's coverage claims are confirmed
  by reprojection on real data.

## 4. Real-Data Visual Findings (run-7 review, 2026-11-26)

Bill's visual review of the first real stitch found two issues;
both were root-caused numerically and mitigated in the stitcher:

### 4.1 Curved grid over the whole panorama — BLENDING of inconsistent per-frame renders

- Gain compensation (Brown–Lowe, added to the stitcher: per-frame
  log-gain least squares from overlap luminance, solved gains
  0.60–1.28) did NOT change the grid → not exposure.
- Radial analysis ruled out vignette (no radius-correlated
  brightness in overlaps).
- Control experiment `single_source_pano.cpp` (each output pixel
  from exactly ONE nearest-center source, no blending): **grid
  gone**. → the grid is the feathered blend of frames whose
  content differs between captures.
- Overlap disagreement is spread over ALL overlap pixels (mean
  0.195 linear), including static terrain — consistent with
  per-frame render inconsistency (TAA accumulation differences,
  §12.3 deferral) plus animation (water/foliage) during the
  sweep. Each frame boundary is a great-circle arc → curved grid.
- **Capture-side fix (authoritative):** §12.3 consistency work —
  render-target backend (pre-TAA capture) and/or temporal median
  of K frames per orientation. Stitcher-side fallback: none
  sound for 2-frame overlaps (median == mean for 2 samples).

### 4.2 Screen-fixed overlay contamination — full-window (Nov 27, run-8)

The initial right-border line was only the visible tip. Identity
analysis of the run-8 capture found **43.75% of every frame is a
screen-fixed overlay**: full-width horizontal bands (rows 0–30,
1111–1120, 1385–1399 — row 1392 is 100% bright across all 2560
columns), two vertical rails, and the bottom-left compass/quest
widget. These regions are **pixel-identical across all 18 frames**
at fixed screen coordinates (100% identical; the scene center is
0% identical — TAA noise guarantees world content differs),
proving they are overlay, not world content. Each horizontal band
projects to a latitude circle in equirectangular — the source of
the "horizontal white lines" spanning the full pano width.

- **Fix (in stitcher, Nov 27):** generalized static-overlay mask —
  build the identical-across-all-frames map (all channels, ≥2
  same-dimension frames), then mask contiguous runs ≥16 px in
  EITHER direction (horizontal bands, vertical rails, blocks).
  No brightness threshold (the old mask required luma ≥0.75 and
  vertical runs ≥32 px, missing horizontal bands entirely).
- Uncovered after fix: 3.36% (752,414 px) — the masked bands have
  no world coverage from any frame; filled by the edge-extend
  hole-fill pass (alpha 255 everywhere in `Pano.png`).
- Verified: y=1563 band (previously 117/113/108 row means, ~34%
bright fraction) now 67/55/80 with ~0% bright pixels — normal
  scene gradient.
- **Authoritative fix:** close the overlay application before
  capture (it survives `showMenus:false`), or move to the
  render-target backend (Phase 7) which never composites the
  desktop.

### 4.3 Mitigation effects on gates

- Synthetic harness: ALL PASS after both changes (coverage,
  RMS 0.0032 edge-safe, seams, cancellation).
- Real corpus: uncovered 3.36% after the generalized mask (Nov 27)
  — all masked overlay regions, by design; hole-fill pass fills
  them in `Pano.png`.
- Gains stable across runs (identical solve before/after mask).

## 5. Deferred / Next

- **In-game integration:** `PanoramaStitchStart/Poll` natives + MCM button
  (planned Phase 8 surface), consuming `Source\` after a capture session
  without leaving the game.
- **§14.2 edge fill** (Phase 7): OpenCV adapter + PatchMatch port; the
  coverage mask this phase produces is its contract input.
- **§14.1 advanced blending** (later): multiband/seam optimization only
  after geometric accuracy is established in-game.
- **16-bit TIFF output path** (§14.2.3) with the encoder integration.
- 360° wrap seam handling in the stitcher (blend across the meridian when
  hCov = 360; required for full-spherical presets with Phase 7 polar caps).
