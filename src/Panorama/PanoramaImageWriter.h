#pragma once
// ============================================================
// PanoramaImageWriter — streaming image encoder (spec §17.1, §18, §22)
//
// Writes an image row band by row band through WIC
// (IWICBitmapFrameEncode::WritePixels may be called repeatedly
// for consecutive rows), so the panorama never has to exist as
// one buffer.
//
// Containers (§22): PNG (mandatory), JPEG (mandatory), TIFF
// (recommended), BMP (optional). Rows are always supplied as
// BGRA (or Gray8 for masks). PNG and TIFF keep the alpha channel
// (alpha 0 = uncovered, §14.2.5.5); JPEG and BMP have no alpha,
// so the writer converts each band to 24-bit BGR and the caller
// logs the coverage-loss warning.
//
// Output goes to "<path>.tmp" and is renamed over <path> only by
// Commit(), so a failed or cancelled stitch never leaves a
// truncated image behind.
//
// WIC is already linked by the plugin (windowscodecs) — no new
// dependency. COM is initialised per writer (MTA) and released in
// the destructor when this writer initialised it.
// ============================================================

#include <cstdint>
#include <memory>
#include <string>

class PanoramaImageWriter
{
public:
    // Kept for the existing call sites: BGRA32 = PNG with alpha,
    // Gray8 = 8-bit grayscale PNG (masks).
    enum class Format
    {
        BGRA32,
        Gray8
    };

    enum class Container
    {
        Png,
        Jpeg,
        Tiff,
        Bmp
    };

    PanoramaImageWriter();
    ~PanoramaImageWriter();
    PanoramaImageWriter(const PanoramaImageWriter&) = delete;
    PanoramaImageWriter& operator=(const PanoramaImageWriter&) = delete;

    // PNG convenience (BGRA32 or Gray8).
    bool Open(const std::wstring& a_path, std::uint32_t a_width, std::uint32_t a_height,
              Format a_format, std::string& a_err);

    // Any container. a_gray: rows are Gray8 instead of BGRA (PNG only).
    // a_jpegQuality: 0..1 (JPEG only).
    bool Open(const std::wstring& a_path, std::uint32_t a_width, std::uint32_t a_height,
              Container a_container, bool a_gray, float a_jpegQuality, std::string& a_err);

    // Rows must arrive top to bottom. a_stride = bytes per input row
    // (input is BGRA, or Gray8 when opened with a_gray).
    bool WriteRows(const std::uint8_t* a_rows, std::uint32_t a_count, std::uint32_t a_stride,
                   std::string& a_err);

    // Mark the image as a full 360 x 180 sphere for photo viewers (PNG and
    // JPEG only, see PanoramaSphereTag). Call before Commit. Best effort: if
    // tagging fails, Commit still succeeds and SphereTagError() says why.
    void RequestSphereTag() { m_sphereTag = true; }
    const std::string& SphereTagError() const { return m_sphereTagError; }

    // Finish the file and move it into place. Fails if not every
    // row was written.
    bool Commit(std::string& a_err);

    // Drop the partial file (also done by the destructor if not
    // committed).
    void Abort();

    std::uint32_t RowsWritten() const { return m_rowsWritten; }

    // "png" / "jpg" / "jpeg" / "tif" / "tiff" / "bmp" (case-insensitive).
    static bool ParseContainer(const std::string& a_type, Container& a_out);
    static const wchar_t* Extension(Container a_c);   // L".png" ...
    static bool CanTagSphere(Container a_c) { return a_c == Container::Png || a_c == Container::Jpeg; }
    static bool HasAlpha(Container a_c) { return a_c == Container::Png || a_c == Container::Tiff; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::uint32_t m_rowsWritten = 0;
    bool m_sphereTag = false;
    std::string m_sphereTagError;
};
