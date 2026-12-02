#include <catch2/catch_test_macros.hpp>

#include <string>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include "slic3r/Utils/CalibrationJournal.hpp"

using namespace Slic3r;
namespace fs = boost::filesystem;

namespace {
struct TempDir
{
    fs::path path = fs::temp_directory_path() / fs::unique_path("calibration-journal-%%%%-%%%%");
    TempDir() { fs::create_directories(path); }
    ~TempDir() { boost::system::error_code ec; fs::remove_all(path, ec); }
};
} // namespace

TEST_CASE("A test and the results read from it are kept together across a save and a load", "[CalibrationJournal]")
{
    TempDir                     dir;
    const std::string           path = CalibrationJournal::journal_path(dir.path.string());
    CalibrationJournal::Journal journal;
    CalibrationJournal::Test    test;
    test.kind            = CalibrationJournal::Kind::Temperature;
    test.printer_preset  = "Snapmaker U1 (0.4 nozzle)";
    test.filament_preset = "Generic PLA @U1 0.4 nozzle";
    test.start           = 230;
    test.end             = 190;
    test.step            = 5;
    const std::string id = journal.add_test(test);
    CHECK_FALSE(id.empty());
    CHECK(journal.add_test(test) != id); // each test its own id

    CalibrationJournal::Result result;
    result.test_id  = id;
    result.setting  = CalibrationJournal::filament_setting(test.kind);
    result.value    = "215";
    result.before   = "220";
    result.saved_to = "Generic PLA @U1 0.4 nozzle (calibrated)";
    journal.results.push_back(result);
    REQUIRE(journal.save(path));

    bool       damaged = true;
    const auto loaded  = CalibrationJournal::Journal::load(path, &damaged);
    CHECK_FALSE(damaged);
    REQUIRE(loaded.tests.size() == 2);
    const CalibrationJournal::Test *found = loaded.find_test(id);
    REQUIRE(found != nullptr);
    CHECK(found->kind == CalibrationJournal::Kind::Temperature);
    CHECK(found->filament_preset == test.filament_preset);
    CHECK(found->start == 230);
    CHECK(found->end == 190);
    CHECK_FALSE(found->at.empty());
    const auto results = loaded.results_of(id);
    REQUIRE(results.size() == 1);
    CHECK(results[0]->setting == "nozzle_temperature");
    CHECK(results[0]->value == "215");
    CHECK(results[0]->before == "220");
    CHECK(results[0]->saved_to == result.saved_to);
    CHECK(loaded.results_of(loaded.tests[1].id).empty());
}

TEST_CASE("A missing record is empty and a damaged one is said to be damaged", "[CalibrationJournal]")
{
    TempDir           dir;
    const std::string path    = CalibrationJournal::journal_path(dir.path.string());
    bool              damaged = true;
    CHECK(CalibrationJournal::Journal::load(path, &damaged).tests.empty());
    CHECK_FALSE(damaged);

    fs::create_directories(fs::path(path).parent_path());
    { boost::nowide::ofstream out(path); out << "{\"tests\": [ {\"id\": "; }
    const auto broken = CalibrationJournal::Journal::load(path, &damaged);
    CHECK(damaged);
    CHECK(broken.tests.empty());
}

TEST_CASE("Each kind of test names the filament setting its result changes, or none", "[CalibrationJournal]")
{
    using K = CalibrationJournal::Kind;
    CHECK(CalibrationJournal::filament_setting(K::FlowRatio) == "filament_flow_ratio");
    CHECK(CalibrationJournal::filament_setting(K::PressureAdvance) == "pressure_advance");
    CHECK(CalibrationJournal::filament_setting(K::Temperature) == "nozzle_temperature");
    CHECK(CalibrationJournal::filament_setting(K::MaxVolumetricSpeed) == "filament_max_volumetric_speed");
    CHECK(CalibrationJournal::filament_setting(K::Retraction) == "filament_retraction_length");
    for (const K kind : {K::Cornering, K::InputShapingFreq, K::InputShapingDamp, K::VFA})
        CHECK(CalibrationJournal::filament_setting(kind).empty());
    // Every kind is written with a name it is read back from.
    for (const K kind : {K::FlowRatio, K::PressureAdvance, K::Temperature, K::MaxVolumetricSpeed, K::Retraction, K::Cornering, K::InputShapingFreq,
                         K::InputShapingDamp, K::VFA}) {
        K back = K::FlowRatio;
        CHECK(CalibrationJournal::kind_from_name(CalibrationJournal::kind_name(kind), back));
        CHECK(back == kind);
    }
}

TEST_CASE("An unreadable record is moved aside without replacing one kept earlier", "[CalibrationJournal]")
{
    const fs::path dir  = fs::temp_directory_path() / fs::unique_path("calib-aside-%%%%-%%%%");
    fs::create_directories(dir);
    const std::string path = (dir / "calibration-journal.json").string();
    CHECK(CalibrationJournal::set_aside(path)); // nothing there: nothing to move
    boost::nowide::ofstream(path, std::ios::binary) << "{ first";
    REQUIRE(CalibrationJournal::set_aside(path));
    CHECK_FALSE(fs::exists(path));
    boost::nowide::ofstream(path, std::ios::binary) << "{ second";
    REQUIRE(CalibrationJournal::set_aside(path));
    auto text = [](const std::string &p) { std::string s; boost::nowide::ifstream in(p, std::ios::binary); std::getline(in, s); return s; };
    CHECK(text(path + ".unreadable-1") == "{ first");
    CHECK(text(path + ".unreadable-2") == "{ second");
    fs::remove_all(dir);
}

#ifndef _WIN32
TEST_CASE("A record that cannot be moved aside is left where it is", "[CalibrationJournal]")
{
    // A folder that cannot be written: nothing can be renamed out of it nor created in it.
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("calib-stuck-%%%%-%%%%");
    fs::create_directories(dir);
    const std::string path = (dir / "calibration-journal.json").string();
    boost::nowide::ofstream(path, std::ios::binary) << "{ damaged";
    fs::permissions(dir, fs::owner_read | fs::owner_exe);
    const bool moved = CalibrationJournal::set_aside(path);
    fs::permissions(dir, fs::owner_all);
    CHECK_FALSE(moved);
    CHECK(fs::exists(path));
    CHECK_FALSE(fs::exists(path + ".unreadable-1"));
    fs::remove_all(dir);
}
#endif

TEST_CASE("A name taken since it was looked at is not replaced", "[CalibrationJournal]")
{
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("calib-taken-%%%%-%%%%");
    fs::create_directories(dir);
    const std::string path = (dir / "calibration-journal.json").string();
    boost::nowide::ofstream(path + ".unreadable-1", std::ios::binary) << "kept";
    boost::nowide::ofstream(path, std::ios::binary) << "{ damaged";
    REQUIRE(CalibrationJournal::set_aside(path));
    std::string kept;
    boost::nowide::ifstream(path + ".unreadable-1", std::ios::binary) >> kept;
    CHECK(kept == "kept");
    CHECK(fs::exists(path + ".unreadable-2"));
    fs::remove_all(dir);
}
