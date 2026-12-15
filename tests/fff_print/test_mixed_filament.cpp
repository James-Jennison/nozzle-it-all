#include <algorithm>
#include <catch2/catch_all.hpp>
#include "libslic3r/PrintConfig.hpp"
#include <string>
#include <cstddef>
#include "libslic3r/Model.hpp"
#include <vector>
#include "libslic3r/Config.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/PrintBase.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include "libslic3r/ColorDecomposeRecipe.hpp"
#include "libslic3r/FilamentMixer.hpp"
#include <cmath>
#include "libslic3r/GCode/ToolOrdering.hpp"
#include "libslic3r/MultiNozzleUtils.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/libslic3r.h"

#include "test_helpers.hpp"

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

// Two physical filaments plus one mixed slot (config index 2, 1-based id 3) blending them 60/40.
// The mixed arrays are parallel to filament_colour and must be sized to the filament count.
// Note ConfigOptionBools deserializes on ',' while ConfigOptionStrings uses ';'.
DynamicPrintConfig mixed_config(bool sublayer_on, const char *ratios = "0.6,0.4")
{
    DynamicPrintConfig config = multifilament_config(3);
    config.set_deserialize_strict({
        {"filament_is_mixed",               "0,0,1"},
        {"filament_mixed_components",       ";;1,2"},
        {"filament_mixed_sublayer_ratios",  std::string(";;") + ratios},
        {"filament_mixed_gradient",         "0,0,0"},
        {"filament_mixed_gradient_range",   ";;"},
        {"filament_mixed_gradient_curve",   ";;"},
        {"filament_mixed_gradient_per_part","0,0,0"},
        {"enable_mixed_color_sublayer",     sublayer_on ? "1" : "0"},
        // Assign every region role to the mixed slot so it actually participates in slicing.
        {"outer_wall_filament_id",          "3"},
        {"inner_wall_filament_id",          "3"},
        {"sparse_infill_filament_id",       "3"},
        {"internal_solid_filament_id",      "3"},
        {"top_surface_filament_id",         "3"},
        {"bottom_surface_filament_id",      "3"},
    });
    return config;
}

// Total sub-layer groups and per-layer mixed-filament resolutions across the whole tool ordering.
void count_mixed(ToolOrdering &to, size_t &groups, size_t &resolutions)
{
    groups = resolutions = 0;
    for (const LayerTools &lt : to.layer_tools()) {
        groups      += lt.mixed_sub_layer_groups.size();
        resolutions += lt.mixed_filament_resolution.size();
    }
}

} // namespace

TEST_CASE("enable_mixed_color_sublayer reaches the Print config", "[MixedFilament]")
{
    Print print;
    Model model;
    init_print({cube(20)}, print, model, mixed_config(true));

    // The option lives in PrintConfig; if it did not survive Print::apply the slicer would
    // silently fall back to the whole-layer path.
    CHECK(print.config().enable_mixed_color_sublayer.value == true);
    REQUIRE(print.config().filament_is_mixed.values.size() == 3);
    CHECK(print.config().filament_is_mixed.values[2] == true);
    REQUIRE(print.config().filament_mixed_components.values.size() == 3);
    CHECK(print.config().filament_mixed_components.values[2] == "1,2");
}

TEST_CASE("Mixed filament splits layers into sub-layers when the option is on", "[MixedFilament]")
{
    Print print;
    Model model;
    init_print({cube(20)}, print, model, mixed_config(true));
    print.process();

    ToolOrdering &to = const_cast<ToolOrdering &>(print.tool_ordering());
    REQUIRE(!to.layer_tools().empty());

    size_t groups = 0, resolutions = 0;
    count_mixed(to, groups, resolutions);

    INFO("layers=" << to.layer_tools().size() << " groups=" << groups);
    CHECK(groups > 0);
}

TEST_CASE("Mixed filament alternates whole layers when the option is off", "[MixedFilament]")
{
    Print print;
    Model model;
    init_print({cube(20)}, print, model, mixed_config(false));
    print.process();

    ToolOrdering &to = const_cast<ToolOrdering &>(print.tool_ordering());
    REQUIRE(!to.layer_tools().empty());

    size_t groups = 0, resolutions = 0;
    count_mixed(to, groups, resolutions);

    // With splitting off the slot is realized by the deficit round-robin scheduler instead:
    // no sub-layer groups, but a per-layer resolution to one physical component.
    INFO("layers=" << to.layer_tools().size() << " resolutions=" << resolutions);
    CHECK(groups == 0);
    CHECK(resolutions > 0);
}

TEST_CASE("Sub-layer splitting emits the scaled sub-heights into G-code", "[MixedFilament]")
{
    // layer_height 0.2 split 60/40 gives sub-layers of 0.12 and 0.08. The emitter reports the
    // sub-height (not the nominal layer height) in the HEIGHT tag and scales flow to match.
    DynamicPrintConfig config = mixed_config(true);
    config.set_deserialize_strict({{"layer_height", "0.2"}, {"initial_layer_print_height", "0.2"}});

    Print print;
    Model model;
    init_print({cube(20)}, print, model, config);
    print.process();
    const std::string gc = Slic3r::Test::gcode(print);

    REQUIRE(!gc.empty());
    INFO("gcode bytes=" << gc.size());
    CHECK(gc.find(";HEIGHT:0.12") != std::string::npos);
    CHECK(gc.find(";HEIGHT:0.08") != std::string::npos);
}

TEST_CASE("Whole-layer mixing emits only the nominal layer height", "[MixedFilament]")
{
    DynamicPrintConfig config = mixed_config(false);
    config.set_deserialize_strict({{"layer_height", "0.2"}, {"initial_layer_print_height", "0.2"}});

    Print print;
    Model model;
    init_print({cube(20)}, print, model, config);
    print.process();
    const std::string gc = Slic3r::Test::gcode(print);

    REQUIRE(!gc.empty());
    // No sub-layer split, so the 60/40 sub-heights must never appear.
    CHECK(gc.find(";HEIGHT:0.12") == std::string::npos);
    CHECK(gc.find(";HEIGHT:0.08") == std::string::npos);
}

TEST_CASE("By-object prints without mixed filaments keep their used-filament set", "[MixedFilament]")
{
    // With no mixed slot the by-object bookkeeping stays plain: object 2 prints with filament 2,
    // so both filaments are used and no mixed filament is reported.
    DynamicPrintConfig config = multifilament_config(2, {{"print_sequence", "by object"}});
    const std::vector<std::vector<ConfigBase::SetDeserializeItem>> overrides{ {}, { {"extruder", "2"} } };

    Print print;
    Model model;
    init_print(std::vector<TriangleMesh>{cube(20), cube(20)}, print, model, config, &overrides);
    REQUIRE(print.objects().size() == 2);
    print.process();

    CHECK(print.get_slice_used_filaments(false) == std::vector<unsigned int>{0, 1});
    CHECK(print.get_slice_used_filaments(true) == std::vector<unsigned int>{0, 1});
    CHECK(print.get_slice_used_mixed_filaments().empty());
}

TEST_CASE("By-layer prints record a mixed slot's components and the slot itself", "[MixedFilament]")
{
    // Control for the by-object case below: the by-layer path publishes the physical
    // components (0-based 0 and 1) as used filaments and the mixed slot (config index 2) as
    // a used mixed filament. By-object prints must report exactly the same.
    Print print;
    Model model;
    init_print({cube(20)}, print, model, mixed_config(false));
    print.process();

    CHECK(print.get_slice_used_filaments(false) == std::vector<unsigned int>{0, 1});
    CHECK(print.get_slice_used_mixed_filaments() == std::vector<unsigned int>{2});
}

TEST_CASE("By-object prints expand a mixed slot to its components in the slice bookkeeping", "[MixedFilament]")
{
    // Sequential prints build their filament lists from unsorted per-object orderings, which
    // still carry the virtual slot (config index 2). The slice-used sets and the published
    // grouping result must see the physical components 0 and 1 instead, and the slot itself
    // must still be reported as a used mixed filament — exactly what the by-layer path yields.
    DynamicPrintConfig config = mixed_config(false);
    config.set_deserialize_strict({{"print_sequence", "by object"}});

    Print print;
    Model model;
    init_print({cube(20), cube(20)}, print, model, config);
    REQUIRE(print.objects().size() == 2);
    print.process();

    const std::vector<unsigned int> components{0, 1};
    CHECK(print.get_slice_used_filaments(false) == components);
    CHECK(print.get_slice_used_filaments(true) == components);
    CHECK(print.get_slice_used_mixed_filaments() == std::vector<unsigned int>{2});

    auto group_result = print.get_layered_nozzle_group_result();
    REQUIRE(group_result != nullptr);
    CHECK(group_result->get_used_filaments() == components);
}

TEST_CASE("By-object G-code lists a mixed slot's components in the filament header", "[MixedFilament]")
{
    DynamicPrintConfig config = mixed_config(false);
    config.set_deserialize_strict({{"print_sequence", "by object"}});

    Print print;
    Model model;
    init_print({cube(20), cube(20)}, print, model, config);
    const std::string gc = Slic3r::Test::gcode(print);

    REQUIRE(!gc.empty());
    // The header names the filaments that must be loaded (components 1 and 2, 1-based),
    // never the virtual slot 3.
    CHECK(gc.find("; filament: 1,2\n") != std::string::npos);
    CHECK(gc.find("; filament: 3") == std::string::npos);
}

TEST_CASE("Print::validate rejects a mixed filament as the wipe tower filament", "[MixedFilament]")
{
    // The validate backstop refuses a mixed (virtual) slot as the wipe tower filament; the GUI hides
    // the slot from that option. Two cubes on physical filaments 1 and 2 make the tower real, and the
    // region roles mixed_config() points at the slot are reset so only the tower uses it.
    DynamicPrintConfig config = mixed_config(false);
    config.set_deserialize_strict({
        {"enable_prime_tower",         "1"},
        {"wipe_tower_x",               "50"}, // inside the 200x200 test bed
        {"wipe_tower_y",               "50"}, // (the default y, 220, is not)
        {"layer_change_gcode",         "G92 E0\n"}, // validate() relative-E reset, as in test_print.cpp's build_cubes
        {"outer_wall_filament_id",     "0"},
        {"inner_wall_filament_id",     "0"},
        {"sparse_infill_filament_id",  "0"},
        {"internal_solid_filament_id", "0"},
        {"top_surface_filament_id",    "0"},
        {"bottom_surface_filament_id", "0"},
    });
    const std::vector<std::vector<ConfigBase::SetDeserializeItem>> overrides{ { {"extruder", "1"} }, { {"extruder", "2"} } };

    SECTION("a physical wipe tower filament validates") {
        config.set_deserialize_strict({{"wipe_tower_filament", "2"}});
        Print print;
        Model model;
        init_print(std::vector<TriangleMesh>{cube(20), cube(20)}, print, model, config, &overrides);
        REQUIRE(print.has_wipe_tower());
        const StringObjectException err = print.validate();
        INFO(err.string);
        CHECK(err.string.empty());
    }

    SECTION("the mixed slot is refused") {
        config.set_deserialize_strict({{"wipe_tower_filament", "3"}});
        Print print;
        Model model;
        init_print(std::vector<TriangleMesh>{cube(20), cube(20)}, print, model, config, &overrides);
        REQUIRE(print.has_wipe_tower());
        const StringObjectException err = print.validate();
        CHECK_FALSE(err.string.empty());
        CHECK(err.opt_key == "wipe_tower_filament");
    }
}

TEST_CASE("Print::validate warns when a gradient mixed filament is used without sublayer mixing", "[MixedFilament]")
{
    // A gradient mixed filament only renders its gradient with the process option enabled; without
    // it ToolOrdering prints one whole component per layer and the gradient is dropped silently,
    // so validate() warns whenever the slot actually takes part in the print. The layer-change
    // reset avoids an unrelated relative-extrusion warning, as in the wipe tower test above.
    DynamicPrintConfig config = mixed_config(false);
    config.set_deserialize_strict({
        {"filament_mixed_gradient", "0,0,1"},
        {"layer_change_gcode",       "G92 E0\n"},
    });

    auto count_opt = [](Print &print, const char *opt_key) {
        std::vector<StringObjectException> warnings;
        print.validate(&warnings);
        return std::count_if(warnings.begin(), warnings.end(),
                             [&](const StringObjectException &w) { return w.opt_key == opt_key; });
    };

    SECTION("gradient slot used, sublayer mixing off") {
        Print print;
        Model model;
        init_print({cube(20)}, print, model, config);
        std::vector<StringObjectException> warnings;
        const StringObjectException err = print.validate(&warnings);
        CHECK(err.string.empty());
        const auto it = std::find_if(warnings.begin(), warnings.end(), [](const StringObjectException &w) {
            return w.opt_key == "enable_mixed_color_sublayer";
        });
        REQUIRE(it != warnings.end());
        CHECK(it->is_warning);
        CHECK(std::count_if(warnings.begin(), warnings.end(), [](const StringObjectException &w) {
                  return w.opt_key == "enable_mixed_color_sublayer";
              }) == 1);
    }

    SECTION("sublayer mixing on") {
        config.set_deserialize_strict({{"enable_mixed_color_sublayer", "1"}});
        Print print;
        Model model;
        init_print({cube(20)}, print, model, config);
        CHECK(count_opt(print, "enable_mixed_color_sublayer") == 0);
    }

    SECTION("gradient flag off") {
        config.set_deserialize_strict({{"filament_mixed_gradient", "0,0,0"}});
        Print print;
        Model model;
        init_print({cube(20)}, print, model, config);
        CHECK(count_opt(print, "enable_mixed_color_sublayer") == 0);
    }

    SECTION("mixed slot not used") {
        config.set_deserialize_strict({
            {"outer_wall_filament_id",     "0"},
            {"inner_wall_filament_id",     "0"},
            {"sparse_infill_filament_id",  "0"},
            {"internal_solid_filament_id", "0"},
            {"top_surface_filament_id",    "0"},
            {"bottom_surface_filament_id", "0"},
        });
        Print print;
        Model model;
        const std::vector<std::vector<ConfigBase::SetDeserializeItem>> overrides{{{ "extruder", "1" }}};
        init_print(std::vector<TriangleMesh>{cube(20)}, print, model, config, &overrides);
        CHECK(count_opt(print, "enable_mixed_color_sublayer") == 0);
    }
}

TEST_CASE("Filament shrinkage compensation compares the physical filaments of a mixed slot", "[MixedFilament][Print][Regression]")
{
    // The mixed slot 3 blends filament 1 (90 %) and filament 2 (100 %); its own 90 % does not count.
    DynamicPrintConfig config = mixed_config(false);
    config.set_deserialize_strict({
        { "filament_shrink", "90%,100%,90%" },
        { "xy_contour_compensation", 0. },
        { "layer_change_gcode", "G92 E0\n" }, // validate() relative-E reset
    });

    Print print;
    init_and_process_print({ cube(20.) }, print, config);

    const PrintObject &object = *print.objects().front();
    const BoundingBox extents = get_extents(object.get_layer(int(object.layer_count() / 2))->lslices);
    CHECK_THAT(unscale<double>(extents.size().x()), Catch::Matchers::WithinAbs(20., 0.01));
    std::vector<StringObjectException> warnings;
    CHECK(print.validate(&warnings).string.empty());
    CHECK(std::any_of(warnings.begin(), warnings.end(), [](const StringObjectException &w) {
        return w.string.find("Filament shrinkage will not be used") != std::string::npos;
    }));
}

TEST_CASE("Filament shrinkage compensation counts the wipe tower filament next to a mixed slot", "[MixedFilament][Print][Regression]")
{
    // The object prints only with the mixed slot 4 of filaments 1 and 2 (both 90 %). The wipe tower filament 3 (100 %)
    // may be flushed into the object, so the compensation is off.
    DynamicPrintConfig config = multifilament_config(4);
    config.set_deserialize_strict({
        {"filament_is_mixed",               "0,0,0,1"},
        {"filament_mixed_components",       ";;;1,2"},
        {"filament_mixed_sublayer_ratios",  ";;;0.5,0.5"},
        {"filament_mixed_gradient",         "0,0,0,0"},
        {"filament_mixed_gradient_range",   ";;;"},
        {"filament_mixed_gradient_curve",   ";;;"},
        {"filament_mixed_gradient_per_part","0,0,0,0"},
        {"outer_wall_filament_id",          "4"},
        {"inner_wall_filament_id",          "4"},
        {"sparse_infill_filament_id",       "4"},
        {"internal_solid_filament_id",      "4"},
        {"top_surface_filament_id",         "4"},
        {"bottom_surface_filament_id",      "4"},
        {"enable_prime_tower",              "1"},
        {"wipe_tower_filament",             "3"},
        {"prime_tower_width",               "35"},
        {"wipe_tower_x",                    "50"}, // inside the 200x200 test bed
        {"wipe_tower_y",                    "50"},
        {"filament_shrink",                 "90%,90%,100%,90%"},
        {"xy_contour_compensation",         "0"},
        {"layer_change_gcode",              "G92 E0\n"}, // validate() relative-E reset
    });

    // The object itself is on the mixed slot too, so no other filament is assigned.
    const std::vector<std::vector<ConfigBase::SetDeserializeItem>> object_overrides { { { "extruder", 4 } } };
    Print print;
    Model model;
    init_print({ cube(20.) }, print, model, config, &object_overrides);
    print.process();

    const PrintObject &object = *print.objects().front();
    const BoundingBox extents = get_extents(object.get_layer(int(object.layer_count() / 2))->lslices);
    CHECK_THAT(unscale<double>(extents.size().x()), Catch::Matchers::WithinAbs(20., 0.01));
    std::vector<StringObjectException> warnings;
    CHECK(print.validate(&warnings).string.empty());
    CHECK(std::any_of(warnings.begin(), warnings.end(), [](const StringObjectException &w) {
        return w.string.find("Filament shrinkage will not be used") != std::string::npos;
    }));
}

namespace {

// Extruded length per 0-based tool, split into the lower and upper half of the object by Z.
struct ToolShare
{
    double low[2]  = {0., 0.};
    double high[2] = {0., 0.};
    double total(int tool) const { return low[tool] + high[tool]; }
};

ToolShare tool_share(const std::string &gcode, double split_z)
{
    ToolShare share;
    int       tool = 0;
    double    z    = 0.;
    GCodeReader reader;
    reader.parse_buffer(gcode, [&](GCodeReader &self, const GCodeReader::GCodeLine &line) {
        const std::string cmd(line.cmd());
        if (cmd.size() >= 2 && cmd[0] == 'T' && std::isdigit((unsigned char) cmd[1]))
            tool = std::stoi(cmd.substr(1));
        z = self.z();
        // Count printed moves only: the unretract after a tool change has E but no XY travel.
        if (line.extruding(self) && tool >= 0 && tool < 2 && line.dist_E(self) > 0. && line.dist_XY(self) > 0.) {
            // Only the object, not the prime tower: skip extrusions tagged as wipe tower.
            if (std::string(line.comment()).find("Wipe tower") != std::string::npos)
                return;
            (z < split_z ? share.low : share.high)[tool] += line.dist_E(self);
        }
    });
    return share;
}

} // namespace

TEST_CASE("A 60/40 mixed slot splits the extruded filament between its components", "[MixedFilament]")
{
    DynamicPrintConfig config = mixed_config(true);
    config.set_deserialize_strict({{"layer_height", "0.2"}, {"initial_layer_print_height", "0.2"}, {"gcode_comments", "1"}});

    Print print;
    Model model;
    init_print({cube(20)}, print, model, config);
    print.process();
    const ToolShare s = tool_share(Slic3r::Test::gcode(print), 10.);

    const double a = s.total(0), b = s.total(1);
    INFO("component 1 = " << a << " mm, component 2 = " << b << " mm");
    REQUIRE(a > 0.);
    REQUIRE(b > 0.);
    CHECK_THAT(a / (a + b), Catch::Matchers::WithinAbs(0.6, 0.08));
}

TEST_CASE("A gradient mixed slot shifts from the first component to the second up the object", "[MixedFilament]")
{
    DynamicPrintConfig config = mixed_config(true);
    config.set_deserialize_strict({{"layer_height", "0.2"}, {"initial_layer_print_height", "0.2"}, {"gcode_comments", "1"},
                                   {"filament_mixed_gradient", "0,0,1"}, {"filament_mixed_gradient_range", ";;0.9,0.1"}});

    Print print;
    Model model;
    init_print({cube(20)}, print, model, config);
    print.process();
    const ToolShare s = tool_share(Slic3r::Test::gcode(print), 10.);

    const double low_first  = s.low[0] / std::max(1e-9, s.low[0] + s.low[1]);
    const double high_first = s.high[0] / std::max(1e-9, s.high[0] + s.high[1]);
    INFO("first-component share: low half " << low_first << ", high half " << high_first);
    // A 0.9 -> 0.1 range averages about 0.7 over the lower half and 0.3 over the upper half.
    CHECK(low_first > 0.6);
    CHECK(high_first < 0.4);
}


// NIA: the colour matcher judges a mix by mixed_shares_as_printed(); with whole layers the layers the slicer gives each
// component must match those shares, including a share that snaps to none and the renormalising that follows.
TEST_CASE("Whole layers give each component the share the colour matcher judges it by", "[MixedFilament]")
{
    for (const char *ratios : {"0.6,0.4", "0.75,0.25", "0.85,0.15", "0.9,0.1", "0.95,0.05", "0.67,0.33"}) {
        DynamicPrintConfig config = mixed_config(false, ratios);
        config.set_deserialize_strict({{"layer_height", "0.2"}, {"initial_layer_print_height", "0.2"}});
        Print print;
        Model model;
        init_print({cube(20)}, print, model, config);
        print.process();
        ToolOrdering &to = const_cast<ToolOrdering &>(print.tool_ordering());
        size_t layers = 0, first = 0;
        for (const LayerTools &lt : to.layer_tools()) {
            auto it = lt.mixed_filament_resolution.find(2);
            if (it == lt.mixed_filament_resolution.end())
                continue;
            ++layers;
            first += it->second == 0;
        }
        const std::vector<double> r     = parse_mixed_ratios(std::string(ratios), 2);
        const std::vector<int>    judged = mixed_shares_as_printed({int(std::lround(r[0] * 100.)), int(std::lround(r[1] * 100.))}, false);
        INFO("ratios " << ratios << ": " << first << " of " << layers << " layers on component 1, the matcher judges " << judged[0] << " %");
        REQUIRE(layers >= 90);
        CHECK(std::abs(double(first) / double(layers) - judged[0] / 100.) <= 1. / double(layers) + 0.006);
    }
}

namespace {

// Three physical filaments and one mixed slot (config index 3, 1-based id 4) of all three, sub-layers on.
DynamicPrintConfig three_way_config(const char *ratios, const char *layer_height, const char *min_line)
{
    DynamicPrintConfig config = multifilament_config(4);
    config.set_deserialize_strict({
        {"filament_is_mixed",               "0,0,0,1"},
        {"filament_mixed_components",       ";;;1,2,3"},
        {"filament_mixed_sublayer_ratios",  std::string(";;;") + ratios},
        {"filament_mixed_gradient",         "0,0,0,0"},
        {"filament_mixed_gradient_range",   ";;;"},
        {"filament_mixed_gradient_curve",   ";;;"},
        {"filament_mixed_gradient_per_part","0,0,0,0"},
        {"enable_mixed_color_sublayer",     "1"},
        {"layer_height",                    layer_height},
        {"initial_layer_print_height",      layer_height},
        {"min_layer_height",                min_line},
        {"outer_wall_filament_id",          "4"},
        {"inner_wall_filament_id",          "4"},
        {"sparse_infill_filament_id",       "4"},
        {"internal_solid_filament_id",      "4"},
        {"top_surface_filament_id",         "4"},
        {"bottom_surface_filament_id",      "4"},
    });
    return config;
}

// The height each physical filament prints for the mixed slot over the whole object, and the thinnest line on any
// layer above the first: a layer printed by one component counts as one line of the layer height.
struct SlotHeights
{
    std::vector<double> height;
    double              thinnest = 1e9;
    size_t              split_layers = 0;
};
SlotHeights slot_heights(ToolOrdering &to, unsigned int slot, size_t filaments)
{
    SlotHeights out;
    out.height.assign(filaments, 0.);
    double prev_z = 0.;
    for (const LayerTools &lt : to.layer_tools()) {
        const double lh    = lt.print_z - prev_z;
        const bool   first = prev_z == 0.;
        prev_z             = lt.print_z;
        if (auto it = lt.mixed_filament_resolution.find(slot); it != lt.mixed_filament_resolution.end()) {
            out.height[it->second] += lh;
            if (!first)
                out.thinnest = std::min(out.thinnest, lh);
        }
        for (const auto &grp : lt.mixed_sub_layer_groups) {
            if (grp.mixed_slot_0based != slot)
                continue;
            ++out.split_layers;
            for (size_t k = 0; k < grp.components_0based.size(); ++k) {
                out.height[grp.components_0based[k]] += grp.sub_heights[k];
                out.thinnest = std::min(out.thinnest, grp.sub_heights[k]);
            }
        }
    }
    return out;
}

} // namespace

// NIA: a share whose line would be thinner than the printer's thinnest layer is carried over to a later layer.
TEST_CASE("Sub-layer mixing carries a share too thin for one layer over to later layers", "[MixedFilament]")
{
    // A 20 mm cube at 0.1 mm layers is 200 layers. With 0.08 mm the thinnest line, two lines need 0.16 mm, so every
    // layer prints one component; the shares still come out over the object.
    Print print;
    Model model;
    init_print({cube(20)}, print, model, three_way_config("0.80,0.15,0.05", "0.1", "0.08"));
    print.process();
    const SlotHeights h = slot_heights(const_cast<ToolOrdering &>(print.tool_ordering()), 3, 4);
    const double total = h.height[0] + h.height[1] + h.height[2];
    INFO("heights " << h.height[0] << " / " << h.height[1] << " / " << h.height[2] << ", thinnest " << h.thinnest);
    REQUIRE(total > 19.);
    CHECK(h.split_layers == 0);
    CHECK(h.thinnest >= 0.1 - 1e-6);
    CHECK_THAT(h.height[0] / total, Catch::Matchers::WithinAbs(0.80, 0.01));
    CHECK_THAT(h.height[1] / total, Catch::Matchers::WithinAbs(0.15, 0.01));
    CHECK_THAT(h.height[2] / total, Catch::Matchers::WithinAbs(0.05, 0.01));
}

TEST_CASE("Sub-layer mixing never prints a line thinner than the printer's thinnest layer", "[MixedFilament]")
{
    // 0.2 mm layers fit two 0.08 mm lines. 50/30/20 asks for 0.10, 0.06 and 0.04 mm a layer: the two smaller shares
    // wait until they are owed 0.08 mm.
    Print print;
    Model model;
    init_print({cube(20)}, print, model, three_way_config("0.5,0.3,0.2", "0.2", "0.08"));
    print.process();
    const SlotHeights h = slot_heights(const_cast<ToolOrdering &>(print.tool_ordering()), 3, 4);
    const double total = h.height[0] + h.height[1] + h.height[2];
    INFO("heights " << h.height[0] << " / " << h.height[1] << " / " << h.height[2] << ", thinnest " << h.thinnest
                    << ", split layers " << h.split_layers);
    REQUIRE(total > 19.);
    CHECK(h.split_layers > 0);
    CHECK(h.thinnest >= 0.08 - 1e-6);
    CHECK_THAT(h.height[0] / total, Catch::Matchers::WithinAbs(0.5, 0.02));
    CHECK_THAT(h.height[1] / total, Catch::Matchers::WithinAbs(0.3, 0.02));
    CHECK_THAT(h.height[2] / total, Catch::Matchers::WithinAbs(0.2, 0.02));
}

TEST_CASE("Sub-layer mixing splits every layer when every share fits", "[MixedFilament]")
{
    // 0.2 mm layers at 60/40 are lines of 0.12 and 0.08 mm, both at least the 0.08 mm set here: every layer above
    // the first (which prints whole for bed adhesion) is split, as before the carry-over.
    DynamicPrintConfig config = mixed_config(true);
    config.set_deserialize_strict({{"layer_height", "0.2"}, {"initial_layer_print_height", "0.2"}, {"min_layer_height", "0.08"}});
    Print print;
    Model model;
    init_print({cube(20)}, print, model, config);
    print.process();
    ToolOrdering &to = const_cast<ToolOrdering &>(print.tool_ordering());
    size_t layers = 0, split = 0;
    for (const LayerTools &lt : to.layer_tools()) {
        ++layers;
        for (const auto &grp : lt.mixed_sub_layer_groups) {
            ++split;
            REQUIRE(grp.sub_heights.size() == 2);
            CHECK_THAT(grp.sub_heights[0], Catch::Matchers::WithinAbs(0.12, 1e-6));
            CHECK_THAT(grp.sub_heights[1], Catch::Matchers::WithinAbs(0.08, 1e-6));
        }
    }
    INFO("layers " << layers << ", split " << split);
    CHECK(split == layers - 1);
}
