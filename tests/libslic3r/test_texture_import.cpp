#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "libslic3r/ColorDecomposeRecipe.hpp"
#include "libslic3r/Format/AssimpImport.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/TexturePainting.hpp"
#include "texture_import_cgal.hpp"

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <cmath>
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

TEST_CASE("A colour goes to a loaded filament, or to a mix of them that is clearly closer", "[TextureImport][Regression]")
{
    // Red, green, yellow, black loaded (the Christmas locomotive project); colours from Sophia.3mf (MakerWorld).
    auto slot = [](const char* hex, unsigned index) {
        Slic3r::ColorDecomposePhysicalFilament f;
        f.color_hex      = hex;
        f.type           = "PLA";
        f.filament_index = index;
        return f;
    };
    const std::vector<Slic3r::ColorDecomposePhysicalFilament> loaded{slot("#C12E1F", 1), slot("#18803B", 2), slot("#F4D53F", 3), slot("#000000", 4)};

    // A colour that is a loaded filament takes it, and is not far.
    const auto red = Slic3r::choose_loaded_filament_or_mix("#C12E1F", loaded);
    CHECK(red.decided);
    CHECK(red.filament_index == 1);
    CHECK(red.components.empty());
    CHECK_FALSE(red.is_far);

    // Orange (the coat): no loaded filament is near it; whatever is chosen prints closer to it than plain red or yellow.
    const auto orange = Slic3r::choose_loaded_filament_or_mix("#D67A2E", loaded);
    CHECK(orange.decided);
    const double made = Slic3r::color_decompose_lab_distance(orange.made_hex, "#D67A2E");
    CHECK(made <= Slic3r::color_decompose_lab_distance("#C12E1F", "#D67A2E"));
    CHECK(made <= Slic3r::color_decompose_lab_distance("#F4D53F", "#D67A2E"));
    if (!orange.components.empty()) {
        CHECK(orange.filament_index == 0);
        CHECK(orange.components.size() == orange.ratios.size());
        for (unsigned c : orange.components)
            CHECK((c >= 1 && c <= 4));
    }

    // Not a colour: nothing decided.
    CHECK_FALSE(Slic3r::choose_loaded_filament_or_mix("not a colour", loaded).decided);
    // Nothing loaded: nothing decided.
    CHECK_FALSE(Slic3r::choose_loaded_filament_or_mix("#D67A2E", {}).decided);
}

TEST_CASE("A loaded filament that already looks right is kept over a mix only a little closer", "[TextureImport][Regression]")
{
    // The Roman terrace planter's filaments; the AI asked light grey #C8CACC for its walls, which the designer printed in
    // the loaded white (10.0 from the grey). The slicer's mix of white and brown comes 6.2 from it: not twice as close.
    auto slot = [](const char* hex, unsigned index) {
        Slic3r::ColorDecomposePhysicalFilament f;
        f.color_hex      = hex;
        f.type           = "PLA";
        f.filament_index = index;
        return f;
    };
    const std::vector<Slic3r::ColorDecomposePhysicalFilament> loaded{slot("#D9E5EC", 1), slot("#D29D00", 2), slot("#161616", 3), slot("#9E6A4B", 4)};
    REQUIRE(Slic3r::color_decompose_lab_distance("#D9E5EC", "#C8CACC") < Slic3r::kColorDecomposeLooksRight);
    const auto grey = Slic3r::choose_loaded_filament_or_mix("#C8CACC", loaded);
    CHECK(grey.decided);
    CHECK(grey.filament_index == 1);
    CHECK(grey.components.empty());
    CHECK_FALSE(grey.is_far);

    // A tan no loaded filament looks right for (each is past the right-looking range) still gets whatever is closest.
    const auto tan = Slic3r::choose_loaded_filament_or_mix("#C8A27A", loaded);
    CHECK(tan.decided);
    for (const auto& f : loaded)
        CHECK(Slic3r::color_decompose_lab_distance(tan.made_hex, "#C8A27A") <= Slic3r::color_decompose_lab_distance(f.color_hex, "#C8A27A"));
}

TEST_CASE("A mix wins over a loaded filament only where it is clearly closer", "[TextureImport][Regression]")
{
    using Slic3r::loaded_filament_preferred;
    // About as close as the mix: the loaded filament, near or far.
    CHECK(loaded_filament_preferred(4.0, 1.0));
    CHECK(loaded_filament_preferred(30.0, 27.0));
    CHECK_FALSE(loaded_filament_preferred(30.1, 27.0));
    // Already looking right (up to kColorDecomposeLooksRight) and the mix not twice as close: the loaded filament.
    CHECK(loaded_filament_preferred(10.0, 6.2)); // the planter's walls
    CHECK(loaded_filament_preferred(Slic3r::kColorDecomposeLooksRight, Slic3r::kColorDecomposeLooksRight / 2.0));
    // The mix at least twice as close, or the loaded filament past the right-looking range: the mix.
    CHECK_FALSE(loaded_filament_preferred(15.0, 5.0));
    CHECK_FALSE(loaded_filament_preferred(10.0, 4.9));
    CHECK_FALSE(loaded_filament_preferred(Slic3r::kColorDecomposeLooksRight + 0.1, 10.0));
    CHECK_FALSE(loaded_filament_preferred(40.0, 14.1)); // skin from a mix where the nearest loaded filament is far
}

TEST_CASE("A mix's shares are judged as the layers print them", "[TextureImport][Regression]")
{
    using Slic3r::mixed_shares_as_printed;
    using Slic3r::snap_mixed_share;
    // Whole layers alternate without "Mixed color sublayer": a share is the nearest fraction up to tenths.
    CHECK(snap_mixed_share(0.05) == 0.);       // a 5 % share prints as none
    CHECK(snap_mixed_share(0.10) == 0.1);
    CHECK(std::abs(snap_mixed_share(0.15) - 1. / 7.) < 1e-12);
    CHECK(snap_mixed_share(0.5) == 0.5);
    const std::vector<int> printed = mixed_shares_as_printed({40, 5, 15, 40}, false);
    REQUIRE(printed.size() == 4);
    CHECK(printed[1] == 0);
    CHECK(printed[0] + printed[1] + printed[2] + printed[3] == 100);
    // With sub-layers the shares print as given.
    CHECK(mixed_shares_as_printed({40, 5, 15, 40}, true) == std::vector<int>({40, 5, 15, 40}));
}

TEST_CASE("The colour matcher reaches pale and grey colours with up to four filaments and small shares", "[TextureImport][Regression]")
{
    // The U1's CMYW (Panchroma C, M, Y and white), and colours from the Golden Girls statues' textures.
    auto slot = [](const char* hex, unsigned index) {
        Slic3r::ColorDecomposePhysicalFilament f;
        f.color_hex      = hex;
        f.type           = "PLA";
        f.filament_index = index;
        return f;
    };
    const std::vector<Slic3r::ColorDecomposePhysicalFilament> cmyw{slot("#08ABFB", 1), slot("#D93B90", 2), slot("#F9ED3D", 3), slot("#E7E7E7", 4)};
    Slic3r::ColorDecomposeRgb aqua, lilac;
    REQUIRE(Slic3r::color_decompose_hex_to_rgb("#89CFC9", aqua));
    REQUIRE(Slic3r::color_decompose_hex_to_rgb("#B8B7B8", lilac));
    // Whole layers with stripes allowed, and with sub-layers, offer four filaments; whole layers under the stripe guard offer
    // three (a four-color mix printed in whole layers showed lines on the U1).
    struct Restore { bool was = Slic3r::mix_stripes_allowed(); ~Restore() { Slic3r::set_mix_stripes_allowed(was); } } restore;
    struct Case { bool sublayer; bool stripes_allowed; };
    for (const Case c : {Case{false, true}, Case{true, false}, Case{false, false}}) {
        const bool sublayer = c.sublayer;
        Slic3r::set_mix_stripes_allowed(c.stripes_allowed);
        const bool guarded = !sublayer && !c.stripes_allowed;
        const auto a = Slic3r::recommend_from_physical_filaments(aqua, cmyw, "PLA", sublayer);
        const auto l = Slic3r::recommend_from_physical_filaments(lilac, cmyw, "PLA", sublayer);
        REQUIRE(a.valid);
        REQUIRE(l.valid);
        // The old rule (2-3 filaments, shares 20-80 %) came 14.9 from the aqua and 16.0 from the grey-lilac. With sub-layers
        // (shares from 5 %) the new one comes 3.1 and 2.9 from them; when whole layers alternate (shares from 20 %, four
        // filaments allowed) 13.2 and 8.4 (measured with mixcalc2, review/colour-matcher/RECORD.md). Under the stripe guard
        // (at most three filaments) it is about where the old rule was.
        const double a_d = Slic3r::color_decompose_lab_distance(a.matched_color_hex, "#89CFC9");
        const double l_d = Slic3r::color_decompose_lab_distance(l.matched_color_hex, "#B8B7B8");
        CHECK(a_d < (sublayer ? 4. : guarded ? 17. : 14.));
        CHECK(l_d < (sublayer ? 4. : guarded ? 17. : 9.));
        if (guarded)
            for (const auto* r : {&a, &l})
                CHECK(r->components.size() <= 3);
        // Without sub-layers no small share: shares start at 20 % (as printed they may come out a point lower after rounding).
        if (!sublayer)
            for (const auto* r : {&a, &l})
                for (const auto& c : r->components)
                    CHECK(c.ratio >= 15);
        // What is stored is what prints: the shares are already as the layers print them.
        for (const auto* r : {&a, &l}) {
            std::vector<int> ratios;
            for (const auto& c : r->components)
                ratios.push_back(c.ratio);
            CHECK(Slic3r::mixed_shares_as_printed(ratios, sublayer) == ratios);
            CHECK(r->components.size() >= 2);
            CHECK(r->components.size() <= 4);
        }
    }
}
