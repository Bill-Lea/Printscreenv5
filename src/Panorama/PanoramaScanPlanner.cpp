#include "Panorama/PanoramaScanPlanner.h"
#include <algorithm>
#include <cmath>
#include <sstream>

// ============================================================
// PanoramaScanPlanner (spec §11) — implementation
//
// Grid model (§11.3): preliminary step from HFOV/VFOV × (1−minOverlap)
// with integer ceil to full coverage, then spherical-footprint
// validation (§11.4) with refinement. Capture order: pitch rows
// bottom→top (acquisition-friendly settle pattern), yaw left→right
// within each row; 360° plans wrap seamlessly (the last column
// overlaps the first by construction).
//
// YAW FRAME: all plan yaws are RELATIVE to the domain centre
// (Input::centerYawDeg, the view direction when the capture starts).
// Partial coverage (< 360°) spans [-hCov/2, +hCov/2]: the outermost
// column centres sit half a frame inside the domain edges, so the
// panorama is centred on the view and no frame is wasted beyond the
// edges. Full 360° plans keep the even 0..360 ring (any start works).
// ============================================================

namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kDegToRad = kPi / 180.0;

    double WrapDeltaDeg(double a_delta)
    {
        double d = std::fmod(a_delta + 180.0, 360.0);
        if (d < 0)
            d += 360.0;
        return d - 180.0;
    }

    // Unit direction from planner yaw/pitch (deg): matches the measured
    // camera forward model (Phase 2 report §5), pitch UP positive.
    // fwd = (sin(yaw)cos(pitch), cos(yaw)cos(pitch), sin(pitch))
    void DirFromYawPitch(double a_yawDeg, double a_pitchDeg, double (&o)[3])
    {
        const double y = a_yawDeg * kDegToRad;
        const double p = a_pitchDeg * kDegToRad;
        o[0] = std::sin(y) * std::cos(p);
        o[1] = std::cos(y) * std::cos(p);
        o[2] = std::sin(p);
    }

    // Great-circle angle between two unit directions, degrees.
    double AngleDeg(const double (&a)[3], const double (&b)[3])
    {
        double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        dot = std::max(-1.0, std::min(1.0, dot));
        return std::acos(dot) / kDegToRad;
    }

    std::string F(double v)
    {
        std::ostringstream o;
        o.precision(10);
        o << v;
        return o.str();
    }
}

namespace PanoramaScanPlanner
{

namespace
{
    // Rectilinear-frustum half-angles (tangents, measured convention B).
    struct Footprint
    {
        double tanHalfYaw;    // tan(hfov/2)
        double tanHalfPitch;  // tan(vfov/2)
        double halfHfovDeg;   // for pole/edge checks
        double halfVfovDeg;
    };

    // Camera basis for a capture orientation (planner yaw/pitch, pitch UP;
    // matches the measured forward/up model, Phase 2 report §5):
    //   fwd   = ( sin y · cos p,  cos y · cos p, sin p)
    //   up    = (−sin y · sin p, −cos y · sin p, cos p)
    //   right = ( cos y,        −sin y,          0    )
    struct Basis { double f[3], u[3], r[3]; };

    Basis BasisOf(const Capture& a_c)
    {
        const double yr = a_c.yawDeg * kDegToRad;
        const double pr = a_c.pitchDeg * kDegToRad;
        const double sy = std::sin(yr), cy = std::cos(yr);
        const double sp = std::sin(pr), cp = std::cos(pr);
        Basis b;
        b.f[0] = sy * cp; b.f[1] = cy * cp; b.f[2] = sp;
        b.u[0] = -sy * sp; b.u[1] = -cy * sp; b.u[2] = cp;
        b.r[0] = cy; b.r[1] = -sy; b.r[2] = 0.0;
        return b;
    }

    // EXACT footprint containment (documented metric, §11.4): project the
    // sample direction d into the capture's camera frame (zero roll —
    // measured, so x/y axes are exactly right/up) and test the
    // rectilinear frustum: z > 0, |x/z| <= tan(hfov/2), |y/z| <= tan(vfov/2).
    // This is the true footprint — no angular-window corner overestimation.
    bool InFootprint(const double (&a_d)[3], const Basis& a_b,
                     const Footprint& a_fp, double a_eps = 1e-9)
    {
        const double z = a_d[0]*a_b.f[0] + a_d[1]*a_b.f[1] + a_d[2]*a_b.f[2];
        if (z <= a_eps)
            return false;
        const double x = a_d[0]*a_b.r[0] + a_d[1]*a_b.r[1] + a_d[2]*a_b.r[2];
        const double y = a_d[0]*a_b.u[0] + a_d[1]*a_b.u[1] + a_d[2]*a_b.u[2];
        return std::abs(x / z) <= a_fp.tanHalfYaw + a_eps &&
               std::abs(y / z) <= a_fp.tanHalfPitch + a_eps;
    }
}

CoverageReport ValidateCoverage(const std::vector<Capture>& a_captures,
                                const Input& a_in)
{
    CoverageReport rep;
    if (a_captures.empty())
        return rep;

    // Rectilinear frustum half-angle tangents (measured convention B:
    // frustum values ARE tan(halfAngle)).
    const Footprint fp{ std::tan(a_in.hfovDeg / 2.0 * kDegToRad),
                        std::tan(a_in.vfovDeg / 2.0 * kDegToRad),
                        a_in.hfovDeg / 2.0, a_in.vfovDeg / 2.0 };

    // Precompute camera bases (uniform orientations, small counts).
    std::vector<Basis> bases;
    bases.reserve(a_captures.size());
    for (const auto& c : a_captures)
        bases.push_back(BasisOf(c));

    // Exact containment test for a sample direction.
    auto covered = [&](const double (&d)[3]) {
        for (std::size_t i = 0; i < a_captures.size(); ++i)
            if (InFootprint(d, bases[i], fp))
                return true;
        return false;
    };

    // Domain angular bounds. Yaw is relative to the domain centre:
    // partial coverage spans [-hCov/2, +hCov/2]; 360° spans [0, 360).
    const double pitchMin = a_in.centerPitchDeg - a_in.verticalCoverageDeg / 2.0;
    const double pitchMax = a_in.centerPitchDeg + a_in.verticalCoverageDeg / 2.0;
    const bool   fullRing = a_in.horizontalCoverageDeg >= 360.0 - 1e-9;
    const double yawMin   = fullRing ? 0.0 : -a_in.horizontalCoverageDeg / 2.0;
    const double yawMax   = yawMin + a_in.horizontalCoverageDeg;

    // ---- Sample-grid pass (§11.4 "absence of predicted holes") ----
    // The exact projection metric IS the footprint test — corners are not
    // overestimated (unlike an angular-window metric), so the grid pass
    // alone determines domainCovered; the corner test below is retained as
    // a belt-and-suspenders explicit §11.4 check.
    const double step = std::max(0.05, a_in.validationStepDeg);
    rep.sampleCount = 0;
    rep.uncoveredCount = 0;
    for (double p = pitchMin; p <= pitchMax + 1e-9; p += step) {
        const double pClamped = std::min(p, pitchMax);
        for (double y = yawMin; y < yawMax - 1e-9; y += step) {
            ++rep.sampleCount;
            double d[3];
            DirFromYawPitch(y, pClamped, d);
            if (!covered(d)) {
                ++rep.uncoveredCount;
                if (rep.uncoveredSamples.size() < 32)
                    rep.uncoveredSamples.emplace_back(y, pClamped);
            }
        }
    }
    rep.domainCovered = rep.uncoveredCount == 0;
    rep.coveredFraction =
        rep.sampleCount ? 1.0 - double(rep.uncoveredCount) / rep.sampleCount : 0.0;

    // ---- Corner tests (§11.4 corners) — exact projection metric ----
    auto cornerOk = [&](double y, double p) {
        double d[3];
        DirFromYawPitch(y, p, d);
        return covered(d);
    };
    const double yawLast = std::max(yawMin, yawMax - 1e-6);
    rep.cornersCovered =
        cornerOk(yawMin, pitchMax) &&
        cornerOk(yawMin, pitchMin) &&
        cornerOk(yawLast, pitchMax) &&
        cornerOk(yawLast, pitchMin);

    // ---- Poles (§11.4; full sphere must reach ±90 within step) ----
    if (a_in.verticalCoverageDeg >= 180.0 - 1e-9) {
        const double pole = 90.0 - step / 2.0;
        auto poleOk = [&](double pSign) {
            for (const auto& c : a_captures)
                if (std::abs(c.pitchDeg - pSign * pole) <= fp.halfVfovDeg)
                    return true;
            return false;
        };
        rep.polesCovered = poleOk(1.0) && poleOk(-1.0);
    } else {
        rep.polesCovered = true;
    }

    // ---- Wraparound (360° seam overlap between last and first column) ----
    if (a_in.horizontalCoverageDeg >= 360.0 - 1e-9) {
        double firstYaw = a_captures.front().yawDeg;
        double lastYaw = firstYaw;
        for (const auto& c : a_captures)
            lastYaw = std::max(lastYaw, c.yawDeg);
        const double seamGap =
            std::abs(WrapDeltaDeg(a_in.horizontalCoverageDeg - lastYaw + firstYaw));
        rep.wraparoundOk = seamGap <= a_in.hfovDeg * (1.0 - a_in.minOverlap) + 1e-6;
    } else {
        rep.wraparoundOk = true;
    }

    return rep;
}

Plan MakePlan(const Input& a_in)
{
    Plan plan;

    // ---- Input sanity ----
    if (a_in.hfovDeg <= 0.0 || a_in.vfovDeg <= 0.0) {
        plan.errorMessage = "invalid FOV";
        return plan;
    }
    if (a_in.horizontalCoverageDeg <= 0.0 || a_in.verticalCoverageDeg <= 0.0) {
        plan.errorMessage = "invalid coverage";
        return plan;
    }
    if (a_in.minOverlap < 0.0 || a_in.minOverlap >= 1.0) {
        plan.errorMessage = "minOverlap must be in [0,1)";
        return plan;
    }

    double yawStep = a_in.hfovDeg * (1.0 - a_in.minOverlap);
    double pitchStep = a_in.vfovDeg * (1.0 - a_in.minOverlap);

    // Clamp camera pitch to the Phase 2 limit across the domain.
    // Full-spherical support (Phase 7, §11.5): extreme rows need
    // NOT sit at the domain edges — a capture at
    //   pitchMax − vfov/2   (top) /  pitchMin + vfov/2   (bottom)
    // already covers the domain edge with its frustum. The domain
    // is plannable iff those reachability pitches sit within the
    // camera pitch clamp; rows then anchor inside the reachable
    // band instead of at the (unreachable) edges.
    const double halfV = a_in.verticalCoverageDeg / 2.0;
    const double pitchMin = a_in.centerPitchDeg - halfV;
    const double pitchMax = a_in.centerPitchDeg + halfV;
    const double needTop = pitchMax - a_in.vfovDeg / 2.0;
    const double needBot = pitchMin + a_in.vfovDeg / 2.0;
    if (needTop > a_in.maxAbsPitchDeg + 1e-9 ||
        needBot < -a_in.maxAbsPitchDeg - 1e-9) {
        plan.errorMessage = "domain unreachable within camera pitch limit";
        return plan;
    }

    // Edge inset factor for partial-coverage yaw: the outermost column
    // centres sit edgeK * hfov/2 inside the domain edges. 1.0 = exactly half
    // a frame; refinement shrinks it (with the steps) when the exact
    // footprint test finds an edge or corner hole (rectilinear frames
    // pitched away from the horizon reach less far in yaw at their corners).
    double edgeK = 1.0;
    const bool fullRing = a_in.horizontalCoverageDeg >= 360.0 - 1e-9;

    for (std::uint32_t attempt = 0; attempt <= a_in.maxRefinements; ++attempt) {
        // ---- Grid (§11.3 preliminary, then validated) ----
        // Yaw columns. 360°: even ring 0..360 (last column overlaps the first).
        // Partial: centred on the view, column centres spanning
        // [-span/2, +span/2] with span = hCov - 2 * edgeK * hfov/2.
        int    columns = 1;
        double effYawStep = 0.0;
        double firstYaw = 0.0;
        if (fullRing) {
            columns = std::max(1, int(std::ceil(
                      a_in.horizontalCoverageDeg / yawStep - 1e-9)));
            effYawStep = a_in.horizontalCoverageDeg / columns;
            firstYaw = 0.0;
        } else {
            const double span =
                a_in.horizontalCoverageDeg - edgeK * a_in.hfovDeg;
            if (span > 1e-9) {
                const int intervals = std::max(1, int(std::ceil(
                                      span / yawStep - 1e-9)));
                columns = intervals + 1;
                effYawStep = span / intervals;
                firstYaw = -span / 2.0;
            } else {
                columns = 1;          // one frame already spans the domain
                effYawStep = 0.0;
                firstYaw = 0.0;
            }
        }
        // Pitch rows. Banded (full-sphere / beyond the pitch clamp): the
        // Phase 7 band layout below, unchanged. Otherwise centred on
        // centerPitchDeg with the outermost row centres edgeK * vfov/2
        // inside the domain edges (same rule as partial yaw).
        const bool bandedDomain =
            a_in.centerPitchDeg - a_in.verticalCoverageDeg / 2.0
                < -a_in.maxAbsPitchDeg - 1e-9 ||
            a_in.centerPitchDeg + a_in.verticalCoverageDeg / 2.0
                > a_in.maxAbsPitchDeg + 1e-9;
        int    rows = 1;
        double effPitchStep = 0.0;
        double insetSpanP = 0.0;   // non-banded: span of row centres
        if (bandedDomain) {
            rows = std::max(1, int(std::ceil(
                   a_in.verticalCoverageDeg / pitchStep - 1e-9)));
            effPitchStep = a_in.verticalCoverageDeg / rows;
        } else {
            insetSpanP = a_in.verticalCoverageDeg - edgeK * a_in.vfovDeg;
            if (insetSpanP > 1e-9) {
                const int intervals = std::max(1, int(std::ceil(
                                      insetSpanP / pitchStep - 1e-9)));
                rows = intervals + 1;
                effPitchStep = insetSpanP / intervals;
            } else {
                insetSpanP = 0.0;
                rows = 1;
                effPitchStep = 0.0;
            }
        }

        plan.captures.clear();
        plan.yawColumns = columns;
        plan.pitchRows = rows;
        plan.yawStepDeg = effYawStep;
        plan.pitchStepDeg = effPitchStep;

        const double pitchMin =
            a_in.centerPitchDeg - a_in.verticalCoverageDeg / 2.0;

        // Row-center band (Phase 7 full-spherical, §11.5): when the
        // domain edges exceed the camera pitch clamp, row CENTERS
        // anchor inside the clampable band — a capture at ±85 with
        // vfov/2 ≈ 25° still covers the ±90 poles through its
        // frustum (validated exactly by InFootprint). When the whole
        // domain fits the clamp, placement is unchanged (existing
        // plans stay bit-identical).
        const double rowBandMin = std::max(pitchMin, -a_in.maxAbsPitchDeg);
        const double rowBandMax =
            std::min(a_in.centerPitchDeg + a_in.verticalCoverageDeg / 2.0,
                     a_in.maxAbsPitchDeg);
        const bool banded =
            pitchMin < -a_in.maxAbsPitchDeg - 1e-9 ||
            a_in.centerPitchDeg + a_in.verticalCoverageDeg / 2.0
                > a_in.maxAbsPitchDeg + 1e-9;

        // Capture sequence: rows bottom→top, yaw ascending per row.
        const double bandSpan = rowBandMax - rowBandMin;
        const double rowStep = (rows > 1)
            ? (banded ? bandSpan / (rows - 1) : effPitchStep)
            : 0.0;
        for (int r = 0; r < rows; ++r) {
            double pitch;
            if (banded)
                pitch = (rows == 1) ? (rowBandMin + rowBandMax) / 2.0
                                    : rowBandMin + rowStep * (rows - 1 - r);
            else if (rows == 1)
                pitch = a_in.centerPitchDeg;
            else
                pitch = a_in.centerPitchDeg - insetSpanP / 2.0 +
                        effPitchStep * (rows - 1 - r);
            for (int c = 0; c < columns; ++c) {
                Capture cap;
                cap.yawDeg = firstYaw + effYawStep * c;
                cap.pitchDeg = pitch;
                cap.row = rows - 1 - r;
                cap.column = c;
                plan.captures.push_back(cap);
            }
        }

        plan.coverage = ValidateCoverage(plan.captures, a_in);

        const bool ok = plan.coverage.domainCovered &&
                        plan.coverage.cornersCovered &&
                        plan.coverage.wraparoundOk &&
                        plan.coverage.polesCovered;
        if (ok) {
            plan.refinementsUsed = attempt;

            // Realized overlap between adjacent centers (none with one column).
            plan.overlapYawDeg = columns > 1 ? a_in.hfovDeg - effYawStep : 0.0;
            plan.overlapPitchDeg = rows > 1 ? a_in.vfovDeg - effPitchStep : 0.0;
            plan.overlapYawFrac = plan.overlapYawDeg / a_in.hfovDeg;
            plan.overlapPitchFrac = plan.overlapPitchDeg / a_in.vfovDeg;

            // BGRA source memory estimate (§11.2).
            plan.estimatedSourceBytes =
                std::uint64_t(plan.captures.size()) * a_in.sourceWidth *
                a_in.sourceHeight * 4ull;

            plan.valid = true;
            return plan;
        }

        // ---- Refine: shrink steps ~10% and retry (§11.3 tightening) ----
        yawStep *= 0.9;
        pitchStep *= 0.9;
        edgeK *= 0.9;
    }

    plan.errorMessage = "coverage validation failed after refinement";
    plan.valid = false;
    return plan;
}

// ============================================================
// M2.4 — acquisition planning (GCPA overscan math)
//
// Requested vs acquisition coverage: the user's exact angular box is
// the REQUESTED domain; the ACQUISITION domain adds the overscan
// margin per axis so that after projection, alignment residuals,
// feather blending at frame borders and resampling kernel support,
// every REQUESTED direction still has strictly-interior support in
// some capture footprint. The margin terms are angular allowances
// (OverscanPolicy); the guarantee is enforced geometrically by the
// same exact footprint validation as the rest of the plan — not by
// trusting a fixed angle.
// ============================================================

// Angular margin (degrees) that one axis of a domain can grow before
// hitting a projection limit. Rectilinear: both axes are tangent-
// plane angles and diverge at 180 (gnomonic tan). Cylindrical: only
// the vertical axis is tangent (limit 180); yaw may wrap to 360.
// Equirectangular: 360 x 180. Returns a negative number when the
// axis is already at/over the limit (request impossible).
namespace
{
    double AxisHeadroomDeg(double a_covDeg, double a_limitDeg)
    {
        return a_limitDeg - a_covDeg;
    }
}

AcquisitionPlan PlanAcquisition(const AcquisitionRequest& a_req)
{
    AcquisitionPlan out;
    const Input& in = a_req.input;
    const double margin = a_req.overscan.TotalDeg();

    if (in.horizontalCoverageDeg <= 0.0 || in.verticalCoverageDeg <= 0.0 ||
        in.hfovDeg <= 0.0 || in.vfovDeg <= 0.0) {
        out.errorMessage = "ACQUISITION_IMPOSSIBLE: invalid requested domain or FOV";
        return out;
    }
    if (in.minOverlap < 0.0 || in.minOverlap >= 1.0) {
        out.errorMessage = "ACQUISITION_IMPOSSIBLE: minOverlap must be in [0,1)";
        return out;
    }

    // ---- Projection-aware axis limits (mirrors PanoramaShared::ValidateDomain) ----
    // Equirectangular: 360 x 180. Cylindrical: 360 x <180 (vertical is
    // tangent). Rectilinear: <180 x <180 (both axes tangent).
    const double yawLimit = 360.0;
    const double pitchLimit = 180.0;   // equirect; tightened below
    double pitchLimitProj = pitchLimit;
    // The planner is projection-agnostic in Input; the caller passes the
    // projection-specific limits through maxAbsPitchDeg for pitch and the
    // domain check below treats yaw as wrap-capable. Rectilinear/cylindrical
    // vertical limits are enforced by PanoramaShared::ValidateDomain at the
    // stitcher; here the ACQUISITION domain must additionally respect the
    // camera pitch clamp: the outermost row must remain reachable.
    (void)pitchLimitProj;
    (void)yawLimit; (void)pitchLimit;

    // ---- Per-axis expansion ----
    // Yaw: 360 already wraps; margins only matter for partial domains.
    const bool fullRing = in.horizontalCoverageDeg >= 360.0 - 1e-9;
    double acqH = in.horizontalCoverageDeg;
    double marginH = 0.0;
    if (!fullRing) {
        marginH = margin;
        acqH = in.horizontalCoverageDeg + 2.0 * marginH;   // both edges
        if (acqH > 360.0) {
            // A partial request this wide is effectively a ring; the
            // acquisition grid wraps and the seam is covered by the
            // 360 layout. Keep the honest realized margin.
            acqH = 360.0;
            marginH = (360.0 - in.horizontalCoverageDeg) / 2.0;
        }
    }

    // Pitch: expand both edges, but the camera pitch clamp bounds the
    // outermost row's REACHABILITY (MakePlan rejects domains whose
    // edge-vfov reach exceeds the clamp). The acquisition domain may
    // legitimately exceed the clamp span ONLY when the frames still
    // cover the edge through their frustums; MakePlan's banded layout
    // handles that. The absolute projection limit is 180 (poles meet).
    double acqV = in.verticalCoverageDeg;
    double marginV = margin;
    const double vHead = AxisHeadroomDeg(in.verticalCoverageDeg, 180.0);
    if (2.0 * marginV > vHead) {
        // Cannot honor the full margin without crossing the poles;
        // clamp to the sphere (margin realized at the limit).
        acqV = 180.0;
        marginV = std::max(0.0, (180.0 - in.verticalCoverageDeg) / 2.0);
    } else {
        acqV = in.verticalCoverageDeg + 2.0 * marginV;
    }

    // ---- Grid the acquisition domain (validated + refined) ----
    Input gin = in;
    gin.horizontalCoverageDeg = acqH;
    gin.verticalCoverageDeg   = acqV;
    out.grid = MakePlan(gin);
    if (!out.grid.valid) {
        out.errorMessage = "ACQUISITION_IMPOSSIBLE: " + out.grid.errorMessage;
        return out;
    }
    out.grid.marginHDeg = marginH;   // realized per-axis margins on the grid
    out.grid.marginVDeg = marginV;

    out.acquisitionHCovDeg = acqH;
    out.acquisitionVCovDeg = acqV;
    out.marginHDeg = marginH;
    out.marginVDeg = marginV;
    out.valid = true;
    return out;
}

std::string ToJson(const Plan& a_plan, const Input& a_in)
{
    std::ostringstream j;
    j << "{\"valid\":" << (a_plan.valid ? "true" : "false");
    if (!a_plan.errorMessage.empty())
        j << ",\"error\":\"" << a_plan.errorMessage << "\"";
    j << ",\"input\":{"
      << "\"horizontalCoverageDeg\":" << F(a_in.horizontalCoverageDeg)
      << ",\"verticalCoverageDeg\":" << F(a_in.verticalCoverageDeg)
      << ",\"hfovDeg\":" << F(a_in.hfovDeg)
      << ",\"vfovDeg\":" << F(a_in.vfovDeg)
      << ",\"minOverlap\":" << F(a_in.minOverlap)
      << ",\"centerPitchDeg\":" << F(a_in.centerPitchDeg)
      << ",\"centerYawDeg\":" << F(a_in.centerYawDeg)
      << ",\"yawFrame\":\"relativeToCenter\""
      << ",\"sourceWidth\":" << a_in.sourceWidth
      << ",\"sourceHeight\":" << a_in.sourceHeight
      << ",\"outputWidth\":" << a_in.outputWidth
      << ",\"maxAbsPitchDeg\":" << F(a_in.maxAbsPitchDeg)
      << ",\"requestedHorizontalCoverageDeg\":" << F(a_in.requestedHCovDeg)
      << ",\"requestedVerticalCoverageDeg\":" << F(a_in.requestedVCovDeg)
      << "}";
    j << ",\"captureCount\":" << a_plan.captures.size()
      << ",\"yawColumns\":" << a_plan.yawColumns
      << ",\"pitchRows\":" << a_plan.pitchRows
      << ",\"yawStepDeg\":" << F(a_plan.yawStepDeg)
      << ",\"pitchStepDeg\":" << F(a_plan.pitchStepDeg)
      << ",\"overlapYawDeg\":" << F(a_plan.overlapYawDeg)
      << ",\"overlapPitchDeg\":" << F(a_plan.overlapPitchDeg)
      << ",\"overlapYawFrac\":" << F(a_plan.overlapYawFrac)
      << ",\"overlapPitchFrac\":" << F(a_plan.overlapPitchFrac)
      << ",\"estimatedSourceBytes\":" << a_plan.estimatedSourceBytes
      << ",\"refinementsUsed\":" << a_plan.refinementsUsed;

    j << ",\"overscan\":{"
      << "\"method\":\"geometric\""
      << ",\"marginHDeg\":" << F(a_plan.marginHDeg)
      << ",\"marginVDeg\":" << F(a_plan.marginVDeg)
      << "}"
      << ",\"captures\":[";
    bool first = true;
    for (const auto& c : a_plan.captures) {
        if (!first)
            j << ",";
        first = false;
        j << "{\"yawDeg\":" << F(c.yawDeg)
          << ",\"pitchDeg\":" << F(c.pitchDeg)
          << ",\"row\":" << c.row
          << ",\"column\":" << c.column
          << "}";
    }
    j << "]";

    const auto& cov = a_plan.coverage;
    j << ",\"coverage\":{"
      << "\"domainCovered\":" << (cov.domainCovered ? "true" : "false")
      << ",\"cornersCovered\":" << (cov.cornersCovered ? "true" : "false")
      << ",\"wraparoundOk\":" << (cov.wraparoundOk ? "true" : "false")
      << ",\"polesCovered\":" << (cov.polesCovered ? "true" : "false")
      << ",\"coveredFraction\":" << F(cov.coveredFraction)
      << ",\"sampleCount\":" << cov.sampleCount
      << ",\"uncoveredCount\":" << cov.uncoveredCount
      << ",\"uncoveredSamples\":[";
    for (std::size_t i = 0; i < cov.uncoveredSamples.size(); ++i) {
        if (i)
            j << ",";
        j << "[" << F(cov.uncoveredSamples[i].first) << ","
          << F(cov.uncoveredSamples[i].second) << "]";
    }
    j << "]}}";
    return j.str();
}

} // namespace PanoramaScanPlanner
