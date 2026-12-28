// PanoramaGPUStitcher.cpp — Direct3D 11 compute stitcher
// (spec §16; Phase 6, tiled output Phase 7d).
//
// Design (§16.1):
//   - sources : ONE Texture2DArray, format R8G8B8A8_UINT holding
//               the captured B,G,R,A bytes unchanged (no swizzle,
//               no staging per frame; uploaded as immutable initial
//               data). The shader reads the raw bytes and converts
//               them to linear light through the SAME 256-entry
//               table the CPU uses (StructuredBuffer<float>), so the
//               only CPU/GPU difference left is fp32 geometry and
//               blending.
//   - metadata: StructuredBuffer<FrameMeta> (basis + intrinsics).
//   - overlay : R8_UNORM Texture2D (one mask for all frames).
//   - gains   : StructuredBuffer<float> (shared CPU solve).
//   - output  : one reused tile UAV pair (R8G8B8A8_UNORM colour,
//               written in B,G,R,A order so the readback is a plain
//               row copy; R8_UNORM coverage) + reused staging pair.
//   - one thread per destination pixel, the frame loop runs inside
//     the thread: no atomics, no accumulation buffers.

#include "PanoramaGPUStitcher.h"
#include "PanoramaStitchShared.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <wrl/client.h>

namespace PanoramaGPUStitcher
{
    namespace
    {
        using Microsoft::WRL::ComPtr;
        using PanoramaShared::kD2R;

        // ========================================================
        // Embedded HLSL (compiled at runtime with D3DCompile; no
        // build-system shader step). Mirrors the CPU reference and
        // PanoramaShared::PixelToDirection line for line.
        // ========================================================
        const char kShaderHlsl[] = R"HLSL(
struct FrameMeta
{
    float4 right;   // xyz = right basis, w = fx
    float4 up;      // xyz = up basis,    w = fy
    float4 fwd;     // xyz = fwd basis,   w = cx
    float4 misc;    // x = cy, y = srcW, z = srcH, w = featherPx
};

StructuredBuffer<FrameMeta> frames  : register(t0);
Texture2DArray<uint4>       sources : register(t1); // R8G8B8A8_UINT holding B,G,R,A bytes
Texture2D<float>            overlay : register(t2); // R8_UNORM, > 0 = static overlay
StructuredBuffer<float>     gains   : register(t3);
StructuredBuffer<float>     lut     : register(t4); // sRGB byte -> linear (CPU table)

RWTexture2D<float4> outTile : register(u0);   // R8G8B8A8_UNORM, stores (B,G,R,A)
RWTexture2D<float>  covTile : register(u1);   // R8_UNORM, 1 = covered

cbuffer Params : register(b0)
{
    float4 geo;     // lonPerPx, lonMin, latPerPx, latMax      (degrees)
    float4 geo2;    // yawCenterDeg, d2r, tan(vCov/2), centerPitchDeg
    float4 geo3;    // tan(hCov/2), projection, 0, 0
    uint4  dims;    // frameCount, outW, outH, hasOverlay
    uint4  origin;  // tileX0, tileY0, tileW, tileH
};

float LinearToSrgb1(float l)
{
    l = saturate(l);
    return (l <= 0.0031308) ? l * 12.92 : 1.055 * pow(l, 1.0 / 2.4) - 0.055;
}

// raw (B,G,R,A) bytes -> linear (R,G,B) + alpha
float4 ToLinear(uint4 t)
{
    return float4(lut[t.z], lut[t.y], lut[t.x], (float)t.w / 255.0);
}

[numthreads(16, 16, 1)]
void CSStitch(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= origin.z || tid.y >= origin.w)
        return;
    const uint  x  = origin.x + tid.x;
    const uint  y  = origin.y + tid.y;
    const float px = (float)x + 0.5;
    const float py = (float)y + 0.5;

    // ---- output pixel -> world direction (per projection) ----
    float3 d;
    if (geo3.y < 0.5)            // equirectangular
    {
        const float lon = geo.y + px * geo.x;
        const float lat = (geo.w - py * geo.z) * geo2.y;
        const float yaw = (lon + geo2.x) * geo2.y;
        const float cl = cos(lat);
        d = float3(sin(yaw) * cl, cos(yaw) * cl, sin(lat));
    }
    else if (geo3.y < 1.5)       // cylindrical
    {
        const float lon  = geo.y + px * geo.x;
        const float tTop = geo2.z;
        const float t    = tTop - py / (float)dims.z * (2.0 * tTop);
        const float lat  = geo2.w * geo2.y + atan(t);
        const float yaw  = (lon + geo2.x) * geo2.y;
        const float cl = cos(lat);
        d = float3(sin(yaw) * cl, cos(yaw) * cl, sin(lat));
    }
    else                         // rectilinear (gnomonic)
    {
        const float X   = geo3.x * (2.0 * px / (float)dims.y - 1.0);
        const float Y   = geo2.z * (1.0 - 2.0 * py / (float)dims.z);
        const float cy0 = geo2.x * geo2.y;
        const float cp0 = geo2.w * geo2.y;
        const float3 f0 = float3(sin(cy0) * cos(cp0), cos(cy0) * cos(cp0), sin(cp0));
        const float3 r0 = float3(cos(cy0), -sin(cy0), 0.0);
        const float3 u0 = cross(r0, f0);
        d = normalize(f0 + X * r0 + Y * u0);
    }

    float3 csum = float3(0.0, 0.0, 0.0);
    float  wSum = 0.0;
    float  aMax = 0.0;

    // Attempt 1 runs only when no frame covered the pixel, and also accepts
    // the outermost source pixel (kEdgeTolerancePx in the CPU stitcher).
    [loop]
    for (uint attempt = 0; attempt < 2 && wSum <= 0.0; ++attempt)
    {
        const float tol = (attempt == 0) ? 0.0 : 1.01;

        [loop]
        for (uint i = 0; i < dims.x; ++i)
        {
            const FrameMeta m = frames[i];
            const float cz = dot(d, m.fwd.xyz);
            if (cz <= 1e-9)
                continue;                                   // behind camera
            float u  = m.right.w * dot(d, m.right.xyz) / cz + m.fwd.w;
            float v  = m.misc.x - m.up.w * dot(d, m.up.xyz) / cz;
            const float sw = m.misc.y;
            const float sh = m.misc.z;
            if (u < -tol || v < -tol || u > sw - 1.0 + tol || v > sh - 1.0 + tol)
                continue;                                   // outside viewport
            u = clamp(u, 0.0, sw - 1.0);                    // no-op on attempt 0
            v = clamp(v, 0.0, sh - 1.0);

            const int xi = (int)floor(u);
            const int yi = (int)floor(v);
            if (dims.w != 0 && overlay.Load(int3(xi, yi, 0)) > 0.0)
                continue;                                   // static overlay

            const int   x1 = min(xi + 1, (int)sw - 1);
            const int   y1 = min(yi + 1, (int)sh - 1);
            const float tx = u - (float)xi;
            const float ty = v - (float)yi;

            const float4 c00 = ToLinear(sources.Load(int4(xi, yi, (int)i, 0)));
            const float4 c10 = ToLinear(sources.Load(int4(x1, yi, (int)i, 0)));
            const float4 c01 = ToLinear(sources.Load(int4(xi, y1, (int)i, 0)));
            const float4 c11 = ToLinear(sources.Load(int4(x1, y1, (int)i, 0)));
            const float4 cc  = lerp(lerp(c00, c10, tx), lerp(c01, c11, tx), ty);

            const float dd  = min(min(u, (sw - 1.0) - u), min(v, (sh - 1.0) - v));
            const float fp  = m.misc.w;
            const float wgt = (dd >= fp) ? 1.0 : (dd + 1.0) / (fp + 1.0);

            csum += cc.rgb * (wgt * gains[i]);   // gains scale the numerator only (CPU form)
            wSum += wgt;
            aMax  = max(aMax, cc.a);
        }
    }

    if (wSum > 0.0)
    {
        const float3 lin = csum / wSum;
        outTile[tid.xy] = float4(LinearToSrgb1(lin.b), LinearToSrgb1(lin.g),
                                 LinearToSrgb1(lin.r), aMax);
        covTile[tid.xy] = 1.0;
    }
    else
    {
        outTile[tid.xy] = float4(0.0, 0.0, 0.0, 0.0);   // uncovered: alpha 0 (§14.2.5.5)
        covTile[tid.xy] = 0.0;
    }
}
)HLSL";

        struct FrameMetaGpu
        {
            float right[4];
            float up[4];
            float fwd[4];
            float misc[4];
        };
        static_assert(sizeof(FrameMetaGpu) == 64, "FrameMeta layout");

        struct Params
        {
            float         geo[4];
            float         geo2[4];
            float         geo3[4];
            std::uint32_t dims[4];
            std::uint32_t origin[4];
        };
        static_assert(sizeof(Params) % 16 == 0, "cbuffer must be 16-byte aligned");

        std::string Hex(HRESULT a_hr)
        {
            char b[24];
            std::snprintf(b, sizeof b, "0x%08X", static_cast<unsigned>(a_hr));
            return b;
        }

        std::string Narrow(const wchar_t* a_w)
        {
            std::string s;
            for (; a_w && *a_w; ++a_w)
                s.push_back((*a_w >= 32 && *a_w < 127) ? static_cast<char>(*a_w) : '?');
            return s;
        }

        bool MakeStructured(ID3D11Device* a_dev, const void* a_data, UINT a_stride, UINT a_count,
                            ComPtr<ID3D11Buffer>& a_buf, ComPtr<ID3D11ShaderResourceView>& a_srv,
                            HRESULT& a_hr)
        {
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = a_stride * a_count;
            bd.Usage = D3D11_USAGE_IMMUTABLE;
            bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            bd.StructureByteStride = a_stride;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = a_data;
            a_hr = a_dev->CreateBuffer(&bd, &init, a_buf.ReleaseAndGetAddressOf());
            if (FAILED(a_hr))
                return false;
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = DXGI_FORMAT_UNKNOWN;
            sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sd.Buffer.FirstElement = 0;
            sd.Buffer.NumElements = a_count;
            a_hr = a_dev->CreateShaderResourceView(a_buf.Get(), &sd, a_srv.ReleaseAndGetAddressOf());
            return SUCCEEDED(a_hr);
        }

        Result Run(const Input& a_in, const PanoramaShared::BandSink& a_sink)
        {
            Result res;
            const auto t0 = std::chrono::steady_clock::now();
            auto fail = [&](const char* a_code, const std::string& a_detail) {
                res.success = false;
                res.error = a_code;
                res.detail = a_detail;
                return res;
            };

            // ---- Domain (identical rules to the CPU) ----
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

            // ---- Shared CPU pre-stage (parity with the CPU backend) ----
            PanoramaShared::PreparedSources localPrep;
            const PanoramaShared::PreparedSources* prep = a_in.prepared;
            if (!prep) {
                if (!PanoramaShared::PrepareSources(a_in.frames, a_in.featherFraction,
                                                    a_in.gainCompensation, dom,
                                                    localPrep, res.error, a_in.isCancelled))
                    return res;
                prep = &localPrep;
            }
            res.frameGains = prep->gains;
            res.overlayMaskedPixels = prep->overlayMaskedPixels;
            res.width = W;
            res.height = H;

            const auto& views = prep->views;
            const UINT nFrames = static_cast<UINT>(views.size());
            if (!prep->uniformSize)
                return fail("GPU_UNSUPPORTED", "source frames differ in size (texture array needs one size)");
            const UINT sw = views[0].w, sh = views[0].h;
            if (sw > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || sh > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
                nFrames > D3D11_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION)
                return fail("GPU_UNSUPPORTED", "source size or frame count exceeds D3D11 limits");

            // ---- Separate device, owned by this worker thread (§16.2) ----
            ComPtr<ID3D11Device> dev;
            ComPtr<ID3D11DeviceContext> ctx;
            const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
            D3D_FEATURE_LEVEL got{};
            HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                           levels, 2, D3D11_SDK_VERSION,
                                           dev.GetAddressOf(), &got, ctx.GetAddressOf());
            if (hr == E_INVALIDARG)   // runtime without 11_1 support
                hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                       levels + 1, 1, D3D11_SDK_VERSION,
                                       dev.ReleaseAndGetAddressOf(), &got, ctx.ReleaseAndGetAddressOf());
            if (FAILED(hr) || !dev || !ctx)
                return fail("GPU_INIT_FAILED", "D3D11CreateDevice " + Hex(hr));
            {
                ComPtr<IDXGIDevice> dxgiDev;
                ComPtr<IDXGIAdapter> adapter;
                DXGI_ADAPTER_DESC ad{};
                if (SUCCEEDED(dev.As(&dxgiDev)) && SUCCEEDED(dxgiDev->GetAdapter(adapter.GetAddressOf())) &&
                    SUCCEEDED(adapter->GetDesc(&ad)))
                    res.adapterName = Narrow(ad.Description);
            }

            // ---- Compute shader ----
            ComPtr<ID3DBlob> blob, errBlob;
            hr = D3DCompile(kShaderHlsl, sizeof(kShaderHlsl) - 1, "PanoramaStitch.hlsl",
                            nullptr, nullptr, "CSStitch", "cs_5_0",
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                            blob.GetAddressOf(), errBlob.GetAddressOf());
            if (FAILED(hr)) {
                std::string log = "D3DCompile " + Hex(hr);
                if (errBlob && errBlob->GetBufferPointer())
                    log += ": " + std::string(static_cast<const char*>(errBlob->GetBufferPointer()),
                                              errBlob->GetBufferSize());
                return fail("GPU_INIT_FAILED", log);
            }
            ComPtr<ID3D11ComputeShader> cs;
            hr = dev->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(),
                                          nullptr, cs.GetAddressOf());
            if (FAILED(hr))
                return fail("GPU_INIT_FAILED", "CreateComputeShader " + Hex(hr));

            if (a_in.isCancelled && a_in.isCancelled()) { res.error = "CANCELLED"; return res; }

            // ---- Source texture array: raw BGRA bytes as R8G8B8A8_UINT ----
            ComPtr<ID3D11Texture2D> srcTex;
            ComPtr<ID3D11ShaderResourceView> srcSRV;
            {
                D3D11_TEXTURE2D_DESC td{};
                td.Width = sw;
                td.Height = sh;
                td.MipLevels = 1;
                td.ArraySize = nFrames;
                td.Format = DXGI_FORMAT_R8G8B8A8_UINT;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_IMMUTABLE;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                std::vector<D3D11_SUBRESOURCE_DATA> init(nFrames);
                for (UINT i = 0; i < nFrames; ++i) {
                    init[i].pSysMem = views[i].bgra;
                    init[i].SysMemPitch = sw * 4;
                    init[i].SysMemSlicePitch = 0;
                }
                hr = dev->CreateTexture2D(&td, init.data(), srcTex.GetAddressOf());
                if (FAILED(hr))
                    return fail("GPU_INIT_FAILED", "source texture array (" + std::to_string(nFrames) +
                                " x " + std::to_string(sw) + "x" + std::to_string(sh) + ") " + Hex(hr));
                D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
                sd.Format = td.Format;
                sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
                sd.Texture2DArray.MostDetailedMip = 0;
                sd.Texture2DArray.MipLevels = 1;
                sd.Texture2DArray.FirstArraySlice = 0;
                sd.Texture2DArray.ArraySize = nFrames;
                hr = dev->CreateShaderResourceView(srcTex.Get(), &sd, srcSRV.GetAddressOf());
                if (FAILED(hr))
                    return fail("GPU_INIT_FAILED", "source SRV " + Hex(hr));
            }

            // ---- Overlay mask (1x1 dummy when there is none) ----
            ComPtr<ID3D11Texture2D> maskTex;
            ComPtr<ID3D11ShaderResourceView> maskSRV;
            const bool hasMask = !prep->overlayMask.empty();
            {
                const std::uint8_t zero = 0;
                D3D11_TEXTURE2D_DESC md{};
                md.Width = hasMask ? prep->maskW : 1;
                md.Height = hasMask ? prep->maskH : 1;
                md.MipLevels = 1;
                md.ArraySize = 1;
                md.Format = DXGI_FORMAT_R8_UNORM;
                md.SampleDesc.Count = 1;
                md.Usage = D3D11_USAGE_IMMUTABLE;
                md.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA init{};
                init.pSysMem = hasMask ? static_cast<const void*>(prep->overlayMask.data()) : &zero;
                init.SysMemPitch = md.Width;
                hr = dev->CreateTexture2D(&md, &init, maskTex.GetAddressOf());
                if (FAILED(hr))
                    return fail("GPU_INIT_FAILED", "overlay mask texture " + Hex(hr));
                D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
                sd.Format = md.Format;
                sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                sd.Texture2D.MipLevels = 1;
                hr = dev->CreateShaderResourceView(maskTex.Get(), &sd, maskSRV.GetAddressOf());
                if (FAILED(hr))
                    return fail("GPU_INIT_FAILED", "overlay mask SRV " + Hex(hr));
            }

            // ---- Structured buffers: metadata, gains, sRGB table ----
            ComPtr<ID3D11Buffer> metaBuf, gainBuf, lutBuf;
            ComPtr<ID3D11ShaderResourceView> metaSRV, gainSRV, lutSRV;
            {
                std::vector<FrameMetaGpu> meta(nFrames);
                for (UINT i = 0; i < nFrames; ++i) {
                    const auto& v = views[i];
                    auto& m = meta[i];
                    for (int c = 0; c < 3; ++c) {
                        m.right[c] = static_cast<float>(v.right[c]);
                        m.up[c]    = static_cast<float>(v.up[c]);
                        m.fwd[c]   = static_cast<float>(v.fwd[c]);
                    }
                    m.right[3] = static_cast<float>(v.fx);
                    m.up[3]    = static_cast<float>(v.fy);
                    m.fwd[3]   = static_cast<float>(v.cx);
                    m.misc[0]  = static_cast<float>(v.cy);
                    m.misc[1]  = static_cast<float>(v.w);
                    m.misc[2]  = static_cast<float>(v.h);
                    m.misc[3]  = static_cast<float>(v.featherPx);
                }
                std::vector<float> gf(nFrames, 1.0f);
                for (UINT i = 0; i < nFrames && i < prep->gains.size(); ++i)
                    gf[i] = static_cast<float>(prep->gains[i]);
                std::vector<float> lut(256);
                const double* dl = PanoramaShared::SrgbToLinearLut();
                for (int i = 0; i < 256; ++i)
                    lut[i] = static_cast<float>(dl[i]);

                if (!MakeStructured(dev.Get(), meta.data(), static_cast<UINT>(sizeof(FrameMetaGpu)), nFrames, metaBuf, metaSRV, hr))
                    return fail("GPU_INIT_FAILED", "metadata buffer " + Hex(hr));
                if (!MakeStructured(dev.Get(), gf.data(), static_cast<UINT>(sizeof(float)), nFrames, gainBuf, gainSRV, hr))
                    return fail("GPU_INIT_FAILED", "gain buffer " + Hex(hr));
                if (!MakeStructured(dev.Get(), lut.data(), static_cast<UINT>(sizeof(float)), 256u, lutBuf, lutSRV, hr))
                    return fail("GPU_INIT_FAILED", "sRGB table buffer " + Hex(hr));
            }

            // ---- Reused tile targets + staging (§18 resource reuse) ----
            const UINT maxTileW = std::min<UINT>(std::max<UINT>(16u, a_in.tileWidth),
                                                 D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION);
            const UINT tileW = std::min<UINT>(W, maxTileW);
            const UINT tileH = std::min<UINT>(H, std::max<UINT>(1u, std::min<UINT>(a_in.bandRows,
                                                 D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)));
            ComPtr<ID3D11Texture2D> outTex, covTex, stageOut, stageCov;
            ComPtr<ID3D11UnorderedAccessView> outUAV, covUAV;
            {
                D3D11_TEXTURE2D_DESC od{};
                od.Width = tileW;
                od.Height = tileH;
                od.MipLevels = 1;
                od.ArraySize = 1;
                od.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                od.SampleDesc.Count = 1;
                od.Usage = D3D11_USAGE_DEFAULT;
                od.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
                hr = dev->CreateTexture2D(&od, nullptr, outTex.GetAddressOf());
                if (FAILED(hr)) return fail("GPU_INIT_FAILED", "output tile " + Hex(hr));
                D3D11_TEXTURE2D_DESC cd = od;
                cd.Format = DXGI_FORMAT_R8_UNORM;
                hr = dev->CreateTexture2D(&cd, nullptr, covTex.GetAddressOf());
                if (FAILED(hr)) return fail("GPU_INIT_FAILED", "coverage tile " + Hex(hr));

                D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
                ud.Format = od.Format;
                ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
                hr = dev->CreateUnorderedAccessView(outTex.Get(), &ud, outUAV.GetAddressOf());
                if (FAILED(hr)) return fail("GPU_INIT_FAILED", "output UAV " + Hex(hr));
                ud.Format = cd.Format;
                hr = dev->CreateUnorderedAccessView(covTex.Get(), &ud, covUAV.GetAddressOf());
                if (FAILED(hr)) return fail("GPU_INIT_FAILED", "coverage UAV " + Hex(hr));

                D3D11_TEXTURE2D_DESC sd = od;
                sd.Usage = D3D11_USAGE_STAGING;
                sd.BindFlags = 0;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                hr = dev->CreateTexture2D(&sd, nullptr, stageOut.GetAddressOf());
                if (FAILED(hr)) return fail("GPU_INIT_FAILED", "output staging " + Hex(hr));
                sd.Format = DXGI_FORMAT_R8_UNORM;
                hr = dev->CreateTexture2D(&sd, nullptr, stageCov.GetAddressOf());
                if (FAILED(hr)) return fail("GPU_INIT_FAILED", "coverage staging " + Hex(hr));
            }

            // ---- Constant buffer ----
            Params p{};
            p.geo[0]  = static_cast<float>(dom.hCov / W);                       // lonPerPx
            p.geo[1]  = static_cast<float>(-dom.hCov * 0.5);                    // lonMin
            p.geo[2]  = static_cast<float>(dom.vCov / H);                       // latPerPx
            p.geo[3]  = static_cast<float>(dom.centerPitchDeg + dom.vCov * 0.5);// latMax
            p.geo2[0] = static_cast<float>(dom.yawCenterDeg);
            p.geo2[1] = static_cast<float>(kD2R);
            p.geo2[2] = static_cast<float>(std::tan(dom.vCov * 0.5 * kD2R));
            p.geo2[3] = static_cast<float>(dom.centerPitchDeg);
            p.geo3[0] = static_cast<float>(std::tan(dom.hCov * 0.5 * kD2R));
            p.geo3[1] = static_cast<float>(static_cast<std::uint32_t>(dom.projection));
            p.dims[0] = nFrames;
            p.dims[1] = W;
            p.dims[2] = H;
            p.dims[3] = hasMask ? 1u : 0u;
            ComPtr<ID3D11Buffer> cb;
            {
                D3D11_BUFFER_DESC bd{};
                bd.ByteWidth = static_cast<UINT>(sizeof(Params));
                bd.Usage = D3D11_USAGE_DEFAULT;
                bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                D3D11_SUBRESOURCE_DATA init{};
                init.pSysMem = &p;
                hr = dev->CreateBuffer(&bd, &init, cb.GetAddressOf());
                if (FAILED(hr)) return fail("GPU_INIT_FAILED", "constant buffer " + Hex(hr));
            }

            // ---- Bind once ----
            ID3D11ShaderResourceView* srvs[5] = { metaSRV.Get(), srcSRV.Get(), maskSRV.Get(),
                                                  gainSRV.Get(), lutSRV.Get() };
            ID3D11UnorderedAccessView* uavs[2] = { outUAV.Get(), covUAV.Get() };
            ID3D11Buffer* cbs[1] = { cb.Get() };
            ctx->CSSetShader(cs.Get(), nullptr, 0);
            ctx->CSSetShaderResources(0, 5, srvs);
            ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
            ctx->CSSetConstantBuffers(0, 1, cbs);

            auto unbind = [&]() {
                ID3D11UnorderedAccessView* nullU[2] = { nullptr, nullptr };
                ID3D11ShaderResourceView* nullS[5] = {};
                ctx->CSSetUnorderedAccessViews(0, 2, nullU, nullptr);
                ctx->CSSetShaderResources(0, 5, nullS);
                ctx->CSSetShader(nullptr, nullptr, 0);
                ctx->ClearState();
                ctx->Flush();
            };
            auto deviceFail = [&](const char* a_what, HRESULT a_hr) {
                const HRESULT why = dev->GetDeviceRemovedReason();
                unbind();
                return fail("GPU_PROCESSING_FAILED", std::string(a_what) + " " + Hex(a_hr) +
                            (FAILED(why) ? " (device removed " + Hex(why) + ")" : std::string()));
            };

            // ---- Tiled dispatch, band by band ----
            std::vector<std::uint8_t> bandBGRA(static_cast<std::size_t>(W) * tileH * 4);
            std::vector<std::uint8_t> bandCov(static_cast<std::size_t>(W) * tileH);
            std::uint64_t uncovered = 0;

            for (UINT by0 = 0; by0 < H; by0 += tileH) {
                const UINT rows = std::min<UINT>(tileH, H - by0);
                for (UINT tx0 = 0; tx0 < W; tx0 += tileW) {
                    if (a_in.isCancelled && a_in.isCancelled()) {
                        unbind();
                        res.error = "CANCELLED";
                        return res;
                    }
                    const UINT tw = std::min<UINT>(tileW, W - tx0);
                    p.origin[0] = tx0;
                    p.origin[1] = by0;
                    p.origin[2] = tw;
                    p.origin[3] = rows;
                    ctx->UpdateSubresource(cb.Get(), 0, nullptr, &p, 0, 0);
                    ctx->Dispatch((tw + 15) / 16, (rows + 15) / 16, 1);
                    ++res.dispatches;
                    ctx->CopyResource(stageOut.Get(), outTex.Get());
                    ctx->CopyResource(stageCov.Get(), covTex.Get());

                    D3D11_MAPPED_SUBRESOURCE m{};
                    hr = ctx->Map(stageOut.Get(), 0, D3D11_MAP_READ, 0, &m);   // waits for the dispatch
                    if (FAILED(hr))
                        return deviceFail("Map(colour)", hr);
                    for (UINT r = 0; r < rows; ++r)
                        std::memcpy(bandBGRA.data() + (static_cast<std::size_t>(r) * W + tx0) * 4,
                                    static_cast<const std::uint8_t*>(m.pData) + static_cast<std::size_t>(r) * m.RowPitch,
                                    static_cast<std::size_t>(tw) * 4);
                    ctx->Unmap(stageOut.Get(), 0);

                    hr = ctx->Map(stageCov.Get(), 0, D3D11_MAP_READ, 0, &m);
                    if (FAILED(hr))
                        return deviceFail("Map(coverage)", hr);
                    for (UINT r = 0; r < rows; ++r) {
                        const std::uint8_t* s = static_cast<const std::uint8_t*>(m.pData) +
                                                static_cast<std::size_t>(r) * m.RowPitch;
                        std::uint8_t* d = bandCov.data() + static_cast<std::size_t>(r) * W + tx0;
                        for (UINT x = 0; x < tw; ++x) {
                            // R8_UNORM 1.0 -> 255; normalise to the 255/0 contract
                            d[x] = s[x] ? 255 : 0;
                            if (!s[x]) ++uncovered;
                        }
                    }
                    ctx->Unmap(stageCov.Get(), 0);
                }
                if (a_sink && !a_sink(by0, rows, bandBGRA.data(), bandCov.data())) {
                    unbind();
                    res.error = "SINK_ABORTED";
                    return res;
                }
                if (a_in.progress)
                    a_in.progress(static_cast<double>(by0 + rows) / H);
            }
            unbind();

            res.uncoveredPixels = uncovered;
            res.uncoveredPercent = 100.0 * static_cast<double>(uncovered) / (static_cast<double>(W) * H);
            res.success = true;
            res.processingTimeMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0).count();
            return res;
        }
    }

    Result Stitch(const Input& a_in, const PanoramaShared::BandSink& a_sink)
    {
        try {
            return Run(a_in, a_sink);
        } catch (const std::exception& e) {
            Result r;
            r.error = "GPU_PROCESSING_FAILED";
            r.detail = std::string("exception: ") + e.what();
            return r;
        }
    }

    Result Stitch(const Input& a_in)
    {
        std::vector<std::uint8_t> bgra, cov;
        std::uint32_t W = a_in.outputWidth;
        auto sink = [&](std::uint32_t y0, std::uint32_t rows,
                        const std::uint8_t* b, const std::uint8_t* c) -> bool {
            if (bgra.empty()) {
                const std::uint32_t H = a_in.outputHeight
                    ? a_in.outputHeight
                    : PanoramaShared::DeriveOutputHeight(a_in.projection, a_in.horizontalCoverageDeg,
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
        Result res = Stitch(a_in, sink);
        if (res.success) {
            res.outBGRA = std::move(bgra);
            res.coverage = std::move(cov);
        }
        return res;
    }
}
