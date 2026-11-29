#include "PatchMatchInpainter.h"
#include <opencv2/imgproc.hpp>
#include <opencv2/photo.hpp>
#include <cmath>
#include <algorithm>

// ============================================================
// Constants
// ============================================================
const double PatchMatchInpainter::kSearchAlpha = 0.5;

// ============================================================
// Constructor / Destructor
// ============================================================
PatchMatchInpainter::PatchMatchInpainter(int patchSize, int pyramidLevels, int iterationsPerLevel)
    : m_patchSize(patchSize)
    , m_halfPatch(patchSize / 2)
    , m_pyramidLevels(pyramidLevels)
    , m_iterations(iterationsPerLevel)
    , m_rngState(0x12345678u)
{
    // Ensure patch size is odd and >= 3
    if (m_patchSize < 3) m_patchSize = 3;
    if (m_patchSize % 2 == 0) m_patchSize += 1;
    m_halfPatch = m_patchSize / 2;
}

PatchMatchInpainter::~PatchMatchInpainter() = default;

// ============================================================
// Setters
// ============================================================
void PatchMatchInpainter::setPatchSize(int sz) {
    if (sz < 3) sz = 3;
    if (sz % 2 == 0) sz += 1;
    m_patchSize = sz;
    m_halfPatch = sz / 2;
}

void PatchMatchInpainter::setPyramidLevels(int lv) {
    m_pyramidLevels = std::max(1, lv);
}

void PatchMatchInpainter::setIterations(int iters) {
    m_iterations = std::max(1, iters);
}

void PatchMatchInpainter::setSearchRadius(int px) {
    m_searchRadius = std::max(0, px);
}

// ============================================================
// RNG (xorshift32 — fast, deterministic, no dependencies)
// ============================================================
inline uint32_t PatchMatchInpainter::nextRandom() {
    m_rngState ^= m_rngState << 13;
    m_rngState ^= m_rngState >> 17;
    m_rngState ^= m_rngState << 5;
    return m_rngState;
}

inline double PatchMatchInpainter::randomDouble() {
    return static_cast<double>(nextRandom()) / 4294967296.0;
}

inline int PatchMatchInpainter::randomInt(int range) {
    if (range <= 0) return 0;
    return static_cast<int>(nextRandom() % static_cast<uint32_t>(range));
}

// ============================================================
// Main entry point
// ============================================================
void PatchMatchInpainter::inpaint(cv::Mat& image, const cv::Mat& mask,
                                  const cv::Mat& excludeMask) {
    m_lastNnf.release();
    // PrintscreenV5 (spec §14.2.4): reset cancellation state
    m_cancelled = false;
    if (image.empty() || mask.empty()) return;
    if (cv::countNonZero(mask) == 0) return;  // nothing to fill

    // Convert to CV_32FC3 for internal processing
    cv::Mat work;
    if (image.type() == CV_32FC3) {
        work = image.clone();
    } else if (image.type() == CV_8UC3) {
        image.convertTo(work, CV_32F, 1.0 / 255.0);
    } else {
        // Handle other types via 8-bit intermediate
        cv::Mat tmp;
        image.convertTo(tmp, CV_8U);
        if (tmp.channels() == 1) cv::cvtColor(tmp, tmp, cv::COLOR_GRAY2BGR);
        tmp.convertTo(work, CV_32F, 1.0 / 255.0);
    }

    // Ensure mask is CV_8UC1
    cv::Mat mask8;
    if (mask.type() == CV_8UC1) {
        mask8 = mask.clone();
    } else {
        mask.convertTo(mask8, CV_8U);
    }

    // Optional exclude mask: pixels that are neither filled nor trusted as
    // known content. Empty or mismatched -> no exclusions (legacy behaviour).
    cv::Mat exclude8;
    if (!excludeMask.empty() && excludeMask.size() == mask8.size() &&
        excludeMask.channels() == 1) {
        if (excludeMask.type() == CV_8UC1) exclude8 = excludeMask.clone();
        else                               excludeMask.convertTo(exclude8, CV_8U);
        exclude8.setTo(0, mask8);   // a hole pixel is a hole, not an exclusion
    } else {
        exclude8 = cv::Mat::zeros(mask8.size(), CV_8UC1);
    }

    // Build pyramid
    auto levels = buildPyramid(work, mask8, exclude8);
    if (levels.empty()) {
        if (image.type() != CV_32FC3) {
            work.convertTo(image, image.type());
        }
        return;
    }

    // Process from coarsest to finest
    int nLevels = static_cast<int>(levels.size());
    for (int lv = nLevels - 1; lv >= 0; --lv) {
        // PrintscreenV5 (spec §14.2.4): cooperative cancel between
        // pyramid levels; no partial fill is published.
        if (m_cancelCheck && m_cancelCheck()) { m_cancelled = true; return; }
        auto& level = levels[static_cast<size_t>(lv)];

        if (lv == nLevels - 1) {
            // Coarsest level: smooth initial guess + random NNF.
            // FIX: previously the hole started as raw (black) pixels with
            // confidence 0, and patchDistance skipped every known target
            // pixel, so NO pixel pair was ever compared at this level. All
            // distances were 1e18, the NNF stayed random, and the vote
            // filled the hole with random pixels that every finer level
            // then tried to match - the speckle in the exports.
            seedCoarsest(level);
            initializeNNF(level);
        } else {
            // Upscale NNF from coarser level
            upscaleNNF(levels[static_cast<size_t>(lv + 1)], level);
        }

        // Iterate: propagation + random search, voting after every pass so
        // the next pass matches against the current reconstruction.
        for (int it = 0; it < m_iterations; ++it) {
            // PrintscreenV5 (spec §14.2.4): cooperative cancel between
            // iterations
            if (m_cancelCheck && m_cancelCheck()) { m_cancelled = true; return; }
            iterateNNF(level, it);
            vote(level);
            m_progress = static_cast<float>(lv) / nLevels +
                        static_cast<float>(it) / (nLevels * m_iterations);
            if (m_progressCb) m_progressCb(m_progress);
        }
    }

    m_lastNnf = levels[0].nnf;

    // Copy result back
    if (image.type() == CV_32FC3) {
        levels[0].image.copyTo(image);
    } else if (image.type() == CV_8UC3) {
        levels[0].image.convertTo(image, CV_8U, 255.0);
    } else {
        cv::Mat tmp;
        levels[0].image.convertTo(tmp, CV_8U, 255.0);
        if (tmp.channels() == 3 && image.channels() == 1)
            cv::cvtColor(tmp, image, cv::COLOR_BGR2GRAY);
        else
            tmp.convertTo(image, image.type());
    }

    if (m_progressCb) m_progressCb(1.0f);
}

// ============================================================
// Pyramid construction
// ============================================================
std::vector<PatchMatchInpainter::PyramidLevel>
PatchMatchInpainter::buildPyramid(const cv::Mat& image, const cv::Mat& mask,
                                  const cv::Mat& exclude) {
    std::vector<PyramidLevel> levels;
    int minDim = std::min(image.cols, image.rows);

    // Determine actual number of levels (don't go below patch size * 4)
    int maxLevels = m_pyramidLevels;
    while (maxLevels > 1) {
        int dim = minDim >> (maxLevels - 1);
        if (dim >= m_patchSize * 4) break;
        --maxLevels;
    }
    if (maxLevels < 1) maxLevels = 1;

    cv::Mat curImage = image.clone();
    cv::Mat curMask  = mask.clone();
    cv::Mat curExcl  = exclude.clone();

    for (int lv = 0; lv < maxLevels; ++lv) {
        PyramidLevel level;
        level.image = curImage.clone();
        level.mask  = curMask.clone();
        // invalid = hole OR excluded: everything that may not serve as a
        // patch source or as matching context.
        cv::bitwise_or(curMask, curExcl, level.invalid);
        level.level = lv;

        // Confidence: 1.0 for known, 0.0 for hole
        level.confidence = cv::Mat::zeros(curImage.size(), CV_32F);
        for (int y = 0; y < curImage.rows; ++y) {
            for (int x = 0; x < curImage.cols; ++x) {
                if (curMask.at<uchar>(y, x) == 0)
                    level.confidence.at<float>(y, x) = 1.0f;
            }
        }

        // NNF initialized later
        level.nnf = cv::Mat::zeros(curImage.size(), CV_32SC2);

        levels.push_back(std::move(level));

        if (lv < maxLevels - 1) {
            cv::Mat downImg, downMask;
            cv::pyrDown(curImage, downImg);
            // For mask, use nearest-neighbor downsampling to keep binary
            cv::Mat tmpMask;
            cv::resize(curMask, tmpMask, downImg.size(), 0, 0, cv::INTER_NEAREST);
            downMask = tmpMask;
            cv::Mat downExcl;
            cv::resize(curExcl, downExcl, downImg.size(), 0, 0, cv::INTER_NEAREST);
            curImage = downImg;
            curMask  = downMask;
            curExcl  = downExcl;
        }
    }

    return levels;
}

// ============================================================
// Coarsest-level seed: Telea diffusion from the hole boundary
// (cheap at coarse resolution) gives every hole pixel a plausible
// low-frequency value so the first PatchMatch pass has real
// gradients to match against instead of a black void.
// ============================================================
void PatchMatchInpainter::seedCoarsest(PyramidLevel& level) {
    if (cv::countNonZero(level.mask) == 0) return;
    cv::Mat img8, out8;
    level.image.convertTo(img8, CV_8U, 255.0);
    try {
        // Diffuse across excluded pixels too (level.invalid), so the seed
        // comes from real content only; just the hole pixels are kept.
        cv::inpaint(img8, level.invalid, out8, 5.0, cv::INPAINT_TELEA);
    } catch (const cv::Exception&) {
        return;   // keep the raw pixels; the fill still runs, just worse
    }
    cv::Mat outF;
    out8.convertTo(outF, CV_32F, 1.0 / 255.0);
    outF.copyTo(level.image, level.mask);
    level.confidence.setTo(0.5f, level.mask);
}

// ============================================================
// NNF initialization
// Each hole pixel gets a random offset to a known pixel
// ============================================================
void PatchMatchInpainter::initializeNNF(PyramidLevel& level) {
    int H = level.image.rows;
    int W = level.image.cols;

    // Collect known pixel positions for random sampling
    // (For efficiency we just randomly probe and check — avoids building
    // a large list for images with mostly known content)
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (level.mask.at<uchar>(y, x) == 0) {
                // Known pixel: offset (0,0) — points to itself
                level.nnf.at<cv::Vec2i>(y, x) = cv::Vec2i(0, 0);
            } else {
                // Hole pixel: random offset to a known pixel.
                // V20: honour the search-radius bound (Chebyshev) so the
                // initial NNF cannot jump across source-image seams.
                int dy, dx;
                int attempts = 0;
                do {
                    if (m_searchRadius > 0) {
                        dy = static_cast<int>(randomDouble() * (2 * m_searchRadius + 1)) - m_searchRadius;
                        dx = static_cast<int>(randomDouble() * (2 * m_searchRadius + 1)) - m_searchRadius;
                    } else {
                        dy = randomInt(H) - y;
                        dx = randomInt(W) - x;
                    }
                    int sy = clamp(y + dy, H);
                    int sx = clamp(x + dx, W);
                    if (level.invalid.at<uchar>(sy, sx) == 0) break;
                    ++attempts;
                } while (attempts < 20);

                level.nnf.at<cv::Vec2i>(y, x) = cv::Vec2i(dy, dx);
            }
        }
    }
}

// ============================================================
// One iteration: propagation + random search
// Even iterations: scan top-left to bottom-right, propagate up/left
// Odd iterations: scan bottom-right to top-left, propagate down/right
// ============================================================
void PatchMatchInpainter::iterateNNF(PyramidLevel& level, int iteration) {
    int H = level.image.rows;
    int W = level.image.cols;
    bool odd = (iteration % 2 == 1);

    if (!odd) {
        // Forward scan: top-left to bottom-right
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (level.mask.at<uchar>(y, x) == 0) continue; // known pixel, skip
                propagation(level, y, x, false);
                randomSearch(level, y, x);
            }
        }
    } else {
        // Backward scan: bottom-right to top-left
        for (int y = H - 1; y >= 0; --y) {
            for (int x = W - 1; x >= 0; --x) {
                if (level.mask.at<uchar>(y, x) == 0) continue;
                propagation(level, y, x, true);
                randomSearch(level, y, x);
            }
        }
    }
}

// ============================================================
// Propagation
// Check neighbor's offset — if it gives a better match, adopt it
// ============================================================
void PatchMatchInpainter::propagation(PyramidLevel& level, int y, int x, bool odd) {
    int H = level.image.rows;
    int W = level.image.cols;
    auto& nnf = level.nnf.at<cv::Vec2i>(y, x);
    double bestDist = patchDistance(level, y, x, nnf[0], nnf[1]);

    if (!odd) {
        // Forward: check up and left neighbors
        if (y > 0 && level.mask.at<uchar>(y - 1, x) != 0) {
            auto& upNnf = level.nnf.at<cv::Vec2i>(y - 1, x);
            int dy = upNnf[0];
            int dx = upNnf[1];
            int sy = clamp(y + dy, H);
            int sx = clamp(x + dx, W);
            if (level.invalid.at<uchar>(sy, sx) == 0) {
                double d = patchDistance(level, y, x, dy, dx);
                if (d < bestDist) { bestDist = d; nnf = cv::Vec2i(dy, dx); }
            }
        }
        if (x > 0 && level.mask.at<uchar>(y, x - 1) != 0) {
            auto& leftNnf = level.nnf.at<cv::Vec2i>(y, x - 1);
            int dy = leftNnf[0];
            int dx = leftNnf[1];
            int sy = clamp(y + dy, H);
            int sx = clamp(x + dx, W);
            if (level.invalid.at<uchar>(sy, sx) == 0) {
                double d = patchDistance(level, y, x, dy, dx);
                if (d < bestDist) { bestDist = d; nnf = cv::Vec2i(dy, dx); }
            }
        }
    } else {
        // Backward: check down and right neighbors
        if (y < H - 1 && level.mask.at<uchar>(y + 1, x) != 0) {
            auto& downNnf = level.nnf.at<cv::Vec2i>(y + 1, x);
            int dy = downNnf[0];
            int dx = downNnf[1];
            int sy = clamp(y + dy, H);
            int sx = clamp(x + dx, W);
            if (level.invalid.at<uchar>(sy, sx) == 0) {
                double d = patchDistance(level, y, x, dy, dx);
                if (d < bestDist) { bestDist = d; nnf = cv::Vec2i(dy, dx); }
            }
        }
        if (x < W - 1 && level.mask.at<uchar>(y, x + 1) != 0) {
            auto& rightNnf = level.nnf.at<cv::Vec2i>(y, x + 1);
            int dy = rightNnf[0];
            int dx = rightNnf[1];
            int sy = clamp(y + dy, H);
            int sx = clamp(x + dx, W);
            if (level.invalid.at<uchar>(sy, sx) == 0) {
                double d = patchDistance(level, y, x, dy, dx);
                if (d < bestDist) { bestDist = d; nnf = cv::Vec2i(dy, dx); }
            }
        }
    }
}

// ============================================================
// Random search
// Probe random offsets in decreasing radius around current best
// ============================================================
void PatchMatchInpainter::randomSearch(PyramidLevel& level, int y, int x) {
    int H = level.image.rows;
    int W = level.image.cols;
    auto& nnf = level.nnf.at<cv::Vec2i>(y, x);
    double bestDist = patchDistance(level, y, x, nnf[0], nnf[1]);

    // Initial search radius scales with image size
    // V20: bound by the configured search radius (Chebyshev) so sources
    // stay near the target and cannot cross source-image seams.
    int maxRadius = (m_searchRadius > 0)
                        ? std::min(m_searchRadius, std::max(W, H))
                        : std::max(W, H);
    int radius = maxRadius;

    while (radius > 1) {
        // Random offset within current radius
        int dy = static_cast<int>((randomDouble() - 0.5) * 2.0 * radius);
        int dx = static_cast<int>((randomDouble() - 0.5) * 2.0 * radius);

        // Hard bound (covers the radius-1 tail of the decay loop)
        if (m_searchRadius > 0) {
            dy = std::max(-m_searchRadius, std::min(m_searchRadius, dy));
            dx = std::max(-m_searchRadius, std::min(m_searchRadius, dx));
        }

        int sy = clamp(y + dy, H);
        int sx = clamp(x + dx, W);

        // Source must be in known (and not excluded) region
        if (level.invalid.at<uchar>(sy, sx) != 0) {
            radius = static_cast<int>(radius * kSearchAlpha);
            continue;
        }

        double d = patchDistance(level, y, x, sy - y, sx - x);
        if (d < bestDist) {
            bestDist = d;
            nnf = cv::Vec2i(sy - y, sx - x);
        }

        radius = static_cast<int>(radius * kSearchAlpha);
    }
}

// ============================================================
// Patch distance: weighted SSD between the patch around target (y,x)
// and the patch around source (y+dy, x+dx).
//
// FIX (two bugs that together produced noise instead of structure):
//  1. `xmax = std::min(W - 1, xmin)` clamped the window to a single
//     column, so patches were compared as (patchSize x 1) strips.
//  2. Known target pixels were skipped ("we only fill holes") - but the
//     known pixels around a hole are precisely the context a source
//     patch must agree with. Only already-filled hole pixels were
//     compared, and those were random until voted.
// Now every target pixel with a known source counterpart contributes:
// known targets at full weight, filled hole pixels at their confidence.
// ============================================================
double PatchMatchInpainter::patchDistance(const PyramidLevel& level,
                                           int y, int x, int dy, int dx) {
    const int H = level.image.rows;
    const int W = level.image.cols;
    const int sy = y + dy;
    const int sx = x + dx;
    if (sy < 0 || sy >= H || sx < 0 || sx >= W) return 1e18;
    if (level.invalid.at<uchar>(sy, sx) != 0) return 1e18;   // source centre must be known

    double total = 0.0, wsum = 0.0;
    for (int oy = -m_halfPatch; oy <= m_halfPatch; ++oy) {
        const int py = y + oy, ps = sy + oy;
        if (py < 0 || py >= H || ps < 0 || ps >= H) continue;
        const cv::Vec3f* trow = level.image.ptr<cv::Vec3f>(py);
        const cv::Vec3f* srow = level.image.ptr<cv::Vec3f>(ps);
        const uchar* tm = level.mask.ptr<uchar>(py);
        const uchar* ti = level.invalid.ptr<uchar>(py);
        const uchar* sm = level.invalid.ptr<uchar>(ps);
        const float* tc = level.confidence.ptr<float>(py);
        for (int ox = -m_halfPatch; ox <= m_halfPatch; ++ox) {
            const int px = x + ox, qs = sx + ox;
            if (px < 0 || px >= W || qs < 0 || qs >= W) continue;
            if (sm[qs] != 0) continue;                       // source pixel must be known
            // known target = 1, filled hole = its confidence, excluded = 0
            const float w = (tm[px] != 0) ? tc[px] : (ti[px] != 0 ? 0.0f : 1.0f);
            if (w <= 0.0f) continue;
            const cv::Vec3f d = trow[px] - srow[qs];
            total += w * (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            wsum  += w;
        }
    }
    if (wsum <= 0.0) return 1e18;
    return total / wsum;
}

// ============================================================
// Vote (Wexler et al.): every hole pixel is the weighted mean of the
// pixels that all overlapping source patches place on it. For a hole
// pixel p and a neighbouring hole pixel q whose NNF points at source
// s(q), the patch copied to q puts image[s(q) + (p - q)] on p.
// Weight = 1 / (patch distance of q + eps), so well-matched patches
// dominate. The previous vote copied only each pixel's own NNF centre
// pixel, i.e. a per-pixel nearest neighbour with no patch coherence.
// ============================================================
void PatchMatchInpainter::vote(PyramidLevel& level) {
    const int H = level.image.rows;
    const int W = level.image.cols;

    // Per-hole-pixel patch weights (one distance evaluation each).
    cv::Mat wmap = cv::Mat::zeros(level.image.size(), CV_32F);
    for (int y = 0; y < H; ++y) {
        const uchar* m = level.mask.ptr<uchar>(y);
        float* wr = wmap.ptr<float>(y);
        for (int x = 0; x < W; ++x) {
            if (m[x] == 0) continue;
            const cv::Vec2i& n = level.nnf.at<cv::Vec2i>(y, x);
            double d = patchDistance(level, y, x, n[0], n[1]);
            wr[x] = (d >= 1e17) ? 0.0f : static_cast<float>(1.0 / (d + 1e-3));
        }
    }

    cv::Mat result = level.image.clone();
    for (int y = 0; y < H; ++y) {
        const uchar* m = level.mask.ptr<uchar>(y);
        for (int x = 0; x < W; ++x) {
            if (m[x] == 0) continue;
            cv::Vec3f acc(0.f, 0.f, 0.f);
            float wsum = 0.f;
            for (int oy = -m_halfPatch; oy <= m_halfPatch; ++oy) {
                const int qy = y + oy;
                if (qy < 0 || qy >= H) continue;
                const uchar* qm = level.mask.ptr<uchar>(qy);
                const float* qw = wmap.ptr<float>(qy);
                const cv::Vec2i* qn = level.nnf.ptr<cv::Vec2i>(qy);
                for (int ox = -m_halfPatch; ox <= m_halfPatch; ++ox) {
                    const int qx = x + ox;
                    if (qx < 0 || qx >= W) continue;
                    if (qm[qx] == 0) continue;            // only hole-centred patches vote
                    const float w = qw[qx];
                    if (w <= 0.f) continue;
                    // pixel of q's source patch that lands on p
                    const int py = qy + qn[qx][0] - oy;
                    const int px = qx + qn[qx][1] - ox;
                    if (py < 0 || py >= H || px < 0 || px >= W) continue;
                    if (level.invalid.at<uchar>(py, px) != 0) continue;
                    acc  += level.image.at<cv::Vec3f>(py, px) * w;
                    wsum += w;
                }
            }
            if (wsum > 0.f) {
                result.at<cv::Vec3f>(y, x) = acc / wsum;
                // Filled pixels stay at half weight in patchDistance so the
                // known context around the hole keeps steering the match.
                level.confidence.at<float>(y, x) = 0.5f;
            }
        }
    }
    level.image = result;
}

// ============================================================
// Upscale NNF from coarse to fine level
// Offsets scale by 2x; interpolate NNF using nearest-neighbor
// ============================================================
void PatchMatchInpainter::upscaleNNF(const PyramidLevel& coarse, PyramidLevel& fine) {
    int H = fine.image.rows;
    int W = fine.image.cols;
    int cH = coarse.image.rows;
    int cW = coarse.image.cols;

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            // Map to coarse coordinates (nearest-neighbor)
            int cy = std::min(cH - 1, y / 2);
            int cx = std::min(cW - 1, x / 2);

            if (fine.mask.at<uchar>(y, x) == 0) {
                // Known pixel in fine level — offset (0,0)
                fine.nnf.at<cv::Vec2i>(y, x) = cv::Vec2i(0, 0);
                continue;
            }

            // Scale offset by 2 (coarse to fine)
            const auto& cn = coarse.nnf.at<cv::Vec2i>(cy, cx);
            int dy = cn[0] * 2;
            int dx = cn[1] * 2;

            // Clamp source to known region
            int sy = clamp(y + dy, H);
            int sx = clamp(x + dx, W);

            if (fine.invalid.at<uchar>(sy, sx) != 0) {
                // Source is a hole — find nearest known pixel
                // Simple spiral search
                bool found = false;
                for (int r = 1; r < std::max(H, W) && !found; ++r) {
                    for (int oy = -r; oy <= r && !found; ++oy) {
                        for (int ox = -r; ox <= r && !found; ++ox) {
                            if (std::abs(oy) != r && std::abs(ox) != r) continue;
                            int ny = clamp(y + oy, H);
                            int nx = clamp(x + ox, W);
                            if (fine.invalid.at<uchar>(ny, nx) == 0) {
                                dy = ny - y;
                                dx = nx - x;
                                found = true;
                            }
                        }
                    }
                }
                if (!found) { dy = 0; dx = 0; }
            }

            fine.nnf.at<cv::Vec2i>(y, x) = cv::Vec2i(dy, dx);
        }
    }

    // Also upscale the filled image content from coarse level
    // This gives the fine level a head start (filled pixels are visible
    // during patch matching, producing better NNF at fine scale)
    cv::Mat upscaledImage;
    cv::resize(coarse.image, upscaledImage, fine.image.size(), 0, 0, cv::INTER_LINEAR);

    // Only copy filled (hole) pixels from the upscaled coarse image
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (fine.mask.at<uchar>(y, x) != 0) {
                fine.image.at<cv::Vec3f>(y, x) = upscaledImage.at<cv::Vec3f>(y, x);
                fine.confidence.at<float>(y, x) = 0.5f; // partially confident
            }
        }
    }
}