#include <catch2/catch_test_macros.hpp>

#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/ImportedColours.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Semver.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_utils.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace Slic3r;

namespace {
ModelVolume *add_cube(Model &model)
{
    ModelObject *object = model.add_object();
    ModelVolume *volume = object->add_volume(make_cube(10., 10., 10.));
    object->add_instance();
    return volume;
}
} // namespace

TEST_CASE("A colour is read from the two ways a file writes it, and nothing else is taken for one", "[ImportedColours]")
{
    CHECK(normalized_colour("#ff8000") == "#FF8000");
    CHECK(normalized_colour("#FF8000cc") == "#FF8000");
    for (const char *text : {"", "ff8000", "#ff80", "#ff80zz", "#ff8000c", "#ff8000zz", "red"})
        CHECK(normalized_colour(text).empty());

    ImportedColours colours;
    CHECK(colours.index_of("#ff0000") == 0);
    CHECK(colours.index_of("#0000FFFF") == 1);
    CHECK(colours.index_of("#FF0000FF") == 0);
    CHECK(colours.index_of("blue") == -1);
    CHECK(colours.colours == std::vector<std::string>{"#FF0000", "#0000FF"});
}

TEST_CASE("The nearest filament is the one closest in colour, among those that have a colour", "[ImportedColours]")
{
    const std::vector<std::string> filaments = {"#FFFFFF", "#101010", "", "#E01010", "#1010D0"};
    CHECK(nearest_filament("#FF0000", filaments) == 3);
    CHECK(nearest_filament("#0000FF", filaments) == 4);
    CHECK(nearest_filament("#F0F0F0", filaments) == 0);
    CHECK(nearest_filament("#000000", filaments) == 1);
    CHECK(nearest_filament("#FF0000", {}) == -1);
    CHECK(nearest_filament("#FF0000", {"", "none"}) == -1);
    CHECK(nearest_filament("not a colour", filaments) == -1);
}

TEST_CASE("Whole parts get the filament chosen for their colour, and a colour left alone changes nothing", "[ImportedColours]")
{
    Model        model;
    ModelVolume *red  = add_cube(model);
    ModelVolume *blue = add_cube(model);
    ModelVolume *grey = add_cube(model);
    ImportedColours colours;
    colours.parts.push_back({0, 0, colours.index_of("#FF0000"), {}});
    colours.parts.push_back({1, 0, colours.index_of("#0000FF"), {}});
    colours.parts.push_back({2, 0, colours.index_of("#808080"), {}});
    // A part that is not there, and a colour that is not in the list, are passed over.
    colours.parts.push_back({7, 0, 0, {}});
    colours.parts.push_back({0, 3, 0, {}});

    CHECK(apply_imported_colours(model, colours, {3, 2, 0}, 4) == 2);
    CHECK(red->config.extruder() == 3);
    CHECK(blue->config.extruder() == 2);
    CHECK_FALSE(grey->config.has("extruder"));
    CHECK(model.objects[0]->config.extruder() == 3);
    CHECK(model.objects[1]->config.extruder() == 2);
    CHECK_FALSE(model.objects[2]->config.has("extruder"));
    for (const ModelVolume *volume : {red, blue, grey})
        CHECK(volume->mmu_segmentation_facets.empty());

    const auto uses = colours.uses();
    REQUIRE(uses.size() == 3);
    CHECK(uses[0].parts == 3);
    CHECK(uses[1].parts == 1);
    CHECK(uses[0].faces == 0);
}

TEST_CASE("A part whose triangles are coloured prints from the filament most of them have, with paint on the others", "[ImportedColours]")
{
    Model        model;
    ModelVolume *cube  = add_cube(model);
    const size_t faces = cube->mesh().its.indices.size();
    REQUIRE(faces == 12);
    ImportedColours colours;
    const int       green = colours.index_of("#00FF00"), yellow = colours.index_of("#FFFF00");
    ImportedColours::Part part{0, 0, -1, std::vector<int>(faces, green)};
    for (size_t i = 0; i < 4; ++i)
        part.face_colours[i] = yellow;
    colours.parts.push_back(part);

    SECTION("both colours given a filament")
    {
        CHECK(apply_imported_colours(model, colours, {2, 4}, 4) == 1);
        CHECK(cube->config.extruder() == 2); // eight green triangles against four yellow
        CHECK_FALSE(cube->mmu_segmentation_facets.empty());
        // The four yellow triangles, and only they, carry paint.
        size_t painted = 0;
        for (size_t i = 0; i < faces; ++i)
            if (!cube->mmu_segmentation_facets.get_triangle_as_string(int(i)).empty()) {
                ++painted;
                CHECK(i < 4);
            }
        CHECK(painted == 4);
        CHECK(model.objects[0]->config.extruder() == 2);
        // Read back the way the slicer reads paint: four triangles of filament 4 and none of any other.
        CHECK(cube->mmu_segmentation_facets.get_facets(*cube, EnforcerBlockerType::Extruder4).indices.size() == 4);
        CHECK(cube->mmu_segmentation_facets.get_facets(*cube, EnforcerBlockerType::Extruder2).indices.empty());
        CHECK(cube->mmu_segmentation_facets.get_facets(*cube, EnforcerBlockerType::Extruder3).indices.empty());
    }
    SECTION("a filament the project has not got leaves its colour alone")
    {
        // Two filaments in the project: yellow's filament 4 is not one of them, so only green is made of anything.
        CHECK(apply_imported_colours(model, colours, {2, 4}, 2) == 1);
        CHECK(cube->config.extruder() == 2);
        CHECK(cube->mmu_segmentation_facets.empty());
    }
    SECTION("both colours given the same filament: no paint is needed")
    {
        CHECK(apply_imported_colours(model, colours, {3, 3}, 4) == 1);
        CHECK(cube->config.extruder() == 3);
        CHECK(cube->mmu_segmentation_facets.empty());
    }
    SECTION("no colour given a filament: the part is left as it is")
    {
        CHECK(apply_imported_colours(model, colours, {0, 0}, 4) == 0);
        CHECK_FALSE(cube->config.has("extruder"));
        CHECK(cube->mmu_segmentation_facets.empty());
    }
    SECTION("colours read for another mesh are not put on this one")
    {
        colours.parts[0].face_colours.pop_back();
        CHECK(apply_imported_colours(model, colours, {2, 4}, 4) == 0);
        CHECK_FALSE(cube->config.has("extruder"));
        CHECK(cube->mmu_segmentation_facets.empty());
    }
}

TEST_CASE("Objects made into one object keep each part's colour, also with several parts and an object placed twice", "[ImportedColours]")
{
    // first: one part, placed once. second: two parts, placed twice. third: one part, never placed.
    Model model;
    for (const char *name : {"first", "second", "third"}) {
        ModelObject *object = model.add_object();
        object->name        = name;
        object->add_volume(make_cube(10., 10., 10.));
    }
    model.objects[0]->add_instance();
    model.objects[1]->add_volume(make_cube(5., 5., 5.));
    model.objects[1]->add_instance();
    model.objects[1]->add_instance();

    ImportedColours colours;
    colours.colours = {"#FF0000", "#00FF00", "#0000FF", "#FFFF00"};
    const auto part = [&](int object_idx, int volume_idx, int colour) {
        ImportedColours::Part p;
        p.object_idx = object_idx;
        p.volume_idx = volume_idx;
        p.colour     = colour;
        colours.parts.push_back(p);
    };
    part(0, 0, 0); // first: red
    part(1, 0, 1); // second, its first part: green
    part(1, 1, 3); // second, its second part: yellow
    part(2, 0, 2); // third: blue
    colours.filaments_by_order = {{0, 1}, {1, 2}};

    colours.parts_of_object = {1, 2, 1};
    REQUIRE(colours.fits(model));
    colours.objects_become_one(model);
    CHECK_FALSE(colours.fits(model)); // counted for the one object, which is not made yet
    model.convert_multipart_object(4);
    REQUIRE(model.objects.size() == 1);
    // What Model::convert_multipart_object() made is what objects_become_one() counted on.
    REQUIRE(colours.fits(model));
    REQUIRE(model.objects[0]->volumes.size() == 6);
    CHECK(colours.filaments_by_order.empty());

    // red to filament 4, green to 2, blue to 3, yellow to 1
    CHECK(apply_imported_colours(model, colours, {4, 2, 3, 1}, 4) == 6);
    const ModelVolumePtrs &parts = model.objects[0]->volumes;
    const auto of = [&](size_t i) { return parts[i]->config.opt_int("extruder"); };
    // Each part by its size as well as its place: the small cube is the second object's second part.
    const auto small = [&](size_t i) { return its_volume(parts[i]->mesh().its) < 200.f; };
    CHECK(of(0) == 4);
    CHECK(of(1) == 2);
    CHECK(of(2) == 2);
    CHECK(small(3));
    CHECK(small(4));
    CHECK(of(3) == 1);
    CHECK(of(4) == 1);
    CHECK_FALSE(small(5));
    CHECK(of(5) == 3);
}

TEST_CASE("Colours follow their objects when an object is removed, and are not put on a model of another shape", "[ImportedColours]")
{
    Model model;
    for (const char *name : {"first", "second", "third"}) {
        ModelObject *object = model.add_object();
        object->name        = name;
        object->add_volume(make_cube(10., 10., 10.));
        object->add_instance();
    }
    ImportedColours colours;
    colours.colours = {"#FF0000", "#00FF00", "#0000FF"};
    for (int o = 0; o < 3; ++o) {
        ImportedColours::Part part;
        part.object_idx = o;
        part.volume_idx = 0;
        part.colour     = o;
        colours.parts.push_back(part);
    }
    colours.parts_of_object    = {1, 1, 1};
    colours.filaments_by_order = {{0, 1}, {1, 2}, {2, 3}};
    REQUIRE(colours.fits(model));

    // The second object goes, as an object of no volume does at import.
    const std::vector<const ModelObject *> before(model.objects.begin(), model.objects.end());
    model.delete_object(size_t(1));
    CHECK_FALSE(colours.fits(model));
    colours.objects_were_removed(before, model);
    REQUIRE(colours.fits(model));
    REQUIRE(colours.parts.size() == 2);
    CHECK(colours.filaments_by_order == std::vector<std::pair<int, int>>{{0, 1}, {1, 3}});

    // Green, which only the removed object had, is not listed any more.
    CHECK(colours.colours == std::vector<std::string>{"#FF0000", "#0000FF"});
    // red to filament 2, blue to 4: the third object, now second, is still the blue one.
    CHECK(apply_imported_colours(model, colours, {2, 4}, 4) == 2);
    CHECK(model.objects[0]->name == "first");
    CHECK(model.objects[0]->volumes[0]->config.opt_int("extruder") == 2);
    CHECK(model.objects[1]->name == "third");
    CHECK(model.objects[1]->volumes[0]->config.opt_int("extruder") == 4);

    // A part more on an object: the colours no longer fit.
    model.objects[0]->add_volume(make_cube(5., 5., 5.));
    CHECK_FALSE(colours.fits(model));
}

namespace {
// Reads a fixture the way the app's import reads a 3MF.
void read_fixture(const char *name, Model &model, bool &is_bbl_3mf)
{
    const std::string         path = std::string(TEST_DATA_DIR) + "/" + name;
    DynamicPrintConfig        config;
    ConfigSubstitutionContext ctxt{ForwardCompatibilitySubstitutionRule::Enable};
    PlateDataPtrs             plates;
    std::vector<Preset *>     project_presets;
    bool                      is_orca_3mf = false;
    Semver                    file_version;
    REQUIRE(load_bbs_3mf(path.c_str(), &config, &ctxt, &model, &plates, &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(plates);
}
} // namespace

TEST_CASE("A colour reference that is not a number names no colour", "[ImportedColours][3mf]")
{
    ScopedTemporaryDir backup_dir("imported_colours_malformed");
    Model              model;
    model.set_backup_path(backup_dir.string());
    bool is_bbl_3mf = false;
    read_fixture("other-program-malformed-colours.3mf", model, is_bbl_3mf);
    CHECK_FALSE(is_bbl_3mf);
    REQUIRE(model.objects.size() == 2);
    REQUIRE(model.imported_colours);
    const ImportedColours &colours = *model.imported_colours;

    std::map<std::string, const ImportedColours::Part *> by_name;
    for (const ImportedColours::Part &part : colours.parts)
        by_name[model.objects[part.object_idx]->name] = &part;
    REQUIRE(by_name.count("red cube") == 1);
    REQUIRE(by_name.count("no place") == 1);
    CHECK(colours.colours[by_name["red cube"]->colour] == "#FF0000");

    // The cube whose place in the group is "x" has no colour as a whole: it is not read as the group's first colour.
    const ImportedColours::Part &odd = *by_name["no place"];
    CHECK(odd.colour == -1);
    // Of its triangles, the two that name green have it (one through the object's group); the three whose group or
    // place is not a number ("abc", "zz", "-1") have none, and neither have the triangles that name nothing.
    REQUIRE(odd.face_colours.size() == 12);
    for (size_t i = 0; i < 12; ++i) {
        INFO("triangle " << i);
        if (i == 0 || i == 4)
            REQUIRE(odd.face_colours[i] >= 0);
        else
            CHECK(odd.face_colours[i] == -1);
    }
    CHECK(colours.colours[odd.face_colours[0]] == "#00FF00");
    CHECK(colours.colours[odd.face_colours[4]] == "#00FF00");
    // Red and green are all the colours the file names.
    CHECK(colours.colours.size() == 2);
}

TEST_CASE("A 3MF from another program is numbered as always and hands its colours over with the numbers to take back", "[ImportedColours][3mf]")
{
    const std::string  path = std::string(TEST_DATA_DIR) + "/other-program-colours.3mf";
    ScopedTemporaryDir backup_dir("imported_colours");
    Model              model;
    model.set_backup_path(backup_dir.string());
    DynamicPrintConfig        config;
    ConfigSubstitutionContext ctxt{ForwardCompatibilitySubstitutionRule::Enable};
    PlateDataPtrs             plates;
    std::vector<Preset *>     project_presets;
    bool                      is_bbl_3mf = false, is_orca_3mf = false;
    Semver                    file_version;
    REQUIRE(load_bbs_3mf(path.c_str(), &config, &ctxt, &model, &plates, &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(plates);
    CHECK_FALSE(is_bbl_3mf);
    REQUIRE(model.objects.size() == 3);
    for (const ModelObject *object : model.objects) {
        INFO(object->name);
        // As every caller has always got them: numbered by the order of the file's colour groups, 1 where there is none.
        CHECK(object->config.opt_int("extruder") == (object->name == "blue cube" ? 2 : 1));
        for (const ModelVolume *volume : object->volumes) {
            CHECK_FALSE(volume->config.has("extruder"));
            CHECK(volume->mmu_segmentation_facets.empty());
        }
    }

    REQUIRE(model.imported_colours);
    const ImportedColours &colours = *model.imported_colours;
    CHECK(colours.fits(model));
    CHECK(colours.parts_of_object == std::vector<int>{1, 1, 1});
    // The file's four colours; which is met first depends on the order the objects are built in.
    CHECK(colours.colours.size() == 4);
    REQUIRE(colours.parts.size() == 3);
    std::map<std::string, const ImportedColours::Part *> by_name;
    for (const ImportedColours::Part &part : colours.parts)
        by_name[model.objects[part.object_idx]->name] = &part;
    REQUIRE(by_name.count("red cube") == 1);
    REQUIRE(by_name.count("blue cube") == 1);
    REQUIRE(by_name.count("two-colour cube") == 1);
    CHECK(colours.colours[by_name["red cube"]->colour] == "#FF0000");
    CHECK(by_name["red cube"]->face_colours.empty());
    CHECK(colours.colours[by_name["blue cube"]->colour] == "#0000FF");
    const ImportedColours::Part &two = *by_name["two-colour cube"];
    CHECK(two.colour == -1);
    REQUIRE(two.face_colours.size() == 12);
    for (size_t i = 0; i < 12; ++i)
        CHECK(colours.colours[two.face_colours[i]] == (i % 2 == 0 ? "#00FF00" : "#FFFF00"));

    // The numbers given by order are kept beside the colours, and a caller that shows the colours first takes them
    // back: the blue cube, numbered 2 by its colour group, prints from filament 1 again like the others.
    REQUIRE(colours.filaments_by_order.size() == 2);
    ImportedColours taken = colours;
    CHECK(take_back_filaments_by_order(model, taken) == 1);
    CHECK(taken.filaments_by_order.empty());
    for (const ModelObject *object : model.objects) {
        INFO(object->name);
        CHECK(object->config.opt_int("extruder") == 1);
        for (const ModelVolume *volume : object->volumes)
            CHECK(volume->mmu_segmentation_facets.empty());
    }
    // An object whose number was changed in between is not touched.
    model.objects[0]->config.set("extruder", 3);
    ImportedColours again = colours;
    CHECK(take_back_filaments_by_order(model, again) == 0);
    CHECK(model.objects[0]->config.opt_int("extruder") == 3);
}
