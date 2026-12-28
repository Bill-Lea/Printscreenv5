#pragma once
// ============================================================
// PanoramaStitchShared — math and pre-stages shared by the CPU
// reference stitcher (§15) and the D3D11 compute stitcher (§16),
// so both backends stay consistent (§27 CPU/GPU consistency).
//
// Engine-free, std-only. No RE:: includes, no external image libraries.
//
// Memory model (§18):
//   Source frames are NOT expanded to linear doubles any more.
//   They stay as the decoded 8-bit sRGB BGRA bytes (borrowed
//   pointers, 4 B/px) and are converted to linear light on the
//   fly through a 256-entry lookup table. The table holds exactly
//   the values the old per-pixel SrgbToLinear(byte) produced, so
//   results are bit-identical to the previous implementation at
//   1/8 of the memory (a 1080p frame: 8 MiB instead of 66 MiB).
//
// Banded output (§15 tiled processing, §17.1 tiled high-res):
//   Both stitchers produce the panorama in horizontal bands and
//   hand each finished band to a BandSink. The service either
//   assembles the bands into one image (edge fill needs the whole
//   picture) or streams them straight to the PNG encoder, so a
//   32768-px output never has to exist as one buffer or as one
//   Direct3D texture.
// ============================================================

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace PanoramaShared
{
    constexpr double kPi  = 3.14159265358979323846;
    constexpr double kD2R = kPi / 180.0;

    // ---- Panorama projection (spec §5 / §8; Phase 7a) ----
    enum class Projection : std::uint32_t
    {
        Equirectangular = 0,
        Cylindrical     = 1,
        Rectilinear     = 2
    };

    const char* ProjectionName(Projection a_p);
    // Accepts "equirectangular"/"equirect"/"0", "cylindrical"/"1",
    // "rectilinear"/"2" (case-insensitive). False if unknown.
    bool ParseProjection(const std::string& a_s, Projection& a_out);

    // ---- One captured source frame (input contract) ----
    // bgra: W*H*4 bytes (captured PNG decoded to B8G8R8A8).
    // rotation: row-major 3x3 whose COLUMNS are [forward, up,
    // right] in world space (per-frame metadata convention):
    //   fwd = (R[0], R[3], R[6]), up = (R[1], R[4], R[7]),
    //   right = (R[2], R[5], R[8])
    struct SourceFrame
    {
        std::uint32_t       width = 0, height = 0;
        double              rotation[9]{};
        double              fx = 0, fy = 0, cx = 0, cy = 0;
        const std::uint8_t* bgra = nullptr;
    };

    // ---- Output angular domain ----
    // The image spans lon [-hCov/2, +hCov/2]; the WORLD yaw at lon
    // is lon + yawCenterDeg (MEASURED convention). For a planned
    // scan: yawCenterDeg = ScanPlan centerYawDeg (the world heading
    // the sweep was centred on; legacy plans without it: hCov/2), centerPitchDeg = plan center.
    struct Domain
    {
        double        hCov           = 180.0;
        double        vCov           = 60.0;
        double        yawCenterDeg   = 0.0;
        double        centerPitchDeg = 0.0;
        Projection    projection     = Projection::Equirectangular;
        std::uint32_t width          = 0;
        std::uint32_t height         = 0;
    };

    // Spec §5: rectilinear needs < 180° on both axes (gnomonic
    // tan(half) diverges at 180°); cylindrical needs < 180°
    // vertical. Equirectangular allows up to 360 x 180.
    bool ValidateDomain(Projection a_p, double a_hCov, double a_vCov,
                        std::string& a_err);

    // §17: equal angular sampling. Equirect: H = W·vCov/hCov.
    // Cylindrical: rows span 2·tan(vCov/2) at W/hCov(rad) px/rad.
    // Rectilinear: both axes on the tangent plane.
    std::uint32_t DeriveOutputHeight(Projection a_p, double a_hCov,
                                     double a_vCov, std::uint32_t a_W);

    // ---- M2.9 exact output crop ----
    // Pixel rectangle of the REQUESTED angular box (same centre as the
    // stitched domain) inside the wider acquisition/realized-sweep domain.
    // A pixel is kept when its CENTRE maps inside the requested box; the
    // box and the domain share their centre, so the crop is symmetric.
    // No resampling of any kind: the crop is a pure sub-image copy, so the
    // exported requested region is the exact rendered pixels (mandate §11).
    // `delivered*` record the angular extent the KEPT pixel centres
    // actually span (equals the request within one pixel step).
    struct ExactCrop
    {
        std::uint32_t x0 = 0, y0 = 0;          // first kept pixel (top-left)
        std::uint32_t width = 0, height = 0;  // kept size == output size
        double deliveredHCovDeg = 0.0;        // angular span of kept centres
        double deliveredVCovDeg = 0.0;
        bool cropped = false;                  // false = identity (keep all)
    };
    ExactCrop ComputeExactCrop(const Domain& a_dom, double a_reqHCovDeg,
                               double a_reqVCovDeg);

    // Pixel-centre -> world direction (§13.2), per projection.
    // Shared by the CPU stitcher, the gain solve and the edge-fill
    // classification. The GPU shader mirrors it line for line.
    inline void PixelToDirection(double a_x, double a_y,
                                 const Domain& a_dom,
                                 double a_dOut[3])
    {
        const double W = a_dom.width, H = a_dom.height;
        if (a_dom.projection == Projection::Cylindrical) {
            const double lon  = -a_dom.hCov * 0.5 + (a_x + 0.5) / W * a_dom.hCov;
            const double tTop = std::tan(a_dom.vCov * 0.5 * kD2R);
            const double t    = tTop - (a_y + 0.5) / H * (2.0 * tTop);
            const double lat  = a_dom.centerPitchDeg * kD2R + std::atan(t);
            const double yaw  = (lon + a_dom.yawCenterDeg) * kD2R;
            const double cl = std::cos(lat), sl = std::sin(lat);
            a_dOut[0] = std::sin(yaw) * cl;
            a_dOut[1] = std::cos(yaw) * cl;
            a_dOut[2] = sl;
            return;
        }
        if (a_dom.projection == Projection::Rectilinear) {
            const double X = std::tan(a_dom.hCov * 0.5 * kD2R) *
                             (2.0 * (a_x + 0.5) / W - 1.0);
            const double Y = std::tan(a_dom.vCov * 0.5 * kD2R) *
                             (1.0 - 2.0 * (a_y + 0.5) / H);
            const double cy0 = a_dom.yawCenterDeg * kD2R;
            const double cp0 = a_dom.centerPitchDeg * kD2R;
            const double f0[3] = { std::sin(cy0) * std::cos(cp0),
                                   std::cos(cy0) * std::cos(cp0),
                                   std::sin(cp0) };
            const double r0[3] = { std::cos(cy0), -std::sin(cy0), 0.0 };
            const double u0[3] = { r0[1] * f0[2] - r0[2] * f0[1],
                                   r0[2] * f0[0] - r0[0] * f0[2],
                                   r0[0] * f0[1] - r0[1] * f0[0] };
            double d[3];
            for (int c = 0; c < 3; ++c)
                d[c] = f0[c] + X * r0[c] + Y * u0[c];
            const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (int c = 0; c < 3; ++c)
                a_dOut[c] = d[c] / len;
            return;
        }
        // Equirectangular (§13.2)
        const double lon    = -a_dom.hCov * 0.5 + (a_x + 0.5) / W * a_dom.hCov;
        const double latMax = a_dom.centerPitchDeg + a_dom.vCov * 0.5;
        const double lat    = (latMax - (a_y + 0.5) / H * a_dom.vCov) * kD2R;
        const double yaw    = (lon + a_dom.yawCenterDeg) * kD2R;
        const double cl = std::cos(lat), sl = std::sin(lat);
        a_dOut[0] = std::sin(yaw) * cl;
        a_dOut[1] = std::cos(yaw) * cl;
        a_dOut[2] = sl;
    }

    // World latitude (degrees) of an output row centre. Used for
    // the polar edge-fill warning (§14.2.4) and expected/unexpected
    // uncovered classification (§14.2.5.2).
    double RowLatitudeDeg(std::uint32_t a_y, const Domain& a_dom,
                          std::uint32_t a_x = 0);

    // ---- sRGB transfer (blend in LINEAR space, §14) ----
    // 256-entry table == the exact doubles of the old per-pixel
    // formula c<=0.04045 ? c/12.92 : ((c+0.055)/1.055)^2.4.
    const double* SrgbToLinearLut();

    inline std::uint8_t LinearToSrgb(double a_l)
    {
        a_l = std::min(1.0, std::max(0.0, a_l));
        const double c = (a_l <= 0.0031308)
            ? a_l * 12.92
            : 1.055 * std::pow(a_l, 1.0 / 2.4) - 0.055;
        return static_cast<std::uint8_t>(std::lround(c * 255.0));
    }

    // ---- Prepared source (no pixel copy) ----
    struct SourceView
    {
        std::uint32_t       w = 0, h = 0;
        double              fx = 0, fy = 0, cx = 0, cy = 0;
        double              right[3]{}, up[3]{}, fwd[3]{};
        const std::uint8_t* bgra = nullptr;   // borrowed, W*H*4
        double              featherPx = 1.0;
    };

    struct PreparedSources
    {
        std::vector<SourceView>   views;
        // Static-overlay mask (§12.4.5): one mask shared by every
        // frame (identical by construction). 1 = overlay, skip.
        // Empty when frames differ in size or there is one frame.
        std::vector<std::uint8_t> overlayMask;
        std::uint32_t             maskW = 0, maskH = 0;
        std::uint64_t             overlayMaskedPixels = 0;
        // Linear exposure gains (§12.3), one per frame.
        std::vector<double>       gains;
        bool                      uniformSize = true;
    };

    // Validates frames, builds views, the overlay mask and (when
    // a_gainCompensation) the Brown–Lowe gains. Runs once on the
    // CPU for BOTH backends so they are numerically identical
    // before blending. a_isCancelled may be empty.
    bool PrepareSources(const std::vector<SourceFrame>& a_frames,
                        double a_featherFraction,
                        bool a_gainCompensation,
                        const Domain& a_dom,
                        PreparedSources& a_out,
                        std::string& a_err,
                        const std::function<bool()>& a_isCancelled = {});

    // ---- Band output ----
    // Called once per finished band, top to bottom, in order.
    //   y0, rows : band position in the output image
    //   bgra     : rows*W*4 bytes, BGRA, uncovered = (0,0,0,0)
    //   coverage : rows*W bytes, 255 covered / 0 uncovered (§14.2.2)
    // Return false to abort (for example an encoder write error);
    // the stitcher then fails with SINK_ABORTED.
    using BandSink = std::function<bool(std::uint32_t a_y0,
                                        std::uint32_t a_rows,
                                        const std::uint8_t* a_bgra,
                                        const std::uint8_t* a_coverage)>;

    // Optional progress (0..1) reported after each band.
    using ProgressFn = std::function<void(double)>;
}
