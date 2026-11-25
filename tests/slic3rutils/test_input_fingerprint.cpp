#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "libslic3r/Model.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/Utils/InputFingerprint.hpp"

using namespace Slic3r;
namespace IF = InputFingerprint;

namespace {
bool has(const std::vector<std::string> &lines, const std::string &line) { return std::find(lines.begin(), lines.end(), line) != lines.end(); }
} // namespace

TEST_CASE("The fingerprint follows what changes the slice and nothing else", "[InputFingerprint]")
{
    Model        model;
    ModelObject *object = model.add_object();
    object->name        = "cube";
    object->add_volume(TriangleMesh(its_make_cube(10., 10., 10.)));
    object->add_instance();
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    const IF::PlateObjects plate = {{object, {0}}};

    const std::string base = IF::canonical(config, plate, 1);
    CHECK(base.rfind("fingerprint = nia-input-1\nplate = 1\n", 0) == 0);
    CHECK(base == IF::canonical(config, plate, 1)); // the same inputs give the same text
    CHECK(IF::sha256_hex(base).size() == 64);

    // A print host or a preset's name changes no toolpath: same fingerprint.
    DynamicPrintConfig renamed = config;
    renamed.set_key_value("print_host", new ConfigOptionString("192.168.1.5"));
    renamed.set_key_value("print_settings_id", new ConfigOptionString("another name"));
    CHECK(IF::canonical(renamed, plate, 1) == base);
    CHECK(IF::volatile_key("printhost_apikey"));
    CHECK(IF::volatile_key("flashforge_serial_number"));
    CHECK(IF::volatile_key("printhost_password"));
    CHECK_FALSE(IF::volatile_key("layer_height"));

    // A setting that does is named with both values.
    DynamicPrintConfig finer = config;
    finer.set_key_value("layer_height", new ConfigOptionFloat(0.12));
    const auto setting = IF::differences(base, IF::canonical(finer, plate, 1));
    CHECK(setting == std::vector<std::string>{"config layer_height: 0.2 -> 0.12"});

    // Moving the object changes its placement; the mesh is the same.
    object->instances[0]->set_offset(Vec3d(30., 0., 0.));
    const auto moved = IF::differences(base, IF::canonical(config, plate, 1));
    CHECK(has(moved, "object 0 instance 0 placement: changed"));
    CHECK(moved.size() == 1);

    // Another plate, or a second object, is named too.
    CHECK(has(IF::differences(base, IF::canonical(config, plate, 2)), "plate: 1 -> 2"));
    ModelObject *second = model.add_object();
    second->name        = "second";
    second->add_volume(TriangleMesh(its_make_cube(5., 5., 5.)));
    second->add_instance();
    const auto added = IF::differences(IF::canonical(config, plate, 1), IF::canonical(config, {{object, {0}}, {second, {0}}}, 1));
    CHECK(has(added, "object 1 name: added"));
    CHECK(has(added, "object 1 volume 0 mesh: added"));
}
