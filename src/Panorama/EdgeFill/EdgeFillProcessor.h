#pragma once
#include "EdgeFillParams.h"
#include "PatchMatchInpainter.h"
#include <opencv2/core.hpp>
#include <string>
#include <vector>
#include <memory>
#include <functional>

// ============================================================
// EdgeFillProcessor
// Content-aware fill for irregular gaps between stitched
// panorama boundary and user-defined crop rectangle.
//
// Applied AFTER cropping in Phase 6, only when enabled.
// Hybrid algorithm: Seamless cloning (structure) + Telea inpainting (detail)
// Full 16-bit support via float intermediate (CV_32FC3).
//
// FIX: seamlessClone / inpaint are 8-bit-only OpenCV APIs. Both phases now
// stage through a CV_8UC3 copy and merge results back into the CV_32F
// working image ONLY where pixels were actually filled, so the untouched
// majority of a 16-bit panorama keeps full precision. Previously the whole
// image was round-tripped through 8-bit (global banding in 16-bit TIFFs),
// and seamlessClone was fed CV_32F directly, which throws in OpenCV 4.x —
// aborting the entire fill and leaving the gaps black.
// ============================================================

struct FillResult {
    cv::Mat filledImage;       // Output image (same type/size as input)
    cv::Mat fillMask;          // 8UC1: 255 = filled, 0 = original
    bool    success = false;
    // FIX: success only means "no exception / no error" - it was previously
    // also true for early bail-outs (nothing to fill, color-cast guard) that
    // return filledImage == input UNCHANGED, and the caller had no way to
    // tell those apart from a real fill. `filled` is true only when pixels
    // were actually modified.
    bool    filled = false;
    std::string errorMessage;   // set for both hard errors and honest skips
    float   fillRatio = 0.0f;       // % of image the gap mask covers
    bool    cropped = false;         // true when a tiny border defect was removed by crop
    float   cropLossRatio = 0.0f;    // % of input area sacrificed by adaptive crop
    cv::Rect adaptiveCropRect;       // crop applied in process-input coordinates
    int     iterationsPerformed = 0; // actual seamless-clone ops executed
    double  processingTimeMs = 0.0;
};

struct PatchCandidate {
    cv::Rect sourceRect;       // where the patch is sampled from
    cv::Rect destRect;         // where the patch will be placed (covers gap)
    cv::Point destCenter;      // seamlessClone destination point (gap center)
    float    score = 0.0f;
};

class EdgeFillProcessor {
public:
    EdgeFillProcessor();
    ~EdgeFillProcessor();

    // Main entry point
    FillResult process(const cv::Mat& croppedImage,
                       const cv::Rect& cropRect,
                       const EdgeFillParams& params);

    // Optional context setters (call before process)
    void setAlphaMask(const cv::Mat& alphaMask);
    void setPreCropImage(const cv::Mat& preCropImage);
    void setProgressCallback(std::function<void(const std::string&)> cb) { m_progress = std::move(cb); }

    // PrintscreenV5 (spec \u00a714.2.4): cooperative cancellation.
    // Forwarded to the PatchMatchInpainter; checked between fill
    // phases. On cancellation the fill reports cancelled and no
    // partial fill is published.
    void setCancelCheck(std::function<bool()> cb) { m_cancelCheck = std::move(cb); }

    void reset();
    cv::Mat getLastFillMask() const { return m_fillMask.clone(); }

private:
    // Phase 1: Mask generation
    // FIX: cropRect is now actually used (was a dead parameter) so a
    // pre-crop-sized alpha mask is sampled at the crop location, not (0,0).
    cv::Mat generateFillMask(const cv::Mat& image, const cv::Rect& cropRect);
    cv::Mat generateFillMaskFromAlpha(const cv::Mat& alphaMask,
                                       const cv::Rect& cropRect);
    cv::Mat generateFillMaskFromContent(const cv::Mat& image);
    // Grow the gap mask into the near-black bleed ring the blender leaves
    // just inside the coverage boundary (see EdgeFillParams::bleedMarginPx).
    // ringPx < 0 uses the default unconditional ring (kBleedRingPx).
    cv::Mat growIntoBleed(const cv::Mat& image, const cv::Mat& gapMask,
                          int ringPx = -1, int marginPx = -1) const;

    // Phase 2: Structural fill (seamless cloning, staged in 8-bit).
    // Clears filled areas from remainingMask; increments clonesPerformed
    // once per successful clone.
    void performSeamlessFill(cv::Mat& image, const cv::Mat& fillMask,
                             cv::Mat& remainingMask, int& clonesPerformed);
    std::vector<PatchCandidate> findPatchCandidates(
        const cv::Mat& staging, const cv::Mat& fillMask,
        const cv::Rect& gapBBox, const cv::Size& patchSize,
        const cv::Point& destCenter);
    float scorePatchCandidate(const cv::Mat& staging, const cv::Mat& fillMask,
                              const cv::Rect& sourceRect);

    // Phase 3: Detail refinement (inpainting) — fills only pixels in mask,
    // merges back under mask so untouched pixels keep float precision.
    void performInpaintRefinement(cv::Mat& image, const cv::Mat& mask);

    // Phase 2-alt: PatchMatch structured fill — replaces seamless clone +
    // Telea with multi-scale patch-based completion. Produces coherent
    // structured fills for large gaps instead of blur.
    void performPatchMatchFill(cv::Mat& image, const cv::Mat& fillMask);
    // V21: thin between-image gaps (<= maxHeight px bbox) are filled in a
    // dedicated local-ROI PatchMatch pre-pass at full resolution; each
    // filled component is then removed from 'mask' so the main tile/pyramid
    // pass never touches it.
    void fillThinGaps(cv::Mat& image, cv::Mat& mask, int maxHeight);
    // Tiled PatchMatch over the hole's bounding box; optionally returns the
    // per-pixel NNF (CV_32SC2, image-sized) for full-resolution reconstruction.
    void patchMatchTiles(cv::Mat& image, const cv::Mat& fillMask, cv::Mat* nnfOut);

    // Phase 4: Boundary blending
    void featherBoundary(cv::Mat& image, const cv::Mat& fillMask);

    // Utilities
    cv::Mat convertToWorkingDepth(const cv::Mat& src);
    cv::Mat convertFromWorkingDepth(const cv::Mat& src, int targetType);

    // Internal state
    cv::Mat  m_workingImage;
    cv::Mat  m_fillMask;
    cv::Mat  m_alphaMask;
    cv::Mat  m_preCropImage;
    cv::Size m_imageSize;
    EdgeFillParams m_params;
    bool m_hasAlphaMask = false;
    bool m_hasPreCropImage = false;
    std::function<void(const std::string&)> m_progress;

    // PrintscreenV5 (spec §14.2.4): cooperative cancellation
    std::function<bool()> m_cancelCheck;
    bool m_cancelled = false;

    // PatchMatch inpainter (used when PATCHMATCH mode is selected)
    std::unique_ptr<PatchMatchInpainter> m_patchMatch;
};
