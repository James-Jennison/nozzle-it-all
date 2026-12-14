#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <vector>

#include "libslic3r/ImageOrientation.hpp"

using namespace Slic3r;

// A JPEG start with one APP1 EXIF block whose IFD0 holds the orientation tag, in either byte order.
static std::vector<unsigned char> jpeg_with_orientation(int orientation, bool little_endian)
{
    std::vector<unsigned char> tiff;
    auto put16 = [&](unsigned v) {
        if (little_endian) { tiff.push_back(v & 0xFF); tiff.push_back((v >> 8) & 0xFF); }
        else { tiff.push_back((v >> 8) & 0xFF); tiff.push_back(v & 0xFF); }
    };
    auto put32 = [&](unsigned v) {
        if (little_endian) for (int s = 0; s < 32; s += 8) tiff.push_back((v >> s) & 0xFF);
        else for (int s = 24; s >= 0; s -= 8) tiff.push_back((v >> s) & 0xFF);
    };
    tiff.push_back(little_endian ? 'I' : 'M');
    tiff.push_back(little_endian ? 'I' : 'M');
    put16(42);
    put32(8);          // IFD0 right after the header
    put16(1);          // one entry
    put16(0x0112);     // Orientation
    put16(3);          // SHORT
    put32(1);          // one value
    put16(unsigned(orientation));
    put16(0);          // rest of the value field
    put32(0);          // no next IFD
    std::vector<unsigned char> app1 = {'E', 'x', 'i', 'f', 0, 0};
    app1.insert(app1.end(), tiff.begin(), tiff.end());
    const size_t length = app1.size() + 2;
    std::vector<unsigned char> jpeg = {0xFF, 0xD8, 0xFF, 0xE1, (unsigned char) (length >> 8), (unsigned char) (length & 0xFF)};
    jpeg.insert(jpeg.end(), app1.begin(), app1.end());
    jpeg.insert(jpeg.end(), {0xFF, 0xDA, 0x00, 0x02, 0xFF, 0xD9});
    return jpeg;
}

TEST_CASE("A JPEG's EXIF orientation is read in either byte order", "[ImageOrientation]")
{
    const bool little = GENERATE(true, false);
    for (int o = 1; o <= 8; ++o) {
        const std::vector<unsigned char> jpeg = jpeg_with_orientation(o, little);
        CHECK(jpeg_exif_orientation(jpeg.data(), jpeg.size()) == o);
    }
}

TEST_CASE("Without a readable orientation a picture counts as upright", "[ImageOrientation]")
{
    // Not a JPEG, a JPEG without EXIF, a value out of range, and a block cut short.
    const std::vector<unsigned char> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    CHECK(jpeg_exif_orientation(png.data(), png.size()) == 1);
    const std::vector<unsigned char> plain = {0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x02, 0xFF, 0xD9};
    CHECK(jpeg_exif_orientation(plain.data(), plain.size()) == 1);
    const std::vector<unsigned char> odd = jpeg_with_orientation(9, true);
    CHECK(jpeg_exif_orientation(odd.data(), odd.size()) == 1);
    const std::vector<unsigned char> cut = jpeg_with_orientation(6, true);
    CHECK(jpeg_exif_orientation(cut.data(), 20) == 1);
    CHECK(jpeg_exif_orientation(nullptr, 0) == 1);
}
