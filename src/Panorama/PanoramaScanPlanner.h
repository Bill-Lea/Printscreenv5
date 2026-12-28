#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ============================================================
// PanoramaScanPlanner (spec §11) — Phase 3
//
// Generates a grid of camera orientations whose combined spherical
// footprints cover the requested panorama domain, then VALIDATES
// coverage geometrically (§11.4) before acquisition.
//
// Engine-free math module (plan §2): only std types; no RE::
// includes, no DirectX dependencies. All inputs come from the
// Phase 1 measured calibration (convention B projection) and
// PanoramaRequest (spec §8.1). Independently testable.
//
// Coordinate conventions (measured, Phase 2 report §5):
//   yaw   : degrees, fwd_h = (sin(yaw), cos(yaw)); domain is
//           [0, horizontalCoverage) starting at yaw 0 (north).
//   pitch : degrees, POSITIVE UP here (planner-facing); the
//           camera driver negates for rotation.x (positive down).
//           Pitch is clamped to ±85 by the camera (risk R2).
//
// Spherical-footprint metric (§11.4, documented):
//   A unit direction d (yaw y_d, pitch p_d) is covered by a
//   capture at (y_c, p_c) with half-angles (hy, hp) iff
//       |wrapDelta(y_d - y_c)| <= hy   AND   |p_d - p_c| <= hp
//   where wrapDelta folds yaw into [-180, 180]. This is the
//   per-axis angular-window metric; it slightly OVERestimates
//   coverage at footprint corners (a corner pixel is really at
//   angle atan(sqrt(tan²Δy·cos²p + tan²Δp)), which is larger),
//   so the validation ALSO runs a strict-corner test: every
//   capture-footprint corner of the OUTPUT domain must lie
//   strictly inside some source footprint (checked via the
//   true great-circle angle from the capture axis to the corner
//   direction, requiring angle <= min(hy, hp) margin). Holes the
//   window metric misses are caught there and by the sample grid.
// ============================================================

namespace PanoramaScanPlanner
{
    struct Input
    {
        double horizontalCoverageDeg = 180.0;  // PanoramaRequest default
        double verticalCoverageDeg   = 90.0;
        double hfovDeg                = 75.0; // measured (calibration B)
        double vfovDeg                = 46.7; // measured; = 2*atan(tan(hfov/2)*9/16)
        double minOverlap             = 0.30; // fraction (§11.1)
        double centerPitchDeg         = 0.0; // domain center (0 = horizon)
        // World heading (deg, measured yaw convention) of the domain centre.
        // Plan yaws are RELATIVE to this heading: partial-coverage plans are
        // laid out symmetrically around 0 (centred on the view direction).
        // The planner geometry never uses it; it is recorded in
        // ScanPlan.json so the capture aims at centerYawDeg + yaw and the
        // stitcher centres the output on it.
        double centerYawDeg           = 0.0;
        std::uint32_t sourceWidth     = 1920;
        std::uint32_t sourceHeight    = 1080;
        std::uint32_t outputWidth     = 8192; // equirect width (2:1 full sphere)
        // Sampling resolution of the coverage-validation grid, degrees.
        double validationStepDeg      = 0.25;
        // Max refinement iterations when validation finds holes.
        std::uint32_t maxRefinements  = 8;
        // Camera pitch limit (Phase 2, ±85 until T1.6 measures it).
        double maxAbsPitchDeg         = 85.0;
        // M2.5 GCPA: when this input describes an ACQUISITION domain
        // (gridded via PlanAcquisition, overscan > 0), the exact
        // user-requested region the output must cover. 0 = the input
        // domain IS the requested domain (plain MakePlan call).
        double requestedHCovDeg       = 0.0;
        double requestedVCovDeg       = 0.0;
    };

    struct Capture
    {
        double yawDeg{ 0 };
        double pitchDeg{ 0 };
        int    row{ 0 };     // pitch row (0 = lowest pitch)
        int    column{ 0 };  // yaw column
    };

    struct CoverageReport
    {
        bool     domainCovered{ false };  // every sample inside some footprint
        bool     cornersCovered{ false }; // domain corners + footprint-corner test
        bool     wraparoundOk{ false };   // 360 seam overlap (true if not 360)
        bool     polesCovered{ true };     // ±(90-validationStep) rows (full sphere)
        double   coveredFraction{ 0.0 };   // covered samples / total samples
        std::uint32_t sampleCount{ 0 };
        std::uint32_t uncoveredCount{ 0 };
        // First few uncovered sample points (yaw, pitch), for diagnostics.
        std::vector<std::pair<double, double>> uncoveredSamples;
    };

    struct Plan
    {
        bool              valid{ false };
        std::string       errorMessage;         // set when !valid
        std::vector<Capture> captures;         // in capture sequence order
        double            yawStepDeg{ 0 };
        double            pitchStepDeg{ 0 };
        int               yawColumns{ 0 };
        int               pitchRows{ 0 };
        double            overlapYawDeg{ 0 };   // realized overlaps
        double            overlapPitchDeg{ 0 };
        double            overlapYawFrac{ 0 };
        double            overlapPitchFrac{ 0 };
        std::uint64_t     estimatedSourceBytes{ 0 };  // BGRA, all sources
        CoverageReport    coverage;
        int               refinementsUsed{ 0 };
        // M2.4 GCPA: acquisition-domain margins this plan was gridded
        // with (0 for a plain requested-domain MakePlan call). Reported
        // in ScanPlan.json so the stitcher can validate the REQUESTED
        // region separately from the acquisition region.
        double            marginHDeg{ 0 };
        double            marginVDeg{ 0 };
    };

    // Plan + validate. May refine steps (shrink ~10%) and re-grid when
    // validation finds holes, up to input.maxRefinements. Never widens
    // steps: the §11.3 estimate is only ever tightened, per §11.3's
    // "initial estimates only".
    // (Named MakePlan, not Plan: a member function named Plan would hide
    // the Plan struct in unqualified return-type lookup.)
    Plan MakePlan(const Input& a_input);

    // Overscan margin policy (M2.4 GCPA). Each term is an angular
    // allowance (degrees) added around the REQUESTED domain so every
    // requested-direction sample sits strictly inside a capture
    // footprint after alignment/blend/kernel effects:
    //   alignmentAllowanceDeg: pose/registration residual per frame
    //     (FrameMeta verification data; M3 corpus worst residual).
    //   blendBoundaryDeg: feather half-width, output px/deg -> degrees
    //     (computed by the caller from outputWidth; the planner does
    //     not know the blend).
    //   resampleSupportDeg: resampling kernel footprint in output
    //     pixels -> degrees (caller-computed, same conversion).
    //   safetyMarginDeg: configurable floor, NOT the primary term.
    // The margin is projected through the same exact footprint metric
    // as the rest of the plan (ValidateCoverage on the acquisition
    // domain): the primary derivation is geometric, never a fixed
    // arbitrary angle.
    struct OverscanPolicy
    {
        double alignmentAllowanceDeg = 0.25;
        double blendBoundaryDeg      = 0.0;
        double resampleSupportDeg    = 0.0;
        double safetyMarginDeg       = 0.5;

        double TotalDeg() const
        {
            return alignmentAllowanceDeg + blendBoundaryDeg +
                   resampleSupportDeg + safetyMarginDeg;
        }
    };

    // ---- M2.4: acquisition planning (requested vs acquisition coverage) ----
    // Expands the REQUESTED domain by the overscan policy into an
    // ACQUISITION domain, validates it against the projection/domain
    // limits (impossible requests are rejected with a diagnostic in
    // errorMessage / error), and grids it with the same MakePlan
    // machinery (validated, refined, overlap-minimal).
    struct AcquisitionRequest
    {
        Input          input;         // requested domain + FOV + knobs
        OverscanPolicy overscan;
    };

    struct AcquisitionPlan
    {
        bool              valid{ false };
        std::string       errorMessage;  // ACQUISITION_IMPOSSIBLE detail
        // The expanded region to capture (input to MakePlan).
        double            acquisitionHCovDeg{ 0 };
        double            acquisitionVCovDeg{ 0 };
        double            marginHDeg{ 0 };   // realized per-axis margins
        double            marginVDeg{ 0 };
        Plan              grid;              // captures covering the acquisition domain
    };

    AcquisitionPlan PlanAcquisition(const AcquisitionRequest& a_req);

    // Serialize the plan as ScanPlan.json content (§23 diagnostics).
    std::string ToJson(const Plan& a_plan, const Input& a_input);

    // Validate a given capture grid against the domain (used internally;
    // exposed for tests and for re-validating externally modified plans).
    CoverageReport ValidateCoverage(const std::vector<Capture>& a_captures,
                                    const Input& a_input);
}
