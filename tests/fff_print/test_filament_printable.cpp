#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <set>
#include <string>
#include <vector>

#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"

using namespace Slic3r;

TEST_CASE("A two-extruder printability value keeps its meaning on the first two extruders", "[FilamentPrintable]")
{
    // 0 prints nowhere, 1 on the first extruder only, 2 on the second only, 3 on both.
    CHECK_FALSE(filament_printable_on_extruder(0, 0));
    CHECK_FALSE(filament_printable_on_extruder(0, 1));
    CHECK(filament_printable_on_extruder(1, 0));
    CHECK_FALSE(filament_printable_on_extruder(1, 1));
    CHECK_FALSE(filament_printable_on_extruder(2, 0));
    CHECK(filament_printable_on_extruder(2, 1));
    CHECK(filament_printable_on_extruder(3, 0));
    CHECK(filament_printable_on_extruder(3, 1));
    CHECK_FALSE(filament_printable_on_extruder(3, -1));
}

TEST_CASE("On a third or later extruder a two-extruder value allows printing only where it allows both", "[FilamentPrintable]")
{
    const int extruder = GENERATE(2, 3, 9);
    CAPTURE(extruder);
    // 3, the option's default and the value of every Snapmaker U1 profile, means every extruder.
    CHECK(filament_printable_on_extruder(3, extruder));
    // A restriction written for two extruders stays one on the others.
    CHECK_FALSE(filament_printable_on_extruder(0, extruder));
    CHECK_FALSE(filament_printable_on_extruder(1, extruder));
    CHECK_FALSE(filament_printable_on_extruder(2, extruder));
}

TEST_CASE("A value with bits above the second extruder is read bit by bit", "[FilamentPrintable]")
{
    // Extruders 1, 2 and 4 of four (0b1011).
    CHECK(filament_printable_on_extruder(11, 0));
    CHECK(filament_printable_on_extruder(11, 1));
    CHECK_FALSE(filament_printable_on_extruder(11, 2));
    CHECK(filament_printable_on_extruder(11, 3));
    // Every extruder.
    for (int extruder = 0; extruder < 32; ++extruder)
        CHECK(filament_printable_on_extruder(-1, extruder));
    CHECK_FALSE(filament_printable_on_extruder(-1, 32));
}

namespace {

// A four-nozzle printer over a 200 mm square bed with one 20 mm cube, printed with filament 1, which is
// mapped by hand to `nozzle` (1 based) and has `printable` as its filament_printable value.
DynamicPrintConfig four_nozzle_config(int nozzle, int printable)
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "nozzle_diameter",           "0.4,0.4,0.4,0.4" },
        { "printer_extruder_id",       "1,2,3,4" },
        { "printer_extruder_variant",  "Direct Drive Standard,Direct Drive Standard,Direct Drive Standard,Direct Drive Standard" },
        { "extruder_offset",           "0x0,0x0,0x0,0x0" },
        { "printable_area",            "0x0,200x0,200x200,0x200" },
        { "printable_height",          100 },
        { "extruder_printable_height", "100,100,100,100" },
        { "flush_volumes_matrix",      "0,0,0,0" },
        { "skirt_loops",               0 },
        { "brim_type",                 "no_brim" },
        { "layer_change_gcode",        "G92 E0\n" },
        { "filament_map_mode",         "Manual" },
        { "filament_map",              nozzle },
        { "filament_printable",        printable },
    });
    for (const char *key : { "extruder_type", "nozzle_volume_type", "min_layer_height", "max_layer_height", "extruder_max_nozzle_count" })
        dynamic_cast<ConfigOptionVectorBase *>(config.option(key))->resize(4);
    const Vec2ds bed { Vec2d(0., 0.), Vec2d(200., 0.), Vec2d(200., 200.), Vec2d(0., 200.) };
    config.set_key_value("extruder_printable_area", new ConfigOptionPointsGroups(std::vector<Vec2ds>(4, bed)));
    return config;
}

} // namespace

TEST_CASE("A filament printable on every extruder of a two-extruder printer prints on all four of a four-nozzle one", "[FilamentPrintable][Regression]")
{
    // The Snapmaker U1's filament profiles all carry 3; a project mapping filaments to T3 or T4 by hand would not slice.
    const int nozzle = GENERATE(1, 2, 3, 4);
    CAPTURE(nozzle);
    TriangleMesh mesh = Test::cube(20);
    mesh.translate(90.f, 90.f, 0.f);
    Print print;
    Model model;
    Test::init_print(std::vector<TriangleMesh>{ std::move(mesh) }, print, model, four_nozzle_config(nozzle, 3), nullptr, false);
    const std::vector<std::set<int>> unprintable = print.get_physical_unprintable_filaments({ 0u });
    REQUIRE(unprintable.size() == 4);
    for (const std::set<int> &on_nozzle : unprintable)
        CHECK(on_nozzle.empty());
    REQUIRE_THAT(print.validate().string, Catch::Matchers::Equals(std::string()));
    GCodeProcessorResult result;
    const std::string gcode = Test::gcode(print, &result);
    CHECK_FALSE(gcode.empty());
    CHECK(result.gcode_check_result.error_code == 0);
}

TEST_CASE("A filament restricted to one extruder of two stays restricted on a four-nozzle printer", "[FilamentPrintable]")
{
    TriangleMesh mesh = Test::cube(20);
    mesh.translate(90.f, 90.f, 0.f);
    Print print;
    Model model;
    // 1: the first extruder only. Its first extruder that cannot print it is the second.
    Test::init_print(std::vector<TriangleMesh>{ std::move(mesh) }, print, model, four_nozzle_config(1, 1), nullptr, false);
    const std::vector<std::set<int>> unprintable = print.get_physical_unprintable_filaments({ 0u });
    REQUIRE(unprintable.size() == 4);
    CHECK(unprintable[0].empty());
    CHECK(unprintable[1] == std::set<int>{ 0 });
}
