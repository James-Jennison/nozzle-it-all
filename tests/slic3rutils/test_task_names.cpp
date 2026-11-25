#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/TaskNames.hpp"

using namespace Slic3r;

TEST_CASE("Every task leads somewhere real, under its own name", "[TaskNames]")
{
    std::set<std::string> ids, names;
    for (const TaskNames::Task &task : TaskNames::tasks()) {
        INFO(task.id);
        CHECK(ids.insert(task.id).second);
        CHECK(names.insert(task.name).second);
        CHECK(std::string(task.explanation).size() > 10);
        // A task leads either to settings or to a tool, never both or neither.
        CHECK((task.command != nullptr) != !task.settings.empty());
        for (const TaskNames::Setting &s : task.settings) {
            INFO(s.key);
            CHECK(print_config_def.get(s.key) != nullptr);
            CHECK((s.kind == 'p' || s.kind == 'f' || s.kind == 'm'));
        }
    }
    CHECK(names.count("Stop corners lifting") == 1);
    CHECK(names.count("Add a hole") == 1);
}
