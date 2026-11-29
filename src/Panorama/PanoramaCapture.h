#pragma once
#include "capture/CancellationToken.h"
#include <cstdint>
#include <string>

// ============================================================
// PanoramaCapture (spec §12) — Phase 4
//
// Drives a Phase 3 scan plan through the Phase 2 camera + UI
// guard and captures one source image per planned orientation
// using the existing Desktop Duplication infrastructure
// (FrameAcquirer), storing PNG + per-frame JSON metadata
// (spec §8.2) into <basePath>\Source\ and the ScanPlan into
// <basePath>\Diagnostics\ (spec §23 layout).
//
// Capture sequence (§12.1):
//   UI guard acquire (hide + verify + settle) BEFORE any camera
//   movement, then per orientation:
//     1-2. AimTo + verify position fixed + orientation
//     3.   wait settleMs (settle-frames approximation until
//          T1.7; see §12.2 note below)
//     4.   confirm a NEW frame is available — AcquireNextFrame
//          only returns when the compositor presents a new
//          frame, so a successful acquire IS the new-frame
//          confirmation (no fixed sleep accepted as sync).
//     5.   per-frame UI verify (§12.4.3, rehide budget)
//     6.   acquire image + camera metadata on the main thread
//     7.   validate (non-empty, expected size)
//     8.   encode PNG + write FrameNNNN.json
//   After the last orientation: camera restore, THEN UI restore
//   (§19 / §12.4.4 order).
//
// §12.2 caveat (documented): Desktop Duplication cannot
// guarantee the presented frame corresponds to the requested
// orientation (presentation latency, overlays). The per-frame
// metadata records the camera state at acquire time so Phase 5
// stitches with ACTUAL orientations; any residual mismatch is
// bounded by the settle interval and reported in the result.
// True render-target capture (future backend) removes this.
//
// Threading: Start() spawns a worker (Phase 2 lesson — never
// block the main thread during a sweep); engine touches marshal
// via GameThread::RunOnMainThread. Poll() reports progress.
// ============================================================
class PanoramaCapture
{
public:
    struct Config
    {
        std::wstring basePath;              // e.g. ...\Printscreen\Panorama001
        double horizontalCoverageDeg = 180.0;
        double verticalCoverageDeg   = 60.0;
        double minimumOverlap        = 0.30;
        double centerPitchDeg        = 0.0;
        // 0 = read live FOV from GameCamera at start
        double hfovDeg               = 0.0;
        std::uint32_t sourceWidth    = 0;   // 0 = detect from first frame
        std::uint32_t sourceHeight   = 0;
        std::uint32_t settleMs       = 250; // per-orientation settle (§12.1.4)
        std::uint32_t uiTimeoutMs    = 2000;
        std::uint32_t maxRehides     = 2;
        std::uint32_t maxReacquireAttempts = 16; // DXGI retry budget per frame
        int          pngCompression  = 6;
    };

    struct Progress
    {
        std::uint32_t capturesDone{ 0 };
        std::uint32_t captureTotal{ 0 };
        bool          running{ false };
        bool          succeeded{ false };
        std::string   error;        // machine-readable failure code
        std::wstring  outputDir;
    };

    // Start an async capture session. Returns false if one is
    // already running. Cancels via the returned token.
    static bool Start(const Config& a_cfg, CancellationToken::Ptr a_token);

    // Poll progress/result. Also returns the final result JSON
    // in a_resultJson when the run has finished.
    static Progress Poll(std::string* a_resultJson = nullptr);

    static bool IsRunning();
};
