#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/SettingOverrides.hpp"

using namespace Slic3r;

namespace {
const std::vector<std::string> k_keys = {"wall_loops", "sparse_infill_density", "enable_support", "outer_wall_speed"};

const SettingOverride* find(const std::vector<SettingOverride>& list, const std::string& opt_id)
{
    for (const SettingOverride& o : list)
        if (o.opt_id == opt_id)
            return &o;
    return nullptr;
}
} // namespace

TEST_CASE("An object's own settings are listed, each falling back to the process", "[SettingOverrides]")
{
    DynamicPrintConfig object;
    object.set_key_value("wall_loops", new ConfigOptionInt(4));
    object.set_key_value("sparse_infill_density", new ConfigOptionPercent(40));

    const auto list = list_setting_overrides({&object}, k_keys, nullptr);
    REQUIRE(list.size() == 2);
    // Sorted by opt_id.
    CHECK(list[0].opt_id == "sparse_infill_density");
    CHECK(list[1].opt_id == "wall_loops");
    for (const SettingOverride& o : list) {
        CHECK_FALSE(o.inherited_from_object);
        CHECK_FALSE(o.differs_in_selection);
    }
}

TEST_CASE("A selection that sets nothing lists nothing", "[SettingOverrides]")
{
    DynamicPrintConfig object;
    CHECK(list_setting_overrides({&object}, k_keys, nullptr).empty());
}

TEST_CASE("A key the kind of selection cannot set is left out", "[SettingOverrides]")
{
    DynamicPrintConfig range;
    range.set_key_value("wall_loops", new ConfigOptionInt(3));
    range.set_key_value("layer_height", new ConfigOptionFloat(0.12));

    const auto list = list_setting_overrides({&range}, k_keys, nullptr);
    REQUIRE(list.size() == 1);
    CHECK(list[0].opt_id == "wall_loops");
}

TEST_CASE("A part's setting falls back to its object where the object sets it too", "[SettingOverrides]")
{
    DynamicPrintConfig object;
    object.set_key_value("wall_loops", new ConfigOptionInt(4));
    DynamicPrintConfig part;
    part.set_key_value("wall_loops", new ConfigOptionInt(6));
    part.set_key_value("enable_support", new ConfigOptionBool(true));

    const auto list = list_setting_overrides({&part}, k_keys, &object);
    REQUIRE(list.size() == 2);
    REQUIRE(find(list, "wall_loops") != nullptr);
    CHECK(find(list, "wall_loops")->inherited_from_object);
    REQUIRE(find(list, "enable_support") != nullptr);
    CHECK_FALSE(find(list, "enable_support")->inherited_from_object);
}

TEST_CASE("With several selected, a setting not the same in all of them is marked", "[SettingOverrides]")
{
    DynamicPrintConfig a, b, c;
    a.set_key_value("wall_loops", new ConfigOptionInt(4));
    b.set_key_value("wall_loops", new ConfigOptionInt(4));
    c.set_key_value("wall_loops", new ConfigOptionInt(4));
    a.set_key_value("sparse_infill_density", new ConfigOptionPercent(40));
    b.set_key_value("sparse_infill_density", new ConfigOptionPercent(25));
    c.set_key_value("sparse_infill_density", new ConfigOptionPercent(40));
    a.set_key_value("enable_support", new ConfigOptionBool(true)); // only in one

    const auto list = list_setting_overrides({&a, &b, &c}, k_keys, nullptr);
    REQUIRE(list.size() == 3);
    CHECK_FALSE(find(list, "wall_loops")->differs_in_selection);
    CHECK(find(list, "sparse_infill_density")->differs_in_selection);
    CHECK(find(list, "enable_support")->differs_in_selection);
}

TEST_CASE("Of a per-variant setting only the elements that are set are listed", "[SettingOverrides]")
{
    DynamicPrintConfig object;
    object.set_key_value("outer_wall_speed", new ConfigOptionFloatsNullable({ConfigOptionFloatsNullable::nil_value(), 80.}));
    DynamicPrintConfig part;
    part.set_key_value("outer_wall_speed", new ConfigOptionFloatsNullable({55., 60.}));

    const auto of_object = list_setting_overrides({&object}, k_keys, nullptr);
    REQUIRE(of_object.size() == 1);
    CHECK(of_object[0].opt_id == "outer_wall_speed#1");

    const auto of_part = list_setting_overrides({&part}, k_keys, &object);
    REQUIRE(of_part.size() == 2);
    // Element 0 is nil in the object, so the part's falls back to the process; element 1 to the object.
    CHECK_FALSE(find(of_part, "outer_wall_speed#0")->inherited_from_object);
    CHECK(find(of_part, "outer_wall_speed#1")->inherited_from_object);

    DynamicPrintConfig other;
    other.set_key_value("outer_wall_speed", new ConfigOptionFloatsNullable({55., 70.}));
    const auto of_two = list_setting_overrides({&part, &other}, k_keys, nullptr);
    REQUIRE(of_two.size() == 2);
    CHECK_FALSE(find(of_two, "outer_wall_speed#0")->differs_in_selection);
    CHECK(find(of_two, "outer_wall_speed#1")->differs_in_selection);
}

TEST_CASE("An element the object's setting has no place for falls back to the process", "[SettingOverrides]")
{
    // A project made for another printer can hold more per-variant values on a part than on its object.
    DynamicPrintConfig object;
    object.set_key_value("outer_wall_speed", new ConfigOptionFloatsNullable({80.}));
    DynamicPrintConfig part;
    part.set_key_value("outer_wall_speed", new ConfigOptionFloatsNullable({55., ConfigOptionFloatsNullable::nil_value(), 60.}));

    const auto list = list_setting_overrides({&part}, k_keys, &object);
    REQUIRE(list.size() == 2);
    CHECK(find(list, "outer_wall_speed#0")->inherited_from_object);
    REQUIRE(find(list, "outer_wall_speed#2") != nullptr);
    CHECK_FALSE(find(list, "outer_wall_speed#2")->inherited_from_object);

    // Two parts of unequal length: the element only one of them holds is not the same in both.
    DynamicPrintConfig shorter;
    shorter.set_key_value("outer_wall_speed", new ConfigOptionFloatsNullable({55.}));
    const auto of_two = list_setting_overrides({&shorter, &part}, k_keys, nullptr);
    REQUIRE(of_two.size() == 2);
    CHECK_FALSE(find(of_two, "outer_wall_speed#0")->differs_in_selection);
    CHECK(find(of_two, "outer_wall_speed#2")->differs_in_selection);
}
