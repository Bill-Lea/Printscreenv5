# M2.3 — GCPA Subsystem Design: Guaranteed Coverage Panorama Acquisition

**Date:** 2026-12-27
**Repo:** `C:\CodePackages\Printscreenv5`
**Status:** DESIGN ONLY — no GCPA implementation in this phase. Covers the M2.3 architecture and the interfaces M2.4–M2.10 will implement against.
**Predecessors:** M2.1 audit (`M2_EdgeFill_Audit.md`), M2.2 removal (EdgeFill deleted; OpenCV dependency dropped; commit `5773798`).

---

## 1. Objective

Replace the removed synthetic edge fill with a **capture-based** guarantee: acquire enough extra imagery (the *overscan margin*) that the requested output region is completely populated by real captured pixels after projection, alignment, blending, and cropping — and prove it with a coverage mask before export.

Governing principle (§18 of the mandate): **capture what is needed rather than manufacture what is missing.**

Revised pipeline (post-M2.2, post-M3):

```
Capture Planning (M2.4/M2.5: overscan-aware)
  → Image Acquisition (existing PanoramaCapture, M1 freeze)
  → Alignment (existing: calibrated pose; no global bundle adjustment today)
  → Projection + Stitching (existing CPU/GPU stitchers)
  → Blending (existing feather blend)
  → Coverage Validation (M2.6 mask + M2.7 verdict; recovery captures on failure)
  → Exact Crop (M2.9: requested region out of the validated overscan domain)
  → Export (existing writer; M2.10 metadata)
```

## 2. What exists already (and is kept)

The codebase already has most of the GCPA *mechanisms*, built for the M3 fix and the EdgeFill ground-truth work. GCPA is largely a **reframing and tightening** of them, plus the missing pieces (M2.4 overscan math, M2.7 recovery loop):

| Capability | Existing component | GCPA role |
|---|---|---|
| Geometric plan validation | `PanoramaScanPlanner::ValidateCoverage` (per-axis window metric + strict-corner test + sample grid) | M2.5 pre-acquisition prediction; M2.7 "can more captures fix it?" |
| Realized-sweep widening | `PanoramaStitchService` M3 block (widen to capture-centre span + FOV, shrink until validated) | Becomes the *acquisition-coverage* view of the output domain |
| Coverage ground truth | `wholeCov` 8-bit mask (255 = covered), `CoverageStats`, `Classifier` | M2.6 coverage mask — already brightness-independent, geometry-only |
| Hard incomplete-coverage failure | Post-M2.2 stage 8: any uncovered pixel → `INCOMPLETE_COVERAGE` | M2.7 verdict (kept, extended with recovery) |
| Metadata | `schemaVersion 1.0` JSON; now records `coverage.method="overscan"`, `syntheticFillUsed=false`, `validationPassed` | M2.10 extension (fields per §12 of the mandate) |
| Freeze + restore | `PanoramaFreeze`, `PanoramaUIGuard`, `PanoramaCamera` (M1) | M2.8 unchanged; recovery captures ride the same freeze session |

## 3. Design decisions

### D1 — Naming and structure
No new class or file named "GCPA". The subsystem is a *cooperation* of existing modules; new logic lands where it naturally belongs:

| Mandate WP | Implementation home |
|---|---|
| M2.4 overscan math | `PanoramaScanPlanner` (new `AcquisitionPlan` API; see §4) |
| M2.5 scan planning | `PanoramaScanPlanner::MakePlan` input becomes the *acquisition* domain |
| M2.6 coverage mask | existing `wholeCov`/`CoverageStats` (semantics already exact); add the mask diagnostic export |
| M2.7 validation/recovery | `PanoramaController` (run orchestration: re-enter capture with recovery plan, same freeze session) + `PanoramaStitchService` (verdict) |
| M2.9 exact crop | new small pure function (in `PanoramaFillDomain`'s successor spirit) — **note**: `PanoramaFillDomain.h` is currently *untracked*; M2.9 will either commit it (cleaned of fill-widening remnants, keeping `CropToClean`) or fold `CropToClean` into `PanoramaStitchShared` |
| M2.10 metadata | existing metadata writer |

### D2 — Requested vs acquisition coverage (§5 of the mandate)
Two `Domain` values travel the pipeline:

- **Requested domain** (the user's exact angular box) — carried unchanged in `PanoramaController::Request` and the metadata; it defines the final output region (M2.9) and the validation region (M2.7).
- **Acquisition domain** — requested domain expanded by the overscan margin, computed by M2.4 from projection geometry, not a fixed angle. The planner grids the acquisition domain; the stitcher stitches it (it already widens to the realized sweep — M3 — which is a lower bound of this).

The M3 realized-sweep widening stays as a safety net: it prevents *cropping captured pixels*, while GCPA overscan ensures the *requested* region is interior to what was captured. With correct overscan, the widened output ⊇ requested region, and M2.9 crops exactly the requested region out of it.

### D3 — Overscan margin derivation (M2.4, designed here; implemented in M2.4)
Primary margin = geometric, derived from the actual error budget, per axis:

```
marginAxis = alignmentAllowance          (pose/registration residual, from
                                           FrameMeta verification data:
                                           position ≤ 0.01 units, yaw/pitch
                                           residual observed per frame)
           + blendBoundary                (feather kernel half-width in
                                           output pixels → degrees)
           + resampleSupport              (kernel footprint, e.g. bicubic
                                           half-support, worst-case at the
                                           domain edge)
           + safetyMarginDeg               (configurable, small, default 0.5°;
                                           NOT the primary term)
```

Projected via the planner's own footprint metric, not applied blindly: for each axis of the requested domain, the acquisition boundary must be at least `marginAxis` beyond it *in the source-frame footprint sense* — i.e. inverse-map the requested boundary and require every boundary sample to sit ≥ `marginAxis` inside some capture footprint. The existing `ValidateCoverage` with an expanded domain implements exactly this check, which is why M2.4 lives in the planner.

FOV derivation: the planner already derives `vfovDeg = 2·atan(tan(hfov/2)·9/16)` from the *measured* calibration (convention B) — not the game's FOV knob. M2.4 keeps that and adds the general aspect form:

```
HFOV = 2·atan(aspect·tan(VFOV/2));  VFOV = 2·atan(tan(HFOV/2)/aspect)
```

verified against the measured pair (they must agree within tolerance; a mismatch flags calibration drift).

Impossible-request rejection: existing `ValidateDomain` (rectilinear < 180°, cylindrical V < 180°) plus planner pole/pitch clamps (±85°) already reject or clamp; M2.4 adds an explicit diagnostic when the overscan request itself violates those limits (e.g. requested 179° rectilinear cannot have a margin) — error `ACQUISITION_IMPOSSIBLE` with the specific limit.

### D4 — Coverage mask semantics (M2.6)
The existing mask is already correct per the mandate: validity = geometric contribution (valid source coordinates, projection validity, kernel support, blend weight > 0), never brightness. `PrepareSources`' overlay-mask exclusion is a *source-mask* decision, also geometric (identical-across-frames = overlay). Genuinely black captured pixels keep coverage 255 (verified historically: 0 unexpected pixels on the real corpora). No redesign; M2.6 adds:

1. Numerical tolerance formalization: coverage is uint8 255=valid/0=invalid *today*; keep binary validity but define the float blend-weight threshold upstream (weight > 0 counts as contributing).
2. Diagnostic export: optional `Diagnostics\CoverageMask.png` (8-bit, 255=covered) behind a debug flag — trivially derived from `wholeCov`.

### D5 — Validation and bounded recovery (M2.7)
Stage-8 verdict (post-M2.2) is the anchor: `remainingUncovered > 0` within the *requested* region ⇒ failure. M2.7 adds the recovery loop:

```
validate(wholeCov restricted to requestedRegion):
  invalid == 0 -> export (M2.9 crop)
  invalid > 0:
    classify gaps (the removed FindGapRegions logic returns here as a
                   GCPA diagnostic: wrapped connected components)
    if scene freeze still held (M1 session alive) and attempts < maxRecovery:
        compute targeted capture orientations for the gap bboxes
        (planner: cells whose footprints intersect the gap, minimal set)
        capture (same freeze session; PanoramaCapture re-entry)
        re-stitch; loop
    else:
        fail INCOMPLETE_COVERAGE with gap report (bounding boxes,
        pixel counts, per-gap probable cause)
```

Bounds: `maxRecoveryAttempts` (default 2); each attempt is fully cancellable; all game-state restoration paths are the existing M1 ones. If the freeze was lost (game resumed), recovery is refused and the run fails with `SCENE_STATE_LOST` rather than mixing inconsistent scene states (M2.8 requirement).

### D6 — Exact crop (M2.9)
For equirectangular and cylindrical, the requested region is a rectangle in output-pixel space ⇒ rectangular crop of the stitched overscan image (the `CropToClean` primitive, re-anchored to the *requested* domain instead of the gap-free rectangle). For rectilinear, same (both axes are tangent-plane angles). No extra resampling: crop at the pixel rows/columns mapping to the requested boundaries; sub-pixel boundary alignment is documented in metadata (requested vs delivered boundary in pixels). The output is rendered once at the acquisition-domain geometry and cropped; we do NOT re-render into a second geometry (avoids a quality-reducing extra resample, per M2.9's "no unnecessary intermediate resampling").

### D7 — Papyrus/MCM surface
Unchanged from post-M2.2: no new user options in M2.3–M2.9 except the debug coverage-mask export (dev/diagnostic only, not MCM). `EdgeFill` parameter remains deprecated-inactive.

### D8 — Test strategy (M2.11, designed here)
- **Offline (no game)**: planner-level tests (pure math): overscan margin correctness per projection; impossible-request diagnostics; `ValidateCoverage` round-trips; synthetic footprint grids. These run as plain C++ tests in `src/Panorama` (harness style to be decided in M2.11; the repo currently has no test target — introduce a minimal standalone test main excluded from the DLL, mirroring the M2.1-era exclusion pattern in CMake).
- **Synthetic image-level**: coverage-mask + recovery logic against generated frame sets (the approach used successfully in the M3 workstream).
- **In-game (manual, Bill)**: Tests 1–4 (standard/wide/full-sphere/high-pitch captures), Test 9 (followers), Test 10 (cancellation at each stage), plus regression: normal screenshot capture.

## 4. Interface sketch (for M2.4–M2.7 implementation)

```cpp
// PanoramaScanPlanner (additions)
struct AcquisitionRequest {
    PanoramaShared::Domain requested;      // exact user region
    double alignmentAllowanceDeg = 0.25;  // from FrameMeta verification stats
    double blendBoundaryDeg       = 0.0;   // computed from output px/deg + kernel
    double resampleSupportDeg     = 0.0;   // computed from kernel + px/deg
    double safetyMarginDeg        = 0.5;   // configurable floor
};
struct AcquisitionPlan {
    PanoramaShared::Domain acquisition;   // requested + margin (validated)
    Plan grid;                            // captures covering `acquisition`
    double marginHDeg, marginVDeg;        // realized margins (report)
    std::string error;                    // ACQUISITION_IMPOSSIBLE detail
};
AcquisitionPlan PlanAcquisition(const AcquisitionRequest&, const Input&);
```

```cpp
// PanoramaController (recovery orchestration, M2.7)
struct RecoveryDecision {
    bool possible;                 // freeze held & attempts remain
    std::vector<PanoramaScanPlanner::Capture> targets;
};
// Stitch result carries: gap bboxes (wrapped), requested-domain pixel rect,
// so the controller can compute RecoveryDecision without re-reading images.
```

Metadata (M2.10) extends the post-M2.2 `coverage` block:

```json
"coverage": {
  "method": "overscan",
  "syntheticFillUsed": false,
  "requestedHorizontalFOV": 120.0, "requestedVerticalFOV": 60.0,
  "acquisitionHorizontalFOV": 126.5, "acquisitionVerticalFOV": 63.0,
  "overscanMarginDeg": { "h": 3.5, "v": 3.0 },
  "coveragePercent": 100.0, "invalidOutputPixels": 0,
  "additionalCaptureCount": 0, "recoveryAttempts": 0,
  "coverageValidationPassed": true
}
```

## 5. Risks / open points (for M2.4+ to resolve)

1. **Alignment allowance magnitude**: needs a measured residual distribution from real `FrameNNNN.json` verification data (available from the 2026-12-23 corpora); until measured, default 0.25°.
2. **Recovery capture re-stitch cost**: a full re-stitch per recovery attempt doubles worst-case time; mitigation (deferred to M2.7 impl): incremental band re-stitch is possible since only rows near gaps change.
3. **Overscan vs memory limit**: acquisition domain is larger ⇒ whole-mode less often viable. Streamed stitch cannot host in-place recovery validation; design consequence: recovery requires whole mode (documented limitation), or a second validation pass over the streamed file's alpha channel (PNG/TIF only) — the alpha channel *is* the coverage mask on disk, making the streamed-path validation cheap; choose in M2.7.
4. **Rectilinear margin interaction with the 179.9° cap**: tan-cap rule (M3, 25% tangent extent) already handles the explosion; overscan near the cap must degrade to "cannot guarantee, request rejected" rather than silently shrinking the margin.
5. `PanoramaFillDomain.h` is untracked in git; M2.9 must resolve its status (commit cleaned, or fold `CropToClean` elsewhere).

## 6. Non-goals

- No PatchMatch, no exemplar synthesis, no inpainting of any kind, ever (M2 ban).
- No new third-party dependencies (OpenCV stays removed; GCPA is std-only math + existing engines).
- No change to non-panorama screenshot functionality.

*End of M2.3 design.*
