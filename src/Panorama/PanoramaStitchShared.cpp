// PanoramaStitchShared.cpp — shared stitcher pre-stages (§12.3,
// §12.4.5, §13.2, §17). Engine-free, std-only.
#include "PanoramaStitchShared.h"

#include <cctype>
#include <utility>

namespace PanoramaShared
{
    // ------------------------------------------------------------
    // Projection names
    // ------------------------------------------------------------
    const char* ProjectionName(Projection a_p)
    {
        switch (a_p) {
            case Projection::Cylindrical: return "cylindrical";
            case Projection::Rectilinear: return "rectilinear";
            default:                      return "equirectangular";
        }
    }

    bool ParseProjection(const std::string& a_s, Projection& a_out)
    {
        std::string s;
        s.reserve(a_s.size());
        for (unsigned char c : a_s)
            if (!std::isspace(c))
                s.push_back(static_cast<char>(std::tolower(c)));
        if (s == "equirectangular" || s == "equirect" || s == "0") {
            a_out = Projection::Equirectangular;
            return true;
        }
        if (s == "cylindrical" || s == "cylinder" || s == "1") {
            a_out = Projection::Cylindrical;
            return true;
        }
        if (s == "rectilinear" || s == "gnomonic" || s == "2") {
            a_out = Projection::Rectilinear;
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------
    // Domain
    // ------------------------------------------------------------
    bool ValidateDomain(Projection a_p, double a_hCov, double a_vCov,
                        std::string& a_err)
    {
        if (!(a_hCov > 0.0) || a_hCov > 360.0 ||
            !(a_vCov > 0.0) || a_vCov > 180.0) {
            a_err = "INVALID_COVERAGE_DOMAIN";
            return false;
        }
        if (a_p == Projection::Rectilinear &&
            (a_hCov >= 180.0 || a_vCov >= 180.0)) {
            a_err = "INVALID_COVERAGE_DOMAIN";
            return false;
        }
        if (a_p == Projection::Cylindrical && a_vCov >= 180.0) {
            a_err = "INVALID_COVERAGE_DOMAIN";
            return false;
        }
        return true;
    }

    std::uint32_t DeriveOutputHeight(Projection a_p, double a_hCov,
                                     double a_vCov, std::uint32_t a_W)
    {
        if (a_W == 0 || !(a_hCov > 0.0))
            return 0;
        double h = 0.0;
        if (a_p == Projection::Cylindrical) {
            const double kRad = a_W / (a_hCov * kD2R);
            h = kRad * 2.0 * std::tan(a_vCov * 0.5 * kD2R);
        } else if (a_p == Projection::Rectilinear) {
            const double kRad = a_W / (2.0 * std::tan(a_hCov * 0.5 * kD2R));
            h = kRad * 2.0 * std::tan(a_vCov * 0.5 * kD2R);
        } else {
            h = a_vCov * (a_W / a_hCov);
        }
        if (!(h >= 1.0) || h > 4294967295.0)
            return 0;
        return static_cast<std::uint32_t>(std::lround(h));
    }

    ExactCrop ComputeExactCrop(const Domain& a_dom, double a_reqHCovDeg,
                               double a_reqVCovDeg)
    {
        ExactCrop c;
        const std::uint32_t W = a_dom.width, H = a_dom.height;
        c.width = W;
        c.height = H;
        c.deliveredHCovDeg = a_dom.hCov;
        c.deliveredVCovDeg = a_dom.vCov;
        if (W == 0 || H == 0)
            return c;
        const double reqH = std::clamp(a_reqHCovDeg, 0.0, a_dom.hCov);
        const double reqV = std::clamp(a_reqVCovDeg, 0.0, a_dom.vCov);

        // ---- x: margin columns dropped on each side (symmetric) ----
        double dropX = 0.0;   // fraction of W dropped per side
        const bool tanH = a_dom.projection == Projection::Rectilinear;
        const double lonFrac = 1.0 - reqH / a_dom.hCov;               // equirect/cyl lon
        const double tanFracH = tanH
            ? 1.0 - std::tan(reqH * 0.5 * kD2R) / std::tan(a_dom.hCov * 0.5 * kD2R)
            : 0.0;
        dropX = tanH ? tanFracH : lonFrac;
        // ---- y: margin rows dropped on each side ----
        double dropY = 0.0;
        if (a_dom.projection == Projection::Equirectangular) {
            dropY = 1.0 - reqV / a_dom.vCov;
        } else if (a_dom.projection == Projection::Cylindrical) {
            dropY = 1.0 - std::tan(reqV * 0.5 * kD2R) /
                           std::tan(a_dom.vCov * 0.5 * kD2R);
        } else {
            dropY = 1.0 - std::tan(reqV * 0.5 * kD2R) /
                           std::tan(a_dom.vCov * 0.5 * kD2R);
        }
        if (dropX <= 0.0 && dropY <= 0.0)
            return c;   // identity: requested == stitched domain

        // Keep every pixel whose CENTRE is inside the requested box:
        // first kept index = ceil(n*drop/2 - 0.5); symmetric, so the kept
        // rectangle is [x0, W-x0) x [y0, H-y0).
        const double mx = W * dropX * 0.5 - 0.5;
        const double my = H * dropY * 0.5 - 0.5;
        const std::uint32_t x0 = mx > 0.0
            ? std::min<std::uint32_t>(static_cast<std::uint32_t>(std::ceil(mx)), (W - 1) / 2)
            : 0u;
        const std::uint32_t y0 = my > 0.0
            ? std::min<std::uint32_t>(static_cast<std::uint32_t>(std::ceil(my)), (H - 1) / 2)
            : 0u;
        c.x0 = x0;
        c.y0 = y0;
        c.width = W - 2 * x0;
        c.height = H - 2 * y0;
        c.cropped = (x0 > 0 || y0 > 0);

        // Delivered angular extent of the KEPT pixel centres.
        const double keptX = static_cast<double>(W - 2 * x0 - 1) / W;
        const double keptY = static_cast<double>(H - 2 * y0 - 1) / H;
        if (tanH)
            c.deliveredHCovDeg = 2.0 * std::atan(std::tan(a_dom.hCov * 0.5 * kD2R) * keptX) / kD2R;
        else
            c.deliveredHCovDeg = a_dom.hCov * keptX;
        if (a_dom.projection == Projection::Equirectangular) {
            c.deliveredVCovDeg = a_dom.vCov * keptY;
        } else {
            // cylindrical / rectilinear vertical: tangent axes
            c.deliveredVCovDeg = 2.0 * std::atan(std::tan(a_dom.vCov * 0.5 * kD2R) * keptY) / kD2R;
        }
        return c;
    }

    double RowLatitudeDeg(std::uint32_t a_y, const Domain& a_dom,
                          std::uint32_t a_x)
    {
        double d[3];
        PixelToDirection(static_cast<double>(a_x), static_cast<double>(a_y),
                         a_dom, d);
        const double z = std::max(-1.0, std::min(1.0, d[2]));
        return std::asin(z) / kD2R;
    }

    // ------------------------------------------------------------
    // sRGB LUT
    // ------------------------------------------------------------
    const double* SrgbToLinearLut()
    {
        struct Lut
        {
            double v[256];
            Lut()
            {
                for (int i = 0; i < 256; ++i) {
                    const double c = i / 255.0;
                    v[i] = (c <= 0.04045) ? c / 12.92
                                          : std::pow((c + 0.055) / 1.055, 2.4);
                }
            }
        };
        static const Lut lut;   // thread-safe static init (C++11)
        return lut.v;
    }

    // ------------------------------------------------------------
    // Static overlay mask (§12.4.5 mitigation)
    // Pixels whose BGRA bytes are identical across ALL frames are
    // overlay, not world (TAA / animation noise guarantees world
    // pixels differ). Contiguous runs >= 16 px in either axis are
    // masked. Comparing bytes is equivalent to the old comparison
    // of linear doubles (the sRGB LUT is injective).
    // ------------------------------------------------------------
    namespace
    {
        void BuildOverlayMask(PreparedSources& a_p)
        {
            a_p.overlayMask.clear();
            a_p.maskW = a_p.maskH = 0;
            a_p.overlayMaskedPixels = 0;
            const auto& v = a_p.views;
            if (v.size() < 2 || !a_p.uniformSize)
                return;
            const std::uint32_t w = v[0].w, h = v[0].h;
            const std::size_t n = static_cast<std::size_t>(w) * h;

            std::vector<std::uint8_t> idMap(n, 0);
            for (std::size_t p = 0; p < n; ++p) {
                std::uint32_t c0;
                std::memcpy(&c0, v[0].bgra + p * 4, 4);
                bool same = true;
                for (std::size_t i = 1; i < v.size() && same; ++i) {
                    std::uint32_t ci;
                    std::memcpy(&ci, v[i].bgra + p * 4, 4);
                    same = (ci == c0);
                }
                idMap[p] = same ? 1 : 0;
            }

            a_p.overlayMask.assign(n, 0);
            constexpr std::uint32_t kMinRun = 16;
            for (std::uint32_t y = 0; y < h; ++y) {
                std::uint32_t runStart = 0;
                for (std::uint32_t x = 0; x <= w; ++x) {
                    const bool stat = (x < w) && idMap[static_cast<std::size_t>(y) * w + x];
                    if (!stat) {
                        if (x - runStart >= kMinRun)
                            for (std::uint32_t xx = runStart; xx < x; ++xx)
                                a_p.overlayMask[static_cast<std::size_t>(y) * w + xx] = 1;
                        runStart = x + 1;
                    }
                }
            }
            for (std::uint32_t x = 0; x < w; ++x) {
                std::uint32_t runStart = 0;
                for (std::uint32_t y = 0; y <= h; ++y) {
                    const bool stat = (y < h) && idMap[static_cast<std::size_t>(y) * w + x];
                    if (!stat) {
                        if (y - runStart >= kMinRun)
                            for (std::uint32_t yy = runStart; yy < y; ++yy)
                                a_p.overlayMask[static_cast<std::size_t>(yy) * w + x] = 1;
                        runStart = y + 1;
                    }
                }
            }
            std::uint64_t cnt = 0;
            for (std::uint8_t m : a_p.overlayMask)
                cnt += m;
            if (cnt == 0) {
                a_p.overlayMask.clear();   // nothing static: skip the lookups
            } else {
                a_p.maskW = w;
                a_p.maskH = h;
            }
            a_p.overlayMaskedPixels = cnt;
        }

        // --------------------------------------------------------
        // Gain compensation solve (§12.3)
        // Brown–Lowe pairwise log-luminance least squares, frame 0
        // anchored, on a 160x60 angular grid over the domain.
        // Returns LINEAR gains. Unchanged algorithm; reads linear
        // values through the LUT (same doubles as before).
        // --------------------------------------------------------
        std::vector<double> SolveGains(const PreparedSources& a_p,
                                       const Domain& a_dom)
        {
            const double* lut = SrgbToLinearLut();
            const auto& src = a_p.views;
            const std::size_t n = src.size();
            std::vector<double> gains(n, 1.0);
            if (n < 2)
                return gains;

            const double hCov = a_dom.hCov, vCov = a_dom.vCov;
            std::vector<double> A(n * n, 0.0), rhs(n, 0.0);
            const std::uint32_t gx = 160, gy = 60;
            const double gLonMin = -hCov * 0.5;
            const double gLatMax = a_dom.centerPitchDeg + vCov * 0.5;
            std::vector<std::pair<std::size_t, double>> hits;
            hits.reserve(n);
            for (std::uint32_t yy = 0; yy < gy; ++yy) {
                const double lat = (gLatMax - (yy + 0.5) * vCov / gy) * kD2R;
                const double cl = std::cos(lat), sl = std::sin(lat);
                for (std::uint32_t xx = 0; xx < gx; ++xx) {
                    const double lon = gLonMin + (xx + 0.5) * hCov / gx;
                    const double yaw = lon + a_dom.yawCenterDeg;
                    const double d[3] = { std::sin(yaw * kD2R) * cl,
                                          std::cos(yaw * kD2R) * cl,
                                          sl };
                    hits.clear();
                    for (std::size_t i = 0; i < n; ++i) {
                        const auto& s = src[i];
                        const double cz = d[0] * s.fwd[0] + d[1] * s.fwd[1] + d[2] * s.fwd[2];
                        if (cz <= 1e-9) continue;
                        const double cx = d[0] * s.right[0] + d[1] * s.right[1] + d[2] * s.right[2];
                        const double cy = d[0] * s.up[0] + d[1] * s.up[1] + d[2] * s.up[2];
                        const double u = s.fx * cx / cz + s.cx;
                        const double v = s.cy - s.fy * cy / cz;
                        if (u < 0.0 || v < 0.0 || u > s.w - 1.0 || v > s.h - 1.0)
                            continue;
                        const std::uint8_t* q = s.bgra +
                            (static_cast<std::size_t>(v) * s.w + static_cast<std::size_t>(u)) * 4;
                        const double Y = 0.2126 * lut[q[2]] + 0.7152 * lut[q[1]] + 0.0722 * lut[q[0]];
                        if (Y < 1e-6) continue;
                        hits.emplace_back(i, std::log(Y));
                    }
                    for (std::size_t a = 0; a < hits.size(); ++a)
                        for (std::size_t b = a + 1; b < hits.size(); ++b) {
                            const std::size_t ia = hits[a].first;
                            const std::size_t ib = hits[b].first;
                            const double dy = hits[a].second - hits[b].second;
                            A[ia * n + ib] += 1.0;  A[ib * n + ia] += 1.0;
                            A[ia * n + ia] += 1.0;  A[ib * n + ib] += 1.0;
                            rhs[ia] += dy;          rhs[ib] -= dy;
                        }
                }
            }
            const std::size_t m = n - 1;
            std::vector<double> M(m * m, 0.0), r(m, 0.0);
            for (std::size_t i = 1; i < n; ++i) {
                for (std::size_t j = 1; j < n; ++j)
                    M[(i - 1) * m + (j - 1)] = A[i * n + j];
                r[i - 1] = rhs[i];
            }
            bool ok = true;
            for (std::size_t k = 0; k < m && ok; ++k) {
                std::size_t piv = k;
                for (std::size_t i = k + 1; i < m; ++i)
                    if (std::abs(M[i * m + k]) > std::abs(M[piv * m + k])) piv = i;
                if (std::abs(M[piv * m + k]) < 1e-12) { ok = false; break; }
                if (piv != k) {
                    for (std::size_t j = 0; j < m; ++j)
                        std::swap(M[k * m + j], M[piv * m + j]);
                    std::swap(r[k], r[piv]);
                }
                for (std::size_t i = k + 1; i < m; ++i) {
                    const double f = M[i * m + k] / M[k * m + k];
                    if (f == 0.0) continue;
                    for (std::size_t j = k; j < m; ++j)
                        M[i * m + j] -= f * M[k * m + j];
                    r[i] -= f * r[k];
                }
            }
            if (ok) {
                std::vector<double> lg(n, 0.0);
                for (std::size_t i = m; i-- > 0;) {
                    double s2 = r[i];
                    for (std::size_t j = i + 1; j < m; ++j)
                        s2 -= M[i * m + j] * lg[j + 1];
                    lg[i + 1] = s2 / M[i * m + i];
                }
                for (std::size_t i = 0; i < n; ++i)
                    gains[i] = std::exp(lg[i]);
            }
            // Unconnected frames (singular system) keep gain 1.0.
            return gains;
        }
    }

    // ------------------------------------------------------------
    // PrepareSources
    // ------------------------------------------------------------
    bool PrepareSources(const std::vector<SourceFrame>& a_frames,
                        double a_featherFraction,
                        bool a_gainCompensation,
                        const Domain& a_dom,
                        PreparedSources& a_out,
                        std::string& a_err,
                        const std::function<bool()>& a_isCancelled)
    {
        a_out = PreparedSources{};
        if (a_frames.empty()) {
            a_err = "NO_SOURCES";
            return false;
        }
        a_out.views.resize(a_frames.size());
        for (std::size_t i = 0; i < a_frames.size(); ++i) {
            const auto& f = a_frames[i];
            if (!f.bgra || f.width < 2 || f.height < 2 ||
                !(f.fx > 0.0) || !(f.fy > 0.0)) {
                a_err = "INVALID_SOURCE_FRAME";
                return false;
            }
            auto& v = a_out.views[i];
            v.w = f.width;  v.h = f.height;
            v.fx = f.fx;    v.fy = f.fy;
            v.cx = f.cx;    v.cy = f.cy;
            v.fwd[0]   = f.rotation[0]; v.fwd[1]   = f.rotation[3]; v.fwd[2]   = f.rotation[6];
            v.up[0]    = f.rotation[1]; v.up[1]    = f.rotation[4]; v.up[2]    = f.rotation[7];
            v.right[0] = f.rotation[2]; v.right[1] = f.rotation[5]; v.right[2] = f.rotation[8];
            v.bgra = f.bgra;
            v.featherPx = a_featherFraction * static_cast<double>(std::min(f.width, f.height));
            if (v.featherPx < 1.0)
                v.featherPx = 1.0;
            if (f.width != a_frames[0].width || f.height != a_frames[0].height)
                a_out.uniformSize = false;
        }
        if (a_isCancelled && a_isCancelled()) {
            a_err = "CANCELLED";
            return false;
        }
        BuildOverlayMask(a_out);
        if (a_isCancelled && a_isCancelled()) {
            a_err = "CANCELLED";
            return false;
        }
        if (a_gainCompensation && a_out.views.size() > 1)
            a_out.gains = SolveGains(a_out, a_dom);
        else
            a_out.gains.assign(a_out.views.size(), 1.0);
        return true;
    }
}
