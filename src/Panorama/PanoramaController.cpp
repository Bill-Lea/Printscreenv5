#include "PCH.h"
#include "Panorama/PanoramaController.h"
#include "Panorama/PanoramaCapture.h"
#include "Panorama/PanoramaStitchService.h"
#include "Panorama/PanoramaStitchShared.h"
#include "Panorama/PanoramaImageWriter.h"
#include "capture/CancellationToken.h"
#include "stringutils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include <nlohmann/json.hpp>

// ============================================================
// PanoramaController — implementation. See the header for the
// pipeline and naming. Engine work happens inside PanoramaCapture
// (marshalled to the game thread there); this file only drives
// the stages from its own worker thread.
// ============================================================

namespace
{
    using json = nlohmann::json;
    namespace fs = std::filesystem;

    struct State
    {
        std::mutex             mtx;
        std::atomic<bool>      busy{ false };
        std::atomic<bool>      ownsCamera{ false };
        std::atomic<float>     progress{ 0.0f };
        std::atomic<int>       imageCount{ 0 };
        std::atomic<int>       capturedCount{ 0 };
        std::string            status = "Idle";
        CancellationToken::Ptr token;
    };
    State g;

    void SetStatus(const std::string& a_state, const std::string& a_detail = {})
    {
        std::lock_guard lk(g.mtx);
        g.status = a_detail.empty() ? a_state : a_state + ": " + a_detail;
    }

    std::string U8(const fs::path& a_p) { return util::wstring_to_utf8(a_p.wstring()); }

    std::string Lower(std::string s)
    {
        for (auto& c : s)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    // Notes that describe the run but do not affect the image: listed in the
    // payload and metadata, but they do not turn a success into
    // "success with warnings" (spec 21.2 reserves that for results such as
    // INCOMPLETE_COVERAGE with expected holes or an edge-fill problem).
    // DOMAIN_WIDENED_TO_REALIZED_SWEEP is normal for a partial panorama.
    bool IsInformational(const std::string& a_code)
    {
        return a_code == "OUTPUT_EXCEEDS_SOURCE_RESOLUTION" || a_code == "GPU_FALLBACK" ||
               a_code == "DOMAIN_WIDENED_TO_REALIZED_SWEEP";
    }

    // Remove a directory tree we created; never throws.
    void RemoveTree(const fs::path& a_p, const char* a_why)
    {
        std::error_code ec;
        const auto n = fs::remove_all(a_p, ec);
        if (ec)
            logger::warn("PanoramaController: could not remove {} ({}): {}", U8(a_p), a_why, ec.message());
        else
            logger::info("PanoramaController: removed {} ({} entries, {})", U8(a_p), n, a_why);
    }
}

std::wstring PanoramaController::MakeTimestampName()
{
    const auto now = std::chrono::system_clock::now();
    const auto tt = std::chrono::system_clock::to_time_t(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    std::tm tm{};
    localtime_s(&tm, &tt);
    wchar_t buf[64];
    swprintf_s(buf, L"Panorama_%04d%02d%02d_%02d%02d%02d_%03d",
               tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
               tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms.count()));
    return buf;
}

std::string PanoramaController::Start(const Request& a_req, std::uint32_t a_sequence, CompletionFn a_done)
{
    // ---------------- synchronous validation (§21.4: explicit rejection) ----------------
    const std::string type = Lower(a_req.imageType);
    PanoramaImageWriter::Container container{};
    if (!PanoramaImageWriter::ParseContainer(type, container))
        return "Error: UNSUPPORTED_IMAGE_FORMAT: '" + a_req.imageType +
               "' (panoramas support PNG, JPG, TIF and BMP; animated formats are not supported)";
    if (a_req.rootPath.empty())
        return "Error: INVALID_OUTPUT_PATH: no screenshot folder configured";
    {
        std::error_code ec;
        if (!fs::is_directory(a_req.rootPath, ec))
            return "Error: INVALID_OUTPUT_PATH: folder does not exist: " + util::wstring_to_utf8(a_req.rootPath);
    }
    if (!(a_req.horizontalCoverage > 0.0) || a_req.horizontalCoverage > 360.0 ||
        !(a_req.verticalCoverage > 0.0) || a_req.verticalCoverage > 180.0)
        return "Error: INVALID_REQUEST: coverage must be 1-360 x 1-180 degrees";
    if (a_req.minimumOverlapPercent < 10.0 || a_req.minimumOverlapPercent > 90.0)
        return "Error: INVALID_REQUEST: minimum overlap must be 10-90 percent";
    if (a_req.outputWidth < 512 || a_req.outputWidth > 32768)
        return "Error: INVALID_REQUEST: output width must be 512-32768 pixels";
    if (a_req.projection < 0 || a_req.projection > 2)
        return "Error: UNSUPPORTED_PROJECTION: " + std::to_string(a_req.projection);
    {
        std::string err;
        if (!PanoramaShared::ValidateDomain(static_cast<PanoramaShared::Projection>(a_req.projection),
                                            a_req.horizontalCoverage, a_req.verticalCoverage, err))
            return std::string("Error: UNSUPPORTED_PROJECTION: ") +
                   PanoramaShared::ProjectionName(static_cast<PanoramaShared::Projection>(a_req.projection)) +
                   " needs less than 180 degrees" +
                   (a_req.projection == 2 ? " on both axes" : " vertically");
    }

    // ---------------- single panorama at a time (§20) ----------------
    bool expected = false;
    if (!g.busy.compare_exchange_strong(expected, true))
        return "Error: BUSY: a panorama is already in progress";
    if (PanoramaCapture::IsRunning() || PanoramaStitchService::IsRunning()) {
        g.busy = false;
        return "Error: BUSY: a panorama capture or stitch is already running";
    }

    auto token = std::make_shared<CancellationToken>();
    {
        std::lock_guard lk(g.mtx);
        g.token = token;
        g.status = "Validating";
    }
    g.ownsCamera = true;   // from now until the capture stage has restored camera + UI
    g.progress = 0.0f;
    g.imageCount = 0;
    g.capturedCount = 0;

    std::thread([req = a_req, seq = a_sequence, done = std::move(a_done), token, container, type]() {
        const auto t0 = std::chrono::steady_clock::now();
        json payload;
        json warnings = json::array();
        payload["seq"] = seq;
        // Deprecated (M2.2): edge fill was removed. These fields are kept
        // for event-consumer compatibility and are always false.
        payload["edgeFillRequested"] = false;
        payload["edgeFillApplied"] = false;

        fs::path dir;
        bool removeDirOnExit = false;

        auto complete = [&](int status, const std::string& message, const std::string& error = {}) {
            static const char* kNames[] = { "success", "cancelled", "error", "success_with_warnings" };
            payload["status"] = kNames[std::clamp(status, 0, 3)];
            payload["message"] = message;
            if (!error.empty())
                payload["error"] = error;
            payload["warnings"] = warnings;
            payload["elapsedSeconds"] =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (removeDirOnExit && !dir.empty())
                RemoveTree(dir, status == 1 ? "cancelled run" : "empty failed run");
            g.ownsCamera = false;
            {
                std::lock_guard lk(g.mtx);
                g.status = std::string(status == 1 ? "Cancelled" : status == 2 ? "Failed" : "Completed") +
                           (message.empty() ? "" : ": " + message);
                g.token.reset();
            }
            if (status != 2 && status != 1)
                g.progress = 1.0f;
            logger::info("PanoramaController: #{} finished: {} {}", seq, kNames[std::clamp(status, 0, 3)], message);
            g.busy = false;   // before the callback, so a handler may start the next panorama
            if (done) {
                try {
                    done(status, payload.dump(-1, ' ', false, json::error_handler_t::replace));
                } catch (...) {
                }
            }
        };

        try {
            // ---------------- folder: Panorama_YYYYMMDD_HHMMSS_mmm ----------------
            const std::wstring baseName = PanoramaController::MakeTimestampName();
            std::wstring name = baseName;
            dir = fs::path(req.rootPath) / name;
            for (int k = 2; fs::exists(dir) && k < 100; ++k) {   // same millisecond: add a suffix
                name = baseName + L"_" + std::to_wstring(k);
                dir = fs::path(req.rootPath) / name;
            }
            std::error_code ec;
            fs::create_directories(dir, ec);
            if (ec) {
                complete(PanoramaController::kError, "cannot create " + U8(dir) + ": " + ec.message(),
                         "INVALID_OUTPUT_PATH");
                return;
            }
            payload["folder"] = U8(dir);
            logger::info("PanoramaController: #{} {}x{} deg, projection {}, {} px, {}, keepSources={} -> {}",
                         seq, req.horizontalCoverage, req.verticalCoverage, req.projection, req.outputWidth,
                         type, req.keepSourceImages, U8(dir));

            if (req.cameraFOV > 0.0) {
                // The camera module cannot change the game's FOV yet; record honestly.
                warnings.push_back("CAMERA_FOV_NOT_APPLIED");
                logger::warn("PanoramaController: requested camera FOV {} not applied; the game's current FOV is used",
                             req.cameraFOV);
            }

            // ================= Capturing (camera + UI owned) =================
            PanoramaCapture::Config cfg;
            cfg.basePath = dir.wstring();
            cfg.horizontalCoverageDeg = req.horizontalCoverage;
            cfg.verticalCoverageDeg = req.verticalCoverage;
            cfg.minimumOverlap = req.minimumOverlapPercent / 100.0;
            cfg.centerPitchDeg = 0.0;
            cfg.hfovDeg = 0.0;   // live game FOV
            cfg.freezeSimulation = req.freezeSimulation;   // M1 (§4.5)
            SetStatus("Capturing", "planning");
            g.progress = 0.02f;
            if (!PanoramaCapture::Start(cfg, token)) {
                removeDirOnExit = true;
                complete(PanoramaController::kError, "a panorama capture is already running", "CAPTURE_FAILED");
                return;
            }
            PanoramaCapture::Progress cp;
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                cp = PanoramaCapture::Poll();
                g.imageCount = static_cast<int>(cp.captureTotal);
                g.capturedCount = static_cast<int>(cp.capturesDone);
                if (cp.captureTotal > 0) {
                    g.progress = 0.02f + 0.43f * static_cast<float>(cp.capturesDone) / cp.captureTotal;
                    SetStatus("Capturing", "frame " + std::to_string(cp.capturesDone) + " of " +
                                               std::to_string(cp.captureTotal));
                }
                if (!cp.running)
                    break;
            }
            g.ownsCamera = false;   // camera and UI restored by the capture stage
            payload["sourceFrames"] = cp.capturesDone;
            // M1 (§4.5): report what the freeze actually achieved — never
            // silently default (assessment recommendation 3). FreezeDiag.json
            // holds the full evidence; the payload carries the headline.
            if (req.freezeSimulation) {
                payload["freezeSimulationRequested"] = true;
                const fs::path diag = dir / L"Diagnostics" / L"FreezeDiag.json";
                if (fs::exists(diag)) {
                    payload["freezeDiagnostics"] = U8(diag);
                    std::ifstream in(diag, std::ios::binary);
                    std::stringstream ss;
                    ss << in.rdbuf();
                    json fd = json::parse(ss.str(), nullptr, false);
                    if (!fd.is_discarded() && fd.contains("freezeCallExecuted")) {
                        payload["freezeCallExecuted"] = fd.value("freezeCallExecuted", false);
                        payload["freeStateDropped"] = fd.value("freeStateDropped", false);
                        payload["freezeHeldForAllFrames"] = fd.value("freezeHeldForAllFrames", false);
                        if (!fd.value("freezeHeldForAllFrames", false))
                            warnings.push_back("SIMULATION_FREEZE_NOT_ENGAGED");
                    }
                }
            }
            if (!cp.succeeded) {
                if (cp.error == "CANCELLED" || token->IsCancelled()) {
                    removeDirOnExit = !req.keepSourceImages;
                    complete(PanoramaController::kCancelled, "Panorama cancelled during capture", "CANCELLED");
                } else {
                    // Keep the folder (Diagnostics) for diagnosis; drop the frames unless asked.
                    if (!req.keepSourceImages)
                        RemoveTree(dir / L"Source", "failed capture");
                    std::error_code ec2;
                    if (fs::is_empty(dir, ec2) && !ec2)
                        removeDirOnExit = true;   // nothing worth keeping
                    else
                        payload["diagnostics"] = U8(dir / L"Diagnostics");
                    complete(PanoramaController::kError, "capture failed: " + cp.error,
                             cp.error.empty() ? "CAPTURE_FAILED" : cp.error);
                }
                return;
            }

            // ================= Stitching / Encoding (M2.2: edge fill removed) =================
            PanoramaStitchService::Options o;
            o.outputWidth = static_cast<std::uint32_t>(req.outputWidth);
            o.overwrite = false;
            o.projection = req.projection;
            o.outputStem = name;
            o.imageType = type;
            o.jpgQuality = req.jpgQuality;
            o.requestedCameraFOV = req.cameraFOV;
            SetStatus("Stitching", "starting");
            if (!PanoramaStitchService::Start(dir.wstring(), o, token)) {
                complete(PanoramaController::kError, "a panorama stitch is already running", "STITCHING_FAILED");
                return;
            }
            PanoramaStitchService::Progress sp;
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                sp = PanoramaStitchService::Poll();
                const std::string& st = sp.status;
                const char* state = (st.rfind("Encoding", 0) == 0 || st.rfind("Finishing", 0) == 0)
                    ? "Encoding"
                    : "Stitching";
                g.progress = 0.45f + 0.55f * static_cast<float>(std::clamp(sp.percent, 0.0, 100.0) / 100.0);
                SetStatus(state, st);
                if (!sp.running)
                    break;
            }

            json report = json::parse(sp.resultJson, nullptr, false);
            if (report.is_discarded())
                report = json::object();
            for (const auto& w : report.value("warnings", json::array()))
                if (w.is_object())
                    warnings.push_back(w.value("code", std::string("WARNING")));
            payload["path"] = report.value("imagePath", std::string());
            payload["metadata"] = report.value("metadataPath", std::string());
            payload["backend"] = report.value("backend", std::string());
            payload["width"] = report.value("width", 0);
            payload["height"] = report.value("height", 0);
            if (report.contains("coverage"))
                payload["uncoveredPercent"] = report["coverage"].value("uncoveredPercent", 0.0);
            // Deprecated (M2.2): edge fill was removed. The fields are kept
            // for Papyrus/JSON consumer compatibility and are always false.
            payload["edgeFillApplied"] = false;

            if (!sp.succeeded) {
                if (sp.error == "CANCELLED" || token->IsCancelled()) {
                    removeDirOnExit = !req.keepSourceImages;
                    complete(PanoramaController::kCancelled, "Panorama cancelled during processing", "CANCELLED");
                } else {
                    // Sources are kept after a stitch failure so the set can be re-stitched.
                    complete(PanoramaController::kError, "stitch failed: " + sp.error, sp.error);
                }
                return;
            }

            // ================= Completed =================
            // Source frames and the Diagnostics folder (ScanPlan.json, the
            // capture -> stitch hand-off) are removed after success unless the
            // sources are kept; a kept Source keeps its ScanPlan.json with it.
            // After a failure both stay for diagnosis (handled above).
            if (!req.keepSourceImages) {
                RemoveTree(dir / L"Source", "KeepSourceImages = false");
                RemoveTree(dir / L"Diagnostics", "successful run");
            }
            bool warned = false;
            for (const auto& w : warnings)
                warned = warned || (w.is_string() && !IsInformational(w.get<std::string>()));
            complete(warned ? PanoramaController::kSuccessWithWarnings : PanoramaController::kSuccess,
                     "Panorama saved: " +
                         U8(fs::path(util::utf8_to_wstring(payload.value("path", std::string()))).filename()));
        } catch (const std::exception& e) {
            complete(PanoramaController::kError, std::string("internal error: ") + e.what(), "INTERNAL_ERROR");
        } catch (...) {
            complete(PanoramaController::kError, "internal error", "INTERNAL_ERROR");
        }
    }).detach();

    return {};
}

bool PanoramaController::IsBusy() { return g.busy.load(); }
bool PanoramaController::OwnsCameraOrUI() { return g.busy.load() && g.ownsCamera.load(); }

bool PanoramaController::Cancel()
{
    std::lock_guard lk(g.mtx);
    if (!g.busy || !g.token)
        return false;
    g.token->Cancel();
    g.status = "Cancelling";
    return true;
}

float PanoramaController::GetProgress() { return g.progress.load(); }

std::string PanoramaController::GetStatus()
{
    std::lock_guard lk(g.mtx);
    return g.status;
}

int PanoramaController::GetImageCount() { return g.imageCount.load(); }
int PanoramaController::GetCapturedCount() { return g.capturedCount.load(); }
