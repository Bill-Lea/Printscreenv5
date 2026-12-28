# M2 — Implementation Status

**Milestone:** M2 — EdgeFill Removal and Guaranteed Panorama Coverage
**Instruction doc:** `Edgefill_Revision.md` (M2.1–M2.3 = Phase A)
**Repo:** `C:\CodePackages\Printscreenv5`
**Last updated:** 2026-12-27

| WP | Task | Status | Evidence |
|---|---|---|---|
| M2.1 | EdgeFill audit | **DONE** | `docs/Panorama/M2_EdgeFill_Audit.md`; commit `b216346` |
| M2.2 | EdgeFill removal + rebuild/deploy | **DONE** | commits `5773798`, `72b359a`, `0713a62`; build + deploy verified (below) |
| M2.3 | GCPA design document | **DONE** (design only) | `docs/Panorama/M2_GCPA_Design.md`; commit (this commit) |
| M2.4 | Mathematical overscan calculation | **DONE** | `PlanAcquisition` + `OverscanPolicy` in `PanoramaScanPlanner`; commit `d86619a`; offline tests ALL PASS (below) |
| M2.5 | Revised camera scan planning | **DONE** | capture plans the ACQUISITION domain; realized orientations recorded per frame; commit `2f8289b` |
| M2.6 | Coverage masks | **DONE** (mask semantics unchanged — already exact; `Diagnostics\CoverageMask.png` export added, whole mode) | commit `2f8289b` |
| M2.7 | Coverage validation + recovery | **DONE** (requested-region verdict + in-session bounded recovery, same freeze) | commit `2f8289b`; real-corpus validation PASS |
| M2.8 | Game-state preservation integration | **DONE** (recovery gated on an observably-held freeze: without freezeSimulation or once `PanoramaFreeze::IsFrozen()` goes false, recovery is REFUSED with `SCENE_STATE_LOST`; audit of all failure/cancel/exception/normal paths below) | design §3 D5; capture-stage code; Phase C audit |
| M2.9 | Exact output cropping | **DONE** (`ComputeExactCrop` in `PanoramaStitchShared`; whole-mode in-place crop, streamed-mode row slicing; render width scaled so the requested box lands at the user's output width; `PanoramaFillDomain.h` DELETED — zero references, fill-era remnant; open point 5 resolved) | offline exact-boundary tests ALL PASS (below) | commit (this phase) |
| M2.10 | Metadata and diagnostics | **DONE** (GCPA fields per §12: requested/acquisition FOVs, margins, coveragePercent, invalidOutputPixels, recovery evidence; `CoveragePrediction.json`; Phase C adds plannedImageCount, captureDurationMs, delivered/requested output geometry, outputResampled=false, failureReason) | commit (this phase) |
| M2.11 | Testing | **IN PROGRESS** (offline planner + corpus tests PASS; in-game manual tests pending Bill) | below |

## M2.1 — Audit (complete)

Full inventory in `M2_EdgeFill_Audit.md`. Confirmed present pre-removal: **PatchMatch** (randomized search + neighbor propagation, default mode), Poisson `seamlessClone`, Telea inpainting — i.e. the prohibited synthetic-completion family. OpenCV (`core/imgproc/photo`) was an EdgeFill-exclusive dependency.

## M2.2 — Removal (complete)

Removed:
- `src/Panorama/EdgeFill/` — all 9 files (~3,000 LOC): `EdgeFillProcessor`, `PatchMatchInpainter`, `PanoramaEdgeFill` adapter, `PanoramaEdgeFillRegions`, `EdgeFillParams` (commit `b216346`, audit commit included the `git rm`).
- Pipeline stage: fill-widening (`PanoramaFillDomain::Widen` call path), fill stage §6, `cropBack`, coverage-report gap regions, `EDGE_FILL_*` warning codes, `[EdgeFill]` status strings, `EdgeFilling` state.
- Options: `edgeFill`, `edgeFillMaxPercent`, `edgeFillMode`.
- Build/dependency: `find_package(OpenCV)`, per-file OpenCV source exclusions, `OpenCV_LIBS` link, `PRINTSCREEN_HAS_OPENCV`, `opencv4` from `vcpkg.json`, BUILD.md dep table, `Make-CorrespondingSource.ps1` OpenCV bundling.
- MCM toggle ("Edge fill (content-aware)"); `PanoramaEdgeFill` JSON key retired from active use.

Kept (deprecated-inactive compatibility, never invokes any algorithm):
- `Request.edgeFill` (C++), `TakePanorama(... Bool EdgeFill ...)` Papyrus parameter (native accepts, ignores), `PanoramaEdgeFill` MainQuest property (old `PrintScreen.json` still loads; value unused), completion-event fields `edgeFillRequested`/`edgeFillApplied` (always `false`).

Post-removal semantics:
- Every uncovered output pixel fails the run with `INCOMPLETE_COVERAGE` (was: only "unexpected" gaps failed when fill was off).
- Metadata now records `coverage.method = "overscan"`, `syntheticFillUsed = false`, `validationPassed`.

Verification (Test 11 static checks):
- `Select-String` over `src/` for `PatchMatch|seamlessClone|EdgeFillProcessor|PanoramaEdgeFill|opencv|cv::` → only two historical header comments (both updated).
- Release build: **succeeded** (Ninja, VS 2022, vcpkg `x64-windows-static-md`), one fix commit for a leftover `kModes` reference.
- Binary scan of `Printscreen.dll`: no `EdgeFill`, `PatchMatch`, `opencv`, `seamlessClone` strings (ASCII + UTF-16); `INCOMPLETE_COVERAGE` and `overscan` present.
- Papyrus recompiled (MCM, MainQuest, formula) with the Creation Kit compiler — all OK.
- Deployed to `C:\Modding\Mo2\Mods\Printscreen`: DLL SHA-256 match `62D37B1971AE66DC14665BDCD44E773C19DDE6A0AC9EDE3D6F5CF01F769B18E9`; all three `.pex` hashes match the fresh compiles; `.psc` sources copied.

Incremental commits (M2.2 mandate):
1. `b216346` — M2.1 audit + `git rm` of the 9 EdgeFill files
2. `5773798` — pipeline stage removal, Options removal, controller deprecation, MCM removal, CMake/vcpkg/docs
3. `72b359a` — build fix (leftover `kModes`)
4. `0713a62` — TakePanorama Papyrus declaration deprecation note

Unrelated uncommitted work (M3 realized-sweep fix, M1 freeze work, SphereTag, `PanoramaFillDomain.h`, `Edgefill_Revision*.md`) is **preserved** — untouched in the working tree.

## M2.3 — GCPA design (complete, no implementation)

`M2_GCPA_Design.md` records: requested-vs-acquisition domain split (D2), projection-derived overscan margins (D3 — alignment allowance + blend boundary + resample support + small configurable safety floor; the planner's validated footprint metric as the check), coverage-mask semantics confirmation (D4), bounded recovery loop with scene-freeze gating (D5), exact-crop approach without extra resampling (D6), interface sketches for `PlanAcquisition` and recovery orchestration (§4), risks and open points (§5).

**No GCPA code has been written.** M2.4 starts implementation.

## Phase B (M2.4–M2.7) — implemented 2026-12-27

Commits: `d86619a` (M2.4), `2f8289b` (M2.5–M2.7). Pre-existing uncommitted WIP (M1 freeze restore hardening, sphere tag, M3 stitcher work) was preserved by snapshot commit `99f4599` BEFORE Phase B began — it is not mixed into the GCPA commits.

### M2.4 — overscan math (`PanoramaScanPlanner`)
- `OverscanPolicy` (alignment 0.25° default + blend-boundary + resample-support + safety 0.5°); `PlanAcquisition` expands the REQUESTED domain per axis (yaw wraps at 360, pitch clamps honestly at the 180 sphere limit), grids the ACQUISITION domain with the same validated/refined `MakePlan`, and rejects impossible requests with `ACQUISITION_IMPOSSIBLE: <detail>`.
- The margin is geometric, enforced by the planner's exact footprint metric — never a fixed arbitrary angle (the configurable floor is the smallest term).
- `Plan.marginHDeg/marginVDeg` + `Input.requestedHCovDeg/requestedVCovDeg` travel in `ScanPlan.json` so the stitcher validates the requested region independently.

### M2.5 — revised scan planning (`PanoramaCapture`)
- The capture stage plans via `PlanAcquisition` (requested box preserved verbatim; acquisition grid expands around it). Blend/resample terms are computed from the actual feather (25% of frame small side) and output px/deg.
- `disableOverscan` config escape hatch (diagnostics A/B only; not exposed to Papyrus/MCM).
- Every captured frame records its ACTUAL orientation (planner-grid-relative `realized` list) per the mandate.

### M2.7 — validation + bounded recovery (capture + stitch)
- **In-session** (freeze still held): geometric prediction — realized orientations vs the REQUESTED domain via `ValidateCoverage`. Gaps trigger TARGETED recovery captures (one per coarse uncovered-sample cluster, ≤16/attempt), appended and captured in the SAME freeze session. Bounded by `maxRecoveryAttempts` (default 2). If the freeze is not observably active, recovery is REFUSED (`SCENE_STATE_LOST` — never mix scene states, M2.8).
- `Diagnostics\CoveragePrediction.json` records requested/acquisition domains, margins, predicted verdict, recovery attempts/refusal.
- **Stitch-time verdict**: the acceptance region is the REQUESTED domain (`Classifier` second pass). `INCOMPLETE_COVERAGE` fires only when requested-region pixels are uncovered; overscan-fringe gaps outside the requested box are reported but do not fail the export (the output is the validated widened domain until M2.9 lands the exact crop).
- Recovery metadata (additionalCaptureCount, recoveryAttempts) is folded into the §24 metadata `coverage` block.

### M2.6 — coverage mask
- Semantics unchanged (geometric, brightness-independent, 255/0). New: `Diagnostics\CoverageMask.png` (Gray8 PNG) export in whole mode. Streamed mode keeps writing coverage via the alpha channel (documented limitation).

### Offline validation (executed 2026-12-27)
- `tests/gcpa_planner_tests.exe` — 8 acquisition scenarios (standard/wide/ring/high-pitch/full-sphere/near-pole/degenerate clamp/legacy regression): **ALL PASS** (0 failures). Built via `PRINTSCREEN_BUILD_TESTS=ON` CMake option or standalone cl.
- `tests/gcpa_corpus_test.exe` — replays all three real corpora in `C:\Pictures\Test\Masterstroke` (8-frame 180×60, hfov 80) through the M2.7 geometric prediction using each corpus's ACTUAL frame orientations: **PASS ×3** (requested domain covered, 0/173520 uncovered samples, corners OK).
- Release build (Ninja/MSVC/vcpkg): **succeeded**; DLL SHA-256 `9388FDEC…64CB3D` == deployed `C:\Modding\Mo2\Mods\Printscreen\SKSE\Plugins\Printscreen.dll` (post-build copy verified).
- Binary string scan: `CoverageMask.png`, `CoveragePrediction.json`, `INCOMPLETE_COVERAGE`, `requestedHorizontalCoverageDeg`, `SCENE_STATE_LOST`, `overscan` all present.

### In-game tests still required (Bill, manual — M2.11)
1. Standard 120×60 capture — verify ScanPlan.json shows requested 120×60 + acquisition >120×60 with margins; CoveragePrediction.json predictedDomainCovered=true; output metadata coveragePercent=100, invalidOutputPixels=0.
2. Wide 180×90 and a 360×90 ring — same checks; ring has yaw margin 0 (wraps).
3. Take one panorama with followers visible (Test 9) — recovery loop must not disturb the freeze (FreezeDiag.json freezeHeldForAllFrames=true including any recovery frames).
4. Cancel mid-capture and mid-stitch (Test 10) — camera/UI/freeze restored.
5. If a gap ever occurs: confirm the run FAILS with INCOMPLETE_COVERAGE (no silent fill, no shrunken export) and Diagnostics carries CoverageMask.png + CoveragePrediction.json.

## Phase C (M2.8–M2.10) — implemented 2026-12-27

### M2.8 — game-state preservation audit (completion)
Audited every exit path of the capture stage against the mandate §10 checklist:

- **Normal completion**: `restoreAll()` (freeze → camera → UI, in that order) before `finish()`; the pre-engage camera snapshot is taken BEFORE `Engage()` (M2.3 fix), so restore is never confused with our own frozen state.
- **Failure**: every early `fail()` calls `PanoramaFreeze::Release()` first (logs an error if the release did not run); UI-guard failures restore the guard before failing.
- **Exceptions**: RAII `FreezeReleaser` (declared before `PanoramaCamera cam`, destroyed first) releases the freeze; `cam`/`guard` destructors are idempotent `Restore()`s; the catch-all handler calls `fail()`.
- **Cancellation**: `Cancelled` exception → same `fail("CANCELLED")` path.
- **Recovery captures**: previously gated only when `freezeSimulation` was ON — a non-freeze run could append recovery captures against a LIVE scene (scene-state mixing, mandate §10 violation). **Fixed in Phase C**: recovery now requires `cfg.freezeSimulation && PanoramaFreeze::IsFrozen()`; otherwise refused with `SCENE_STATE_LOST` and the run fails honestly at stitch time.
- **Freeze duration**: the geometric validation + targeted recovery loop runs INSIDE the sweep (cheap math, no image work) before any restore; expensive stitching happens after release. Freeze diag (`FreezeDiag.json`) records `freezeHeldForAllFrames` including recovery frames.

### M2.9 — exact output cropping (the `PanoramaFillDomain.h` open point resolved)

- **`PanoramaFillDomain.h` DELETED.** It was untracked, unreferenced (SelectString over all sources: zero includes), and documented EdgeFill-era widening (`Widen`, `CropToClean`) that no longer matches the pipeline (post-M2.2 there is no fill stage; the M3 widening supersedes `Widen`). The design-D6 "commit cleaned or fold" question resolves to: delete — its `CropToClean` idea was re-implemented cleanly as `PanoramaShared::ComputeExactCrop` (pure function, `PanoramaStitchShared`).
- **`ComputeExactCrop(dom, reqH, reqV)`**: projection-aware pixel rectangle of the requested angular box inside the widened domain. A pixel is kept iff its CENTRE maps inside the requested box (per-axis exact math for equirect lon/lat, cylindrical lon + tan(lat), rectilinear tan(x)/tan(y)); the box shares the domain centre, so the crop is symmetric. Returns the kept rect plus the DELIVERED angular extents of the kept pixel centres (equals the request within ~2 pixel steps). Zero resampling: the crop is a pure sub-image copy (mandate §11).
- **Service wiring**: when the plan carries the requested box (all post-M2.4 plans), the render width is scaled (`wantW * dom.hCov/reqH`, capped) so the CROPPED width lands on the user's requested output width; the writer, report, metadata, resolution-ratio warning, sphere tag (full-sphere request crops to itself and still tags) and `CoverageMask.png` diagnostic all use the EXPORTED geometry. Whole mode crops the buffers in place (memmove); streamed mode slices the crop rect out of each band (offset pointer + full stride — WIC reads `width*bpp` per row, no copy).
- **Verdict tightened (M2.7+M2.9)**: the acceptance count is now EXACT — uncovered pixels are counted over the crop rectangle itself (`exportedUncovered`), not over an angular approximation of the requested box. Overscan-fringe gaps outside the crop can never fail (or appear in) the export; any uncovered EXPORTED pixel fails with `INCOMPLETE_COVERAGE`.
- **Honesty at the boundary**: `OUTPUT_WIDTH_ADJUSTED` warning when the pixel-centre crop lands within ±1 px of the requested output width (no resampling to force an exact pixel count); metadata records `requestedOutputWidthPx` vs `deliveredOutputWidthPx/HeightPx` and the delivered angular extents.

### M2.10 — metadata/logging completion
Added to the §24 metadata: `capture.plannedImageCount` (from the plan), `capture.captureDurationMs` (first→last frame `timestampMs`), `coverage.failureReason` (`INCOMPLETE_COVERAGE`, on failed exports), `coverage.requestedOutputWidthPx`/`deliveredOutputWidthPx`/`deliveredOutputHeightPx`/`outputResampled:false`, and the stitch report gains `exactCrop` (x0/y0, requested vs delivered extents) + `stitchedDomain`. The `panorama` block now describes the EXPORTED image (delivered extents), not the stitched overscan.

### Phase C offline validation (executed 2026-12-27)
- `tests/gcpa_exactcrop_tests.exe` — NEW: 31 geometry scenarios (equirect/cylindrical/rectilinear × standard/wide/ring-360/full-sphere/high-pitch × standard/tight/tiny requests) verifying per kept pixel that its centre is inside the requested box, that no in-box pixel was dropped (out-of-crop neighbours are outside the box), delivered extents within ~2 pixel steps, identity cases, and the scaled-width geometry (target 8192 → delivered 8192×4095): **ALL PASS (0 failures)**.
- `gcpa_planner_tests.exe`: ALL PASS (regression). `gcpa_corpus_test.exe`: PASS ×3 on the real Masterstroke corpora (3 of 7 directories are complete corpora; the rest lack frames/plan).
- Release build (Ninja/MSVC/vcpkg): succeeded; DLL SHA-256 `05CF7B32E7377AA6491856D57DC6A6CAF3AD3F59EBE12A83490E1AAC10DE6D2F` == deployed `C:\Modding\Mo2\Mods\Printscreen\SKSE\Plugins\Printscreen.dll` (post-build copy verified).
- Binary scan: no `EdgeFill`/`PatchMatch`/`opencv`/`seamlessClone` strings; `exactCrop`, `deliveredHorizontalCoverageDeg`, `captureDurationMs`, `OUTPUT_WIDTH_ADJUSTED`, `INCOMPLETE_COVERAGE`, `SCENE_STATE_LOST` all present.
- Test CMake: `gcpa_planner_tests` gained the missing `src` include dir (it only built standalone-cl before); exactcrop target added under `PRINTSCREEN_BUILD_TESTS=ON`.

## Known limitations (post-Phase C)

- Streamed-mode outputs still carry coverage only via the alpha channel (PNG/TIF); `CoverageMask.png` stays whole-mode only (the crop itself works in streamed mode via row slicing).
- In-session recovery is planner-geometric only (content-level gaps hard-fail at stitch time, by design), and now REQUIRES the simulation freeze: non-freeze runs fail honestly instead of mixing scene states.
- Delivered output geometry equals the request to whole-pixel (centre-in-box) precision; ±1 px width adjustments are warned (`OUTPUT_WIDTH_ADJUSTED`) rather than resampled away.

## Next steps

1. M2.11 in-game manual tests (Bill): the Phase B list, now checking the EXPORT is the exact requested box (metadata `delivered*` ≈ request; `exactCrop` in the stitch report) — plus a non-freeze run with an induced gap to confirm the `SCENE_STATE_LOST` refusal.
2. Optional: incremental band re-stitch for recovery attempts (design §5.2).
3. Optional: streamed-path validation via the alpha channel (design §5.3).

## Known limitations (post-Phase B)

- M2.9 exact crop not yet implemented: the exported image is the validated widened (realized-sweep/overscan) domain; the requested region is fully inside it and verified, but the output geometry is still the widened one.
- In-session recovery is planner-geometric only: it cannot fix content-level gaps (e.g. a dynamic overlay masked by PrepareSources) — those still hard-fail at stitch time, by design.
- Streamed-mode exports (huge outputs) keep coverage only via the alpha channel (PNG/TIF); the CoverageMask.png diagnostic export is whole-mode only.
- `PanoramaFillDomain.h` remains untracked (M2.9 open point 5, unchanged).

## Next steps (after Phase B)

*(Superseded by the post-Phase C list above: M2.9 is done.)*

## Known limitations (current state, post-Phase A)

*(Superseded by the post-Phase C list above.)*

- No recovery captures yet: a coverage gap fails the run; the user must re-take the panorama.
- Overscan is not yet planned: the current guarantee comes from the planner's validated grid + M3 realized-sweep widening (keeps everything captured; requested region may still sit at the very edge of coverage).
- Streamed-mode panoramas write coverage only via the alpha channel (PNG/TIF); JPG/BMP lose it (unchanged behavior).
- Manual in-game verification of the M2.2 build (a normal capture + a panorama run) is still pending — Bill's step.
