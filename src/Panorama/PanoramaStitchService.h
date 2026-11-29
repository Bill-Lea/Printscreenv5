#pragma once
#include "capture/CancellationToken.h"
#include <cstdint>
#include <string>

// ============================================================
// PanoramaStitchService — in-game stitch surface
// (spec §13-§18, §14.2; Phases 5, 5.1, 6, 7)
//
// Stitches an existing capture session on a worker thread:
//
//   <basePath>\Source\FrameNNNN.png + FrameNNNN.json   (input, §12 / §8.2)
//   <basePath>\Diagnostics\ScanPlan.json                (input, §11)
//   ->
//   <basePath>\<stem>.<ext>                             (output; PNG/TIFF alpha 0 = uncovered)
//   <basePath>\<stem>.json                              (§24 metadata, schemaVersion 1.0)
//
// Pipeline:
//   1. read plan + frame metadata, validate the domain (§5, §17)
//   2. memory estimate BEFORE decoding (§18); choose
//        streamed  : bands go straight to the PNG encoder
//                    (no whole-image buffer; any size, incl. 32768)
//        whole     : bands assembled into one image — only when
//                    edge fill is requested and it fits the limit
//   3. decode sources, shared pre-stage (overlay mask + gains)
//   4. backend (§16.3): Automatic = D3D11 compute, CPU fallback
//      (logged, reported); CPU only; GPU only (A/B testing)
//   5. coverage measurement + expected/unexpected classification
//      (§14.2.5.1-2), resolution-density warning (§17)
//   6. optional content-aware edge fill (§14.2), honest reporting
//   7. encode, report
//
// No RE:: types — filesystem + compute only, safe off the game
// thread. §23: an existing Pano.png is refused unless overwrite.
// ============================================================
class PanoramaStitchService
{
public:
    enum class Backend : int
    {
        Automatic = 0,   // GPU, fall back to CPU on failure (§16.3)
        CPU       = 1,
        GPU       = 2    // no fallback (testing / A-B)
    };

    struct Options
    {
        std::uint32_t outputWidth = 0;      // 0 = 8192
        bool          overwrite   = false;
        // -1 = equirectangular (or the plan's "projection" if present),
        //  0 = equirectangular, 1 = cylindrical, 2 = rectilinear
        int           projection  = -1;
        bool          edgeFill    = false;  // §4.8 / §14.2.1
        double        edgeFillMaxPercent = 5.0;   // §14.2.5.3
        int           edgeFillMode = 4;     // EdgeFillParams::FillMode (4 = PATCHMATCH)
        Backend       backend     = Backend::Automatic;
        // §18 memory limit in MiB; 0 = automatic (60% of available
        // physical memory, clamped to 1..16 GiB).
        std::uint32_t memoryLimitMB = 0;
        // Worker threads for CPU stitching and OpenCV; 0 = automatic
        // (half the hardware threads, 1..6) so the game keeps headroom.
        std::uint32_t threadBudget = 0;
        // Output naming / format (§22, §23). The image is written as
        // <basePath>\<outputStem><ext> and the §24 metadata as
        // <basePath>\<outputStem>.json. imageType: png (default), jpg,
        // tif or bmp; JPEG/BMP lose the alpha (coverage) channel.
        std::wstring  outputStem = L"Pano";
        std::string   imageType  = "png";
        float         jpgQuality = 0.95f;
        // Recorded in the metadata only (§8.1: requested vs effective FOV).
        double        requestedCameraFOV = 0.0;
    };

    struct Progress
    {
        bool        running{ false };
        bool        succeeded{ false };
        std::string error;        // machine-readable failure code
        std::string resultJson;   // full report when finished
        std::string status;       // human-readable current step
        double      percent{ 0.0 };
    };

    static bool Start(const std::wstring& a_basePath, const Options& a_options,
                      CancellationToken::Ptr a_token);

    // Phase 5 signature (equirectangular, Automatic backend, no fill).
    static bool Start(const std::wstring& a_basePath, std::uint32_t a_outputWidth,
                      bool a_overwrite, CancellationToken::Ptr a_token);

    static Progress Poll();
    static bool IsRunning();
    // Cooperative cancel of the running stitch. False if none.
    static bool Cancel();
};
