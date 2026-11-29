# Panorama Risk Register

**§30.1 initial deliverable** — companion to the Phase 0 audit
**Spec:** v1.1 · **Date:** 2026-11-25 · **Author:** 2Bob

Severity: **H**=can fail acceptance / needs approval to pass · **M**=degrades quality or schedule · **L**=documented limitation.

| # | Risk | Sev | Impact if realized | Mitigation | Owner phase | Status |
|---|---|---|---|---|---|---|
| R1 | Free camera does not keep the optical center fixed (pivot offset / collision pull-back) | H | Parallax errors; stitching fails §28 fixed-camera gate (≤0.01 unit) | Phase 1 measures the pivot empirically; fallback: direct `NiTransform` writes on `cameraRoot` with saved/restored state; worst case: document + approval for deviation | 1–2 | Open |
| R2 | Free-camera pitch clamps (~±85°, `tfc` behavior) prevent polar captures | H | Full-spherical/pole coverage impossible | Phase 1 measures actual clamp; fallback: direct node transform route bypassing state clamps; spec already allows dedicated polar handling (§11.5) | 1–2 | Open |
| R3 | Frame-to-orientation desync: `AcquireNextFrame` returns a frame rendered with the previous orientation | H | Ghost/blur or wrong-angle source frames → stitching errors | Settle-frame policy calibrated in Phase 1; per-frame metadata verification (read back camera orientation at capture time, discard mismatches, §12.1 steps 2–3); future render-target backend removes the class | 1, 4 | Open |
| R4 | Out-of-process overlays (ENB/ReShade/Steam/Discord/CS ImGui) captured by Desktop Duplication | M | Repeating artifacts in panorama; user confusion | Documented limitation (audit §12); docs instruct users to disable overlays; render-target backend (§12, Phase 6+) is the structural fix | 4, docs | Accepted, documented |
| R5 | OpenCV static addition: +15–25 MB DLL, thread-pool contention, symbol/CRT conflicts | M | Plugin bloat; game starvation during edge fill | Gated to Phase 5.1 after stitching passes; `default-features=false` limited to core/imgproc/photo; `cv::setNumThreads` bounded; size delta + conflict check reported before merge (spec §2.2 stop rule) | 5.1 | Planned |
| R6 | `NiCamera` frustum semantics misread (angle-vs-distance convention) | M | Wrong intrinsics → subpixel stitching failure | Cross-validate three ways in Phase 1: frustum vs requested FOV vs `WorldPtToScreenPt3` probe points; acceptance gate on measured RMS | 1 | Open |
| R7 | Coordinate-convention mismatch (Gamebryo vs DirectXMath vs HLSL) | M | Reprojection sign errors (mirrored/rotated panorama) | Phase 1 pins the documented convention set (§9.2); synthetic tests with known environments catch any residual error (§27.1) | 1, 5 | Open |
| R8 | Pausing menu / UI re-enable mid-group | M | Interrupted capture or contaminated frames | Existing `MenuEventSink` cancel path + §12.4.3 verification loop + re-apply budget (2) + `UI_VISIBILITY_CHANGED` | 2, 4 | Mitigated by design |
| R9 | `TakePhoto` ↔ panorama busy arbitration regresses existing behavior | M | User-facing regression in still/video capture | Explicit cross-subsystem busy flag (audit §9/§15); §27.3 regression tests; "busy" rejection instead of silent cancel both ways | 8 | Planned |
| R10 | Player-model hiding (`SetAppCulled`) leaks state or hides wrong geometry | M | Visible player in nadir, or missing player after panorama | Phase 2 proof on node set; restore in the same RAII restoration path as camera/UI; if unproven → documented fallback: nadir marked uncovered (§12.5) | 2 | Open |
| R11 | Dynamic rendering effects (TAA, auto-exposure, water) cause visible seams between frames | M | Visual (not geometric) inconsistency in panorama | Spec separates geometric from visual acceptance (§28); freeze-simulation + same-frame-settle reduces; ENB/CS configs documented as unsupported if unstable (§12.3); no global mod disabling without authorization | 4, docs | Documented |
| R12 | 64 GB RAM exhausted by full-spherical 8K source sets (e.g., 30–40 frames × 2560×1440 BGRA ≈ 0.7 GB + stitch buffers) | L–M | `INSUFFICIENT_MEMORY` failures on large presets | Planner emits memory estimate (§11.2); source frames streamed to disk unless stitching immediately; output tiling in Phase 7 | 3, 5 | Planned |
| R13 | Panorama sequence/event protocol drift breaks Papyrus scripts | M | Broken MCM/scripts for existing users | Follows the verified `TakePhoto` protocol exactly (audit §7); §27.3 JSON-settings regression test (missing keys must not reset) | 8 | Mitigated by design |
| R14 | HLSL compute-shader path (Phase 6) not compilable in current CMake (no HLSL build rule today) | L | Schedule slip in Phase 6 | Audit §13 known; add FXC custom command or offline-compiled headers; CPU reference remains the fallback backend | 6 | Known |
| R15 | Version skew (vcpkg 5.0.6 vs project 5.0.7) confuses release tracking | L | Packaging confusion only | Use existing version-bump procedure at Phase 10 | 10 | Noted |

**Stop-and-report triggers** (per spec §2.2/§30.15): R1/R2 measurement failure with no transform-write fallback · R5 conflict check failure · any acceptance-gate failure without an approved adjustment.
