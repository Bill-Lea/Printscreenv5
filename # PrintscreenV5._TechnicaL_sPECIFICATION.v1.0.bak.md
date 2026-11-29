# PrintscreenV5
## Panorama Capture and Stitching Subsystem
### Technical Specification and Implementation Contract

**Document version:** 1.0  
**Date:** November 23, 2026  
**Status:** Proposed implementation baseline  
**Target project:** PrintscreenV5  
**Implementation agent:** 2Bob  
**Project directory:** `C:\CodePackages\PrintscreenV5`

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
Game State Restoration
      |
      v
Asynchronous Stitching
      |
      +--> Geometric Reprojection
      |
      +--> Overlap Blending
      |
      +--> Coverage Validation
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

    bool keepSourceImages     = false;
    bool writeMetadata        = true;
    bool freezeSimulation     = true;
    bool hideUI               = true;

    uint32_t settleFrames     = 3;
};
```

An output height of zero shall indicate automatic calculation.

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

For each planned orientation:

1. Apply camera orientation.
2. Verify the camera position remains fixed.
3. Verify the actual camera orientation.
4. Wait for the configured rendering-settle interval.
5. Confirm that a newly rendered frame is available.
6. Acquire the image.
7. Associate the actual camera metadata with that frame.
8. Validate the image.
9. Store or queue the captured image.
10. Advance to the next orientation.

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

# 15. CPU Reference Implementation

A CPU-based stitching implementation shall be developed before GPU acceleration.

The CPU implementation shall:

- Serve as the reference for geometric correctness.
- Support synthetic test images.
- Operate independently of Skyrim where practical.
- Support partial and full spherical panoramas.
- Produce a coverage map.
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
- UI visibility.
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
Encoding
  |
Completed
```

Failure or cancellation during camera ownership shall transition through the restoration process.

Failure or cancellation during background processing shall release resources without unnecessarily modifying the restored game state.

Only one operation that owns or modifies the game camera shall be permitted at a time.

Interactions with existing PrintscreenV5 capture operations shall be explicitly controlled.

# 21. Papyrus Interface

The following interface is proposed.

Final declarations shall be adapted to the existing PrintscreenV5 Papyrus registration and latent-function implementation.

```papyrus
Bool Function TakePanorama( \
    String BasePath, \
    Float HorizontalCoverage = 180.0, \
    Float VerticalCoverage = 90.0, \
    Float CameraFOV = 75.0, \
    Float MinimumOverlap = 30.0, \
    Int Projection = 0, \
    Int OutputWidth = 8192, \
    Int ImageType = 0, \
    Bool KeepSourceImages = False \
) Global Native
```

Supporting functions:

```papyrus
Float Function GetPanoramaProgress() Global Native

String Function GetPanoramaStatus() Global Native

Int Function GetPanoramaImageCount() Global Native

Int Function GetPanoramaCapturedCount() Global Native

String Function GetPanoramaResult() Global Native

Bool Function IsPanoramaBusy() Global Native

Function CancelPanorama() Global Native
```

## 21.1 Interface Requirements

- `TakePanorama` shall be implemented using the existing verified latent-function architecture.
- Successful completion shall indicate that the finished panorama has been written.
- Progress shall remain available during background processing.
- Cancellation shall be cooperative.
- Minimum overlap shall be expressed as a percentage in Papyrus and normalized internally.
- Image type identifiers shall preserve existing PrintscreenV5 conventions.
- Unsupported image formats shall be rejected explicitly.
- The Papyrus VM shall not be blocked by stitching or encoding work.
- A latent request shall complete or resume exactly once.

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
  "processing": {
    "backend": "CPU",
    "blending": "feather",
    "uncoveredPixelCount": 0
  }
}
```

Values shown are illustrative and shall not be substituted for measured values.

The production schema shall also include actual source-image counts, coordinate conventions, camera position, effective FOV, processing durations and relevant validation results.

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
CANCELLED
```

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
- Coverage statistics.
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

## 27.3 Regression Tests

Existing PrintscreenV5 functionality shall be tested after panorama integration.

Existing screenshot, animated capture, image encoding and Papyrus functionality shall remain operational.

# 28. Acceptance Criteria

The following are proposed initial engineering targets. Calibration testing may justify documented adjustments.

| Requirement | Acceptance target |
|---|---|
| Synthetic geometric reprojection | RMS error ≤ 0.5 source pixel |
| Requested angular coverage | Correct output angular mapping |
| Coverage validation | Zero uncovered pixels in valid completed output |
| Fixed camera position | Initial target deviation ≤ 0.01 Skyrim world unit |
| Camera orientation | Initial target error ≤ 0.05° |
| Full spherical output | Correct 2:1 aspect ratio |
| Horizontal wraparound | No missing seam coverage |
| Polar coverage | No uncovered polar regions |
| CPU/GPU consistency | Within documented numerical tolerance |
| Cancellation | Resources released and recoverable game state restored |
| Existing capture functions | No regressions |
| Papyrus completion | Exactly one completion per accepted request |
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

Demonstrate controlled yaw, pitch and roll.

Verify that rotation does not translate the optical center.

## Phase 3 — Scan Planner

Implement mathematical scan planning and spherical coverage validation.

Generate diagnostic scan-plan metadata.

No image stitching is required during this phase.

## Phase 4 — Automated Acquisition

Implement sequential camera positioning, render synchronization, image acquisition and source metadata collection.

Produce a validated collection of source images.

Restore the game state immediately following acquisition.

## Phase 5 — CPU Stitching

Implement deterministic equirectangular reprojection and feather blending.

Complete synthetic tests before in-game stitching tests.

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

## Phase 8 — Papyrus and MCM

Integrate the completed subsystem into the existing user-facing architecture.

Implement progress reporting, cancellation and configurable presets.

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
- Successful game-state restoration.

GPU acceleration and advanced blending are not required for this initial milestone.

# 31. Definition of Completion

The panorama subsystem shall be considered complete when PrintscreenV5 can accept a panorama request from Papyrus, automatically acquire the necessary source images, restore Skyrim to its previous recoverable state, and generate a geometrically validated panoramic image with associated metadata.

The user shall not be required to manually rotate the camera, individually capture images or operate an external stitching application.

The subsystem shall support both conventional landscape panoramas and full spherical environments suitable for immersive viewing.

# End of Technical Specification