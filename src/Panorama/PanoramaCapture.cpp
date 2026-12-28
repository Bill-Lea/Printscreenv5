#include "PCH.h"
#include "Panorama/PanoramaCapture.h"
#include "Panorama/PanoramaCamera.h"
#include "Panorama/PanoramaFreeze.h"
#include "Panorama/PanoramaUIGuard.h"
#include "Panorama/PanoramaScanPlanner.h"
#include "Panorama/GameThread.h"
#include "capture/CancellationToken.h"
#include "capture/CaptureRequest.h"
#include "capture/FrameAcquirer.h"
#include "capture/GameCamera.h"
#include "encoding/StillEncoder.h"
#include "ui/UIController.h"
#include "ui/MenuEventSink.h"
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#pragma comment(lib, "dxgi.lib")

// ============================================================
// PanoramaCapture (spec §12) — implementation
//
// Output layout (spec §23):
//   <basePath>\Source\Frame0001.png + Frame0001.json ...
//   <basePath>\Diagnostics\ScanPlan.json
//
// GAME-WINDOW CROP (fix for distorted / white-grid panoramas):
// Desktop Duplication returns the WHOLE monitor. When Skyrim runs
// windowed or borderless-but-smaller-than-the-monitor, each frame
// contains the window frame/title bar, desktop icons and taskbar.
// The camera intrinsics (fx, cx, cy) describe only the game's
// render area, so every frame is now cropped to the game window's
// client rectangle BEFORE it is encoded, and the metadata width /
// height / intrinsics are written from the cropped size.
//
// Existing files are never silently overwritten (§23): the
// start fails with OUTPUT_DIR_NOT_EMPTY if Source\ has files.
// ============================================================

namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kDegToRad = kPi / 180.0;

    struct CamSample
    {
        bool   valid{ false };
        double pos[3]{ 0, 0, 0 };
        // world.rotate columns = [forward, up, right] (measured, Phase 2 §5)
        double fwd[3]{ 0, 0, 0 };
        double up[3]{ 0, 0, 0 };
        double right[3]{ 0, 0, 0 };
        double hfovDeg{ 0 };
        double vfovDeg{ 0 };
        double frustum[4]{ 0, 0, 0, 0 };  // l, r, t, b (tangents)
        double nearZ{ 0 }, farZ{ 0 };
        double port[4]{ 0, 1, 1, 0 };
        bool   showMenus{ true };
    };

    // ============================================================
    // Unpause (run 6 lesson): the capture is typically started from
    // the MCM, a PAUSING menu. ShowMenus(false) only hides rendering;
    // the world render freezes (byte-identical frames) while camera
    // state math keeps updating. Fix: close every open pausing menu
    // (UIMessageQueue kHide == the engine's normal menu-close path,
    // same as MCM's Exit button), then verify none remain.
    // ============================================================
    bool ClosePausingMenus()
    {
        std::atomic<bool> anyClosed{ false };
        GameThread::RunOnMainThread([&]() {
            auto* ui = RE::UI::GetSingleton();
            if (!ui)
                return;
            // SE IMenu carries no name member; iterate the known pausing
            // menu names (same set MenuEventSink uses) and close the ones
            // actually on the stack. kHide == the engine's normal close
            // path (same as the menu's own Exit button).
            for (const auto& name : MenuEventSink::GetPauseOrInputMenus()) {
                auto menu = ui->GetMenu(name);
                if (menu && menu->OnStack()) {
                    if (auto* q = RE::UIMessageQueue::GetSingleton()) {
                        q->AddMessage(RE::BSFixedString(name),
                                      RE::UI_MESSAGE_TYPE::kHide, nullptr);
                        anyClosed.store(true);
                    }
                }
            }
        });
        return anyClosed.load();
    }

    // Is the game paused? Asks the ENGINE (UI::GameIsPaused - its own count
    // of open menus that pause the game) on the main thread, and uses the
    // answer to heal the sink's cached state. Falls back to the cached value
    // only if the main thread cannot be reached in time.
    bool IsGamePausedCached()
    {
        bool known = false;
        bool paused = false;
        GameThread::RunOnMainThread([&]() {
            if (auto* ui = RE::UI::GetSingleton()) {
                paused = ui->GameIsPaused();
                known = true;
            }
        }, 1000);
        auto* sink = MenuEventSink::GetSingleton();
        if (!known)
            return sink->IsGamePaused();
        sink->ResyncPaused(paused);
        return paused;
    }

    CamSample SampleCamera()
    {
        CamSample s;
        GameThread::RunOnMainThread([&s]() {
            auto* cam = RE::Main::WorldRootCamera();
            if (!cam)
                return;
            const auto& wt = cam->world;
            s.pos[0] = wt.translate.x;
            s.pos[1] = wt.translate.y;
            s.pos[2] = wt.translate.z;
            s.fwd[0] = wt.rotate.entry[0][0];
            s.fwd[1] = wt.rotate.entry[1][0];
            s.fwd[2] = wt.rotate.entry[2][0];
            s.up[0]  = wt.rotate.entry[0][1];
            s.up[1]  = wt.rotate.entry[1][1];
            s.up[2]  = wt.rotate.entry[2][1];
            s.right[0] = wt.rotate.entry[0][2];
            s.right[1] = wt.rotate.entry[1][2];
            s.right[2] = wt.rotate.entry[2][2];

            const auto& fr = cam->GetRuntimeData2().viewFrustum;
            s.frustum[0] = fr.fLeft;  s.frustum[1] = fr.fRight;
            s.frustum[2] = fr.fTop;   s.frustum[3] = fr.fBottom;
            s.nearZ = fr.fNear; s.farZ = fr.fFar;
            if (fr.fRight > 0.0 && fr.fTop > 0.0) {
                s.hfovDeg = 2.0 * std::atan(fr.fRight) / kDegToRad;
                s.vfovDeg = 2.0 * std::atan(fr.fTop) / kDegToRad;
            }
            s.showMenus = RE::UI::GetSingleton()->IsShowingMenus();
            s.valid = true;
        });
        return s;
    }

    // Rotation matrix R with columns [fwd, up, right] (world axes of the
    // camera) -> quaternion (w,x,y,z). Standard Shepperd's method.
    void MatrixToQuat(const double (&R)[3][3], double (&q)[4])
    {
        const double tr = R[0][0] + R[1][1] + R[2][2];
        if (tr > 0.0) {
            const double s = std::sqrt(tr + 1.0) * 2.0;
            q[0] = 0.25 * s;
            q[1] = (R[1][2] - R[2][1]) / s;
            q[2] = (R[2][0] - R[0][2]) / s;
            q[3] = (R[0][1] - R[1][0]) / s;
        } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
            const double s = std::sqrt(1.0 + R[0][0] - R[1][1] - R[2][2]) * 2.0;
            q[0] = (R[1][2] - R[2][1]) / s;
            q[1] = 0.25 * s;
            q[2] = (R[0][1] + R[1][0]) / s;
            q[3] = (R[2][0] + R[0][2]) / s;
        } else if (R[1][1] > R[2][2]) {
            const double s = std::sqrt(1.0 + R[1][1] - R[0][0] - R[2][2]) * 2.0;
            q[0] = (R[2][0] - R[0][2]) / s;
            q[1] = (R[0][1] + R[1][0]) / s;
            q[2] = 0.25 * s;
            q[3] = (R[1][2] + R[2][1]) / s;
        } else {
            const double s = std::sqrt(1.0 + R[2][2] - R[0][0] - R[1][1]) * 2.0;
            q[0] = (R[0][1] - R[1][0]) / s;
            q[1] = (R[2][0] + R[0][2]) / s;
            q[2] = (R[1][2] + R[2][1]) / s;
            q[3] = 0.25 * s;
        }
    }

    // ============================================================
    // Game window client rect, in duplicated-output pixel coords.
    // ============================================================
    struct ClientRegion
    {
        bool          valid{ false };
        std::int32_t  x{ 0 }, y{ 0 };          // offset inside the output image
        std::uint32_t w{ 0 }, h{ 0 };
        std::string   error;
    };

    struct FindWndCtx
    {
        DWORD pid{ 0 };
        HWND  best{ nullptr };
        long long bestArea{ 0 };
        bool  bestIsSkyrimClass{ false };
    };

    BOOL CALLBACK EnumGameWindowsProc(HWND a_hwnd, LPARAM a_lp)
    {
        auto* ctx = reinterpret_cast<FindWndCtx*>(a_lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(a_hwnd, &pid);
        if (pid != ctx->pid || !IsWindowVisible(a_hwnd) || IsIconic(a_hwnd))
            return TRUE;
        if (GetWindow(a_hwnd, GW_OWNER) != nullptr)
            return TRUE;   // skip owned popups / tool windows

        RECT rc{};
        if (!GetClientRect(a_hwnd, &rc))
            return TRUE;
        const long long area =
            static_cast<long long>(rc.right - rc.left) * (rc.bottom - rc.top);
        if (area <= 0)
            return TRUE;

        wchar_t cls[128]{};
        GetClassNameW(a_hwnd, cls, 127);
        const bool isSkyrim = (wcscmp(cls, L"Skyrim Special Edition") == 0);

        // Prefer the engine's own window class; otherwise largest client.
        if ((isSkyrim && !ctx->bestIsSkyrimClass) ||
            (isSkyrim == ctx->bestIsSkyrimClass && area > ctx->bestArea)) {
            ctx->best = a_hwnd;
            ctx->bestArea = area;
            ctx->bestIsSkyrimClass = isSkyrim;
        }
        return TRUE;
    }

    // Desktop origin of adapter 0 / output 0 — the same output that
    // FrameAcquirer::Initialize() duplicates (default adapter, output 0).
    bool GetDuplicatedOutputRect(RECT& a_out)
    {
        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return false;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(0, &adapter)))
            return false;
        Microsoft::WRL::ComPtr<IDXGIOutput> output;
        if (FAILED(adapter->EnumOutputs(0, &output)))
            return false;
        DXGI_OUTPUT_DESC desc{};
        if (FAILED(output->GetDesc(&desc)))
            return false;
        a_out = desc.DesktopCoordinates;
        return true;
    }

    ClientRegion GetGameClientRegion()
    {
        ClientRegion r;

        // Physical-pixel coordinates regardless of the game's DPI
        // awareness (Windows scaling != 100% would otherwise give
        // virtualised coords that don't match the duplicated image).
        // Local typedefs: avoids depending on WINVER >= 0x0605 headers.
        using DpiCtx   = HANDLE;
        using SetCtxFn = DpiCtx(WINAPI*)(DpiCtx);
        const DpiCtx kPerMonitorV2 = reinterpret_cast<DpiCtx>(static_cast<INT_PTR>(-4));
        auto setCtx = reinterpret_cast<SetCtxFn>(GetProcAddress(
            GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"));
        DpiCtx prevCtx = nullptr;
        if (setCtx)
            prevCtx = setCtx(kPerMonitorV2);

        auto restoreDpi = [&]() {
            if (setCtx && prevCtx)
                setCtx(prevCtx);
        };

        FindWndCtx ctx;
        ctx.pid = GetCurrentProcessId();
        EnumWindows(EnumGameWindowsProc, reinterpret_cast<LPARAM>(&ctx));
        if (!ctx.best) {
            restoreDpi();
            r.error = "GAME_WINDOW_NOT_FOUND";
            return r;
        }

        RECT client{};
        GetClientRect(ctx.best, &client);
        POINT tl{ client.left, client.top };
        POINT br{ client.right, client.bottom };
        ClientToScreen(ctx.best, &tl);
        ClientToScreen(ctx.best, &br);

        RECT outRc{};
        const bool haveOut = GetDuplicatedOutputRect(outRc);
        restoreDpi();
        if (!haveOut) {
            r.error = "OUTPUT_RECT_UNAVAILABLE";
            return r;
        }

        r.x = tl.x - outRc.left;
        r.y = tl.y - outRc.top;
        const long cw = br.x - tl.x;
        const long ch = br.y - tl.y;
        if (cw <= 0 || ch <= 0) {
            r.error = "GAME_WINDOW_EMPTY";
            return r;
        }
        r.w = static_cast<std::uint32_t>(cw);
        r.h = static_cast<std::uint32_t>(ch);
        r.valid = true;
        return r;
    }

    // Crop a B8G8R8A8 desktop image to the game client region.
    // Fails (rather than silently clamping) if the region is not fully
    // inside the image: a partial crop would no longer match the
    // camera's principal point / focal length.
    bool CropToRegion(const DirectX::ScratchImage& a_src,
                      const ClientRegion& a_rgn,
                      DirectX::ScratchImage& a_dst,
                      std::string& a_err)
    {
        const auto& meta = a_src.GetMetadata();
        if (meta.format != DXGI_FORMAT_B8G8R8A8_UNORM &&
            meta.format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
            meta.format != DXGI_FORMAT_R8G8B8A8_UNORM) {
            a_err = "UNSUPPORTED_PIXEL_FORMAT";
            return false;
        }
        if (a_rgn.x < 0 || a_rgn.y < 0 ||
            static_cast<std::size_t>(a_rgn.x) + a_rgn.w > meta.width ||
            static_cast<std::size_t>(a_rgn.y) + a_rgn.h > meta.height) {
            a_err = "GAME_WINDOW_NOT_FULLY_ON_CAPTURED_MONITOR";
            return false;
        }
        const DirectX::Image* s = a_src.GetImage(0, 0, 0);
        if (!s || !s->pixels) {
            a_err = "IMAGE_VALIDATION_FAILED";
            return false;
        }
        if (FAILED(a_dst.Initialize2D(meta.format, a_rgn.w, a_rgn.h, 1, 1))) {
            a_err = "CROP_ALLOC_FAILED";
            return false;
        }
        const DirectX::Image* d = a_dst.GetImage(0, 0, 0);
        const std::size_t rowBytes = static_cast<std::size_t>(a_rgn.w) * 4;
        for (std::uint32_t y = 0; y < a_rgn.h; ++y) {
            const std::uint8_t* srow = s->pixels +
                (static_cast<std::size_t>(a_rgn.y) + y) * s->rowPitch +
                static_cast<std::size_t>(a_rgn.x) * 4;
            std::uint8_t* drow = d->pixels + static_cast<std::size_t>(y) * d->rowPitch;
            std::memcpy(drow, srow, rowBytes);
        }
        return true;
    }

    std::string F(double v)
    {
        std::ostringstream o;
        o.precision(10);
        o << v;
        return o.str();
    }

    void WriteTextFile(const std::filesystem::path& a_p, const std::string& a_data)
    {
        std::ofstream f(a_p, std::ios::binary | std::ios::trunc);
        if (f.is_open())
            f << a_data;
    }

    std::string FrameMetadataJson(std::uint32_t a_index,
                                  const CamSample& a_cam,
                                  double a_reqYawDeg, double a_reqPitchDeg,
                                  std::uint32_t a_w, std::uint32_t a_h,
                                  long long a_timestampMs,
                                  const std::string& a_backend,
                                  bool a_simulationFrozen)
    {
        // R columns = [fwd, up, right]; world axes as row-major 3x3.
        double R[3][3] = {
            { a_cam.fwd[0], a_cam.up[0], a_cam.right[0] },
            { a_cam.fwd[1], a_cam.up[1], a_cam.right[1] },
            { a_cam.fwd[2], a_cam.up[2], a_cam.right[2] },
        };
        double q[4];
        MatrixToQuat(R, q);

        // View matrix (world->camera, right-handed, camera looks down +Z):
        // V = [ right; up; -? ] — Gamebryo/NiCamera convention measured in
        // Phase 1: worldToCam rows carry frustum scale; the UNSCALED view
        // rotation is rows [right, up, fwd] with translation
        // t_i = -row_i · pos. Stored row-major 4x4.
        const double V[4][4] = {
            { a_cam.right[0], a_cam.right[1], a_cam.right[2],
              -(a_cam.right[0]*a_cam.pos[0] + a_cam.right[1]*a_cam.pos[1] + a_cam.right[2]*a_cam.pos[2]) },
            { a_cam.up[0],    a_cam.up[1],    a_cam.up[2],
              -(a_cam.up[0]*a_cam.pos[0] + a_cam.up[1]*a_cam.pos[1] + a_cam.up[2]*a_cam.pos[2]) },
            { a_cam.fwd[0],   a_cam.fwd[1],   a_cam.fwd[2],
              -(a_cam.fwd[0]*a_cam.pos[0] + a_cam.fwd[1]*a_cam.pos[1] + a_cam.fwd[2]*a_cam.pos[2]) },
            { 0, 0, 0, 1 },
        };

        // Projection matrix (convention B tangents, symmetric assumed; use
        // actual frustum values): D3D-style [0,1] depth.
        const double l = a_cam.frustum[0], r = a_cam.frustum[1];
        const double t = a_cam.frustum[2], b = a_cam.frustum[3];
        const double n = (a_cam.nearZ > 0.0 ? a_cam.nearZ : 1.0);
        const double f = (a_cam.farZ > 0.0 ? a_cam.farZ : 1000.0);
        double P[4][4] = {};
        P[0][0] = 2.0 / (r - l);           P[2][0] = (r + l) / (r - l);
        P[1][1] = 2.0 / (t - b);           P[2][1] = (t + b) / (t - b);
        P[2][2] = f / (n - f);            P[3][2] = n * f / (n - f);
        P[2][3] = -1.0;

        std::ostringstream j;
        j << "{\"frame\":" << a_index
          << ",\"timestampMs\":" << a_timestampMs
          << ",\"width\":" << a_w << ",\"height\":" << a_h
          << ",\"cameraPos\":[" << F(a_cam.pos[0]) << "," << F(a_cam.pos[1])
          << "," << F(a_cam.pos[2]) << "]"
          << ",\"quaternion\":[" << F(q[0]) << "," << F(q[1]) << ","
          << F(q[2]) << "," << F(q[3]) << "]"
          << ",\"rotationMatrix\":[";   // row-major, columns=fwd,up,right
        for (int rI = 0; rI < 3; ++rI)
            for (int cI = 0; cI < 3; ++cI)
                j << (rI || cI ? "," : "") << F(R[rI][cI]);
        j << "]"
          << ",\"viewMatrix\":[";       // row-major 4x4
        for (int rI = 0; rI < 4; ++rI)
            for (int cI = 0; cI < 4; ++cI)
                j << (rI || cI ? "," : "") << F(V[rI][cI]);
        j << "]"
          << ",\"projectionMatrix\":[";  // row-major 4x4
        for (int rI = 0; rI < 4; ++rI)
            for (int cI = 0; cI < 4; ++cI)
                j << (rI || cI ? "," : "") << F(P[rI][cI]);
        j << "]"
          << ",\"hfovDeg\":" << F(a_cam.hfovDeg)
          << ",\"vfovDeg\":" << F(a_cam.vfovDeg)
          << ",\"near\":" << F(a_cam.nearZ)
          << ",\"far\":" << F(a_cam.farZ)
          << ",\"intrinsics\":{"
          << "\"fx\":" << F(a_w / (2.0 * a_cam.frustum[1]))
          << ",\"fy\":" << F(a_h / (2.0 * a_cam.frustum[2]))
          << ",\"cx\":" << F(a_w / 2.0)
          << ",\"cy\":" << F(a_h / 2.0)
          << "}"
          << ",\"scanYawDeg\":" << F(a_reqYawDeg)
          << ",\"scanPitchDeg\":" << F(a_reqPitchDeg)
          << ",\"viewport\":[" << F(a_cam.port[0]) << "," << F(a_cam.port[1])
          << "," << F(a_cam.port[2]) << "," << F(a_cam.port[3]) << "]"
          << ",\"pixelFormat\":\"B8G8R8A8\""
          << ",\"colorSpace\":\"sRGB (assumed; DWM composition)\""
          << ",\"backend\":\"" << a_backend << "\""
          << ",\"simulationFrozen\":" << (a_simulationFrozen ? "true" : "false")
          << ",\"showMenus\":" << (a_cam.showMenus ? "true" : "false")
          << "}";
        return j.str();
    }
}

PanoramaCapture::Progress g_progress;
std::atomic<bool>        g_running{ false };
// Guards g_progress: Poll() copies the struct (std::string members)
// from other threads (PanoramaController polls it every 100 ms).
std::mutex               g_progressMtx;

bool PanoramaCapture::Start(const Config& a_cfg, CancellationToken::Ptr a_token)
{
    bool expected = false;
    if (!g_running.compare_exchange_strong(expected, true))
        return false;

    {
        std::lock_guard lk(g_progressMtx);
        g_progress = Progress{};
        g_progress.running = true;
    }

    std::thread([cfg = a_cfg, token = std::move(a_token)]() {
        const std::filesystem::path base(cfg.basePath);
        const auto srcDir = base / L"Source";
        const auto diagDir = base / L"Diagnostics";

        auto fail = [&](const std::string& code) {
            // Never leave the simulation frozen on a failure path (no-op if
            // it was already released or never engaged).
            if (!PanoramaFreeze::Release())
                logger::error("PanoramaCapture: freeze release did not run - the world may still be frozen");
            MenuEventSink::GetSingleton()->ClearCaptureToken();
            {
                std::lock_guard lk(g_progressMtx);
                g_progress.error = code;
                g_progress.succeeded = false;
                g_progress.running = false;
            }
            g_running.store(false);
            logger::error("PanoramaCapture: failed: {}", code);
        };
        auto finish = [&]() {
            MenuEventSink::GetSingleton()->ClearCaptureToken();
            {
                std::lock_guard lk(g_progressMtx);
                g_progress.running = false;
                g_progress.succeeded = g_progress.error.empty();
            }
            g_running.store(false);
        };

        try {
            // ---- Output dirs (§23: no silent overwrite) ----
            if (exists(srcDir) && !is_empty(srcDir)) {
                fail("OUTPUT_DIR_NOT_EMPTY");
                return;
            }
            create_directories(srcDir);
            create_directories(diagDir);

            // ---- FOV (§11.1 input): live-measured by default ----
            double hfov = cfg.hfovDeg;
            if (hfov <= 0.0)
                hfov = GameCamera::GetHorizontalFOVDegrees();
            if (hfov <= 1.0 || hfov >= 170.0) {
                fail("FOV_UNAVAILABLE");
                return;
            }
            // ---- Game render area (crop region) ----
            ClientRegion region = GetGameClientRegion();
            if (!region.valid) {
                fail(region.error);
                return;
            }
            logger::info("PanoramaCapture: game client region {}x{} at ({},{}) on output 0",
                         region.w, region.h, region.x, region.y);

            // vFOV from the REAL render aspect, not an assumed 16:9.
            const double aspect = static_cast<double>(region.h) /
                                  static_cast<double>(region.w);
            const double vfov =
                2.0 * std::atan(std::tan(hfov / 2.0 * kDegToRad) * aspect)
                / kDegToRad;

            // ---- Plan (Phase 3) ----
            PanoramaScanPlanner::Input pin;
            pin.horizontalCoverageDeg = cfg.horizontalCoverageDeg;
            pin.verticalCoverageDeg   = cfg.verticalCoverageDeg;
            pin.hfovDeg               = hfov;
            pin.vfovDeg               = vfov;
            pin.minOverlap            = cfg.minimumOverlap;
            pin.centerPitchDeg        = cfg.centerPitchDeg;
            pin.sourceWidth           = cfg.sourceWidth  ? cfg.sourceWidth  : region.w;
            pin.sourceHeight          = cfg.sourceHeight ? cfg.sourceHeight : region.h;

            // ---- M2.4/M2.5 GCPA: plan the ACQUISITION domain ----
            // The user's exact angular box (requested domain) is preserved
            // verbatim; the planner expands it by the projection-aware
            // overscan margin (alignment allowance + blend boundary +
            // resampling support + configurable safety floor) and grids the
            // expanded region. The stitcher validates the REQUESTED region
            // separately and fails on any uncovered pixel there.
            //
            // Blend boundary: the feather half-width is 25% of the frame's
            // small side (PrepareSources default), i.e. source rows/cols at
            // the frame edge contribute with near-zero weight. Convert the
            // worst-case feather px to an angular margin with the output
            // px-per-degree of the requested domain (outputWidth is the
            // equirect convention even for other projections here — the
            // term is small and this is an upper bound).
            // Resampling: bilinear half-support = 1 output px.
            const std::uint32_t outW = 8192;   // planner pin default; refined by the stitcher
            const double pxPerDegH = outW / std::max(1.0, cfg.horizontalCoverageDeg);
            const double featherPx = 0.25 * static_cast<double>(
                std::min(region.w ? region.w : 1080, region.h ? region.h : 1920));
            PanoramaScanPlanner::AcquisitionRequest areq;
            areq.input = pin;
            areq.overscan.alignmentAllowanceDeg = 0.25;   // measured pose residual budget (M3 corpora)
            areq.overscan.blendBoundaryDeg = featherPx / std::max(1.0, pxPerDegH);
            areq.overscan.resampleSupportDeg = 1.0 / std::max(1.0, pxPerDegH);
            areq.overscan.safetyMarginDeg = 0.5;
            if (cfg.disableOverscan) {
                // Explicit escape hatch (diagnostics only): behave exactly
                // like the pre-M2.4 planner.
                areq.overscan = PanoramaScanPlanner::OverscanPolicy{};
                areq.overscan.alignmentAllowanceDeg = 0.0;
                areq.overscan.safetyMarginDeg = 0.0;
            }
            const auto acq = PanoramaScanPlanner::PlanAcquisition(areq);
            if (!acq.valid) {
                fail("PLANNING_FAILED: " + acq.errorMessage);
                return;
            }
            const auto plan = acq.grid;
            pin.horizontalCoverageDeg = acq.acquisitionHCovDeg;
            pin.verticalCoverageDeg   = acq.acquisitionVCovDeg;
            pin.requestedHCovDeg      = cfg.horizontalCoverageDeg;
            pin.requestedVCovDeg      = cfg.verticalCoverageDeg;
            WriteTextFile(diagDir / L"ScanPlan.json",
                          PanoramaScanPlanner::ToJson(plan, pin));
            logger::info("PanoramaCapture: acquisition plan: requested {:.2f}x{:.2f} deg -> "
                         "acquisition {:.2f}x{:.2f} deg (margins {:.2f}/{:.2f}), {} captures",
                         cfg.horizontalCoverageDeg, cfg.verticalCoverageDeg,
                         acq.acquisitionHCovDeg, acq.acquisitionVCovDeg,
                         acq.marginHDeg, acq.marginVDeg, plan.captures.size());
            {
                std::lock_guard lk(g_progressMtx);
                g_progress.captureTotal =
                    static_cast<std::uint32_t>(plan.captures.size());
            }

            // ---- UI guard FIRST (§12.1: hide before any camera movement) ----
            PanoramaUIGuard guard(cfg.uiTimeoutMs, 2, cfg.maxRehides);
            if (!guard.Acquire()) {
                fail("UI_SUPPRESSION_FAILED");
                return;
            }

            // Arm the sink's cancel token (photo captures do this at
            // Bindings.cpp; panorama runs never did). Without it, opening a
            // pause menu mid-sweep hit the sink's "no active token" branch:
            // it restored the UI (fighting our guard's re-hide loop) without
            // cancelling, the MCM page the user tried to click Cancel in was
            // force-hidden by the guard, and the run eventually failed with
            // UI_VISIBILITY_CHANGED instead of a clean cancel. With the token
            // armed, a pause menu (MCM, inventory, map...) or the Main Menu
            // (quit to menu) cancels the run cleanly at the next frame gate.
            MenuEventSink::GetSingleton()->SetCaptureToken(token);

            // ---- Unpause (run 6 fix): close pausing menus (MCM et al.) ----
            ClosePausingMenus();
            for (int w = 0; w < 20 && IsGamePausedCached(); ++w) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                ClosePausingMenus();
            }
            if (IsGamePausedCached()) {
                guard.Restore();
                fail("GAME_PAUSED");
                return;
            }

            // ---- Camera ----
            // M2.1: the freeze engage runs BEFORE Acquire so Acquire takes
            // ownership of the already-frozen free state. Engage() itself
            // does the ordered sequence (snapshot pivot → drop free state →
            // toggle frozen free cam from the normal state → re-seed the
            // original pivot); no post-hoc reacquire/drop handling remains.
            // M2.3: the user's ORIGINAL camera state must be snapshotted
            // BEFORE Engage drops/replaces it — after Engage, "free mode"
            // is our own frozen state and a snapshot there would misrestore
            // (the hadFreeState_ misattribution: the pre-M2.3 restore did
            // nothing because it believed the freeze state was the user's).
            PanoramaCamera cam;
            // Destroyed before cam, so an exception also releases the freeze
            // before the camera is restored.
            struct FreezeReleaser
            {
                ~FreezeReleaser() { PanoramaFreeze::Release(); }
            } freezeReleaser;
            // The one way out of the sweep: freeze, camera, UI - in that order.
            // Releasing after the camera restore would act on the user's
            // camera instead of ours.
            auto restoreAll = [&]() {
                if (!PanoramaFreeze::Release())
                    logger::warn("PanoramaCapture: freeze release did not run in time");
                cam.Restore();
                guard.Restore();
            };
            if (cfg.freezeSimulation) {
                if (!cam.SavePreEngageState())
                    logger::warn("PanoramaCapture: pre-engage state snapshot did not run (restore may be degraded)");
            }
            std::vector<PanoramaFreeze::ActorSample> actorsBefore;
            PanoramaFreeze::Engagement freezeEng;
            bool freezeEngaged = false;
            bool freezeDroppedState = false;   // a pre-existing free state was dropped by Engage
            if (cfg.freezeSimulation) {
                actorsBefore = PanoramaFreeze::SampleActors(32);
                freezeEng = PanoramaFreeze::Engage();
                freezeDroppedState = freezeEng.wasFreeBefore;
                freezeEngaged = freezeEng.callExecuted && freezeEng.stillFreeCamera
                                && freezeEng.timeFrozen && freezeEng.pivotSeeded;
                if (!freezeEngaged) {
                    logger::warn("PanoramaCapture: freeze engage incomplete: callExecuted={} free={} timeFrozen={} seeded={} err={}",
                                 freezeEng.callExecuted, freezeEng.stillFreeCamera,
                                 freezeEng.timeFrozen, freezeEng.pivotSeeded, freezeEng.error);
                    // Honest metadata: freezeEngaged stays false → every
                    // frame's simulationFrozen=false. NOT fatal (the M1
                    // stance: record, don't assume) unless the toggle
                    // failed outright — then the free state may be gone
                    // and Acquire re-establishes it unfrozen.
                }
            }

            if (!cam.Acquire()) {
                guard.Restore();
                fail("CAMERA_ACQUIRE_FAILED");
                return;
            }

            // Centre the sweep on the view direction: plan yaws are relative
            // to this world heading. Re-write ScanPlan.json so the stitcher
            // centres the output on the same heading.
            pin.centerYawDeg = cam.SeededYawDeg();
            WriteTextFile(diagDir / L"ScanPlan.json",
                          PanoramaScanPlanner::ToJson(plan, pin));
            logger::info("PanoramaCapture: sweep centred on heading {:.2f} deg ({} columns x {} rows)",
                         pin.centerYawDeg, plan.yawColumns, plan.pitchRows);

            // ---- Frame acquisition (existing infrastructure) ----
            FrameAcquirer acquirer(token);
            if (FAILED(acquirer.Initialize())) {
                restoreAll();
                fail("DUPLICATION_INIT_FAILED");
                return;
            }

            CaptureRequest req;
            req.outputDir      = srcDir;
            req.format         = ImageFormat::PNG;
            req.pngCompression = cfg.pngCompression;
            req.autoUI         = false;   // guard owns the UI
            StillEncoder encoder(req);

            double basePos[3] = { 0, 0, 0 };
            bool   haveBase = false;
            std::size_t prevHash = 0;
            bool        havePrevHash = false;
            std::uint32_t stagnationStreak = 0;   // identical-frame streak (M2.2: gate enforcing)
            std::uint32_t stagnationStreakMax = 0; // longest run of identical frames
            std::uint32_t framesFrozen = 0;        // frames with the freeze verified active

            // (M2.1: the freeze engage already ran BEFORE cam.Acquire —
            // see the Camera section above.)

            // ---- M2.7: in-session recovery state ----
            // The capture list may GROW after the sweep: a lightweight
            // geometric coverage validation (actual orientations vs the
            // REQUESTED domain) runs while the freeze is still held; any
            // gap triggers targeted recovery captures appended to the
            // list, bounded by cfg.maxRecoveryAttempts. All recovery
            // frames ride the SAME freeze session (M2.8: never mix scene
            // states; if the freeze is not observably active, recovery is
            // refused and the gap is reported).
            std::vector<PanoramaScanPlanner::Capture> captureList = plan.captures;
            std::size_t captureListIndex = 0;
            std::uint32_t nextFrameIndex = 1;   // 1-based, continues across recovery
            std::vector<PanoramaScanPlanner::Capture> realized;   // ACTUAL orientations
            std::uint32_t recoveryAttempts = 0;
            const std::uint32_t maxRecovery = cfg.maxRecoveryAttempts;
            bool predictedCoverageOk = false;
            PanoramaScanPlanner::CoverageReport predictedReport;
            std::string recoveryRefusal;

            for (;;) {
            while (captureListIndex < captureList.size()) {
                if (token && token->IsCancelled()) {
                    restoreAll();
                    fail("CANCELLED");
                    return;
                }
                const auto& cap = captureList[captureListIndex];
                const std::uint32_t frameIndex = nextFrameIndex;
                ++captureListIndex;
                ++nextFrameIndex;

                // 1-2: aim + settle (frames keep rendering: worker thread)
                if (!cam.AimTo(pin.centerYawDeg + cap.yawDeg, cap.pitchDeg)) {
                    restoreAll();
                    fail("CAMERA_AIM_FAILED");
                    return;
                }
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(cfg.settleMs));

                // Opening a pause menu cancels the token and shows the UI
                // again. Leave before the UI check below, which would hide
                // the menu the player has just opened.
                if (token && token->IsCancelled()) {
                    restoreAll();
                    fail("CANCELLED");
                    return;
                }

                // 5: per-frame UI verify (§12.4.3)
                if (!guard.VerifyBeforeFrame()) {
                    restoreAll();
                    fail("UI_VISIBILITY_CHANGED");
                    return;
                }

                // 4+6: acquire — AcquireNextFrame only returns on a NEW
                // presented frame, so success IS the new-frame confirm.
                DirectX::ScratchImage desktopImg;
                HRESULT hr = acquirer.AcquireFrame(desktopImg);
                for (int retry = 0; FAILED(hr) && hr != E_ABORT &&
                     retry < 4; ++retry) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    hr = acquirer.AcquireFrame(desktopImg);
                }
                if (FAILED(hr)) {
                    restoreAll();
                    fail("FRAME_ACQUIRE_FAILED");
                    return;
                }

                // 6b: metadata AT acquire time (main thread)
                const CamSample camState = SampleCamera();

                // 6c: crop the full-monitor image to the game render
                // area. Re-read the region every frame: the window must
                // not move or resize mid-sweep.
                const ClientRegion rgnNow = GetGameClientRegion();
                if (!rgnNow.valid ||
                    rgnNow.x != region.x || rgnNow.y != region.y ||
                    rgnNow.w != region.w || rgnNow.h != region.h) {
                    restoreAll();
                    fail(rgnNow.valid ? "GAME_WINDOW_MOVED" : rgnNow.error);
                    return;
                }
                DirectX::ScratchImage img;
                {
                    std::string cropErr;
                    if (!CropToRegion(desktopImg, region, img, cropErr)) {
                        restoreAll();
                        fail(cropErr);
                        return;
                    }
                }
                desktopImg.Release();

                // 7: validate the image
                const auto& meta = img.GetMetadata();
                if (meta.width == 0 || meta.height == 0 || !img.GetPixels()) {
                    restoreAll();
                    fail("IMAGE_VALIDATION_FAILED");
                    return;
                }
                // 7b: render-stagnation gate (run 6 lesson): a paused game
                // produces byte-identical frames. Hash pixels; if identical
                // to the previous frame, the render is frozen.
                // M2.2: the gate is back to ENFORCING for freeze runs.
                // In-game verification (2026-12-19, M2.1 build) answered the
                // M1 Hazard-B question definitively: with the freeze
                // genuinely engaged (stillFreeCamera + pivotSeeded) the
                // Desktop Duplication backend still presented distinct
                // frames every capture (stagnationStreakMax = 0 across the
                // whole sweep). TAA never fully converges on a real scene
                // within the settle window, so identical hashes remain a
                // reliable frozen-render signal in freeze mode too. The
                // observe-only phase (M2/M2.1) is closed.
                static_assert(sizeof(size_t) >= 8, "");
                const std::size_t pxBytes = img.GetPixelsSize();
                const std::size_t hash = std::hash<std::string_view>{}(
                    std::string_view(reinterpret_cast<const char*>(img.GetPixels()),
                                     std::min<std::size_t>(pxBytes, 1u << 20)));
                if (havePrevHash && hash == prevHash) {
                    ++stagnationStreak;
                    if (stagnationStreak > stagnationStreakMax)
                        stagnationStreakMax = stagnationStreak;
                    restoreAll();
                    fail("RENDER_STAGNATION");
                    return;
                } else {
                    stagnationStreak = 0;
                }
                prevHash    = hash;
                havePrevHash = true;
                if (!haveBase) {
                    basePos[0] = camState.pos[0];
                    basePos[1] = camState.pos[1];
                    basePos[2] = camState.pos[2];
                    haveBase = true;
                }
                const double drift = std::sqrt(
                    (camState.pos[0]-basePos[0])*(camState.pos[0]-basePos[0]) +
                    (camState.pos[1]-basePos[1])*(camState.pos[1]-basePos[1]) +
                    (camState.pos[2]-basePos[2])*(camState.pos[2]-basePos[2]));
                if (drift > 0.01) {   // §4.2 gate
                    restoreAll();
                    fail("PIVOT_DRIFT");
                    return;
                }

                // Frame indices are no longer plan indices (recovery frames
                // append); number sequentially from nextFrameIndex.
                wchar_t name[32];
                swprintf_s(name, L"Frame%04u.png", frameIndex);
                const auto pngPath = srcDir / name;
                const auto enc = encoder.Encode(img, pngPath, token);
                if (!enc.success) {
                    restoreAll();
                    fail(enc.error == "Cancelled" ? "CANCELLED"
                                                    : "ENCODE_FAILED");
                    return;
                }

                // M2.5: record the ACTUAL orientation of every captured
                // image (mandate: record actual orientations; the planner
                // grid is only the plan).
                // Yaw is stored RELATIVE to the domain centre, which is what
                // ValidateCoverage expects. (It was stored as a world heading,
                // so any view not facing north reported false coverage gaps.)
                realized.push_back(PanoramaScanPlanner::Capture{
                    cap.yawDeg, cap.pitchDeg,
                    cap.row, cap.column });

                // M2.1 honest metadata: re-verify at frame time —
                // never report a freeze that is not observably on.
                const bool frameFrozen = freezeEngaged && PanoramaFreeze::IsFrozen();
                if (frameFrozen)
                    ++framesFrozen;

                long long ts = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch())
                    .count();
                wchar_t jsonName[32];
                swprintf_s(jsonName, L"Frame%04u.json", frameIndex);
                WriteTextFile(srcDir / jsonName,
                    FrameMetadataJson(frameIndex,
                        camState, pin.centerYawDeg + cap.yawDeg, cap.pitchDeg,
                        static_cast<std::uint32_t>(meta.width),
                        static_cast<std::uint32_t>(meta.height), ts,
                        "DesktopDuplication+ClientCrop",
                        frameFrozen));

                {
                    std::lock_guard lk(g_progressMtx);
                    ++g_progress.capturesDone;
                }
            }   // while (captureListIndex < captureList.size())

            // ---- M2.7: lightweight geometric coverage validation (GCPA) ----
            // While the freeze is still held (camera still owned), validate
            // the REALIZED orientations against the REQUESTED domain with the
            // planner's exact footprint metric. On gaps, compute targeted
            // recovery captures and append them (bounded loop) instead of
            // failing late at stitch time. This is cheap (pure math, no
            // image work) and separates geometric verification from the
            // expensive final stitch (M2.8).
            //
            // One validation per pass of the outer loop: if recovery captures
            // are appended, the outer loop runs the sweep again to take them;
            // otherwise the outer loop ENDS so the camera, freeze and UI are
            // restored. (Without that exit the worker looped here forever:
            // camera never restored, cancel never seen, MCM locked.)
            bool recoveryPending = false;
            {
                PanoramaScanPlanner::Input rin = pin;
                rin.horizontalCoverageDeg = cfg.horizontalCoverageDeg;
                rin.verticalCoverageDeg   = cfg.verticalCoverageDeg;
                do {
                    predictedReport = PanoramaScanPlanner::ValidateCoverage(realized, rin);
                    predictedCoverageOk = predictedReport.domainCovered &&
                                          predictedReport.cornersCovered;
                    if (predictedCoverageOk || recoveryAttempts >= maxRecovery)
                        break;
                    // Recovery requires the preserved scene state: the same
                    // freeze session as the original sweep (M2.8). Without an
                    // observably-held freeze the scene is live — recovery
                    // captures could not be combined with the original set
                    // without mixing scene states, so they are refused.
                    if (!cfg.freezeSimulation || !PanoramaFreeze::IsFrozen()) {
                        recoveryRefusal = "SCENE_STATE_LOST";
                        break;
                    }
                    // Targeted recovery captures: the planner re-grids the
                    // REQUESTED domain with the realized frames PLUS one
                    // new frame per uncovered sample cluster — here we use
                    // the uncovered samples directly: each becomes a capture
                    // aimed at its (yaw, pitch), relative to the domain centre.
                    // Bound the batch (the samples are the first 32 only,
                    // clustered by coarse yaw/pitch buckets).
                    std::vector<std::pair<int,int>> buckets;
                    std::vector<PanoramaScanPlanner::Capture> targets;
                    for (const auto& s : predictedReport.uncoveredSamples) {
                        const int by = int(std::round(s.first / std::max(1.0, pin.hfovDeg * 0.5)));
                        const int bp = int(std::round(s.second / std::max(1.0, pin.vfovDeg * 0.5)));
                        bool dup = false;
                        for (const auto& b : buckets)
                            if (b.first == by && b.second == bp) { dup = true; break; }
                        if (dup)
                            continue;
                        buckets.emplace_back(by, bp);
                        PanoramaScanPlanner::Capture t;
                        t.yawDeg = s.first;      // relative to centerYaw (AimTo adds it)
                        t.pitchDeg = s.second;
                        t.row = -1; t.column = -1;   // recovery frame
                        targets.push_back(t);
                        if (targets.size() >= 16)
                            break;
                    }
                    if (targets.empty())
                        break;
                    ++recoveryAttempts;
                    logger::info("PanoramaCapture: recovery attempt {}: {} targeted captures",
                                 recoveryAttempts, targets.size());
                    {
                        std::lock_guard lk(g_progressMtx);
                        g_progress.captureTotal =
                            static_cast<std::uint32_t>(realized.size() + targets.size());
                    }
                    for (const auto& t : targets)
                        captureList.push_back(t);
                    recoveryPending = true;
                } while (false);   // single pass; "break" = nothing to recapture
                // Diagnostic record of the geometric verdict + recovery.
                {
                    std::ostringstream j;
                    j << "{\"requestedHorizontalCoverageDeg\":" << F(cfg.horizontalCoverageDeg)
                      << ",\"requestedVerticalCoverageDeg\":" << F(cfg.verticalCoverageDeg)
                      << ",\"acquisitionHorizontalCoverageDeg\":" << F(pin.horizontalCoverageDeg)
                      << ",\"acquisitionVerticalCoverageDeg\":" << F(pin.verticalCoverageDeg)
                      << ",\"overscanMarginHDeg\":" << F(plan.marginHDeg)
                      << ",\"overscanMarginVDeg\":" << F(plan.marginVDeg)
                      << ",\"predictedDomainCovered\":" << (predictedReport.domainCovered ? "true" : "false")
                      << ",\"predictedCornersCovered\":" << (predictedReport.cornersCovered ? "true" : "false")
                      << ",\"predictedUncoveredSamples\":" << predictedReport.uncoveredCount
                      << ",\"recoveryAttempts\":" << recoveryAttempts
                      << ",\"recoveryRefusal\":\"" << recoveryRefusal << "\""
                      << ",\"plannedFrames\":" << plan.captures.size()
                      << ",\"totalFrames\":" << realized.size() + (captureList.size() - captureListIndex)
                      << "}";
                    WriteTextFile(diagDir / L"CoveragePrediction.json", j.str());
                }
                if (!predictedCoverageOk && !recoveryPending) {
                    // The stitcher will still hard-fail on any real gap
                    // (INCOMPLETE_COVERAGE); here we log the honest state
                    // early so the user sees it in the diagnostics.
                    logger::warn("PanoramaCapture: predicted coverage incomplete after {} recovery "
                                 "attempts ({} uncovered samples){}", recoveryAttempts,
                                 predictedReport.uncoveredCount,
                                 recoveryRefusal.empty() ? "" :
                                 std::string(" — recovery refused: ") + recoveryRefusal);
                }
            }
            if (!recoveryPending)
                break;   // sweep complete: go on to the restore below
            }   // for(;;) capture/recovery outer loop

            // ---- M1 diagnostics: actor probe after the sweep + report ----
            // Probed while still frozen: after the release the actors are
            // already walking again.
            if (cfg.freezeSimulation) {
                const auto actorsAfter = PanoramaFreeze::SampleActors(32);
                // M2.2: 5.0-unit tolerance — the verified residual idle drift
                // under tfc-freeze is ~3 units; a real unfreeze shows up in
                // the hundreds/thousands of units (1468 measured 2026-12-18).
                const auto delta = PanoramaFreeze::CompareActors(actorsBefore, actorsAfter, 5.0);

                std::ostringstream j;
                j << "{\"freezeRequested\":true"
                  << ",\"freezeCallExecuted\":" << (freezeEng.callExecuted ? "true" : "false")
                  << ",\"stillFreeCameraAfterToggle\":" << (freezeEng.stillFreeCamera ? "true" : "false")
                  << ",\"timeFrozen\":" << (freezeEng.timeFrozen ? "true" : "false")
                  << ",\"framesFrozen\":" << framesFrozen
                  << ",\"framesTotal\":" << realized.size()
                  << ",\"freezeHeldForAllFrames\":" << (freezeEngaged && framesFrozen == realized.size() ? "true" : "false")
                  << ",\"pivotSeeded\":" << (freezeEng.pivotSeeded ? "true" : "false")
                  << ",\"wasFreeBeforeEngage\":" << (freezeDroppedState ? "true" : "false")
                  << ",\"freeStateDropped\":" << (freezeDroppedState ? "true" : "false")
                  << ",\"engagementError\":\"" << freezeEng.error << "\""
                  << ",\"actorsSampledBefore\":" << actorsBefore.size()
                  << ",\"actorsSampledAfter\":" << actorsAfter.size()
                  << ",\"actorsMatched\":" << delta.matched
                  << ",\"actorsMovedBeyondTolerance\":" << delta.moved
                  << ",\"actorMaxDisplacement\":" << F(delta.maxDisplacement)
                  << ",\"stagnationStreakMax\":" << stagnationStreakMax
                  << ",\"stagnationGateMode\":\"enforcing-freeze\""
                  << ",\"actorsBefore\":" << PanoramaFreeze::SampleJson(actorsBefore)
                  << ",\"actorsAfter\":" << PanoramaFreeze::SampleJson(actorsAfter)
                  << "}";
                WriteTextFile(diagDir / L"FreezeDiag.json", j.str());
                logger::info("PanoramaCapture: freeze diag: callExecuted={} dropped={} actors matched={} moved={} maxDisp={:.3f} stagnationStreakMax={}",
                             freezeEng.callExecuted, freezeDroppedState,
                             delta.matched, delta.moved,
                             delta.maxDisplacement, stagnationStreakMax);
            }

            // ---- Restore: freeze, camera, UI (§12.4.4 / §19) ----
            restoreAll();

            {
                std::lock_guard lk(g_progressMtx);
                g_progress.outputDir = base;
            }
            finish();
            logger::info("PanoramaCapture: completed {} frames in {}",
                         g_progress.capturesDone, base.string());
        } catch (const Cancelled&) {
            fail("CANCELLED");
        } catch (const std::exception& e) {
            logger::error("PanoramaCapture: exception: {}", e.what());
            fail("EXCEPTION");
        } catch (...) {
            fail("EXCEPTION");
        }
    }).detach();

    return true;
}

PanoramaCapture::Progress PanoramaCapture::Poll(std::string* a_resultJson)
{
    (void)a_resultJson;   // result JSON = ScanPlan.json + progress; Phase 5 consumes
    std::lock_guard lk(g_progressMtx);
    return g_progress;
}

bool PanoramaCapture::IsRunning()
{
    return g_running.load();
}
