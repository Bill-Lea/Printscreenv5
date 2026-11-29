#pragma once
// ============================================================
// PanoramaEdgeFill — spec §14.2.6 adapter (Phase 5.1 / 7c)
//
// Narrow, OpenCV-free interface between the geometric stitcher
// and the ported PhotoFileMergeV2 EdgeFillProcessor. OpenCV types
// never appear in this header (§2.2); only the .cpp includes it.
//
// Input: the stitched, output-referred panorama (BGRA bytes) and
// the stitcher's ground-truth coverage mask (8-bit, 255 = covered,
// §14.2.2). The coverage mask is the ONLY gap source.
//
// §14.2.4 adaptations applied here (marked "PrintscreenV5:" in
// the .cpp and in the ported processor):
//   - cropRect == the full region being filled; never cropped
//     (adaptiveSmallGapCrop forced false in EdgeFillParams)
//   - bleed margin and unconditional bleed ring disabled
//   - 360° horizontal wrap: regions are built with wrapped columns
//     (pad = pmSearchRadius + pmPatchSize) so fills across the
//     seam match on both sides; padding removed after filling
//   - polar warning when synthesized pixels lie at |lat| >= 75°
//   - memory limit (§18): above it, each connected gap region is
//     filled as its own ROI (bbox grown by the search radius);
//     the whole panorama is never copied into CV_32FC3
//   - cooperative cancellation between regions and inside the
//     processor; on cancellation nothing is published
//   - progress forwarded to the caller ("[EdgeFill] ...")
//   - cv::setNumThreads limited to the worker budget (§2.2)
//
// Honesty (§14.2.5): unfilled pixels are bit-identical (merge
// only under the fill mask AND the original holes); a skipped or
// failed fill is never reported as applied.
// ============================================================

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Panorama/PanoramaStitchShared.h"

namespace PanoramaEdgeFill
{
    struct Request
    {
        // Output geometry (wrap detection, polar classification).
        PanoramaShared::Domain domain;

        // EdgeFillParams::FillMode value: 0 NONE, 1 SEAMLESS_ONLY,
        // 2 INPAINT_ONLY, 3 HYBRID, 4 PATCHMATCH (default, §14.2.1).
        int fillMode = 4;

        // §14.2.5.3: refuse to fill above this raw uncovered share.
        double maxUncoveredPercent = 5.0;

        // §18: whole-image working-set budget. Above it the fill
        // runs per connected gap region.
        std::uint64_t memoryLimitBytes = 1024ull * 1024 * 1024;

        // PatchMatch parameters (EdgeFillParams defaults).
        int patchSize          = 9;
        int pyramidLevels      = 4;
        int iterationsPerLevel = 5;
        int searchRadius       = 384;

        // cv::setNumThreads budget (§2.2).
        int threadBudget = 2;

        std::function<bool()> isCancelled;
        std::function<void(const std::string&)> progress;
    };

    struct Result
    {
        bool          success   = false;   // no error
        bool          filled    = false;   // pixels were actually modified
        bool          cancelled = false;
        std::uint64_t uncoveredPixels  = 0;   // raw, before any mask growth
        double        uncoveredPercent = 0.0;
        double        fillRatio        = 0.0; // % of the processed area the gap covered
        std::uint64_t filledPixels       = 0;
        std::uint64_t polarFilledPixels  = 0;  // synthesized at |lat| >= 75°
        std::uint32_t regionsProcessed   = 0;
        bool          usedRegionOfInterest = false;
        double        processingTimeMs = 0.0;
        std::string   message;               // errors and honest skips
        std::vector<std::string> warnings;   // EDGE_FILL_LIMIT_EXCEEDED, polar, ...
        // W*H, 255 = synthesized. Only filled when filled == true.
        std::vector<std::uint8_t> fillMask;
    };

    // True when the plugin was built with OpenCV (edge fill
    // available). When false, Apply() returns an honest failure.
    bool Available();

    // Apply content-aware edge fill IN PLACE. bgra: W*H*4 (BGRA),
    // coverage: W*H (unchanged — it stays the ground truth).
    // Filled pixels get alpha 255; pixels still uncovered keep
    // alpha 0 (§14.2.3).
    Result Apply(std::vector<std::uint8_t>& a_bgra,
                 const std::vector<std::uint8_t>& a_coverage,
                 std::uint32_t a_width, std::uint32_t a_height,
                 const Request& a_req);
}
