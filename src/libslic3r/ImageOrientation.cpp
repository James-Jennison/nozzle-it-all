#include "ImageOrientation.hpp"

#include <cstdint>
#include <vector>

#include <boost/nowide/fstream.hpp>

namespace Slic3r {

int jpeg_exif_orientation(const unsigned char *data, size_t size)
{
    if (data == nullptr || size < 4 || data[0] != 0xFF || data[1] != 0xD8)
        return 1;
    size_t pos = 2;
    // Walk the markers before the image data; APP1 holding "Exif\0\0" carries the TIFF block.
    while (pos + 4 <= size) {
        if (data[pos] != 0xFF)
            return 1;
        const unsigned char marker = data[pos + 1];
        if (marker == 0xD9 || marker == 0xDA) // end of image, or start of scan: no EXIF before the pixels
            return 1;
        const size_t length = (size_t(data[pos + 2]) << 8) | data[pos + 3];
        if (length < 2 || pos + 2 + length > size)
            return 1;
        const unsigned char *seg = data + pos + 4;
        const size_t         seg_size = length - 2;
        if (marker == 0xE1 && seg_size >= 6 + 8 && seg[0] == 'E' && seg[1] == 'x' && seg[2] == 'i' && seg[3] == 'f' && seg[4] == 0 &&
            seg[5] == 0) {
            const unsigned char *tiff = seg + 6;
            const size_t         tsize = seg_size - 6;
            const bool           little = tiff[0] == 'I' && tiff[1] == 'I';
            if (!little && !(tiff[0] == 'M' && tiff[1] == 'M'))
                return 1;
            auto u16 = [&](size_t o) -> uint32_t { return little ? (tiff[o] | (tiff[o + 1] << 8)) : ((tiff[o] << 8) | tiff[o + 1]); };
            auto u32 = [&](size_t o) -> uint32_t {
                return little ? (uint32_t(tiff[o]) | (uint32_t(tiff[o + 1]) << 8) | (uint32_t(tiff[o + 2]) << 16) | (uint32_t(tiff[o + 3]) << 24)) :
                                ((uint32_t(tiff[o]) << 24) | (uint32_t(tiff[o + 1]) << 16) | (uint32_t(tiff[o + 2]) << 8) | uint32_t(tiff[o + 3]));
            };
            if (u16(2) != 42)
                return 1;
            const size_t ifd = u32(4);
            if (ifd + 2 > tsize)
                return 1;
            const size_t count = u16(ifd);
            for (size_t i = 0; i < count; ++i) {
                const size_t entry = ifd + 2 + i * 12;
                if (entry + 12 > tsize)
                    return 1;
                if (u16(entry) == 0x0112) {
                    // Type SHORT (3), one value, held in the first two bytes of the value field.
                    if (u16(entry + 2) != 3 || u32(entry + 4) != 1)
                        return 1;
                    const uint32_t value = u16(entry + 8);
                    return value >= 1 && value <= 8 ? int(value) : 1;
                }
            }
            return 1;
        }
        pos += 2 + length;
    }
    return 1;
}

int file_exif_orientation(const std::string &path)
{
    boost::nowide::ifstream in(path, std::ios::binary);
    if (!in)
        return 1;
    std::vector<unsigned char> head(64 * 1024);
    in.read(reinterpret_cast<char *>(head.data()), std::streamsize(head.size()));
    return jpeg_exif_orientation(head.data(), size_t(in.gcount()));
}

} // namespace Slic3r
