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
