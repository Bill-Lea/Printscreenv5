#pragma once
// ============================================================
// PanoramaSphereTag — marks an image as a 360 photo.
//
// Embeds an XMP packet with Google's GPano ("Photo Sphere")
// properties so that viewers and web sites open the panorama as
// a sphere instead of a flat picture.
//
//   JPEG: APP1 segment, after the leading JFIF/Exif segments.
//   PNG:  uncompressed iTXt chunk "XML:com.adobe.xmp", after IHDR.
//
// Works on a finished file and copies the compressed pixels
// unchanged. Standard library only (testable outside the game).
// ============================================================

#include <cstdint>
#include <filesystem>
#include <string>

namespace PanoramaSphereTag
{
    // XMP packet for a full 360 x 180 equirectangular image.
    std::string BuildXmp(std::uint32_t a_width, std::uint32_t a_height);

    // Insert the packet into a JPEG or PNG (detected from its signature).
    // The file is rewritten through "<path>.tag" and replaced only when the
    // copy is complete: on failure the original is left as it was.
    bool Insert(const std::filesystem::path& a_file, const std::string& a_xmp, std::string& a_err);
}
