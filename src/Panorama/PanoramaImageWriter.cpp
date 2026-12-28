// PanoramaImageWriter.cpp — streaming WIC encoder (§17.1, §18, §22)
#include "PanoramaImageWriter.h"
#include "PanoramaSphereTag.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <wincodec.h>
#include <wrl/client.h>

namespace
{
    std::string HrText(const char* a_what, HRESULT a_hr)
    {
        char b[96];
        std::snprintf(b, sizeof b, "%s failed: 0x%08X", a_what, static_cast<unsigned>(a_hr));
        return b;
    }

    // Write one encoder option. VARIANT is zero-initialised by hand so no
    // oleaut32 call (VariantInit/VariantClear) is needed for VT_R4 / VT_UI1.
    HRESULT WriteOption(IPropertyBag2* a_bag, const wchar_t* a_name, VARTYPE a_vt, float a_f, BYTE a_b)
    {
        PROPBAG2 opt{};
        opt.pstrName = const_cast<LPOLESTR>(a_name);
        VARIANT v{};
        v.vt = a_vt;
        if (a_vt == VT_R4)
            v.fltVal = a_f;
        else
            v.bVal = a_b;
        return a_bag->Write(1, &opt, &v);
    }
}

struct PanoramaImageWriter::Impl
{
    bool comInitialised = false;
    bool open = false;
    bool committed = false;
    bool grayInput = false;
    bool to24 = false;                       // BGRA input -> 24-bit BGR output
    std::uint32_t width = 0, height = 0;
    std::uint32_t inBpp = 4, outBpp = 4;
    std::wstring finalPath, tmpPath;
    std::vector<std::uint8_t> convert;       // band conversion buffer (JPEG/BMP)
    Microsoft::WRL::ComPtr<IWICImagingFactory>    factory;
    Microsoft::WRL::ComPtr<IWICStream>            stream;
    Microsoft::WRL::ComPtr<IWICBitmapEncoder>     encoder;
    Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;

    void ReleaseCom()
    {
        frame.Reset();
        encoder.Reset();
        stream.Reset();      // closes the file handle
        factory.Reset();
    }

    ~Impl()
    {
        ReleaseCom();
        if (comInitialised)
            CoUninitialize();
    }
};

PanoramaImageWriter::PanoramaImageWriter() : m_impl(std::make_unique<Impl>()) {}

PanoramaImageWriter::~PanoramaImageWriter()
{
    if (m_impl && m_impl->open && !m_impl->committed)
        Abort();
}

bool PanoramaImageWriter::ParseContainer(const std::string& a_type, Container& a_out)
{
    std::string t;
    for (unsigned char c : a_type)
        if (!std::isspace(c) && c != '.')
            t.push_back(static_cast<char>(std::tolower(c)));
    if (t == "png") { a_out = Container::Png; return true; }
    if (t == "jpg" || t == "jpeg") { a_out = Container::Jpeg; return true; }
    if (t == "tif" || t == "tiff") { a_out = Container::Tiff; return true; }
    if (t == "bmp") { a_out = Container::Bmp; return true; }
    return false;
}

const wchar_t* PanoramaImageWriter::Extension(Container a_c)
{
    switch (a_c) {
        case Container::Jpeg: return L".jpg";
        case Container::Tiff: return L".tif";
        case Container::Bmp:  return L".bmp";
        default:              return L".png";
    }
}

bool PanoramaImageWriter::Open(const std::wstring& a_path, std::uint32_t a_width,
                               std::uint32_t a_height, Format a_format, std::string& a_err)
{
    return Open(a_path, a_width, a_height, Container::Png, a_format == Format::Gray8, 0.95f, a_err);
}

bool PanoramaImageWriter::Open(const std::wstring& a_path, std::uint32_t a_width,
                               std::uint32_t a_height, Container a_container, bool a_gray,
                               float a_jpegQuality, std::string& a_err)
{
    auto& d = *m_impl;
    if (d.open) {
        a_err = "writer already open";
        return false;
    }
    if (a_width == 0 || a_height == 0) {
        a_err = "invalid image size";
        return false;
    }
    if (a_gray && a_container != Container::Png) {
        a_err = "grayscale output is only supported for PNG";
        return false;
    }
    if (a_container == Container::Jpeg && (a_width > 65535 || a_height > 65535)) {
        a_err = "JPEG cannot exceed 65535 pixels per side";
        return false;
    }

    // COM for this (worker) thread. S_FALSE = already initialised by
    // us earlier (still needs a matching CoUninitialize).
    // RPC_E_CHANGED_MODE = the thread is already STA: usable as is.
    if (!d.comInitialised) {
        const HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(ci))
            d.comInitialised = true;
        else if (ci != RPC_E_CHANGED_MODE) {
            a_err = HrText("CoInitializeEx", ci);
            return false;
        }
    }

    d.width = a_width;
    d.height = a_height;
    d.grayInput = a_gray;
    d.inBpp = a_gray ? 1u : 4u;
    d.to24 = !a_gray && (a_container == Container::Jpeg || a_container == Container::Bmp);
    d.outBpp = a_gray ? 1u : (d.to24 ? 3u : 4u);
    d.finalPath = a_path;
    d.tmpPath = a_path + L".tmp";
    m_rowsWritten = 0;

    std::error_code ec;
    std::filesystem::remove(d.tmpPath, ec);   // stale temp from a crash

    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(d.factory.GetAddressOf()));
    if (FAILED(hr)) { a_err = HrText("CoCreateInstance(WICImagingFactory)", hr); return false; }

    hr = d.factory->CreateStream(d.stream.GetAddressOf());
    if (FAILED(hr)) { a_err = HrText("CreateStream", hr); d.ReleaseCom(); return false; }
    hr = d.stream->InitializeFromFilename(d.tmpPath.c_str(), GENERIC_WRITE);
    if (FAILED(hr)) { a_err = HrText("InitializeFromFilename", hr); d.ReleaseCom(); return false; }

    GUID containerGuid = GUID_ContainerFormatPng;
    switch (a_container) {
        case Container::Jpeg: containerGuid = GUID_ContainerFormatJpeg; break;
        case Container::Tiff: containerGuid = GUID_ContainerFormatTiff; break;
        case Container::Bmp:  containerGuid = GUID_ContainerFormatBmp;  break;
        default: break;
    }
    hr = d.factory->CreateEncoder(containerGuid, nullptr, d.encoder.GetAddressOf());
    if (FAILED(hr)) { a_err = HrText("CreateEncoder", hr); d.ReleaseCom(); return false; }
    hr = d.encoder->Initialize(d.stream.Get(), WICBitmapEncoderNoCache);
    if (FAILED(hr)) { a_err = HrText("Encoder Initialize", hr); d.ReleaseCom(); return false; }

    Microsoft::WRL::ComPtr<IPropertyBag2> props;
    hr = d.encoder->CreateNewFrame(d.frame.GetAddressOf(), props.GetAddressOf());
    if (FAILED(hr)) { a_err = HrText("CreateNewFrame", hr); d.ReleaseCom(); return false; }
    if (props) {
        // Options are best effort: an encoder that does not know one keeps its default.
        if (a_container == Container::Jpeg)
            (void)WriteOption(props.Get(), L"ImageQuality", VT_R4,
                              std::clamp(a_jpegQuality, 0.0f, 1.0f), 0);
        else if (a_container == Container::Tiff)
            (void)WriteOption(props.Get(), L"TiffCompressionMethod", VT_UI1, 0.0f,
                              static_cast<BYTE>(WICTiffCompressionZIP));
    }
    hr = d.frame->Initialize(props.Get());
    if (FAILED(hr)) { a_err = HrText("Frame Initialize", hr); d.ReleaseCom(); return false; }
    hr = d.frame->SetSize(a_width, a_height);
    if (FAILED(hr)) { a_err = HrText("SetSize", hr); d.ReleaseCom(); return false; }

    const WICPixelFormatGUID wanted = a_gray ? GUID_WICPixelFormat8bppGray
                                    : d.to24 ? GUID_WICPixelFormat24bppBGR
                                             : GUID_WICPixelFormat32bppBGRA;
    WICPixelFormatGUID fmt = wanted;
    hr = d.frame->SetPixelFormat(&fmt);
    if (FAILED(hr)) { a_err = HrText("SetPixelFormat", hr); d.ReleaseCom(); return false; }
    if (!IsEqualGUID(fmt, wanted)) {
        a_err = "encoder does not accept the requested pixel format";
        d.ReleaseCom();
        return false;
    }
    d.open = true;
    d.committed = false;
    return true;
}

bool PanoramaImageWriter::WriteRows(const std::uint8_t* a_rows, std::uint32_t a_count,
                                    std::uint32_t a_stride, std::string& a_err)
{
    auto& d = *m_impl;
    if (!d.open || d.committed) {
        a_err = "writer not open";
        return false;
    }
    if (a_count == 0)
        return true;
    if (m_rowsWritten + a_count > d.height) {
        a_err = "too many rows written";
        return false;
    }
    if (a_stride < d.width * d.inBpp) {
        a_err = "row stride too small";
        return false;
    }

    const std::uint8_t* src = a_rows;
    UINT stride = a_stride;
    if (d.to24) {
        // BGRA -> BGR for containers without alpha (JPEG, BMP).
        const std::size_t outStride = static_cast<std::size_t>(d.width) * 3;
        d.convert.resize(outStride * a_count);
        for (std::uint32_t r = 0; r < a_count; ++r) {
            const std::uint8_t* s = a_rows + static_cast<std::size_t>(r) * a_stride;
            std::uint8_t* o = d.convert.data() + outStride * r;
            for (std::uint32_t x = 0; x < d.width; ++x) {
                o[x * 3 + 0] = s[x * 4 + 0];
                o[x * 3 + 1] = s[x * 4 + 1];
                o[x * 3 + 2] = s[x * 4 + 2];
            }
        }
        src = d.convert.data();
        stride = static_cast<UINT>(outStride);
    }
    const UINT bytes = stride * a_count;   // band sizes are far below 4 GiB
    const HRESULT hr = d.frame->WritePixels(a_count, stride, bytes, const_cast<BYTE*>(src));
    if (FAILED(hr)) {
        a_err = HrText("WritePixels", hr);
        return false;
    }
    m_rowsWritten += a_count;
    return true;
}

bool PanoramaImageWriter::Commit(std::string& a_err)
{
    auto& d = *m_impl;
    if (!d.open || d.committed) {
        a_err = "writer not open";
        return false;
    }
    if (m_rowsWritten != d.height) {
        a_err = "incomplete image: " + std::to_string(m_rowsWritten) + " of " +
                std::to_string(d.height) + " rows";
        Abort();
        return false;
    }
    HRESULT hr = d.frame->Commit();
    if (FAILED(hr)) { a_err = HrText("Frame Commit", hr); Abort(); return false; }
    hr = d.encoder->Commit();
    if (FAILED(hr)) { a_err = HrText("Encoder Commit", hr); Abort(); return false; }
    d.ReleaseCom();   // flush + close the file before renaming
    std::vector<std::uint8_t>().swap(d.convert);

    // Tag the closed temp file, so the final name only ever shows a finished image.
    m_sphereTagError.clear();
    if (m_sphereTag)
        (void)PanoramaSphereTag::Insert(d.tmpPath, PanoramaSphereTag::BuildXmp(d.width, d.height),
                                        m_sphereTagError);

    std::error_code ec;
    std::filesystem::rename(d.tmpPath, d.finalPath, ec);   // replaces an existing file
    if (ec) {
        a_err = "rename to final path failed: " + ec.message();
        std::filesystem::remove(d.tmpPath, ec);
        d.open = false;
        return false;
    }
    d.committed = true;
    d.open = false;
    return true;
}

void PanoramaImageWriter::Abort()
{
    auto& d = *m_impl;
    d.ReleaseCom();
    std::vector<std::uint8_t>().swap(d.convert);
    std::error_code ec;
    if (!d.tmpPath.empty())
        std::filesystem::remove(d.tmpPath, ec);
    d.open = false;
}
