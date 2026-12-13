#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "libslic3r/PrintConfig.hpp"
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

TEST_CASE("A time as the slicer writes it is read in seconds", "[SetupCompare]")
{
    CHECK_THAT(SetupCompare::seconds_of("1h 55m 56s"), WithinAbs(6956., 1e-9));
    CHECK_THAT(SetupCompare::seconds_of("1d 2h"), WithinAbs(93600., 1e-9));
    CHECK_THAT(SetupCompare::seconds_of("12s"), WithinAbs(12., 1e-9));
    CHECK(SetupCompare::seconds_of("") < 0.);
    CHECK(SetupCompare::seconds_of("about an hour") < 0.);
    CHECK(SetupCompare::seconds_of("1h x") < 0.);
    CHECK(SetupCompare::seconds_of(std::string(400, '9') + "s") < 0.); // no number too long to hold
}

TEST_CASE("A print's cost counts filament, electricity and the printer's time cost", "[SetupCompare]")
{
    SetupCompare::Estimate e;
    e.ok         = true;
    e.time       = "2h";
    e.filament_g = {100., 50.};
    e.total_g    = 150.;
    // 100 g at 20 a kg, 50 g at 30 a kg (the last price repeated for a third filament would apply too).
    const auto c = SetupCompare::cost_of(e, {20., 30.}, 150., 0.30, 1.5);
    CHECK_THAT(c.filament, WithinAbs(2.0 + 1.5, 1e-9));
    CHECK_THAT(c.electricity, WithinAbs(0.150 * 2. * 0.30, 1e-9)); // 150 W for 2 h at 0.30 a kWh
    CHECK_THAT(c.machine, WithinAbs(3.0, 1e-9));                     // 2 h at 1.5 an hour
    CHECK_THAT(c.total(), WithinAbs(3.5 + 0.09 + 3.0, 1e-9));

    // No power or price: electricity is not counted; one price for every filament.
    const auto d = SetupCompare::cost_of(e, {20.}, 0., 0.30, 0.);
    CHECK_THAT(d.electricity, WithinAbs(0., 1e-12));
    CHECK_THAT(d.filament, WithinAbs(3.0, 1e-9));
    CHECK_THAT(d.machine, WithinAbs(0., 1e-12));

    // Only a total weight: priced at the first filament's price.
    SetupCompare::Estimate t;
    t.time    = "1h";
    t.total_g = 200.;
    CHECK_THAT(SetupCompare::cost_of(t, {25.}, 0., 0., 0.).filament, WithinAbs(5.0, 1e-9));
}

TEST_CASE("Two process settings are compared by the settings that differ", "[SetupCompare]")
{
    DynamicPrintConfig a = DynamicPrintConfig::full_print_config();
    DynamicPrintConfig b = a;
    a.set_deserialize_strict({{"layer_height", "0.2"}, {"wall_loops", "2"}, {"print_settings_id", "A"}, {"inherits", "x"}});
    b.set_deserialize_strict({{"layer_height", "0.28"}, {"wall_loops", "2"}, {"print_settings_id", "B"}, {"inherits", "y"}});
    const auto keys = SetupCompare::differing_settings(a, b);
    REQUIRE(keys.size() == 1); // names and inheritance are not settings that differ
    CHECK(keys[0] == "layer_height");
    CHECK(SetupCompare::differing_settings(a, a).empty());
}
