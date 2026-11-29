#pragma once

// ============================================================
// EdgeFillParams
// User-configurable parameters for the EdgeFillProcessor.
// Stored in RenderParams, persisted per-session.
// ============================================================

struct EdgeFillParams {
    // Enable/Disable — user must explicitly enable
    bool enabled = false;

    // Algorithm selection
    enum FillMode {
        NONE = 0,
        SEAMLESS_ONLY = 1,   // Fastest, good for small gaps
        INPAINT_ONLY = 2,    // Slowest, good for textureless regions
        HYBRID = 3,          // Seamless clone + Telea refinement
        PATCHMATCH = 4       // Structured fill via PatchMatch + multi-scale
    };
    // Default is PATCHMATCH: edge-fill gaps always touch the image border,
    // where seamless (Poisson) cloning has no valid boundary on the open
    // sides and Telea alone only smears. PatchMatch copies real texture.
    FillMode mode = PATCHMATCH;

    // Quality / Performance trade-offs
    int   maxIterations    = 3;     // Multi-pass fill depth
    float patchSizeRatio   = 0.15f; // Patch size vs gap size (0.1–0.3)
    int   blendWidth       = 15;    // Pixels for boundary feather

    // The multi-band blender leaves a ramp of near-black pixels just INSIDE
    // the coverage boundary (its Laplacian pyramid pulls the edge toward the
    // zero background). Those pixels count as "covered" but are useless as
    // fill sources - inpainting seeded from them produces black. The gap
    // mask is grown into that ramp (only through near-black pixels) by up to
    // this many pixels before filling. 0 disables. The growth only steps
    // onto near-black pixels, so this is a safety cap, not the usual reach:
    // the ramp is ~2^multiBandLvls px wide at full resolution, and stopping
    // short of it leaves a dark band the fill then copies.
    // PrintscreenV5: forced 0 (spec §14.2.4) — the normalized feather
    // blend (Σ(c·w)/Σw) does not darken the coverage edge, so the
    // near-black bleed ring the growth targets does not exist.
    // Restore 128 only if multi-band blending is ever introduced.
    int   bleedMarginPx    = 0;

    // Telea inpainting parameters (Phase 2 refinement)
    double inpaintRadius = 3.0;

    // Advanced
    bool   preserveAspectRatio = true;  // Don't stretch patches
    float  minGapArea          = 100.0f; // Tiny-gap decision threshold (px²)

    // Tiny border defects are usually better removed than synthesized. If the
    // entire gap is below minGapArea, EdgeFill first looks for the largest
    // all-valid rectangle. It crops only when that costs no more than this
    // percentage of the current image. Otherwise the small gap is filled
    // normally -- it is never silently left black.
    // PrintscreenV5: forced false (spec §14.2.4) — cropping would
    // change the requested angular boundaries and invalidate the
    // panorama metadata. Small gaps are filled, never cropped.
    bool   adaptiveSmallGapCrop = false;
    float  maxAdaptiveCropLossPercent = 2.0f;
    bool   generateDebugMask   = false;  // Output fill visualization

    // ---- PatchMatch parameters (mode == PATCHMATCH) ----
    // Structured fill via patch-based completion. Copies real texture
    // patches from surrounding known image into the hole, producing
    // coherent structured content instead of blur.
    int    pmPatchSize         = 9;       // Odd, 5-15 typical
    int    pmPyramidLevels     = 4;       // Coarse-to-fine levels
    int    pmIterationsPerLevel = 5;      // PatchMatch iterations per level
    // V20: NNF source locality bound (Chebyshev px). 0 = unbounded legacy
    // behavior. >0 keeps source patches near the hole so fills copy local
    // texture and cannot jump across source-image seams.
    int    pmSearchRadius      = 384;
    // V21: thin between-image gaps (bbox height in px) are filled in a
    // dedicated local pre-pass before the main tile/pyramid pass. They are
    // too thin to survive the PatchMatch pyramid (sub-pixel at coarse
    // levels) and inherited the deep border band's coarse fill (fog).
    // 0 disables the pre-pass.
    int    pmThinGapMaxHeight  = 64;
};
