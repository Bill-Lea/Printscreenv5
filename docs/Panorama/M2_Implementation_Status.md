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
| M2.4 | Mathematical overscan calculation | NOT STARTED | design §3 D3, §4 |
| M2.5 | Revised camera scan planning | NOT STARTED | design §3 D2 |
| M2.6 | Coverage masks | PARTIAL (mask exists, is exact; diagnostic export + tolerance formalization pending) | design §3 D4 |
| M2.7 | Coverage validation + recovery | PARTIAL (hard `INCOMPLETE_COVERAGE` verdict active since M2.2; recovery loop NOT started) | design §3 D5 |
| M2.8 | Game-state preservation integration | NOT STARTED (M1 freeze mechanism exists and is unchanged) | design §3 D5/D8 |
| M2.9 | Exact output cropping | NOT STARTED (`CropToClean` primitive exists; `PanoramaFillDomain.h` still untracked — open point 5) | design §3 D6 |
| M2.10 | Metadata and diagnostics | PARTIAL (`coverage.method/syntheticFillUsed/validationPassed` recorded since M2.2; GCPA fields pending) | design §4 |
| M2.11 | Testing | NOT STARTED (Test 11 "EdgeFill removal" static checks pass; automated tests pending) | below |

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

## Next steps (Phase B)

1. M2.4: `PlanAcquisition` in `PanoramaScanPlanner` (overscan math, impossible-request diagnostics).
2. M2.5: wire the acquisition domain into `MakePlan`/`PanoramaCapture`.
3. M2.6/M2.7: coverage-mask diagnostic export; recovery loop in `PanoramaController`.
4. M2.9: resolve `PanoramaFillDomain.h` status; requested-region crop.
5. M2.10/M2.11: metadata fields; offline + synthetic tests; in-game test instructions for Bill.

## Known limitations (current state, post-Phase A)

- No recovery captures yet: a coverage gap fails the run; the user must re-take the panorama.
- Overscan is not yet planned: the current guarantee comes from the planner's validated grid + M3 realized-sweep widening (keeps everything captured; requested region may still sit at the very edge of coverage).
- Streamed-mode panoramas write coverage only via the alpha channel (PNG/TIF); JPG/BMP lose it (unchanged behavior).
- Manual in-game verification of the M2.2 build (a normal capture + a panorama run) is still pending — Bill's step.
