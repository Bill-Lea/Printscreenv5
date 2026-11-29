# Panorama Repository Audit

**Phase 0 deliverable** — Panorama Capture and Stitching Subsystem (spec v1.1)
**Repository:** `C:\CodePackages\PrintscreenV5`
**Audit date:** 2026-11-25
**Auditor:** 2Bob
**Status:** Complete. No implementation changes made in this phase.

---

## 1. Environment Verification (spec §2)

| Item | Spec requirement | Actual repository state | Verdict |
|---|---|---|---|
| CommonLibSSE-NG | v6.4.0, commit `e7863a71523a2896c92ea9d3105c0d121dcdba0d` | `CMakeLists.txt` FetchContent pins exactly that tag; `build/_deps/commonlibsse-src` present | ✅ Agrees |
| C++ standard | C++20/23 | `src/CMakeLists.txt`: `CMAKE_CXX_STANDARD 20`, required | ✅ (C++20) |
| Build system | CMake / Ninja | `CMakePresets.json`: Ninja generator, MSVC cl.exe, SDK 10.0.26100.0 | ✅ |
| Compiler | VS 2022 | cl.exe 14.44.35207 toolchain paths in presets | ✅ |
| vcpkg triplet | `x64-windows-static-md` (or current) | `VCPKG_TARGET_TRIPLET = x64-windows-static-md`, `CMAKE_MSVC_RUNTIME_LIBRARY = MultiThreadedDLL` | ✅ Confirmed for §2.2 |
| Dependencies | unchanged unless authorized | `vcpkg.json` 5.0.6: directxmath, directxtex, directxtk, fmt, lodepng, libpng(apng), nlohmann-json, rapidcsv, simpleini, spdlog, toml11, xbyak. **No OpenCV** — confirms spec §2.2 statement | ✅ |
| Version | — | `CMakeLists.txt` `project(Printscreen VERSION 5.0.7)` vs `vcpkg.json` "5.0.6" | ⚠️ Minor version skew (see §14 Discrepancies) |

Note: directory casing on disk is `Printscreenv5` in the path given by the owner; the spec writes `PrintscreenV5`. Same repository; no action needed beyond path care in scripts.

---

## 2. Capture Architecture

**Layout** (`src/capture/`): `CaptureSession` (orchestrator), `CaptureRequest` (params), `FrameAcquirer` (DXGI Desktop Duplication, owns its own D3D11 device), `FrameQueue` (GPU texture ring buffer, producer/consumer), `GPUScaler` (GPU bilinear downscale), `CancellationToken`, `TempFileGuard`.

Key facts:

- **FrameAcquirer** owns a *separate* D3D11 device + `IDXGIOutputDuplication` (not Skyrim's device). `AcquireFrame()` → CPU `DirectX::ScratchImage` (stills/animated); `AcquireFrameGPU()` → raw desktop texture (video, zero-copy). This is the capture backend panorama acquisition should reuse (spec §12 permits Desktop Duplication as initial backend). It also exposes `GetDevice()/GetContext()` — useful later for the GPU stitcher without touching Skyrim's immediate context (spec §16.2).
- **Frame availability signal:** `AcquireNextFrame` returns only when the desktop compositor presents a *new* frame (0 ms non-blocking / 100 ms retry loop). A successful acquire therefore bounds "a newly rendered frame is available" (§12.1 step 5) — but it is a *compositor* frame, not proof of which game camera orientation it shows. The spec's requirement that synchronization be experimentally verified (§12.2) stands: Phase 4 must correlate AcquireNextFrame returns with camera-update frames (e.g., apply orientation, discard N settle frames, then capture — with N calibrated in Phase 1 diagnostics).
- **Still path** `RunStill` (CaptureSession.cpp:202): one `AcquireFrame`, EXIF via `GameCamera::FocalLength35mmFromFOV`, `StillEncoder`. The still path is *not* suitable for panorama groups (see §4 below).
- **CancellationToken**: cooperative, checked inside FrameAcquirer (`E_ABORT`), plumbed to `MenuEventSink` via weak pointer. Reusable for panorama cancellation; edge fill will add its own cooperative checks per §14.2.4.

## 3. Threading Model

- One worker thread per capture (`CaptureSession::Start` → `std::thread`), joined under `joinMutex_`; state machine Idle/Starting/Running/Done; single-capture-at-a-time enforced by `mutex_`.
- Game-thread marshalling: `SKSE::GetTaskInterface()->AddTask()` (used by `HideUIAsync`/`RestoreUIAsync`, mod-event queueing, Papyrus re-init). `ConsoleCommandQueue` exists (Enqueue/Drain on game thread) — **not** needed for UI (showMenus is a plain bool) but available if a console-command route is ever required.
- PCH (`src/pch.h`) includes RE/Skyrim, SKSE, D3D11, DirectXTex, WIC, MF — heavy but stable; panorama files will inherit it via the glob-based build (§13).
- **Panorama implication:** the spec's PanoramaController should own its own worker thread(s) and reuse the AddTask pattern for camera/UI/menus. Camera orientation *writes* must go through a verified game-thread mechanism — the engine applies camera state in its update loop, so writes must be queued to the game thread and *read back* for verification (§12.1 steps 1–3). No existing code writes camera orientation (see §5) — this is new work.

## 4. UI Suppression Path (spec §12.4) — verified reusable

- `UIController::HideAll()/RestoreAll()` toggle `RE::UI::showMenus` — plain bool write, thread-safe, saves/restores the previous value (a panorama started with `tm` off stays off afterwards). `AreHidden()` readback exists for §12.4.3 verification. Granular Scaleform helpers exist but will NOT be used (spec §12.4.1).
- `MenuEventSink` maintains `menusHidden_` flag, cancels the active token when a pause/input menu opens (list + `kPausesGame` flag check), restores UI on cancel; non-pausing popups (QuickLoot) deliberately do not cancel. Cached `IsGamePaused()` is already Papyrus-exposed. All of this matches §12.4.4's requirements verbatim — reuse as-is; `PanoramaUIGuard` will wrap `UIController` + `MenuEventSink::SetMenusHidden` and register a panorama token.
- **Per-frame UI restore hazard (spec §12.4.2) — confirmed present:** `TakePhoto` passes an `AcquisitionCallback` that calls `RestoreUIAsync()` + `SetMenusHidden(false)`, and `RunStill` fires it after its single frame (CaptureSession.cpp:915, 934). Panorama acquisition must NOT go through `RunStill`; it must drive `FrameAcquirer` directly with a group-level callback that fires once after the last frame. This is exactly what the spec mandates.
- **Ordering guarantee** documented in `TakePhoto` (queue hide before `Start()` so the task queue sees [Hide, Restore]) must be preserved by `PanoramaUIGuard`.

## 5. Camera Access Facilities (spec Phase 0 item; Phase 1/2 groundwork)

Current state: **read-only FOV only.**

- `GameCamera::GetHorizontalFOVDegrees()` reads `PlayerCamera::worldFOV` / `firstPersonFOV` (offsets 0x13C/0x140 — verified against the pinned CommonLib `RE/P/PlayerCamera.h`), with sanity fallback. No orientation, no projection-matrix access, no write path today.
- Verified available in the pinned headers (CommonLibSSE-NG `e7863a7`):
  - `RE::TESCamera` (`RE/T/TESCamera.h`): `currentState` (`BSTSmartPointer<TESCameraState>`), `cameraRoot` (`NiPointer<NiNode>`), `SetState()`.
  - `RE::PlayerCamera`: `cameraStates[]`, `PushCameraState(CameraState)`, `IsInFirstPerson()`, `QCameraEquals()`, per-state `yaw` field; `CameraStates::CameraState` enum incl. third/first person and the free-camera state.
  - `RE::FreeCameraState` (`RE/F/FreeCameraState.h`): `translation` (NiPoint3, 0x30), `rotation` (BSTPoint2<float> yaw/pitch, 0x3C), `GetRotation/GetTranslation` overrides, `Update()`. The engine's own free camera (console `tfc`) already implements fixed-position rotation — the natural Phase 2 vehicle: push `kFreeCameraState` for the panorama duration, preserve/restore the previous state. **Not yet verified:** whether free-camera rotation keeps the optical center fully fixed (its pivot is the camera node origin, so it should — Phase 1/2 must verify by measurement) and how the FOV request propagates to it.
  - `RE::NiCamera` (`RE/N/NiCamera.h`): `worldToCam[4][4]` (row-major world→view), `viewFrustum`, `world.translate`. **This is the projection ground truth** for Phase 1 calibration: derive effective HFOV/VFOV and intrinsics from the live `worldToCam` + the projection (NiCamera `GetRuntimeData` in the pinned tree exposes world/rotate; full proj matrix must be confirmed in Phase 1 against the running engine — the header alone does not expose a `proj` matrix field; the near/far frustum is available).
- **Player-model hiding (§12.5):** no existing mechanism in the repository. Candidate verified-in-headers paths for Phase 2: first-person geometry lives under the actor's 1st-person Node; hiding can be done via `NiAVObject::SetAppCulled(false)`-style node culling (CommonLib `NiAVObject` exposes `SetAppCulled`) on the player root / first-person node during acquisition, restored afterwards. **Not experimentally verified — flagged as a Phase 2 proof item.** If unproven, the nadir is treated as uncovered per spec §12.5 fallback.

## 6. Encoders

`StillEncoder` (PNG, JPEG, BMP, TIFF via WIC; DDS via DirectXTex), `ApngEncoder`, `GifEncoder`; `IEncoder` interface; `CaptureExif` struct for EXIF. Panorama reuses `StillEncoder` with existing `ImageFormat` string parsing (`ParseImageFormat`) — spec §8.1's `imageType` string maps directly. TIFF 16-bit capability should be confirmed in Phase 5 when precision decisions land. Existing encoders handle the spec §22 priority list; animated formats are already explicitly separable and will be rejected for panoramas at validation.

## 7. Papyrus Registration (spec §21 baseline) — verified

- `Bindings.cpp` registers Global Native functions on `Printscreen_Formula_script` matching the `.psc` declarations exactly; the spec's described protocol is confirmed accurate: **String start result** (`"Started:<seq>"`), completion via `QueueModEvent("PrintScreenComplete", …)` with `numArg = sequence*10 + status` (0/1/2) and JSON in `strArg`, `ClassifyWorkerResult()` mapping `CALLBACK_*` strings. `TakePanorama` will follow this pattern with event `PrintScreenPanoramaComplete`; `ClassifyWorkerResult` needs an extension for warning-class statuses (spec §21.2).
- `Printscreen_MainQuest_script.psc` uses the property + `Validate_*` + `Has*Value` JSON persistence pattern the spec §21.3 describes. New panorama properties slot into that pattern. (Exact JSON-validation internals live in the Papyrus script and `Printscreen_JSON_script.psc`; adding keys there is Phase 8 work.)
- Sequence counter `g_captureSequence` is shared; panorama can reuse it or keep its own — recommend its own counter with the same packing to avoid sequence collision semantics between TakePhoto and TakePanorama completions (both pack into numArg of *different* events, so sharing is safe; own counter keeps logs unambiguous. Phase 8 decision, no code impact now.)

## 8. Logging

`logger.h` wraps spdlog with fmt-style `logger::info/warn/error/...`; log setup after `Config::Initialize()`; INI-driven level, console/file output. Panorama logging integrates directly; the `[EdgeFill]` prefix convention from PhotoFileMergeV2 will be forwarded here (§14.2.4). INI settings live in `Config::Settings` — the established place for advanced edge-fill tuning (spec §21.1's INI option), e.g. an `EdgeFill` section at Phase 5.1.

## 9. Menu/Capture Interaction (spec §20 interaction rules)

`CaptureSession` currently: second `Start()` while running → `BusyCancelled` (cancels previous). The spec requires that while a panorama owns the camera/UI, `TakePhoto` be **rejected busy**, not allowed to cancel the panorama, and vice versa. Implementation plan (Phase 8, noted now): an explicit cross-subsystem busy flag consulted by both `TakePhoto` and `TakePanorama` entry points before either calls `Start()`; the panorama controller must not silently cancel an active still/video capture either. Logged interactions per spec.

## 10. OpenCV Integration Plan (spec §2.2) — audit findings

- **Triplet:** `x64-windows-static-md` confirmed (§1). vcpkg `opencv4` default features must be trimmed to `core`, `imgproc`, `photo` only — in vcpkg.json this means adding `opencv4` with `"features": []` plus disabling default features (`"default-features": false` plus the three modules as features; exact feature names to be confirmed against the vcpkg registry at Phase 5.1 add time — vcpkg's opencv4 uses granular `core/imgproc/photo` feature names; contrib/highgui/videoio/dnn/CUDA/OpenCL stay off).
- **Linkage:** static-MD matches the project CRT (`MultiThreadedDLL`) and CommonLib's expectations; **no extra DLLs in `Data\SKSE\Plugins`** — satisfies the deployment constraint automatically.
- **Source scope confirmed:** PhotoFileMergeV2 `EdgeFillParams.h` is OpenCV-free (plain struct, no cv includes) → it can be mirrored into `PanoramaRequest` (spec §8.1) without dragging OpenCV into panorama public headers. `EdgeFillProcessor.h` includes `opencv2/core.hpp` — confined to `src/Panorama/EdgeFill/`.
- **Expected size impact:** static OpenCV core+imgproc+photo (no contrib/HighGUI) typically adds **≈ 15–25 MB** to the DLL (Release, /MT-style static). This is a significant but acceptable growth for an optional Phase 5.1 feature; exact delta reported in `Panorama_EdgeFill_Port_Report.md` per spec.
- **Conflict risk:** no known symbol/CRT conflicts with CommonLibSSE-NG, DirectXTex, DirectXTK (different namespaces; static CRT-MD consistent). OpenCV's parallel backends should be disabled or pinned to a plain thread pool; `cv::setNumThreads` call is already mandated by §2.2/§14.2.4. One caution: OpenCV static libs are large but self-contained; the existing explicit-SDK-lib link style in `src/CMakeLists.txt` is compatible with vcpkg imported targets.
- **Conclusion:** dependency addition is feasible within the §2.2 constraints. Gate: Phase 5.1, after CPU stitching passes acceptance. PhotoFileMergeV2's own vcpkg uses opencv4 with contrib+opencl — not relevant to what we copy; we port only the 5 edge-fill files.

## 11. PhotoFileMergeV2 Edge-Fill Sources to Port (Phase 5.1)

Verified present in `C:\CodePackages\PhotoFileMergeV2\src\rendering\`:

| File | Size | Notes |
|---|---:|---|
| `EdgeFillParams.h` | 3.8 KB | OpenCV-free; matches spec §8.1 defaults (PATCHMATCH, `adaptiveSmallGapCrop=true`, `bleedMarginPx=128`, `pmSearchRadius=384`, `pmThinGapMaxHeight=64`, V20/V21 semantics present) |
| `EdgeFillProcessor.h/.cpp` | 6.5 / 63.3 KB | `setAlphaMask`, FillResult{success, filled, fillRatio, message, masks, crop rects}, tiled PatchMatch, progress callback |
| `PatchMatchInpainter.h/.cpp` | 6.0 / 25.9 KB | |

**Port source commit:** `49cda772ad14a1320146c8f2478e1a45d32256a3` (2026-11-23, "UI review round 2: splitters, action bar, label-only tabs, file filter"). These rendering files are dated 2026-11-20/22, i.e. unchanged by that commit; the header provenance comment required by spec §7 will record this commit hash at port time, re-verified against any later PFMV2 commit before the actual copy.

## 12. Overlays Outside showMenus (spec §12.4.5)

Desktop Duplication captures the final composited desktop, so overlays outside Skyrim's Scaleform layer are in frame: ENB/ReShade in-engine effects and editor overlays, Community Shaders menu/overlays, Steam, Discord, GeForce/Radeon overlays, MSI Afterburner-type OSDs, ImGui-based mod overlays, and the Skyrim console (its render is a game-space overlay but the Console menu is in `kIgnoredMenus` — the console *text* is drawn by the engine outside showMenus suppression, so console must simply be closed; it is listed in ignored menus for cancel purposes only).
**In-process overlay APIs available for optional suppression (all require explicit approval per §12.4.5, none used in initial implementation):** none verified in this repository's dependencies (ENB/CS/Steam/Discord expose no in-process visibility API we can call from an SKSE plugin without their SDKs). The mitigation is documentation + the future render-target backend. ENB's `ENBGUI` and Community Shaders' ImGui windows are toggleable by the *user*; the user-facing docs must instruct users to disable overlays before panoramas.

## 13. Repository Conventions Affecting the Panorama Module

- `src/CMakeLists.txt` uses `file(GLOB_RECURSE)` for sources — new `src/Panorama/**` files compile automatically; no CMake edits needed beyond (Phase 5.1) the OpenCV find_package/link block. `.hlsl` files are not currently built (no custom command exists); Phase 6 must add HLSL compilation (FXC/DirectXTK effect pipeline) or compile shaders to header blobs at build time.
- Exclusion filters exist for `out/` — a stale `src/out/build/x64-Debug` tree exists in the repo (only CMake probes); confirm it stays excluded (it is, via regex) and never gets picked up.
- PCH: panorama files get `PCH.h` automatically; keep OpenCV includes out of headers included by OpenCV-free translation units (spec §8.1/§14.2.6 adapter boundary).
- Tests: `tests/` is spec-proposed; the repo has no existing test harness (CommonLib tests are force-off). Phase 5 synthetic tests will need a standalone CMake target that links only the math/stitcher sources, not the SKSE plugin — the module split (math vs engine integration, spec §30 items 8–9) must make this possible.

## 14. Discrepancies Between Spec and Repository

Documented per §2.1; none silently corrected:

1. **Version skew:** `vcpkg.json` says 5.0.6; `project(VERSION)` says 5.0.7. The repo has a version-bump skill/protocol outside this audit's scope. No panorama impact; noted for the release phase (Phase 10).
2. **Spec filename/path casing:** spec writes `C:\CodePackages\PrintscreenV5\...` and the doc lives at `C:\CodePackages\Printscreenv5\# PrintscreenV5._TechnicaL_sPECIFICATION.md`. Same repo (Windows case-insensitive); scripts should use the on-disk casing for portability.
3. **NiCamera projection matrix:** the pinned CommonLib `NiCamera` header exposes `worldToCam` + frustum but no explicit projection-matrix field. Phase 1 must therefore derive effective FOV from `worldToCam`, frustum near/far, and the viewport/`PlayerCamera` FOV fields — and cross-validate against captured images before trusting the calibration (this is already the spec's stance: measure, don't assume, §10).
4. **`Get_Result` legacy:** the spec says result polling is deprecated; the repo still registers `Get_Result` (returns "Deprecated") for old scripts. Panorama adds no polling function — consistent.

## 15. Reuse Summary

| Spec component | Existing facility to reuse | New work required |
|---|---|---|
| Frame acquisition | `FrameAcquirer` (Desktop Duplication) | Group-level loop, settle/sync policy, per-frame metadata capture |
| UI suppression | `UIController`, `MenuEventSink`, AddTask pattern | `PanoramaUIGuard` RAII wrapper + verification loop (§12.4.3) |
| Cancellation | `CancellationToken` | Edge-fill cooperative checks (§14.2.4) |
| Encoding | `StillEncoder`, `ParseImageFormat`, `CaptureExif` | Alpha-channel coverage policy (§14.2.5), large-image validation |
| Papyrus protocol | String start result, `QueueModEvent`, seq packing, `ClassifyWorkerResult` | `TakePanorama` + supporting functions, warning status codes, `PrintScreenPanoramaComplete` |
| Settings | `Config::Settings` INI, Papyrus property pattern | Panorama properties/keys (§21.3), edge-fill advanced INI |
| Logging | spdlog `logger::*` | `[EdgeFill]` progress forwarding |
| Camera FOV read | `GameCamera` | Orientation write/verify, state save/restore, free-camera mode (Phase 1–2, new) |
| Threading | worker-thread pattern, task interface | PanoramaController state machine (§20) |
| Edge fill | PhotoFileMergeV2 sources at commit `49cda772` | Port + §14.2.4 adaptations + OpenCV dep (Phase 5.1) |
| GPU context | `FrameAcquirer::GetDevice()` (own device) | Compute-shader stitcher (Phase 6) |

## 16. Open Technical Questions (carried to Phases 1–2)

1. Does `FreeCameraState` rotation pivot exactly on the camera node origin (fixed optical center), and does `PlayerCamera::PushCameraState(kFreeCameraState)` behave cleanly when pushed/stacked from a plugin? Verify by measurement.
2. Exact mechanism to apply a requested FOV to the free camera and read back the effective projection (worldToCam + frustum) — Phase 1 calibration deliverable.
3. Player-model / first-person node culling mechanism — verified API exists (`NiAVObject` culling) but the specific node set for 1st-person arms vs 3rd-person body needs in-game proof (§12.5).
4. Render synchronization latency: number of AcquireNextFrame frames between a queued camera write and its appearance in a capturable frame — calibrate in Phase 1 diagnostics.
5. OpenCV4 vcpkg feature-name exactness (`core/imgproc/photo` as non-default features) — confirm at Phase 5.1 dependency-add time.

**Phase 0 verdict: repository state agrees with the specification's environment assumptions; all §12.4 UI claims verified in code; the per-frame UI-restore hazard is confirmed and must be bypassed by panorama acquisition; the edge-fill port source is identified and OpenCV addition is feasible under the §2.2 constraints. No blockers for Phase 1.**
