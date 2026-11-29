#pragma once
#include <opencv2/core.hpp>
#include <functional>

// ============================================================
// PatchMatchInpainter
//
// Structured image completion using PatchMatch (Barnes et al. 2009)
// + multi-scale pyramid (Wexler et al. 2007).
//
// Fills masked (hole) regions by copying and voting real texture
// patches from the surrounding known image area. Produces structured,
// coherent fills instead of the blur produced by interpolation-based
// inpainting (Telea/Navier-Stokes).
//
// Algorithm:
//   1. Build Gaussian pyramid of image + mask (coarse to fine)
//   2. At each level, maintain a Nearest-Neighbor Field (NNF) mapping
//      each hole pixel to its best-matching source patch in the known region
//   3. PatchMatch iterations: random init → propagation → random search
//   4. Vote: each hole pixel = weighted average of all overlapping patches
//   5. Upscale NNF to next level, repeat
//
// Reference papers:
//   Barnes et al., "PatchMatch: A Randomized Correspondence Algorithm
//     for Structural Image Editing", ACM TOG (SIGGRAPH) 2009
//   Wexler et al., "Space-Time Completion of Video", IEEE TPAMI 2007
//
// This implementation is self-contained (no external deps beyond OpenCV).
// ============================================================

class PatchMatchInpainter {
public:
    PatchMatchInpainter(int patchSize = 9,
                        int pyramidLevels = 4,
                        int iterationsPerLevel = 5);
    ~PatchMatchInpainter();

    // Main entry: fills masked regions in-place.
    // image: CV_32FC3 (or CV_8UC3, auto-converted)
    // mask:  CV_8UC1, 255 = hole to fill, 0 = known content
    // excludeMask (optional): CV_8UC1, 255 = pixel that is NOT filled by this
    //        call but must not be treated as known content either (e.g. gap
    //        pixels another pass will fill later). Excluded pixels are never
    //        used as patch sources, never contribute to patch distances, and
    //        are left untouched in 'image'.
    void inpaint(cv::Mat& image, const cv::Mat& mask,
                 const cv::Mat& excludeMask = cv::Mat());

    // Finest-level NNF from the last inpaint() call: CV_32SC2 per-pixel
    // (dy, dx) offset from each hole pixel to its source patch centre
    // (known pixels are (0,0)). Empty if the last call had nothing to fill.
    const cv::Mat& lastNNF() const { return m_lastNnf; }

    // Optional progress callback (0.0 to 1.0)
    void setProgressCallback(std::function<void(float)> cb) { m_progressCb = cb; }

    // PrintscreenV5 (spec §14.2.4): cooperative cancellation.
    // Checked between pyramid levels and between iterations.
    // On cancel, inpaint() returns immediately, wasCancelled() is
    // true, and the input image is left as-is at the last completed
    // vote — the caller must discard the working copy (no partial
    // fill is published).
    void setCancelCheck(std::function<bool()> cb) { m_cancelCheck = std::move(cb); }
    bool wasCancelled() const { return m_cancelled; }

    // Tuning (optional, uses defaults if not called)
    void setPatchSize(int sz);
    void setPyramidLevels(int lv);
    void setIterations(int iters);
    // 0 = unbounded (legacy behavior). >0: NNF sources must lie within
    // this Chebyshev radius of the target pixel, so fills copy only
    // nearby texture and cannot jump across source-image seams.
    void setSearchRadius(int px);

private:
    // One pyramid level: image, mask, NNF, confidence
    struct PyramidLevel {
        cv::Mat image;       // CV_32FC3
        cv::Mat mask;        // CV_8UC1  (255 = hole)
        cv::Mat invalid;     // CV_8UC1  (255 = hole OR excluded: not a valid source/context pixel)
        cv::Mat nnf;         // CV_32SC2 — per-pixel (dx, dy) offset to source
        cv::Mat confidence;  // CV_32F  — 0 = hole, 1 = known, interpolated during fill
        int     level;       // pyramid level index (0 = finest)
    };

    // Pyramid construction
    std::vector<PyramidLevel> buildPyramid(const cv::Mat& image,
                                           const cv::Mat& mask,
                                           const cv::Mat& exclude);

    // NNF initialization (random offsets into known region)
    void initializeNNF(PyramidLevel& level);

    // Coarsest level only: give the hole a smooth initial guess so patch
    // distances are meaningful from the first iteration.
    void seedCoarsest(PyramidLevel& level);

    // Full iteration: propagation + random search, one pass
    void iterateNNF(PyramidLevel& level, int iteration);

    // Propagation step: check up/left (even) or down/right (odd) neighbors
    void propagation(PyramidLevel& level, int y, int x, bool oddPass);

    // Random search step: probe random offsets in decreasing radius
    void randomSearch(PyramidLevel& level, int y, int x);

    // SSD patch distance between target (y,x) and source (y+dy, x+dx)
    double patchDistance(const PyramidLevel& level,
                         int y, int x, int dy, int dx);

    // Vote: aggregate all overlapping patches → fill hole pixels
    void vote(PyramidLevel& level);

    // Upscale NNF from coarse to fine level (scale offsets x2)
    void upscaleNNF(const PyramidLevel& coarse, PyramidLevel& fine);

    // Helper: is this pixel in the known region?
    bool isKnown(const cv::Mat& mask, int y, int x) const {
        return mask.at<uchar>(y, x) == 0;
    }

    // Helper: clamp coordinates to image bounds
    inline int clamp(int v, int max) const {
        return v < 0 ? 0 : (v >= max ? max - 1 : v);
    }

    // Parameters
    int m_patchSize;
    int m_halfPatch;          // patchSize / 2
    int m_pyramidLevels;
    int m_iterations;
    int m_searchRadius = 0;   // 0 = unbounded (legacy); >0 = Chebyshev bound on NNF offsets

    // Random search parameters
    static constexpr int    kSearchInitRadius = 6;   // initial random search radius (in patch sizes)
    static const double kSearchAlpha;               // decay factor per probe

    // Progress
    std::function<void(float)> m_progressCb;
    float m_progress = 0.0f;

    // PrintscreenV5 (spec §14.2.4): cancellation
    std::function<bool()> m_cancelCheck;
    bool m_cancelled = false;

    // Internal RNG (simple, portable)
    uint32_t m_rngState;
    cv::Mat  m_lastNnf;
    inline uint32_t nextRandom();
    inline double randomDouble();           // [0, 1)
    inline int    randomInt(int range);     // [0, range)
};