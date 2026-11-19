#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <boost/filesystem.hpp>

#include <miniz.h>

#include "libslic3r/Config.hpp"
#include "libslic3r/Format/ProjectStrategy.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Semver.hpp"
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
    SECTION("An older OrcaSlicer that only named itself is handled by the loader as Bambu Studio's files are") {
        const fs::path f = write_3mf(tmp.dir / "o.3mf", {{MODEL, model_xml(" <metadata name=\"Application\">OrcaSlicer-2.1.0</metadata>\n")}});
        CHECK(ImportLimits::kind_of(f) == Kind::ThreeMfBambu);
    }
    SECTION("A writer named far into the model part is still found: the part is read to its end") {
        const fs::path f = write_3mf(tmp.dir / "far.3mf", {{MODEL, model_xml(" <!-- " + std::string(3 * 1024 * 1024, 'x') + " -->\n <metadata name=\"Application\">PrusaSlicer-2.8.0</metadata>\n")}});
        CHECK(ImportLimits::kind_of(f) == Kind::ThreeMfPrusa);
        const fs::path g = write_3mf(tmp.dir / "far-b.3mf", {{MODEL, model_xml(" <!-- " + std::string(3 * 1024 * 1024 + 517, 'y') + " -->\n <metadata name=\"Application\">BambuStudio-02.04.00.70</metadata>\n")}});
        CHECK(ImportLimits::kind_of(g) == Kind::ThreeMfBambu);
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

namespace {

// A 20 mm cube as a plain core 3MF model part, with the given lines after the opening <model> tag and, out of
// the order the format asks for but read by the loader all the same, after the resources.
std::string cube_model_xml(const std::string& after_model_tag, const std::string& after_resources = {})
{
    static const int v[8][3] = {{0,0,0},{20,0,0},{20,20,0},{0,20,0},{0,0,20},{20,0,20},{20,20,20},{0,20,20}};
    static const int t[12][3] = {{0,2,1},{0,3,2},{4,5,6},{4,6,7},{0,1,5},{0,5,4},{1,2,6},{1,6,5},{2,3,7},{2,7,6},{3,0,4},{3,4,7}};
    std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n";
    xml += after_model_tag;
    xml += " <resources>\n  <object id=\"1\" type=\"model\">\n   <mesh>\n    <vertices>\n";
    for (const auto& p : v)
        xml += "     <vertex x=\"" + std::to_string(p[0]) + "\" y=\"" + std::to_string(p[1]) + "\" z=\"" + std::to_string(p[2]) + "\"/>\n";
    xml += "    </vertices>\n    <triangles>\n";
    for (const auto& p : t)
        xml += "     <triangle v1=\"" + std::to_string(p[0]) + "\" v2=\"" + std::to_string(p[1]) + "\" v3=\"" + std::to_string(p[2]) + "\"/>\n";
    xml += "    </triangles>\n   </mesh>\n  </object>\n </resources>\n" + after_resources + " <build>\n  <item objectid=\"1\" transform=\"1 0 0 0 1 0 0 0 1 100 100 0\"/>\n </build>\n</model>\n";
    return xml;
}

// `with_part_relationships` adds the entry by which the loader tells a file in parts; PrusaSlicer writes none.
fs::path write_cube_3mf(const fs::path& path, const std::string& after_model_tag, bool with_part_relationships = false, const std::string& after_resources = {})
{
    std::vector<std::pair<std::string, std::string>> entries = {
        {"[Content_Types].xml", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">\n <Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>\n <Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>\n</Types>\n"},
        {"_rels/.rels", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n <Relationship Target=\"/3D/3dmodel.model\" Id=\"rel-1\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/>\n</Relationships>\n"},
        {MODEL, cube_model_xml(after_model_tag, after_resources)}};
    if (with_part_relationships)
        entries.emplace_back(SUB_RELS, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n</Relationships>\n");
    return write_3mf(path, entries);
}

// How the loader itself classes the file, by loading it.
En3mfType loaded_as(const fs::path& path)
{
    DynamicPrintConfig        config;
    ConfigSubstitutionContext substitutions(ForwardCompatibilitySubstitutionRule::Enable);
    PlateDataPtrs             plates;
    std::vector<Preset*>      presets;
    Semver                    version;
    En3mfType                 type = En3mfType::From_BBS;
    Model model = Model::read_from_archive(path.string(), &config, &substitutions, type, LoadStrategy::LoadModel | LoadStrategy::LoadConfig, &plates, &presets, &version);
    release_PlateData_list(plates);
    for (Preset* preset : presets)
        delete preset;
    return type;
}

std::string meta(const std::string& name, const std::string& value) { return " <metadata name=\"" + name + "\">" + value + "</metadata>\n"; }

} // namespace

// The window names a 3MF's writer from a quick look at the file; the loader decides for itself as it loads. The
// two are separate code, so they are held against each other here: whatever the window would say of a file must
// be what the loader then does with it, and where the quick look cannot know, it says nothing.
TEST_CASE("What is said of a 3MF agrees with how the loader classes it", "[ImportLimits][Loader]")
{
    TempDir tmp;
    struct Case { const char* name; std::string after_model_tag; bool with_part_relationships = false; std::string after_resources = {}; };
    const std::string far_in(2 * 1024 * 1024 + 333, 'x'); // pushes what follows it beyond the first pieces the model part is read in
    const std::vector<Case> cases = {
        {"prusa",               meta("Application", "PrusaSlicer-2.8.1")},
        {"prusa-alpha",         meta("Application", "PrusaSlicer-2.9.0-alpha1+linux")},
        {"prusa-mentioned",     meta("Application", "Converted from PrusaSlicer by a tool")},
        // Named as PrusaSlicer's but in parts: the loader does not take it for PrusaSlicer's, and neither does the window.
        {"prusa-in-parts",      meta("Application", "PrusaSlicer-2.8.1"), true},
        {"bambu-in-parts",      meta("Application", "BambuStudio-02.04.00.70"), true},
        {"none-in-parts",       meta("Title", "Bracket"), true},
        {"bambu-new",           meta("Application", "BambuStudio-02.04.00.70")},
        {"bambu-old",           meta("Application", "BambuStudio-01.09.00.00")},
        {"orca-marked",         meta("Application", "BambuStudio-2.5.0") + meta("OrcaSlicer", "2.5.0")},
        {"orca-named",          meta("Application", "OrcaSlicer-2.1.0")},
        {"orca-mark-not-a-version", meta("Application", "BambuStudio-2.5.0") + meta("OrcaSlicer", "yes")},
        {"cad",                 meta("Application", "Fusion 360")},
        {"none",                meta("Title", "Bracket")},
        {"bambu-lowercase",     meta("Application", "bambustudio-02.04.00.70")},
        {"bambu-not-at-start",  meta("Application", "Made with BambuStudio-02.04.00.70")},
        {"bambu-far-in",        " <!-- " + far_in + " -->\n" + meta("Application", "BambuStudio-02.04.00.70")},
        {"prusa-far-in",        " <!-- " + far_in + " -->\n" + meta("Application", "PrusaSlicer-2.8.1")},
        // The writer named at the head, and the mark that makes the file OrcaSlicer's own far behind it.
        {"orca-mark-far-in",    meta("Application", "BambuStudio-2.5.0") + " <!-- " + far_in + " -->\n" + meta("OrcaSlicer", "2.5.0")},
        {"orca-mark-far-in-parts", meta("Application", "BambuStudio-2.5.0") + " <!-- " + far_in + " -->\n" + meta("OrcaSlicer", "2.5.0"), true},
        // Entries out of place, written with the other kind of quote, or more than once.
        {"bambu-after-resources", meta("Title", "Bracket"), false, meta("Application", "BambuStudio-02.04.00.70")},
        {"orca-mark-after-resources", meta("Application", "BambuStudio-2.5.0"), false, meta("OrcaSlicer", "2.5.0")},
        {"bambu-single-quotes", " <metadata name='Application'>BambuStudio-02.04.00.70</metadata>\n"},
        {"bambu-second-entry",  meta("Application", "Fusion 360") + meta("Application", "BambuStudio-02.04.00.70")},
        {"prusa-lower-case",    meta("Application", "prusaslicer-2.8.1")},
        {"prusa-after-another", meta("Application", "Fusion 360") + meta("Description", "sliced before with PrusaSlicer")},
        {"published",           meta("orca_published_config", "layer_height = 0.2")},
    };
    for (const Case& c : cases) {
        const fs::path  file = write_cube_3mf(tmp.dir / (std::string(c.name) + ".3mf"), c.after_model_tag, c.with_part_relationships, c.after_resources);
        const Kind      said = ImportLimits::kind_of(file);
        En3mfType       loaded = En3mfType::From_BBS;
        REQUIRE_NOTHROW(loaded = loaded_as(file));
        INFO("file " << c.name << ": said as kind " << int(said) << ", loaded as type " << int(loaded));
        switch (said) {
        case Kind::ThreeMfPrusa: CHECK(loaded == En3mfType::From_Prusa); break;
        case Kind::ThreeMfBambu: CHECK(loaded == En3mfType::From_BBS); break;
        case Kind::ThreeMfOther: CHECK(loaded == En3mfType::From_Other); break;
        case Kind::None:         break; // nothing is said, so nothing can be untrue
        default:                 FAIL("a 3MF was given a kind that is not a 3MF's");
        }
        // And the other way: what the loader treats as another slicer's file is said as that, wherever in the
        // model part its writer is named, and what it treats as this app's own is not spoken of.
        if (loaded == En3mfType::From_Prusa) CHECK(said == Kind::ThreeMfPrusa);
        if (loaded == En3mfType::From_BBS)   CHECK(said == Kind::ThreeMfBambu);
        if (loaded == En3mfType::From_Orca)  CHECK(said == Kind::None);
    }
}

// The marks that keep a file from being spoken of twice belong to the hand-over that set them.
TEST_CASE("A hand-over takes away its own marks and no other's, however it ends", "[ImportLimits][Marks]")
{
    std::multiset<std::string> marks;
    {
        ImportLimits::PathMarks outer(marks);
        outer.add("a.3mf");
        outer.add("b.3mf");
        CHECK(marks.count("a.3mf") == 1);
        {
            // A second hand-over comes in while the first is still loading, with one file in common.
            ImportLimits::PathMarks inner(marks);
            inner.add("b.3mf");
            inner.add("c.3mf");
            CHECK(marks.count("b.3mf") == 2);
            CHECK(marks.count("c.3mf") == 1);
        }
        // The second has ended: its marks are gone, the first's are all still there.
        CHECK(marks.count("a.3mf") == 1);
        CHECK(marks.count("b.3mf") == 1);
        CHECK(marks.count("c.3mf") == 0);
        // An inner hand-over that ends by an exception takes its marks with it too.
        try {
            ImportLimits::PathMarks thrown(marks);
            thrown.add("d.3mf");
            throw std::runtime_error("the load failed");
        } catch (const std::runtime_error&) {
        }
        CHECK(marks.count("d.3mf") == 0);
        CHECK(marks.size() == 2);
    }
    CHECK(marks.empty());

    // The inner one outliving the outer one (ended out of order) still leaves nothing behind.
    auto first  = std::make_unique<ImportLimits::PathMarks>(marks);
    auto second = std::make_unique<ImportLimits::PathMarks>(marks);
    first->add("x.3mf");
    second->add("x.3mf");
    first.reset();
    CHECK(marks.count("x.3mf") == 1);
    second.reset();
    CHECK(marks.empty());
}
