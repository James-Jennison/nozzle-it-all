#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "slic3r/Utils/SetupCompare.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

TEST_CASE("The figures of a sliced file are read from what the slicer writes into it", "[SetupCompare]")
{
    // As the U1's G-code ends.
    const std::string u1 = "; HEADER_BLOCK_START\n; total layer number: 182\n; HEADER_BLOCK_END\nG1 X1\n"
                           "; filament used [mm] = 162.25, 52.76, 14108.17, 1466.28\n"
                           "; filament used [g] = 0.48, 0.17, 44.79, 4.66\n"
                           "; total filament used [g] = 50.10\n"
                           "; total filament change = 206\n"
                           "; estimated printing time (normal mode) = 1h 55m 56s\n";
    const auto e = SetupCompare::read_gcode_text(u1);
    CHECK(e.ok);
    CHECK(e.time == "1h 55m 56s");
    CHECK_THAT(e.total_g, WithinAbs(50.10, 1e-9));
    REQUIRE(e.filament_g.size() == 4);
    CHECK_THAT(e.filament_g[2], WithinAbs(44.79, 1e-9));
    CHECK(e.filament_changes == 206);
    CHECK(e.flush_g < 0.); // not written for this printer: none is made up

    // A Bambu file writes its time on one line at the top; the total is the sum when no total is written.
    const std::string bbl = "; model printing time: 7h 50m 58s; total estimated time: 7h 58m 14s\n; filament used [g] = 1.5, 2.5\n";
    const auto b = SetupCompare::read_gcode_text(bbl);
    CHECK(b.ok);
    CHECK(b.time == "7h 58m 14s");
    CHECK_THAT(b.total_g, WithinAbs(4.0, 1e-9));
    CHECK(b.filament_changes == -1);

    // Nothing to read.
    CHECK_FALSE(SetupCompare::read_gcode_text("G28\nG1 X0\n").ok);
    CHECK_FALSE(SetupCompare::read_gcode("/no/such/file.gcode").ok);
}

TEST_CASE("Each setup is sliced with its own presets, in the project's filament order", "[SetupCompare]")
{
    const auto args = SetupCompare::slicer_arguments("/t/p.3mf", "/t/out", "/t/data", "/p/machine.json", "/p/process.json", {"/p/f1.json", "/p/f2.json"});
    CHECK(args == std::vector<std::string>{"--datadir", "/t/data", "--slice", "0", "--outputdir", "/t/out", "--load-settings", "/p/machine.json;/p/process.json",
                                           "--load-filaments", "/p/f1.json;/p/f2.json", "/t/p.3mf"});
    const auto none = SetupCompare::slicer_arguments("/t/p.3mf", "/t/out", "/t/data", "/p/m.json", "/p/q.json", {});
    CHECK(none.back() == "/t/p.3mf");
    CHECK(std::find(none.begin(), none.end(), "--load-filaments") == none.end());
}

TEST_CASE("The slicer's own failure and warnings are taken as it reports them", "[SetupCompare]")
{
    const std::string json = R"({"return_code": -50, "error_string": "Some objects are outside the plate",
        "sliced_plates": [{"id": 1, "warning_message": "Floating regions"}, {"id": 2, "warning_message": ""}],
        "warnings": [{"class": "config_value_substituted", "key": "wall_loops"}]})";
    const auto o = SetupCompare::read_outcome(json, "warning: m.json: value \"x\" for wall_loops is not valid, using \"2\" instead\r\nother line\n");
    CHECK(o.result_file);
    CHECK(o.return_code == -50);
    CHECK(o.error == "Some objects are outside the plate");
    REQUIRE(o.warnings.size() == 3);
    CHECK(o.warnings[0] == "Floating regions");
    CHECK(o.warnings[1] == "config_value_substituted: wall_loops");
    CHECK(o.warnings[2] == "m.json: value \"x\" for wall_loops is not valid, using \"2\" instead");

    // No result file (Windows, macOS) and a broken one are both "not there"; printed warnings still count, once.
    const auto none = SetupCompare::read_outcome("", "warning: a\nwarning: a\n");
    CHECK_FALSE(none.result_file);
    CHECK(none.warnings == std::vector<std::string>{"a"});
    CHECK_FALSE(SetupCompare::read_outcome("{not json", "").result_file);
}
