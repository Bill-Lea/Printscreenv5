#include "PanoramaCPUStitcher.h"
#include "PanoramaStitchShared.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

// ============================================================
// PanoramaCPUStitcher — implementation (spec §13, §14, §15)
// ============================================================

namespace PanoramaCPUStitcher
{
    namespace
    {
        using PanoramaShared::SourceView;

        // One source pixel, plus rounding slack. Mirrored in the GPU shader.
        constexpr double kEdgeTolerancePx = 1.01;

        // Border-distance feather weight (§14): rises from ~0 at the
        // source edge to 1 at featherPx inside.
        inline double BorderWeight(double a_u, double a_v, const SourceView& a_s)
        {
            const double dx = std::min(a_u, static_cast<double>(a_s.w - 1) - a_u);
            const double dy = std::min(a_v, static_cast<double>(a_s.h - 1) - a_v);
            const double d  = std::min(dx, dy);
            return (d >= a_s.featherPx) ? 1.0 : (d + 1.0) / (a_s.featherPx + 1.0);
        }

        // Bilinear sample in LINEAR light (§13.4). Caller has
        // already bounds-checked (u,v) to [0,w-1]x[0,h-1].
        inline void SampleBilinear(const SourceView& a_s, const double* a_lut,
                                   double a_u, double a_v, double (&a_out)[4])
        {
            const double x0 = std::floor(a_u), y0 = std::floor(a_v);
            const std::uint32_t xi = static_cast<std::uint32_t>(x0);
            const std::uint32_t yi = static_cast<std::uint32_t>(y0);
            const std::uint32_t x1 = std::min(xi + 1, a_s.w - 1);
            const std::uint32_t y1 = std::min(yi + 1, a_s.h - 1);
            const double tx = a_u - x0, ty = a_v - y0;

            const std::uint8_t* p00 = a_s.bgra + (static_cast<std::size_t>(yi) * a_s.w + xi) * 4;
            const std::uint8_t* p10 = a_s.bgra + (static_cast<std::size_t>(yi) * a_s.w + x1) * 4;
            const std::uint8_t* p01 = a_s.bgra + (static_cast<std::size_t>(y1) * a_s.w + xi) * 4;
            const std::uint8_t* p11 = a_s.bgra + (static_cast<std::size_t>(y1) * a_s.w + x1) * 4;

            // out[0..2] = linear R,G,B (BGRA bytes 2,1,0); out[3] = A
            static constexpr int kSrc[3] = { 2, 1, 0 };
            for (int c = 0; c < 3; ++c) {
                const int k = kSrc[c];
                const double top = a_lut[p00[k]] * (1.0 - tx) + a_lut[p10[k]] * tx;
                const double bot = a_lut[p01[k]] * (1.0 - tx) + a_lut[p11[k]] * tx;
                a_out[c] = top * (1.0 - ty) + bot * ty;
            }
            const double ta = (p00[3] / 255.0) * (1.0 - tx) + (p10[3] / 255.0) * tx;
            const double ba = (p01[3] / 255.0) * (1.0 - tx) + (p11[3] / 255.0) * tx;
            a_out[3] = ta * (1.0 - ty) + ba * ty;
        }

        Result Run(const Input& a_in, const PanoramaShared::BandSink& a_sink)
        {
            Result res;
            const auto t0 = std::chrono::steady_clock::now();

            // ---- Domain ----
            PanoramaShared::Domain dom;
            dom.hCov = a_in.horizontalCoverageDeg;
            dom.vCov = a_in.verticalCoverageDeg;
            dom.yawCenterDeg = a_in.yawCenterDeg;
            dom.centerPitchDeg = a_in.centerPitchDeg;
            dom.projection = a_in.projection;
            if (!PanoramaShared::ValidateDomain(dom.projection, dom.hCov, dom.vCov, res.error))
                return res;
            dom.width = a_in.outputWidth;
            if (dom.width == 0) { res.error = "INVALID_OUTPUT_WIDTH"; return res; }
            dom.height = a_in.outputHeight
                ? a_in.outputHeight
                : PanoramaShared::DeriveOutputHeight(dom.projection, dom.hCov, dom.vCov, dom.width);
            if (dom.height == 0) { res.error = "INVALID_OUTPUT_HEIGHT"; return res; }
            const std::uint32_t W = dom.width, H = dom.height;

            // ---- Sources (shared pre-stage) ----
            PanoramaShared::PreparedSources localPrep;
            const PanoramaShared::PreparedSources* prep = a_in.prepared;
            if (!prep) {
                if (!PanoramaShared::PrepareSources(a_in.frames, a_in.featherFraction,
                                                    a_in.gainCompensation, dom,
                                                    localPrep, res.error, a_in.isCancelled))
                    return res;
                prep = &localPrep;
            }
            const auto& src = prep->views;
            res.frameGains = prep->gains;
            res.overlayMaskedPixels = prep->overlayMaskedPixels;
            res.width = W;
            res.height = H;

            const double* lut = PanoramaShared::SrgbToLinearLut();
            const std::uint8_t* overlay = prep->overlayMask.empty() ? nullptr : prep->overlayMask.data();
            const std::uint32_t maskW = prep->maskW;

            // ---- Band buffers ----
            const std::uint32_t bandRows = std::max<std::uint32_t>(1u, std::min(a_in.bandRows, H));
            const std::uint32_t chunkRows = std::max<std::uint32_t>(1u, std::min(a_in.tileRows, bandRows));
            std::vector<std::uint8_t> bandBGRA(static_cast<std::size_t>(W) * bandRows * 4);
            std::vector<std::uint8_t> bandCov(static_cast<std::size_t>(W) * bandRows);

            unsigned nThreads = a_in.threadBudget;
            if (nThreads == 0) {
                const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
                nThreads = std::min(hw > 1 ? hw - 1 : 1u, 8u);
            }
            nThreads = std::max(1u, nThreads);

            std::atomic<std::uint64_t> uncovered{ 0 };
            std::atomic<bool> cancelled{ false };

            for (std::uint32_t by0 = 0; by0 < H; by0 += bandRows) {
                const std::uint32_t rows = std::min(bandRows, H - by0);
                const std::uint32_t nChunks = (rows + chunkRows - 1) / chunkRows;
                std::atomic<std::uint32_t> nextChunk{ 0 };

                auto worker = [&]() {
                    for (;;) {
                        if (cancelled.load(std::memory_order_relaxed))
                            return;
                        const std::uint32_t c = nextChunk.fetch_add(1);
                        if (c >= nChunks)
                            return;
                        if (a_in.isCancelled && a_in.isCancelled()) {
                            cancelled.store(true);
                            return;
                        }
                        const std::uint32_t ly0 = c * chunkRows;
                        const std::uint32_t ly1 = std::min(ly0 + chunkRows, rows);
                        std::uint64_t localUnc = 0;
                        for (std::uint32_t ly = ly0; ly < ly1; ++ly) {
                            const std::uint32_t y = by0 + ly;
                            std::uint8_t* orow = bandBGRA.data() + static_cast<std::size_t>(ly) * W * 4;
                            std::uint8_t* crow = bandCov.data() + static_cast<std::size_t>(ly) * W;
                            for (std::uint32_t x = 0; x < W; ++x) {
                                double d[3];
                                PanoramaShared::PixelToDirection(x, y, dom, d);

                                double r = 0, g = 0, b = 0, wSum = 0, aMax = 0;
                                // Attempt 0: the normal blend. Attempt 1 runs only when no
                                // frame covered the pixel: it also accepts a hit in the
                                // outermost source pixel (kEdgeTolerancePx), which the planner
                                // counts as covered but the pixel-centre test above rejects.
                                // Pixels that are already covered are never changed.
                                for (int attempt = 0; attempt < 2 && wSum <= 0.0; ++attempt) {
                                    const double tol = attempt ? kEdgeTolerancePx : 0.0;
                                    for (std::size_t si = 0; si < src.size(); ++si) {
                                        const auto& s = src[si];
                                        const double cz = d[0] * s.fwd[0] + d[1] * s.fwd[1] + d[2] * s.fwd[2];
                                        if (cz <= 1e-9) continue;   // behind camera
                                        const double cxx = d[0] * s.right[0] + d[1] * s.right[1] + d[2] * s.right[2];
                                        const double cyy = d[0] * s.up[0] + d[1] * s.up[1] + d[2] * s.up[2];
                                        double u = s.fx * cxx / cz + s.cx;
                                        double v = s.cy - s.fy * cyy / cz;
                                        if (u < -tol || v < -tol || u > s.w - 1.0 + tol || v > s.h - 1.0 + tol)
                                            continue;   // outside viewport (§13.3)
                                        u = std::clamp(u, 0.0, s.w - 1.0);   // no-op on attempt 0
                                        v = std::clamp(v, 0.0, s.h - 1.0);
                                        if (overlay &&
                                            overlay[static_cast<std::size_t>(static_cast<unsigned>(v)) * maskW +
                                                    static_cast<unsigned>(u)])
                                            continue;   // static overlay (§12.4.5)

                                        const double w = BorderWeight(u, v, s);
                                        if (w <= 0.0) continue;
                                        double c4[4];
                                        SampleBilinear(s, lut, u, v, c4);
                                        const double gain = prep->gains.empty() ? 1.0 : prep->gains[si];
                                        r += c4[0] * w * gain;
                                        g += c4[1] * w * gain;
                                        b += c4[2] * w * gain;
                                        wSum += w;
                                        if (c4[3] > aMax) aMax = c4[3];
                                    }
                                }

                                std::uint8_t* o = orow + static_cast<std::size_t>(x) * 4;
                                if (wSum > 0.0) {
                                    o[2] = PanoramaShared::LinearToSrgb(r / wSum);
                                    o[1] = PanoramaShared::LinearToSrgb(g / wSum);
                                    o[0] = PanoramaShared::LinearToSrgb(b / wSum);
                                    o[3] = static_cast<std::uint8_t>(std::lround(aMax * 255.0));
                                    crow[x] = 255;
                                } else {
                                    o[0] = o[1] = o[2] = o[3] = 0;   // §14.2.5.5
                                    crow[x] = 0;
                                    ++localUnc;
                                }
                            }
                        }
                        uncovered.fetch_add(localUnc, std::memory_order_relaxed);
                    }
                };

                const unsigned useThreads = std::min<unsigned>(nThreads, nChunks);
                if (useThreads <= 1) {
                    worker();
                } else {
                    std::vector<std::thread> pool;
                    pool.reserve(useThreads);
                    for (unsigned i = 0; i < useThreads; ++i)
                        pool.emplace_back(worker);
                    for (auto& th : pool)
                        th.join();
                }

                if (cancelled.load()) {
                    res.error = "CANCELLED";
                    return res;
                }
                if (a_sink && !a_sink(by0, rows, bandBGRA.data(), bandCov.data())) {
                    res.error = "SINK_ABORTED";
                    return res;
                }
                if (a_in.progress)
                    a_in.progress(static_cast<double>(by0 + rows) / H);
            }

            res.uncoveredPixels = uncovered.load();
            res.uncoveredPercent = 100.0 * static_cast<double>(res.uncoveredPixels) /
                                   (static_cast<double>(W) * H);
            res.success = true;
            res.processingTimeMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0).count();
            return res;
        }
    }

    Result Stitch(const Input& a_in, const PanoramaShared::BandSink& a_sink)
    {
        return Run(a_in, a_sink);
    }

    Result Stitch(const Input& a_in)
    {
        std::vector<std::uint8_t> bgra, cov;
        std::uint32_t W = 0;
        auto sink = [&](std::uint32_t y0, std::uint32_t rows,
                        const std::uint8_t* b, const std::uint8_t* c) -> bool {
            if (bgra.empty()) {
                // First band: size the whole image (W from the band
                // stride is not known here, so read it from Input).
                W = a_in.outputWidth;
                const std::uint32_t H = a_in.outputHeight
                    ? a_in.outputHeight
                    : PanoramaShared::DeriveOutputHeight(a_in.projection,
                                                         a_in.horizontalCoverageDeg,
                                                         a_in.verticalCoverageDeg, W);
                bgra.assign(static_cast<std::size_t>(W) * H * 4, 0);
                cov.assign(static_cast<std::size_t>(W) * H, 0);
            }
            std::memcpy(bgra.data() + static_cast<std::size_t>(y0) * W * 4, b,
                        static_cast<std::size_t>(rows) * W * 4);
            std::memcpy(cov.data() + static_cast<std::size_t>(y0) * W, c,
                        static_cast<std::size_t>(rows) * W);
            return true;
        };
        Result res = Run(a_in, sink);
        if (res.success) {
            res.outBGRA = std::move(bgra);
            res.coverage = std::move(cov);
        }
        return res;
    }
}
