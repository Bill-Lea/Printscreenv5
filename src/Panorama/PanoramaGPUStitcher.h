#pragma once
// ============================================================
// PanoramaGPUStitcher — Direct3D 11 compute backend
// (spec §16; Phase 6, tiled in Phase 7d)
//
// Mirrors the CPU reference (PanoramaCPUStitcher) — same
// projection math, bilinear sampling in linear light, border
// feather, gains and static-overlay mask (both solved ONCE on
// the CPU by PanoramaShared::PrepareSources for parity), coverage
// mask, uncovered = alpha 0. fp32 vs double: documented ±1 LSB
// (equirect/rectilinear) and a few LSB at extreme cylindrical
// rows (fp32 atan) — see Panorama_GPU_Report.md.
//
// §16.2 device ownership: a SEPARATE D3D11 device created, used
// and released entirely on the caller's worker thread. Skyrim's
// device and immediate context are never touched.
//
// §16.1 / §17.1 tiling: the output is never one texture. Each
// dispatch renders one tile (<= tileWidth x bandRows, default
// 4096 x 256) into a reused UAV pair, which is copied to reused
// staging textures and read back into the current band. So:
//   - 32768-px outputs work (D3D11 texture limit is 16384),
//   - no single dispatch is long enough to trigger a TDR,
//   - cancellation is checked between tiles.
// Finished bands go to the same BandSink contract as the CPU.
//
// §16.3 fallback: any init/processing failure returns
// success=false with GPU_INIT_FAILED / GPU_PROCESSING_FAILED /
// GPU_UNSUPPORTED (detail in Result::detail). The service falls
// back to the CPU and logs it. CANCELLED is never a fallback.
//
// Engine-free: no RE:: includes.
// ============================================================

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "PanoramaStitchShared.h"

namespace PanoramaGPUStitcher
{
    using SourceFrame = PanoramaShared::SourceFrame;

    struct Input
    {
        std::vector<SourceFrame> frames;

        double horizontalCoverageDeg = 180.0;
        double verticalCoverageDeg   = 60.0;
        double yawCenterDeg   = 0.0;
        double centerPitchDeg = 0.0;

        std::uint32_t outputWidth  = 8192;
        std::uint32_t outputHeight = 0;   // 0 = derived (§17)

        double featherFraction = 0.25;

        PanoramaShared::Projection projection =
            PanoramaShared::Projection::Equirectangular;

        bool gainCompensation = true;

        std::uint32_t bandRows  = 256;    // tile height == band height
        std::uint32_t tileWidth = 4096;   // <= 16384

        // Optional pre-computed sources (shared with a CPU fallback).
        const PanoramaShared::PreparedSources* prepared = nullptr;

        std::function<bool()> isCancelled;
        PanoramaShared::ProgressFn progress;
    };

    struct Result
    {
        bool            success = false;
        std::string     error;
        std::string     detail;            // HRESULT / shader log for the report

        // Filled only by Stitch(in) (whole-image mode).
        std::vector<std::uint8_t> outBGRA;   // W*H*4
        std::vector<std::uint8_t> coverage;  // W*H

        std::uint64_t   uncoveredPixels  = 0;
        double          uncoveredPercent = 0.0;

        std::uint32_t   width = 0, height = 0;
        double          processingTimeMs = 0.0;

        std::vector<double> frameGains;
        std::uint64_t   overlayMaskedPixels = 0;
        std::uint32_t   dispatches = 0;
        std::string     adapterName;         // for the report
    };

    // Whole-image stitch (assembles all bands).
    Result Stitch(const Input& a_in);

    // Streaming stitch (bands to a_sink, in order).
    Result Stitch(const Input& a_in, const PanoramaShared::BandSink& a_sink);
}
