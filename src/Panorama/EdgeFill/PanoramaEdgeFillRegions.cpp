// PanoramaEdgeFillRegions.cpp — OpenCV-free gap-region analysis.
#include "PanoramaEdgeFillRegions.h"

#include <algorithm>
#include <numeric>

namespace PanoramaEdgeFill::detail
{
    namespace
    {
        struct Run
        {
            std::uint32_t y, x0, x1;   // inclusive
        };

        struct DSU
        {
            std::vector<std::uint32_t> p;
            explicit DSU(std::size_t n) : p(n) { std::iota(p.begin(), p.end(), 0u); }
            std::uint32_t Find(std::uint32_t a)
            {
                while (p[a] != a) {
                    p[a] = p[p[a]];
                    a = p[a];
                }
                return a;
            }
            void Unite(std::uint32_t a, std::uint32_t b)
            {
                a = Find(a);
                b = Find(b);
                if (a != b)
                    p[std::max(a, b)] = std::min(a, b);
            }
        };

        // Do two regions overlap (optionally allowing a shift of
        // k*W in x for the 360° seam)? Returns the shift used.
        bool Overlaps(const Region& a, const Region& b, int a_W, bool a_wrap, int& a_shift)
        {
            const int shifts[3] = { 0, a_W, -a_W };
            const int nShift = a_wrap ? 3 : 1;
            if (a.y1 < b.y0 || b.y1 < a.y0)
                return false;
            for (int i = 0; i < nShift; ++i) {
                const int s = shifts[i];
                if (!(a.x1 < b.x0 + s || b.x1 + s < a.x0)) {
                    a_shift = s;
                    return true;
                }
            }
            return false;
        }
    }

    namespace
    {
        struct Box
        {
            int x0 = 1 << 30, x1 = -(1 << 30), y0 = 1 << 30, y1 = -(1 << 30);
            bool seam = false, used = false;
        };

        // 8-connected components of zero-valued cells in a byte grid
        // (run-length union-find). Seam components (wrap) get their
        // left-half runs shifted by one turn so their box is contiguous.
        std::vector<Box> ComponentBoxes(const std::uint8_t* a_grid, std::uint32_t a_W,
                                        std::uint32_t a_H, bool a_wrap)
        {
            const int W = static_cast<int>(a_W), H = static_cast<int>(a_H);
            std::vector<Run> runs;
            std::vector<std::size_t> rowStart(a_H + 1, 0);
            for (std::uint32_t y = 0; y < a_H; ++y) {
                rowStart[y] = runs.size();
                const std::uint8_t* row = a_grid + static_cast<std::size_t>(y) * a_W;
                std::uint32_t x = 0;
                while (x < a_W) {
                    if (row[x]) { ++x; continue; }
                    const std::uint32_t x0 = x;
                    while (x < a_W && !row[x]) ++x;
                    runs.push_back({ y, x0, x - 1 });
                }
            }
            rowStart[a_H] = runs.size();
            std::vector<Box> result;
            if (runs.empty())
                return result;

            DSU dsu(runs.size());
            for (std::uint32_t y = 1; y < a_H; ++y) {
                std::size_t i = rowStart[y - 1], j = rowStart[y];
                const std::size_t ie = rowStart[y], je = rowStart[y + 1];
                while (i < ie && j < je) {
                    const Run& a = runs[i];
                    const Run& b = runs[j];
                    if (a.x0 <= b.x1 + 1 && b.x0 <= a.x1 + 1)
                        dsu.Unite(static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(j));
                    if (a.x1 < b.x1) ++i; else ++j;
                }
            }
            std::vector<std::uint8_t> seam(runs.size(), 0);
            if (a_wrap) {
                for (std::uint32_t y = 0; y < a_H; ++y) {
                    for (std::size_t i = rowStart[y]; i < rowStart[y + 1]; ++i) {
                        if (runs[i].x0 != 0)
                            continue;
                        for (int dy = -1; dy <= 1; ++dy) {
                            const int yy = static_cast<int>(y) + dy;
                            if (yy < 0 || yy >= H)
                                continue;
                            // the last run of a row is the only one that can end at W-1
                            const std::size_t jb = rowStart[yy], je = rowStart[yy + 1];
                            if (je > jb && runs[je - 1].x1 == a_W - 1) {
                                dsu.Unite(static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(je - 1));
                                seam[i] = seam[je - 1] = 1;
                            }
                        }
                    }
                }
            }
            std::vector<Box> boxes(runs.size());
            for (std::size_t i = 0; i < runs.size(); ++i)
                if (seam[i])
                    boxes[dsu.Find(static_cast<std::uint32_t>(i))].seam = true;
            for (std::size_t i = 0; i < runs.size(); ++i) {
                Box& b = boxes[dsu.Find(static_cast<std::uint32_t>(i))];
                const Run& r = runs[i];
                int x0 = static_cast<int>(r.x0), x1 = static_cast<int>(r.x1);
                if (b.seam && (x0 + x1) / 2 < W / 2) {
                    x0 += W;
                    x1 += W;
                }
                b.used = true;
                b.x0 = std::min(b.x0, x0);
                b.x1 = std::max(b.x1, x1);
                b.y0 = std::min(b.y0, static_cast<int>(r.y));
                b.y1 = std::max(b.y1, static_cast<int>(r.y));
            }
            for (const Box& b : boxes)
                if (b.used)
                    result.push_back(b);
            return result;
        }
    }

    std::vector<Region> FindGapRegions(const std::uint8_t* a_coverage,
                                       std::uint32_t a_W, std::uint32_t a_H,
                                       bool a_wrap, int a_grow)
    {
        std::vector<Region> out;
        if (!a_coverage || a_W == 0 || a_H == 0)
            return out;
        const int W = static_cast<int>(a_W), H = static_cast<int>(a_H);

        // ---- Components at pixel precision ----
        std::vector<Box> boxes = ComponentBoxes(a_coverage, a_W, a_H, a_wrap);
        if (boxes.empty())
            return out;

        // Many scattered specks: cluster on a coarse cell grid first so
        // the pairwise merge below stays cheap. Cells are a_grow px, the
        // same distance at which grown boxes would overlap anyway.
        constexpr std::size_t kMaxBoxes = 2048;
        if (boxes.size() > kMaxBoxes) {
            const int C = std::max(32, a_grow);
            const std::uint32_t gw = static_cast<std::uint32_t>((W + C - 1) / C);
            const std::uint32_t gh = static_cast<std::uint32_t>((H + C - 1) / C);
            std::vector<std::uint8_t> grid(static_cast<std::size_t>(gw) * gh, 255);
            for (std::uint32_t y = 0; y < a_H; ++y) {
                const std::uint8_t* row = a_coverage + static_cast<std::size_t>(y) * a_W;
                std::uint8_t* cellRow = grid.data() + static_cast<std::size_t>(y / C) * gw;
                for (std::uint32_t x = 0; x < a_W; ++x)
                    if (!row[x])
                        cellRow[x / C] = 0;
            }
            boxes = ComponentBoxes(grid.data(), gw, gh, a_wrap);
            // Cell boxes -> pixels. Seam boxes had their left-half cells
            // shifted by gw cells (gw*C px, slightly more than one turn W
            // when C does not divide W); that only ENLARGES the box by
            // less than one cell, which is harmless for an ROI.
            for (Box& b : boxes) {
                b.x0 = b.x0 * C;
                b.x1 = std::min(b.x1 * C + C - 1, b.seam ? (2 * W - 1) : (W - 1));
                b.y0 = b.y0 * C;
                b.y1 = std::min(b.y1 * C + C - 1, H - 1);
            }
        }

        // ---- Grow by the PatchMatch reach ----
        auto clampFull = [&](Region& g) {
            if (a_wrap) {
                if (g.Width() >= W) {   // spans the whole turn: whole padded width
                    g.x0 = -a_grow;
                    g.x1 = W - 1 + a_grow;
                }
            } else {
                g.x0 = std::max(0, g.x0);
                g.x1 = std::min(W - 1, g.x1);
            }
            g.y0 = std::max(0, g.y0);
            g.y1 = std::min(H - 1, g.y1);
        };
        for (const Box& b : boxes) {
            Region g;
            g.x0 = b.x0 - a_grow;
            g.x1 = b.x1 + a_grow;
            g.y0 = b.y0 - a_grow;
            g.y1 = b.y1 + a_grow;
            clampFull(g);
            out.push_back(g);
        }

        // ---- Merge overlapping regions until stable ----
        bool merged = true;
        while (merged && out.size() > 1) {
            merged = false;
            for (std::size_t i = 0; i < out.size(); ++i)
                for (std::size_t j = i + 1; j < out.size();) {
                    int s = 0;
                    if (!Overlaps(out[i], out[j], W, a_wrap, s)) {
                        ++j;
                        continue;
                    }
                    Region m;
                    m.x0 = std::min(out[i].x0, out[j].x0 + s);
                    m.x1 = std::max(out[i].x1, out[j].x1 + s);
                    m.y0 = std::min(out[i].y0, out[j].y0);
                    m.y1 = std::max(out[i].y1, out[j].y1);
                    clampFull(m);
                    out[i] = m;
                    out.erase(out.begin() + static_cast<std::ptrdiff_t>(j));
                    merged = true;   // out[i] grew: rescan from j = i+1 next pass
                }
        }
        // Normalise: keep x0 within [-W, W) so WrapX stays cheap.
        for (Region& g : out) {
            while (g.x0 >= W) { g.x0 -= W; g.x1 -= W; }
            while (g.x0 < -W) { g.x0 += W; g.x1 += W; }
        }
        return out;
    }
}
