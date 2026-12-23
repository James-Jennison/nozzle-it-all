#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include "libslic3r/Geometry.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/Utils/Printability.hpp"

using namespace Slic3r;
using PK = Printability::Kind;
using Catch::Matchers::WithinAbs;

namespace {
Printability::Object box(double x, double y, double z, Vec3d at, double tilt_deg = 0.)
{
    TriangleMesh mesh(its_make_cube(x, y, z)); // corner at the origin
    if (tilt_deg != 0.)
        mesh.transform(Geometry::assemble_transform(Vec3d::Zero(), Vec3d(tilt_deg * M_PI / 180., 0., 0.)));
    mesh.translate(at.cast<float>());
    return {"box", mesh.its};
}
size_t count_of(const std::vector<Printability::Finding> &f, PK kind) { return std::count_if(f.begin(), f.end(), [kind](const auto &x) { return x.kind == kind; }); }
Printability::Limits bed()
{
    Printability::Limits l;
    l.bed    = BoundingBoxf(Vec2d(0., 0.), Vec2d(250., 250.));
    l.height = 250.;
    return l;
}
} // namespace

TEST_CASE("A plain cube on the bed raises nothing", "[Printability]")
{
    CHECK(Printability::check({box(20., 20., 20., Vec3d(50., 50., 0.))}, bed()).empty());
}

TEST_CASE("Each kind of likely problem is found from the shape", "[Printability]")
{
    // A slab lifted off the bed: its underside is a bridge (or needs support) over 400 mm².
    auto lifted = Printability::check({box(20., 20., 5., Vec3d(50., 50., 10.))}, bed());
    REQUIRE(count_of(lifted, PK::Bridge) == 1);
    CHECK_THAT(lifted.front().amount, WithinAbs(400., 1.));

    // Tilted 30 degrees and lifted, the underside leans out past 45 degrees from vertical: an overhang.
    CHECK(count_of(Printability::check({box(20., 20., 20., Vec3d(50., 50., 15.), 30.)}, bed()), PK::Overhang) == 1);

    // A standing sheet 0.5 mm thick: thinner than two 0.4 mm lines.
    const auto sheet = Printability::check({box(30., 0.5, 30., Vec3d(50., 50., 0.))}, bed());
    REQUIRE(count_of(sheet, PK::ThinWall) == 1);
    const auto thin = *std::find_if(sheet.begin(), sheet.end(), [](const auto &x) { return x.kind == PK::ThinWall; });
    CHECK_THAT(thin.other, WithinAbs(0.5, 0.01));

    // A pillar 5 mm across and 60 mm tall stands on 25 mm².
    const auto pillar = Printability::check({box(5., 5., 60., Vec3d(50., 50., 0.))}, bed());
    REQUIRE(count_of(pillar, PK::Adhesion) == 1);

    // Off the bed, too tall, and two parts 1 mm apart.
    CHECK(count_of(Printability::check({box(20., 20., 20., Vec3d(240., 50., 0.))}, bed()), PK::OffBed) == 1);
    CHECK(count_of(Printability::check({box(20., 20., 260., Vec3d(50., 50., 0.))}, bed()), PK::TooTall) == 1);
    const auto close = Printability::check({box(20., 20., 20., Vec3d(50., 50., 0.)), box(20., 20., 20., Vec3d(71., 50., 0.))}, bed());
    REQUIRE(count_of(close, PK::TooClose) == 1);
    CHECK_THAT(close.front().amount, WithinAbs(1., 1e-6));
}

#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/PrintGoalDialog.hpp"

TEST_CASE("A print goal proposes only the settings it would change, from the values now", "[Printability]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_key_value("wall_loops", new ConfigOptionInt(2));
    config.set_key_value("sparse_infill_density", new ConfigOptionPercent(15));
    config.set_key_value("top_shell_layers", new ConfigOptionInt(4));
    config.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    config.set_key_value("nozzle_diameter", new ConfigOptionFloats({0.4}));

    using C = GUI::PrintGoalDialog::Change;
    auto find = [](const std::vector<C> &changes, const std::string &key) {
        const auto it = std::find_if(changes.begin(), changes.end(), [&](const C &c) { return c.key == key; });
        return it == changes.end() ? std::string("-") : it->now + " -> " + it->proposed;
    };
    const auto stronger = GUI::goal_changes("stronger", config);
    CHECK(find(stronger, "wall_loops") == "2 -> 4");
    CHECK(find(stronger, "sparse_infill_density") == "15% -> 40%");
    CHECK(find(stronger, "top_shell_layers") == "4 -> 5");
    const auto faster = GUI::goal_changes("faster", config);
    CHECK(find(faster, "layer_height") == "0.2 -> 0.28");
    CHECK(find(faster, "sparse_infill_density") == "15% -> 10%");
    const auto waste = GUI::goal_changes("less_waste", config);
    CHECK(find(waste, "wall_loops") == "-"); // already two walls: not proposed
    CHECK(find(waste, "sparse_infill_density") == "15% -> 8%");
    CHECK(GUI::goal_changes("none such", config).empty());
}

TEST_CASE("Support notes: off while needed, and organic with adaptive layers", "[Printability]")
{
    using N = Printability::SupportNote;
    Printability::SupportFacts f;
    CHECK(Printability::support_notes(f).empty());                       // nothing needs support
    f.needs = true;
    CHECK(Printability::support_notes(f) == std::vector<N>{N::Off});     // needed and off
    f.on = true;
    CHECK(Printability::support_notes(f).empty());                       // needed and on
    f.variable_layers = true;
    f.style           = "organic";
    CHECK(Printability::support_notes(f) == std::vector<N>{N::OrganicWithVariableLayers});
    f.style = "tree_slim";
    CHECK(Printability::support_notes(f).empty());
    f.on = false;
    f.style = "organic";
    CHECK(Printability::support_notes(f) == std::vector<N>{N::Off});     // organic does not matter while off
}

TEST_CASE("The figurine supports goal turns on plate-only supports, tree-slim with adaptive layers", "[Printability]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_key_value("enable_support", new ConfigOptionBool(false));
    config.set_key_value("support_on_build_plate_only", new ConfigOptionBool(false));
    config.set_key_value("support_style", new ConfigOptionEnum<SupportMaterialStyle>(smsTreeOrganic));
    using C = GUI::PrintGoalDialog::Change;
    auto find = [](const std::vector<C> &changes, const std::string &key) {
        const auto it = std::find_if(changes.begin(), changes.end(), [&](const C &c) { return c.key == key; });
        return it == changes.end() ? std::string("-") : it->now + " -> " + it->proposed;
    };
    const auto fixed = GUI::goal_changes("figure_supports", config);
    CHECK(find(fixed, "enable_support") == "0 -> 1");
    CHECK(find(fixed, "support_on_build_plate_only") == "0 -> 1");
    CHECK(find(fixed, "support_style") == "-");
    const auto adaptive = GUI::goal_changes("figure_supports", config, true);
    CHECK(find(adaptive, "support_style") == "organic -> tree_slim");
    config.set_key_value("enable_support", new ConfigOptionBool(true));
    config.set_key_value("support_on_build_plate_only", new ConfigOptionBool(true));
    CHECK(GUI::goal_changes("figure_supports", config).empty());          // already as the goal wants
}

TEST_CASE("A bottom that curves away from the bed is found; a flat one is not", "[Printability]")
{
    CHECK(count_of(Printability::check({box(40., 40., 20., Vec3d(50., 50., 0.))}, bed()), PK::UnevenBottom) == 0);
    TriangleMesh ball(its_make_sphere(20., PI / 30.));
    ball.translate(Vec3f(100.f, 100.f, 20.f)); // resting on the bed
    const auto found = Printability::check({{"ball", ball.its}}, bed());
    REQUIRE(count_of(found, PK::UnevenBottom) == 1);
    const auto it = std::find_if(found.begin(), found.end(), [](const auto &x) { return x.kind == PK::UnevenBottom; });
    CHECK(it->amount < 0.8 * it->other);
}

TEST_CASE("A surface with a missing face or faces joined wrongly is reported; a closed cube is not", "[Printability]")
{
    Printability::Object open = box(20., 20., 20., Vec3d(50., 50., 0.));
    CHECK(count_of(Printability::check({open}, bed()), PK::OpenEdges) == 0);
    open.mesh.indices.pop_back(); // one triangle of the cube gone: three of its edges now have one face
    const auto found = Printability::check({open}, bed());
    REQUIRE(count_of(found, PK::OpenEdges) == 1);
    const auto it = std::find_if(found.begin(), found.end(), [](const auto &x) { return x.kind == PK::OpenEdges; });
    CHECK(it->amount == 3.);
    CHECK(it->other == 0.);
}
