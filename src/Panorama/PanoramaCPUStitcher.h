#pragma once
// ============================================================
// PanoramaCPUStitcher — CPU reference implementation
// (spec §13, §14, §15; Phase 5, banded in Phase 7d)
//
// Inverse reprojection with feather blending in LINEAR light.
// Engine-free (std-only): no RE::, no external image libraries.
//
// METHOD (§13.1, per destination pixel):
//   1. world direction from the output pixel, per projection
//      (PanoramaShared::PixelToDirection — equirectangular,
//      cylindrical or rectilinear)
//   2. camera coords: x = d·right, y = d·up, z = d·fwd
//   3. project: u = fx·x/z + cx, v = cy − fy·y/z   (§13.3)
//   4. reject z <= 0 or (u,v) outside [0,W-1]×[0,H-1]
//   5. skip static-overlay pixels (§12.4.5)
//   6. bilinear sample in linear light (§13.4)
//   7. border-distance feather weight (§14)
//   8. Σ(c·w·gain)/Σw, encode sRGB
//
// Coverage (§14.2.2): 255 where at least one contribution with
// positive weight was accumulated, else 0. Uncovered pixels are
// written as (0,0,0,0) — alpha 0 (§14.2.5.5). They are NOT
// filled or smeared here; content-aware fill is the optional,
// separately reported edge-fill step (§14.2).
//
// Output is produced in horizontal bands (§15 tiled processing).
// Stitch(in) assembles the whole image (testing / edge fill);
// Stitch(in, sink) streams bands to the caller so very large
// outputs never exist as one buffer (§17.1, §18).
//
// Threads: up to Input::threadBudget workers per band (§2.2
// spirit: leave the game headroom). Cooperative cancellation
// between row chunks (§15).
// ============================================================

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "PanoramaStitchShared.h"

namespace PanoramaCPUStitcher
{
    using SourceFrame = PanoramaShared::SourceFrame;

    struct Input
    {
        std::vector<SourceFrame> frames;

        // Output angular domain (degrees); see PanoramaShared::Domain.
        double horizontalCoverageDeg = 180.0;
        double verticalCoverageDeg   = 60.0;
        double yawCenterDeg   = 0.0;
        double centerPitchDeg = 0.0;

        std::uint32_t outputWidth  = 8192;
        std::uint32_t outputHeight = 0;   // 0 = derived (§17)

        // Feather width as a fraction of the source min dimension.
        double featherFraction = 0.25;

        PanoramaShared::Projection projection =
            PanoramaShared::Projection::Equirectangular;

        // Exposure gain compensation (§12.3).
        bool gainCompensation = true;

        // Rows per band handed to the sink (and per thread chunk
        // scheduling unit = tileRows).
        std::uint32_t bandRows = 256;
        std::uint32_t tileRows = 16;

        // Worker threads; 0 = min(hardware-1, 8).
        std::uint32_t threadBudget = 0;

        // Optional pre-computed sources (gains + overlay mask) so
        // a GPU->CPU fallback does not redo the CPU pre-stage.
        const PanoramaShared::PreparedSources* prepared = nullptr;

        // Cooperative cancellation; true = cancel.
        std::function<bool()> isCancelled;
        PanoramaShared::ProgressFn progress;
    };

    struct Result
    {
        bool            success = false;
        std::string     error;

        // Filled only by Stitch(in) (whole-image mode).
        std::vector<std::uint8_t> outBGRA;     // W*H*4
        std::vector<std::uint8_t> coverage;    // W*H, 255/0

        std::uint64_t   uncoveredPixels  = 0;
        double          uncoveredPercent = 0.0;

        std::uint32_t   width = 0, height = 0;
        double          processingTimeMs = 0.0;

        std::vector<double> frameGains;        // applied gains
        std::uint64_t   overlayMaskedPixels = 0;
    };

    // Whole-image stitch (assembles all bands).
    Result Stitch(const Input& a_in);

    // Streaming stitch: bands go to a_sink in order; Result has no
    // pixel buffers.
    Result Stitch(const Input& a_in, const PanoramaShared::BandSink& a_sink);
}
