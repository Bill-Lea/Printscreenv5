// ============================================================
// M2.4–M2.7 offline validation — GCPA overscan planning tests.
// Engine-free: compiles PanoramaScanPlanner only (std-only math).
// Build via the PRINTSCREEN_BUILD_TESTS CMake option (never in the
// shipped DLL) or standalone:
//   cl /std:c++20 /EHsc /I<repo>/src tests/gcpa_planner_tests.cpp
//      src/Panorama/PanoramaScanPlanner.cpp
// Exit 0 = all pass.
// ============================================================
#include "Panorama/PanoramaScanPlanner.h"
#include <cmath>
#include <cstdio>
#include <string>

static int g_fail = 0;

static void Check(bool ok, const char* what)
{
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_fail;
}

static PanoramaScanPlanner::Input BaseInput(double hCov, double vCov,
                                            double hfov = 80.0,
                                            double overlap = 0.30)
{
    PanoramaScanPlanner::Input in;
    in.horizontalCoverageDeg = hCov;
    in.verticalCoverageDeg = vCov;
    in.hfovDeg = hfov;
    in.vfovDeg = 2.0 * std::atan(std::tan(hfov * 3.14159265358979 / 360.0) *
                                 (9.0 / 16.0)) * 180.0 / 3.14159265358979;
    in.minOverlap = overlap;
    in.sourceWidth = 1920;
    in.sourceHeight = 1080;
    return in;
}

// The core GCPA property: every sample of the REQUESTED domain lies
// strictly inside the acquisition grid's combined footprints, with
// the margin actually realized on the requested boundary.
static void CheckAcquisition(const char* name, double hCov, double vCov,
                             double hfov, double expectMargin)
{
    std::printf("%s (req %.0fx%.0f hfov %.0f)\n", name, hCov, vCov, hfov);
    PanoramaScanPlanner::AcquisitionRequest ar;
    ar.input = BaseInput(hCov, vCov, hfov);
    ar.overscan.alignmentAllowanceDeg = 0.25;
    ar.overscan.safetyMarginDeg = 0.5;
    const auto acq = PanoramaScanPlanner::PlanAcquisition(ar);
    Check(acq.valid, "acquisition plan valid");
    if (!acq.valid) {
        std::printf("    error: %s\n", acq.errorMessage.c_str());
        return;
    }
    Check(acq.marginHDeg >= expectMargin - 1e-9, "yaw margin >= policy total");
    Check(acq.marginVDeg >= expectMargin - 1e-9, "pitch margin >= policy total");
    Check(acq.grid.valid && !acq.grid.captures.empty(), "grid generated");

    // Validate the grid against the REQUESTED domain: must be covered.
    auto req = BaseInput(hCov, vCov, hfov);
    const auto rep = PanoramaScanPlanner::ValidateCoverage(acq.grid.captures, req);
    Check(rep.domainCovered && rep.cornersCovered,
          "requested domain fully covered by acquisition grid");

    // And against the ACQUISITION domain (the grid's own contract).
    auto dom = BaseInput(acq.acquisitionHCovDeg, acq.acquisitionVCovDeg, hfov);
    const auto rep2 = PanoramaScanPlanner::ValidateCoverage(acq.grid.captures, dom);
    Check(rep2.domainCovered && rep2.cornersCovered,
          "acquisition domain fully covered");

    std::printf("    acq %.3fx%.3f (margins %.3f/%.3f) captures=%d (%dx%d)\n",
                acq.acquisitionHCovDeg, acq.acquisitionVCovDeg,
                acq.marginHDeg, acq.marginVDeg,
                (int)acq.grid.captures.size(), acq.grid.yawColumns,
                acq.grid.pitchRows);
}

int main(int argc, char** argv)
{
    // Corpus replay mode: --replay <hCov> <vCov> <hfov> <overlap> [centerPitch]
    // Validates M2.4 acquisition planning against a REAL ScanPlan's inputs.
    if (argc >= 5 && std::string(argv[1]) == "--replay") {
        const double h = std::atof(argv[2]);
        const double v = std::atof(argv[3]);
        const double f = std::atof(argv[4]);
        const double ov = std::atof(argv[5]);
        CheckAcquisition("Replay", h, v, f, ov > 0.0 ? ov : 0.30);
        std::printf("\n%s (%d failures)\n", g_fail ? "RESULT: FAIL" : "RESULT: ALL PASS", g_fail);
        return g_fail ? 1 : 0;
    }

    const double expectMargin = 0.25 + 0.5;   // alignment + safety (blend/resample = 0 here)

    // M2.11 Tests 1-4 shape: standard / wide / ring / high-pitch.
    CheckAcquisition("Standard 120x60", 120, 60, 75, expectMargin);
    CheckAcquisition("Wide 180x90", 180, 90, 75, expectMargin);
    CheckAcquisition("Ring 360x90", 360, 90, 75, 0.0);   // wraps: no yaw margin
    CheckAcquisition("High pitch 120x90 centered +30", 120, 90, 75, expectMargin);
    CheckAcquisition("Slim 90x45 ov40", 90, 45, 75, expectMargin);

    // Full sphere: pitch margin clamps at the 180 limit.
    // Full sphere: banded layout reaches the poles through frustums; the
    // pitch margin clamps to 0 (already at the 180 limit).
    {
        std::printf("Full sphere 360x180\n");
        PanoramaScanPlanner::AcquisitionRequest ar;
        ar.input = BaseInput(360, 180, 75);
        const auto acq = PanoramaScanPlanner::PlanAcquisition(ar);
        Check(acq.valid, "360x180 accepted (banded pole rows)");
        if (acq.valid) {
            Check(acq.acquisitionVCovDeg <= 180.0 + 1e-9, "pitch clamped at 180");
            Check(acq.marginVDeg == 0.0, "pitch margin honestly 0 at the limit");
            auto req = BaseInput(360, 180, 75);
            const auto rep = PanoramaScanPlanner::ValidateCoverage(acq.grid.captures, req);
            Check(rep.domainCovered, "requested full sphere covered");
        }
    }

    // Near-pole vertical: margin fits in the headroom.
    {
        std::printf("Near-pole 360x175\n");
        PanoramaScanPlanner::AcquisitionRequest ar;
        ar.input = BaseInput(360, 175, 75);
        const auto acq = PanoramaScanPlanner::PlanAcquisition(ar);
        Check(acq.valid, "360x175 accepted");
        if (acq.valid)
            Check(acq.marginVDeg >= 0.75 - 1e-9 && acq.acquisitionVCovDeg <= 180.0 + 1e-9,
                  "pitch margin honored within the 180 limit");
    }

    // Impossible request: tiny pitch + huge margin must not silently shrink.
    {
        std::printf("Degenerate margin clamp 120x179 (pitch headroom 0.5)\n");
        PanoramaScanPlanner::AcquisitionRequest ar;
        ar.input = BaseInput(120, 179, 75);
        ar.overscan.safetyMarginDeg = 5.0;
        const auto acq = PanoramaScanPlanner::PlanAcquisition(ar);
        if (acq.valid) {
            Check(acq.acquisitionVCovDeg <= 180.0 + 1e-9, "pitch never exceeds 180");
            Check(acq.marginVDeg < 5.0, "margin honestly clamped (not silently full)");
        } else {
            Check(true, "rejected with diagnostic (acceptable)");
            std::printf("    error: %s\n", acq.errorMessage.c_str());
        }
    }

    // Legacy MakePlan still works unchanged (regression).
    {
        std::printf("Legacy MakePlan 180x60\n");
        auto in = BaseInput(180, 60, 80);
        const auto plan = PanoramaScanPlanner::MakePlan(in);
        Check(plan.valid, "plain plan valid");
        Check(plan.marginHDeg == 0.0 && plan.marginVDeg == 0.0,
              "plain plan carries zero margins");
    }

    std::printf("\n%s (%d failures)\n", g_fail ? "RESULT: FAIL" : "RESULT: ALL PASS", g_fail);
    return g_fail ? 1 : 0;
}
