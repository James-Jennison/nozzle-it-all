#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <boost/filesystem.hpp>

#include <miniz.h>

#include "slic3r/Utils/ImportLimits.hpp"

using namespace Slic3r;
using ImportLimits::Kind;
namespace fs = boost::filesystem;

namespace {

struct TempDir
{
    fs::path dir;
    TempDir() : dir(fs::temp_directory_path() / fs::unique_path("import-limits-%%%%-%%%%")) { fs::create_directories(dir); }
    ~TempDir() { boost::system::error_code ec; fs::remove_all(dir, ec); }
};

std::string model_xml(const std::string& metadata)
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<model unit=\"millimeter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n" +
           metadata + " <resources/>\n <build/>\n</model>\n";
}

// Writes a 3MF holding the named entries.
fs::path write_3mf(const fs::path& path, const std::vector<std::pair<std::string, std::string>>& entries)
{
    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    REQUIRE(mz_zip_writer_init_file(&zip, path.string().c_str(), 0));
    for (const auto& entry : entries)
        REQUIRE(mz_zip_writer_add_mem(&zip, entry.first.c_str(), entry.second.data(), entry.second.size(), MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_finalize_archive(&zip));
    REQUIRE(mz_zip_writer_end(&zip));
    return path;
}

const char* const MODEL    = "3D/3dmodel.model";
const char* const SUB_RELS = "3D/_rels/3dmodel.model.rels";
const char* const SETTINGS = "Metadata/project_settings.config";

} // namespace

TEST_CASE("A file's kind goes by its extension, whatever its case", "[ImportLimits]")
{
    CHECK(ImportLimits::kind_of("a/part.stl") == Kind::Stl);
    CHECK(ImportLimits::kind_of("a/PART.STL") == Kind::Stl);
    CHECK(ImportLimits::kind_of("thing.obj") == Kind::Obj);
    CHECK(ImportLimits::kind_of("thing.step") == Kind::Step);
    CHECK(ImportLimits::kind_of("thing.STP") == Kind::Step);
    CHECK(ImportLimits::kind_of("thing.svg") == Kind::None);
    CHECK(ImportLimits::kind_of("thing.gcode") == Kind::None);
    CHECK(ImportLimits::kind_of("stl") == Kind::None);
}

TEST_CASE("A 3MF is told by who wrote it", "[ImportLimits]")
{
    TempDir tmp;

    SECTION("PrusaSlicer, without part relationships") {
        const fs::path f = write_3mf(tmp.dir / "p.3mf", {{MODEL, model_xml(" <metadata name=\"Application\">PrusaSlicer-2.8.0</metadata>\n")}});
        CHECK(ImportLimits::kind_of(f) == Kind::ThreeMfPrusa);
    }
    SECTION("PrusaSlicer named, but with part relationships, is not read as PrusaSlicer's") {
        const fs::path f = write_3mf(tmp.dir / "p.3mf", {{MODEL, model_xml(" <metadata name=\"Application\">PrusaSlicer-2.8.0</metadata>\n")}, {SUB_RELS, "<Relationships/>"}});
        CHECK(ImportLimits::kind_of(f) == Kind::ThreeMfOther);
    }
    SECTION("Bambu Studio") {
        const fs::path f = write_3mf(tmp.dir / "b.3mf", {{MODEL, model_xml(" <metadata name=\"Application\">BambuStudio-02.04.00.70</metadata>\n")}, {SETTINGS, "{}"}});
        CHECK(ImportLimits::kind_of(f) == Kind::ThreeMfBambu);
    }
    SECTION("This app and OrcaSlicer: named as BambuStudio for others' sake, and marked with their own version") {
        const fs::path f = write_3mf(tmp.dir / "o.3mf", {{MODEL, model_xml(" <metadata name=\"Application\">BambuStudio-2.5.0</metadata>\n <metadata name=\"OrcaSlicer\">2.5.0</metadata>\n")}, {SETTINGS, "{}"}});
        CHECK(ImportLimits::kind_of(f) == Kind::None);
    }
    SECTION("An older OrcaSlicer that only named itself") {
        const fs::path f = write_3mf(tmp.dir / "o.3mf", {{MODEL, model_xml(" <metadata name=\"Application\">OrcaSlicer-2.1.0</metadata>\n")}});
        CHECK(ImportLimits::kind_of(f) == Kind::None);
    }
    SECTION("No writer named and no settings") {
        const fs::path f = write_3mf(tmp.dir / "c.3mf", {{MODEL, model_xml(" <metadata name=\"Title\">Bracket</metadata>\n")}});
        CHECK(ImportLimits::kind_of(f) == Kind::ThreeMfOther);
    }
    SECTION("No writer named, but settings this app reads") {
        const fs::path f = write_3mf(tmp.dir / "c.3mf", {{MODEL, model_xml("")}, {SETTINGS, "{}"}});
        CHECK(ImportLimits::kind_of(f) == Kind::None);
    }
    SECTION("Published without its writer's name") {
        const fs::path f = write_3mf(tmp.dir / "c.3mf", {{MODEL, model_xml(" <metadata name=\"orca_published_config\">layer_height = 0.2</metadata>\n")}});
        CHECK(ImportLimits::kind_of(f) == Kind::None);
    }
    SECTION("An empty metadata entry is not a writer") {
        const fs::path f = write_3mf(tmp.dir / "c.3mf", {{MODEL, model_xml(" <metadata name=\"OrcaSlicer\"/>\n <metadata name=\"Application\"></metadata>\n")}});
        CHECK(ImportLimits::kind_of(f) == Kind::ThreeMfOther);
    }
    SECTION("Not a zip, no model part, or not there: nothing is said and the loader reports it") {
        const fs::path junk = tmp.dir / "junk.3mf";
        { std::ofstream out(junk.string(), std::ios::binary); out << "this is not a zip"; }
        CHECK(ImportLimits::kind_of(junk) == Kind::None);
        const fs::path no_model = write_3mf(tmp.dir / "n.3mf", {{"readme.txt", "hello"}});
        CHECK(ImportLimits::kind_of(no_model) == Kind::None);
        CHECK(ImportLimits::kind_of(tmp.dir / "absent.3mf") == Kind::None);
    }
}

TEST_CASE("Each kind says something, and STEP says the precision is asked only when it is", "[ImportLimits]")
{
    for (Kind kind : {Kind::Stl, Kind::Obj, Kind::Step, Kind::ThreeMfPrusa, Kind::ThreeMfBambu, Kind::ThreeMfOther}) {
        CHECK_FALSE(ImportLimits::statements(kind).empty());
        CHECK_FALSE(ImportLimits::heading(kind).empty());
        CHECK_FALSE(ImportLimits::key(kind).empty());
    }
    CHECK(ImportLimits::statements(Kind::None).empty());
    CHECK(ImportLimits::key(Kind::None).empty());
    CHECK(ImportLimits::statements(Kind::Step, true).size() == ImportLimits::statements(Kind::Step, false).size() + 1);
    CHECK(ImportLimits::statements(Kind::Stl, true).size() == ImportLimits::statements(Kind::Stl, false).size());
}

TEST_CASE("Kinds are shown once each, in order, and not when switched off", "[ImportLimits]")
{
    const std::vector<fs::path> paths = {"b.obj", "a.stl", "c.STL", "d.svg", "e.step"};
    CHECK(ImportLimits::kinds_to_show(paths, "") == std::vector<Kind>{Kind::Obj, Kind::Stl, Kind::Step});
    CHECK(ImportLimits::kinds_to_show(paths, "stl") == std::vector<Kind>{Kind::Obj, Kind::Step});
    CHECK(ImportLimits::kinds_to_show(paths, "stl,obj,step").empty());
    CHECK(ImportLimits::kinds_to_show(paths, ",stl,,nonsense,") == std::vector<Kind>{Kind::Obj, Kind::Step});
    CHECK(ImportLimits::kinds_to_show({}, "").empty());
    // A name that only begins like a key does not switch a kind off.
    CHECK(ImportLimits::kinds_to_show({"a.step"}, "ste") == std::vector<Kind>{Kind::Step});
}

TEST_CASE("Switching kinds off adds their names once", "[ImportLimits]")
{
    CHECK(ImportLimits::hide("", {Kind::Stl}) == "stl");
    CHECK(ImportLimits::hide("stl", {Kind::Stl, Kind::Obj}) == "stl,obj");
    CHECK(ImportLimits::hide("stl,obj", {}) == "stl,obj");
    CHECK(ImportLimits::hide("", {Kind::None}) == "");
    CHECK(ImportLimits::hide("3mf_prusa", {Kind::ThreeMfBambu, Kind::ThreeMfOther}) == "3mf_prusa,3mf_bambu,3mf_other");
}
