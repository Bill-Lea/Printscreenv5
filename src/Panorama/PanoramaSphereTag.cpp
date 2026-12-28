// PanoramaSphereTag.cpp — GPano XMP for full spherical panoramas
#include "PanoramaSphereTag.h"

#include <array>
#include <cstring>
#include <fstream>
#include <system_error>
#include <vector>

namespace
{
    void PutBE32(std::string& a_out, std::uint32_t a_v)
    {
        for (int shift = 24; shift >= 0; shift -= 8)
            a_out.push_back(static_cast<char>((a_v >> shift) & 0xFFu));
    }

    // CRC-32 as PNG defines it (over chunk type + data).
    std::uint32_t Crc32(const std::string& a_data)
    {
        std::uint32_t crc = 0xFFFFFFFFu;
        for (const char ch : a_data) {
            crc ^= static_cast<unsigned char>(ch);
            for (int k = 0; k < 8; ++k)
                crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
        }
        return crc ^ 0xFFFFFFFFu;
    }

    std::string PngChunk(const std::string& a_xmp)
    {
        std::string body = "iTXt";
        body += "XML:com.adobe.xmp";
        // keyword terminator, not compressed, method 0, no language, no translated keyword
        body.append(5, '\0');
        body += a_xmp;

        std::string out;
        PutBE32(out, static_cast<std::uint32_t>(body.size() - 4));   // length excludes the type
        out += body;
        PutBE32(out, Crc32(body));
        return out;
    }

    bool JpegSegment(const std::string& a_xmp, std::string& a_out)
    {
        std::string body = "http://ns.adobe.com/xap/1.0/";
        body.push_back('\0');
        body += a_xmp;
        const std::size_t len = body.size() + 2;   // the length field counts itself
        if (len > 0xFFFF)
            return false;
        a_out = "\xFF\xE1";
        a_out.push_back(static_cast<char>((len >> 8) & 0xFF));
        a_out.push_back(static_cast<char>(len & 0xFF));
        a_out += body;
        return true;
    }

    // Offset just after SOI and the leading APP0 (JFIF) / Exif APP1 segments.
    bool JpegInsertOffset(std::ifstream& a_in, std::streamoff& a_offset)
    {
        a_offset = 2;
        for (;;) {
            std::array<unsigned char, 10> h{};
            a_in.clear();
            a_in.seekg(a_offset);
            if (!a_in.read(reinterpret_cast<char*>(h.data()), h.size()) || h[0] != 0xFF)
                return false;
            const bool jfif = h[1] == 0xE0;
            const bool exif = h[1] == 0xE1 && std::memcmp(h.data() + 4, "Exif", 4) == 0;
            if (!jfif && !exif)
                return true;
            const std::streamoff len = (h[2] << 8) | h[3];
            if (len < 2)
                return false;
            a_offset += 2 + len;
        }
    }

    bool CopyBytes(std::ifstream& a_in, std::ofstream& a_out, std::uintmax_t a_count,
                   std::vector<char>& a_buf)
    {
        while (a_count > 0) {
            const auto n = static_cast<std::streamsize>(
                a_count < a_buf.size() ? a_count : a_buf.size());
            if (!a_in.read(a_buf.data(), n) || !a_out.write(a_buf.data(), n))
                return false;
            a_count -= static_cast<std::uintmax_t>(n);
        }
        return true;
    }

    bool WriteTagged(const std::filesystem::path& a_src, const std::filesystem::path& a_dst,
                     const std::string& a_xmp, std::string& a_err)
    {
        std::error_code ec;
        const std::uintmax_t size = std::filesystem::file_size(a_src, ec);
        std::ifstream in(a_src, std::ios::binary);
        std::array<unsigned char, 16> sig{};
        if (ec || !in || !in.read(reinterpret_cast<char*>(sig.data()), sig.size())) {
            a_err = "cannot read the image";
            return false;
        }

        static constexpr unsigned char kPng[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        std::string block;
        std::streamoff offset = 0;
        if (std::memcmp(sig.data(), kPng, sizeof kPng) == 0 &&
            std::memcmp(sig.data() + 12, "IHDR", 4) == 0) {
            offset = 8 + 25;   // signature + IHDR (always the first chunk, 13 data bytes)
            block = PngChunk(a_xmp);
        } else if (sig[0] == 0xFF && sig[1] == 0xD8) {
            if (!JpegInsertOffset(in, offset) || !JpegSegment(a_xmp, block)) {
                a_err = "unexpected JPEG structure";
                return false;
            }
        } else {
            a_err = "not a JPEG or PNG file";
            return false;
        }
        if (static_cast<std::uintmax_t>(offset) >= size) {
            a_err = "image is truncated";
            return false;
        }

        std::ofstream out(a_dst, std::ios::binary | std::ios::trunc);
        std::vector<char> buf(std::size_t{ 4 } << 20);
        in.clear();
        in.seekg(0);
        const auto head = static_cast<std::uintmax_t>(offset);
        const bool copied = out && CopyBytes(in, out, head, buf) &&
                            out.write(block.data(), static_cast<std::streamsize>(block.size())) &&
                            CopyBytes(in, out, size - head, buf);
        out.close();
        if (!copied || !out) {
            a_err = "cannot write the tagged copy (disk full?)";
            return false;
        }
        return true;
    }
}

namespace PanoramaSphereTag
{
    std::string BuildXmp(std::uint32_t a_width, std::uint32_t a_height)
    {
        const std::string w = std::to_string(a_width), h = std::to_string(a_height);
        const auto prop = [](const char* a_name, const std::string& a_value) {
            return std::string("   <GPano:") + a_name + ">" + a_value + "</GPano:" + a_name + ">\n";
        };
        return "<?xpacket begin=\"\xEF\xBB\xBF\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
               "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
               " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
               "  <rdf:Description rdf:about=\"\"\n"
               "    xmlns:GPano=\"http://ns.google.com/photos/1.0/panorama/\">\n" +
               prop("UsePanoramaViewer", "True") +
               prop("ProjectionType", "equirectangular") +
               prop("StitchingSoftware", "PrintscreenV5") +
               prop("CroppedAreaImageWidthPixels", w) +
               prop("CroppedAreaImageHeightPixels", h) +
               prop("FullPanoWidthPixels", w) +
               prop("FullPanoHeightPixels", h) +
               prop("CroppedAreaLeftPixels", "0") +
               prop("CroppedAreaTopPixels", "0") +
               "  </rdf:Description>\n"
               " </rdf:RDF>\n"
               "</x:xmpmeta>\n"
               "<?xpacket end=\"r\"?>";
    }

    bool Insert(const std::filesystem::path& a_file, const std::string& a_xmp, std::string& a_err)
    {
        std::filesystem::path tagged = a_file;
        tagged += ".tag";
        std::error_code ec;
        bool ok = WriteTagged(a_file, tagged, a_xmp, a_err);
        if (ok) {
            std::filesystem::rename(tagged, a_file, ec);   // replaces the original
            if (ec) {
                a_err = "replacing the image failed: " + ec.message();
                ok = false;
            }
        }
        if (!ok)
            std::filesystem::remove(tagged, ec);
        return ok;
    }
}
