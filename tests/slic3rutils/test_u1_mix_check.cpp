#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>
#include <vector>

#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/U1MixCheck.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {
// Four filaments and two mixed ones behind them: 5 is filaments 1 and 3 at 70 and 30 in a hundred, 6 a gradient
// of filaments 2 and 4 from 10 to 90 in a hundred.
DynamicPrintConfig project()
{
    DynamicPrintConfig config;
    config.set_key_value("filament_is_mixed", new ConfigOptionBools{false, false, false, false, true, true});
    config.set_key_value("filament_mixed_components", new ConfigOptionStrings{"", "", "", "", "1,3", "2,4"});
    config.set_key_value("filament_mixed_sublayer_ratios", new ConfigOptionStrings{"", "", "", "", "0.7,0.3", "0.5,0.5"});
    config.set_key_value("filament_mixed_gradient", new ConfigOptionBools{false, false, false, false, false, true});
    config.set_key_value("filament_mixed_gradient_range", new ConfigOptionStrings{"", "", "", "", "", "0.10,0.90"});
    config.set_key_value("filament_mixed_gradient_curve", new ConfigOptionStrings{"", "", "", "", "", ""});
    return config;
}
} // namespace

TEST_CASE("The mixed filaments a plate prints with are read with their components and smallest share", "[U1MixCheck]")
{
    const DynamicPrintConfig config = project();

    SECTION("a plate that uses no mixed filament has none")
    {
        CHECK(U1MixCheck::mixes_used(config, {1, 2, 4}).empty());
    }
    SECTION("fixed shares")
    {
        const auto mixes = U1MixCheck::mixes_used(config, {1, 5, 5});
        REQUIRE(mixes.size() == 1);
        CHECK(mixes[0].filament == 5);
        CHECK(mixes[0].components == std::vector<int>{1, 3});
        CHECK_FALSE(mixes[0].gradient);
        CHECK_THAT(mixes[0].least_share, WithinAbs(0.3, 1e-9));
    }
    SECTION("a gradient: the smallest share of its whole run")
    {
        const auto mixes = U1MixCheck::mixes_used(config, {6});
        REQUIRE(mixes.size() == 1);
        CHECK(mixes[0].components == std::vector<int>{2, 4});
        CHECK(mixes[0].gradient);
        CHECK_THAT(mixes[0].least_share, WithinAbs(0.1, 1e-9));
    }
    SECTION("no shares given: each component the same")
    {
        DynamicPrintConfig bare = project();
        bare.set_key_value("filament_mixed_sublayer_ratios", new ConfigOptionStrings{"", "", "", "", "", ""});
        const auto mixes = U1MixCheck::mixes_used(bare, {5});
        REQUIRE(mixes.size() == 1);
        CHECK_THAT(mixes[0].least_share, WithinAbs(0.5, 1e-9));
    }
    SECTION("a mix left with one filament of the project is not listed")
    {
        DynamicPrintConfig broken = project();
        broken.set_key_value("filament_mixed_components", new ConfigOptionStrings{"", "", "", "", "1,0", "2,9"});
        CHECK(U1MixCheck::mixes_used(broken, {5, 6}).empty());
    }
    SECTION("a number that is no filament of the project is passed over")
    {
        CHECK(U1MixCheck::mixes_used(config, {0, -3, 7, 40}).empty());
    }
}

TEST_CASE("Two filaments of a mix on one toolhead are found, whatever else the map does", "[U1MixCheck]")
{
    const auto mixes = U1MixCheck::mixes_used(project(), {5, 6});
    REQUIRE(mixes.size() == 2);

    // Each filament on its own toolhead: nothing to say.
    CHECK(U1MixCheck::check(mixes, {0, 1, 2, 3, -1, -1}, false, 0.2, {}).empty());

    // Filaments 1 and 3 both on the first toolhead: mixed filament 5 cannot be mixed. 6 is as it was.
    const auto found = U1MixCheck::check(mixes, {0, 1, 0, 3, -1, -1}, false, 0.2, {});
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == U1MixCheck::Finding::Kind::SameToolhead);
    CHECK(found[0].filament == 5);
    CHECK(found[0].components == std::vector<int>{1, 3});
    CHECK(found[0].toolhead == 0);

    // Two filaments that are not mapped at all are not "on one toolhead".
    CHECK(U1MixCheck::check(mixes, {-1, 1, -1, 3, -1, -1}, false, 0.2, {}).empty());
    // A map shorter than the filaments: the ones it has no place for are not mapped.
    CHECK(U1MixCheck::check(mixes, {0}, false, 0.2, {}).empty());
}

TEST_CASE("A share of a layer thinner than the profile's thinnest layer is found only when layers are split", "[U1MixCheck]")
{
    const auto                mixes    = U1MixCheck::mixes_used(project(), {5, 6});
    const std::vector<int>    map      = {0, 1, 2, 3, -1, -1};
    const std::vector<double> thinnest = {0.08, 0.08, 0.08, 0.08};

    // Layers of 0.2 mm, set here: 30 in a hundred is 0.06 mm and 10 in a hundred 0.02 mm, both under 0.08 mm.
    const auto split = U1MixCheck::check(mixes, map, true, 0.2, thinnest);
    REQUIRE(split.size() == 2);
    CHECK(split[0].kind == U1MixCheck::Finding::Kind::ThinSublayer);
    CHECK(split[0].filament == 5);
    CHECK_THAT(split[0].sublayer, WithinAbs(0.06, 1e-9));
    CHECK_THAT(split[0].thinnest_allowed, WithinAbs(0.08, 1e-9));
    CHECK(split[1].filament == 6);
    CHECK_THAT(split[1].sublayer, WithinAbs(0.02, 1e-9));

    // Whole layers in turns: no line is thinner than a layer.
    CHECK(U1MixCheck::check(mixes, map, false, 0.2, thinnest).empty());
    // Layers of 0.3 mm: 30 in a hundred is 0.09 mm, which is allowed; the gradient's 0.03 mm is not.
    const auto thicker = U1MixCheck::check(mixes, map, true, 0.3, thinnest);
    REQUIRE(thicker.size() == 1);
    CHECK(thicker[0].filament == 6);
    // A profile that gives no thinnest layer says nothing.
    CHECK(U1MixCheck::check(mixes, map, true, 0.2, {}).empty());
    CHECK(U1MixCheck::check(mixes, map, true, 0.2, {0., 0., 0., 0.}).empty());
    // The largest of the toolheads a mix prints from counts: toolhead 3 allows no layer under 0.1 mm.
    const auto one_coarse = U1MixCheck::check(mixes, map, true, 0.3, {0.08, 0.08, 0.1, 0.08});
    REQUIRE(one_coarse.size() == 2);
    CHECK_THAT(one_coarse[0].thinnest_allowed, WithinAbs(0.1, 1e-9));
}
