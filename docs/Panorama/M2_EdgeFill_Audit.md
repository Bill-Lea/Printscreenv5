# M2.1 — EdgeFill Implementation Audit

**Date:** 2026-12-27
**Repo:** `C:\CodePackages\Printscreenv5`
**Work package:** M2.1 of `Edgefill_Revision.md` (EdgeFill removal and Guaranteed Panorama Coverage)
**Scope:** Locate and document every component associated with EdgeFill, determine which synthetic-completion algorithms are present, and record the proposed disposition of each component. This is a *technical inventory*; it is **not** a formal legal patent clearance.

---

## 1. Summary

EdgeFill in PrintscreenV5 is a content-aware fill subsystem ported from PhotoFileMergeV2 (see `docs/Panorama/Panorama_EdgeFill_Port_Report.md`). It is activated by an explicit user option (`edgeFill`, default **off**) and fills the ragged uncovered edges of a stitched panorama with **synthesized** pixels copied from surrounding real texture, in three algorithms: OpenCV `seamlessClone` (Poisson), OpenCV Telea inpainting, and a **full PatchMatch implementation** written in-repo (`PatchMatchInpainter`) — with randomized patch search and neighbor propagation, the exact algorithm family the M2 mandate prohibits.

Key facts established by the audit:

1. **PatchMatch is present and active** (default fill mode 4 = PATCHMATCH) — not a dormant port.
2. The synthetic algorithms live in `src/Panorama/EdgeFill/` (9 files, ~2,300 LOC); the pipeline hooks are limited to `PanoramaStitchService.cpp` (fill stage), `PanoramaController` (request plumb-through), and Papyrus `Bindings.cpp` / `Printscreen_MCM_Script.psc` (user option).
3. **OpenCV is an EdgeFill-exclusive dependency** (`core/imgproc/photo` components only; no other source file references OpenCV) and can be removed from `vcpkg.json` together with the fill. The plugin already builds OpenCV-free with the fill reported "unavailable".
4. `PanoramaEdgeFillRegions` (gap-region finding) is a geometric utility that the coverage report uses independently of filling; its logic is trivially replaceable inline (or retained, renamed — decision recorded below: **remove**, 25 LOC equivalent inline).
5. GCPA replaces the *acquisition* strategy (overscan + coverage validation + exact crop), not the fill stage per se: after M2.2 the stitch service's "fill" stage becomes a pure coverage *verdict* stage, and `PanoramaFillDomain::CropToClean` (shared, used by the fill-widening path) is the seed of M2.9 exact cropping.

---

## 2. Algorithm inventory (what is actually implemented)

| Algorithm | Present? | Where | Evidence |
|---|---|---|---|
| PatchMatch | **YES — full implementation** | `PatchMatchInpainter.cpp/.h` (574 LOC) | Randomized NNF init + random search (`randomInt/randomDouble`, coarsest-level "random NNF"), neighbor correspondence **propagation** (alternating scan order, `propagation()`), coarse-to-fine pyramid, vote/reconstruct. Default mode (`edgeFillMode = 4`). |
| Generalized PatchMatch | No | — | Single-scale-of-source patch search; no k-coherence/multi-offset variant found. |
| Randomized patch searching | **YES** | `PatchMatchInpainter` | `randomInt`/`nextRandom` (xorshift-class PRNG) drives NNF initialization and random-search candidates. |
| Neighboring patch correspondence propagation | **YES** | `PatchMatchInpainter::propagation()` | Explicit scanline propagation up/left then down/right per iteration parity. |
| Exemplar-based texture synthesis | **YES** | `PatchMatchInpainter` + `EdgeFillProcessor` | Votes reconstruct hole pixels from best-matching exemplar patches. |
| Coherent struct. fill | YES (as above) | — | — |
| Poisson seamless cloning | **YES** | `EdgeFillProcessor.cpp` (`cv::seamlessClone`, staged in 8-bit) | Mode `SEAMLESS_ONLY` (1) and part of `HYBRID` (3). |
| Telea inpainting | **YES** | `EdgeFillProcessor.cpp` (`cv::inpaint`, TELEA) | Mode `INPAINT_ONLY` (2), HYBRID residual sweep, and the post-fill residual black sweep. |
| Synthetic image completion (any form) | **YES** | all of the above | The subsystem's entire purpose is synthetic completion of uncovered panorama edges. |

**Conclusion:** the current implementation contains the prohibited algorithm family (PatchMatch, randomized patch search, propagation, exemplar-based synthesis) plus two OpenCV-based completers. Nothing outside `src/Panorama/EdgeFill/` implements any of these.

---

## 3. Component inventory and disposition

### 3.1 C++ implementation files (`src/Panorama/EdgeFill/`)

| File | LOC | Purpose | Disposition (M2.2) |
|---|---|---|---|
| `EdgeFillParams.h` | ~90 | Parameter struct + `FillMode` enum (NONE/SEAMLESS_ONLY/INPAINT_ONLY/HYBRID/PATCHMATCH), PatchMatch knobs | **DELETE** (mode enum mirrored for metadata until M2.2 removes the fields) |
| `EdgeFillProcessor.h/.cpp` | ~230 / 1167 | Ported PhotoFileMergeV2 processor: content/alpha gap masks, border-connected filtering, seamlessClone staging, Telea refinement, PatchMatch dispatch, thin-gap pre-pass, feather merge | **DELETE** |
| `PatchMatchInpainter.h/.cpp` | ~180 / 574 | The PatchMatch engine (pyramid, propagation, random search, voting, exclude-mask) | **DELETE** — the prohibited algorithm |
| `PanoramaEdgeFill.h/.cpp` | ~100 / 370 | OpenCV-free adapter: `Available()`, `Apply()`, Request/Result, 360° wrap padding, per-region ROI under memory limit, cancellation, progress | **DELETE** (the `Result`/`Request` types and `Apply` disappear with the stage) |
| `PanoramaEdgeFillRegions.h/.cpp` | ~60 / 230 | Wrapped connected-component gap-region finding over the coverage mask (run-length + DSU) | **DELETE**; the one remaining caller (coverage-report `regions` array, `FindGapRegions`) is replaced by a small inline bounding-box scan of the coverage mask, or the report field is dropped in M2.2 (decision: drop the regions detail from the coverage report; `boundingBox` already exists) |

### 3.2 Pipeline call sites

| Location | Lines (approx.) | What | Disposition |
|---|---|---|---|
| `PanoramaStitchService.cpp` include | 9–10 | `#include "Panorama/EdgeFill/PanoramaEdgeFill.h"`, `PanoramaEdgeFillRegions.h` | DELETE |
| `PanoramaStitchService.cpp` fill-widening block | 645–676 | `PanoramaEdgeFill::Available()` check; `PanoramaFillDomain::Widen` to keep ragged sweep edges for filling; `EDGE_FILL_MEMORY_LIMIT` warning path | DELETE the EdgeFill widening (the M3 realized-sweep widening at 480–560 stays — it is capture-coverage-based and validation-driven, not fill-based) |
| `PanoramaStitchService.cpp` whole/stream mode choice | 727–760 | `fillAvailable`, `wholeMode`, `fillMaskBytes`, `fillSkipCode/Text` ("built without OpenCV") | SIMPLIFY: `wholeMode` becomes a pure memory decision (whole in-memory stitch when it fits, streamed otherwise); all edge-fill skip codes/messages removed |
| `PanoramaStitchService.cpp` `cropBack` + limit check | 985–1003 | Cuts back to the gap-free rectangle when fill can't run / gaps exceed `edgeFillMaxPercent` | REMOVE `cropBack` (with EdgeFill gone the domain is never fill-widened; M2.9 exact crop replaces this concept) |
| `PanoramaStitchService.cpp` coverage report regions | 1023–1037 | `FindGapRegions` for `coverage.regions` | REMOVE (see 3.1) |
| `PanoramaStitchService.cpp` EdgeFill stage (§6) | 1041–1103 | The whole `PanoramaEdgeFill::Apply` invocation, `ef` report JSON, `[EdgeFill]` status lines, `edgeFillMs` timing | DELETE; replaced by M2.7 coverage validation verdict (already exists as stage 8 — keep and promote) |
| `PanoramaStitchService.cpp` metadata `edgeFill` block | 1195–1212 | `kModes[]`, `m["edgeFill"]` with `synthesizedPixelCount`, "SYNTHESIZED" note | REPLACE with `"coverageMethod": "overscan"`, `syntheticFillUsed: false`-style fields per M2.10 (fields adapted to the existing schema) |
| `PanoramaStitchService.cpp` coverage verdict | 1227–1236 | `remainingUncoveredPixels`, INCOMPLETE_COVERAGE failure when unexpected gaps and **no** edgeFill | KEEP — becomes the sole verdict; M2.7 turns "remaining > 0" into an explicit incomplete-coverage failure in all cases |
| `PanoramaStitchService.h` Options | 53–55 | `edgeFill`, `edgeFillMaxPercent`, `edgeFillMode` | DELETE all three (obsolete configuration parameters, §M2.2 item 6) |
| `PanoramaStitchService.h` comment | 60 | "Worker threads ... and OpenCV" | UPDATE comment (threads now CPU-stitch only) |
| `PanoramaController.h` Request | 49 | `bool edgeFill = false` | KEEP as **deprecated, inactive** parameter (Papyrus signature compatibility, §M2.2) — value ignored, logged once as deprecated |
| `PanoramaController.cpp` payload | 159–160, 212–214, 295, 300, 315–316, 338–339 | `edgeFillRequested`/`edgeFillApplied` JSON payload fields, log line, "EdgeFilling" status mapping, `o.edgeFill = req.edgeFill` | KEEP the two payload fields as deprecated (always `false`/`false`-applied) so old consumers don't break; remove the `EdgeFilling` state branch and the `o.edgeFill` assignment |
| `PanoramaFillDomain.h` (Widen, CropToClean) | — | Domain widening/cropping utilities shared with the M3 realized-sweep logic | **KEEP** (shared; used outside the fill path; CropToClean is the M2.9 exact-crop primitive) |

### 3.3 Third-party / build dependencies

| Item | Where | Disposition |
|---|---|---|
| OpenCV (`opencv4`, features `thread`; components `core/imgproc/photo`) | `vcpkg.json` (v4.12.0); `src/CMakeLists.txt` lines 73–76 (`find_package(OpenCV QUIET COMPONENTS core/imgproc photo)`), 99–104 (per-file source exclusions), 263 (`OpenCV_LIBS` link), 286–289 (`PRINTSCREEN_HAS_OPENCV`, status message); `BUILD.md` line 61 | **REMOVE everywhere.** Verified no other source file uses `cv::`/OpenCV headers (only comments elsewhere). Exclusively EdgeFill's dependency. |
| `PRINTSCREEN_HAS_OPENCV` define | `src/CMakeLists.txt` 286–289 | DELETE (no remaining consumer) |

### 3.4 Papyrus / MCM / config

| Item | File | Disposition |
|---|---|---|
| `TakePanorama(..., Bool EdgeFill = False, ...)` parameter | `Papyrus Scripts/printscreen_formula_script.psc` line 56 | **KEEP, deprecated & inactive** (positional-signature compatibility; §M2.2 migration mechanism). The native side accepts and ignores it. |
| `a_edgeFill` native parameter, `r.edgeFill = a_edgeFill` | `src/papyrus/Bindings.cpp` 582, 603 | KEEP parameter; assignment becomes a no-op (or assigns the deprecated Request field, which is ignored) |
| `PanoramaEdgeFill` property, JSON save/load (lines 222, 681–683), `TakePanorama` call argument (1017) | `Papyrus Scripts/Printscreen_MainQuest_Script.psc` | KEEP as deprecated saved-config property (loaded, never acted upon). The saved `PanoramaEdgeFill` JSON key is preserved for old config files. |
| `oidPanoEdgeFill` MCM toggle (AddToggleOption 597, handlers 691/737–739) | `Papyrus Scripts/Printscreen_MCM_Script.psc` | **REMOVE the toggle** (retire the MCM control, §M2.2 item 7) — or grey out; decision: remove, since the option can no longer do anything and a dead toggle misleads users |
| Mod-event JSON keys `edgeFillRequested`/`edgeFillApplied` | `Bindings.cpp` 568 comment; `PanoramaController.cpp` payload | KEEP keys, always `false` (documented in M2 docs) |

No `.toml`/INI config file references EdgeFill (`src/config.cpp` clean; no `Printscreen.toml` in repo — deployment supplies it).

### 3.5 Tests

| Item | Disposition |
|---|---|
| No dedicated EdgeFill test target exists in this repo (unlike PhotoFileMergeV2's `edgefill_probe`). `docs/Panorama/Panorama_Test_Plan.md` has 4 EdgeFill references. | UPDATE the test plan in M2.2 (M2.11 will add Test 11 "EdgeFill removal" verification: grep-based source assertions + build). |

### 3.6 Documentation

| Item | Disposition |
|---|---|
| `docs/Panorama/Panorama_EdgeFill_Port_Report.md` | Keep as historical record; add a header note that the subsystem was removed in M2 |
| `docs/Panorama/Panorama_Implementation_Plan.md`, `Panorama_Repository_Audit.md`, `Panorama_Test_Plan.md` (EdgeFill references) | Update in M2.2 to point at this audit + M2 docs |
| `mod/Documentation/PrintScreenV5_TechnicalReference.md` (13 refs), `PrintScreenV5_UserGuide.md` (2 refs) | UPDATE: remove the Edge fill feature description and MCM toggle mention; state that all pixels are captured |
| `tools/Make-CorrespondingSource.ps1` (OpenCV mentions, lines 13, 209) | UPDATE: OpenCV is no longer a dependency |

### 3.7 Logging / status

`[EdgeFill] ...` status strings and the `EdgeFilling` state mapping in `PanoramaController.cpp` 315–316 are removed with the stage. `EDGE_FILL_*` warning codes (`EDGE_FILL_MEMORY_LIMIT`, `EDGE_FILL_CROPPED_INSTEAD`, `EDGE_FILL_FAILED`) disappear; coverage-related codes (`UNEXPECTED_UNCOVERED`, `INCOMPLETE_COVERAGE`, `COVERAGE_LOST_IN_FORMAT`, `STATIC_OVERLAY_MASKED`) are kept for M2.7.

### 3.8 Image export processing

`PanoramaImageWriter` itself has **no** EdgeFill coupling (only the alpha-covers-coverage semantics and the "Writing unfilled" string used by the controller state mapping, which is removed). Keep unchanged. The `PanoramaSphereTag` files are unrelated (keep).

---

## 4. Verified non-EdgeFill couplings (do NOT remove)

- `PanoramaFillDomain::Widen` / `CropToClean` — used by the M3 realized-sweep widening, which is validation-driven capture-coverage logic, independent of filling.
- Coverage mask production (`wholeCov`, `CoverageStats`, `Classifier`) — the ground-truth mask machinery is exactly what M2.6/M2.7 build on.
- `PanoramaShared::PrepareSources`, exposure gains, overlay-mask detection — shared stitcher utilities.
- Worker-thread budget (`ThreadBudget`) — used by CPU stitcher; only the "OpenCV" comment changes.

## 5. Removal-order plan for M2.2 (traceable, incremental)

1. `src/Panorama/EdgeFill/` directory (all 9 files) — `git rm`.
2. `PanoramaStitchService.cpp`: includes, fill-widening block, wholeMode/fillSkip logic, `cropBack`, regions report, stage §6, metadata block; `.h`: the three Options fields.
3. `PanoramaController.cpp/.h`: `EdgeFilling` state mapping, `o.edgeFill` assignment; Request keeps deprecated field.
4. `Bindings.cpp` + `.psc` files: MCM toggle removal; deprecated-inactive parameter retention.
5. `src/CMakeLists.txt`: OpenCV find/exclusions/link/define removal; `vcpkg.json`: drop `opencv4`; `BUILD.md`, `Make-CorrespondingSource.ps1`, mod docs updates.
6. Verify: `Select-String -Pattern "PatchMatch|seamlessClone|EdgeFillProcessor"` over `src/` returns nothing active; build (OpenCV-less) succeeds; deploy + commit.

Each numbered step above is one incremental commit (M2.2 mandate), with a full rebuild + deploy after step 5.

---

## 6. Open points carried to M2.3 design

1. Whether `coverage.regions` detail should be re-introduced as a GCPA diagnostic (the removed `FindGapRegions` logic is the natural seed for M2.7 "identify the missing regions") — design decision in `M2_GCPA_Design.md`.
2. `PanoramaEdgeFill::Request.memoryLimitBytes`-style whole-image budgeting stays, but re-purposed: whole-mode becomes the *only* mode for coverage validation (streamed band output cannot be re-validated in place without a second pass).
3. The deprecated `edgeFillRequested`/`edgeFillApplied` event fields get a successor pair (`coverageMethod`, `coverageValidationPassed`) per M2.10.

*End of M2.1 audit.*
