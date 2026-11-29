// PanoramaEdgeFill.cpp — spec §14.2.6 adapter implementation.
//
// Built in two flavours:
//   PRINTSCREEN_HAS_OPENCV defined  -> real fill via the ported
//                                      PhotoFileMergeV2 EdgeFillProcessor
//   not defined (OpenCV not found)   -> Available() == false and
//                                      Apply() reports an honest failure
// The gap-region analysis below is OpenCV-free in both flavours.
#include "PanoramaEdgeFill.h"
#include "PanoramaEdgeFillRegions.h"

#if defined(PRINTSCREEN_HAS_OPENCV)
#    include "EdgeFillProcessor.h"
#    include <opencv2/core.hpp>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>

namespace PanoramaEdgeFill
{
#if !defined(PRINTSCREEN_HAS_OPENCV)

    bool Available() { return false; }

    Result Apply(std::vector<std::uint8_t>& a_bgra,
                 const std::vector<std::uint8_t>& a_coverage,
                 std::uint32_t a_width, std::uint32_t a_height,
                 const Request& a_req)
    {
        (void)a_bgra;
        (void)a_req;
        Result res;
        const std::size_t n = static_cast<std::size_t>(a_width) * a_height;
        if (a_coverage.size() >= n && n > 0) {
            for (std::size_t i = 0; i < n; ++i)
                if (!a_coverage[i]) ++res.uncoveredPixels;
            res.uncoveredPercent = 100.0 * double(res.uncoveredPixels) / double(n);
        }
        res.success = false;
        res.message = "EDGE_FILL_UNAVAILABLE: plugin built without OpenCV (spec 2.2)";
        res.warnings.push_back("EDGE_FILL_FAILED");
        return res;
    }

#else

    bool Available() { return true; }

    namespace
    {
        // Working-set estimate per processed pixel: 8-bit BGR copy (3)
        // + CV_32FC3 working image (12) + 8-bit staging/result copies
        // (6) + masks (3) + PatchMatch tile pyramid/NNF/confidence
        // headroom (16). Conservative on purpose (§18).
        constexpr std::uint64_t kBytesPerProcessedPx = 40;

        double Ms(std::chrono::steady_clock::time_point a_t0)
        {
            return std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - a_t0).count();
        }

        std::string Pct(double a_v)
        {
            char b[32];
            std::snprintf(b, sizeof b, "%.4f%%", a_v);
            return b;
        }
    }

    namespace
    {
        // Restores OpenCV's thread count on scope exit.
        struct CvThreadGuard
        {
            int prev;
            explicit CvThreadGuard(int a_budget) : prev(cv::getNumThreads())
            {
                if (a_budget > 0)
                    cv::setNumThreads(a_budget);   // §2.2: do not starve the game
            }
            ~CvThreadGuard() { cv::setNumThreads(prev); }
        };
    }

    Result Apply(std::vector<std::uint8_t>& a_bgra,
                 const std::vector<std::uint8_t>& a_coverage,
                 std::uint32_t a_width, std::uint32_t a_height,
                 const Request& a_req)
    {
        Result res;
        const auto t0 = std::chrono::steady_clock::now();
        const std::uint32_t W = a_width, H = a_height;
        const std::size_t n = static_cast<std::size_t>(W) * H;
        auto report = [&](const std::string& a_msg) {
            if (a_req.progress)
                a_req.progress("[EdgeFill] " + a_msg);
        };
        auto cancelled = [&]() { return a_req.isCancelled && a_req.isCancelled(); };
        auto finish = [&]() {
            res.processingTimeMs = Ms(t0);
            return res;
        };

        // ---- §14.2.2: the coverage mask is mandatory and must match ----
        if (n == 0 || a_bgra.size() < n * 4 || a_coverage.size() != n) {
            res.success = false;
            res.message = "coverage mask missing or size mismatch";
            res.warnings.push_back("EDGE_FILL_FAILED");
            report("Failed: " + res.message);
            return finish();
        }

        // ---- §14.2.5.1: raw pre-fill coverage, always measured ----
        for (std::size_t i = 0; i < n; ++i)
            if (!a_coverage[i]) ++res.uncoveredPixels;
        res.uncoveredPercent = 100.0 * double(res.uncoveredPixels) / double(n);
        report("pre-fill uncovered: " + std::to_string(res.uncoveredPixels) + " px (" +
               Pct(res.uncoveredPercent) + ")");

        if (res.uncoveredPixels == 0) {
            res.success = true;
            res.message = "No edge-fill change was required";
            report(res.message);
            return finish();
        }
        // §14.2.1: NONE with edgeFill=true is an honest, logged skip.
        if (a_req.fillMode == EdgeFillParams::NONE) {
            res.success = true;
            res.message = "Edge fill requested with fill mode NONE: nothing to do";
            report(res.message);
            return finish();
        }
        // ---- §14.2.5.3: fill limit on the RAW uncovered share ----
        if (res.uncoveredPercent > a_req.maxUncoveredPercent) {
            res.success = true;
            res.message = "EDGE_FILL_LIMIT_EXCEEDED";
            res.warnings.push_back("EDGE_FILL_LIMIT_EXCEEDED: raw uncovered " +
                                   Pct(res.uncoveredPercent) + " > limit " +
                                   Pct(a_req.maxUncoveredPercent) +
                                   "; panorama written unfilled");
            report(res.warnings.back());
            return finish();
        }

        // ---- Regions: whole image, or one ROI per connected gap (§18) ----
        // PrintscreenV5 (spec §14.2.4): 360° wrap — regions may extend past
        // either edge; their columns are read modulo W.
        const bool wrap = a_req.domain.hCov >= 360.0 - 1e-6 &&
                          a_req.domain.projection != PanoramaShared::Projection::Rectilinear;
        const int grow = std::max(1, a_req.searchRadius) + std::max(1, a_req.patchSize);

        std::vector<detail::Region> regions;
        const std::uint64_t wholeW = static_cast<std::uint64_t>(W) + (wrap ? 2ull * grow : 0ull);
        const std::uint64_t wholeBytes = wholeW * H * kBytesPerProcessedPx;
        if (wholeBytes <= a_req.memoryLimitBytes) {
            detail::Region r;
            r.x0 = wrap ? -grow : 0;
            r.x1 = wrap ? static_cast<int>(W) - 1 + grow : static_cast<int>(W) - 1;
            r.y0 = 0;
            r.y1 = static_cast<int>(H) - 1;
            regions.push_back(r);
            report("processing the whole panorama (" + std::to_string(wholeW) + "x" +
                   std::to_string(H) + (wrap ? ", 360-degree wrap padding" : "") + ")");
        } else {
            // PrintscreenV5 (spec §14.2.4): above the memory limit the whole
            // image is never copied into CV_32FC3 — fill per gap region.
            regions = detail::FindGapRegions(a_coverage.data(), W, H, wrap, grow);
            res.usedRegionOfInterest = true;
            report("memory limit: " + std::to_string(regions.size()) +
                   " gap region(s) processed as ROIs");
        }

        // Pending writes; applied only when every region succeeded and
        // nothing was cancelled (§14.2.4: no partial fill is published).
        std::vector<std::size_t>  pendIdx;
        std::vector<std::uint8_t> pendBgr;

        CvThreadGuard threads(a_req.threadBudget);
        try {
            for (std::size_t ri = 0; ri < regions.size(); ++ri) {
                if (cancelled()) {
                    res.success = false;
                    res.cancelled = true;
                    res.message = "CANCELLED";
                    report("cancelled; nothing published");
                    return finish();
                }
                const auto& rg = regions[ri];
                const int rw = rg.x1 - rg.x0 + 1;
                const int rh = rg.y1 - rg.y0 + 1;
                const std::uint64_t rBytes =
                    static_cast<std::uint64_t>(rw) * rh * kBytesPerProcessedPx;
                if (rBytes > a_req.memoryLimitBytes && res.usedRegionOfInterest) {
                    res.success = false;
                    res.message = "gap region " + std::to_string(rw) + "x" + std::to_string(rh) +
                                  " exceeds the edge-fill memory limit";
                    res.warnings.push_back("EDGE_FILL_FAILED");
                    report("Failed: " + res.message);
                    return finish();
                }

                // Region image (8-bit BGR) + alpha (255 covered / 0 hole),
                // columns wrapped modulo W in 360° mode.
                cv::Mat img(rh, rw, CV_8UC3);
                cv::Mat alpha(rh, rw, CV_8UC1);
                for (int ly = 0; ly < rh; ++ly) {
                    const std::size_t gy = static_cast<std::size_t>(rg.y0 + ly);
                    std::uint8_t* ip = img.ptr<std::uint8_t>(ly);
                    std::uint8_t* ap = alpha.ptr<std::uint8_t>(ly);
                    for (int lx = 0; lx < rw; ++lx) {
                        const std::size_t gx = detail::WrapX(rg.x0 + lx, W, wrap);
                        const std::size_t g = gy * W + gx;
                        const std::uint8_t* s = a_bgra.data() + g * 4;
                        ip[lx * 3 + 0] = s[0];
                        ip[lx * 3 + 1] = s[1];
                        ip[lx * 3 + 2] = s[2];
                        ap[lx] = a_coverage[g] ? 255 : 0;
                    }
                }

                EdgeFillParams params;
                params.enabled = true;   // §14.2.1: set from edgeFill (true here)
                params.mode = static_cast<EdgeFillParams::FillMode>(a_req.fillMode);
                params.pmPatchSize = a_req.patchSize;
                params.pmPyramidLevels = a_req.pyramidLevels;
                params.pmIterationsPerLevel = a_req.iterationsPerLevel;
                params.pmSearchRadius = a_req.searchRadius;
                params.generateDebugMask = true;        // we need FillResult::fillMask to merge
                params.adaptiveSmallGapCrop = false;    // PrintscreenV5 (§14.2.4)
                params.bleedMarginPx = 0;               // PrintscreenV5 (§14.2.4)

                EdgeFillProcessor proc;
                proc.setAlphaMask(alpha);               // §14.2.2 ground-truth mask
                const std::string tag = regions.size() > 1
                    ? "region " + std::to_string(ri + 1) + "/" + std::to_string(regions.size()) + ": "
                    : std::string();
                proc.setProgressCallback([&](const std::string& m) { report(tag + m); });
                proc.setCancelCheck(a_req.isCancelled);

                // cropRect == the whole region: nothing is ever cropped.
                const FillResult fr = proc.process(img, cv::Rect(0, 0, rw, rh), params);
                ++res.regionsProcessed;

                if (cancelled() || fr.errorMessage == "CANCELLED") {
                    res.success = false;
                    res.cancelled = true;
                    res.message = "CANCELLED";
                    report("cancelled; nothing published");
                    return finish();
                }
                if (!fr.success) {
                    res.success = false;
                    res.message = fr.errorMessage.empty() ? "edge fill failed" : fr.errorMessage;
                    res.warnings.push_back("EDGE_FILL_FAILED");
                    report("Failed: " + res.message);
                    return finish();
                }
                if (fr.cropped) {   // cannot happen (crop disabled) — refuse rather than publish
                    res.success = false;
                    res.message = "processor cropped the region (adaptive crop must be off)";
                    res.warnings.push_back("EDGE_FILL_FAILED");
                    return finish();
                }
                if (!fr.filled)
                    continue;   // honest per-region skip
                if (fr.filledImage.type() != CV_8UC3 || fr.filledImage.rows != rh ||
                    fr.filledImage.cols != rw || fr.fillMask.type() != CV_8UC1 ||
                    fr.fillMask.rows != rh || fr.fillMask.cols != rw) {
                    res.success = false;
                    res.message = "processor returned an unexpected image or mask layout";
                    res.warnings.push_back("EDGE_FILL_FAILED");
                    report("Failed: " + res.message);
                    return finish();
                }

                // Merge rule: only where the processor says it synthesized AND
                // the pixel was a real hole. A region wider than W (whole-image
                // 360° mode) holds two copies of the seam columns: keep only the
                // central copy so each hole pixel is written once.
                //
                // PrintscreenV5 (spec §14.2.4, 360° wrap): in such a full-turn
                // region the central copy's columns W-1 and 0 are NOT neighbours
                // in the filled strip, so a hole that runs across the seam (a
                // polar cap) would show a cut there. The last `blend` columns
                // before the seam are cross-faded into their left-padding copy,
                // which IS continuous with column 0. Both copies are genuine
                // fills of the same hole; nothing outside the hole is touched.
                const bool centralOnly = rw > static_cast<int>(W);
                const int  blend = centralOnly
                    ? std::min(rg.x0 < 0 ? -rg.x0 : 0, static_cast<int>(W) / 4)
                    : 0;
                for (int ly = 0; ly < rh; ++ly) {
                    const std::uint8_t* fm = fr.fillMask.ptr<std::uint8_t>(ly);
                    const std::uint8_t* fp = fr.filledImage.ptr<std::uint8_t>(ly);
                    const std::size_t gy = static_cast<std::size_t>(rg.y0 + ly);
                    for (int lx = 0; lx < rw; ++lx) {
                        if (!fm[lx])
                            continue;
                        const int ux = rg.x0 + lx;
                        if (centralOnly && (ux < 0 || ux >= static_cast<int>(W)))
                            continue;
                        const std::size_t g = gy * W + detail::WrapX(ux, W, wrap);
                        if (a_coverage[g])
                            continue;   // never touch covered pixels (§14.2.3)
                        std::uint8_t px[3] = { fp[lx * 3 + 0], fp[lx * 3 + 1], fp[lx * 3 + 2] };
                        if (blend > 0 && ux >= static_cast<int>(W) - blend) {
                            const int lx2 = lx - static_cast<int>(W);   // left-padding copy
                            if (lx2 >= 0 && fm[lx2]) {
                                const double t = double(ux - (static_cast<int>(W) - blend) + 1) / blend;
                                for (int c = 0; c < 3; ++c)
                                    px[c] = static_cast<std::uint8_t>(std::lround(
                                        px[c] * (1.0 - t) + fp[lx2 * 3 + c] * t));
                            }
                        }
                        pendIdx.push_back(g);
                        pendBgr.push_back(px[0]);
                        pendBgr.push_back(px[1]);
                        pendBgr.push_back(px[2]);
                    }
                }
            }
        } catch (const cv::Exception& e) {
            res.success = false;
            res.message = std::string("OpenCV exception: ") + e.what();
            res.warnings.push_back("EDGE_FILL_FAILED");
            report("Failed: " + res.message);
            return finish();
        } catch (const std::exception& e) {
            res.success = false;
            res.message = std::string("exception: ") + e.what();
            res.warnings.push_back("EDGE_FILL_FAILED");
            report("Failed: " + res.message);
            return finish();
        }

        if (cancelled()) {
            res.success = false;
            res.cancelled = true;
            res.message = "CANCELLED";
            report("cancelled; nothing published");
            return finish();
        }
        if (pendIdx.empty()) {
            res.success = true;
            res.filled = false;
            res.message = "No edge-fill change was required";
            report(res.message);
            return finish();
        }

        // ---- Publish ----
        res.fillMask.assign(n, 0);
        for (std::size_t k = 0; k < pendIdx.size(); ++k) {
            const std::size_t g = pendIdx[k];
            if (res.fillMask[g])
                continue;   // defensive: first write wins
            std::uint8_t* o = a_bgra.data() + g * 4;
            o[0] = pendBgr[k * 3 + 0];
            o[1] = pendBgr[k * 3 + 1];
            o[2] = pendBgr[k * 3 + 2];
            o[3] = 255;   // §14.2.3: filled pixels get full opacity
            res.fillMask[g] = 255;
            ++res.filledPixels;
        }
        res.success = true;
        res.filled = true;
        res.fillRatio = 100.0 * double(res.filledPixels) / double(n);
        report("filled " + std::to_string(res.filledPixels) + " px in " +
               std::to_string(res.regionsProcessed) + " region(s)");

        // ---- §14.2.4 polar warning (equirect / cylindrical) ----
        if (a_req.domain.projection != PanoramaShared::Projection::Rectilinear) {
            PanoramaShared::Domain dom = a_req.domain;
            dom.width = W;
            dom.height = H;
            for (std::uint32_t y = 0; y < H; ++y) {
                if (std::abs(PanoramaShared::RowLatitudeDeg(y, dom)) < 75.0)
                    continue;
                const std::uint8_t* fm = res.fillMask.data() + static_cast<std::size_t>(y) * W;
                for (std::uint32_t x = 0; x < W; ++x)
                    res.polarFilledPixels += fm[x] ? 1u : 0u;
            }
            if (res.polarFilledPixels > 0) {
                res.warnings.push_back("EDGE_FILL_POLAR: " + std::to_string(res.polarFilledPixels) +
                                       " synthesized px at |latitude| >= 75 deg; the "
                                       "equirectangular stretch may distort the fill (spec 14.2.4)");
                report(res.warnings.back());
            }
        }
        return finish();
    }

#endif   // PRINTSCREEN_HAS_OPENCV
}
