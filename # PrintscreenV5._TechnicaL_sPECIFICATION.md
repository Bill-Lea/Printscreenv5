# PrintscreenV5
## Panorama Capture and Stitching Subsystem
### Technical Specification and Implementation Contract

**Document version:** 1.1  
**Date:** November 25, 2026  
**Status:** Proposed implementation baseline (revised)  
**Target project:** PrintscreenV5  
**Implementation agent:** 2Bob
**Project directory:** `C:\CodePackages\PrintscreenV5`

## Revision History

| Version | Date | Summary |
|---|---|---|
| 1.0 | 2026-11-23 | Initial baseline. |
| 1.1 | 2026-11-25 | Added mandatory HUD / UI suppression for the whole panorama capture group (§4.7, §12.4). Added optional content-aware edge fill based on PhotoFileMergeV2's `EdgeFillProcessor` design, with an `EdgeFill` bool on the panorama request and Papyrus function (§4.8, §14.2). Added the OpenCV dependency authorization that edge fill needs (§2.1). Made the Papyrus interface match the verified PrintscreenV5 completion protocol: a `String` start result plus a sequence-tagged mod event, not a latent `Bool` (§21). Added player-model / first-person geometry handling (§12.5). Added an `EdgeFilling` state, new error codes, metadata, tests, acceptance criteria and roadmap entries. |

---

# 1. Executive Summary

The objective is to extend PrintscreenV5 with an integrated panorama capture and stitching subsystem capable of automatically generating high-resolution panoramic images from within Skyrim Special Edition.

The subsystem shall control the Skyrim camera, capture a mathematically planned sequence of images, and combine those images into a single geometrically correct panorama.

Unlike conventional photographic stitching applications, PrintscreenV5 shall exploit its access to the game engine's camera orientation and projection information.

The primary stitching method shall therefore be deterministic geometric reprojection rather than photographic feature matching.

The subsystem shall operate entirely within the PrintscreenV5 SKSE plugin and shall not require an external panorama stitching application.

The finished panoramas shall support conventional image viewing and immersive viewing through applications such as BackdropPanoViewer.

# 2. Development Environment

The existing PrintscreenV5 development environment shall be preserved.

| Component | Required configuration |
|---|---|
| Operating system | Windows 11 x64 |
| Skyrim runtime | 1.6.1170.0 |
| SKSE | 2.2.6 |
| CommonLibSSE-NG | v6.4.0 |
| CommonLib commit | `e7863a71523a2896c92ea9d3105c0d121dcdba0d` |
| Programming language | Existing C++20/23 configuration |
| Build system | CMake / Ninja |
| Compiler | Visual Studio 2022 |
| Graphics API | Direct3D 11 |
| Capture system | Existing PrintscreenV5 capture facilities |
| Image encoding | Existing WIC / DirectXTex facilities |
| Development GPU | AMD Radeon RX 6700 XT, 12 GB |
| System memory | 64 GB |
| Reference display | 2560 × 1440 |

## 2.1 Dependency Restrictions

The pinned CommonLibSSE-NG version shall not be changed without explicit authorization.

Existing dependencies, compiler settings, runtime compatibility, Papyrus interfaces and deployment procedures shall be preserved.

Before implementation, 2Bob shall inspect the current repository and verify that the actual configuration agrees with this specification.

Any discrepancy shall be documented rather than silently corrected.

## 2.2 Authorized Dependency Addition — OpenCV (Edge Fill Only)

The optional content-aware edge fill (§14.2) shall reuse the PhotoFileMergeV2 implementation (`EdgeFillProcessor`, `EdgeFillParams`, `PatchMatchInpainter`). That implementation depends on OpenCV (`core`, `imgproc`, and `photo` for `seamlessClone` / `inpaint`).

PrintscreenV5 does not currently depend on OpenCV (verified against `vcpkg.json` version 5.0.6). This revision therefore authorizes the following limited dependency addition, and no other:

| Item | Constraint |
|---|---|
| Package | vcpkg `opencv4` |
| Modules | `core`, `imgproc`, `photo` only. No `contrib`, `highgui`, `videoio`, `dnn`, CUDA or OpenCL features. |
| Linkage | Static linkage into the SKSE plugin DLL, using the same CRT as the existing build (`x64-windows-static-md` or the triplet the project currently uses — to be confirmed in the Phase 0 audit). No extra DLLs may be deployed into the Skyrim `Data\SKSE\Plugins` directory. |
| Scope | Edge-fill code only. OpenCV types shall not appear in public PrintscreenV5 headers, the Papyrus bindings, or the geometric stitching core. The stitcher shall pass plain image buffers to an edge-fill adapter (§14.2.6). |
| Threading | OpenCV's internal thread pool shall be limited (`cv::setNumThreads`) to the panorama worker's thread budget so it does not starve the game. |

Before adding the dependency, the Phase 0 audit shall report the expected increase in plugin DLL size and confirm there are no symbol or CRT conflicts with CommonLibSSE-NG, DirectXTex or DirectXTK.

If the audit finds the dependency unacceptable, 2Bob shall stop and report. 2Bob shall not substitute a different inpainting algorithm without approval, because §14.2 requires the PhotoFileMergeV2 approach.

# 3. Project Objectives

The subsystem shall provide:

- Automated camera-relative panorama capture.
- User-defined horizontal and vertical angular coverage.
- Configurable camera FOV.
- Configurable minimum image overlap.
- Fixed camera optical center.
- Automated game-state preservation and restoration.
- Deterministic geometric stitching.
- CPU reference implementation.
- Optional GPU-accelerated implementation.
- Configurable panorama resolution.
- Partial and full spherical panoramas.
- Cylindrical panoramas.
- Optional rectilinear panoramas.
- Mandatory suppression of the HUD and all game menus for the whole capture group.
- Optional content-aware edge fill of uncovered output regions, selected per request by a bool.
- Optional preservation of source images.
- JSON metadata describing capture and projection.
- Papyrus and eventual MCM integration.
- Progress reporting and cancellation.
- Compatibility with BackdropPanoViewer.

# 4. Mandatory Architectural Decisions

The following decisions have previously been established and shall be treated as project requirements.

## 4.1 Camera-Relative Scanning

All panorama scans shall be defined relative to the camera orientation existing when the panorama request is accepted.

The panorama shall not be aligned automatically with Skyrim world coordinates.

For example, a panorama requesting:

- Horizontal coverage: 180°
- Vertical coverage: 90°

shall nominally cover:

- Horizontal angles: −90° through +90°
- Vertical angles: −45° through +45°

relative to the initial camera coordinate system.

## 4.2 Fixed Optical Center

The camera's optical center shall remain stationary throughout the capture operation.

Camera rotation shall not introduce camera translation.

This requirement is fundamental to eliminating parallax errors.

Third-person camera orbit behavior shall not be assumed to satisfy this requirement.

## 4.3 Exact Angular Boundaries

Panorama coverage shall be defined by angular boundaries, not by the rectangular perspective projection of an individual source image.

The final panorama shall represent the requested angular domain.

The source images may extend beyond that domain to provide sufficient overlap and boundary coverage.

## 4.4 Variable Overlap

Image overlap may vary throughout the scan.

The scan planner shall enforce a configurable minimum overlap requirement.

The planner shall not assume that constant yaw and pitch increments produce constant spherical overlap.

## 4.5 Frozen Simulation

The subsystem shall attempt to freeze the relevant game simulation during image acquisition.

Simulation freezing and rendering synchronization shall be treated as separate operations.

The subsystem shall not assume that freezing simulation also freezes every shader, weather, water, particle or temporal rendering effect.

## 4.6 Separation of Capture and Processing

The panorama capture phase shall be separated from the stitching and encoding phases.

Once all required source frames have been acquired, the original game state shall be restored.

Stitching and encoding shall then continue asynchronously wherever technically practical.

## 4.7 Mandatory HUD Suppression for the Capture Group

A panorama is a group of source images that are reprojected into one image. Any screen-space element (HUD, compass, crosshair, subtitles, notifications, quest messages, menus) stays fixed on screen while the camera rotates. If it were captured, it would land at a different angular position in every source frame and appear many times in the stitched panorama.

Therefore:

- The HUD and all menus shall be hidden for the entire acquisition of the group, from before the first source frame until after the last one.
- UI suppression is not optional for panoramas. The existing `Menu` property / `autoUI` flag used by `TakePhoto` shall not apply to `TakePanorama`, and there is no request field that can turn suppression off.
- The UI shall be hidden once for the group and restored once after acquisition. It shall not be restored or toggled between frames.
- Detailed requirements are in §12.4.

## 4.8 Optional Content-Aware Edge Fill

Some pixels inside the requested angular domain may have no valid source contribution. Typical causes are camera pitch limits near the poles, frames rejected by validation, a nadir masked to remove the player model (§12.5), or rectilinear corners.

The subsystem shall provide optional content-aware fill of those pixels:

- It is controlled by a single bool, `EdgeFill`, on the panorama creation function (`TakePanorama`) and on `PanoramaRequest`.
- The default shall be `false`, matching the PhotoFileMergeV2 rule that the user must explicitly enable it.
- The algorithm, gap-mask source, processing order and result reporting shall follow PhotoFileMergeV2's edge-fill design (§14.2).
- Edge fill shall never be used to conceal a capture, synchronization or calibration failure. Geometric coverage shall be validated and reported before any fill is applied (§14.2.5).

# 5. Supported Panorama Types

| Projection | Identifier | Horizontal range | Vertical range |
|---|---:|---:|---:|
| Equirectangular | 0 | Up to 360° | Up to 180° |
| Cylindrical | 1 | Up to 360° | Less than 180° |
| Rectilinear | 2 | Less than 180° | Less than 180° |

Equirectangular projection shall be the primary implementation.

Cylindrical and rectilinear projections may be implemented after the equirectangular implementation has passed its acceptance tests.

## 5.1 Standard Panorama Presets

| Preset | Horizontal | Vertical |
|---|---:|---:|
| Landscape | 120° | 60° |
| Wide landscape | 180° | 60° |
| Extended landscape | 270° | 90° |
| Surround panorama | 360° | 90° |
| Full spherical | 360° | 180° |
| Custom | User defined | User defined |

A full spherical equirectangular panorama shall have a 2:1 aspect ratio.

# 6. System Architecture

The panorama subsystem shall be implemented as a modular component of PrintscreenV5.

The proposed processing pipeline is:

```text
Papyrus / MCM
      |
      v
Panorama Request Validation
      |
      v
Panorama Controller
      |
      +--> Game State Preservation
      |
      +--> UI Suppression (HUD + menus hidden for whole group)
      |
      +--> Camera Calibration
      |
      +--> Scan Planning
      |
      +--> Camera Control
      |
      +--> Render Synchronization
      |
      +--> Frame Capture
      |
      +--> Metadata Collection
      |
      v
Game State Restoration (includes single UI restore)
      |
      v
Asynchronous Stitching
      |
      +--> Geometric Reprojection
      |
      +--> Overlap Blending
      |
      +--> Coverage Validation (pre-fill, always reported)
      |
      +--> Content-Aware Edge Fill (only if EdgeFill = true)
      |
      v
Image Encoding
      |
      v
Metadata Output
      |
      v
Completion Notification
```

# 7. Proposed Source Organization

The following organization is conceptual.

2Bob shall adapt it to the existing repository conventions rather than unnecessarily reorganizing the project.

UI suppression shall reuse the existing `src/ui/UIController` (`HideAll` / `RestoreAll`, the `showMenus` approach) and `src/ui/MenuEventSink`. It shall not introduce a second hiding mechanism.

The ported edge-fill files shall be copied from the current PhotoFileMergeV2 sources at the time of porting. Their file headers shall record the source commit, and their algorithms shall be kept unchanged apart from the panorama-specific adaptations listed in §14.2.4.

```text
PrintscreenV5/
    src/
        Panorama/
            PanoramaTypes.h

            PanoramaController.h
            PanoramaController.cpp

            PanoramaCamera.h
            PanoramaCamera.cpp

            PanoramaCalibration.h
            PanoramaCalibration.cpp

            PanoramaGameState.h
            PanoramaGameState.cpp

            PanoramaScanPlanner.h
            PanoramaScanPlanner.cpp

            PanoramaCapture.h
            PanoramaCapture.cpp

            PanoramaProjection.h
            PanoramaProjection.cpp

            PanoramaStitcher.h
            PanoramaStitcher.cpp

            PanoramaCPUStitcher.h
            PanoramaCPUStitcher.cpp

            PanoramaGPUStitcher.h
            PanoramaGPUStitcher.cpp

            PanoramaBlender.h
            PanoramaBlender.cpp

            PanoramaMetadata.h
            PanoramaMetadata.cpp

            PanoramaValidator.h
            PanoramaValidator.cpp

            PanoramaUIGuard.h          // RAII wrapper over existing UIController
            PanoramaUIGuard.cpp

            PanoramaEdgeFill.h         // Adapter: panorama buffers <-> EdgeFillProcessor
            PanoramaEdgeFill.cpp

            EdgeFill/                  // Ported from PhotoFileMergeV2 src/rendering
                EdgeFillParams.h
                EdgeFillProcessor.h
                EdgeFillProcessor.cpp
                PatchMatchInpainter.h
                PatchMatchInpainter.cpp

            Shaders/
                SphericalProjection.hlsl
                CylindricalProjection.hlsl
                PanoramaBlend.hlsl

    tests/
        Panorama/

    docs/
        Panorama/
```

# 8. Core Data Structures

The following structures establish the conceptual data contract.

Actual types shall be adapted to existing PrintscreenV5 conventions.

```cpp
enum class PanoramaProjection
{
    Equirectangular = 0,
    Cylindrical     = 1,
    Rectilinear     = 2
};

enum class PanoramaBackend
{
    Automatic = 0,
    CPU       = 1,
    GPU       = 2
};

enum class PanoramaState
{
    Idle,
    Validating,
    Preparing,
    Calibrating,
    Planning,
    Capturing,
    Restoring,
    Stitching,
    Blending,
    EdgeFilling,    // Entered only when request.edgeFill == true
    Encoding,
    Completed,
    Cancelled,
    Failed
};
```

## 8.1 Panorama Request

```cpp
struct PanoramaRequest
{
    std::filesystem::path basePath;

    double horizontalCoverage = 180.0;
    double verticalCoverage   = 90.0;

    double cameraFOV          = 75.0;
    double minimumOverlap     = 0.30;

    uint32_t outputWidth      = 8192;
    uint32_t outputHeight     = 0;

    PanoramaProjection projection =
        PanoramaProjection::Equirectangular;

    PanoramaBackend backend =
        PanoramaBackend::Automatic;

    // Output image type, using the existing PrintscreenV5 string
    // identifiers passed to TakePhoto (e.g. "png", "jpg", "tif").
    std::string imageType     = "png";
    float jpgQuality          = 0.95f;   // Existing TakePhoto convention

    bool keepSourceImages     = false;
    bool writeMetadata        = true;
    bool freezeSimulation     = true;

    // Content-aware edge fill of uncovered output pixels (§14.2).
    // Default false: the user must explicitly enable it, as in
    // PhotoFileMergeV2 (EdgeFillParams::enabled = false).
    bool edgeFill             = false;

    // Advanced edge-fill tuning. Defaults are the PhotoFileMergeV2
    // EdgeFillParams defaults, with the panorama overrides in §14.2.4.
    // edgeFillParams.enabled is always overwritten from edgeFill above,
    // so there is a single source of truth.
    EdgeFillParams edgeFillParams {};

    // Hiding the player model / first-person geometry (§12.5).
    bool hidePlayerModel      = true;

    uint32_t settleFrames     = 3;

    // NOTE: there is intentionally no hideUI field. HUD and menu
    // suppression is mandatory for every panorama (§4.7, §12.4)
    // and cannot be disabled per request.
};
```

An output height of zero shall indicate automatic calculation.

`PanoramaRequest` shall not depend on OpenCV headers. If the ported `EdgeFillParams.h` cannot stay OpenCV-free (it is OpenCV-free today), a mirror struct shall be defined in `PanoramaTypes.h` and converted inside the edge-fill adapter.

The requested camera FOV shall be explicitly distinguished from the effective horizontal and vertical FOV measured from the actual projection.

## 8.2 Source Frame Metadata

Each captured image shall have associated metadata containing:

- Frame identifier.
- Capture timestamp.
- Image width and height.
- Camera world position.
- Camera orientation quaternion.
- Camera rotation matrix.
- View matrix.
- Projection matrix.
- Effective horizontal FOV.
- Effective vertical FOV.
- Camera intrinsic parameters.
- Near and far clipping planes, if available.
- Scan-relative orientation.
- Rendering viewport.
- Pixel format.
- Color-space information, if available.
- Capture backend.
- Temporal projection jitter, if available.
- UI suppression state when the frame was acquired (`showMenus` value read back, see §12.4.3).

The metadata shall correspond to the rendered frame actually captured.

Requested camera values alone are insufficient.

# 9. Camera Control Subsystem

## 9.1 Responsibilities

The camera subsystem shall:

1. Locate the active rendering camera.
2. Read its position and orientation.
3. Read or derive its effective projection.
4. Establish a fixed optical center.
5. Apply requested orientations.
6. Prevent unwanted camera translation.
7. Verify that the requested orientation was applied.
8. Restore the original camera state.

## 9.2 Camera Coordinate System

The implementation shall document:

- World coordinate conventions.
- Camera forward direction.
- Camera up direction.
- Camera right direction.
- Matrix storage convention.
- Matrix multiplication convention.
- Quaternion convention.
- Coordinate-system handedness.
- Positive yaw and pitch directions.

Internal angular calculations should use radians.

External user-facing interfaces shall use degrees.

The implementation shall not assume that Skyrim, CommonLibSSE-NG, DirectXMath and HLSL use interchangeable coordinate conventions.

## 9.3 Orientation Representation

Quaternions or orthonormal rotation matrices shall be used for internal camera orientation.

Euler angles may be used for user-facing configuration and scan planning.

Full spherical scanning shall not depend exclusively on Euler rotations because of singularities near the poles.

## 9.4 Thread Safety

Camera manipulation shall occur through a verified game-thread or rendering-thread mechanism appropriate to the existing implementation.

Worker threads shall not directly manipulate Skyrim engine objects unless their thread safety has been established.

# 10. Camera Projection Calibration

Camera calibration is a mandatory prerequisite for reliable stitching.

The system shall determine the relationship between:

- Skyrim's requested camera FOV.
- Actual rendering projection.
- Captured image dimensions.
- Rendering viewport.
- Effective horizontal FOV.
- Effective vertical FOV.
- Camera intrinsic parameters.

For a centered, symmetric perspective projection:

```text
fx = W / (2 × tan(HFOV / 2))

fy = H / (2 × tan(VFOV / 2))
```

Where:

```text
W  = image width
H  = image height
fx = horizontal focal length in pixels
fy = vertical focal length in pixels
```

For a symmetric projection with square pixels:

```text
VFOV = 2 × atan(tan(HFOV / 2) / aspectRatio)
```

These equations shall not be used as substitutes for inspecting the actual projection matrix.

Where possible, the intrinsic parameters shall be derived directly from the rendering projection and viewport.

The calibration subsystem shall account for:

- Noncentral principal points.
- Projection jitter.
- Resolution scaling.
- Upscaling.
- Letterboxing.
- Viewport offsets.
- Differences between internal rendering resolution and captured resolution.

## 10.1 Calibration Deliverable

2Bob shall implement a diagnostic facility that reports:

```text
Requested Skyrim FOV
Actual horizontal FOV
Actual vertical FOV
Camera position
Camera orientation
View matrix
Projection matrix
Viewport dimensions
Captured image dimensions
Derived focal lengths
Principal point
```

The diagnostic facility shall be tested before automated panorama scanning is implemented.

# 11. Panorama Scan Planner

The scan planner shall generate a collection of camera orientations whose combined image footprints cover the requested panorama domain.

## 11.1 Planner Inputs

- Requested horizontal coverage.
- Requested vertical coverage.
- Initial camera orientation.
- Effective camera projection.
- Minimum overlap.
- Source image dimensions.
- Requested output resolution.

## 11.2 Planner Outputs

- Number of required captures.
- Camera orientation for each capture.
- Capture sequence.
- Expected spherical footprint of each image.
- Expected overlap between neighboring images.
- Estimated angular coverage.
- Estimated source-image memory requirement.

## 11.3 Preliminary Scan Calculation

A preliminary angular step may be estimated using:

```text
HorizontalStep = HFOV × (1 − MinimumOverlap)

VerticalStep = VFOV × (1 − MinimumOverlap)
```

These calculations are initial estimates only.

The final scan plan shall validate actual projected spherical footprints.

## 11.4 Coverage Validation

The scan planner shall perform geometric coverage validation before acquisition begins.

It shall verify:

- Complete coverage of the requested angular domain.
- Sufficient overlap between adjacent source images.
- Coverage of panorama corners.
- Wraparound coverage for 360° panoramas.
- Coverage near spherical poles.
- Absence of predicted holes.

Overlap shall be evaluated using a documented spherical-footprint metric rather than relying exclusively on yaw and pitch separation.

## 11.5 Full Spherical Optimization

For full spherical panoramas, the planner may reduce the number of horizontal captures at high absolute pitch angles.

Dedicated polar captures may be used.

Optimization shall not compromise coverage or minimum overlap requirements.

# 12. Image Acquisition

The acquisition subsystem shall reuse existing PrintscreenV5 capture infrastructure wherever practical.

The initial implementation may use Desktop Duplication.

The architecture shall permit a future Direct3D backbuffer or render-target capture backend.

## 12.1 Capture Sequence

Before the first planned orientation:

- Hide the HUD and menus and confirm the hide took effect (§12.4).

For each planned orientation:

1. Apply camera orientation.
2. Verify the camera position remains fixed.
3. Verify the actual camera orientation.
4. Wait for the configured rendering-settle interval.
5. Confirm that a newly rendered frame is available.
6. Confirm the UI is still suppressed (§12.4.3).
7. Acquire the image.
8. Associate the actual camera metadata with that frame.
9. Validate the image.
10. Store or queue the captured image.
11. Advance to the next orientation.

After the last planned orientation:

- Restore the camera, simulation and other game state, then restore the UI once (§12.4.4), before stitching begins.

A fixed sleep interval alone shall not be considered sufficient render synchronization.

## 12.2 Capture Synchronization

The subsystem shall investigate available frame identifiers, rendering callbacks, presentation events or equivalent mechanisms.

A Desktop Duplication frame shall not be assumed to represent the requested orientation merely because it was acquired after a camera update.

Frame synchronization shall be experimentally verified.

## 12.3 Image Consistency

The subsystem shall attempt to minimize inconsistencies caused by:

- Temporal antialiasing.
- Automatic exposure.
- Motion blur.
- Depth of field.
- Animated vegetation.
- Water animation.
- Weather.
- Particles.
- Community Shaders.
- ENB.
- Resolution scaling.

Rendering modifications shall not be disabled globally without authorization.

Unsupported or unstable rendering configurations shall be documented.

## 12.4 HUD and Menu Suppression

This section implements the requirement in §4.7.

### 12.4.1 Mechanism

- Suppression shall use the existing `UIController::HideAll()` / `UIController::RestoreAll()` (`RE::UI::ShowMenus(false)`, the same flag the `tm` console command toggles). This removes the whole Scaleform HUD and menu layer, including compass, crosshair, health/magicka/stamina bars, subtitles, notifications, quest updates and enemy health bars.
- Hide and restore shall be queued on the game thread through `SKSE::GetTaskInterface()->AddTask()`, as the existing `HideUIAsync()` / `RestoreUIAsync()` helpers in `Bindings.cpp` already do.
- `MenuEventSink::SetMenusHidden(true)` shall be set together with the hide, and `SetMenusHidden(false)` together with the restore. This keeps the existing "pausing menu opened → cancel" protection active during the panorama.
- `UIController` saves and restores the previous `showMenus` value, so a panorama started while the user already had the UI off (`tm`) shall leave it off afterwards.
- The granular Scaleform helpers (`SetHUDAlpha`, crosshair or compass visibility) shall not be used in place of `showMenus`. They hide only parts of the HUD and leave menus and notifications visible.

### 12.4.2 Group-Level Lifetime

- The hide shall be done once, after game-state preservation and before calibration frames or the first source frame are captured. Calibration frames used for stitching metadata shall also be UI-free.
- The UI shall stay hidden for every source frame in the group.
- The panorama acquisition loop shall not call the existing still-capture path (`RunStill`) or any path that fires an `AcquisitionCallback` / `onAcquired` per frame. In PrintscreenV5 that callback restores the UI as soon as a frame is acquired. Used per frame, it would show the HUD between frames and put it into later frames. Panorama acquisition shall use the frame-acquisition primitives (`FrameAcquirer`) directly, or a group-level wrapper that fires its acquisition callback once, after the last frame.
- Suppression shall be owned by a scoped guard (`PanoramaUIGuard`) held by the panorama controller. Its destructor and its explicit `Restore()` shall be idempotent, and it shall be part of the game-state restoration in §19.
- A UI hide request shall never be queued after the matching restore. The ordering rule documented in `TakePhoto` (queue the hide before starting the worker so the task queue sees [Hide, Restore] in order) shall be preserved.

### 12.4.3 Verification

- After queuing the hide, the controller shall wait until `UIController::AreHidden()` is true and `RE::UI::IsShowingMenus()` reads back `false`. It shall then wait for at least `settleFrames` newly presented frames before the first capture, so no frame rendered before the hide is captured.
- Immediately before each source-frame acquisition, the controller shall check that `IsShowingMenus()` is still `false`. If something else turned the UI back on (another mod, the console, a script):
  1. The pending frame shall be discarded.
  2. The hide shall be re-applied and re-verified (including the settle frames).
  3. The orientation shall be captured again.
  4. If the UI is turned back on more than a configurable number of times (default 2) during one group, acquisition shall fail with `UI_VISIBILITY_CHANGED`.
- Every source frame's metadata shall record the `showMenus` value read back when it was acquired.
- If the hide cannot be applied or verified within a timeout (default 2 seconds), the request shall fail with `UI_SUPPRESSION_FAILED` before any camera movement, so no game state needs restoring except what was already preserved.

### 12.4.4 Restoration

- The UI shall be restored exactly once per accepted request, in the `Restoring` state, after the camera and simulation are restored, and before stitching and encoding. This matches the existing PrintscreenV5 rule that slow encoding must not keep the HUD hidden.
- On cancellation or failure while the camera is owned, the UI shall be restored as part of the normal restoration path.
- If a pausing menu opens during acquisition, the existing `MenuEventSink` behavior (cancel the token and restore the UI) shall apply. The panorama controller shall then go through `Restoring` to put the camera and simulation back. The UI restore after that is a no-op because restoration is idempotent.
- The completion mod event (§21) shall be queued only after the UI restore has been queued, as `TakePhoto` already does.

### 12.4.5 Overlays Outside the Game UI

`showMenus` does not hide overlays drawn outside Skyrim's Scaleform UI. Examples: ENB and ReShade editor windows, Community Shaders' menu, the Steam / Discord / GPU-driver overlays, performance counters and ImGui-based mod overlays.

Desktop Duplication captures these too, and they would repeat in the panorama exactly like the HUD. The subsystem cannot control them in general. Therefore:

- The limitation shall be documented in the user-facing documentation.
- Where an in-process overlay exposes a supported visibility API, the Phase 0 audit shall list it. Using it is optional and requires approval.
- A future render-target capture backend (§12) that captures before overlay composition removes this limitation and is preferred for panoramas.

## 12.5 Player Model and First-Person Geometry

For the same reason as the HUD, anything attached to the camera repeats or smears across the panorama. This includes first-person arms, a held weapon or spell effects, and (with a fixed optical centre at the player's head) the player's own third-person body below the camera.

- If `hidePlayerModel` is true, the Phase 0 audit shall identify a verified CommonLibSSE-NG mechanism to hide the first-person and third-person player geometry during acquisition, and to restore it afterwards. Its state shall be preserved and restored with the rest of §19.
- If no safe mechanism is verified, this shall be documented. The nadir region covered by the player model shall then be treated as uncovered (excluded from the coverage mask), so it is reported, and filled only when `EdgeFill` is true.
- The free-camera / fixed-optical-centre approach chosen in Phase 2 shall be evaluated for this effect.

# 13. Geometric Stitching

## 13.1 Primary Stitching Method

The primary stitching method shall be inverse geometric reprojection.

For each destination panorama pixel:

1. Calculate its angular coordinates.
2. Convert those coordinates into a three-dimensional direction.
3. Transform that direction into the coordinate system of each relevant source camera.
4. Project the direction into the source image.
5. Determine whether the projected coordinates are valid.
6. Sample the source image.
7. Calculate the source contribution weight.
8. Blend valid contributions.
9. Write the destination pixel.

This approach avoids the holes commonly associated with naive forward pixel mapping.

## 13.2 Equirectangular Projection

For an output image of width W and height H:

```text
longitude =
    longitudeMin +
    ((x + 0.5) / W) × horizontalCoverage

latitude =
    latitudeMax -
    ((y + 0.5) / H) × verticalCoverage
```

One possible canonical coordinate convention is:

```text
direction.x = cos(latitude) × sin(longitude)

direction.y = sin(latitude)

direction.z = cos(latitude) × cos(longitude)
```

The canonical panorama coordinate system shall be explicitly transformed into the actual Skyrim camera coordinate system.

The panorama center shall correspond to the initial camera forward direction.

## 13.3 Source Camera Projection

Conceptually:

```text
cameraDirection =
    inverse(sourceCameraRotation) × worldDirection
```

For a canonical camera with positive forward Z:

```text
u = fx × cameraDirection.x /
         cameraDirection.z + cx

v = cy − fy × cameraDirection.y /
              cameraDirection.z
```

The actual implementation shall respect the verified camera conventions.

Where appropriate, the original projection matrix shall be used directly.

A source contribution shall be rejected when:

- The direction is behind the source camera.
- Projected coordinates fall outside the valid viewport.
- The projection is invalid.
- The source image is unavailable or corrupted.

## 13.4 Image Sampling

The initial implementation shall support bilinear interpolation.

Future implementations may support:

- Bicubic interpolation.
- Higher-quality reconstruction filters.
- Resolution-dependent filtering.
- GPU texture sampling.

## 13.5 Feature Matching

Photographic feature matching shall not be required for the primary stitching algorithm.

Optional image-based alignment may be investigated later as a diagnostic or residual correction mechanism.

It shall not silently alter the requested angular geometry.

# 14. Overlap Blending

The initial blending implementation shall use weighted feather blending.

Source weights may incorporate:

- Distance from source-image boundaries.
- Angle relative to the source optical axis.
- Local projection distortion.
- Validity of source pixels.

The output color shall be calculated as:

```text
OutputColor =
    Sum(SourceColor × SourceWeight) /
    Sum(SourceWeight)
```

Color blending should be performed in an appropriate linear color space rather than directly averaging gamma-encoded values.

## 14.1 Advanced Blending

Future improvements may include:

- Exposure compensation.
- Multiband blending.
- Seam optimization.
- Ghosting reduction.
- Confidence-based source selection.

These improvements shall be introduced only after geometric accuracy has been established.

Blending shall not be used to conceal significant camera calibration errors.

## 14.2 Content-Aware Edge Fill

This section implements the requirement in §4.8. It follows the PhotoFileMergeV2 edge-fill design (`src/rendering/EdgeFillParams.h`, `EdgeFillProcessor.h/.cpp`, `PatchMatchInpainter.h/.cpp`, and `StitchController::computeEdgeFill`). Where this section is silent, the PhotoFileMergeV2 behavior is the reference.

### 14.2.1 Control

- Edge fill runs only when `PanoramaRequest::edgeFill` is `true`. That value comes from the `EdgeFill` argument of `TakePanorama` (§21).
- `edgeFillParams.enabled` shall be set from `edgeFill` before processing, so the two can never disagree.
- When `edgeFill` is `false`, the `EdgeFilling` state is skipped. The panorama is encoded exactly as stitched, and metadata records `edgeFill.requested = false`, mirroring PhotoFileMergeV2 (`applied = false`, `success = true`, no processing).
- `EdgeFillParams::FillMode` shall be supported unchanged: `SEAMLESS_ONLY`, `INPAINT_ONLY`, `HYBRID` and `PATCHMATCH`. The default is `PATCHMATCH`, as in PhotoFileMergeV2. `NONE` with `edgeFill = true` shall be treated as "requested but nothing to do": an honest skip, which is logged.

### 14.2.2 Gap Mask Source — Ground-Truth Coverage Mask

PhotoFileMergeV2 feeds `EdgeFillProcessor::setAlphaMask()` with a ground-truth coverage mask (the union of every source warp mask) instead of relying on its near-black brightness heuristic. That heuristic cannot tell a real gap from legitimate dark scene content such as night sky, shadow or a dark interior.

PrintscreenV5 shall do the same, more strictly:

- The stitcher (CPU and GPU) shall produce an 8-bit coverage mask the size of the output panorama: 255 where at least one valid source contribution with positive weight was accumulated, 0 elsewhere (§15, §16.1 coverage buffers).
- Pixels deliberately excluded (for example a player-model nadir mask, §12.5) shall be 0 in the coverage mask.
- The coverage mask shall always be passed to the processor with `setAlphaMask()`. The full-image coverage mask and a `cropRect` equal to the full output rectangle shall be used, because panoramas are never cropped (§14.2.4).
- The brightness-heuristic fallback (`generateFillMaskFromContent`) shall not be used for panoramas. Skyrim scenes are often dark, and a coverage mask is always available here. If the coverage mask is missing or its size does not match the panorama, edge fill shall not run and `EDGE_FILL_FAILED` shall be reported.

### 14.2.3 Processing Order and Image Domain

- Edge fill runs after geometric stitching, blending and coverage validation, and before encoding (state `EdgeFilling`, §20).
- Like PhotoFileMergeV2 (which fills the finished, display-referred stitch), the fill shall run on the output-referred image: the blended panorama after conversion from the linear blending space to the output transfer function, at the precision handed to the encoder.
- The processor's existing handling of precision applies unchanged. It converts to the `CV_32FC3` working depth, stages through 8-bit only for the 8-bit-only OpenCV calls, and merges results back only under the fill mask, so unfilled pixels keep full precision for 16-bit TIFF output.
- If the output has an alpha channel, filled pixels shall get full opacity. Pixels that are still uncovered after the fill keep alpha 0.
- Edge fill is CPU-only, whatever the stitching backend. With the GPU backend, the panorama and coverage mask shall be read back once, after blending, for the fill.

### 14.2.4 Panorama-Specific Adaptations

The ported processor shall keep the PhotoFileMergeV2 algorithms. Only these adaptations are permitted, and each shall be marked in the code with a `// PrintscreenV5:` comment.

| Item | PhotoFileMergeV2 default | PrintscreenV5 rule | Reason |
|---|---|---|---|
| `adaptiveSmallGapCrop` | `true` | Forced `false` | Cropping would change the requested angular boundaries (§4.3) and invalidate the metadata. Small gaps shall be filled, never cropped away. |
| `bleedMarginPx` and the unconditional bleed ring | 128 px | 0 (disabled) with the feather blender in §14 | In V2 these exist because the multi-band blender pulls the edge of the coverage region toward black. The normalized feather blend (`Σ(colour·w)/Σw`) does not darken the edge. If multi-band blending (§14.1) is introduced later, the V2 defaults shall be restored for that blender. |
| 360° horizontal wrap | n/a | Required when horizontal coverage is 360° | The left and right edges of the panorama are the same meridian. Before filling, the image and coverage mask shall be padded horizontally with wrapped columns (at least `pmSearchRadius` plus `pmPatchSize` on each side). After filling, the padding is removed, so fills that cross the seam match on both sides. |
| Polar regions | n/a | Fill in equirectangular space; limitation documented | Near the poles, equirectangular space is strongly stretched horizontally, so patch-based fills of large polar holes look distorted. The first implementation shall fill in equirectangular space and log a warning when filled pixels lie above \|latitude\| ≥ 75°. Re-projecting polar caps to a tangent-plane image before filling is a permitted later improvement (Phase 7). |
| Large outputs | Tiled PatchMatch over the hole bounding box | Same, plus memory-limit checks | Above the configured memory limit (§18), the adapter shall process each connected gap region as a region of interest (its bounding box grown by `pmSearchRadius`), not the whole image. 16384- and 32768-pixel outputs shall not be copied as a whole into `CV_32FC3`. |
| Cancellation | None (worker-level only) | Cooperative cancellation | A cancellation check shall be added between phases and between PatchMatch tiles or pyramid levels, driven by the PrintscreenV5 `CancellationToken`. On cancellation, the result is `CANCELLED` and no partial fill is published. |
| Progress | `setProgressCallback` → log | Same callback → panorama status and log | The `[EdgeFill]` progress messages shall be forwarded to `GetPanoramaStatus()` and the PrintscreenV5 log. |
| Threads | OpenCV default | Limited (§2.2) | The fill must not starve the game. |

### 14.2.5 Coverage Reporting, Fill Limit and Honesty Rules

The PhotoFileMergeV2 rule applies: every outcome is reported honestly. A skipped or failed fill is never logged or stored as an applied fill.

1. Pre-fill coverage is always measured. Before any fill, the subsystem shall count uncovered pixels in the requested angular domain and record the count, the percentage and the bounding regions in the log and metadata. This happens whether or not `EdgeFill` is true.
2. Uncovered pixels are classified as either:
   - **expected**: explained by a declared exclusion, such as a camera pitch limit near a pole, a player-model nadir mask, or rectilinear corners outside the planned footprint; or
   - **unexpected**: anything else, which indicates a planning, capture or calibration problem.
   Unexpected uncovered pixels shall be logged as a warning that names the probable cause where it can be determined.
3. Fill limit. `edgeFillMaxPercent` (default 5% of output pixels, configurable) limits how much of the image may be synthesized. If the raw uncovered ratio (measured from the true coverage mask before any mask growth, as in PhotoFileMergeV2 V15) exceeds the limit, the fill shall not run. The panorama shall be written unfilled, with warning `EDGE_FILL_LIMIT_EXCEEDED`. This prevents a capture failure from being hidden under a large synthetic fill.
4. Result handling follows `StitchController::computeEdgeFill`:
   - `success && filled`: the fill was applied. Store the filled image, the fill mask and the fill ratio, and set `edgeFill.applied = true`.
   - `success && !filled`: an honest skip (nothing to fill, or mode `NONE`). Log "No edge-fill change was required" (or the processor's message), keep the image unchanged, and set `edgeFill.applied = false`.
   - `!success`: log `[EdgeFill] Failed: <message>`, keep the unfilled panorama, set `edgeFill.applied = false`, and report warning `EDGE_FILL_FAILED`. An edge-fill failure does not discard an otherwise valid panorama.
5. Uncovered pixels in the published output. If uncovered pixels remain (edge fill off, skipped, failed or over the limit):
   - Formats with alpha (PNG, TIFF, DDS) shall write them with alpha 0.
   - Formats without alpha (JPEG, BMP) shall write them black, and a warning shall be logged.
   - If the uncovered pixels are expected only, the operation completes with warning `INCOMPLETE_COVERAGE`.
   - If any uncovered pixels are unexpected and `EdgeFill` is false, the operation fails with `INCOMPLETE_COVERAGE`, consistent with §28.
6. Diagnostics. When diagnostics or `keepSourceImages` are enabled, the subsystem shall also write the unfilled panorama (the equivalent of PhotoFileMergeV2's `filledImageRaw` / pre-fill copy) and the fill mask (`EdgeFillMask.png`, 255 = synthesized) to `Diagnostics\` (§23).

### 14.2.6 Adapter Interface

The geometric stitcher shall not include OpenCV. It shall call a narrow adapter:

```cpp
struct PanoramaEdgeFillResult
{
    bool        success          = false; // no error
    bool        filled           = false; // pixels were actually modified
    uint64_t    uncoveredPixels  = 0;     // raw, before mask growth
    float       uncoveredPercent = 0.0f;
    float       fillRatio        = 0.0f;  // as reported by FillResult
    double      processingTimeMs = 0.0;
    std::string message;                  // set for errors and honest skips
};

PanoramaEdgeFillResult ApplyPanoramaEdgeFill(
    PanoramaImage&                 image,     // in/out, output-referred
    const CoverageMask&            coverage,  // 8-bit, same size as image
    const PanoramaRequest&         request,   // edgeFill, edgeFillParams, projection, coverage
    CancellationToken::Ptr         token,
    std::function<void(const std::string&)> progress);
```

`PanoramaImage` and `CoverageMask` are the stitcher's own buffer types. The adapter wraps them as `cv::Mat` headers without copying where layout allows. It applies §14.2.4 and calls `EdgeFillProcessor::setAlphaMask()`, then `process()`.

# 15. CPU Reference Implementation

A CPU-based stitching implementation shall be developed before GPU acceleration.

The CPU implementation shall:

- Serve as the reference for geometric correctness.
- Support synthetic test images.
- Operate independently of Skyrim where practical.
- Support partial and full spherical panoramas.
- Produce a coverage map and the 8-bit coverage mask used by edge fill (§14.2.2).
- Report uncovered output pixels.
- Support cancellation.
- Support tiled processing.

The CPU reference implementation shall remain available after GPU acceleration is introduced.

It shall serve as a fallback and regression-testing backend.

# 16. GPU Implementation

The preferred accelerated implementation shall use Direct3D 11 compute shaders.

The implementation shall remain compatible with AMD and NVIDIA hardware supporting the required Direct3D features.

CUDA shall not be a mandatory dependency.

## 16.1 GPU Processing

The GPU implementation may use:

- Source textures.
- Structured buffers containing camera metadata.
- Destination unordered-access resources.
- Weight accumulation buffers.
- Coverage buffers.
- Tiled dispatches.
- Texture sampling hardware.

The implementation shall avoid unnecessary CPU-to-GPU and GPU-to-CPU transfers.

## 16.2 Graphics Device Ownership

2Bob shall investigate whether panorama processing should use:

- Skyrim's existing Direct3D device.
- A separately managed Direct3D device.

The choice shall consider thread safety, immediate-context ownership, resource sharing, rendering interference and device lifetime.

The implementation shall not assume that Skyrim's immediate rendering context can safely be accessed from arbitrary worker threads.

## 16.3 GPU Fallback

If GPU initialization or processing fails, the subsystem should fall back to the CPU backend when sufficient resources are available.

The failure and fallback shall be logged.

# 17. Resolution Management

For equirectangular output with equal angular sampling:

```text
OutputHeight =
    round(OutputWidth ×
          VerticalCoverage /
          HorizontalCoverage)
```

Example output configurations:

| Angular coverage | Width | Height |
|---|---:|---:|
| 180° × 90° | 8192 | 4096 |
| 360° × 90° | 8192 | 2048 |
| 360° × 180° | 8192 | 4096 |
| 360° × 180° | 16384 | 8192 |
| 360° × 180° | 32768 | 16384 |

Output resolution shall be distinguished from effective source-image resolution.

Increasing output dimensions alone does not increase captured detail.

The subsystem should report estimated angular sampling density and warn when requested output resolution substantially exceeds the available source resolution.

## 17.1 Resolution Presets

Proposed width presets:

- 2048 pixels.
- 4096 pixels.
- 8192 pixels.
- 16384 pixels.
- 32768 pixels.
- Custom resolution.

Very large resolutions shall require resource validation.

Direct3D texture dimension limits shall be respected.

A 32768-pixel-wide output shall require tiled processing or another suitable representation rather than assuming it can be allocated as one Direct3D 11 texture.

# 18. Memory Management

The subsystem shall estimate memory requirements before capture begins.

Uncompressed 32-bit RGBA output requires approximately:

| Output resolution | Image memory |
|---|---:|
| 4096 × 2048 | 32 MiB |
| 8192 × 4096 | 128 MiB |
| 16384 × 8192 | 512 MiB |
| 32768 × 16384 | 2 GiB |

These figures exclude source images, blending accumulators, temporary buffers and encoder allocations.

Edge fill adds the coverage mask (1 byte per pixel), the fill mask (1 byte per pixel) and a `CV_32FC3` working copy (12 bytes per pixel) of each region being filled. For an 8192 × 4096 output, a whole-image working copy is about 384 MiB. The memory estimate shall include edge fill when `EdgeFill` is true, and the region-of-interest processing in §14.2.4 shall be used whenever the whole-image figure would exceed the memory limit.

The subsystem shall support:

- Configurable memory limits.
- Tiled processing.
- Resource reuse.
- Incremental source-image loading.
- Optional temporary disk storage.
- Checked allocation arithmetic.
- Graceful allocation failure handling.

The subsystem shall not assume that all installed GPU memory is available while Skyrim is running.

# 19. Game-State Management

Before capture begins, the subsystem shall preserve every game state that it intends to modify.

Potential state includes:

- Camera position.
- Camera orientation.
- Camera mode.
- Camera FOV.
- UI visibility (`showMenus`, via `UIController`; §12.4).
- `MenuEventSink` hidden-menus flag.
- Player model / first-person geometry visibility (§12.5).
- Simulation pause state.
- Player input state.
- Camera-control state.
- Relevant rendering settings.

The original state shall be restored following:

- Successful acquisition.
- Cancellation.
- Capture failure.
- Camera-control failure.
- Invalid rendering state.
- Recoverable exceptions.

Restoration shall be idempotent.

A scoped state-management mechanism should be used wherever appropriate.

Restoration shall occur on the correct engine thread.

Restoration order shall be: camera transform and mode, FOV, player-model visibility, simulation state, input state, then UI visibility last. Restoring the UI last means the HUD never reappears while the camera is still in a scan orientation.

The implementation shall not claim that restoration is guaranteed following a process crash or unrecoverable engine failure.

# 20. State Machine

The panorama controller shall implement an explicit state machine.

```text
Idle
  |
Validating
  |
Preparing
  |
Calibrating
  |
Planning
  |
Capturing
  |
Restoring
  |
Stitching
  |
Blending
  |
EdgeFilling   (only when EdgeFill = true; otherwise skipped)
  |
Encoding
  |
Completed
```

UI suppression begins in `Preparing` and ends in `Restoring`. No state after `Restoring` may change UI visibility.

Failure or cancellation during camera ownership shall transition through the restoration process.

Failure or cancellation during background processing shall release resources without unnecessarily modifying the restored game state.

Only one operation that owns or modifies the game camera shall be permitted at a time.

Interactions with existing PrintscreenV5 capture operations shall be explicitly controlled. While a panorama owns the camera or the UI, `TakePhoto` requests shall be rejected with a busy result rather than allowed to toggle the UI. The existing `CaptureSession` "busy → cancel previous" behavior shall not cancel a panorama silently. Any interaction shall be logged.

# 21. Papyrus Interface

The interface shall follow the verified PrintscreenV5 conventions found in `src/papyrus/Bindings.cpp` and `Printscreen_formula_script.psc`:

- Native functions are `Global Native` on `Printscreen_Formula_script`.
- A capture call returns a `String` start result immediately and does not block the Papyrus VM. PrintscreenV5 does not use latent native functions for capture; v1.0 of this specification assumed it did, and that assumption is withdrawn.
- Completion is reported by a mod event sent through `QueueModEvent()`. The event packs a per-request sequence number and a status code (`numArg = sequence * 10 + status`) and carries a JSON payload in `strArg`, so the script can tell this request's completion apart from a late one.
- Image types use the existing string identifiers (`imageType`, `jpgQuality`), not integer codes.
- All user-adjustable values are stored as properties on `Printscreen_MainQuest_script`, persisted through the existing JSON settings, and passed to C++ only through the native call.

## 21.1 Native Declarations

```papyrus
; Starts a panorama. Returns a start-result string (accepted, with the
; sequence number, or a rejection reason). The finished result arrives
; in the PrintScreenPanoramaComplete mod event.
String Function TakePanorama( \
    String BasePath, \
    String ImageType = "png", \
    Float JpgQuality = 0.95, \
    Float HorizontalCoverage = 180.0, \
    Float VerticalCoverage = 90.0, \
    Float CameraFOV = 75.0, \
    Float MinimumOverlap = 30.0, \
    Int Projection = 0, \
    Int OutputWidth = 8192, \
    Bool KeepSourceImages = False, \
    Bool EdgeFill = False \
) Global Native
```

There is no `Menu` / UI argument: HUD and menu suppression is always on for panoramas (§4.7).

`EdgeFill` is the content-aware edge-fill switch (§4.8, §14.2). It defaults to `False`. Advanced `EdgeFillParams` values (mode, PatchMatch settings, `edgeFillMaxPercent`) are not exposed to Papyrus in the first implementation. They come from the PhotoFileMergeV2 defaults plus the §14.2.4 overrides, and may be read from the existing INI configuration (`IniConfiguration.md`) if the audit confirms that is the established place for advanced settings.

Supporting functions:

```papyrus
Float  Function GetPanoramaProgress() Global Native        ; 0.0 – 1.0
String Function GetPanoramaStatus() Global Native          ; current state / progress text
Int    Function GetPanoramaImageCount() Global Native      ; planned source frames
Int    Function GetPanoramaCapturedCount() Global Native   ; frames acquired so far
Bool   Function IsPanoramaBusy() Global Native
Function CancelPanorama() Global Native
```

v1.0's `GetPanoramaResult()` is removed. Result polling is deprecated in PrintscreenV5 (`Get_Result`); the result is delivered only by the completion event. Progress and status queries are read-only, informational and safe to poll.

## 21.2 Completion Event

- Event name: `PrintScreenPanoramaComplete`. It is separate from `PrintScreenComplete`, so existing `TakePhoto` handlers are not affected. It uses the same `numArg` packing and status-code classification (`ClassifyWorkerResult` or an extension of it).
- The status codes shall distinguish success, success with warnings (for example `INCOMPLETE_COVERAGE` with only expected holes, `EDGE_FILL_FAILED`, `EDGE_FILL_LIMIT_EXCEEDED`), cancelled and failed.
- The JSON payload shall include at least: the output image path, the metadata path, the error or warning codes, the uncovered-pixel percentage, and whether edge fill was requested and applied.
- The event shall be queued after the UI restore has been queued (§12.4.4), and exactly once per accepted request.

## 21.3 Main Quest Script Properties

New properties on `Printscreen_MainQuest_script`, persisted with the existing JSON validation pattern (`Has*Value` checks and a `Validate_*` function per property):

```papyrus
Float Property PanoramaHorizontal   = 180.0 Auto
Float Property PanoramaVertical     = 90.0  Auto
Float Property PanoramaFOV          = 75.0  Auto
Float Property PanoramaOverlap      = 30.0  Auto
Int   Property PanoramaProjection   = 0     Auto
Int   Property PanoramaOutputWidth  = 8192  Auto
Bool  Property PanoramaKeepSources  = False Auto
Bool  Property PanoramaEdgeFill     = False Auto
Int   Property Key_TakePanorama     = -1    Auto   ; unbound by default
```

Bools are persisted as ints, following the existing `Menu` property. Adding properties shall not trigger the "missing key → reset all settings" path for existing users. Missing panorama keys shall take their defaults individually.

## 21.4 Interface Requirements

- `TakePanorama` shall return immediately and never block the Papyrus VM on capture, stitching, edge fill or encoding.
- A completion event shall indicate success only once the finished panorama has been written and validated.
- Progress shall stay available throughout background processing, including `EdgeFilling`.
- Cancellation shall be cooperative and shall work in every state, including edge fill.
- Minimum overlap is a percentage in Papyrus and is normalized internally.
- Image type identifiers shall keep the existing PrintscreenV5 conventions. Unsupported formats, including animated formats, shall be rejected explicitly in the start result.
- Every accepted request shall produce exactly one completion event.

# 22. Output Formats

Initial panorama output formats shall include:

| Format | Priority |
|---|---|
| PNG | Mandatory |
| JPEG | Mandatory |
| TIFF | Recommended |
| BMP | Optional |
| DDS | Optional |

Animated image formats are outside the initial panorama implementation scope.

Existing image encoders shall be reused where compatible with the requested output dimensions.

Formats with an alpha channel shall carry coverage (alpha 0 for uncovered pixels) as described in §14.2.5. JPEG and BMP output of a panorama with uncovered pixels shall log a warning that coverage information is lost.

# 23. Output Directory Structure

The subsystem should support the following organization:

```text
C:\Pictures\Panorama001\
    Panorama001.png
    Panorama001.json

    Source\
        Frame0001.png
        Frame0001.json

        Frame0002.png
        Frame0002.json

    Diagnostics\
        ScanPlan.json
        CoverageMap.png
        EdgeFillMask.png        (only if edge fill applied)
        Panorama_unfilled.png   (only if edge fill applied)
        Panorama.log
```

Source and diagnostic files shall be optional.

Temporary files shall be cleaned up following completion or cancellation unless retention has been requested.

Existing files shall not be silently overwritten.

The final output should be published only after successful encoding and validation.

# 24. JSON Metadata

A versioned JSON metadata schema shall be implemented.

Illustrative panorama metadata:

```json
{
  "schemaVersion": "1.0",
  "generator": "PrintscreenV5",
  "panorama": {
    "projection": "equirectangular",
    "width": 8192,
    "height": 4096,
    "horizontalCoverageDegrees": 360.0,
    "verticalCoverageDegrees": 180.0,
    "longitudeMinDegrees": -180.0,
    "longitudeMaxDegrees": 180.0,
    "latitudeMinDegrees": -90.0,
    "latitudeMaxDegrees": 90.0
  },
  "capture": {
    "sourceWidth": 2560,
    "sourceHeight": 1440,
    "requestedCameraFOV": 75.0,
    "minimumOverlap": 0.30,
    "simulationFrozen": true,
    "fixedOpticalCenter": true
  },
  "orientation": {
    "reference": "initialCamera",
    "quaternionOrder": "xyzw",
    "initialCameraQuaternion": [
      0.0,
      0.0,
      0.0,
      1.0
    ]
  },
  "ui": {
    "hudSuppressed": true,
    "mechanism": "showMenus",
    "reapplyCount": 0,
    "allFramesVerifiedHidden": true
  },
  "processing": {
    "backend": "CPU",
    "blending": "feather",
    "uncoveredPixelCount": 0,
    "uncoveredPercent": 0.0,
    "uncoveredExpectedPixelCount": 0,
    "uncoveredUnexpectedPixelCount": 0
  },
  "edgeFill": {
    "requested": false,
    "applied": false,
    "success": true,
    "mode": "PATCHMATCH",
    "fillRatioPercent": 0.0,
    "maxPercent": 5.0,
    "message": "",
    "processingTimeMs": 0.0
  },
  "warnings": []
}
```

Values shown are illustrative and shall not be substituted for measured values.

The production schema shall also include actual source-image counts, coordinate conventions, camera position, effective FOV, processing durations and relevant validation results.

When edge fill is applied, the metadata shall clearly state that part of the image is synthesized, so downstream tools and viewers can tell real captured pixels from filled ones.

Compatibility with BackdropPanoViewer shall be investigated before the metadata schema is finalized.

# 25. Error Handling

The subsystem shall distinguish at least the following error conditions:

```text
INVALID_REQUEST
INVALID_OUTPUT_PATH
UNSUPPORTED_PROJECTION
UNSUPPORTED_IMAGE_FORMAT
CAMERA_UNAVAILABLE
CAMERA_CONTROL_FAILED
CAMERA_POSITION_CHANGED
PROJECTION_UNAVAILABLE
CALIBRATION_FAILED
SCAN_COVERAGE_FAILED
FRAME_TIMEOUT
FRAME_SYNCHRONIZATION_FAILED
CAPTURE_FAILED
INSUFFICIENT_MEMORY
GPU_INITIALIZATION_FAILED
GPU_PROCESSING_FAILED
STITCHING_FAILED
INCOMPLETE_COVERAGE
ENCODING_FAILED
RESTORATION_FAILED
UI_SUPPRESSION_FAILED
UI_VISIBILITY_CHANGED
EDGE_FILL_FAILED            (warning: panorama written unfilled)
EDGE_FILL_LIMIT_EXCEEDED    (warning: panorama written unfilled)
CANCELLED
```

`INCOMPLETE_COVERAGE` is a warning when only expected uncovered pixels remain. It is an error when unexpected uncovered pixels remain and edge fill was not applied (§14.2.5).

Errors shall be logged with sufficient context for diagnosis.

An unsuccessful operation shall not report a completed panorama.

# 26. Logging and Diagnostics

The subsystem shall integrate with the existing PrintscreenV5 logging architecture.

Log entries should include:

- Panorama operation identifier.
- Requested parameters.
- Measured camera parameters.
- Scan-plan statistics.
- Source-frame acquisition results.
- Camera-position deviations.
- Frame synchronization results.
- Memory estimates.
- Selected processing backend.
- Stitching duration.
- Coverage statistics (pre-fill, expected vs unexpected).
- UI hide / restore events, verification results and any re-applications.
- Edge-fill request, mode, mask source, raw uncovered pixels, fill ratio, duration and outcome (applied / skipped / failed / over limit), using the PhotoFileMergeV2 `[EdgeFill]` message prefix.
- Encoding duration.
- Restoration results.
- Errors and warnings.

Verbose diagnostic logging shall be configurable.

Per-pixel logging shall not be enabled during normal operation.

# 27. Testing Strategy

## 27.1 Synthetic Geometry Tests

Synthetic images shall be generated from a known spherical environment.

The CPU stitcher shall reconstruct that environment using known camera orientations and projection matrices.

These tests shall not require Skyrim to be running.

Test cases shall include:

- Single-image reprojection.
- Two-image horizontal stitching.
- Two-image vertical stitching.
- Combined yaw and pitch.
- Partial spherical coverage.
- Full spherical coverage.
- Pole coverage.
- 360° wraparound.
- Nonzero initial camera roll.
- Noncentral principal point.
- Missing source image.
- Invalid projection.
- Edge fill on a synthetic panorama with known holes: border hole, polar cap, interior hole from a dropped frame, and a hole crossing the 360° seam. Check that only coverage-mask holes are modified, that unfilled pixels are bit-identical to the input, and that the seam is continuous.
- Edge fill on a dark synthetic scene with full coverage. Nothing may be filled; this is the check that the brightness heuristic is not in use.
- Edge fill over the `edgeFillMaxPercent` limit. The fill must not run, and the warning must be reported.
- `EdgeFill = false` with holes. The output must be unchanged, with alpha 0 at the holes.

## 27.2 Skyrim Integration Tests

In-game testing shall include:

- Interior environment.
- Exterior environment.
- Mountain landscape.
- Featureless sky.
- Nearby static objects.
- Distant terrain.
- Water.
- Vegetation.
- Community Shaders configurations.
- Different camera FOV values.
- Different display resolutions.
- Cancellation during capture.
- Cancellation during stitching.
- Simulated capture failure.
- HUD fully visible before the request (compass, crosshair, active quest message, subtitles). No UI element may appear in any source frame or in the panorama.
- UI already hidden with `tm` before the request. It must still be hidden afterwards.
- UI re-enabled by the console during acquisition. The frame must be re-captured, or the request must fail with `UI_VISIBILITY_CHANGED`.
- A pausing menu opened during acquisition. The request is cancelled, and the camera, simulation and UI are all restored.
- A non-pausing popup (for example QuickLoot) during acquisition. The capture continues, and the popup does not appear in any frame.
- First-person and third-person modes, checking §12.5 player-model handling.
- Edge fill on an in-game full spherical panorama with a pitch-limited or masked nadir.

## 27.3 Regression Tests

Existing PrintscreenV5 functionality shall be tested after panorama integration.

Existing screenshot, animated capture, image encoding and Papyrus functionality shall remain operational.

The `TakePhoto` `Menu` / `autoUI` behavior shall be unchanged. Existing users' JSON settings shall load without being reset after the new properties are added.

# 28. Acceptance Criteria

The following are proposed initial engineering targets. Calibration testing may justify documented adjustments.

| Requirement | Acceptance target |
|---|---|
| Synthetic geometric reprojection | RMS error ≤ 0.5 source pixel |
| Requested angular coverage | Correct output angular mapping |
| Coverage validation | Zero unexpected uncovered pixels in a completed output without edge fill; every uncovered pixel reported before any fill |
| HUD suppression | Zero UI pixels in any source frame or in the panorama; UI restored to its pre-request state on every exit path |
| Edge fill off | Output identical to the stitched result |
| Edge fill on | Only coverage-mask holes modified; unfilled pixels unchanged; continuous across the 360° seam; outcome honestly reported |
| Fixed camera position | Initial target deviation ≤ 0.01 Skyrim world unit |
| Camera orientation | Initial target error ≤ 0.05° |
| Full spherical output | Correct 2:1 aspect ratio |
| Horizontal wraparound | No missing seam coverage |
| Polar coverage | No uncovered polar regions |
| CPU/GPU consistency | Within documented numerical tolerance |
| Cancellation | Resources released and recoverable game state restored |
| Existing capture functions | No regressions |
| Papyrus completion | Exactly one `PrintScreenPanoramaComplete` event per accepted request |
| Output metadata | Consistent with actual capture and output |

Geometric correctness shall be measured separately from visual inconsistencies caused by dynamic rendering effects.

# 29. Implementation Roadmap

## Phase 0 — Repository Audit

Inspect the existing PrintscreenV5 implementation.

Identify:

- Capture architecture.
- Camera access facilities.
- Rendering synchronization mechanisms.
- Threading model.
- Image buffer ownership.
- Existing encoders.
- Papyrus registration.
- Latent-function implementation.
- Logging architecture.
- Dependency configuration.
- `UIController` / `MenuEventSink` behavior and the per-frame `onAcquired` UI-restore path (§12.4.2).
- A CommonLibSSE-NG mechanism for hiding the player model (§12.5).
- Out-of-process and in-process overlays that `showMenus` does not hide (§12.4.5).
- The OpenCV integration plan: triplet, static linkage, DLL size impact and conflict check (§2.2).
- The PhotoFileMergeV2 edge-fill sources and commit to be ported.

Deliverable:

```text
Panorama_Repository_Audit.md
```

No substantial implementation changes shall occur during this phase.

## Phase 1 — Camera Calibration

Implement camera inspection and projection diagnostics.

Demonstrate the relationship between requested FOV and actual captured projection.

Deliverables:

```text
PanoramaCalibration.h
PanoramaCalibration.cpp
Panorama_Calibration_Report.md
```

## Phase 2 — Camera Control

Implement fixed-position camera rotation, state preservation and restoration.

Implement `PanoramaUIGuard` (group-level HUD suppression, verification and single restore, §12.4) and player-model hiding (§12.5).

Demonstrate controlled yaw, pitch and roll with the UI hidden throughout.

Verify that rotation does not translate the optical center.

## Phase 3 — Scan Planner

Implement mathematical scan planning and spherical coverage validation.

Generate diagnostic scan-plan metadata.

No image stitching is required during this phase.

## Phase 4 — Automated Acquisition

Implement sequential camera positioning, render synchronization, image acquisition and source metadata collection.

Acquisition shall use group-level UI suppression and per-frame UI verification. It shall not use the per-frame still-capture UI restore.

Produce a validated collection of source images.

Restore the game state immediately following acquisition.

## Phase 5 — CPU Stitching

Implement deterministic equirectangular reprojection and feather blending.

Produce the 8-bit coverage mask.

Complete synthetic tests before in-game stitching tests.

## Phase 5.1 — Content-Aware Edge Fill

Add the authorized OpenCV dependency (§2.2). Port `EdgeFillParams`, `EdgeFillProcessor` and `PatchMatchInpainter` from PhotoFileMergeV2. Implement `PanoramaEdgeFill` with the §14.2.4 adaptations, and add the `EdgeFill` request field and Papyrus argument.

Pass the edge-fill synthetic tests in §27.1.

Deliverable:

```text
Panorama_EdgeFill_Port_Report.md   (source commit, adaptations, DLL size delta, test results)
```

## Phase 6 — GPU Acceleration

Implement the Direct3D 11 compute-shader backend.

Compare GPU results against the CPU reference implementation.

## Phase 7 — Extended Panorama Support

Implement or complete:

- Full spherical capture.
- Polar coverage.
- Cylindrical projection.
- Rectilinear projection.
- Tiled high-resolution output.
- Region-of-interest edge fill for very large outputs, and optional tangent-plane polar-cap fill (§14.2.4).

## Phase 8 — Papyrus and MCM

Integrate the completed subsystem into the existing user-facing architecture.

Implement progress reporting, cancellation and configurable presets.

Add the MCM panorama page, with an "Edge fill (content-aware)" toggle bound to `PanoramaEdgeFill` and a panorama hotkey. Following the established MCM fix, option flags shall be set in the `Add*Option` calls, not changed afterwards with `SetOptionFlags`. There shall be no MCM control for HUD hiding during panoramas, because it is always on.

## Phase 9 — BackdropPanoViewer Integration

Validate output orientation, projection, metadata and viewing compatibility.

## Phase 10 — Optimization and Release

Perform regression testing, memory optimization, documentation and release preparation.

# 30. Instructions to Implementation Agent 2Bob

The implementation agent shall follow these requirements:

1. Treat this document as the proposed implementation contract.
2. Inspect the actual repository before generating production code.
3. Do not invent CommonLibSSE-NG APIs.
4. Verify all engine-facing interfaces against the pinned dependency.
5. Preserve existing PrintscreenV5 functionality.
6. Do not upgrade dependencies without authorization.
7. Do not perform unrelated repository refactoring.
8. Separate mathematical code from Skyrim engine integration.
9. Make mathematical components independently testable.
10. Use incremental, reviewable patches.
11. Compile and test each implementation phase.
12. Document assumptions and unresolved technical questions.
13. Report any deviation from this specification.
14. Preserve a clean rollback path.
15. Do not advance past a failed acceptance gate without documenting the failure and obtaining approval.
16. Never allow a panorama source frame to be captured while the UI is visible, and never restore the UI between frames of a group.
17. Port the PhotoFileMergeV2 edge-fill code rather than re-implementing it. Change it only as listed in §14.2.4.

## 30.1 Required Initial Deliverables

Before production implementation, prepare:

```text
docs/Panorama/
    Panorama_Repository_Audit.md
    Panorama_Implementation_Plan.md
    Panorama_Camera_API_Inventory.md
    Panorama_Risk_Register.md
    Panorama_Test_Plan.md
```

The repository audit shall identify existing code that can be reused and distinguish verified engine capabilities from proposed capabilities.

## 30.2 Initial Proof of Concept

The first functional proof of concept shall be deliberately limited.

Configuration:

```text
Projection:          Equirectangular
Horizontal coverage: 120 degrees
Vertical coverage:    60 degrees
Requested FOV:        75 degrees
Minimum overlap:      30 percent
Output width:       4096 pixels
Processing backend: CPU
Output format:      PNG
Keep source images: True
Write metadata:     True
HUD / menus:        Hidden for whole group (mandatory)
Edge fill:          False
```

The number of source images shall be determined by the validated scan planner.

The proof of concept shall demonstrate:

- Reliable camera control.
- Fixed optical center.
- Correct camera projection metadata.
- Synchronized frame capture.
- Correct geometric reprojection.
- Complete angular coverage.
- Successful image encoding.
- No HUD or menu elements in any source frame or in the panorama.
- Successful game-state restoration, including the UI.

GPU acceleration, advanced blending and edge fill are not required for this initial milestone. Edge fill is demonstrated separately in Phase 5.1.

# 31. Definition of Completion

The panorama subsystem shall be considered complete when PrintscreenV5 can accept a panorama request from Papyrus, automatically acquire the necessary source images with the HUD and menus hidden, restore Skyrim to its previous recoverable state, generate a geometrically validated panoramic image with associated metadata, and optionally fill uncovered regions content-aware when the request's `EdgeFill` flag is set.

The user shall not be required to manually rotate the camera, individually capture images or operate an external stitching application.

The subsystem shall support both conventional landscape panoramas and full spherical environments suitable for immersive viewing.

# End of Technical Specification