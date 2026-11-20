#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "slic3r/Utils/LayerTimeline.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

TEST_CASE("An object printed at its own layer height throughout has no varied stretch", "[LayerTimeline]")
{
    // First layer 0.25, then 0.2 each: what the process asks for.
    const std::vector<TimelineLayer> layers = {{0.25, 0.25}, {0.45, 0.2}, {0.65, 0.2}, {0.85, 0.2}};
    CHECK(varied_height_spans(layers, 0.2, 0.25).empty());
}

TEST_CASE("Layers of another height are joined into stretches", "[LayerTimeline]")
{
    // 0.2 nominal; two layers of 0.1 from 0.45 to 0.65, one regular layer, then one of 0.3.
    const std::vector<TimelineLayer> layers = {{0.25, 0.25}, {0.45, 0.2}, {0.55, 0.1}, {0.65, 0.1}, {0.85, 0.2}, {1.15, 0.3}};
    const auto spans = varied_height_spans(layers, 0.2, 0.25);
    REQUIRE(spans.size() == 2);
    CHECK_THAT(spans[0].z_low, WithinAbs(0.45, 1e-9));
    CHECK_THAT(spans[0].z_high, WithinAbs(0.65, 1e-9));
    CHECK_THAT(spans[1].z_low, WithinAbs(0.85, 1e-9));
    CHECK_THAT(spans[1].z_high, WithinAbs(1.15, 1e-9));
}

TEST_CASE("A first layer that is neither the first-layer height nor the layer height is a varied stretch", "[LayerTimeline]")
{
    const std::vector<TimelineLayer> layers = {{0.12, 0.12}, {0.32, 0.2}};
    const auto spans = varied_height_spans(layers, 0.2, 0.25);
    REQUIRE(spans.size() == 1);
    CHECK_THAT(spans[0].z_low, WithinAbs(0.0, 1e-9));
    CHECK_THAT(spans[0].z_high, WithinAbs(0.12, 1e-9));
}

TEST_CASE("The commands of a G-code text are its first words, without comments and placeholder logic", "[LayerTimeline]")
{
    const std::string gcode = "; park\nM400 ; wait\n  pause\n{if layer_num > 2}\nM600\n{endif}\n\nM600\nG1 X0{if true} Y0{endif}\n";
    CHECK(gcode_commands(gcode) == std::vector<std::string>{"M400", "PAUSE", "M600", "G1"});
    CHECK(gcode_commands("; only a comment\n\n").empty());
}

TEST_CASE("Plain G, M and T codes are told from extended commands", "[LayerTimeline]")
{
    CHECK(is_plain_code("M600"));
    CHECK(is_plain_code("G4"));
    CHECK(is_plain_code("T1"));
    CHECK(is_plain_code("G92.1"));
    CHECK_FALSE(is_plain_code("PAUSE"));
    CHECK_FALSE(is_plain_code("M"));
    CHECK_FALSE(is_plain_code("MOVE_TO"));
}

TEST_CASE("An event that writes nothing is unsupported whatever the printer says", "[LayerTimeline]")
{
    const std::optional<std::set<std::string>> known = std::set<std::string>{"PAUSE", "M600"};
    const LayerEventVerdict with_list = judge_layer_event("", known);
    CHECK(with_list.support == LayerEventSupport::Unsupported);
    CHECK(with_list.nothing_written);
    const LayerEventVerdict without_list = judge_layer_event("; nothing\n", std::nullopt);
    CHECK(without_list.support == LayerEventSupport::Unsupported);
    CHECK(without_list.nothing_written);
}

TEST_CASE("An event is supported when the printer lists every command of it", "[LayerTimeline]")
{
    const std::optional<std::set<std::string>> known = std::set<std::string>{"PAUSE", "M600", "RESUME"};
    const LayerEventVerdict verdict = judge_layer_event("M600\n", known);
    CHECK(verdict.support == LayerEventSupport::Supported);
    CHECK(verdict.printer_asked);
    CHECK(verdict.not_listed.empty());
}

TEST_CASE("Without the printer's list an event is not known to be supported", "[LayerTimeline]")
{
    const LayerEventVerdict verdict = judge_layer_event("M600\n", std::nullopt);
    CHECK(verdict.support == LayerEventSupport::Unknown);
    CHECK_FALSE(verdict.printer_asked);
    CHECK(verdict.commands == std::vector<std::string>{"M600"});
}

TEST_CASE("A plain code the printer does not list is unknown, an extended command it does not list is unsupported", "[LayerTimeline]")
{
    // Klipper's list names extended commands and macros; a plain code it runs natively (G4) is not in it.
    const std::optional<std::set<std::string>> known = std::set<std::string>{"PAUSE", "RESUME"};
    const LayerEventVerdict plain = judge_layer_event("G4 P500\n", known);
    CHECK(plain.support == LayerEventSupport::Unknown);
    CHECK(plain.not_listed == std::vector<std::string>{"G4"});

    const LayerEventVerdict extended = judge_layer_event("PAUSE\nPARK_FOR_INSERT\n", known);
    CHECK(extended.support == LayerEventSupport::Unsupported);
    CHECK(extended.not_listed == std::vector<std::string>{"PARK_FOR_INSERT"});

    // Both kinds missing: the event is unsupported for the extended command alone, and that one is named.
    const LayerEventVerdict both = judge_layer_event("M400\nPARK_FOR_INSERT\n", known);
    CHECK(both.support == LayerEventSupport::Unsupported);
    CHECK(both.not_listed == std::vector<std::string>{"M400", "PARK_FOR_INSERT"});
    CHECK(both.not_listed_extended == std::vector<std::string>{"PARK_FOR_INSERT"});
}

TEST_CASE("A line number before a command is not the command", "[LayerTimeline]")
{
    CHECK(gcode_commands("N12 G1 X0\nn13 M600 ; pause\nN14\n") == std::vector<std::string>{"G1", "M600"});
    // A word that only begins like a line number is a command.
    CHECK(gcode_commands("NOZZLE_CLEAN\n") == std::vector<std::string>{"NOZZLE_CLEAN"});
}

TEST_CASE("The range for a layer is the one it lies in, or one that fits between its neighbours", "[LayerTimeline]")
{
    // An object 20 high with ranges 0 to 2 and 10 to 12; layers 0.2 high; no range under 0.1.
    const std::vector<TimelineSpan> ranges = {{0., 2.}, {10., 12.}};

    const RangeForLayer inside = range_for_layer(ranges, 0.45, 0.65, 20., 0.1);
    CHECK(inside.found);
    CHECK_THAT(inside.range.z_low, WithinAbs(0., 1e-9));
    CHECK_THAT(inside.range.z_high, WithinAbs(2., 1e-9));

    // Between the two: from the layer's bottom up to where the next range begins.
    const RangeForLayer between = range_for_layer(ranges, 5.05, 5.25, 20., 0.1);
    CHECK_FALSE(between.found);
    CHECK(between.possible);
    CHECK(between.position == 1);
    CHECK_THAT(between.range.z_low, WithinAbs(5.05, 1e-9));
    CHECK_THAT(between.range.z_high, WithinAbs(10., 1e-9));

    // A layer whose middle is exactly where a range ends: the new range begins where that one ends, not inside it.
    const RangeForLayer boundary = range_for_layer(ranges, 1.9, 2.1, 20., 0.1);
    CHECK_FALSE(boundary.found);
    CHECK(boundary.possible);
    CHECK_THAT(boundary.range.z_low, WithinAbs(2., 1e-9));
    CHECK_THAT(boundary.range.z_high, WithinAbs(10., 1e-9));

    // Above the last range: up to the object's top and no further, though the layer's own top lies above it.
    const RangeForLayer above = range_for_layer(ranges, 19.85, 20.05, 20., 0.1);
    CHECK(above.possible);
    CHECK(above.position == 2);
    CHECK_THAT(above.range.z_low, WithinAbs(19.85, 1e-9));
    CHECK_THAT(above.range.z_high, WithinAbs(20., 1e-9));
}

TEST_CASE("No range is offered where less than the least height is left", "[LayerTimeline]")
{
    // A range begins 0.05 above the layer's middle: nothing of the least height fits under it.
    const std::vector<TimelineSpan> ranges = {{0., 2.}, {2.05, 4.}};
    const RangeForLayer squeezed = range_for_layer(ranges, 1.95, 2.05, 20., 0.1);
    CHECK_FALSE(squeezed.found);
    CHECK_FALSE(squeezed.possible);

    // A layer wholly above the object.
    const RangeForLayer over = range_for_layer({}, 20.05, 20.25, 20., 0.1);
    CHECK_FALSE(over.found);
    CHECK_FALSE(over.possible);

    // No ranges yet: from the layer's bottom to the object's top.
    const RangeForLayer first = range_for_layer({}, 8.05, 8.25, 20., 0.1);
    CHECK(first.possible);
    CHECK(first.position == 0);
    CHECK_THAT(first.range.z_low, WithinAbs(8.05, 1e-9));
    CHECK_THAT(first.range.z_high, WithinAbs(20., 1e-9));
}
