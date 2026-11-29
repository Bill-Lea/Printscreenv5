# Panorama GPU, Projections and Tiled Output Report (Phases 6, 7a, 7b, 7d)

Date: 2026-11-27. Author: Claude, completing the session 2Bob started.

## 1. What changed and why

2Bob's session left a working D3D11 compute stitcher and projection support. A review before Phase 7c/7d found four problems that blocked the remaining work:

| Problem | Effect | Fix |
|---|---|---|
| Both backends ran an "edge-extend" pass that smeared neighbouring colours into uncovered pixels and set alpha 255 | Uncovered areas were silently synthesized, against §14.2.5 (honest reporting, alpha 0). This smear produced the white blob in the first in-game panorama | Removed. Uncovered pixels are `(0,0,0,0)`. Content-aware fill is the separate, reported edge-fill step |
| Sources were expanded to linear `double` RGBA (32 B/px) and the CPU stitcher kept a whole-image `double` accumulator | 66 MiB per 1080p frame, and 2.7 GiB for a 16384 x 5461 output, all inside Skyrim's process | Sources stay as 8-bit BGRA plus a 256-entry linear table (exact same values). No accumulator: each pixel is encoded as soon as it is blended |
| The GPU did one dispatch for the whole image (the header said "tiled") | TDR risk on large outputs; widths above 16384 cannot be one D3D11 texture | Tiled dispatch (default 4096 x 256 per dispatch) into a reused UAV and staging pair |
| The service could only produce equirectangular output | Phase 7a unreachable in game | `PanoramaStitchService::Options::projection` and the `PanoramaStitchStartEx` native |

## 2. Architecture (after)

- `PanoramaStitchShared` holds the domain validation, output size (§17), `PixelToDirection` for all three projections, the sRGB table, the overlay mask and the gain solve. Both backends use this one copy (`PrepareSources`), so the CPU fallback never recomputes it.
- Both stitchers produce horizontal bands and pass them to a `BandSink`. `Stitch(in)` (whole image, for the test harnesses) still exists with the same `Result` fields, so 2Bob's `gpu_ab_test`, `pano_real_test` and `fullsphere_*` harnesses compile unchanged (add `PanoramaStitchShared.cpp` to their `cl` line).
- GPU (§16.2): it creates its own D3D11 device on the worker thread and never touches Skyrim's device or context. Sources are one immutable `R8G8B8A8_UINT` texture array holding the raw B,G,R,A bytes. The shader converts them through the same 256-entry table as the CPU, so the only remaining CPU/GPU difference is fp32 geometry and blending.
- Fallback (§16.3): with the Automatic backend the service tries the GPU first. Any init or processing failure is logged, reported (`gpuFailure`, `GPU_FALLBACK` warning) and retried on the CPU, with fresh outputs because a failed GPU attempt may already have written rows. `CANCELLED` and encoder errors never trigger a fallback.
- Tiled high-resolution output (§17.1, §18): `PanoramaImageWriter` streams PNG rows through WIC (already linked). Without edge fill, bands go straight to the encoder. No whole-image buffer and no whole-image texture exist, so 32768-px outputs work. Output is written to `Pano.png.tmp` and renamed only on success.
- Memory (§18): an estimate is made from the frame metadata before any PNG is decoded. The default limit is 60% of available physical memory, clamped to 1..16 GiB, or `Options::memoryLimitMB`. Streamed mode is refused with `MEMORY_LIMIT_EXCEEDED` if even the sources do not fit. The whole-image mode needed by edge fill is used only when it fits; otherwise edge fill is skipped with `EDGE_FILL_MEMORY_LIMIT`.
- §17 resolution warning: the report gives source and output angular density (px/deg) and warns with `OUTPUT_EXCEEDS_SOURCE_RESOLUTION` above 1.25x.
- §14.2.5.2 classification: uncovered pixels are split into expected (outside the planned angular footprint, for example rectilinear corners, or beyond the camera's pitch reach) and unexpected (with a probable cause). Unexpected gaps with edge fill off fail with `INCOMPLETE_COVERAGE`, as §28 requires. The files and report are still written for diagnosis.

## 3. Verification done in this session

The Windows-only code (D3D11, WIC, Papyrus) could not be compiled or run here and was reviewed by hand. Everything platform-neutral was compiled with g++ and run on the real 18-frame corpus (`C:\Pictures\test\Vanilla\Panorama001`, 1920x1080, 180x60 plan).

| Check | Result |
|---|---|
| New CPU stitcher vs 2Bob's CPU stitcher, equirect / cylindrical / rectilinear (150x60) at 2048 px | Bit-identical BGRA and coverage for all three; about 7x faster (no double decode) |
| Full service path (plan, metadata, decode, prepare, stitch, streamed writer, report) vs direct stitch | Identical payload hash (`9b7bd5dd…`) |
| GPU failure, so CPU fallback | Logged, reported, output complete |
| 16384 x 5461 streamed output | Peak RSS 185 MiB (old design: about 4.3 GiB); 25 s on 2 cores |
| Rectilinear 180 x 60 | Refused with `INVALID_COVERAGE_DOMAIN` and an explanation |
| Memory limit 64 MiB | `MEMORY_LIMIT_EXCEEDED` before decoding |
| Two yaw columns removed (real gap) | 53,361 px, all classified as unexpected; `INCOMPLETE_COVERAGE` |
| 2Bob's `fullsphere_plan_test` / `fullsphere_stitch_test` on the new core | ALL PASS (42 captures, 2:1, 0 uncovered incl. poles, seam continuous) |

## 4. Still to verify on Windows

1. Build. A clean configure is needed so `find_package(OpenCV)` runs. Expect the CMake message `Panorama edge fill: OpenCV …`.
2. `gpu_ab_test.exe`: rebuild with `PanoramaStitchShared.cpp` and run it. Expected: equirect and rectilinear `maxAbsDiff` <= 1, cylindrical a few LSB at extreme rows (fp32 `atan`). The GPU now samples through the same table, so differences should be equal to or smaller than 2Bob's run.
3. In game: MCM test page, Panorama stitch. Check `Diagnostics\PanoStitch.json` for `"backend":"gpu"`, `gpuAdapter`, `gpuDispatches` and `"mode":"whole"` (edge fill is requested by the test button).
4. Large output: call `PanoramaStitchStartEx(base, 32768, true, -1, false)` and confirm `"mode":"streamed"` and a valid 32768 x 10923 PNG.

## 5. Known limits

- GPU source frames must all be the same size (they always are for one capture). Otherwise the GPU reports `GPU_UNSUPPORTED` and the CPU is used.
- Formats: PNG only, as before. TIFF, DDS and JPEG (§14.2.5.5) are not implemented yet.
- `PanoramaStitchStatus` reports progress. A full progress, cancel and preset UI is Phase 8 (MCM).
