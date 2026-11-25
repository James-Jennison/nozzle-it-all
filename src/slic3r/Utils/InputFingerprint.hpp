#pragma once

#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

class DynamicPrintConfig;
class ModelObject;

// A fingerprint of what a plate was sliced from: a canonical text of the slice-affecting settings and the plate's
// objects, and its SHA-256. Kept with each print, so a later slice of the same plate can be compared with it and the
// known differences named. It is not a promise that equal inputs give equal bytes on another engine build.
//
// Serialization "nia-input-1", one "label = value" line each, in this order:
//   "fingerprint = nia-input-1", "plate = <n>";
//   "config <key> = <value>" for every key of the full config, sorted, as Orca serializes it, except the volatile keys
//   below;
//   per object on the plate, in project order, "object <i> name", "object <i> config <key>" (sorted),
//   "object <i> layer heights", "object <i> layer range <from>-<to> <key>", "object <i> instance <j> placement" (the
//   instances on the plate), and per volume "object <i> volume <k> type|placement|mesh|config <key>|paint <kind>".
//   Placements are 4x4 matrices at 6 decimals; a mesh is the SHA-256 of its vertices and triangles as stored
//   (IEEE little-endian, as on every platform the app is built for); paint is the SHA-256 of its splitting data.
// Volatile keys, left out because they name or address things without changing the toolpath: print host and its
// credentials, the preset names and their inheritance and compatibility lists, and the version field.
namespace InputFingerprint {

constexpr const char *kVersion = "nia-input-1";

bool volatile_key(const std::string &key);

// The objects of one plate: each object with the indices of its instances on the plate.
using PlateObjects = std::vector<std::pair<const ModelObject *, std::vector<int>>>;

std::string canonical(const DynamicPrintConfig &config, const PlateObjects &objects, int plate);
std::string sha256_hex(const std::string &text);

// What differs between two canonical texts, one line each: "label: before -> after", or "label: changed" for a value
// too long to show (a digest, a G-code block), "label: added" / "label: removed".
std::vector<std::string> differences(const std::string &before, const std::string &after);

} // namespace InputFingerprint
} // namespace Slic3r
