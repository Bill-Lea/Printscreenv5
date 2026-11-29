#pragma once
// ============================================================
// PanoramaEdgeFillRegions — OpenCV-free gap-region analysis for
// the edge-fill adapter (spec §14.2.4 "large outputs", §18).
//
// Finds the 8-connected components of uncovered pixels with a
// run-length union-find (memory proportional to the number of
// hole runs, never a W*H label image), grows each bounding box by
// the PatchMatch reach (pmSearchRadius + pmPatchSize) and merges
// overlapping boxes. In 360° mode the left and right columns are
// the same meridian: components are joined across the seam and a
// region may extend past either edge (x < 0 or x >= W); its
// columns are then read modulo W.
// ============================================================

#include <cstddef>
#include <cstdint>
#include <vector>

namespace PanoramaEdgeFill::detail
{
    struct Region
    {
        int x0 = 0, y0 = 0, x1 = -1, y1 = -1;   // inclusive; x may exceed [0, W)
        int Width() const { return x1 - x0 + 1; }
        int Height() const { return y1 - y0 + 1; }
    };

    // x modulo W in wrap mode; clamped otherwise.
    inline std::size_t WrapX(int a_x, std::uint32_t a_W, bool a_wrap)
    {
        const int W = static_cast<int>(a_W);
        if (a_wrap) {
            int m = a_x % W;
            if (m < 0)
                m += W;
            return static_cast<std::size_t>(m);
        }
        return static_cast<std::size_t>(a_x < 0 ? 0 : (a_x >= W ? W - 1 : a_x));
    }

    // coverage: W*H, 0 = hole. a_grow: pixels added on every side.
    std::vector<Region> FindGapRegions(const std::uint8_t* a_coverage,
                                       std::uint32_t a_W, std::uint32_t a_H,
                                       bool a_wrap, int a_grow);
}
