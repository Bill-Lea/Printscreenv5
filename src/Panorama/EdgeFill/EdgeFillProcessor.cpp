#include "EdgeFillProcessor.h"
#include "PatchMatchInpainter.h"
#include <opencv2/imgproc.hpp>
#include <opencv2/photo.hpp>
#include <chrono>
#include <algorithm>
#include <cmath>

// ============================================================
// Constants
// ============================================================
static constexpr float  kMinTextureVar    = 5.0f;   // Minimum patch variance (8-bit scale)
static constexpr int    kMaxPatchDim      = 512;    // Largest patch dimension
static constexpr int    kMinPatchHalf     = 8;      // Below this, leave gap to inpaint
static constexpr float  kMaxGapFraction   = 0.10f;  // Reject sources with >10% gap pixels
// FIX: gap detection used a ~0.4%-of-range "is this exactly black" cutoff
// (gray <= 1 on an 8-bit scale). Real stitched panoramas rarely leave true
// (0,0,0) in their warp/blend gaps - multi-band blending's Laplacian pyramid
// reconstruction bleeds a small amount of low-amplitude noise into what
// should be pure background (observed: 9-20/255 in an otherwise blank
// corner). That noise was just above the old cutoff, so generateFillMask-
// FromContent classified it as "real content" and never handed it to the
// fill pipeline at all - the gap looked visually black in the export because
// it was simply never touched, not because the fill failed. ~10% of full
// range catches this bleed while still being well below normal midtone
// content, and the border-connectivity filter below still protects real
// dark interior content (shadows, night sky) from being swept in.
static constexpr int    kNearBlackThreshold8U = 26;  // ~10% of 255
// Bleed-ring growth (growIntoBleed): pixels darker than this may be absorbed
// into the gap when they are connected to it. Tighter than the gap cutoff so
// ordinary dark content next to a gap (night sky, shadow) is mostly kept.
static constexpr int    kBleedThreshold8U     = 20;  // ~8% of 255
// The outermost ring at the coverage edge is always contaminated regardless
// of brightness (the blend's last mask-pyramid taper), so grow this much
// unconditionally before the brightness-constrained growth.
// V18: was 2 px. The multi-band taper is ~2^bands px wide (32 px for the
// default 5 levels at full resolution) and only its darkest end falls below
// kBleedThreshold8U; the brighter remainder stayed "known", so PatchMatch
// copied it into the fill as a dark seam line along every gap edge and as
// dark blocks in thin gaps. Absorb the whole taper.
static constexpr int    kBleedRingPx          = 40;
// V19: unconditional ring used for the fallback (tight) adaptive crop. Covers
// the 1-2 px half-black interpolation edge the warp leaves at every source
// image boundary; the dark part of the blend ramp is then picked up by the
// brightness-constrained growth in growIntoBleed().
static constexpr int    kCropRingPx           = 3;
// FIX (dark-scene over-fill): unconditional ring used when the ground-truth
// coverage mask is attached. The mask is already exact, so only a small ring
// is needed to swallow the hard near-black blend ramp; the geodesic
// dark-terrain growth (bleedMarginPx) is disabled in that case (see the
// growIntoBleed call in process()).
static constexpr int    kAlphaRingPx          = 10;
// Residual black sweep: after the main fill, isolated "covered-but-black"
// slivers (blender taper the coverage mask counts as covered) can remain.
// NOTE (2026-11-22): keep this pass small and Telea-only. The follow-up
// brightness-heuristic repair passes that were stacked on top of it
// (terminal row copy, border taper-sliver stamping, warp-edge outlier lerp)
// were removed: they replicated single pixels into flat bars along every
// border whose fill was darker than ~100/255 and rewrote real, covered
// content in the top/bottom 240 rows. The black blocks they were chasing
// came from fillThinGaps() (fixed there) - see
// docs/status/STATUS_2026-11-22_EdgeFillThinGapBlack.md.
// Pixels darker than this within a small ring of the fill area, in
// components no larger than kResidualMaxArea, get one Telea pass.
static constexpr int    kResidualBlack8U      = 8;
static constexpr int    kResidualMaxArea      = 65536;   // px, per component

// ============================================================
// Construction / Destruction
// ============================================================
EdgeFillProcessor::EdgeFillProcessor() = default;
EdgeFillProcessor::~EdgeFillProcessor() = default;

// ============================================================
// Context setters
// ============================================================
void EdgeFillProcessor::setAlphaMask(const cv::Mat& alphaMask) {
    if (!alphaMask.empty()) {
        // V18: keep a ref-counted view instead of copying a potentially 100+ MP mask.
        // The StitchSession owns coverageMask for the duration of process().
        m_alphaMask = alphaMask;
        m_hasAlphaMask = true;
    }
}

void EdgeFillProcessor::setPreCropImage(const cv::Mat& preCropImage) {
    if (!preCropImage.empty()) {
        preCropImage.copyTo(m_preCropImage);
        m_hasPreCropImage = true;
    }
}

void EdgeFillProcessor::reset() {
    m_workingImage.release();
    m_fillMask.release();
    m_alphaMask.release();
    m_preCropImage.release();
    m_hasAlphaMask = false;
    m_hasPreCropImage = false;
}

// ============================================================
// Depth conversion helpers
// ============================================================
cv::Mat EdgeFillProcessor::convertToWorkingDepth(const cv::Mat& src) {
    cv::Mat dst;
    switch (src.depth()) {
        case CV_8U:  src.convertTo(dst, CV_32F, 1.0 / 255.0);   break;
        case CV_16U: src.convertTo(dst, CV_32F, 1.0 / 65535.0); break;
        default:     src.convertTo(dst, CV_32F);                break;
    }
    if (dst.channels() == 1) cv::cvtColor(dst, dst, cv::COLOR_GRAY2BGR);
    if (dst.channels() == 4) cv::cvtColor(dst, dst, cv::COLOR_BGRA2BGR);
    return dst;
}

cv::Mat EdgeFillProcessor::convertFromWorkingDepth(const cv::Mat& src, int targetType) {
    cv::Mat dst;
    // FIX (2026-07-22): Clamp negative values to zero before conversion.
    // seamlessClone with MIXED_CLONE can produce negative float values in
    // the gradient domain. Without clamping, convertTo with CV_8U/CV_16U
    // saturates negatives to 0 per-channel — if only B is positive, the
    // result is dark blue (BGR). Setting negatives to zero explicitly ensures
    // all channels are treated consistently.
    cv::Mat clamped = src.clone();
    cv::max(clamped, 0.0f, clamped);
    if (CV_MAT_DEPTH(targetType) == CV_16U) {
        clamped.convertTo(dst, CV_16U, 65535.0);
        if (dst.channels() == 3 && CV_MAT_CN(targetType) == 1)
            cv::cvtColor(dst, dst, cv::COLOR_BGR2GRAY);
    } else {
        clamped.convertTo(dst, CV_8U, 255.0);
        if (dst.channels() == 3 && CV_MAT_CN(targetType) == 1)
            cv::cvtColor(dst, dst, cv::COLOR_BGR2GRAY);
    }
    return dst;
}

// Largest axis-aligned rectangle containing no gap pixels.  This is used only
// for the tiny-gap crop decision; it is deliberately based on the actual gap
// mask rather than image brightness, so legitimate black scene content is safe.
static cv::Rect largestValidRect(const cv::Mat& gapMask) {
    if (gapMask.empty()) return {};
    const int W = gapMask.cols, H = gapMask.rows;
    std::vector<int> heights(W, 0);
    cv::Rect best;
    int64_t bestArea = 0;

    for (int y = 0; y < H; ++y) {
        const uchar* row = gapMask.ptr<uchar>(y);
        for (int x = 0; x < W; ++x)
            heights[x] = (row[x] == 0) ? heights[x] + 1 : 0;

        std::vector<int> stack;
        stack.reserve(W + 1);
        for (int x = 0; x <= W; ++x) {
            const int h = (x == W) ? 0 : heights[x];
            while (!stack.empty() && heights[stack.back()] > h) {
                const int top = stack.back(); stack.pop_back();
                const int hh = heights[top];
                const int left = stack.empty() ? 0 : stack.back() + 1;
                const int ww = x - left;
                const int64_t area = static_cast<int64_t>(ww) * hh;
                if (area > bestArea) {
                    bestArea = area;
                    best = cv::Rect(left, y - hh + 1, ww, hh);
                }
            }
            if (x < W) stack.push_back(x);
        }
    }
    return best;
}

// ============================================================
// Main entry point
// ============================================================
FillResult EdgeFillProcessor::process(const cv::Mat& croppedImage,
                                       const cv::Rect& cropRect,
                                       const EdgeFillParams& params) {
    auto t0 = std::chrono::high_resolution_clock::now();
    FillResult result;
    m_params = params;
    // FIX (coverage mask wiped by reset): callers attach the ground-truth
    // coverage mask via setAlphaMask() BEFORE process(). reset() releases
    // m_alphaMask, so every fill silently fell back to the near-black
    // content heuristic and re-synthesized dark real content (25% of a
    // night panorama). Save/restore the mask across the internal reset.
    const cv::Mat savedAlphaMask   = m_alphaMask;
    const bool   savedHasAlphaMask = m_hasAlphaMask;
    // PrintscreenV5 (spec §14.2.4): reset cancellation state per call
    m_cancelled = false;
    // FIX (vulnerability defense): Explicitly reset internal state at the
    // start of each process() call so no persistent Mat/state leaks
    // between consecutive edge-fill runs on the same instance.
    reset();
    m_alphaMask     = savedAlphaMask;
    m_hasAlphaMask  = savedHasAlphaMask;
    auto progress = [&](const std::string& s) { if (m_progress) m_progress(s); };
    progress("process() entered: " + std::to_string(croppedImage.cols) + "x" + std::to_string(croppedImage.rows));

    // ---- Timeout/watchdog defense ----
    constexpr double kMaxProcessMs = 300000.0; // 5 minutes
    auto watchdog = [&]() -> bool {
        auto now = std::chrono::high_resolution_clock::now();
        auto elapsedMs = std::chrono::duration<double, std::milli>(now - t0).count();
        if (elapsedMs > kMaxProcessMs) {
            result.success = false;
            result.errorMessage = "Edge fill timed out (exceeded " + std::to_string(static_cast<int>(kMaxProcessMs)) + " ms)";
            return false;
        }
        return true;
    };

    // Defensive: after reset(), nothing from a prior call should persist.
    if (!m_workingImage.empty() || !m_fillMask.empty() || !m_alphaMask.empty() ||
        !m_preCropImage.empty() || m_hasAlphaMask || m_hasPreCropImage) {
        // If anything remains after reset(), log but don't abort — the
        // reset above should have cleared all of it. This acts as a
        // sanity check only.
    }
    if (croppedImage.empty()) {
        result.errorMessage = "Input image is empty";
        return result;
    }
    if (!params.enabled) {
        result.success = true;
        result.filledImage = croppedImage.clone();
        return result;
    }

    m_imageSize = croppedImage.size();

    // FIX: everything below is wrapped so an OpenCV assertion (cv::Exception
    // does derive from std::exception, but be explicit) is converted into a
    // failed FillResult instead of propagating and aborting the worker with
    // only a generic log line.
    try {
        // ---- Phase 1: Generate fill mask ----
        progress("Generating true uncovered-pixel mask...");
        auto phaseStart = std::chrono::steady_clock::now();
        m_fillMask = generateFillMask(croppedImage, cropRect);
        progress("Mask generated in " + std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now()-phaseStart).count()) + " s");
        if (m_fillMask.empty()) {
            result.errorMessage = "Failed to generate fill mask";
            return result;
        }
        // V15: make the crop-or-fill decision from the TRUE uncovered mask,
        // before growIntoBleed() expands it into the blender's dark edge ramp.
        // V14 made this decision after growth; on very large panoramas a tiny
        // geometric border defect could therefore become millions of pixels
        // and incorrectly enter full-frame PatchMatch/content-aware fill.
        progress("Counting uncovered pixels...");
        const int rawFillPixels = cv::countNonZero(m_fillMask);
        progress("True uncovered pixels: " + std::to_string(rawFillPixels));
        const float totalPixels = static_cast<float>(m_fillMask.rows * m_fillMask.cols);
        result.fillRatio = totalPixels > 0.0f
            ? (rawFillPixels / totalPixels) * 100.0f : 0.0f;

        if (rawFillPixels == 0) {
            result.success     = true;
            result.filled      = false;
            result.filledImage = croppedImage.clone();
            result.fillMask    = params.generateDebugMask ? m_fillMask.clone() : cv::Mat();
            result.errorMessage = "No uncovered edge pixels detected.";
            auto t1 = std::chrono::high_resolution_clock::now();
            result.processingTimeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
            return result;
        }

        // Expand the true gap into the blender's near-black ramp. This is the
        // set of pixels that are unusable in the output, and both the crop
        // and the fill below work from it.
        //
        // FIX (dark-scene over-fill): when the ground-truth coverage mask is
        // attached, the gap mask is already exact. The geodesic dark-terrain
        // growth in growIntoBleed was designed to recover the blender ramp
        // for the brightness-heuristic FALLBACK mask, which under-covers.
        // Applied on top of the exact mask it only over-reaches: in dark
        // scenes real content satisfies the gray<20 growth rule, so the mask
        // floods deep into the scene and the fill re-synthesizes real content
        // (measured: 25% of a night panorama rewritten at defaults). With
        // the coverage mask, keep only a small unconditional ring to swallow
        // the hard black ramp, and disable the geodesic margin entirely.
        progress("Expanding mask into blend bleed...");
        phaseStart = std::chrono::steady_clock::now();
        // PrintscreenV5 (spec §14.2.4): with the feather blender there is no
        // near-black bleed ramp, so the unconditional ring is disabled together
        // with bleedMarginPx (0 in EdgeFillParams). The ground-truth coverage
        // mask is used exactly; covered pixels are never re-synthesized.
        // Restore kAlphaRingPx if multi-band blending (§14.1) is introduced.
        const int alphaRingPx = (params.bleedMarginPx > 0) ? kAlphaRingPx : 0;
        cv::Mat grownMask = m_hasAlphaMask
            ? growIntoBleed(croppedImage, m_fillMask, alphaRingPx, 0)
            : growIntoBleed(croppedImage, m_fillMask);
        progress("Bleed expansion completed in " + std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now()-phaseStart).count()) + " s");

        // V15: adaptive crop is the first choice for ANY border gap, not only
        // gaps below minGapArea.  If a clean rectangle costs at most the
        // user's crop-loss budget, cropping is both more faithful and vastly
        // cheaper than synthesizing pixels (30k-wide panoramas).
        //
        // FIX (V19, "tiny gaps along the top edge"): the crop rectangle used
        // to be fitted against the RAW uncovered mask. The coverage mask
        // counts the blender's dark edge ramp (median ~2/255 for the first
        // few px) as covered, so wherever the rectangle's edge touched a dip
        // in the wavy pano boundary, a sliver of that black ramp was kept in
        // the output and showed up as small black notches along the edge.
        // Crop decisions now use masks that include the ramp:
        //   1. the full grown mask (same one the fill uses) - cleanest edge;
        //   2. if that exceeds the budget, a tight mask (small ring + only
        //      the near-black part of the ramp) - removes every dark pixel
        //      at a much smaller area cost;
        //   3. otherwise fall through to the fill with the full grown mask.
        // The crop-vs-fill decision itself is still budgeted against a mask
        // that never balloons beyond the visibly bad pixels (V15 concern).
        if (params.adaptiveSmallGapCrop) {
            const double inputArea = static_cast<double>(m_fillMask.total());
            auto tryCrop = [&](const cv::Mat& cropMask, const char* label) -> bool {
                progress(std::string("Evaluating adaptive crop (") + label + ")...");
                const auto scanStart = std::chrono::steady_clock::now();
                const cv::Rect valid = largestValidRect(cropMask);
                progress("Adaptive-crop scan completed in " + std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now()-scanStart).count()) + " s; candidate " + std::to_string(valid.width) + "x" + std::to_string(valid.height));
                const double keptArea = static_cast<double>(valid.area());
                const float lossPct = inputArea > 0.0
                    ? static_cast<float>(100.0 * (1.0 - keptArea / inputArea)) : 100.0f;
                if (valid.area() <= 0 || lossPct > params.maxAdaptiveCropLossPercent)
                    return false;

                result.success          = true;
                result.filled           = true;
                result.cropped          = true;
                result.cropLossRatio    = lossPct;
                result.adaptiveCropRect = valid;
                result.filledImage      = croppedImage(valid).clone();
                if (params.generateDebugMask)
                    result.fillMask = cropMask(valid).clone();
                auto t1 = std::chrono::high_resolution_clock::now();
                result.processingTimeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
                return true;
            };

            if (tryCrop(grownMask, "clean edge"))
                return result;
            {
                cv::Mat tightMask = growIntoBleed(croppedImage, m_fillMask, kCropRingPx);
                if (tryCrop(tightMask, "dark pixels only"))
                    return result;
            }
            progress("Adaptive crop rejected (exceeds " +
                     std::to_string(params.maxAdaptiveCropLossPercent) +
                     "% loss budget); filling instead.");
        }

        m_fillMask = std::move(grownMask);
        const int fillPixels = cv::countNonZero(m_fillMask);

        // ---- Convert to working depth (float) ----
        progress("Converting panorama to float working image...");
        phaseStart = std::chrono::steady_clock::now();
        m_workingImage = convertToWorkingDepth(croppedImage);
        progress("Float conversion completed in " + std::to_string(std::chrono::duration<double>(std::chrono::steady_clock::now()-phaseStart).count()) + " s");
        if (m_workingImage.empty()) {
            result.errorMessage = "Depth conversion failed";
            return result;
        }

        // NOTE: a color-cast bailout guard used to live here (skip edge fill
        // if channel means were imbalanced >3:1). It was a band-aid for a
        // specific bug where featherBoundary() collapsed the whole image to
        // its blue channel via a Scalar-broadcasting mistake - see the FIX
        // comment in featherBoundary() below, which fixes that at the root.
        // convertFromWorkingDepth() also clamps stray negative values from
        // seamlessClone's gradient domain. With both of those actually fixed,
        // a blanket 3:1 ratio check has no real bug left to guard against,
        // and instead misfires constantly on ordinary photo content - a blue
        // sky, green foliage, or warm sunset light routinely exceeds 3:1 on
        // its own. That misfire silently returned the UNFILLED original
        // while still logging success, which is why the panorama border
        // gaps stayed solid black even though the log said the fill was
        // applied. Removed.

        // ---- Phase 2+3: Fill based on mode ----
        // remainingMask tracks gap pixels NOT covered by a successful clone;
        // in HYBRID mode the inpaint pass only touches those, so it refines
        // what cloning missed instead of overwriting cloned content.
        // Past this point we're committed to actually modifying pixels.
        result.filled = true;
        int clonesPerformed = 0;
        cv::Mat remainingMask = m_fillMask.clone();

        progress("Entering fill algorithm; mode=" + std::to_string(static_cast<int>(params.mode)));
        switch (params.mode) {
            case EdgeFillParams::SEAMLESS_ONLY:
                performSeamlessFill(m_workingImage, m_fillMask,
                                    remainingMask, clonesPerformed);
                // A border gap has no Poisson boundary on its open sides, so
                // a clone alone can leave up to half of it black. Never ship
                // black: diffuse whatever the clone could not light.
                if (cv::countNonZero(remainingMask) > 0)
                    performInpaintRefinement(m_workingImage, remainingMask);
                break;
            case EdgeFillParams::INPAINT_ONLY:
                performInpaintRefinement(m_workingImage, m_fillMask);
                remainingMask.setTo(0);
                break;
            case EdgeFillParams::PATCHMATCH:
                performPatchMatchFill(m_workingImage, m_fillMask);
                remainingMask.setTo(0);
                break;
            case EdgeFillParams::HYBRID:
            default:
                // FIX (2026-10-01 18:29): HYBRID seamlessClone pulls black at border
                // gaps (no valid source outside image), leaving black pixels.
                // Fall back to pure inpaint for reliable content recovery.
                performInpaintRefinement(m_workingImage, m_fillMask);
                remainingMask.setTo(0);
                clonesPerformed = 0;
                break;
        }

        // Residual black sweep. The coverage mask counts the blender's
        // black taper pixels near the warp boundary as covered, so isolated
        // "covered-but-black" slivers can survive both the bleed ring and
        // the main fill (observed: two exact-zero wedges at the bottom
        // border of a 2-image pano). Detect what is still near-black
        // within a small ring of the fill mask, keep only small components
        // (a large black region means the fill itself failed - out of scope),
        // and let Telea diffuse real content in. Strictly bounded: dark
        // scene content far from the fill area is never touched.
        {
            cv::Mat img8;
            m_workingImage.convertTo(img8, CV_8U, 255.0);
            cv::Mat gray8;
            if (img8.channels() >= 3) cv::cvtColor(img8, gray8, cv::COLOR_BGR2GRAY);
            else                      gray8 = img8;
            cv::Mat residual;
            cv::threshold(gray8, residual, kResidualBlack8U, 255, cv::THRESH_BINARY_INV);
            // PrintscreenV5: renamed from 'near' - <windows.h> defines near/far as
            // empty macros, which turned this declaration into 'cv::Mat = ...'.
            cv::Mat nearFill = cv::Mat::zeros(m_fillMask.size(), CV_8U);
            cv::dilate(m_fillMask, nearFill, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(9, 9)));
            cv::bitwise_and(residual, nearFill, residual);
            cv::Mat labels, stats, cents;
            const int n = cv::connectedComponentsWithStats(residual, labels, stats, cents, 8);
            cv::Mat keep = cv::Mat::zeros(residual.size(), CV_8U);
            for (int i = 1; i < n; ++i)
                if (stats.at<int>(i, cv::CC_STAT_AREA) <= kResidualMaxArea)
                    keep.setTo(255, labels == i);
            if (cv::countNonZero(keep) > 0) {
                progress("Residual black sweep: " +
                         std::to_string(cv::countNonZero(keep)) + " px");
                performInpaintRefinement(m_workingImage, keep);
            }
        }

        // V18: PatchMatch output is already continuous with the surrounding
        // texture; the Gaussian feather only smeared a visible soft strip
        // along every gap edge. Keep it for the Telea/clone modes.
        if (params.mode != EdgeFillParams::PATCHMATCH) {
            progress("Fill algorithm completed; feathering boundary...");
            featherBoundary(m_workingImage, m_fillMask);
            progress("Boundary feather completed.");
        } else {
            progress("Fill algorithm completed.");
        }
        // Watchdog: abort if we're running too long before expensive conversion
        if (!watchdog()) return result;

        // PrintscreenV5 (spec §14.2.4): cooperative cancellation —
        // a cancelled fill publishes nothing (honest failure, the
        // caller keeps the unfilled panorama).
        if (m_cancelled) {
            result.success = false;
            result.filled = false;
            result.errorMessage = "CANCELLED";
            return result;
        }

        // ---- Convert back to original depth ----
        progress("Converting filled panorama back to output depth...");
        result.filledImage = convertFromWorkingDepth(m_workingImage, croppedImage.type());
        progress("Output conversion completed.");
        result.success = true;
        // FIX: report what actually happened, not params.maxIterations.
        result.iterationsPerformed = clonesPerformed;

        if (params.generateDebugMask) {
            result.fillMask = m_fillMask.clone();
        }
    } catch (const cv::Exception& e) {
        result.success = false;
        result.errorMessage = std::string("OpenCV exception: ") + e.what();
        return result;
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    result.processingTimeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    // FIX (defensive output validation): if the filled image is empty or
    // has invalid state (e.g. from a previous persistent-state leak),
    // fail gracefully instead of passing a corrupt Mat to the TIFF writer.
    if (result.success && (result.filledImage.empty() ||
                          result.filledImage.cols <= 0 ||
                          result.filledImage.rows <= 0)) {
        result.success = false;
        result.errorMessage = "Output validation failed: filled image is empty or has invalid dimensions";
    }
    return result;
}

// ============================================================
// Phase 1: Mask generation
// ============================================================
cv::Mat EdgeFillProcessor::generateFillMask(const cv::Mat& image,
                                            const cv::Rect& cropRect) {
    if (m_hasAlphaMask && !m_alphaMask.empty()) {
        // FIX: use the real crop rect against the (pre-crop-sized) alpha
        // mask. Previously the alpha was always sampled at (0,0,w,h) — the
        // top-left corner of the panorama — regardless of where the crop was.
        cv::Rect r = cropRect;
        cv::Rect alphaBounds(0, 0, m_alphaMask.cols, m_alphaMask.rows);
        if (r.area() <= 0) r = cv::Rect(0, 0, image.cols, image.rows);

        if ((r & alphaBounds) == r && r.size() == image.size()) {
            return generateFillMaskFromAlpha(m_alphaMask, r);
        }
        // PrintscreenV5 (spec §14.2.2): the brightness heuristic shall not be
        // used for panoramas (dark Skyrim scenes). A coverage mask that does
        // not line up is an error: return an empty mask so process() fails
        // honestly ("Failed to generate fill mask") instead of guessing.
        return cv::Mat();
    }
    return generateFillMaskFromContent(image);
}

cv::Mat EdgeFillProcessor::generateFillMaskFromAlpha(const cv::Mat& alphaMask,
                                                        const cv::Rect& cropRect) {
    cv::Mat mask = cv::Mat::zeros(cropRect.size(), CV_8UC1);
    if (alphaMask.empty()) return mask;

    cv::Mat croppedAlpha = alphaMask(cropRect);

    // FIX: normalize to 8U BEFORE thresholding so the output mask is always
    // CV_8UC1 (a 16U alpha previously produced a 16U "mask" that cv::inpaint
    // rejects downstream).
    cv::Mat alpha8;
    if (croppedAlpha.depth() == CV_16U)
        croppedAlpha.convertTo(alpha8, CV_8U, 1.0 / 256.0);
    else if (croppedAlpha.depth() == CV_32F)
        croppedAlpha.convertTo(alpha8, CV_8U, 255.0);
    else
        alpha8 = croppedAlpha;
    if (alpha8.channels() > 1)
        cv::cvtColor(alpha8, alpha8, cv::COLOR_BGR2GRAY);

    cv::Mat binary;
    cv::threshold(alpha8, binary, 0, 255, cv::THRESH_BINARY);
    cv::bitwise_not(binary, mask);
    return mask;
}

cv::Mat EdgeFillProcessor::generateFillMaskFromContent(const cv::Mat& image) {
    cv::Mat gray;
    if (image.channels() >= 3) {
        cv::cvtColor(image, gray, cv::COLOR_BGR2GRAY);
    } else {
        gray = image.clone();
    }

    // Detect unfilled regions: (near-)black areas. Scaled consistently across
    // depths so the same ~10%-of-range cutoff applies regardless of bit depth.
    cv::Mat binary;
    if (gray.depth() == CV_16U) {
        int t16 = kNearBlackThreshold8U * 257; // 8U->16U scale (255*257=65535)
        cv::threshold(gray, binary, t16, 65535, cv::THRESH_BINARY);
        binary.convertTo(binary, CV_8U, 1.0 / 257.0);
    } else if (gray.depth() == CV_32F) {
        cv::threshold(gray, binary, kNearBlackThreshold8U / 255.0, 255.0, cv::THRESH_BINARY);
        binary.convertTo(binary, CV_8U);
    } else {
        cv::threshold(gray, binary, kNearBlackThreshold8U, 255, cv::THRESH_BINARY);
    }

    cv::Mat mask;
    cv::bitwise_not(binary, mask);

    // Close pinholes inside the gap.
    // FIX (V19): this used to run a 5x5 MORPH_OPEN first "to clean up
    // noise". An opening deletes every structure thinner than the kernel,
    // and the warp gaps along a pano's top/bottom edge are often only 1-4 px
    // tall slivers - they were erased from the mask, never filled, and
    // stayed black in the export. Isolated interior specks are already
    // discarded by the border-connectivity filter below, so the opening
    // bought nothing.
    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5));
    cv::morphologyEx(mask, mask, cv::MORPH_CLOSE, kernel);

    // FIX: keep only components that touch the image border. Edge-fill gaps
    // (pano boundary vs crop rect) are by definition border-connected;
    // interior black blobs are legitimate content (deep shadows, night sky)
    // and must NOT be inpainted over.
    cv::Mat labels, stats, centroids;
    int nComp = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8);
    cv::Mat borderMask = cv::Mat::zeros(mask.size(), CV_8UC1);
    for (int i = 1; i < nComp; ++i) {
        int x = stats.at<int>(i, cv::CC_STAT_LEFT);
        int y = stats.at<int>(i, cv::CC_STAT_TOP);
        int w = stats.at<int>(i, cv::CC_STAT_WIDTH);
        int h = stats.at<int>(i, cv::CC_STAT_HEIGHT);
        bool touchesBorder = (x == 0 || y == 0 ||
                              x + w >= mask.cols || y + h >= mask.rows);
        if (touchesBorder)
            borderMask.setTo(255, labels == i);
    }
    return borderMask;
}

cv::Mat EdgeFillProcessor::growIntoBleed(const cv::Mat& image,
                                         const cv::Mat& gapMask,
                                         int ringPx, int marginPx) const {
    if (gapMask.empty() || cv::countNonZero(gapMask) == 0) return gapMask.clone();
    const int margin = (marginPx < 0) ? std::max(0, m_params.bleedMarginPx)
                                     : std::max(0, marginPx);
    const int ring   = (ringPx < 0) ? kBleedRingPx : ringPx;
    if (margin == 0 && ring == 0) return gapMask.clone();

    cv::Mat gray;
    if (image.channels() >= 3) cv::cvtColor(image, gray, cv::COLOR_BGR2GRAY);
    else                       gray = image;
    cv::Mat gray8;
    if      (gray.depth() == CV_16U) gray.convertTo(gray8, CV_8U, 1.0 / 257.0);
    else if (gray.depth() == CV_32F) gray.convertTo(gray8, CV_8U, 255.0);
    else                             gray8 = gray;
    cv::Mat nearBlack = gray8 < kBleedThreshold8U;   // 255 where dark

    cv::Mat k3 = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3));
    // Unconditional ring via one distance transform (a 40-iteration 3x3
    // dilate over a 90 MP panorama is needlessly slow).
    cv::Mat dist;
    cv::distanceTransform(~gapMask, dist, cv::DIST_L2, 3);
    cv::Mat grown = dist <= static_cast<float>(ring);

    // Geodesic growth: each step may only step onto near-black pixels, so
    // the mask follows the dark ramp and stops at real content.
    for (int i = 0; i < margin; ++i) {
        cv::Mat next;
        cv::dilate(grown, next, k3);
        cv::Mat allowed = nearBlack | grown;
        cv::bitwise_and(next, allowed, next);
        if (cv::countNonZero(next != grown) == 0) break;
        grown = next;
    }
    // Close pinholes the constrained growth can leave inside the ring.
    cv::Mat k5 = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5));
    cv::morphologyEx(grown, grown, cv::MORPH_CLOSE, k5);
    return grown;
}

// ============================================================
// Phase 2: Seamless cloning fill
// ============================================================
// FIX (was the core bug): three things were wrong here.
//  1. cv::seamlessClone requires CV_8UC3; it was fed the CV_32F working
//     image and threw, aborting the whole fill (gaps stayed black).
//  2. The destination point passed was cand.center — the SOURCE patch
//     location — so even with correct types the patch was pasted back onto
//     its own footprint and the gap was never written.
//  3. The gap was then erased from the working mask anyway, so the loop
//     believed it had filled everything.
// Now: stage in 8-bit, clone TO the gap center, validate that the patch
// footprint fits inside the image on both ends, and merge only the touched
// patch rectangles back into the float image (untouched pixels keep full
// 16-bit-derived precision).
// ============================================================
void EdgeFillProcessor::performSeamlessFill(cv::Mat& image, const cv::Mat& fillMask,
                                            cv::Mat& remainingMask,
                                            int& clonesPerformed) {
    const cv::Rect imgBounds(0, 0, image.cols, image.rows);

    // 8-bit staging copy (seamlessClone requirement)
    cv::Mat staging;
    image.convertTo(staging, CV_8U, 255.0);

    // Gap pixels a clone wrote — used for the precision-preserving merge
    // back into the float image. Restricted to the gap: MIXED_CLONE also
    // rewrites the real content under the patch footprint (it mixes the
    // source gradients into it), which showed up as large colour smears
    // across the panorama when the whole destRect was merged back.
    cv::Mat touchedMask = cv::Mat::zeros(image.size(), CV_8UC1);
    std::vector<cv::Rect> clonedRects;

    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(fillMask.clone(), contours, cv::RETR_EXTERNAL,
                     cv::CHAIN_APPROX_SIMPLE);
    if (contours.empty()) return;

    // Largest gaps first — they benefit most from structural cloning, and
    // maxIterations caps how many clones we run.
    std::sort(contours.begin(), contours.end(),
              [](const std::vector<cv::Point>& a, const std::vector<cv::Point>& b) {
                  return cv::contourArea(a) > cv::contourArea(b);
              });

    for (auto& contour : contours) {
        if (clonesPerformed >= m_params.maxIterations) break;
        // Defensive: loop is bounded by maxIterations + contour count.
        // Watchdog at process() level catches long-running fills.

        cv::Rect bbox = cv::boundingRect(contour);
        if (bbox.width <= 0 || bbox.height <= 0) continue;

        // Desired patch: gap size grown by patchSizeRatio on each side
        int wantW = std::min(kMaxPatchDim,
            static_cast<int>(bbox.width  * (1.0f + m_params.patchSizeRatio * 2.0f)));
        int wantH = std::min(kMaxPatchDim,
            static_cast<int>(bbox.height * (1.0f + m_params.patchSizeRatio * 2.0f)));
        if (m_params.preserveAspectRatio) {
            int maxDim = std::max(wantW, wantH);
            wantW = wantH = std::min(maxDim, kMaxPatchDim);
        }

        // Destination: centered on the gap, shrunk so the footprint fits
        // entirely inside the image (seamlessClone hard-requires this).
        cv::Point destCenter(bbox.x + bbox.width / 2, bbox.y + bbox.height / 2);
        int halfW = std::min({wantW / 2, destCenter.x, image.cols - 1 - destCenter.x});
        int halfH = std::min({wantH / 2, destCenter.y, image.rows - 1 - destCenter.y});
        if (halfW < kMinPatchHalf || halfH < kMinPatchHalf)
            continue;   // gap too close to the border for cloning — inpaint handles it

        cv::Size patchSize(halfW * 2, halfH * 2);
        cv::Rect destRect(destCenter.x - halfW, destCenter.y - halfH,
                          patchSize.width, patchSize.height);
        if ((destRect & imgBounds) != destRect) continue;

        auto candidates = findPatchCandidates(staging, fillMask, bbox,
                                              patchSize, destCenter);
        if (candidates.empty()) continue;

        std::sort(candidates.begin(), candidates.end(),
                  [](const PatchCandidate& a, const PatchCandidate& b) {
                      return a.score > b.score;
                  });

        bool cloned = false;
        for (auto& cand : candidates) {
            if ((cand.sourceRect & imgBounds) != cand.sourceRect) continue;
            try {
                cv::Mat patch = staging(cand.sourceRect).clone();
                cv::Mat patchMask(patch.size(), CV_8UC1, cv::Scalar(255));
                cv::Mat blended;
                // MIXED_CLONE: over the black gap the source gradients
                // dominate (content flows in); over existing pixels the
                // stronger destination gradients are preserved.
                cv::seamlessClone(patch, staging, patchMask, destCenter,
                                  blended, cv::MIXED_CLONE);
                blended.copyTo(staging);
                // FIX (2026-07-22): seamlessClone with MIXED_CLONE can
                // produce negative values in the gradient domain. When
                // convertFromWorkingDepth converts back to 8-bit, negatives
                // saturate to 0. If only the B channel survives, the result
                // is a dark blue image. Clamp negatives to zero here while
                // still in 8-bit staging (saturating cast handles it).
                // The merge back to float via stagedF.copyTo preserves this.
                cloned = true;
                break;
            } catch (const cv::Exception&) {
                continue;   // try the next candidate
            }
        }

        if (cloned) {
            ++clonesPerformed;
            touchedMask(destRect).setTo(255, fillMask(destRect));
            clonedRects.push_back(destRect);
        }
    }

    // A border gap has no valid Poisson boundary on its open sides, so the
    // clone is pulled toward black there and negative gradient-domain values
    // saturate to exactly 0. Previously the whole destRect was dropped from
    // remainingMask anyway, so those pixels were never inpainted and stayed
    // black in the export. Keep any gap pixel that is still near-black for
    // the inpaint pass.
    if (!clonedRects.empty()) {
        cv::Mat gray;
        cv::cvtColor(staging, gray, cv::COLOR_BGR2GRAY);
        cv::Mat stillDark = gray < kNearBlackThreshold8U;
        // Per-channel clipping in the gradient domain also leaves saturated
        // colour speckle (one channel at 0, the others not). Treat any pixel
        // with a clipped channel as unfilled too.
        {
            cv::Mat ch[3];
            cv::split(staging, ch);
            cv::Mat minCh = cv::min(cv::min(ch[0], ch[1]), ch[2]);
            stillDark |= (minCh == 0);
        }
        for (const auto& r : clonedRects) {
            cv::Mat roi = remainingMask(r);
            cv::bitwise_and(roi, stillDark(r), roi);
        }
    }

    // Merge staged results back into the float working image — ONLY the
    // rectangles a clone actually wrote. Precision loss (8-bit quantization)
    // is confined to those patches; the rest of the image is untouched.
    if (cv::countNonZero(touchedMask) > 0) {
        cv::Mat stagedF;
        staging.convertTo(stagedF, CV_32F, 1.0 / 255.0);
        stagedF.copyTo(image, touchedMask);
    }
}

std::vector<PatchCandidate> EdgeFillProcessor::findPatchCandidates(
    const cv::Mat& staging, const cv::Mat& fillMask,
    const cv::Rect& gapBBox, const cv::Size& patchSize,
    const cv::Point& destCenter) {

    std::vector<PatchCandidate> candidates;
    const cv::Rect imgBounds(0, 0, staging.cols, staging.rows);
    const int pw = patchSize.width;
    const int ph = patchSize.height;

    // Sample source positions adjacent to the gap on all four sides plus
    // the four diagonals. Offsets are patch-sized so the source footprint
    // sits just outside the gap bbox.
    const cv::Point gc(gapBBox.x + gapBBox.width / 2,
                       gapBBox.y + gapBBox.height / 2);
    const int ox = gapBBox.width  / 2 + pw / 2;
    const int oy = gapBBox.height / 2 + ph / 2;

    const cv::Point centers[8] = {
        { gc.x,      gc.y - oy }, // above
        { gc.x,      gc.y + oy }, // below
        { gc.x - ox, gc.y      }, // left
        { gc.x + ox, gc.y      }, // right
        { gc.x - ox, gc.y - oy }, // diagonals
        { gc.x + ox, gc.y - oy },
        { gc.x - ox, gc.y + oy },
        { gc.x + ox, gc.y + oy },
    };

    for (const auto& c : centers) {
        cv::Rect src(c.x - pw / 2, c.y - ph / 2, pw, ph);
        // Source must fit ENTIRELY in the image at full patch size —
        // seamlessClone needs src.size() to match the dest footprint, so no
        // clamping/shrinking here (the old code clamped the rect but kept the
        // stale center, a reliable out-of-bounds crash).
        if ((src & imgBounds) != src) continue;

        PatchCandidate cand;
        cand.sourceRect = src;
        cand.destRect   = cv::Rect(destCenter.x - pw / 2, destCenter.y - ph / 2, pw, ph);
        cand.destCenter = destCenter;
        cand.score      = scorePatchCandidate(staging, fillMask, src);
        if (cand.score > 0.0f) candidates.push_back(cand);
    }
    return candidates;
}

float EdgeFillProcessor::scorePatchCandidate(const cv::Mat& staging,
                                             const cv::Mat& fillMask,
                                             const cv::Rect& sourceRect) {
    // FIX: reject sources that contain other gap regions — previously a
    // source patch overlapping a neighboring black gap would clone black
    // pixels straight into the fill.
    int gapPixels = cv::countNonZero(fillMask(sourceRect));
    float gapFrac = static_cast<float>(gapPixels) / static_cast<float>(sourceRect.area());
    if (gapFrac > kMaxGapFraction) return -1.0f;

    cv::Mat patchGray;
    cv::Mat patch = staging(sourceRect);
    if (patch.channels() >= 3) {
        cv::cvtColor(patch, patchGray, cv::COLOR_BGR2GRAY);
    } else {
        patchGray = patch;
    }

    // Variance = texture richness
    cv::Scalar mean, stddev;
    cv::meanStdDev(patchGray, mean, stddev);
    float variance = static_cast<float>(stddev[0] * stddev[0]);
    if (variance < kMinTextureVar) return -1.0f; // Reject uniform patches

    // Prefer sources toward the image interior (real content, away from
    // other boundary gaps).
    float cx = staging.cols / 2.0f;
    float cy = staging.rows / 2.0f;
    float dx = (sourceRect.x + sourceRect.width  / 2.0f - cx) / cx;
    float dy = (sourceRect.y + sourceRect.height / 2.0f - cy) / cy;
    float centerDist = std::sqrt(dx * dx + dy * dy);

    // Penalize gap contamination too — cleaner sources win ties.
    return variance * (2.0f - centerDist) * (1.0f - gapFrac);
}

// ============================================================
// Phase 3: Telea inpainting refinement
// ============================================================
// FIX: cv::inpaint is 8-bit-only, so the round trip is unavoidable — but the
// old code wrote the ENTIRE 8-bit result back over the float image,
// quantizing every pixel of a 16-bit panorama to 8-bit (global banding).
// Now only the masked (actually inpainted) pixels are merged back.
// ============================================================
void EdgeFillProcessor::performInpaintRefinement(cv::Mat& image, const cv::Mat& mask) {
    if (mask.empty() || cv::countNonZero(mask) == 0) return;

    cv::Mat mask8;
    if (mask.type() != CV_8UC1) mask.convertTo(mask8, CV_8U);
    else                        mask8 = mask;

    cv::Mat img8;
    image.convertTo(img8, CV_8U, 255.0);

    cv::Mat result8;
    cv::inpaint(img8, mask8, result8, m_params.inpaintRadius, cv::INPAINT_TELEA);

    cv::Mat resultF;
    result8.convertTo(resultF, CV_32F, 1.0 / 255.0);
    resultF.copyTo(image, mask8);   // masked pixels only
}

// ============================================================
// Phase 2-alt: PatchMatch structured fill
// Replaces seamless clone + Telea with multi-scale patch-based
// completion. Copies real texture patches from surrounding known
// image into the hole via PatchMatch NNF + voting. Produces
// structured, coherent fills for large gaps.
// ============================================================
// ============================================================
// V21: thin-gap pre-pass
// Thin gaps are detected PER COLUMN as vertical hole runs no taller than
// maxHeight, NOT by component bbox: the content-derived mask often bridges
// a thin between-image gap to the deep border band (one connected component),
// which a bbox test can never split back apart.
// ============================================================
void EdgeFillProcessor::fillThinGaps(cv::Mat& image, cv::Mat& mask, int maxHeight) {
    if (maxHeight <= 0 || mask.empty() || cv::countNonZero(mask) == 0) return;
    const int H = mask.rows, W = mask.cols;

    // 1) Per-column run extraction: runs of hole pixels with height in
    // [3, maxHeight] are thin. (Runs of 1-2px are mask noise; deeper runs
    // belong to the bands the main pass handles.)
    cv::Mat thin = cv::Mat::zeros(mask.size(), CV_8U);
    for (int x = 0; x < W; ++x) {
        int runStart = -1;
        for (int y = 0; y <= H; ++y) {
            const bool hole = (y < H) && mask.at<uchar>(y, x) != 0;
            if (hole && runStart < 0) runStart = y;
            if (!hole && runStart >= 0) {
                const int len = y - runStart;
                if (len >= 3 && len <= maxHeight)
                    thin.rowRange(runStart, y).col(x).setTo(255);
                runStart = -1;
            }
        }
    }
    if (cv::countNonZero(thin) == 0) return;

    // 2) Group thin pixels into components (8-connected; a horizontal gap
    // yields one component) and fill each in its own full-resolution ROI.
    cv::Mat labels, stats, cents;
    const int n = cv::connectedComponentsWithStats(thin, labels, stats, cents, 8);
    if (n <= 1) return;

    const int context = std::max(256, maxHeight * 4);
    const cv::Rect imageBounds(0, 0, W, H);

    // Larger components first: their fill gives the smaller neighbours a
    // better already-textured neighbourhood if ROIs overlap.
    std::vector<int> order(n - 1);
    for (int i = 0; i < n - 1; ++i) order[static_cast<size_t>(i)] = i + 1;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return stats.at<int>(a, cv::CC_STAT_AREA) > stats.at<int>(b, cv::CC_STAT_AREA);
    });

    for (int i : order) {
        const int bx = stats.at<int>(i, cv::CC_STAT_LEFT);
        const int by = stats.at<int>(i, cv::CC_STAT_TOP);
        const int bw = stats.at<int>(i, cv::CC_STAT_WIDTH);
        const int bh = stats.at<int>(i, cv::CC_STAT_HEIGHT);

        const cv::Rect roiRaw(bx - context, by - context,
                              bw + context * 2, bh + context * 2);
        const cv::Rect roi = roiRaw & imageBounds;
        if (roi.width < m_params.pmPatchSize * 3 || roi.height < m_params.pmPatchSize * 3)
            continue;

        // Local PatchMatch at full resolution: measured texture-correct on
        // isolated thin gaps (0.94 alone vs 0.19 sharing a tile with a band).
        // The ROI may contain band pixels too; the mask given to the inpainter
        // is the component's own mask restricted to thin runs, so the deep
        // band is NOT filled here (the main pass owns it); it is excluded
        // from the search entirely (see localExclude below).
        cv::Mat localImage = image(roi).clone();
        cv::Mat compInRoi;
        cv::compare(labels(roi), i, compInRoi, cv::CMP_EQ);
        // FIX (2026-11-22, black blocks at the top edge): every OTHER hole
        // pixel in the ROI (the deep border band, thin components not filled
        // yet) is still UNFILLED GAP at this point - black background, not
        // texture. They used to be handed to PatchMatch as "known", so a
        // thin run that abuts a deeper part of the gap (the step in the pano
        // outline where two source images meet) matched its black neighbours
        // and was filled with copies of the gap itself. Those pixels are now
        // passed as an exclude mask: never a patch source, never matching
        // context, and not written. 'mask' is the live hole mask (components
        // already filled by this loop have been removed from it), so their
        // real fill still counts as known texture.
        cv::Mat localExclude = mask(roi).clone();
        localExclude.setTo(0, compInRoi);

        PatchMatchInpainter pm(m_params.pmPatchSize,
                              m_params.pmPyramidLevels,
                              m_params.pmIterationsPerLevel);
        pm.setSearchRadius(m_params.pmSearchRadius);
        cv::Mat localImageFill = localImage.clone();
        pm.inpaint(localImageFill, compInRoi, localExclude);

        // Copy only this component's pixels back.
        localImageFill.copyTo(image(roi), compInRoi);

        // Remove from the main mask so the big pyramid never touches it.
        mask.setTo(0, labels == i);
    }
}

void EdgeFillProcessor::performPatchMatchFill(cv::Mat& image, const cv::Mat& fillMask) {
    if (fillMask.empty() || cv::countNonZero(fillMask) == 0) return;

    // V18: large panoramas used to drop to per-tile Telea here (V17). On
    // border gaps hundreds of px tall (e.g. Cow-wide, 31k x 2.9k) Telea
    // produced vertical streaks along the bottom and grey smears along the
    // top - effectively no usable fill. Instead, run PatchMatch on a
    // downscaled copy (bounded cost), then reconstruct the hole at FULL
    // resolution by following the upscaled NNF back into real full-res
    // pixels. The fill keeps the source texture's sharpness while the search
    // only ever touches ~kWorkPixels pixels.
    // Images at or below the work budget are searched directly.
    // V19: budget doubled (owner-approved 2x fill-time cost). G1-class
    // panoramas (~9.2MP) now search directly at full resolution - the
    // path measured texture-correct - and larger images downscale less.
    constexpr double  kWorkPixels = 12.0e6;

    // V21: thin-gap pre-pass. Between-image gaps a few px tall are sub-pixel
    // at coarse pyramid levels, so in the main pass they inherited the deep
    // border band's coarse fill and came out smeared. Fill each thin
    // component in its own full-resolution local ROI first (isolated-ROI
    // fills measured texture-correct), then drop it from the main mask so
    // the big pyramid never touches it.
    cv::Mat mainMask = fillMask.clone();
    if (m_params.pmThinGapMaxHeight > 0)
        fillThinGaps(image, mainMask, m_params.pmThinGapMaxHeight);

    if (cv::countNonZero(mainMask) == 0) return;
    if (static_cast<double>(image.total()) <= kWorkPixels) {
        patchMatchTiles(image, mainMask, nullptr);
        return;
    }

    const double s = std::sqrt(kWorkPixels / static_cast<double>(image.total()));
    const cv::Size lowSize(std::max(1, static_cast<int>(std::lround(image.cols * s))),
                           std::max(1, static_cast<int>(std::lround(image.rows * s))));
    cv::Mat lowImg, lowMask;
    cv::resize(image, lowImg, lowSize, 0, 0, cv::INTER_AREA);
    // Conservative: any low-res pixel touching the hole is a hole, so every
    // low-res "known" source maps back onto known full-res pixels.
    cv::resize(mainMask, lowMask, lowSize, 0, 0, cv::INTER_AREA);
    lowMask = lowMask > 0;

    cv::Mat lowNnf(lowSize, CV_32SC2, cv::Scalar::all(0));
    patchMatchTiles(lowImg, lowMask, &lowNnf);

    const double sx = static_cast<double>(lowSize.width)  / image.cols;
    const double sy = static_cast<double>(lowSize.height) / image.rows;
    // Vote window spans about one low-res pixel each side. V19: the blend
    // was the fog - averaging every neighbouring vote mixed differently-
    // offset source textures into smears. The window now only NOMINATES
    // candidates; the dominant (modal) source point is copied 1:1 and
    // coherent NNF regions keep real source texture.
    const int half = std::max(1, static_cast<int>(std::ceil(1.0 / std::min(sx, sy))));
    const int W = image.cols, H = image.rows;
    const int lw = lowSize.width, lh = lowSize.height;

    // Hole pixels are written and only known pixels are read, so the image
    // can be updated in place without a (panorama-sized) snapshot.
    cv::parallel_for_(cv::Range(0, H), [&](const cv::Range& range) {
        for (int y = range.start; y < range.end; ++y) {
            const uchar* m = mainMask.ptr<uchar>(y);
            cv::Vec3f* out = image.ptr<cv::Vec3f>(y);
            for (int x = 0; x < W; ++x) {
                if (m[x] == 0) continue;
                std::vector<std::pair<int, int>> cands;
                for (int oy = -half; oy <= half; ++oy) {
                    const int qy = y + oy;
                    if (qy < 0 || qy >= H) continue;
                    const uchar* qm = mainMask.ptr<uchar>(qy);
                    const int ly = std::min(lh - 1, static_cast<int>(qy * sy));
                    const uchar* lm = lowMask.ptr<uchar>(ly);
                    const cv::Vec2i* ln = lowNnf.ptr<cv::Vec2i>(ly);
                    for (int ox = -half; ox <= half; ++ox) {
                        const int qx = x + ox;
                        if (qx < 0 || qx >= W || qm[qx] == 0) continue;
                        const int lx = std::min(lw - 1, static_cast<int>(qx * sx));
                        if (lm[lx] == 0) continue;
                        const cv::Vec2i n = ln[lx];
                        if (n[0] == 0 && n[1] == 0) continue;   // no match (Telea tile)
                        const int py = y + static_cast<int>(std::lround(n[0] / sy));
                        const int px = x + static_cast<int>(std::lround(n[1] / sx));
                        if (py < 0 || py >= H || px < 0 || px >= W) continue;
                        if (mainMask.at<uchar>(py, px) != 0) continue;
                        cands.emplace_back(px, py);
                    }
                }
                if (!cands.empty()) {
                    // Modal source: most frequent candidate wins;
                    // coherent regions copy real texture 1:1, ambiguous
                    // pixels resolve to the dominant neighbour instead
                    // of a multi-texture average.
                    int bestI = 0, bestCnt = -1;
                    for (size_t i = 0; i < cands.size(); ++i) {
                        int c = 0;
                        for (size_t j = 0; j < cands.size(); ++j)
                            if (cands[j] == cands[i]) ++c;
                        if (c > bestCnt) { bestCnt = c; bestI = static_cast<int>(i); }
                    }
                    out[x] = image.at<cv::Vec3f>(cands[bestI].second, cands[bestI].first);
                } else {
                    // No usable match: bilinear sample of the low-res fill.
                    const float fx = std::clamp(static_cast<float>((x + 0.5) * sx - 0.5), 0.f, lw - 1.f);
                    const float fy = std::clamp(static_cast<float>((y + 0.5) * sy - 0.5), 0.f, lh - 1.f);
                    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
                    const int x1 = std::min(lw - 1, x0 + 1), y1 = std::min(lh - 1, y0 + 1);
                    const float ax = fx - x0, ay = fy - y0;
                    out[x] = (lowImg.at<cv::Vec3f>(y0, x0) * (1 - ax) + lowImg.at<cv::Vec3f>(y0, x1) * ax) * (1 - ay)
                           + (lowImg.at<cv::Vec3f>(y1, x0) * (1 - ax) + lowImg.at<cv::Vec3f>(y1, x1) * ax) * ay;
                }
            }
        }
    });
}

void EdgeFillProcessor::patchMatchTiles(cv::Mat& image, const cv::Mat& fillMask,
                                        cv::Mat* nnfOut) {
    // V16: NEVER run PatchMatch over the complete image in one go. Divide the
    // hole into bounded core tiles. Each tile receives a generous context
    // halo containing the REAL fill mask, so neighbouring hole pixels cannot
    // accidentally be sampled as valid texture. PatchMatch may fill the whole
    // local hole, but only the current core's masked pixels are copied back.
    // V18: tiles run in parallel; each reads an unmodified snapshot and
    // writes only its own (disjoint) core.
    constexpr int kCoreTile = 1024;
    const int context = std::max({256, m_params.bleedMarginPx + 64,
                                  m_params.pmPatchSize * 24});
    const cv::Rect imageBounds(0, 0, image.cols, image.rows);

    cv::Mat points;
    cv::findNonZero(fillMask, points);
    if (points.empty()) return;
    const cv::Rect holeBox = cv::boundingRect(points);

    std::vector<cv::Rect> cores;
    for (int cy = holeBox.y; cy < holeBox.y + holeBox.height; cy += kCoreTile) {
        const int ch = std::min(kCoreTile, holeBox.y + holeBox.height - cy);
        for (int cx = holeBox.x; cx < holeBox.x + holeBox.width; cx += kCoreTile) {
            const int cw = std::min(kCoreTile, holeBox.x + holeBox.width - cx);
            const cv::Rect core(cx, cy, cw, ch);
            if (cv::countNonZero(fillMask(core)) > 0) cores.push_back(core);
        }
    }
    if (cores.empty()) return;

    const cv::Mat snapshot = image.clone();
    // PrintscreenV5 (spec §14.2.4): cooperative cancellation. Tiles
    // check the token and skip; a cancelled run copies back only
    // fully completed tiles, and process() discards the whole fill
    // (m_cancelled) so no partial fill is ever published. Benign
    // data race on the flag (set-only) across parallel_for_ tiles.
    volatile bool tileCancelled = false;
    cv::parallel_for_(cv::Range(0, static_cast<int>(cores.size())), [&](const cv::Range& r) {
        for (int i = r.start; i < r.end; ++i) {
            if (tileCancelled || (m_cancelCheck && m_cancelCheck())) {
                m_cancelled = true;
                tileCancelled = true;
                continue;
            }
            const cv::Rect core = cores[static_cast<size_t>(i)];
            cv::Rect roi(core.x - context, core.y - context,
                         core.width + context * 2, core.height + context * 2);
            roi &= imageBounds;

            cv::Mat localImage = snapshot(roi).clone();
            cv::Mat localMask  = fillMask(roi).clone();
            cv::Mat localNnf;

            // If the local window is almost entirely hole there is not enough
            // known texture for PatchMatch to search. Telea is a bounded,
            // deterministic safety fallback restricted to this ROI.
            const double holeFraction = static_cast<double>(cv::countNonZero(localMask)) /
                                        static_cast<double>(localMask.total());
            if (holeFraction < 0.80) {
                PatchMatchInpainter pm(m_params.pmPatchSize,
                                       m_params.pmPyramidLevels,
                                       m_params.pmIterationsPerLevel);
                pm.setSearchRadius(m_params.pmSearchRadius);
                // PrintscreenV5 (spec §14.2.4): forward the cancel
                // token into the pyramid level/iteration loops
                pm.setCancelCheck(m_cancelCheck);
                pm.inpaint(localImage, localMask);
                // PrintscreenV5: cancelled mid-pyramid — discard this
                // tile's partial result (do not copy back)
                if (pm.wasCancelled()) {
                    m_cancelled = true;
                    tileCancelled = true;
                    continue;
                }
                localNnf = pm.lastNNF();
            } else {
                cv::Mat local8, filled8;
                localImage.convertTo(local8, CV_8U, 255.0);
                cv::inpaint(local8, localMask, filled8,
                            std::max(3.0, m_params.inpaintRadius), cv::INPAINT_TELEA);
                filled8.convertTo(localImage, CV_32F, 1.0 / 255.0);
            }

            const cv::Rect coreInRoi(core.x - roi.x, core.y - roi.y,
                                     core.width, core.height);
            const cv::Mat coreMask = fillMask(core);
            localImage(coreInRoi).copyTo(image(core), coreMask);
            if (nnfOut && !localNnf.empty())
                localNnf(coreInRoi).copyTo((*nnfOut)(core), coreMask);
        }
    });
}

// ============================================================
// Phase 4: Boundary feathering
// ============================================================
void EdgeFillProcessor::featherBoundary(cv::Mat& image, const cv::Mat& fillMask) {
    int bw = m_params.blendWidth;
    if (bw <= 0) return;

    // Band straddling the fill boundary: dilate & ~erode covers both sides
    // of the seam instead of only the ring outside it.
    cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE,
                                               cv::Size(bw * 2 + 1, bw * 2 + 1));
    cv::Mat dilated, eroded;
    cv::dilate(fillMask, dilated, kernel);
    cv::erode(fillMask, eroded, kernel);

    cv::Mat bandMask = dilated & ~eroded;
    if (cv::countNonZero(bandMask) == 0) return;

    int ksize = (bw * 2 + 1) | 1;   // guaranteed odd
    cv::Mat blurred;
    cv::GaussianBlur(image, blurred, cv::Size(ksize, ksize), bw / 2.0f);

    // Blend original with blurred in the boundary band
    cv::Mat bandF;
    bandMask.convertTo(bandF, CV_32F, 1.0 / 255.0);
    if (bandF.channels() == 1 && image.channels() == 3) {
        cv::Mat channels[3] = { bandF, bandF, bandF };
        cv::merge(channels, 3, bandF);
    }

    // FIX (root cause of the dark-blue output): the previous line was
    //     image = image.mul(1.0f - bandF) + blurred.mul(bandF);
    // In OpenCV, `1.0f - bandF` on a 3-channel Mat resolves to
    // operator-(Scalar, Mat), and Scalar(1.0f) is (1, 0, 0, 0) - the 1 is
    // applied to channel 0 (Blue) ONLY. The per-channel multiplier was
    // therefore (1-band, -band, -band): outside the feather band (band == 0,
    // i.e. almost the whole image) Green and Red were multiplied by ZERO,
    // and inside the band they went negative and were clamped to 0 by
    // convertFromWorkingDepth. Result: the entire image collapsed to the
    // Blue channel on every edge-fill run. Build the inverse-band weight
    // explicitly with Scalar::all(1) so ALL channels get 1 - band.
    cv::Mat invBandF = cv::Scalar::all(1.0) - bandF;
    image = image.mul(invBandF) + blurred.mul(bandF);
}
