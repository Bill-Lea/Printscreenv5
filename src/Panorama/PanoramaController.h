#pragma once
#include <cstdint>
#include <functional>
#include <string>

// ============================================================
// PanoramaController — Phase 8 orchestration (spec §20, §21, §23)
//
// One TakePanorama request = one background run:
//
//   Validating -> Capturing (camera + UI owned, §12)
//              -> Stitching / Encoding (§13-§18; M2.2: edge fill removed)
//              -> Completed | Failed | Cancelled
//
// Output naming (no overwrites, matches the screenshot pattern
// SS_YYYYMMDD_HHMMSS_mmm):
//
//   <root>\Panorama_YYYYMMDD_HHMMSS_mmm\   (one folder per panorama)
//       Panorama_YYYYMMDD_HHMMSS_mmm.<png|jpg|tif|bmp>
//       Panorama_YYYYMMDD_HHMMSS_mmm.json        (§24 metadata)
//       Source\                                  (deleted after success
//                                                 unless KeepSourceImages)
//       Diagnostics\                             (ScanPlan, coverage, report)
//
// Exactly one completion callback per accepted request (§21.4).
// The callback runs on the controller's worker thread; Bindings
// turns it into the PrintScreenPanoramaComplete mod event. The UI
// has already been restored by the capture stage at that point
// (§21.2: event after the UI restore).
//
// Status codes (numArg packing in Bindings):
//   0 success, 1 cancelled, 2 error, 3 success with warnings
// ============================================================
class PanoramaController
{
public:
    struct Request
    {
        std::wstring rootPath;                 // the user's screenshot folder
        std::string  imageType       = "png";  // png, jpg, tif, bmp (§22)
        float        jpgQuality      = 0.95f;  // 0..1
        double       horizontalCoverage = 180.0;
        double       verticalCoverage   = 90.0;
        double       cameraFOV       = 0.0;    // 0 = use the game's FOV
        double       minimumOverlapPercent = 30.0;
        int          projection      = 0;      // 0 equirect, 1 cylindrical, 2 rectilinear
        int          outputWidth     = 8192;
        bool         keepSourceImages = false;
        // Deprecated (M2.2): edge fill was removed from the pipeline.
        // Kept for Papyrus-signature compatibility; the value is ignored
        // and never invokes any completion algorithm.
        bool         edgeFill        = false;
        // M1 (spec §4.5): freeze the simulation during capture. The mod
        // always asks for it.
        bool         freezeSimulation = true;
    };

    enum Status : int
    {
        kSuccess             = 0,
        kCancelled           = 1,
        kError               = 2,
        kSuccessWithWarnings = 3
    };

    // a_status: Status above. a_json: completion payload (§21.2).
    using CompletionFn = std::function<void(int a_status, const std::string& a_json)>;

    // Validates and starts the run. Returns "" when accepted, otherwise a
    // rejection reason starting with "Error: " (no completion event then).
    static std::string Start(const Request& a_req, std::uint32_t a_sequence, CompletionFn a_done);

    static bool  IsBusy();              // any stage running
    static bool  OwnsCameraOrUI();      // validating or capturing (TakePhoto must wait, §20)
    static bool  Cancel();              // cooperative; false if nothing is running
    static float GetProgress();         // 0..1
    static std::string GetStatus();     // "<State>: <detail>"
    static int   GetImageCount();       // planned source frames (0 until planned)
    static int   GetCapturedCount();    // frames acquired so far

    // "Panorama_YYYYMMDD_HHMMSS_mmm" (local time).
    static std::wstring MakeTimestampName();
};
