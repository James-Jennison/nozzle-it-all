#include <catch2/catch_test_macros.hpp>

#include <string>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include "miniz.h"
#include "slic3r/Utils/ProjectLibrary.hpp"

using namespace Slic3r;
namespace fs = boost::filesystem;

namespace {
void write(const fs::path &path, const std::string &text) { boost::nowide::ofstream(path.string(), std::ios::binary) << text; }
std::string read(const fs::path &path)
{
    boost::nowide::ifstream in(path.string(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
} // namespace

TEST_CASE("A project moved to the trash is listed there and restored to where it was", "[ProjectLibrary]")
{
    const fs::path root    = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const fs::path folder  = root / "projects";
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    fs::create_directories(folder);
    const fs::path project = folder / "bracket.3mf";
    write(project, "bracket project");

    ProjectLibrary::Problem error;
    const auto item = ProjectLibrary::trash_move(trash, project.string(), 5000, error);
    REQUIRE_FALSE(item.id.empty());
    CHECK(error.error == ProjectLibrary::Error::None);
    CHECK(ProjectLibrary::valid_id(item.id));
    CHECK_FALSE(fs::exists(project)); // moved, not copied
    CHECK(read(item.file) == "bracket project");

    const auto listed = ProjectLibrary::trash_list(trash);
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].id == item.id);
    CHECK(listed[0].name == "bracket.3mf");
    CHECK(fs::path(listed[0].original) == project);
    CHECK(listed[0].trashed_ms == 5000);

    const std::string restored = ProjectLibrary::trash_restore(trash, item.id, error);
    CHECK(fs::path(restored) == project);
    CHECK(read(project) == "bracket project");
    CHECK(ProjectLibrary::trash_list(trash).empty());
    fs::remove_all(root);
}

TEST_CASE("A restored project never replaces a file now at its old path", "[ProjectLibrary]")
{
    const fs::path root    = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    fs::create_directories(root / "p");
    const fs::path project = root / "p" / "gear.3mf";
    write(project, "old gear");
    ProjectLibrary::Problem error;
    const auto item = ProjectLibrary::trash_move(trash, project.string(), 1000, error);
    REQUIRE_FALSE(item.id.empty());
    write(project, "new gear"); // a new file of the same name, made after the move

    const std::string restored = ProjectLibrary::trash_restore(trash, item.id, error);
    CHECK(fs::path(restored) == root / "p" / "gear (restored).3mf");
    CHECK(read(project) == "new gear");
    CHECK(read(restored) == "old gear");

    write(root / "p" / "gear (restored).3mf", "x");
    CHECK(fs::path(ProjectLibrary::restore_target(project.string())) == root / "p" / "gear (restored 2).3mf");
    fs::remove_all(root);
}

TEST_CASE("A restored project whose folder is gone gets its folder back", "[ProjectLibrary]")
{
    const fs::path root    = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    fs::create_directories(root / "gone");
    const fs::path project = root / "gone" / "cup.3mf";
    write(project, "cup");
    ProjectLibrary::Problem error;
    const auto item = ProjectLibrary::trash_move(trash, project.string(), 1000, error);
    REQUIRE_FALSE(item.id.empty());
    fs::remove_all(root / "gone");
    CHECK(fs::path(ProjectLibrary::trash_restore(trash, item.id, error)) == project);
    CHECK(read(project) == "cup");
    fs::remove_all(root);
}

TEST_CASE("Deleting from the trash removes the item, and only an item id is accepted", "[ProjectLibrary]")
{
    const fs::path root    = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    fs::create_directories(root / "p");
    write(root / "p" / "a.3mf", "a");
    write(root / "p" / "b.3mf", "b");
    ProjectLibrary::Problem error;
    const auto a = ProjectLibrary::trash_move(trash, (root / "p" / "a.3mf").string(), 1000, error);
    const auto b = ProjectLibrary::trash_move(trash, (root / "p" / "b.3mf").string(), 2000, error);
    REQUIRE_FALSE(a.id.empty());
    REQUIRE_FALSE(b.id.empty());
    const auto listed = ProjectLibrary::trash_list(trash);
    REQUIRE(listed.size() == 2);
    CHECK(listed[0].id == b.id); // newest first

    CHECK_FALSE(ProjectLibrary::valid_id(".."));
    CHECK_FALSE(ProjectLibrary::valid_id("../p"));
    CHECK_FALSE(ProjectLibrary::valid_id(""));
    CHECK_FALSE(ProjectLibrary::trash_delete(trash, "..", error));
    CHECK(fs::exists(root / "data" / "nia" / "trash"));
    CHECK(ProjectLibrary::trash_restore(trash, "../../p", error).empty());

    CHECK(ProjectLibrary::trash_delete(trash, a.id, error));
    const auto left = ProjectLibrary::trash_list(trash);
    REQUIRE(left.size() == 1);
    CHECK(left[0].id == b.id);
    CHECK_FALSE(fs::exists(a.file));
    fs::remove_all(root);
}

TEST_CASE("Moving a missing file to the trash fails and leaves the trash unchanged", "[ProjectLibrary]")
{
    const fs::path root    = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    ProjectLibrary::Problem error;
    const auto item = ProjectLibrary::trash_move(trash, (root / "none.3mf").string(), 1000, error);
    CHECK(item.id.empty());
    CHECK(error.error == ProjectLibrary::Error::NoFile);
    CHECK(ProjectLibrary::trash_list(trash).empty());
    fs::remove_all(root);
}

TEST_CASE("The printer a project was saved for is read from its settings", "[ProjectLibrary]")
{
    const fs::path root = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    fs::create_directories(root);
    const fs::path    with    = root / "with.3mf";
    const std::string settings = R"j({"printer_settings_id": "Snapmaker U1 (0.4 nozzle)", "layer_height": "0.2"})j";
    REQUIRE(mz_zip_add_mem_to_archive_file_in_place(with.string().c_str(), "Metadata/project_settings.config", settings.data(), settings.size(),
                                                    nullptr, 0, MZ_DEFAULT_COMPRESSION));
    CHECK(ProjectLibrary::project_printer(with.string()) == "Snapmaker U1 (0.4 nozzle)");

    const fs::path    without = root / "without.3mf";
    const std::string model   = "<model/>";
    REQUIRE(mz_zip_add_mem_to_archive_file_in_place(without.string().c_str(), "3D/3dmodel.model", model.data(), model.size(), nullptr, 0,
                                                    MZ_DEFAULT_COMPRESSION));
    CHECK(ProjectLibrary::project_printer(without.string()).empty());
    write(root / "plain.stl", "solid x");
    CHECK(ProjectLibrary::project_printer((root / "plain.stl").string()).empty());
    fs::remove_all(root);
}

TEST_CASE("A trash item whose move was interrupted is listed only once its original is gone", "[ProjectLibrary]")
{
    const fs::path    root  = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    fs::create_directories(root / "p");
    const fs::path original = root / "p" / "half.3mf";
    write(original, "half");
    // What trash_move() leaves when stopped after its first record and the link: both names hold the file.
    const fs::path item = fs::path(trash) / "1000-0000abcd";
    fs::create_directories(item);
    write(item / "item.json", "{\"id\":\"1000-0000abcd\",\"name\":\"half.3mf\",\"original\":\"" + original.generic_string() +
                                  "\",\"trashed_ms\":1000,\"state\":\"moving\"}");
    write(item / "half.3mf", "half");
    CHECK(ProjectLibrary::trash_list(trash).empty()); // the original was never taken from the person

    fs::remove(original);
    const auto listed = ProjectLibrary::trash_list(trash);
    REQUIRE(listed.size() == 1); // now the trash holds the only copy
    CHECK(listed[0].name == "half.3mf");
    fs::remove_all(root);
}

TEST_CASE("Restoring never writes over a file, whatever is at the name", "[ProjectLibrary]")
{
    const fs::path    root  = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    fs::create_directories(root / "p");
    const fs::path project = root / "p" / "box.3mf";
    write(project, "box");
    ProjectLibrary::Problem error;
    const auto item = ProjectLibrary::trash_move(trash, project.string(), 1000, error);
    REQUIRE_FALSE(item.id.empty());
    fs::create_directories(project); // a folder of that name now
    write(root / "p" / "box (restored).3mf", "other");
    const std::string restored = ProjectLibrary::trash_restore(trash, item.id, error);
    CHECK(fs::path(restored) == root / "p" / "box (restored 2).3mf");
    CHECK(read(restored) == "box");
    CHECK(read(root / "p" / "box (restored).3mf") == "other");
    CHECK(fs::is_directory(project));
    fs::remove_all(root);
}

TEST_CASE("Library commands are taken only from the Home page's own document", "[ProjectLibrary]")
{
    const std::string home = "file:///opt/nia/resources/web/homepage/index.html?lang=en";
    CHECK(ProjectLibrary::same_document("file:///opt/nia/resources/web/homepage/index.html?lang=en", home));
    CHECK(ProjectLibrary::same_document("file:///opt/nia/resources/web/homepage/index.html#recent", home)); // same page
    CHECK(ProjectLibrary::same_document("file:///opt/nia/resources/web/homepage/index%2Ehtml", home));       // escaped
    CHECK_FALSE(ProjectLibrary::same_document("file:///opt/nia/resources/web/guide/index.html", home));      // another local page
    CHECK_FALSE(ProjectLibrary::same_document("https://cloud.orcaslicer.com/index.html", home));             // a site
    CHECK_FALSE(ProjectLibrary::same_document("file:///opt/nia/resources/web/homepage/index.html.evil", home));
    CHECK_FALSE(ProjectLibrary::same_document("", home));
}

TEST_CASE("Two paths name the same file after normalising", "[ProjectLibrary]")
{
    CHECK(ProjectLibrary::same_path("/p/a/../b/x.3mf", "/p/b/x.3mf"));
    CHECK_FALSE(ProjectLibrary::same_path("/p/b/x.3mf", "/p/b/y.3mf"));
    CHECK_FALSE(ProjectLibrary::same_path("", ""));
#ifdef _WIN32
    CHECK(ProjectLibrary::same_path("C:\\P\\X.3MF", "c:/p/x.3mf"));
#elif defined(__APPLE__)
    CHECK(ProjectLibrary::same_path("/Users/P/X.3MF", "/Users/p/x.3mf"));
#else
    CHECK_FALSE(ProjectLibrary::same_path("/p/X.3mf", "/p/x.3mf")); // Linux file names keep their case
#endif
}

TEST_CASE("An interrupted move whose original was replaced by another file is listed", "[ProjectLibrary]")
{
    const fs::path    root  = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    const std::string trash = ProjectLibrary::trash_folder((root / "data").string());
    fs::create_directories(root / "p");
    const fs::path original = root / "p" / "cup.3mf";
    write(original, "a new cup"); // another file now at the name
    const fs::path item = fs::path(trash) / "1000-0000abce";
    fs::create_directories(item);
    write(item / "item.json", "{\"id\":\"1000-0000abce\",\"name\":\"cup.3mf\",\"original\":\"" + original.generic_string() +
                                  "\",\"trashed_ms\":1000,\"state\":\"moving\"}");
    write(item / "cup.3mf", "the old cup");
    REQUIRE(ProjectLibrary::trash_list(trash).size() == 1); // the old cup is not hidden

    // A record that is not its folder's own, or whose original is not absolute, is not listed.
    const fs::path other = fs::path(trash) / "1000-0000abcf";
    fs::create_directories(other);
    write(other / "item.json", "{\"id\":\"1000-0000abce\",\"name\":\"cup.3mf\",\"original\":\"/p/cup.3mf\",\"trashed_ms\":1000}");
    write(other / "cup.3mf", "x");
    const fs::path relative = fs::path(trash) / "1000-0000abd0";
    fs::create_directories(relative);
    write(relative / "item.json", "{\"id\":\"1000-0000abd0\",\"name\":\"cup.3mf\",\"original\":\"p/cup.3mf\",\"trashed_ms\":1000}");
    write(relative / "cup.3mf", "x");
    CHECK(ProjectLibrary::trash_list(trash).size() == 1);
    fs::remove_all(root);
}

TEST_CASE("A path through a link names the same file", "[ProjectLibrary]")
{
    const fs::path root = fs::temp_directory_path() / fs::unique_path("library-test-%%%%-%%%%");
    fs::create_directories(root / "real");
    write(root / "real" / "x.3mf", "x");
    boost::system::error_code ec;
    fs::create_directory_symlink(root / "real", root / "alias", ec);
    if (!ec) // a link may not be allowed (Windows without the right); the lexical cases are tested above
        CHECK(ProjectLibrary::same_path((root / "alias" / "x.3mf").string(), (root / "real" / "x.3mf").string()));
    fs::remove_all(root);
}
