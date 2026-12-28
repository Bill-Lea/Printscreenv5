// M2.5/M2.7 offline corpus validation: replays a REAL capture corpus
// (Source\Frame*.json actual orientations) through the GCPA geometric
// prediction: the requested domain must be covered by the realized
// orientations (the capture stage's in-session validation logic).
// Usage: gcpa_corpus_test.exe <corpusRoot>
//   <corpusRoot>\Diagnostics\ScanPlan.json  (requested/FOV inputs)
//   <corpusRoot>\Source\Frame*.json          (realized orientations)
#include "Panorama/PanoramaScanPlanner.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using json = nlohmann::json;

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::printf("usage: %s <corpusRoot>\n", argv[0]);
        return 2;
    }
    const fs::path root(argv[1]);
    std::ifstream pf(root / "Diagnostics" / "ScanPlan.json", std::ios::binary);
    if (!pf) {
        std::printf("no ScanPlan.json\n");
        return 2;
    }
    const json plan = json::parse(pf, nullptr, false);
    if (plan.is_discarded() || !plan.contains("input")) {
        std::printf("bad ScanPlan.json\n");
        return 2;
    }
    const json& in = plan["input"];

    PanoramaScanPlanner::Input pin;
    pin.horizontalCoverageDeg = in.value("horizontalCoverageDeg", 180.0);
    pin.verticalCoverageDeg   = in.value("verticalCoverageDeg", 60.0);
    pin.hfovDeg               = in.value("hfovDeg", 80.0);
    pin.vfovDeg               = in.value("vfovDeg",
        2.0 * std::atan(std::tan(pin.hfovDeg / 2.0 * 3.14159265358979 / 180.0)
                        * (9.0 / 16.0)) * 180.0 / 3.14159265358979);
    pin.minOverlap            = in.value("minOverlap", 0.30);
    pin.centerPitchDeg        = in.value("centerPitchDeg", 0.0);
    pin.centerYawDeg          = in.value("centerYawDeg", 0.0);
    pin.validationStepDeg     = 0.25;

    // Requested region (post-M2.4 plans) or the plan domain (legacy).
    const double reqH = in.value("requestedHorizontalCoverageDeg",
                                 pin.horizontalCoverageDeg);
    const double reqV = in.value("requestedVerticalCoverageDeg",
                                 pin.verticalCoverageDeg);

    // Realized orientations from the frame metadata.
    std::vector<PanoramaScanPlanner::Capture> realized;
    int n = 0;
    for (const auto& e : fs::directory_iterator(root / "Source")) {
        if (e.path().extension() != L".json")
            continue;
        std::ifstream jf(e.path(), std::ios::binary);
        const json j = json::parse(jf, nullptr, false);
        if (j.is_discarded() || !j.contains("scanYawDeg"))
            continue;
        ++n;
        PanoramaScanPlanner::Capture c;
        c.yawDeg   = j["scanYawDeg"].get<double>() - pin.centerYawDeg;
        c.pitchDeg = j["scanPitchDeg"].get<double>();
        realized.push_back(c);
    }

    std::printf("%s\n  domain %.2fx%.2f (requested %.2fx%.2f) hfov %.2f "
               "centerYaw %.2f frames %d\n",
               root.string().c_str(), pin.horizontalCoverageDeg,
               pin.verticalCoverageDeg, reqH, reqV, pin.hfovDeg,
               pin.centerYawDeg, n);

    // Geometric prediction: realized orientations vs the REQUESTED domain.
    PanoramaScanPlanner::Input rin = pin;
    rin.horizontalCoverageDeg = reqH;
    rin.verticalCoverageDeg   = reqV;
    const auto rep = PanoramaScanPlanner::ValidateCoverage(realized, rin);
    std::printf("  requested-domain coverage: domain=%s corners=%s "
                "uncovered=%u/%u\n",
                rep.domainCovered ? "OK" : "GAP",
                rep.cornersCovered ? "OK" : "GAP",
                rep.uncoveredCount, rep.sampleCount);

    // ...and vs the full plan domain (regression vs M3 behavior).
    const auto rep2 = PanoramaScanPlanner::ValidateCoverage(realized, pin);
    std::printf("  plan-domain coverage:      domain=%s corners=%s "
                "uncovered=%u/%u\n",
                rep2.domainCovered ? "OK" : "GAP",
                rep2.cornersCovered ? "OK" : "GAP",
                rep2.uncoveredCount, rep2.sampleCount);

    const bool ok = rep.domainCovered && rep.cornersCovered;
    std::printf("  %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
