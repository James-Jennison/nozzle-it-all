#include <catch2/catch_test_macros.hpp>

#include <string>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include "slic3r/Utils/ProjectVersions.hpp"

using namespace Slic3r;
namespace fs = boost::filesystem;

TEST_CASE("Versions of a project are kept apart from it and listed in order", "[ProjectVersions]")
{
    const fs::path data = fs::temp_directory_path() / fs::unique_path("versions-test-%%%%-%%%%");
    const std::string a = ProjectVersions::folder(data.string(), "/p/one.3mf", "one");
    CHECK(a == ProjectVersions::folder(data.string(), "/p/one.3mf", "other name")); // keyed by the path
    CHECK(a != ProjectVersions::folder(data.string(), "/p/two.3mf", "one"));
    CHECK(ProjectVersions::folder(data.string(), "", "one") != ProjectVersions::folder(data.string(), "", "two"));
    CHECK(ProjectVersions::load(a).empty());

    auto write = [](const std::string &path, const std::string &text) { boost::nowide::ofstream(path, std::ios::binary) << text; };
    const std::string first = ProjectVersions::new_copy_path(a);
    write(first, "first copy");
    const auto v1 = ProjectVersions::keep(a, first, "saved", "Saved", "/p/one.3mf", 1000);
    REQUIRE_FALSE(v1.id.empty());
    CHECK_FALSE(fs::exists(first)); // taken in
    CHECK(fs::exists(fs::path(a) / v1.file));
    CHECK(v1.sha256.size() == 64);

    const std::string second = ProjectVersions::new_copy_path(a);
    write(second, "second copy");
    const auto v2 = ProjectVersions::keep(a, second, "sent", "Sent to U1", "/p/one.3mf", 2000);
    const auto all = ProjectVersions::load(a);
    REQUIRE(all.size() == 2);
    CHECK(all[0].id == v1.id);
    CHECK(all[1].id == v2.id);
    CHECK(all[1].kind == "sent");
    CHECK(all[1].label == "Sent to U1");
    CHECK(all[1].created_ms == 2000);
    CHECK(all[0].sha256 != all[1].sha256);

    // Nothing is kept from an empty or missing copy.
    const std::string empty = ProjectVersions::new_copy_path(a);
    write(empty, "");
    CHECK(ProjectVersions::keep(a, empty, "named", "x", "", 3000).id.empty());
    CHECK(ProjectVersions::keep(a, (fs::path(a) / "missing.3mf").string(), "named", "x", "", 3000).id.empty());
    CHECK(ProjectVersions::load(a).size() == 2);

    fs::remove_all(data);
}
