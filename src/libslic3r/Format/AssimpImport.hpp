#pragma once

#include <string>

namespace Slic3r {

struct TexturedMesh;

// Turns a mesh read from glTF (Y-up, front +Z) to the plate's axes (Z-up, front -Y). load_assimp_textured_model does
// this for .glb and .gltf files.
void gltf_to_z_up(TexturedMesh& mesh);

bool load_assimp_textured_model(const std::string& path, TexturedMesh& out, std::string* error_message = nullptr);

} // namespace Slic3r
