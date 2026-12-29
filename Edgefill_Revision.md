\# PrintscreenV5 Development Instruction



\## M2 — EdgeFill Removal and Guaranteed Panorama Coverage



\*\*Project:\*\* PrintscreenV5  

\*\*Assigned to:\*\* 2Bob  

\*\*Working directory:\*\* `C:\\CodePackages\\PrintscreenV5`  

\*\*Priority:\*\* High  

\*\*Authorization:\*\* Approved for implementation



\---



\## 1. Objective



Remove the EdgeFill algorithm and its associated dependencies from PrintscreenV5.



Replace the existing synthetic image completion mechanism with a capture-based approach that acquires sufficient additional image coverage to produce a complete panorama through projection, alignment, stitching, blending and cropping.



All visible content in the finished panorama must originate from actual captured Skyrim imagery, subject to conventional resampling and blending.



The revised processing architecture shall be:



\*\*Capture Planning → Overscan → Image Acquisition → Alignment → Projection → Stitching → Blending → Coverage Validation → Exact Crop → Export\*\*



The use of PatchMatch, Generalized PatchMatch, randomized patch-based texture synthesis or equivalent synthetic image completion algorithms is not authorized.



This change is motivated by:



\- Potential intellectual property and patent concerns.

\- Improved photographic authenticity.

\- Elimination of artificially generated image content.

\- Improved panorama boundary accuracy.

\- Objective verification of image completeness.

\- Simplification of the panorama processing subsystem.



\## 2. Development Constraints



Preserve the following established PrintscreenV5 requirements:



\- Skyrim SE/AE runtime 1.6.1170.

\- Existing SKSE compatibility.

\- Existing CMake build architecture.

\- Existing Papyrus interfaces wherever practical.

\- Camera-relative panorama scanning.

\- Fixed camera position throughout image acquisition.

\- Panorama centered on the original camera orientation.

\- Exact user-specified angular coverage.

\- Variable image overlap subject to a minimum overlap requirement.

\- Existing supported panorama projections.

\- Existing image export functionality.

\- Existing cancellation and game-state restoration mechanisms.



Retain the approved CommonLibSSE-NG dependency:



\- Version: v6.4.0

\- Git commit: `e7863a71523a2896c92ea9d3105c0d121dcdba0d`



Do not upgrade or replace dependencies without explicit authorization.



Inspect the current repository before making changes. Do not assume that previously documented filenames, class names or interfaces remain accurate.



Preserve all unrelated development work and any uncommitted user changes.



\## 3. Work Package M2.1 — Existing EdgeFill Audit



Locate and document all components associated with EdgeFill.



Investigate:



\- C++ source files.

\- Header files.

\- Classes and namespaces.

\- Function definitions and call sites.

\- Third-party libraries.

\- CMake dependencies.

\- vcpkg dependencies.

\- Configuration files.

\- Papyrus interfaces.

\- MCM options.

\- Logging facilities.

\- Tests.

\- Documentation.

\- Image export processing.



Determine whether the current implementation contains:



\- PatchMatch.

\- Generalized PatchMatch.

\- Randomized patch searching.

\- Neighboring patch correspondence propagation.

\- Exemplar-based texture synthesis.

\- Synthetic image completion.



Produce an inventory identifying the purpose and proposed disposition of each component.



Do not represent this technical inventory as a formal legal patent clearance.



\## 4. Work Package M2.2 — EdgeFill Removal



Remove the EdgeFill processing stage from the active panorama pipeline.



Remove associated implementation code and dependencies that are no longer required.



Specifically:



1\. Remove EdgeFill function calls.

2\. Remove dedicated EdgeFill implementation files.

3\. Remove obsolete headers and declarations.

4\. Remove exclusively associated third-party dependencies.

5\. Update CMake and dependency manifests.

6\. Remove obsolete configuration parameters.

7\. Remove or retire associated MCM controls.

8\. Update documentation and logging.

9\. Remove obsolete tests.

10\. Verify that no executable EdgeFill processing path remains.



Do not remove shared utilities or libraries that are required by other PrintscreenV5 components.



Where existing Papyrus interfaces or saved configuration files reference EdgeFill, preserve compatibility where necessary through deprecated, inactive parameters or an appropriate migration mechanism.



No compatibility mechanism may invoke the removed algorithm.



\## 5. Work Package M2.3 — Guaranteed Coverage Panorama Acquisition



Introduce a logical subsystem designated:



\*\*Guaranteed Coverage Panorama Acquisition — GCPA\*\*



This designation does not require a specific class or filename. Select an implementation structure consistent with the existing codebase.



The subsystem shall distinguish between:



\### Requested Output Coverage



The exact angular region requested by the user.



\### Acquisition Coverage



The expanded region that must be captured to ensure that the requested output coverage remains completely populated after projection, alignment and blending.



The acquisition coverage shall normally exceed the requested output coverage.



The additional region is referred to as the \*\*overscan margin\*\*.



\## 6. Work Package M2.4 — Mathematical Overscan Calculation



Implement a projection-aware method of calculating the required acquisition coverage.



The calculation shall consider:



\- Requested horizontal angular coverage.

\- Requested vertical angular coverage.

\- Actual camera horizontal FOV.

\- Actual camera vertical FOV.

\- Screenshot resolution.

\- Screenshot aspect ratio.

\- Camera orientation.

\- Panorama projection.

\- Minimum required overlap.

\- Alignment correction allowance.

\- Resampling kernel requirements.

\- Blending boundary requirements.

\- Valid image boundaries following reprojection.



Do not assume that the Skyrim camera FOV parameter directly represents the effective horizontal or vertical screenshot FOV.



Use the existing calibrated camera model wherever available.



For a conventional rectilinear camera, the relationship between horizontal and vertical FOV is:



```text

HFOV = 2 × atan(aspectRatio × tan(VFOV / 2))



VFOV = 2 × atan(tan(HFOV / 2) / aspectRatio)

```



These equations assume a conventional symmetric perspective projection.



Verify their applicability to the actual Skyrim camera projection.



The overscan calculation must not depend exclusively upon an arbitrary fixed angular margin.



A configurable minimum safety margin may be retained, but the primary acquisition plan should be derived from the actual projection geometry.



Where practical, calculate coverage using projected camera footprints and inverse mapping from the requested panorama output into the source images.



Account for projection-specific limitations, including:



\- Longitude wraparound.

\- Polar regions.

\- High vertical viewing angles.

\- Rectilinear projection singularities.

\- Full 360-degree horizontal coverage.

\- Asymmetric projected image boundaries.



Reject geometrically impossible output requests with a clear diagnostic message.



\## 7. Work Package M2.5 — Revised Camera Scan Planning



Modify the existing camera scan planner to cover the expanded acquisition region.



The scan planner shall:



1\. Preserve the original camera position.

2\. Preserve the original camera orientation as the panorama center.

3\. Calculate the required camera orientations.

4\. Maintain the configured minimum overlap.

5\. Minimize unnecessary image acquisition.

6\. Ensure predicted coverage of the requested output region.

7\. Record the actual orientation of every captured image.



Additional images may be captured around the original requested boundaries.



Do not alter the requested panorama angular boundaries merely to accommodate the acquisition grid.



The acquisition grid and final output boundaries are independent quantities.



Where practical, perform a geometric coverage prediction before commencing image acquisition.



\## 8. Work Package M2.6 — Coverage Mask Implementation



Implement a coverage mask representing valid source-image contributions to the stitched panorama.



The mask must distinguish between:



```text

0 = No valid captured image contribution

1 = Valid captured image contribution

```



An internal floating-point coverage or accumulated blending-weight representation may be used if appropriate.



The final validity decision must account for:



\- Valid source-image coordinates.

\- Projection validity.

\- Resampling kernel support.

\- Source image masks.

\- Alignment transformations.

\- Blending weights.

\- Numerical tolerances.



Do not determine validity from pixel brightness or color.



A genuinely black pixel captured from Skyrim is valid image content.



A pixel containing an initialized background value without any valid source-image contribution is invalid.



Coverage masks must remain geometrically consistent with the image transformations applied throughout the stitching pipeline.



\## 9. Work Package M2.7 — Coverage Validation



Before exporting the final panorama, calculate:



```text

CoveragePercent =

&#x20;   100 × ValidOutputPixels / TotalOutputPixels

```



The validation region shall be the requested output region, not the complete overscan region.



The acceptance criterion is:



```text

InvalidOutputPixels = 0

```



A rounded coverage percentage of 100% is insufficient if invalid pixels remain.



If complete coverage is achieved, proceed to final export.



If incomplete coverage is detected:



1\. Identify the missing regions.

2\. Determine whether additional source images can resolve the missing coverage.

3\. Calculate additional camera orientations where practical.

4\. Capture the required images if the original scene state remains preserved.

5\. Repeat stitching and coverage validation.



Use a bounded retry mechanism to prevent indefinite acquisition loops.



If complete coverage cannot be obtained, report an explicit incomplete-coverage failure.



Do not silently:



\- Generate replacement image content.

\- Reduce the requested angular coverage.

\- Change the requested output dimensions.

\- Substitute black or transparent pixels.

\- Export an incomplete panorama as a successful result.



\## 10. Work Package M2.8 — Game-State Preservation



Coordinate the revised acquisition subsystem with the existing M1 game-freezing development work.



The entire source image set must represent the same stationary scene.



This requirement includes:



\- Player position.

\- Camera position.

\- Followers.

\- NPC positions.

\- NPC animations.

\- Game simulation.

\- Relevant environmental motion.



Additional recovery captures must not be combined with the original image set after the game simulation has resumed unless scene consistency can be established.



If the original scene state cannot be preserved, terminate the acquisition or restart the complete capture operation.



Avoid unnecessarily extending the period during which the game remains frozen.



Where practical, separate lightweight geometric coverage verification from expensive final image processing.



Ensure that cancellation, exceptions, acquisition failures and normal completion restore the original game state.



\## 11. Work Package M2.9 — Exact Output Cropping



After successful coverage validation, produce the final panorama using the exact requested angular boundaries.



Cropping must be projection-aware.



For projections where the requested angular region corresponds directly to a rectangular pixel region, ordinary rectangular cropping may be sufficient.



For other projections, direct rendering or resampling into the final output geometry may be required.



Preserve:



\- Requested horizontal angular coverage.

\- Requested vertical angular coverage.

\- Requested central orientation.

\- Requested projection.

\- Requested output resolution.

\- Existing export format requirements.



The overscan region must not alter the final requested output geometry.



Do not perform unnecessary intermediate image resampling that could reduce image quality.



\## 12. Work Package M2.10 — Metadata and Logging



Extend the existing panorama metadata and diagnostic logging to record the acquisition and validation process.



Suggested metadata fields include:



```json

{

&#x20; "coverageMethod": "overscan",

&#x20; "syntheticFillUsed": false,

&#x20; "requestedHorizontalFOV": 120.0,

&#x20; "requestedVerticalFOV": 60.0,

&#x20; "acquisitionHorizontalFOV": 140.0,

&#x20; "acquisitionVerticalFOV": 80.0,

&#x20; "coveragePercent": 100.0,

&#x20; "invalidOutputPixels": 0,

&#x20; "additionalCaptureCount": 0,

&#x20; "coverageValidationPassed": true

}

```



These values are illustrative and must not be hardcoded.



Adapt field names and structures to the existing metadata architecture.



Record:



\- Requested angular boundaries.

\- Calculated acquisition boundaries.

\- Overscan margins.

\- Actual camera FOV.

\- Planned image count.

\- Actual image count.

\- Minimum overlap.

\- Coverage validation results.

\- Recovery attempts.

\- Capture duration.

\- Stitching duration.

\- Total processing duration.

\- Failure reasons.



Provide an optional diagnostic export of the coverage mask for development and troubleshooting.



\## 13. Work Package M2.11 — Testing



Implement automated tests wherever practical.



\### Test 1 — Standard Panorama



\- Horizontal coverage: 120 degrees.

\- Vertical coverage: 60 degrees.

\- Verify exact requested boundaries.

\- Verify zero invalid output pixels.



\### Test 2 — Wide Panorama



\- Horizontal coverage: 180 degrees.

\- Vertical coverage: 90 degrees.

\- Use a compatible projection.

\- Verify complete output coverage.



\### Test 3 — Full Horizontal Panorama



\- Horizontal coverage: 360 degrees.

\- Vertical coverage: 90 degrees.

\- Verify longitude wraparound.

\- Verify seam coverage.

\- Verify absence of missing pixels.



\### Test 4 — High Vertical Viewing Angles



Verify coverage planning and projection behavior near the upper and lower supported viewing limits.



\### Test 5 — Insufficient Acquisition Coverage



Intentionally provide insufficient source coverage.



Verify that the subsystem detects the missing region and does not report successful completion.



\### Test 6 — Recovery Capture



Verify that additional targeted captures can resolve missing regions while preserving the original scene state.



\### Test 7 — Black Image Content



Verify that legitimately black captured pixels are classified as valid.



\### Test 8 — Alignment Corrections



Introduce representative alignment corrections and verify that the overscan allowance and coverage mask operate correctly.



\### Test 9 — Follower Presence



Capture a panorama with one or more followers visible.



Verify that the revised acquisition process remains compatible with the M1 simulation-freezing mechanism.



\### Test 10 — Cancellation and Failure Recovery



Cancel acquisition at multiple stages.



Verify restoration of camera position, orientation, UI state, game simulation and other modified game states.



\### Test 11 — EdgeFill Removal



Verify that:



\- No active EdgeFill implementation remains.

\- No PatchMatch implementation remains.

\- No obsolete exclusive dependency remains.

\- No synthetic image completion fallback remains.

\- The project builds successfully.



\### Test 12 — Regression Testing



Verify that existing non-panorama screenshot functionality remains operational.



\## 14. Performance Requirements



The development environment includes:



\- Intel Core i9-10850K.

\- 64 GB system memory.

\- AMD Radeon RX 6700 XT with 12 GB VRAM.

\- 2560 × 1440 display resolution.



Avoid unnecessary memory duplication and excessive intermediate image allocation.



Measure:



\- Additional acquisition time.

\- Additional source image count.

\- Peak system memory consumption.

\- Peak GPU memory consumption where measurable.

\- Alignment and stitching time.

\- Coverage validation time.

\- Total panorama generation time.



Where an existing baseline is available, compare the revised subsystem against the previous EdgeFill-enabled implementation.



The primary acceptance criterion is image correctness. Performance optimization must not compromise complete coverage or scene consistency.



\## 15. Implementation Order



Execute the work in the following order:



| Phase | Task |

|---|---|

| M2.1 | Audit existing EdgeFill implementation |

| M2.2 | Remove EdgeFill and obsolete dependencies |

| M2.3 | Establish GCPA subsystem architecture |

| M2.4 | Implement mathematical overscan calculation |

| M2.5 | Revise camera scan planning |

| M2.6 | Implement coverage masks |

| M2.7 | Implement coverage validation and recovery |

| M2.8 | Integrate game-state preservation |

| M2.9 | Implement exact output cropping |

| M2.10 | Update metadata and diagnostics |

| M2.11 | Perform testing and regression verification |



Use incremental Git commits to maintain traceability and facilitate rollback.



Do not distribute or release the modified plugin until acceptance testing has been completed.



\## 16. Required Deliverables



Provide:



1\. EdgeFill implementation audit.

2\. Revised subsystem design.

3\. Modified C++ source and header files.

4\. Updated CMake configuration.

5\. Updated dependency manifests, if required.

6\. Updated Papyrus and MCM components, if required.

7\. Automated test implementations.

8\. Build verification report.

9\. Performance comparison report.

10\. In-game testing instructions.

11\. Known limitations and unresolved issues.

12\. Complete list of modified and removed files.

13\. Git commit identifiers.

14\. Final implementation and acceptance report.



Create the following development documentation, adapting its location to the repository's existing documentation structure:



```text

M2\_EdgeFill\_Audit.md

M2\_GCPA\_Design.md

M2\_Implementation\_Status.md

M2\_Test\_Report.md

M2\_Final\_Report.md

```



Clearly distinguish between tests actually executed, tests passed, tests failed and tests requiring manual Skyrim verification.



\## 17. Final Acceptance Criteria



Milestone M2 is complete only when:



\- EdgeFill has been removed from the active codebase.

\- No unauthorized synthetic image completion algorithm remains.

\- Overscan is calculated from acquisition and projection geometry.

\- The camera scan provides sufficient source image coverage.

\- Every exported panorama pixel has valid captured-image support.

\- Exact requested angular boundaries are preserved.

\- Incomplete coverage is detected and reported.

\- Camera and game states are restored correctly.

\- Existing screenshot functionality remains operational.

\- The project builds successfully.

\- Required documentation and test results are available.



\## 18. Governing Design Principle



\*\*Capture what is needed rather than manufacture what is missing.\*\*



The purpose of PrintscreenV5 is to reproduce the Skyrim scene accurately.



Additional camera acquisition is preferable to generating artificial content to conceal deficiencies in panorama coverage.



Proceed with implementation of Milestone M2.

