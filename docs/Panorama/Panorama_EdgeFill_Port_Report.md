# Panorama Edge Fill Port Report (Phases 5.1 and 7c)

Date: 2026-11-27. Spec: §2.2, §4.8, §14.2, §18, §27.1.

## 1. Source

`EdgeFillParams.h`, `EdgeFillProcessor.h/.cpp` and `PatchMatchInpainter.h/.cpp` were copied from PhotoFileMergeV2 (`src/rendering/`) by 2Bob into `src\Panorama\EdgeFill\`. Record the PhotoFileMergeV2 commit hash here: `________`. It was not recorded during the copy.

## 2. Dependency (§2.2)

- vcpkg `opencv4`, `default-features: false`, features `["thread"]`. The core, imgproc and photo modules come with the port. Only `core`, `imgproc` and `photo` are requested and linked (`find_package(OpenCV COMPONENTS core imgproc photo)`).
- Triplet `x64-windows-static-md`, the same as the project. Static, so no extra DLLs go in `Data\SKSE\Plugins`.
- OpenCV types appear only in `EdgeFill\*.cpp` and the processor and inpainter headers. `PanoramaEdgeFill.h`, the stitchers, the service and the Papyrus bindings are OpenCV-free.
- If OpenCV is not found, CMake leaves out `EdgeFillProcessor.cpp` and `PatchMatchInpainter.cpp`, the plugin still builds, and edge fill reports `EDGE_FILL_UNAVAILABLE` honestly.
- DLL size delta: `________` KB (fill in after the first build: Release DLL with OpenCV minus without).

## 3. Adaptations (each marked `// PrintscreenV5:` in code)

| Item | Where | Rule |
|---|---|---|
| `adaptiveSmallGapCrop` | `EdgeFillParams.h`, adapter | Forced `false`; the adapter also refuses any result with `cropped = true` |
| `bleedMarginPx` | `EdgeFillParams.h`, adapter | 0 |
| Unconditional 10 px alpha ring (`kAlphaRingPx`) | `EdgeFillProcessor.cpp` | Disabled when `bleedMarginPx == 0`. The feather blend has no dark ramp, so covered pixels are never re-synthesized |
| Brightness heuristic fallback | `EdgeFillProcessor.cpp::generateFillMask` | A coverage mask that does not line up now fails honestly instead of falling back to the near-black heuristic (§14.2.2) |
| Cooperative cancellation | processor, inpainter (2Bob), adapter | Checked between regions, phases and PatchMatch tiles; nothing is published on cancel |
| 360° wrap | adapter | Regions are read with wrapped columns (pad = `pmSearchRadius + pmPatchSize`). In a full-turn region the last pad columns before the seam are cross-faded into the left-padding copy, so fills across the seam are continuous |
| Polar warning | adapter | `EDGE_FILL_POLAR` when synthesized pixels lie at abs(latitude) >= 75° |
| Large outputs (§18) | adapter, `PanoramaEdgeFillRegions` | Above the memory budget, each connected gap is filled as its own ROI (bounding box grown by the PatchMatch reach, merged, wrap-aware). The whole image is never copied into `CV_32FC3`. A single ROI over budget fails honestly |
| Threads (§2.2) | adapter | `cv::setNumThreads(budget)`, restored afterwards |
| Progress | adapter, service | `[EdgeFill] …` messages go to `PanoramaStitchStatus()` and the log |

## 4. Bugs fixed in 2Bob's draft adapter

1. **Inverted mask.** `setAlphaMask()` expects alpha (255 = covered); the draft passed 255 = hole, which would have re-synthesized the real image and kept the holes.
2. **ROI size mismatch.** The draft passed the full image with an ROI rectangle, so the processor would have silently used the heuristic mask.
3. **Missing fill mask.** `FillResult::fillMask` is only filled when `generateDebugMask` is set; the draft read it anyway, which would have crashed.
4. **Coverage overwritten.** Filled pixels were written into the coverage mask. Coverage now stays the ground truth, and synthesized pixels are recorded in `Diagnostics\EdgeFillMask.png`.

## 5. Honesty rules (§14.2.5), as implemented

- Raw uncovered count, percentage, expected/unexpected classification, bounding box and regions are always in `PanoStitch.json`.
- Above `edgeFillMaxPercent` (default 5%): no fill, `EDGE_FILL_LIMIT_EXCEEDED`, panorama written unfilled.
- Results: `success && filled` gives `applied = true`; `success && !filled` is an honest skip with a message; `!success` gives `EDGE_FILL_FAILED` and keeps the unfilled panorama.
- Merging happens only where the processor synthesized and the pixel was a real hole, so unfilled pixels are bit-identical. Filled pixels get alpha 255; remaining holes keep alpha 0.
- Diagnostics: `PanoUnfilled.png` (when edge fill is requested and gaps exist) and `EdgeFillMask.png` (when applied).

## 6. Tests (§27.1)

The processor itself is unchanged PhotoFileMergeV2 code apart from the two marked lines above. It was syntax-checked against the vcpkg OpenCV 4 headers (no new warnings). OpenCV libraries for an executable test were not available in this session, so the adapter (all PrintscreenV5 logic) was tested against a stand-in processor that fills holes with a column-keyed pattern:

| Gate | Result |
|---|---|
| Border hole (whole-image mode) | Only hole pixels modified; alpha 255; all others bit-identical |
| Polar cap, 360°, ROI mode | Filled; polar warning; seam continuous |
| Interior hole (dropped frame), ROI mode | One region; honest merge |
| Seam-crossing hole, 360°, ROI and whole modes | Continuous across x = W-1 / 0; each pixel written once |
| Over the fill limit | Honest skip; image untouched |
| Cancellation | Nothing published |
| Size mismatch, mode NONE | Honest failure / skip |
| Gap-region finder (separate test) | Seam joins, specks (9,396, coarse-grid path), full containment, no overlaps |

**Still to run on Windows:** the real PatchMatch on a capture with gaps. Remove two yaw columns (frames 3, 4, 9, 10, 15, 16) from a copy of Panorama001. That leaves a 3.8% gap, under the 5% default limit. Run the MCM test stitch on that folder (it requests edge fill) and inspect `Pano.png`, `PanoUnfilled.png` and `EdgeFillMask.png`.
