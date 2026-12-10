#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "libslic3r/Format/AssimpImport.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/TexturePainting.hpp"
#include "texture_import_cgal.hpp"

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <array>
#include <string>
#include <vector>

namespace {

void check_texture_import(const std::string& fixture)
{
    const std::string filename = std::string(TEST_DATA_DIR) + "/texture_import/" + fixture;
    INFO(filename);
    const Slic3r::Model model = Slic3r::Model::read_from_file(filename);
    REQUIRE_FALSE(model.objects.empty());
    REQUIRE(model.texture_mesh);
    const Slic3r::TexturedMesh& mesh = *model.texture_mesh;

    Slic3r::TexturePaintingSettings settings;
    settings.target_colors_num = 0; // Match the dialog's initial automatic color count.
    settings.smooth_weight = 0.5;
    settings.mesh_repair_decision = Slic3r::TexturePaintingSettings::MeshRepairDecision::ImportWithoutRepair;
    Slic3r::PaintedMesh painted;
    // Follow the dialog worker's format-dependent path, including the boundary
    // smoothing that needs a consistent CGAL Kd_tree layout across libraries.
    if (!mesh.precomputed_face_colors.empty())
        REQUIRE(Slic3r::face_colors_to_painting(mesh, painted, settings));
    else
        REQUIRE(Slic3r::texture_to_painting(mesh, painted, settings));

    REQUIRE_FALSE(painted.indices.empty());
    REQUIRE(painted.face_colors.size() == painted.indices.size());
    REQUIRE(std::any_of(painted.face_colors.begin(), painted.face_colors.end(),
        [](const auto& color) { return color[0] > color[2]; }));
    REQUIRE(std::any_of(painted.face_colors.begin(), painted.face_colors.end(),
        [](const auto& color) { return color[2] > color[0]; }));

    const std::vector<std::array<float, 4>> filament_colors{
        {1.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 1.f, 1.f}};
    const auto matches = Slic3r::match_clusters_to_filaments(
        painted.cluster_colors, filament_colors, {"Red PLA", "Blue PLA"});
    REQUIRE(matches.size() == painted.cluster_colors.size());
    REQUIRE(std::any_of(matches.begin(), matches.end(),
        [](const auto& match) { return match.filament_index == 0; }));
    REQUIRE(std::any_of(matches.begin(), matches.end(),
        [](const auto& match) { return match.filament_index == 1; }));
}

} // namespace

TEST_CASE("Color-boundary smoothing shares its CGAL tree layout with the geometry backend", "[TextureImport][CGAL][Regression]")
{
    // An ABI mismatch need not crash every link of the importer. Compare the
    // layouts directly so a lucky choice of inline symbols cannot mask it.
    REQUIRE(sizeof(TextureImportTest::SearchTree) == TextureImportTest::backend_search_tree_size());
}

TEST_CASE("A JPEG textured GLB retains both colors through filament matching", "[TextureImport][Regression]")
{
    check_texture_import("two_color_jpeg.glb");
}

TEST_CASE("A PNG textured GLB retains both colors through filament matching", "[TextureImport][Regression]")
{
    check_texture_import("two_color_png.glb");
}

TEST_CASE("An OBJ preserves both MTL colors through filament matching", "[TextureImport][OBJ][Regression]")
{
    check_texture_import("two_color_sphere/test_two_color_sphere.obj");
}

TEST_CASE("An OBJ resolves its MTL and external JPEG through filament matching", "[TextureImport][OBJ][Regression]")
{
    check_texture_import("two_color_sphere/test_two_color_sphere_textured.obj");
}

TEST_CASE("A glTF model stands up: its Y-up turned to the plate's Z-up, its front toward -Y", "[TextureImport][Regression]")
{
    // A glTF file is Y-up with its front toward +Z (glTF 2.0); a figure from one (a MakerWorld full-colour model, a Meshy
    // model with its colours) lay on its back.
    Slic3r::TexturedMesh mesh;
    mesh.vertices = {{1.f, 2.f, 3.f}};
    Slic3r::gltf_to_z_up(mesh);
    CHECK(mesh.vertices[0] == std::array<float, 3>{1.f, -3.f, 2.f});

    // A small GLB written here: 10 wide (X), 30 tall (Y), 5 deep (Z), read through the importer.
    const float    pos[] = {0, 0, 0, 10, 0, 0, 0, 30, 0, 0, 0, 5};
    const uint16_t idx[] = {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    std::string    bin(reinterpret_cast<const char*>(pos), sizeof(pos));
    bin.append(reinterpret_cast<const char*>(idx), sizeof(idx));
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
                       R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":72}],)"
                       R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":24}],)"
                       R"("accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[10,30,5]},)"
                       R"({"bufferView":1,"componentType":5123,"count":12,"type":"SCALAR"}]})";
    while (json.size() % 4 != 0)
        json += ' ';
    auto u32 = [](uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    const std::string glb = std::string("glTF") + u32(2) + u32(uint32_t(12 + 8 + json.size() + 8 + bin.size())) + u32(uint32_t(json.size())) +
                            "JSON" + json + u32(uint32_t(bin.size())) + std::string("BIN\0", 4) + bin;
    const boost::filesystem::path path = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("nia-upright-%%%%%%.glb");
    {
        boost::nowide::ofstream out(path.string(), std::ios::binary);
        out.write(glb.data(), std::streamsize(glb.size()));
    }
    Slic3r::TexturedMesh read;
    std::string          error;
    const bool           ok = Slic3r::load_assimp_textured_model(path.string(), read, &error);
    boost::system::error_code ec;
    boost::filesystem::remove(path, ec);
    INFO(error);
    REQUIRE(ok);
    std::array<float, 3> lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const auto& v : read.vertices)
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], v[k]);
            hi[k] = std::max(hi[k], v[k]);
        }
    CHECK(hi[0] - lo[0] == 10.f);
    CHECK(hi[1] - lo[1] == 5.f);  // the depth, now along Y
    CHECK(hi[2] - lo[2] == 30.f); // the height, now along Z
    CHECK(lo[1] == -5.f);         // what faced +Z faces -Y, the plate's front
}

TEST_CASE("A painted file's colours go to the nearest loaded filaments, not to the same slot numbers", "[TextureImport][Regression]")
{
    // Sophia.3mf from MakerWorld (8 filaments for a Bambu H2C) against red, green, yellow, black loaded.
    const std::vector<std::string> file{"#C3B7A5FF", "#D67A2EFF", "#455576FF", "#091835FF", "#5D311FFF", "not a colour"};
    const std::vector<std::string> loaded{"#C12E1F", "#18803B", "#F4D53F", "#000000"};
    const std::map<int, int>       slots = Slic3r::nearest_filament_slots(file, loaded);
    CHECK(slots.size() == 5);              // the slot without a colour keeps its number
    CHECK(slots.count(5) == 0);
    CHECK(slots.at(3) == 3);               // near-black navy -> black
    CHECK(slots.at(1) == 0);               // orange -> red
    for (const auto& [from, to] : slots)
        CHECK((to >= 0 && to < int(loaded.size())));
    CHECK(Slic3r::nearest_filament_slots(file, {}).empty());
    CHECK(Slic3r::nearest_filament_slots(file, {"#FFFFFF"}).at(4) == 0);
}
