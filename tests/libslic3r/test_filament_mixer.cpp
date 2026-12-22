#include <catch2/catch_all.hpp>
#include <vector>
#include <cstddef>
#include "libslic3r/Config.hpp"
#include <string>
#include <cstdlib>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include "libslic3r/FilamentKit.hpp"
#include "libslic3r/FilamentMixer.hpp"
#include "libslic3r/ColorDecomposeRecipe.hpp"
#include <array>
#include <cstdio>
#include <cmath>
#include <fstream>
#include <sstream>
#include <nlohmann/json.hpp>
#include "libslic3r/PrintConfig.hpp"

using namespace Slic3r;

TEST_CASE("parse_mixed_components reads 1-based component ids", "[FilamentMixer]")
{
    REQUIRE(parse_mixed_components("1,3") == std::vector<unsigned int>{1, 3});
    REQUIRE(parse_mixed_components("2, 4 ,5") == std::vector<unsigned int>{2, 4, 5});

    SECTION("Malformed input yields no components") {
        REQUIRE(parse_mixed_components("").empty());
        REQUIRE(parse_mixed_components("abc").empty());
    }
}

TEST_CASE("parse_mixed_ratios normalizes to sum 1.0", "[FilamentMixer]")
{
    auto r = parse_mixed_ratios("0.7,0.3", 2);
    REQUIRE(r.size() == 2);
    REQUIRE_THAT(r[0], Catch::Matchers::WithinAbs(0.7, 1e-9));
    REQUIRE_THAT(r[1], Catch::Matchers::WithinAbs(0.3, 1e-9));

    SECTION("Unnormalized input is rescaled") {
        auto v = parse_mixed_ratios("2,2", 2);
        REQUIRE_THAT(v[0], Catch::Matchers::WithinAbs(0.5, 1e-9));
        REQUIRE_THAT(v[1], Catch::Matchers::WithinAbs(0.5, 1e-9));
    }

    SECTION("Empty or mismatched input falls back to equal shares") {
        auto v = parse_mixed_ratios("", 3);
        REQUIRE(v.size() == 3);
        for (double x : v)
            REQUIRE_THAT(x, Catch::Matchers::WithinAbs(1.0 / 3.0, 1e-9));
    }
}

TEST_CASE("has_any_mixed_filament detects mixed slots", "[FilamentMixer]")
{
    REQUIRE_FALSE(has_any_mixed_filament({}));
    REQUIRE_FALSE(has_any_mixed_filament({0, 0, 0}));
    REQUIRE(has_any_mixed_filament({0, 1, 0}));
}

TEST_CASE("expand_mixed_filaments replaces mixed slots with their components", "[FilamentMixer]")
{
    // Slot 2 (0-based) is a mix of physical filaments 1 and 2 (1-based) => 0 and 1 (0-based).
    const std::vector<unsigned char> is_mixed  = {0, 0, 1};
    const std::vector<std::string>   comp_strs = {"", "", "1,2"};

    REQUIRE(expand_mixed_filaments({2}, is_mixed, comp_strs) == std::vector<unsigned int>{0, 1});

    SECTION("Non-mixed entries pass through, result is sorted and deduplicated") {
        REQUIRE(expand_mixed_filaments({2, 0}, is_mixed, comp_strs) == std::vector<unsigned int>{0, 1});
    }
}

TEST_CASE("expand_mixed_filament_ids replaces 1-based mixed filaments with their components", "[FilamentMixer]")
{
    // Filament 4 is a mix of filaments 2 and 3.
    DynamicPrintConfig cfg;
    cfg.set_key_value("filament_is_mixed", new ConfigOptionBools({false, false, false, true}));
    cfg.set_key_value("filament_mixed_components", new ConfigOptionStrings({"", "", "", "2,3"}));

    REQUIRE(expand_mixed_filament_ids({4}, cfg) == std::vector<int>{2, 3});

    SECTION("Physical filaments pass through, ids below 1 are dropped, result is sorted and deduplicated") {
        REQUIRE(expand_mixed_filament_ids({4, 0, 3, 1}, cfg) == std::vector<int>{1, 2, 3});
    }
    SECTION("A config without mixed filaments leaves the ids as they are") {
        REQUIRE(expand_mixed_filament_ids({4, 1}, DynamicPrintConfig()) == std::vector<int>{1, 4});
    }
}

TEST_CASE("belt purge tower island count ignores virtual mixed slots", "[FilamentMixer][belt]")
{
    // Regression for the "extra purge tower" on a belt printer with a mixed
    // filament (MCTEST5). The belt purge prism is sized as
    //   n_islands = used_filaments.size() - 1
    // and GUI::ensure_belt_purge_tower() collected those filaments straight off
    // the model objects' extruder assignments. A mixed slot is VIRTUAL -- no
    // nozzle carries it, and ToolOrdering::resolve_mixed_filaments() replaces it
    // with its components before any G-code is emitted -- so counting it as a
    // filament of its own provisions one island that can never be reached.
    //
    // MCTEST5: five cubes on extruders 1..5, where filament 5 is a 50/50 blend of
    // filaments 2 and 4. The G-code uses only T0..T3 and reports
    // "filament used [g] = 53.35, 141.11, 40.84, 107.23, 0.00" -- filament 5
    // consumes nothing, exactly as a virtual slot should.
    const std::vector<unsigned char> is_mixed  = {0, 0, 0, 0, 1};
    const std::vector<std::string>   comp_strs = {"", "", "", "", "2,4"};

    // The set the sizer used to see: slots 0..4 (filaments 1..5).
    const std::vector<unsigned int> assigned = {0, 1, 2, 3, 4};
    const auto physical = expand_mixed_filaments(assigned, is_mixed, comp_strs);

    // Slot 4 dissolves into 1 and 3, which are already present.
    REQUIRE(physical == std::vector<unsigned int>({0, 1, 2, 3}));

    // Four physical filaments => three transitions => three islands, not four.
    REQUIRE(int(physical.size()) - 1 == 3);
    REQUIRE(int(assigned.size()) - 1 == 4);   // what it produced before the fix

    SECTION("A mixed slot whose components are otherwise unused still counts them") {
        // Only the mixed slot is assigned: it must still yield its two components,
        // i.e. one island, rather than collapsing to zero.
        const auto only_mixed = expand_mixed_filaments({4}, is_mixed, comp_strs);
        REQUIRE(only_mixed == std::vector<unsigned int>({1, 3}));
        REQUIRE(int(only_mixed.size()) - 1 == 1);
    }

    SECTION("No mixed filaments anywhere leaves the set untouched") {
        const std::vector<unsigned char> none_mixed = {0, 0, 0, 0, 0};
        REQUIRE_FALSE(has_any_mixed_filament(none_mixed));
        REQUIRE(expand_mixed_filaments(assigned, none_mixed, {"", "", "", "", ""}) == assigned);
    }
}

TEST_CASE("check_mixed_filament_integrity flags dangling component references", "[FilamentMixer]")
{
    const std::vector<unsigned char> is_mixed  = {0, 0, 1};

    SECTION("All components resolve") {
        REQUIRE(check_mixed_filament_integrity(is_mixed, {"", "", "1,2"}, 2).empty());
    }

    SECTION("A component past the physical filament count is broken") {
        auto broken = check_mixed_filament_integrity(is_mixed, {"", "", "1,9"}, 2);
        REQUIRE(broken == std::vector<size_t>{2});
    }
}

TEST_CASE("remap_mixed_components_on_delete rewrites ids around the deleted slot", "[FilamentMixer]")
{
    const std::vector<unsigned char> is_mixed = {0, 0, 0, 1};
    std::vector<std::string> comps = {"", "", "", "1,3"};

    SECTION("Deleting a filament below the references shifts them down") {
        remap_mixed_components_on_delete(is_mixed, comps, 2);
        REQUIRE(comps[3] == "1,2");
    }

    SECTION("Deleting a referenced filament zeroes that component") {
        remap_mixed_components_on_delete(is_mixed, comps, 1);
        // 1 -> 0 (deleted sentinel), 3 -> 2
        REQUIRE(comps[3] == "0,2");
    }
}

TEST_CASE("check_mixed_filament_type_consistency flags mismatched component types", "[FilamentMixer]")
{
    const std::vector<unsigned char> is_mixed  = {0, 0, 1};
    const std::vector<std::string>   comp_strs = {"", "", "1,2"};

    REQUIRE(check_mixed_filament_type_consistency(is_mixed, comp_strs, {"PLA", "PLA"}).empty());

    auto bad = check_mixed_filament_type_consistency(is_mixed, comp_strs, {"PLA", "PETG"});
    REQUIRE(bad == std::vector<size_t>{2});
}

TEST_CASE("a support-flagged component reads as its own filament type for the consistency check", "[FilamentMixer]")
{
    // The sidebar derives each component's type through DynamicPrintConfig::get_filament_type,
    // which folds filament_is_support into the type, so toggling that flag alone flips the
    // verdict and the mixed filament list has to be refreshed on filament_is_support too.
    DynamicPrintConfig plain_pla;
    plain_pla.set_key_value("filament_type", new ConfigOptionStrings({"PLA"}));
    plain_pla.set_key_value("filament_is_support", new ConfigOptionBools({false}));
    std::string displayed;
    REQUIRE(plain_pla.get_filament_type(displayed) == "PLA");

    DynamicPrintConfig support_pla;
    support_pla.set_key_value("filament_type", new ConfigOptionStrings({"PLA"}));
    support_pla.set_key_value("filament_is_support", new ConfigOptionBools({true}));
    REQUIRE(support_pla.get_filament_type(displayed) == "PLA-S");
    REQUIRE(displayed == "Sup.PLA");

    const std::vector<unsigned char> is_mixed  = {0, 0, 1};
    const std::vector<std::string>   comp_strs = {"", "", "1,2"};
    REQUIRE(check_mixed_filament_type_consistency(is_mixed, comp_strs, {"PLA", "PLA-S"}) == std::vector<size_t>{2});
}

TEST_CASE("gradient curves round-trip and sample monotonically", "[FilamentMixer]")
{
    SECTION("Empty input yields an empty curve") {
        REQUIRE(parse_gradient_curve("").empty());
        REQUIRE(serialize_gradient_curve(GradientCurve{}).empty());
    }

    SECTION("Legacy 2-field anchors survive a parse/serialize round trip") {
        GradientCurve c = parse_gradient_curve("0,0.15|0.5,0.5|1,0.85");
        REQUIRE(c.points.size() == 3);

        // Anchors with no tangent override serialize back to the 2-field legacy form
        // (canonical fixed-precision, so compare by re-parsing rather than by string).
        const std::string round_tripped = serialize_gradient_curve(c);
        REQUIRE(round_tripped.find(",nan") == std::string::npos);

        GradientCurve c2 = parse_gradient_curve(round_tripped);
        REQUIRE(c2.points.size() == c.points.size());
        for (size_t i = 0; i < c.points.size(); ++i) {
            REQUIRE_THAT(c2.points[i].x, Catch::Matchers::WithinAbs(c.points[i].x, 1e-4));
            REQUIRE_THAT(c2.points[i].y, Catch::Matchers::WithinAbs(c.points[i].y, 1e-4));
        }
    }

    SECTION("Sampling is clamped at the ends and monotone in between") {
        GradientCurve c = parse_gradient_curve("0,0.15|0.5,0.5|1,0.85");
        REQUIRE_THAT(sample_gradient_curve(c, 0.0), Catch::Matchers::WithinAbs(0.15, 1e-9));
        REQUIRE_THAT(sample_gradient_curve(c, 1.0), Catch::Matchers::WithinAbs(0.85, 1e-9));
        // Outside the control point range the end values are held.
        REQUIRE_THAT(sample_gradient_curve(c, -1.0), Catch::Matchers::WithinAbs(0.15, 1e-9));
        REQUIRE_THAT(sample_gradient_curve(c, 2.0), Catch::Matchers::WithinAbs(0.85, 1e-9));

        double prev = sample_gradient_curve(c, 0.0);
        for (int i = 1; i <= 20; ++i) {
            double v = sample_gradient_curve(c, i / 20.0);
            REQUIRE(v >= prev - 1e-9);
            prev = v;
        }
    }

    SECTION("A curve with fewer than two points falls back to 0.5") {
        GradientCurve c = parse_gradient_curve("0.5,0.7");
        REQUIRE_THAT(sample_gradient_curve(c, 0.3), Catch::Matchers::WithinAbs(0.5, 1e-9));
    }
}

TEST_CASE("blend_color mixes two hex colors", "[FilamentMixer]")
{
    // ratio 0 keeps the first color, ratio 1 the second.
    REQUIRE(blend_color("#FF0000", "#0000FF", 0.0f) == "#FF0000");
    REQUIRE(blend_color("#FF0000", "#0000FF", 1.0f) == "#0000FF");

    SECTION("Blue and yellow make green, not grey (pigment mixing)") {
        // The polynomial model approximates subtractive pigment behaviour.
        std::string mixed = blend_color("#0021D0", "#FCD300", 0.5f);
        REQUIRE(mixed.size() == 7);
        REQUIRE(mixed[0] == '#');
        auto comp = [&](int i) { return std::stoi(mixed.substr(1 + 2 * i, 2), nullptr, 16); };
        // Green channel should dominate red and blue.
        REQUIRE(comp(1) > comp(0));
        REQUIRE(comp(1) > comp(2));
    }
}

TEST_CASE("blend_color_multi weights components", "[FilamentMixer]")
{
    SECTION("A single component is returned unchanged") {
        REQUIRE(blend_color_multi({"#FF0000"}, {1}) == "#FF0000");
    }

    SECTION("Mixing a color with itself stays close to that color") {
        // The mixer is a degree-4 polynomial fit of pigment behaviour, so mixing a color with
        // itself lands near it rather than exactly on it; allow a small per-channel drift.
        std::string mixed = blend_color_multi({"#123456", "#123456"}, {1, 1});
        REQUIRE(mixed.size() == 7);
        auto comp = [](const std::string &hex, int i) {
            return std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16);
        };
        for (int i = 0; i < 3; ++i)
            REQUIRE(std::abs(comp(mixed, i) - comp("#123456", i)) <= 8);
    }
}

TEST_CASE("format_mixed_ratios normalises weights to four decimals", "[FilamentMixer]")
{
    REQUIRE(format_mixed_components({1, 3}) == "1,3");
    REQUIRE(format_mixed_ratios({50, 50}) == "0.5000,0.5000");
    REQUIRE(format_mixed_ratios({1, 2}) == "0.3333,0.6667");
    REQUIRE(format_mixed_ratios({1, 1}) == format_mixed_ratios({50, 50}));
}

TEST_CASE("find_fixed_mixed_filament reuses only a fixed slot of the same blend", "[FilamentMixer]")
{
    // Physical slots 0 and 1; slot 2 blends them 50:50 as a gradient, slot 3 at a fixed 50:50.
    DynamicPrintConfig cfg;
    cfg.set_key_value("filament_is_mixed", new ConfigOptionBools({false, false, true, true}));
    cfg.set_key_value("filament_mixed_components", new ConfigOptionStrings({"", "", "1,2", "1,2"}));
    cfg.set_key_value("filament_mixed_sublayer_ratios",
                      new ConfigOptionStrings({"", "", format_mixed_ratios({50, 50}), format_mixed_ratios({50, 50})}));
    cfg.set_key_value("filament_mixed_gradient", new ConfigOptionBools({false, false, true, false}));

    SECTION("The fixed slot is found, whatever scale the weights are given at") {
        REQUIRE(find_fixed_mixed_filament(cfg, {1, 2}, {50, 50}) == 3);
        REQUIRE(find_fixed_mixed_filament(cfg, {1, 2}, {1, 1}) == 3);
    }
    SECTION("A gradient slot with the same components and ratios is not a match") {
        cfg.option<ConfigOptionBools>("filament_is_mixed")->values[3] = false;
        REQUIRE(find_fixed_mixed_filament(cfg, {1, 2}, {50, 50}) == -1);
    }
    SECTION("A project without the gradient key still matches its fixed slots") {
        cfg.erase("filament_mixed_gradient");
        REQUIRE(find_fixed_mixed_filament(cfg, {1, 2}, {50, 50}) == 2);
    }
    SECTION("Another ratio or another component order is a different blend") {
        REQUIRE(find_fixed_mixed_filament(cfg, {1, 2}, {1, 2}) == -1);
        REQUIRE(find_fixed_mixed_filament(cfg, {2, 1}, {50, 50}) == -1);
    }
}

namespace {
std::array<double, 3> kit_test_lab(const std::string &hex)
{
    auto lin = [](double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
    double l[3];
    for (int i = 0; i < 3; ++i)
        l[i] = lin(std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16) / 255.);
    const double X = (0.4124 * l[0] + 0.3576 * l[1] + 0.1805 * l[2]) / 0.95047, Y = 0.2126 * l[0] + 0.7152 * l[1] + 0.0722 * l[2],
                 Z = (0.0193 * l[0] + 0.1192 * l[1] + 0.9505 * l[2]) / 1.08883;
    auto f = [](double v) { return v > 0.008856 ? std::cbrt(v) : 7.787 * v + 16. / 116.; };
    return {116. * f(Y) - 16., 500. * (f(X) - f(Y)), 200. * (f(Y) - f(Z))};
}
const std::string kit_test_resources = std::string(PROFILES_DIR) + "/..";
} // namespace

TEST_CASE("A colour kit is read, and only a fully fitted kit predicts mixes", "[FilamentMixer][FilamentKit]")
{
    FilamentKit kit;
    REQUIRE(parse_filament_kit(R"({"kit": "Test", "source": "unit test", "filaments": [
        {"name": "White", "hex": "#ffffff", "K": [0.05, 0.05, 0.05], "S": 1.0},
        {"name": "Cyan", "hex": "#0086D6", "td": 8, "K": [5.0, 0.6, 0.1], "S": 0.6}]})", "test", kit));
    CHECK(kit.name == "Test");
    CHECK(kit.fitted());
    CHECK(kit.find("#FFFFFF") == 0);
    CHECK(kit.find("#0086d6") == 1);
    CHECK(kit.filaments[1].td == 8.);
    CHECK(kit.find("#123456") == -1);

    // A mix of the kit's filaments follows Kubelka-Munk: more white is lighter; one filament alone is its own optics.
    const std::vector<FilamentKit> kits{kit};
    const std::string light = kit_blend_color(kits, {"#FFFFFF", "#0086D6"}, {80, 20});
    const std::string dark  = kit_blend_color(kits, {"#FFFFFF", "#0086D6"}, {20, 80});
    REQUIRE(!light.empty());
    REQUIRE(!dark.empty());
    CHECK(kit_test_lab(light)[0] > kit_test_lab(dark)[0]);
    CHECK(kit_blend_color(kits, {"#FFFFFF", "#0086D6"}, {0, 100}) == kit_mix_color(kit, {1}, {1.}));
    // A colour outside the kit leaves the mix to the general mixer.
    CHECK(kit_blend_color(kits, {"#FFFFFF", "#123456"}, {50, 50}).empty());

    // A seeded kit (hex and TD, no optics) never predicts.
    FilamentKit seeded;
    REQUIRE(parse_filament_kit(R"({"kit": "Seed", "filaments": [{"name": "C", "hex": "#08ABFB", "td": 6}, {"name": "N", "hex": "#E8E6D0", "td": 21}]})",
                               "seed", seeded));
    CHECK_FALSE(seeded.fitted());
    CHECK(kit_blend_color({seeded}, {"#08ABFB", "#E8E6D0"}, {50, 50}).empty());

    FilamentKit bad;
    CHECK_FALSE(parse_filament_kit("not json", "bad", bad));
    CHECK_FALSE(parse_filament_kit(R"({"filaments": [{"name": "X", "hex": "red"}]})", "bad", bad));
}

TEST_CASE("The shipped Bambu PLA Basic kit predicts the measured mixes it was fitted to", "[FilamentMixer][FilamentKit]")
{
    const std::vector<FilamentKit> kits = load_filament_kits(kit_test_resources + "/filament_mixing/kits");
    const FilamentKit *bambu = nullptr, *panchroma = nullptr, *u1 = nullptr;
    for (const FilamentKit &k : kits) {
        if (k.id == "bambu-pla-basic") bambu = &k;
        if (k.id == "polymaker-panchroma-translucent") panchroma = &k;
        if (k.id == "snapmaker-full-spectrum-snapspeed-white") u1 = &k;
    }
    REQUIRE(bambu != nullptr);
    REQUIRE(bambu->fitted());
    REQUIRE(bambu->filaments.size() == 6);
    // The Owner's kits are seeded, not fitted, until their swatch cards are measured.
    REQUIRE(panchroma != nullptr);
    REQUIRE(u1 != nullptr);
    CHECK_FALSE(panchroma->fitted());
    CHECK_FALSE(u1->fitted());

    std::ifstream ifs(kit_test_resources + "/filament_mixing/standard_color_recipes.json");
    REQUIRE(ifs.good());
    const nlohmann::json root = nlohmann::json::parse(ifs);
    double total = 0.;
    int    n = 0, kit_better = 0;
    for (const nlohmann::json &e : root["entries"]) {
        if (e.value("source", "") != "measured")
            continue;
        std::vector<std::string> hexes;
        std::vector<int>         ratios = e["ratios"].get<std::vector<int>>();
        for (const nlohmann::json &c : e["components"])
            hexes.push_back(c["rgb"].get<std::string>());
        const std::string predicted = kit_blend_color(kits, hexes, ratios);
        REQUIRE(!predicted.empty());
        const auto p = kit_test_lab(predicted);
        const auto m = e["measured_lab"].get<std::vector<double>>();
        const double de = std::sqrt((p[0] - m[0]) * (p[0] - m[0]) + (p[1] - m[1]) * (p[1] - m[1]) + (p[2] - m[2]) * (p[2] - m[2]));
        total += de;
        ++n;
        // NIA's general mixer, for comparison (the measured-recipe lookup is bypassed by asking the polynomial directly).
        unsigned char r = 0, g = 0, b = 0, cr, cg, cb;
        int acc = 0;
        for (size_t i = 0; i < hexes.size(); ++i) {
            cr = (unsigned char) std::stoi(hexes[i].substr(1, 2), nullptr, 16);
            cg = (unsigned char) std::stoi(hexes[i].substr(3, 2), nullptr, 16);
            cb = (unsigned char) std::stoi(hexes[i].substr(5, 2), nullptr, 16);
            if (acc == 0) { r = cr; g = cg; b = cb; acc = ratios[i]; continue; }
            acc += ratios[i];
            filament_mixer_lerp(r, g, b, cr, cg, cb, float(ratios[i]) / float(acc), &r, &g, &b);
        }
        char poly[8];
        std::snprintf(poly, sizeof(poly), "#%02X%02X%02X", r, g, b);
        const auto q = kit_test_lab(poly);
        const double de_poly = std::sqrt((q[0] - m[0]) * (q[0] - m[0]) + (q[1] - m[1]) * (q[1] - m[1]) + (q[2] - m[2]) * (q[2] - m[2]));
        kit_better += de < de_poly;
    }
    REQUIRE(n == 486);
    // Fitted in-sample mean 5.32 dE76 (run/colour-model/fit_export.py); 8-bit rounding adds a little.
    CHECK(total / n < 5.6);
    CHECK(kit_better > n * 3 / 4);
}

TEST_CASE("Two fitted kits holding the same colours cannot be told apart, so neither predicts their mix", "[FilamentMixer][FilamentKit]")
{
    const char *json_a = R"({"kit": "A", "filaments": [{"name": "C", "hex": "#08ABFB", "K": [4.0, 0.4, 0.1], "S": 0.7},
        {"name": "M", "hex": "#D93B90", "K": [0.3, 5.0, 1.0], "S": 1.8}, {"name": "W", "hex": "#E2DEDB", "K": [0.06, 0.07, 0.08], "S": 1.0}]})";
    const char *json_b = R"({"kit": "B", "filaments": [{"name": "C", "hex": "#08ABFB", "K": [2.0, 0.2, 0.05], "S": 0.4},
        {"name": "M", "hex": "#D93B90", "K": [0.2, 3.0, 0.6], "S": 0.9}, {"name": "N", "hex": "#E8E6D0", "K": [0.01, 0.01, 0.03], "S": 0.2}]})";
    FilamentKit a, b;
    REQUIRE(parse_filament_kit(json_a, "a", a));
    REQUIRE(parse_filament_kit(json_b, "b", b));
    const std::vector<FilamentKit> both{a, b};
    // C and M are in both kits: no kit's optics, the general mixer decides.
    CHECK(kit_blend_color(both, {"#08ABFB", "#D93B90"}, {50, 50}).empty());
    // With a colour only kit A holds, the mix is kit A's.
    CHECK(kit_blend_color(both, {"#08ABFB", "#E2DEDB"}, {30, 70}) == kit_mix_color(a, {0, 2}, {30., 70.}));
    CHECK(kit_blend_color(both, {"#D93B90", "#E8E6D0"}, {30, 70}) == kit_mix_color(b, {1, 2}, {30., 70.}));
    // One kit alone still predicts the shared colours.
    CHECK(kit_blend_color({a}, {"#08ABFB", "#D93B90"}, {50, 50}) == kit_mix_color(a, {0, 1}, {50., 50.}));
}

TEST_CASE("A kit refitted from the user's own card replaces the shipped kit of the same filaments", "[FilamentMixer][FilamentKit]")
{
    const char *shipped = R"({"kit": "Shipped", "filaments": [{"name": "C", "hex": "#0086D6", "K": [5.0, 0.6, 0.1], "S": 0.6},
        {"name": "W", "hex": "#FFFFFF", "K": [0.05, 0.03, 0.01], "S": 1.0}]})";
    const char *mine = R"({"kit": "Mine", "filaments": [{"name": "C", "hex": "#0086D6", "K": [3.0, 0.4, 0.2], "S": 0.9},
        {"name": "W", "hex": "#FFFFFF", "K": [0.08, 0.06, 0.04], "S": 1.1}]})";
    FilamentKit s, u, u2;
    REQUIRE(parse_filament_kit(shipped, "shipped", s));
    REQUIRE(parse_filament_kit(mine, "mine", u));
    u.user = true;
    u2 = u;
    u2.id = "mine-too";
    CHECK(kit_blend_color({u, s}, {"#0086D6", "#FFFFFF"}, {40, 60}) == kit_mix_color(u, {0, 1}, {40., 60.}, /*balanced=*/true));
    CHECK(kit_blend_color({s, u}, {"#0086D6", "#FFFFFF"}, {40, 60}) == kit_mix_color(u, {0, 1}, {40., 60.}, /*balanced=*/true));
    // Two of the user's own kits holding the same colours cannot be told apart.
    CHECK(kit_blend_color({u, u2, s}, {"#0086D6", "#FFFFFF"}, {40, 60}).empty());
}

TEST_CASE("A kit fitted from a photo predicts in the light of its filaments' own colours", "[FilamentMixer][FilamentKit]")
{
    // As a camera saw a card: the white tile darker and warmer than the white spool's own colour.
    const char *photo = R"({"kit": "Photo", "filaments": [{"name": "C", "hex": "#08ABFB", "K": [29.4, 10.9, 6.0], "S": 1.0},
        {"name": "W", "hex": "#E2DEDB", "K": [2.19, 2.94, 3.63], "S": 5.38}]})";
    FilamentKit kit;
    REQUIRE(parse_filament_kit(photo, "photo", kit));
    kit.user = true;
    // Unbalanced, the white predicts as the photo showed it, darker than its spool.
    const std::string raw_white = kit_mix_color(kit, {1}, {1.});
    CHECK(color_decompose_lab_distance(raw_white, "#E2DEDB") > 10.);
    // Balanced, the lightest filament (the white) predicts as its own colour, and a mix with it is lighter than unbalanced.
    CHECK(kit_mix_color(kit, {1}, {1.}, true) == "#E2DEDB");
    const std::array<double, 3> gain = kit_white_balance(kit);
    for (double g : gain)
        CHECK(g > 1.);
    CHECK(kit_blend_color({kit}, {"#08ABFB", "#E2DEDB"}, {20, 80}) == kit_mix_color(kit, {0, 1}, {20., 80.}, true));
    CHECK(kit_blend_color({kit}, {"#08ABFB", "#E2DEDB"}, {20, 80}) != kit_mix_color(kit, {0, 1}, {20., 80.}));
    // A kit shipped with NIA is fitted to measured colours, not a photo: no balance.
    kit.user = false;
    for (double g : kit_white_balance(kit))
        CHECK_THAT(g, Catch::Matchers::WithinAbs(1., 1e-12));
    CHECK(kit_blend_color({kit}, {"#08ABFB", "#E2DEDB"}, {20, 80}) == kit_mix_color(kit, {0, 1}, {20., 80.}));
}

TEST_CASE("A kit fitted from a photo without a white filament is not balanced", "[FilamentMixer][FilamentKit]")
{
    // Cyan and yellow only: the lightest filament is yellow, no reference for the light.
    const char *photo = R"({"kit": "No white", "filaments": [{"name": "C", "hex": "#08ABFB", "K": [29.4, 10.9, 6.0], "S": 1.0},
        {"name": "Y", "hex": "#F9ED3D", "K": [2.4, 7.7, 34.0], "S": 2.4}]})";
    FilamentKit kit;
    REQUIRE(parse_filament_kit(photo, "nowhite", kit));
    kit.user = true;
    for (double g : kit_white_balance(kit))
        CHECK_THAT(g, Catch::Matchers::WithinAbs(1., 1e-12));
    CHECK(kit_blend_color({kit}, {"#08ABFB", "#F9ED3D"}, {50, 50}) == kit_mix_color(kit, {0, 1}, {50., 50.}));
}

TEST_CASE("The color matcher offers at most three colors in whole layers unless stripes are allowed", "[FilamentMixer][StripeGuard]")
{
    struct Restore { bool was = mix_stripes_allowed(); ~Restore() { set_mix_stripes_allowed(was); } } restore;
    std::vector<ColorDecomposePhysicalFilament> loaded;
    unsigned int index = 1;
    for (const char *hex : {"#00AEEF", "#EC008C", "#FFF200", "#FFFFFF"}) {
        ColorDecomposePhysicalFilament f;
        f.color_hex = hex; f.name = "PLA"; f.type = "PLA"; f.filament_index = index++;
        loaded.push_back(f);
    }
    // Greys and muted colors between the four, where a four-color mix is the nearest.
    std::vector<std::string> targets;
    for (int r = 40; r <= 200; r += 40)
        for (int g = 40; g <= 200; g += 40)
            for (int b = 40; b <= 200; b += 40) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
                targets.push_back(buf);
            }

    set_mix_stripes_allowed(false);
    size_t most_without = 0;
    for (const std::string &hex : targets) {
        ColorDecomposeRgb rgb;
        REQUIRE(color_decompose_hex_to_rgb(hex, rgb));
        most_without = std::max(most_without, recommend_from_physical_filaments(rgb, loaded, "", false).components.size());
    }
    CHECK(most_without <= 3);

    set_mix_stripes_allowed(true);
    size_t most_with = 0;
    for (const std::string &hex : targets) {
        ColorDecomposeRgb rgb;
        REQUIRE(color_decompose_hex_to_rgb(hex, rgb));
        most_with = std::max(most_with, recommend_from_physical_filaments(rgb, loaded, "", false).components.size());
    }
    CHECK(most_with == 4);

    // With sub-layers a mix is blended within a layer, so nothing is held back whatever the setting says.
    set_mix_stripes_allowed(false);
    size_t most_sublayer = 0;
    for (const std::string &hex : targets) {
        ColorDecomposeRgb rgb;
        REQUIRE(color_decompose_hex_to_rgb(hex, rgb));
        most_sublayer = std::max(most_sublayer, recommend_from_physical_filaments(rgb, loaded, "", true).components.size());
    }
    CHECK(most_sublayer == 4);
}
