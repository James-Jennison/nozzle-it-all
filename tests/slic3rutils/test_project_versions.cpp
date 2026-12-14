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

TEST_CASE("Only the newest saved copies are kept, and sent ones are never removed", "[ProjectVersions]")
{
    const fs::path    data = fs::temp_directory_path() / fs::unique_path("versions-keep-%%%%-%%%%");
    const std::string a    = ProjectVersions::folder(data.string(), "/p/many.3mf", "many");
    auto              keep = [&](const std::string &kind, long long ms) {
        const std::string copy = ProjectVersions::new_copy_path(a);
        boost::nowide::ofstream(copy, std::ios::binary) << kind << ms;
        return ProjectVersions::keep(a, copy, kind, kind, "/p/many.3mf", ms);
    };
    const auto sent = keep("sent", 1);
    const auto first_saved = keep("saved", 2);
    for (long long ms = 3; ms < 3 + static_cast<long long>(ProjectVersions::kKeepSaved); ++ms)
        keep("saved", ms);
    const auto all = ProjectVersions::load(a);
    REQUIRE(all.size() == ProjectVersions::kKeepSaved + 1);
    CHECK(all.front().id == sent.id);
    CHECK(fs::exists(fs::path(a) / sent.file));
    CHECK_FALSE(fs::exists(fs::path(a) / first_saved.file)); // the oldest saved copy went
    for (const auto &v : all)
        CHECK(v.id != first_saved.id);
    fs::remove_all(data);
}

TEST_CASE("A record that cannot be read is moved aside, not written over", "[ProjectVersions]")
{
    const fs::path    data = fs::temp_directory_path() / fs::unique_path("versions-bad-%%%%-%%%%");
    const std::string a    = ProjectVersions::folder(data.string(), "/p/bad.3mf", "bad");
    fs::create_directories(a);
    boost::nowide::ofstream((fs::path(a) / "index.json").string(), std::ios::binary) << "{ not json";
    const std::string copy = ProjectVersions::new_copy_path(a);
    boost::nowide::ofstream(copy, std::ios::binary) << "copy";
    const auto v = ProjectVersions::keep(a, copy, "saved", "Saved", "/p/bad.3mf", 5000);
    REQUIRE_FALSE(v.id.empty());
    CHECK(fs::exists(fs::path(a) / "index.json.unreadable-5000"));
    REQUIRE(ProjectVersions::load(a).size() == 1);
    fs::remove_all(data);
}

TEST_CASE("A version is found by its id in any project's folder, only while its copy is kept", "[ProjectVersions]")
{
    const fs::path data  = fs::temp_directory_path() / fs::unique_path("versions-find-%%%%-%%%%");
    auto           write = [](const std::string &path, const std::string &text) { boost::nowide::ofstream(path, std::ios::binary) << text; };
    const std::string one = ProjectVersions::folder(data.string(), "/p/one.3mf", "one");
    const std::string two = ProjectVersions::folder(data.string(), "", "unsaved");
    std::string       copy = ProjectVersions::new_copy_path(one);
    write(copy, "one");
    const auto v1 = ProjectVersions::keep(one, copy, "sent", "Sent", "/p/one.3mf", 1000);
    copy = ProjectVersions::new_copy_path(two);
    write(copy, "two");
    const auto v2 = ProjectVersions::keep(two, copy, "sent", "Sent", "", 2000);
    REQUIRE_FALSE(v1.id.empty());
    REQUIRE_FALSE(v2.id.empty());

    std::string folder;
    CHECK(ProjectVersions::find(data.string(), v2.id, folder).id == v2.id);
    CHECK(folder == two);
    CHECK(ProjectVersions::find(data.string(), v1.id, folder).file == v1.file);
    CHECK(folder == one);
    CHECK(ProjectVersions::find(data.string(), "no-such-id", folder).id.empty());
    CHECK(folder.empty());
    fs::remove(fs::path(one) / v1.file);
    CHECK(ProjectVersions::find(data.string(), v1.id, folder).id.empty()); // its copy is gone
    boost::system::error_code ec;
    fs::remove_all(data, ec);
}
