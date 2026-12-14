#pragma once

#include <cstddef>
#include <string>

namespace Slic3r {

// A JPEG's EXIF orientation (tag 0x0112 of IFD0): how the stored pixels must be turned to stand upright, 1 to 8 as the
// EXIF standard numbers them (1 upright, 3 turned half a turn, 6 a quarter turn clockwise, 8 a quarter turn
// counter-clockwise, 2/4/5/7 the mirrored forms). 1 when the data is not a JPEG, holds no EXIF block, or the tag is
// missing or out of range. Phones store a photo as the sensor saw it and set this tag instead of turning the pixels.
int jpeg_exif_orientation(const unsigned char *data, size_t size);

/// The same, read from the start of a file (the EXIF block is in the first 64 KB of a JPEG); 1 when it cannot be read.
int file_exif_orientation(const std::string &path);

} // namespace Slic3r
