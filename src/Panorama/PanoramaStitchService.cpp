#include "PCH.h"
#include "Panorama/PanoramaScanPlanner.h"
#include "Panorama/PanoramaStitchService.h"
#include "Panorama/PanoramaCPUStitcher.h"
#include "Panorama/PanoramaGPUStitcher.h"
#include "Panorama/PanoramaImageWriter.h"
#include "Panorama/PanoramaStitchShared.h"
#include "stringutils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <new>
#include <sstream>
#include <thread>

#include <nlohmann/json.hpp>
#define LODEPNG_NO_COMPILE_CPP
#include <lodepng.h>   // header has its own extern "C" guard

// ============================================================
// PanoramaStitchService — implementation (see header for the
// pipeline). Worker-only filesystem + compute work; no engine
// touches. Exceptions never escape the worker.
// ============================================================

namespace
{
    using json = nlohmann::json;
    namespace fs = std::filesystem;
    using Clock = std::chrono::steady_clock;

    constexpr std::uint32_t kBandRows = 256;
    constexpr double        kMiB = 1024.0 * 1024.0;

    // ---------------------------------------------------------------
    // Run state (Poll / Cancel)
    // ---------------------------------------------------------------
    struct RunState
    {
        std::mutex             mtx;
        bool                   running{ false };
        bool                   succeeded{ false };
        std::string            error;
        std::string            resultJson;
        std::string            status;
        double                 percent{ 0.0 };
        CancellationToken::Ptr token;
    };
    RunState g_state;

    void SetStatus(const std::string& a_status, double a_percent = -1.0)
    {
        std::lock_guard lk(g_state.mtx);
        g_state.status = a_status;
        if (a_percent >= 0.0)
            g_state.percent = std::min(100.0, a_percent);
    }

    double MsSince(Clock::time_point a_t0)
    {
        return std::chrono::duration<double, std::milli>(Clock::now() - a_t0).count();
    }

    std::string U8(const fs::path& a_p) { return util::wstring_to_utf8(a_p.wstring()); }

    // ---------------------------------------------------------------
    // Inputs
    // ---------------------------------------------------------------
    struct FrameMeta
    {
        fs::path      png;
        std::uint32_t w = 0, h = 0;
        double        rot[9]{};
        double        fx = 0, fy = 0, cx = 0, cy = 0;
        double        hfovDeg = 0, vfovDeg = 0;
        bool          hasPose = false;
        double        pos[3]{};
        double        quat[4]{};
        bool          showMenusKnown = false;
        bool          showMenus = false;
        bool          simulationFrozen = false;   // missing in the frame file = not verified
        long long     timestampMs = 0;            // M2.10: capture duration evidence
    };

    struct PlanInfo
    {
        bool   present = false;
        double hCov = 180.0, vCov = 60.0, centerPitch = 0.0;
        // World heading of the output centre. Plans written before the
        // view-centred sweep have no centerYawDeg: they swept world yaw
        // 0..hCov, so their centre is hCov/2 (resolved in ReadPlan).
        double centerYaw = 90.0;   // = default hCov/2 when no plan file exists
        double maxAbsPitch = 90.0, vfov = 0.0, hfov = 0.0, minOverlap = 0.0;
        int    projection = -1;   // from the plan, if it records one
        // Realized capture-centre spans (M3), relative to the domain
        // centre. The planner insets and refines the outer columns/rows so the
        // outermost frame centres sit closer to the domain edges than half a
        // frame; their frustums then reach BEYOND the requested domain
        // (unavoidable: a pitched rectilinear frame does not cover the domain
        // corner at a pure half-frame inset). Recorded so the stitcher can
        // widen its output domain to the realized sweep instead of cropping
        // the overshoot. Yaw half-span is the grid half-width (symmetric in
        // both yaw frames); pitch uses the larger side so asymmetric (banded)
        // row layouts are not under-represented.
        bool   hasCaptureSpans = false;
        double realizedYawHalfSpanDeg = 0.0;
        double realizedPitchHalfSpanDeg = 0.0;
        // Plan captures as planner Capture structs, for exact re-validation.
        std::vector<PanoramaScanPlanner::Capture> captures;
        // M2.4/M2.5 GCPA: the user's exact requested region and the
        // acquisition margins, when the plan was produced by
        // PlanAcquisition (0 = the plan domain IS the requested domain).
        bool   hasRequested = false;
        double requestedHCov = 0.0, requestedVCov = 0.0;
        double overscanMarginH = 0.0, overscanMarginV = 0.0;
    };

    double Num(const json& a_j, const char* a_key, double a_def)
    {
        const auto it = a_j.find(a_key);
        return (it != a_j.end() && it->is_number()) ? it->get<double>() : a_def;
    }

    PlanInfo ReadPlan(const fs::path& a_planPath)
    {
        PlanInfo p;
        std::ifstream f(a_planPath, std::ios::binary);
        if (!f)
            return p;
        const json plan = json::parse(f, nullptr, false);
        if (plan.is_discarded())
            return p;
        const auto it = plan.find("input");
        if (it == plan.end() || !it->is_object())
            return p;
        const json& in = *it;
        p.present = true;
        p.hCov = Num(in, "horizontalCoverageDeg", p.hCov);
        p.vCov = Num(in, "verticalCoverageDeg", p.vCov);
        p.centerPitch = Num(in, "centerPitchDeg", p.centerPitch);
        p.centerYaw = Num(in, "centerYawDeg", p.hCov * 0.5);   // legacy plans: hCov/2
        p.maxAbsPitch = Num(in, "maxAbsPitchDeg", p.maxAbsPitch);
        p.vfov = Num(in, "vfovDeg", p.vfov);
        p.hfov = Num(in, "hfovDeg", p.hfov);
        p.minOverlap = Num(in, "minOverlap", p.minOverlap);
        for (const json* src : { &in, &plan }) {
            const auto pj = src->find("projection");
            if (pj == src->end())
                continue;
            PanoramaShared::Projection proj{};
            if (pj->is_string() && PanoramaShared::ParseProjection(pj->get<std::string>(), proj))
                p.projection = static_cast<int>(proj);
            else if (pj->is_number_integer() && pj->get<int>() >= 0 && pj->get<int>() <= 2)
                p.projection = pj->get<int>();
        }
        // Realized capture-centre spans (M3), relative to the domain centre.
        const auto caps = plan.find("captures");
        if (caps != plan.end() && caps->is_array() && !caps->empty()) {
            bool first = true;
            double yMin = 0.0, yMax = 0.0, pMin = 0.0, pMax = 0.0;
            for (const auto& c : *caps) {
                if (!c.is_object())
                    continue;
                const double y = Num(c, "yawDeg", 0.0);
                const double pi = Num(c, "pitchDeg", 0.0);
                if (first) {
                    yMin = yMax = y;
                    pMin = pMax = pi;
                    first = false;
                    continue;
                }
                yMin = std::min(yMin, y);  yMax = std::max(yMax, y);
                pMin = std::min(pMin, pi); pMax = std::max(pMax, pi);
            }
            if (!first) {
                p.realizedYawHalfSpanDeg = (yMax - yMin) * 0.5;
                p.realizedPitchHalfSpanDeg = std::max(std::abs(pMin - p.centerPitch),
                                                       std::abs(pMax - p.centerPitch));
                p.hasCaptureSpans = true;
            }
        }
        // M2.4/M2.5 GCPA: requested region + overscan margins.
        if (in.contains("requestedHorizontalCoverageDeg") &&
            in.contains("requestedVerticalCoverageDeg")) {
            const double rh = Num(in, "requestedHorizontalCoverageDeg", 0.0);
            const double rv = Num(in, "requestedVerticalCoverageDeg", 0.0);
            if (rh > 0.0 && rv > 0.0) {
                p.requestedHCov = rh;
                p.requestedVCov = rv;
                p.hasRequested = true;
            }
        }
        if (plan.contains("overscan")) {
            const auto& ov = plan["overscan"];
            if (ov.is_object()) {
                p.overscanMarginH = Num(ov, "marginHDeg", 0.0);
                p.overscanMarginV = Num(ov, "marginVDeg", 0.0);
            }
        }
        // Capture list for exact re-validation of widened domains (M3).
        if (caps != plan.end() && caps->is_array()) {
            for (const auto& c : *caps) {
                if (!c.is_object())
                    continue;
                PanoramaScanPlanner::Capture kc;
                kc.yawDeg = Num(c, "yawDeg", 0.0);
                kc.pitchDeg = Num(c, "pitchDeg", 0.0);
                kc.row = static_cast<int>(Num(c, "row", 0.0));
                kc.column = static_cast<int>(Num(c, "column", 0.0));
                p.captures.push_back(kc);
            }
        }
        return p;
    }

    bool ReadFrameMeta(const fs::path& a_png, FrameMeta& a_out, std::string& a_err)
    {
        fs::path jpath = a_png;
        jpath.replace_extension(L".json");
        std::ifstream jf(jpath, std::ios::binary);
        if (!jf) { a_err = "METADATA_MISSING"; return false; }
        const json j = json::parse(jf, nullptr, false);
        if (j.is_discarded()) { a_err = "METADATA_INCOMPLETE"; return false; }
        const auto intr = j.find("intrinsics");
        const auto rm = j.find("rotationMatrix");
        if (intr == j.end() || !intr->is_object() || rm == j.end() || !rm->is_array() ||
            rm->size() < 9 || !j.contains("width") || !j.contains("height") ||
            !intr->contains("fx") || !intr->contains("fy") ||
            !intr->contains("cx") || !intr->contains("cy")) {
            a_err = "METADATA_INCOMPLETE";
            return false;
        }
        a_out.png = a_png;
        a_out.w = j["width"].get<std::uint32_t>();
        a_out.h = j["height"].get<std::uint32_t>();
        for (int k = 0; k < 9; ++k)
            a_out.rot[k] = (*rm)[k].get<double>();
        a_out.fx = (*intr)["fx"].get<double>();
        a_out.fy = (*intr)["fy"].get<double>();
        a_out.cx = (*intr)["cx"].get<double>();
        a_out.cy = (*intr)["cy"].get<double>();
        a_out.hfovDeg = Num(j, "hfovDeg", 0.0);
        a_out.vfovDeg = Num(j, "vfovDeg", 0.0);
        const auto cp = j.find("cameraPos");
        const auto q = j.find("quaternion");
        if (cp != j.end() && cp->is_array() && cp->size() >= 3 && q != j.end() && q->is_array() &&
            q->size() >= 4) {
            a_out.hasPose = true;
            for (int k = 0; k < 3; ++k) a_out.pos[k] = (*cp)[k].get<double>();
            for (int k = 0; k < 4; ++k) a_out.quat[k] = (*q)[k].get<double>();
        }
        const auto sm = j.find("showMenus");
        if (sm != j.end() && sm->is_boolean()) {
            a_out.showMenusKnown = true;
            a_out.showMenus = sm->get<bool>();
        }
        const auto sf = j.find("simulationFrozen");
        a_out.simulationFrozen = sf != j.end() && sf->is_boolean() && sf->get<bool>();
        const auto ts = j.find("timestampMs");
        if (ts != j.end() && ts->is_number())
            a_out.timestampMs = ts->get<long long>();
        return true;
    }

    // Decode a PNG to BGRA (the stitcher's source layout).
    bool LoadPngBGRA(const fs::path& a_path, std::vector<std::uint8_t>& a_bgra,
                     std::uint32_t& a_w, std::uint32_t& a_h, std::string& a_err)
    {
        const std::string path8 = U8(a_path);
        unsigned char* rgba = nullptr;
        unsigned w = 0, h = 0;
        const unsigned err = lodepng_decode32_file(&rgba, &w, &h, path8.c_str());
        if (err || !rgba) {
            a_err = std::string("PNG decode failed: ") + lodepng_error_text(err);
            if (rgba) free(rgba);
            return false;
        }
        const std::size_t n = static_cast<std::size_t>(w) * h;
        a_bgra.resize(n * 4);
        for (std::size_t p = 0; p < n; ++p) {
            a_bgra[p * 4 + 0] = rgba[p * 4 + 2];
            a_bgra[p * 4 + 1] = rgba[p * 4 + 1];
            a_bgra[p * 4 + 2] = rgba[p * 4 + 0];
            a_bgra[p * 4 + 3] = rgba[p * 4 + 3];
        }
        free(rgba);
        a_w = w;
        a_h = h;
        return true;
    }

    bool WriteWholeImage(const fs::path& a_path, const std::uint8_t* a_px, std::uint32_t a_w,
                         std::uint32_t a_h, PanoramaImageWriter::Format a_fmt, std::string& a_err,
                         PanoramaImageWriter::Container a_container = PanoramaImageWriter::Container::Png,
                         float a_quality = 0.95f, bool a_sphereTag = false,
                         std::string* a_tagErr = nullptr)
    {
        PanoramaImageWriter wr;
        if (a_sphereTag)
            wr.RequestSphereTag();
        const bool gray = a_fmt == PanoramaImageWriter::Format::Gray8;
        if (!wr.Open(a_path.wstring(), a_w, a_h, gray ? PanoramaImageWriter::Container::Png : a_container,
                     gray, a_quality, a_err))
            return false;
        const std::uint32_t bpp = gray ? 1u : 4u;
        const std::size_t stride = static_cast<std::size_t>(a_w) * bpp;
        for (std::uint32_t y = 0; y < a_h; y += kBandRows) {
            const std::uint32_t rows = std::min(kBandRows, a_h - y);
            if (!wr.WriteRows(a_px + stride * y, rows, static_cast<std::uint32_t>(stride), a_err))
                return false;
        }
        const bool ok = wr.Commit(a_err);
        if (a_tagErr)
            *a_tagErr = wr.SphereTagError();
        return ok;
    }

    std::uint64_t AvailablePhysicalBytes()
    {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        return GlobalMemoryStatusEx(&ms) ? ms.ullAvailPhys : 0;
    }

    unsigned ThreadBudget(std::uint32_t a_opt)
    {
        if (a_opt)
            return a_opt;
        const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
        return std::clamp(hw / 2, 1u, 6u);
    }

    // ---------------------------------------------------------------
    // Uncovered-pixel classification (§14.2.5.2)
    // ---------------------------------------------------------------
    struct CoverageStats
    {
        std::uint64_t uncovered = 0;
        std::uint64_t expectedFootprint = 0;   // outside the planned angular footprint
        std::uint64_t expectedPole = 0;        // beyond the camera pitch reach
        std::uint64_t unexpected = 0;
        int bx0 = INT_MAX, by0 = INT_MAX, bx1 = -1, by1 = -1;

        std::uint64_t Expected() const { return expectedFootprint + expectedPole; }
    };

    class Classifier
    {
    public:
        // a_expectedH/V: the angular box the frames were validated to cover.
        // Gaps outside it are expected (M3: only when the domain was widened
        // to the realized sweep — now the usual case when it differs).
        Classifier(const PanoramaShared::Domain& a_dom, double a_reachLatDeg,
                   double a_expectedH, double a_expectedV)
            : m_dom(a_dom), m_reach(a_reachLatDeg), m_expH(a_expectedH), m_expV(a_expectedV) {}

        void Band(std::uint32_t a_y0, std::uint32_t a_rows, const std::uint8_t* a_cov,
                  CoverageStats& a_s) const
        {
            using PanoramaShared::kD2R;
            const std::uint32_t W = m_dom.width;
            for (std::uint32_t r = 0; r < a_rows; ++r) {
                const std::uint8_t* row = a_cov + static_cast<std::size_t>(r) * W;
                const std::uint32_t y = a_y0 + r;
                for (std::uint32_t x = 0; x < W; ++x) {
                    if (row[x])
                        continue;
                    ++a_s.uncovered;
                    a_s.bx0 = std::min(a_s.bx0, static_cast<int>(x));
                    a_s.bx1 = std::max(a_s.bx1, static_cast<int>(x));
                    a_s.by0 = std::min(a_s.by0, static_cast<int>(y));
                    a_s.by1 = std::max(a_s.by1, static_cast<int>(y));

                    double d[3];
                    PanoramaShared::PixelToDirection(x, y, m_dom, d);
                    const double lat = std::asin(std::clamp(d[2], -1.0, 1.0)) / kD2R;
                    double lonRel = std::atan2(d[0], d[1]) / kD2R - m_dom.yawCenterDeg;
                    while (lonRel > 180.0) lonRel -= 360.0;
                    while (lonRel < -180.0) lonRel += 360.0;
                    const double latRel = lat - m_dom.centerPitchDeg;
                    const bool outside =
                        (m_expH < 359.99 && std::abs(lonRel) > m_expH * 0.5 + 0.05) ||
                        std::abs(latRel) > m_expV * 0.5 + 0.05;
                    if (outside)
                        ++a_s.expectedFootprint;
                    else if (std::abs(lat) > m_reach)
                        ++a_s.expectedPole;
                    else
                        ++a_s.unexpected;
                }
            }
        }

    private:
        PanoramaShared::Domain m_dom;
        double                 m_reach;
        double                 m_expH, m_expV;
    };

    // ---------------------------------------------------------------
    // One stitch attempt (either backend), same sink contract.
    // ---------------------------------------------------------------
    struct Attempt
    {
        bool          success = false;
        std::string   error, detail, adapter;
        std::uint64_t uncovered = 0;
        double        timeMs = 0.0;
        std::uint32_t dispatches = 0;
    };
}

bool PanoramaStitchService::Start(const std::wstring& a_basePath, std::uint32_t a_outputWidth,
                                  bool a_overwrite, CancellationToken::Ptr a_token)
{
    Options o;
    o.outputWidth = a_outputWidth;
    o.overwrite = a_overwrite;
    return Start(a_basePath, o, std::move(a_token));
}

bool PanoramaStitchService::Start(const std::wstring& a_basePath, const Options& a_opt,
                                  CancellationToken::Ptr a_token)
{
    if (!a_token)
        a_token = std::make_shared<CancellationToken>();
    {
        std::lock_guard lk(g_state.mtx);
        if (g_state.running)
            return false;
        g_state.running = true;
        g_state.succeeded = false;
        g_state.error.clear();
        g_state.resultJson.clear();
        g_state.status = "Starting";
        g_state.percent = 0.0;
        g_state.token = a_token;
    }

    std::thread([basePath = a_basePath, opt = a_opt, token = a_token]() {
        const auto tStart = Clock::now();
        const fs::path base(basePath);
        const fs::path srcDir = base / L"Source";
        const fs::path diag = base / L"Diagnostics";
        PanoramaImageWriter::Container container = PanoramaImageWriter::Container::Png;
        const bool formatOk = PanoramaImageWriter::ParseContainer(opt.imageType, container);
        const std::wstring stem = opt.outputStem.empty() ? std::wstring(L"Pano") : opt.outputStem;
        const fs::path panoPath = base / (stem + PanoramaImageWriter::Extension(container));
        const fs::path metaPath = base / (stem + L".json");

        json report;
        json warnings = json::array();
        report["succeeded"] = false;
        report["panoPath"] = U8(panoPath);
        auto warn = [&](const std::string& a_code, const std::string& a_text) {
            warnings.push_back({ { "code", a_code }, { "message", a_text } });
            logger::warn("PanoramaStitch: {}: {}", a_code, a_text);
        };
        // The stitch report is returned to the caller (PanoramaController reads
        // it from Poll()); it is no longer written to Diagnostics\PanoStitch.json.
        auto writeReport = [&]() {
            report["warnings"] = warnings;
            report["timings"]["totalMs"] = MsSince(tStart);
            return report.dump(-1, ' ', false, json::error_handler_t::replace);
        };
        auto finish = [&](bool a_ok, const std::string& a_err) {
            report["succeeded"] = a_ok;
            if (!a_ok)
                report["error"] = a_err;
            std::string js;
            try {
                js = writeReport();
            } catch (...) {
            }
            if (a_ok)
                logger::info("PanoramaStitch: succeeded -> {}", U8(panoPath));
            else
                logger::error("PanoramaStitch: failed: {}", a_err);
            std::lock_guard lk(g_state.mtx);
            g_state.running = false;
            g_state.succeeded = a_ok;
            g_state.error = a_ok ? std::string() : a_err;
            g_state.resultJson = js;
            g_state.status = a_ok ? "Done" : ("Failed: " + a_err);
            if (a_ok)
                g_state.percent = 100.0;
            g_state.token.reset();
        };
        auto isCancelled = [token]() { return token && token->IsCancelled(); };

        try {
            // ================= 1. Plan, metadata, domain =================
            SetStatus("Reading scan plan and frame metadata", 0.0);
            if (!fs::is_directory(srcDir)) { finish(false, "SOURCE_DIR_MISSING"); return; }
            if (!formatOk) {
                report["imageType"] = opt.imageType;
                finish(false, "UNSUPPORTED_IMAGE_FORMAT");
                return;
            }
            if (fs::exists(panoPath) && !opt.overwrite) { finish(false, "OUTPUT_EXISTS"); return; }

            PlanInfo plan = ReadPlan(diag / L"ScanPlan.json");
            if (!plan.present)
                warn("PLAN_MISSING", "ScanPlan.json not found or unreadable; using 180x60 defaults");

            std::vector<fs::path> pngs;
            for (const auto& e : fs::directory_iterator(srcDir))
                if (e.is_regular_file() && e.path().extension() == L".png")
                    pngs.push_back(e.path());
            std::sort(pngs.begin(), pngs.end());
            if (pngs.empty()) { finish(false, "NO_SOURCES"); return; }

            std::vector<FrameMeta> metas(pngs.size());
            for (std::size_t i = 0; i < pngs.size(); ++i) {
                std::string err;
                if (!ReadFrameMeta(pngs[i], metas[i], err)) {
                    report["failedFrame"] = U8(pngs[i]);
                    finish(false, err);
                    return;
                }
            }

            PanoramaShared::Domain dom;
            // ---- M3: stitch the REALIZED sweep, not just the requested box ----
            // The planner's refined layout puts the outermost capture centres
            // at most half a frame inside the domain edges, and refinement
            // pulls them further IN, so those frames' frustums overshoot the
            // requested coverage on every edge. Cropping the output to the
            // requested coverage discards that overshoot — the visible
            // symptom was the bottom-left frame of a two-row panorama
            // appearing omitted (its outer yaw AND pitch band cropped) and
            // the output width tracking the request instead of the sweep.
            // Fix: widen the stitch domain to the realized capture-centre
            // span + one full FOV (the frames' own reach), then SHRINK the
            // widening while the planner's exact footprint validation finds
            // holes: a rectilinear frame falls short of the rectangle corner
            // where its yaw and pitch reaches meet. The validated result
            // covers every pixel the sweep actually captured, and no others.
            if (plan.present && plan.hasCaptureSpans &&
                plan.hfov > 0.0 && plan.vfov > 0.0) {
                const double reqH = plan.hCov, reqV = plan.vCov;
                const double reachH = 2.0 * plan.realizedYawHalfSpanDeg + plan.hfov;
                const double reachV = 2.0 * plan.realizedPitchHalfSpanDeg + plan.vfov;
                // Tangent-plane axes (rectilinear: both, cylindrical:
                // vertical) need < 180 (spec §5), and a few extra degrees
                // there can take over the image. Allow at most 25% more
                // tangent extent; it always stays below 180.
                const int wproj = opt.projection >= 0 ? opt.projection : plan.projection;
                auto tanCap = [](double a_cov) {
                    return 2.0 * std::atan(1.25 * std::tan(a_cov * 0.5 * PanoramaShared::kD2R)) /
                           PanoramaShared::kD2R;
                };
                const bool tanH = wproj == 2 && reqH < 180.0;
                const bool tanV = (wproj == 1 || wproj == 2) && reqV < 180.0;
                const double capH = tanH ? tanCap(reqH) : 360.0;
                const double capV = tanV ? tanCap(reqV) : 180.0;
                double widenedH = std::min(capH, std::max(reqH, reachH));
                double widenedV = std::min(capV, std::max(reqV, reachV));
                if (widenedH > reqH + 1e-9 || widenedV > reqV + 1e-9) {
                    // Re-validate with the planner's exact metric: captures
                    // against the candidate domain, shrinking until covered.
                    PanoramaScanPlanner::Input vin;
                    vin.hfovDeg = plan.hfov;
                    vin.vfovDeg = plan.vfov;
                    vin.minOverlap = plan.minOverlap > 0.0 ? plan.minOverlap : 0.3;
                    vin.centerPitchDeg = plan.centerPitch;
                    vin.maxAbsPitchDeg = plan.maxAbsPitch;
                    vin.validationStepDeg = 0.25;
                    const auto& caps = plan.captures;
                    for (int attempt = 0; attempt < 20; ++attempt) {
                        vin.horizontalCoverageDeg = widenedH;
                        vin.verticalCoverageDeg = widenedV;
                        const auto rep = PanoramaScanPlanner::ValidateCoverage(caps, vin);
                        if (rep.domainCovered && rep.cornersCovered)
                            break;
                        // Shrink the widening on the failing axis (both when
                        // only the corner fails — rectilinear corners).
                        if (widenedH > reqH)
                            widenedH = std::max(reqH, widenedH - (reachH - reqH) * 0.1);
                        if (widenedV > reqV)
                            widenedV = std::max(reqV, widenedV - (reachV - reqV) * 0.1);
                        if (widenedH <= reqH + 1e-9 && widenedV <= reqV + 1e-9)
                            break;
                    }
                    // The widening must not push the image past the size limit
                    // checked below; keep the requested coverage instead.
                    const auto widenedProj = static_cast<PanoramaShared::Projection>(
                        wproj >= 0 && wproj <= 2 ? wproj : 0);
                    if (PanoramaShared::DeriveOutputHeight(widenedProj, widenedH, widenedV,
                                                           opt.outputWidth ? opt.outputWidth : 8192u) > 65535u) {
                        widenedH = reqH;
                        widenedV = reqV;
                    }
                    if (widenedH > reqH + 1e-9 || widenedV > reqV + 1e-9) {
                        report["requestedCoverage"] = { { "horizontalCoverageDeg", reqH },
                                                        { "verticalCoverageDeg", reqV } };
                        report["realizedSweep"] = { { "horizontalCoverageDeg", widenedH },
                                                  { "verticalCoverageDeg", widenedV } };
                        logger::info("PanoramaStitch: widening domain to the realized sweep: "
                                     "yaw {} -> {} deg, pitch {} -> {} deg",
                                     reqH, widenedH, reqV, widenedV);
                        warn("DOMAIN_WIDENED_TO_REALIZED_SWEEP",
                             "the sweep covered more than the requested " +
                             std::to_string(static_cast<int>(reqH)) + " x " +
                             std::to_string(static_cast<int>(reqV)) +
                             " degrees; the output covers the validated realized sweep (" +
                             std::to_string(static_cast<int>(widenedH)) + " x " +
                             std::to_string(static_cast<int>(widenedV)) +
                             ") so no captured pixels are cropped");
                        plan.hCov = widenedH;
                        plan.vCov = widenedV;
                    }
                }
            }
            dom.hCov = plan.hCov;
            dom.vCov = plan.vCov;
            dom.yawCenterDeg = plan.centerYaw;   // world heading the sweep was centred on
            dom.centerPitchDeg = plan.centerPitch;
            int proj = opt.projection >= 0 ? opt.projection : plan.projection;
            if (proj < 0 || proj > 2)
                proj = 0;
            dom.projection = static_cast<PanoramaShared::Projection>(proj);
            report["projection"] = PanoramaShared::ProjectionName(dom.projection);
            report["domain"] = { { "horizontalCoverageDeg", dom.hCov },
                                 { "verticalCoverageDeg", dom.vCov },
                                 { "yawCenterDeg", dom.yawCenterDeg },
                                 { "centerPitchDeg", dom.centerPitchDeg } };
            {
                std::string derr;
                if (!PanoramaShared::ValidateDomain(dom.projection, dom.hCov, dom.vCov, derr)) {
                    report["domainError"] = std::string(PanoramaShared::ProjectionName(dom.projection)) +
                        " cannot represent " + std::to_string(dom.hCov) + " x " +
                        std::to_string(dom.vCov) + " degrees (rectilinear needs < 180 on both axes, "
                        "cylindrical < 180 vertically)";
                    finish(false, derr);
                    return;
                }
            }
            // ---- M2.9: exact output crop of the REQUESTED domain ----
            // The stitched domain is the validated widened one (overscan /
            // realized sweep). The user's output width applies to their
            // REQUESTED region (mandate §11: preserve requested output
            // resolution), so scale the render width so the requested box
            // lands at ~opt.outputWidth pixels, then crop the exact requested
            // angular boundaries out of the validated image. The crop is a
            // pure sub-image copy — zero resampling (mandate §11).
            const bool hasReq = plan.present && plan.hasRequested;
            const double reqH = hasReq ? plan.requestedHCov : dom.hCov;
            const double reqV = hasReq ? plan.requestedVCov : dom.vCov;
            const std::uint32_t wantW = opt.outputWidth ? opt.outputWidth : 8192u;
            if (hasReq && (reqH < dom.hCov - 1e-9 || reqV < dom.vCov - 1e-9)) {
                // Wider render so the cropped width == the user's request.
                // (Angular scale: cropW ~= W * reqH/dom.hCov for every
                // projection, so W = wantW * dom.hCov/reqH gives wantW.)
                const double scale = std::max(1.0, std::min(32.0, dom.hCov / reqH));
                const double widePx = std::clamp<double>(std::llround(wantW * scale), 1.0, 65535.0);
                dom.width = static_cast<std::uint32_t>(widePx);
            } else {
                dom.width = wantW;
            }
            dom.height = PanoramaShared::DeriveOutputHeight(dom.projection, dom.hCov, dom.vCov, dom.width);

            // Exact requested-boundary crop rectangle inside the widened
            // domain (identity when the plan carries no requested box or it
            // equals the domain).
            const PanoramaShared::ExactCrop crop =
                PanoramaShared::ComputeExactCrop(dom, reqH, reqV);

            // Memory inputs (spec 18), needed here to choose the edge-fill domain.
            std::uint64_t srcBytes = 0, maxFrame = 0;
            for (const auto& m : metas) {
                const std::uint64_t px = static_cast<std::uint64_t>(m.w) * m.h;
                srcBytes += px * 4;
                maxFrame = std::max(maxFrame, px);
            }
            srcBytes += maxFrame * (4 + 1 + 1);   // decode temp + overlay mask + id map
            const std::uint64_t avail = AvailablePhysicalBytes();
            std::uint64_t limit = static_cast<std::uint64_t>(opt.memoryLimitMB) * 1024ull * 1024ull;
            if (limit == 0) {
                limit = avail ? static_cast<std::uint64_t>(avail * 0.6) : (4ull << 30);
                limit = std::clamp<std::uint64_t>(limit, 1ull << 30, 16ull << 30);
            }
            auto wholePeakFor = [&](std::uint32_t a_w, std::uint32_t a_h) {
                const std::uint64_t px = static_cast<std::uint64_t>(a_w) * a_h;
                const std::uint64_t band = static_cast<std::uint64_t>(a_w) * kBandRows * 5 * 2;
                return std::max<std::uint64_t>(srcBytes + px * 5 + band, px * 6 + (64ull << 20));
            };

            auto reportDomain = [&]() {
                report["domain"] = { { "horizontalCoverageDeg", dom.hCov },
                                     { "verticalCoverageDeg", dom.vCov },
                                     { "yawCenterDeg", dom.yawCenterDeg },
                                     { "centerPitchDeg", dom.centerPitchDeg } };
                // M2.9: the EXPORTED geometry is the exact requested box.
                report["width"] = crop.width;
                report["height"] = crop.height;
                if (crop.cropped) {
                    report["stitchedDomain"] = { { "width", dom.width },
                                                 { "height", dom.height },
                                                 { "horizontalCoverageDeg", dom.hCov },
                                                 { "verticalCoverageDeg", dom.vCov } };
                    report["exactCrop"] = { { "x0", crop.x0 }, { "y0", crop.y0 },
                                            { "requestedHorizontalCoverageDeg", reqH },
                                            { "requestedVerticalCoverageDeg", reqV },
                                            { "deliveredHorizontalCoverageDeg", crop.deliveredHCovDeg },
                                            { "deliveredVerticalCoverageDeg", crop.deliveredVCovDeg },
                                            { "resampled", false } };
                }
            };
            if (dom.height == 0 || dom.width > 65535 || dom.height > 65535 ||
                crop.width == 0 || crop.height == 0 ||
                crop.width > 65535 || crop.height > 65535) {
                finish(false, "INVALID_OUTPUT_SIZE");
                return;
            }
            std::uint32_t W = dom.width, H = dom.height;
            // Only a complete sphere is tagged as a 360 photo; viewers would
            // wrap anything narrower around the viewer with black gaps.
            // M2.9: judged on the EXPORTED (requested) domain — a full-sphere
            // request crops to itself and still tags.
            auto isSphere = [&]() {
                const double outH = crop.cropped ? crop.deliveredHCovDeg : dom.hCov;
                const double outV = crop.cropped ? crop.deliveredVCovDeg : dom.vCov;
                return PanoramaImageWriter::CanTagSphere(container) &&
                       dom.projection == PanoramaShared::Projection::Equirectangular &&
                       outH >= 359.99 && outV >= 179.99;
            };
            bool sphereTag = isSphere();
            std::string sphereTagErr;
            std::uint64_t outPx = static_cast<std::uint64_t>(W) * H;   // stitched pixels (whole buffers)
            const std::uint32_t outW = crop.width, outH = crop.height;  // EXPORTED geometry (M2.9)
            reportDomain();
            report["frames"] = metas.size();

            // ---- §17 resolution: output vs source angular density ----
            {
                double fxSum = 0.0;
                for (const auto& m : metas) fxSum += m.fx;
                const double srcPxPerDeg = (fxSum / metas.size()) * PanoramaShared::kD2R;
                // M2.9: judge the EXPORTED (requested) region's density —
                // the overscan fringe is not part of the user's output.
                const double effW = crop.cropped ? crop.width : W;
                const double effHCov = crop.cropped ? crop.deliveredHCovDeg : dom.hCov;
                double outPxPerDeg = effW / effHCov;
                if (dom.projection == PanoramaShared::Projection::Rectilinear)
                    outPxPerDeg = (effW / (2.0 * std::tan(effHCov * 0.5 * PanoramaShared::kD2R))) *
                                  PanoramaShared::kD2R;
                const double ratio = outPxPerDeg / std::max(1e-9, srcPxPerDeg);
                report["resolution"] = { { "sourcePxPerDeg", srcPxPerDeg },
                                         { "outputPxPerDeg", outPxPerDeg },
                                         { "outputToSourceRatio", ratio } };
                if (ratio > 1.25)
                    warn("OUTPUT_EXCEEDS_SOURCE_RESOLUTION",
                         "output samples " + std::to_string(ratio) +
                         "x the source angular density; the extra pixels add no captured detail (spec 17)");
            }

            // ================= 2. Memory estimate (§18) =================
            // Whole in-memory mode when it fits (coverage validation needs the
            // complete stitched image + coverage mask); streamed otherwise.
            const std::uint64_t bandBytes = static_cast<std::uint64_t>(W) * kBandRows * 5 * 2;
            const std::uint64_t streamPeak = srcBytes + bandBytes;
            const std::uint64_t wholePeak = wholePeakFor(W, H);
            const bool wholeMode = wholePeak <= limit;
            report["memory"] = { { "limitMB", limit / kMiB },
                                 { "availablePhysicalMB", avail / kMiB },
                                 { "sourcesMB", srcBytes / kMiB },
                                 { "estimatedPeakMB", (wholeMode ? wholePeak : streamPeak) / kMiB },
                                 { "mode", wholeMode ? "whole" : "streamed" } };
            if (streamPeak > limit) {
                report["memory"]["requiredMB"] = streamPeak / kMiB;
                finish(false, "MEMORY_LIMIT_EXCEEDED");
                return;
            }
            logger::info("PanoramaStitch: {} frames -> {}x{} {} ({} mode, est. peak {} MiB, limit {} MiB)",
                         metas.size(), W, H, PanoramaShared::ProjectionName(dom.projection),
                         wholeMode ? "whole" : "streamed",
                         static_cast<int>((wholeMode ? wholePeak : streamPeak) / kMiB),
                         static_cast<int>(limit / kMiB));

            // ================= 3. Decode + shared pre-stage =================
            const auto tLoad = Clock::now();
            std::vector<std::vector<std::uint8_t>> owned(metas.size());
            std::vector<PanoramaShared::SourceFrame> frames(metas.size());
            for (std::size_t i = 0; i < metas.size(); ++i) {
                if (isCancelled()) { finish(false, "CANCELLED"); return; }
                SetStatus("Loading frame " + std::to_string(i + 1) + "/" + std::to_string(metas.size()),
                          15.0 * i / metas.size());
                std::uint32_t w = 0, h = 0;
                std::string err;
                if (!LoadPngBGRA(metas[i].png, owned[i], w, h, err)) {
                    report["failedFrame"] = U8(metas[i].png);
                    report["decodeError"] = err;
                    finish(false, "SOURCE_DECODE_FAILED");
                    return;
                }
                if (w != metas[i].w || h != metas[i].h) {
                    report["failedFrame"] = U8(metas[i].png);
                    finish(false, "SOURCE_SIZE_MISMATCH");
                    return;
                }
                auto& f = frames[i];
                f.width = w;
                f.height = h;
                std::copy(std::begin(metas[i].rot), std::end(metas[i].rot), f.rotation);
                f.fx = metas[i].fx; f.fy = metas[i].fy;
                f.cx = metas[i].cx; f.cy = metas[i].cy;
                f.bgra = owned[i].data();
            }
            report["timings"]["loadMs"] = MsSince(tLoad);

            SetStatus("Preparing sources (overlay mask, exposure gains)", 15.0);
            const auto tPrep = Clock::now();
            auto prepared = std::make_unique<PanoramaShared::PreparedSources>();
            {
                std::string err;
                if (!PanoramaShared::PrepareSources(frames, 0.25, true, dom, *prepared, err, isCancelled)) {
                    finish(false, err);
                    return;
                }
            }
            report["timings"]["prepareMs"] = MsSince(tPrep);
            report["frameGains"] = prepared->gains;
            report["overlayMaskedPixels"] = prepared->overlayMaskedPixels;
            const std::uint64_t overlayMasked = prepared->overlayMaskedPixels;
            if (prepared->overlayMaskedPixels > 0)
                warn("STATIC_OVERLAY_MASKED",
                     std::to_string(prepared->overlayMaskedPixels) +
                     " source pixels were identical in every frame and were ignored (overlay on "
                     "top of the game, spec 12.4.5)");

            // ================= 4. Stitch (backend + fallback) =================
            double reach = 90.0;
            if (plan.present && plan.vfov > 0.0)
                reach = std::min(90.0, plan.maxAbsPitch + plan.vfov * 0.5);
            const Classifier classifier(dom, reach, dom.hCov, dom.vCov);
            CoverageStats stats;

            // ---- M2.7 GCPA: the validation region is the REQUESTED domain ----
            // A second pass classifies uncovered pixels against the user's
            // exact requested box (the acquisition/overscan fringe outside it
            // is not part of the acceptance criterion, mandate §9). The
            // verdict below uses ONLY these requested-region stats.
            const Classifier classifierReq(dom, reach, reqH, reqV);
            CoverageStats reqStats;
            // M2.9: uncovered count of the EXPORTED pixels — the exact
            // requested box (crop rect) only. Fringe gaps outside the crop
            // never reach the export and must not fail it (the classifierReq
            // angular check is approximate at the boundary; this count is
            // exact by construction).
            std::uint64_t exportedUncovered = 0;

            std::vector<std::uint8_t> wholeBGRA, wholeCov;
            std::unique_ptr<PanoramaImageWriter> panoWriter;
            std::string sinkErr;
            std::atomic<bool> stitchingGpu{ false };

            auto sink = [&](std::uint32_t y0, std::uint32_t rows, const std::uint8_t* b,
                            const std::uint8_t* c) -> bool {
                classifier.Band(y0, rows, c, stats);
                if (hasReq)
                    classifierReq.Band(y0, rows, c, reqStats);
                // M2.9: exact exported-pixel coverage — the crop rect.
                const std::uint32_t yEnd = std::min(y0 + rows, crop.y0 + outH);
                for (std::uint32_t y = (y0 > crop.y0 ? y0 : crop.y0); y < yEnd; ++y) {
                    const std::uint8_t* row = c + static_cast<std::size_t>(y - y0) * W + crop.x0;
                    for (std::uint32_t x = 0; x < outW; ++x)
                        if (!row[x])
                            ++exportedUncovered;
                }
                if (wholeMode) {
                    std::memcpy(wholeBGRA.data() + static_cast<std::size_t>(y0) * W * 4, b,
                                static_cast<std::size_t>(rows) * W * 4);
                    std::memcpy(wholeCov.data() + static_cast<std::size_t>(y0) * W, c,
                                static_cast<std::size_t>(rows) * W);
                    return true;
                }
                // M2.9 streamed mode: crop the exact requested box on the
                // fly. Rows outside [crop.y0, crop.y0+outH) are skipped;
                // kept rows are handed to the writer as an offset pointer
                // with the FULL row stride (WriteRows reads width*bpp from
                // each stride-sized row), so no copy, no resampling.
                const std::uint32_t bandYEnd = y0 + rows;
                if (bandYEnd <= crop.y0 || y0 >= crop.y0 + outH)
                    return true;   // band entirely outside the crop
                const std::uint32_t skip = y0 > crop.y0 ? 0u : crop.y0 - y0;
                const std::uint32_t inY0 = y0 + skip;   // first kept row in band coords
                const std::uint32_t kept = std::min(rows - skip, (crop.y0 + outH) - inY0);
                return panoWriter->WriteRows(b + static_cast<std::size_t>(skip) * W * 4
                                                 + static_cast<std::size_t>(crop.x0) * 4,
                                             kept, W * 4, sinkErr);
            };
            auto progress = [&](double f) {
                SetStatus(std::string("Stitching (") + (stitchingGpu ? "GPU" : "CPU") + ") " +
                          std::to_string(static_cast<int>(f * 100.0)) + "%",
                          20.0 + f * (wholeMode ? 55.0 : 75.0));
            };
            // Fresh outputs per attempt (a failed GPU attempt may have
            // written some rows already).
            auto beginAttempt = [&]() -> bool {
                stats = CoverageStats{};
                reqStats = CoverageStats{};
                exportedUncovered = 0;
                if (wholeMode) {
                    wholeBGRA.assign(outPx * 4, 0);
                    wholeCov.assign(outPx, 0);
                    return true;
                }
                panoWriter = std::make_unique<PanoramaImageWriter>();
                if (sphereTag)
                    panoWriter->RequestSphereTag();
                // M2.9: the file carries the EXPORTED geometry (exact
                // requested box), even though the stitch domain is wider.
                if (!panoWriter->Open(panoPath.wstring(), outW, outH, container, false, opt.jpgQuality, sinkErr))
                    return false;
                return true;
            };
            auto abortAttempt = [&]() {
                if (panoWriter) panoWriter->Abort();
            };

            const unsigned threads = ThreadBudget(opt.threadBudget);
            auto runGpu = [&]() {
                Attempt a;
                PanoramaGPUStitcher::Input gin;
                gin.horizontalCoverageDeg = dom.hCov;
                gin.verticalCoverageDeg = dom.vCov;
                gin.yawCenterDeg = dom.yawCenterDeg;
                gin.centerPitchDeg = dom.centerPitchDeg;
                gin.outputWidth = W;
                gin.outputHeight = H;
                gin.projection = dom.projection;
                gin.bandRows = kBandRows;
                gin.prepared = prepared.get();
                gin.isCancelled = isCancelled;
                gin.progress = progress;
                stitchingGpu = true;
                const auto r = PanoramaGPUStitcher::Stitch(gin, sink);
                a.success = r.success;
                a.error = r.error;
                a.detail = r.detail;
                a.adapter = r.adapterName;
                a.uncovered = r.uncoveredPixels;
                a.timeMs = r.processingTimeMs;
                a.dispatches = r.dispatches;
                return a;
            };
            auto runCpu = [&]() {
                Attempt a;
                PanoramaCPUStitcher::Input cin;
                cin.horizontalCoverageDeg = dom.hCov;
                cin.verticalCoverageDeg = dom.vCov;
                cin.yawCenterDeg = dom.yawCenterDeg;
                cin.centerPitchDeg = dom.centerPitchDeg;
                cin.outputWidth = W;
                cin.outputHeight = H;
                cin.projection = dom.projection;
                cin.bandRows = kBandRows;
                cin.threadBudget = threads;
                cin.prepared = prepared.get();
                cin.isCancelled = isCancelled;
                cin.progress = progress;
                stitchingGpu = false;
                const auto r = PanoramaCPUStitcher::Stitch(cin, sink);
                a.success = r.success;
                a.error = r.error;
                a.uncovered = r.uncoveredPixels;
                a.timeMs = r.processingTimeMs;
                return a;
            };

            Attempt used;
            std::string backendName;
            const bool tryGpu = opt.backend != Backend::CPU;
            if (tryGpu) {
                if (!beginAttempt()) {
                    report["writeError"] = sinkErr;
                    finish(false, "OUTPUT_WRITE_FAILED");
                    return;
                }
                used = runGpu();
                backendName = "gpu";
                if (!used.success) {
                    abortAttempt();
                    if (used.error == "CANCELLED") { finish(false, "CANCELLED"); return; }
                    if (used.error == "SINK_ABORTED") {
                        report["writeError"] = sinkErr;
                        finish(false, "OUTPUT_WRITE_FAILED");
                        return;
                    }
                    report["gpuFailure"] = { { "error", used.error }, { "detail", used.detail } };
                    if (opt.backend == Backend::GPU) {
                        finish(false, used.error.empty() ? "GPU_PROCESSING_FAILED" : used.error);
                        return;
                    }
                    // §16.3: log the failure and fall back to the CPU reference.
                    warn("GPU_FALLBACK", "GPU stitch failed (" + used.error + ": " + used.detail +
                                         "); falling back to the CPU backend");
                }
            }
            if (!tryGpu || !used.success) {
                if (!beginAttempt()) {
                    report["writeError"] = sinkErr;
                    finish(false, "OUTPUT_WRITE_FAILED");
                    return;
                }
                used = runCpu();
                backendName = tryGpu ? "cpu (gpu fallback)" : "cpu";
                if (!used.success) {
                    abortAttempt();
                    if (used.error == "SINK_ABORTED") {
                        report["writeError"] = sinkErr;
                        finish(false, "OUTPUT_WRITE_FAILED");
                        return;
                    }
                    finish(false, used.error.empty() ? "STITCH_FAILED" : used.error);
                    return;
                }
            }
            report["backend"] = backendName;
            if (!used.adapter.empty())
                report["gpuAdapter"] = used.adapter;
            if (used.dispatches)
                report["gpuDispatches"] = used.dispatches;
            report["timings"]["stitchMs"] = used.timeMs;

            // Sources are no longer needed: release before edge fill (§18).
            prepared.reset();
            for (auto& v : owned) { std::vector<std::uint8_t>().swap(v); }
            frames.clear();

            // Streamed outputs are complete once the last band is written.
            const auto tEnc = Clock::now();
            if (!wholeMode) {
                SetStatus("Finishing " + U8(panoPath.filename()), 95.0);
                if (!panoWriter->Commit(sinkErr)) {
                    report["writeError"] = sinkErr;
                    finish(false, "OUTPUT_WRITE_FAILED");
                    return;
                }
                sphereTagErr = panoWriter->SphereTagError();
            }

            // ================= 5. Coverage report (§14.2.5.1-2, M2.6/M2.7) =================
            auto reportCoverage = [&]() {
                json cov;
                cov["uncoveredPixels"] = stats.uncovered;
                cov["uncoveredPercent"] = 100.0 * double(stats.uncovered) / double(outPx);
                cov["expectedPixels"] = stats.Expected();
                cov["expectedOutsideFootprint"] = stats.expectedFootprint;
                cov["expectedBeyondPitchReach"] = stats.expectedPole;
                cov["unexpectedPixels"] = stats.unexpected;
                if (stats.uncovered)
                    cov["boundingBox"] = { stats.bx0, stats.by0, stats.bx1, stats.by1 };
                if (stats.unexpected) {
                    cov["probableCause"] = overlayMasked > 0
                        ? "static overlay masked in every frame (a window or overlay on top of the game, spec 12.4.5)"
                        : "gap between captured frames (planning, capture or calibration problem)";
                    warn("UNEXPECTED_UNCOVERED",
                         std::to_string(stats.unexpected) + " uncovered output pixels are not explained "
                         "by the plan; probable cause: " + cov["probableCause"].get<std::string>());
                }
                // M2.7 GCPA: the acceptance region is the REQUESTED domain.
                if (hasReq) {
                    cov["validationRegion"] = "requested";
                    cov["requestedHorizontalCoverageDeg"] = reqH;
                    cov["requestedVerticalCoverageDeg"] = reqV;
                    cov["requestedUncoveredPixels"] = reqStats.uncovered;
                    cov["requestedUnexpectedPixels"] = reqStats.unexpected;
                    cov["requestedUncoveredPercent"] =
                        100.0 * double(reqStats.uncovered) /
                        std::max<std::uint64_t>(1, outPx);   // of the full output; see requestedCoveragePercent
                    // Exact percent within the requested region: the crop
                    // keeps exactly the requested-box pixels, so its pixel
                    // count IS the requested-region total (M2.9).
                    const std::uint64_t reqPx = hasReq
                        ? static_cast<std::uint64_t>(crop.width) * crop.height
                        : outPx;
                    cov["requestedCoveragePercent"] =
                        100.0 * (1.0 - double(reqStats.uncovered) / double(reqPx));
                } else {
                    cov["validationRegion"] = "full-output";
                }
                report["coverage"] = cov;
                logger::info("PanoramaStitch: uncovered {} px ({:.4f}%), expected {}, unexpected {}{}",
                             stats.uncovered, 100.0 * double(stats.uncovered) / double(outPx),
                             stats.Expected(), stats.unexpected,
                             hasReq ? "; requested-region uncovered: " +
                                      std::to_string(reqStats.uncovered) : "");
            };
            reportCoverage();

            // ---- M2.9: crop the whole-mode buffers to the exact requested box ----
            // Pure in-place sub-image copy (memmove per row); no resampling.
            // After this, wholeBGRA/wholeCov are outW x outH and describe the
            // EXPORTED image exactly.
            if (wholeMode && crop.cropped) {
                const std::uint32_t srcStride = W, dstStride = outW;
                for (std::uint32_t y = 0; y < outH; ++y) {
                    const std::size_t src = static_cast<std::size_t>(y + crop.y0) * srcStride + crop.x0;
                    const std::size_t dst = static_cast<std::size_t>(y) * dstStride;
                    if (src != dst) {
                        std::memmove(wholeBGRA.data() + dst * 4, wholeBGRA.data() + src * 4,
                                     static_cast<std::size_t>(outW) * 4);
                        std::memmove(wholeCov.data() + dst, wholeCov.data() + src, outW);
                    }
                }
                wholeBGRA.resize(static_cast<std::size_t>(outW) * outH * 4);
                wholeCov.resize(static_cast<std::size_t>(outW) * outH);
                if (crop.width != wantW)
                    warn("OUTPUT_WIDTH_ADJUSTED",
                         "the requested " + std::to_string(wantW) +
                         " px output width landed on " + std::to_string(outW) +
                         " px: the crop keeps whole pixels whose centres lie inside the "
                         "requested angular boundaries (no resampling)");
            }

            // ---- M2.6 GCPA: coverage-mask diagnostic export (whole mode) ----
            // 8-bit PNG, 255 = valid captured contribution, 0 = none. Pure
            // geometry (the band coverage byte), never brightness. Exported
            // at the OUTPUT geometry (post-crop), matching the image file.
            if (wholeMode) {
                SetStatus("Writing coverage mask", 93.0);
                std::string merr;
                const fs::path maskPath = diag / L"CoverageMask.png";
                if (!WriteWholeImage(maskPath, wholeCov.data(), outW, outH,
                                     PanoramaImageWriter::Format::Gray8, merr))
                    warn("COVERAGE_MASK_WRITE_FAILED", merr);
            }

            // ================= 6. Coverage validation (M2: no synthetic fill) =================
            // EdgeFill was removed (M2.2): every exported pixel must come from
            // captured imagery. Any uncovered pixel is reported below (stage 8)
            // as an explicit incomplete-coverage failure. No fill stage exists.

            // ================= 7. Encode (whole mode) =================
            if (wholeMode) {
                SetStatus("Encoding " + U8(panoPath.filename()), 92.0);
                std::string werr;
                // M2.9: encode the cropped (exact requested box) buffers.
                if (!WriteWholeImage(panoPath, wholeBGRA.data(), outW, outH,
                                     PanoramaImageWriter::Format::BGRA32, werr, container,
                                     opt.jpgQuality, sphereTag, &sphereTagErr)) {
                    report["writeError"] = werr;
                    finish(false, "OUTPUT_WRITE_FAILED");
                    return;
                }
            }
            report["timings"]["encodeMs"] = MsSince(tEnc);
            if (!sphereTagErr.empty())
                warn("SPHERE_TAG_FAILED",
                     "the panorama was saved, but without the 360 photo tag: " + sphereTagErr);

            // ================= 8. Coverage verdict (M2.7/M2.9 GCPA) =================
            // Acceptance criterion (mandate §9): InvalidOutputPixels = 0
            // among the EXPORTED pixels — counted exactly over the crop
            // rectangle (the requested box), which by construction is the
            // exported image. No synthetic fill exists: any uncovered
            // exported pixel is an explicit failure. The capture stage has
            // already run its bounded in-session recovery (predicted gaps →
            // targeted re-captures while the freeze held); a gap that survives
            // to here means recovery was exhausted or refused (see
            // Diagnostics\CoveragePrediction.json).
            const std::uint64_t remaining = exportedUncovered;
            // M2.9: the crop keeps exactly the requested-box pixels, so the
            // exported image has outW*outH pixels — that IS the requested
            // region's total.
            const std::uint64_t requestedTotal =
                static_cast<std::uint64_t>(outW) * outH;
            report["remainingUncoveredPixels"] = remaining;
            report["imageType"] = util::wstring_to_utf8(std::wstring(PanoramaImageWriter::Extension(container) + 1));
            report["imagePath"] = U8(panoPath);
            report["metadataPath"] = U8(metaPath);
            if (remaining > 0 && !PanoramaImageWriter::HasAlpha(container))
                warn("COVERAGE_LOST_IN_FORMAT",
                     std::to_string(remaining) + " uncovered pixels are written black: " +
                     report["imageType"].get<std::string>() +
                     " has no alpha channel (spec 22); use png or tif to keep coverage");

            // ---- §24 metadata next to the image (schemaVersion 1.0) ----
            auto writeMetadata = [&]() {
                json m;
                m["schemaVersion"] = "1.0";
                m["generator"] = "PrintscreenV5";
                m["image"] = U8(panoPath.filename());
                // M2.9: the metadata describes the EXPORTED image = the exact
                // requested box (delivered extents within one pixel step of
                // the request; see coverage.requested* below).
                const double outHCov = crop.cropped ? crop.deliveredHCovDeg : dom.hCov;
                const double outVCov = crop.cropped ? crop.deliveredVCovDeg : dom.vCov;
                const double latMax = dom.centerPitchDeg + outVCov * 0.5;
                m["panorama"] = {
                    { "projection", PanoramaShared::ProjectionName(dom.projection) },
                    { "width", outW }, { "height", outH },
                    { "horizontalCoverageDegrees", outHCov },
                    { "verticalCoverageDegrees", outVCov },
                    { "longitudeMinDegrees", -outHCov * 0.5 },
                    { "longitudeMaxDegrees", outHCov * 0.5 },
                    { "latitudeMinDegrees", latMax - outVCov },
                    { "latitudeMaxDegrees", latMax },
                    { "centerYawDegrees", dom.yawCenterDeg },
                    { "centerPitchDegrees", dom.centerPitchDeg },
                    { "coordinateConvention",
                      "longitude relative to the panorama centre (0 = image centre = the camera "
                      "heading when the capture started); centerYawDegrees is that heading in world "
                      "yaw, clockwise; latitude up-positive" },
                    { "sphereTagEmbedded", sphereTag && sphereTagErr.empty() },
                    { "alphaMeansCoverage", PanoramaImageWriter::HasAlpha(container) }
                };
                const FrameMeta& f0 = metas.front();
                const bool allFrozen = std::all_of(metas.begin(), metas.end(),
                    [](const FrameMeta& fm) { return fm.simulationFrozen; });
                json cap = {
                    { "sourceImageCount", metas.size() },
                    { "sourceWidth", f0.w }, { "sourceHeight", f0.h },
                    { "requestedCameraFOV", opt.requestedCameraFOV },
                    { "effectiveHorizontalFOV", f0.hfovDeg > 0 ? f0.hfovDeg : plan.hfov },
                    { "effectiveVerticalFOV", f0.vfovDeg > 0 ? f0.vfovDeg : plan.vfov },
                    { "minimumOverlap", plan.minOverlap },
                    { "simulationFrozen", allFrozen },
                    { "fixedOpticalCenter", true }
                };
                // M2.10: planned vs actual image count and capture duration,
                // from the per-frame timestamps the capture stage recorded.
                if (plan.captures.size() > 0)
                    cap["plannedImageCount"] = plan.captures.size();
                if (plan.present) {
                    long long tsMin = LLONG_MAX, tsMax = LLONG_MIN;
                    for (const auto& fm : metas) {
                        if (fm.timestampMs == 0)
                            continue;
                        tsMin = std::min(tsMin, fm.timestampMs);
                        tsMax = std::max(tsMax, fm.timestampMs);
                    }
                    if (tsMin <= tsMax)
                        cap["captureDurationMs"] = tsMax - tsMin;
                }
                if (f0.hasPose)
                    cap["cameraPosition"] = { f0.pos[0], f0.pos[1], f0.pos[2] };
                m["capture"] = cap;
                json ori = { { "reference", "initialCamera" }, { "quaternionOrder", "xyzw" } };
                if (f0.hasPose)
                    ori["firstFrameQuaternion"] = { f0.quat[0], f0.quat[1], f0.quat[2], f0.quat[3] };
                m["orientation"] = ori;
                bool allHidden = true, known = true;
                for (const auto& fm : metas) {
                    known = known && fm.showMenusKnown;
                    allHidden = allHidden && fm.showMenusKnown && !fm.showMenus;
                }
                m["ui"] = { { "hudSuppressed", true }, { "mechanism", "showMenus" },
                            { "allFramesVerifiedHidden", known && allHidden } };
                const json& cv = report["coverage"];
                m["processing"] = {
                    { "backend", report.value("backend", std::string()) },
                    { "blending", "feather (linear light)" },
                    { "uncoveredPixelCount", cv.value("uncoveredPixels", 0ull) },
                    { "uncoveredPercent", cv.value("uncoveredPercent", 0.0) },
                    { "uncoveredExpectedPixelCount", cv.value("expectedPixels", 0ull) },
                    { "uncoveredUnexpectedPixelCount", cv.value("unexpectedPixels", 0ull) },
                    { "remainingUncoveredPixelCount", remaining },
                    { "durationsMs", report.value("timings", json::object()) }
                };
                m["coverage"] = {
                    { "method", "overscan" },
                    { "syntheticFillUsed", false },
                    { "validationPassed", remaining == 0 },
                    { "uncoveredPixelCount", remaining },
                    // M2.10 GCPA fields (mandate §12):
                    { "requestedHorizontalFOV", hasReq ? reqH : dom.hCov },
                    { "requestedVerticalFOV", hasReq ? reqV : dom.vCov },
                    { "acquisitionHorizontalFOV", dom.hCov },
                    { "acquisitionVerticalFOV", dom.vCov },
                    { "overscanMarginDeg", { { "h", plan.overscanMarginH },
                                             { "v", plan.overscanMarginV } } },
                    { "coveragePercent",
                      100.0 * (1.0 - double(remaining) / double(requestedTotal)) },
                    { "invalidOutputPixels", remaining },
                    { "coverageValidationPassed", remaining == 0 },
                    // M2.9/M2.10: delivered vs requested output geometry.
                    { "requestedOutputWidthPx", wantW },
                    { "deliveredOutputWidthPx", outW },
                    { "deliveredOutputHeightPx", outH },
                    { "outputResampled", false }
                };
                // M2.10: the run's failure reason, when this metadata is
                // written on a failed (incomplete-coverage) export.
                if (remaining > 0)
                    m["coverage"]["failureReason"] = "INCOMPLETE_COVERAGE";
                // Recovery evidence (capture stage wrote the prediction).
                if (fs::exists(diag / L"CoveragePrediction.json")) {
                    std::ifstream pf(diag / L"CoveragePrediction.json", std::ios::binary);
                    std::stringstream ss;
                    ss << pf.rdbuf();
                    json pd = json::parse(ss.str(), nullptr, false);
                    if (!pd.is_discarded()) {
                        json& covRef = m["coverage"];
                        covRef["additionalCaptureCount"] =
                            pd.value("totalFrames", 0ull) - pd.value("plannedFrames", 0ull);
                        covRef["recoveryAttempts"] = pd.value("recoveryAttempts", 0);
                        covRef["predictedDomainCovered"] =
                            pd.value("predictedDomainCovered", false);
                    }
                }
                json codes = json::array();
                for (const auto& w : warnings)
                    codes.push_back(w.value("code", std::string()));
                m["warnings"] = codes;
                std::ofstream mf(metaPath, std::ios::binary | std::ios::trunc);
                mf << m.dump(2, ' ', false, json::error_handler_t::replace);
                if (!mf)
                    warn("METADATA_WRITE_FAILED", U8(metaPath));
            };
            if (remaining > 0) {
                const std::string text = std::to_string(remaining) +
                    (hasReq ? " pixels of the REQUESTED region remain uncovered"
                            : " output pixels remain uncovered") +
                    " (written with alpha 0)";
                report["coverageVerdict"] = (hasReq ? reqStats : stats).unexpected > 0
                    ? "incomplete (unexpected gaps)"
                    : "incomplete (gaps at the coverage boundary)";
                warn("INCOMPLETE_COVERAGE", text);
                writeMetadata();
                finish(false, "INCOMPLETE_COVERAGE");
                return;
            }
            report["coverageVerdict"] = "complete";
            writeMetadata();
            finish(true, "");
        } catch (const std::bad_alloc&) {
            finish(false, "OUT_OF_MEMORY");
        } catch (const std::exception& e) {
            report["exception"] = e.what();
            finish(false, "INTERNAL_ERROR");
        } catch (...) {
            finish(false, "INTERNAL_ERROR");
        }
    }).detach();

    return true;
}

PanoramaStitchService::Progress PanoramaStitchService::Poll()
{
    std::lock_guard lk(g_state.mtx);
    Progress p;
    p.running = g_state.running;
    p.succeeded = g_state.succeeded;
    p.error = g_state.error;
    p.resultJson = g_state.resultJson;
    p.status = g_state.status;
    p.percent = g_state.percent;
    return p;
}

bool PanoramaStitchService::IsRunning()
{
    std::lock_guard lk(g_state.mtx);
    return g_state.running;
}

bool PanoramaStitchService::Cancel()
{
    std::lock_guard lk(g_state.mtx);
    if (!g_state.running || !g_state.token)
        return false;
    g_state.token->Cancel();
    return true;
}
