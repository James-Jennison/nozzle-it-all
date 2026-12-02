#include "CalibrationJournal.hpp"

#include <cstdio>
#include <ctime>
#include <exception>
#include <sstream>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/nowide/cstdio.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid_io.hpp>

#include <nlohmann/json.hpp>

namespace Slic3r { namespace CalibrationJournal {

namespace {
const struct { Kind kind; const char *name; const char *setting; } k_kinds[] = {
    {Kind::FlowRatio, "flow_ratio", "filament_flow_ratio"},
    {Kind::PressureAdvance, "pressure_advance", "pressure_advance"},
    {Kind::Temperature, "temperature", "nozzle_temperature"},
    {Kind::MaxVolumetricSpeed, "max_volumetric_speed", "filament_max_volumetric_speed"},
    {Kind::Retraction, "retraction", "filament_retraction_length"},
    {Kind::Cornering, "cornering", ""},
    {Kind::InputShapingFreq, "input_shaping_frequency", ""},
    {Kind::InputShapingDamp, "input_shaping_damping", ""},
    {Kind::VFA, "vfa", ""},
};
} // namespace

const char *kind_name(Kind kind)
{
    for (const auto &k : k_kinds)
        if (k.kind == kind)
            return k.name;
    return "";
}

bool kind_from_name(const std::string &name, Kind &kind)
{
    for (const auto &k : k_kinds)
        if (name == k.name) {
            kind = k.kind;
            return true;
        }
    return false;
}

std::string filament_setting(Kind kind)
{
    for (const auto &k : k_kinds)
        if (k.kind == kind)
            return k.setting;
    return {};
}

std::string journal_path(const std::string &data_dir) { return (boost::filesystem::path(data_dir) / "nia" / "calibration-journal.json").string(); }

bool set_aside(const std::string &path)
{
    // Whether something is at *p*, and whether that could be told: Boost reports a missing file through the error
    // code as well, with the status file_not_found, which is an answer here, not a failure.
    auto there = [](const std::string &p, bool &known) {
        boost::system::error_code ec;
        const boost::filesystem::file_status st = boost::filesystem::symlink_status(p, ec);
        known = !ec || st.type() == boost::filesystem::file_not_found;
        return st.type() != boost::filesystem::file_not_found && st.type() != boost::filesystem::status_error;
    };
    bool known = false;
    if (!there(path, known))
        return known;
    for (int n = 1; n < 10000; ++n) {
        const std::string target = path + ".unreadable-" + std::to_string(n);
        if (there(target, known) || !known)
            continue;
        // The name is reserved first by creating it only if nothing is there ("x"), so a file that appeared since the
        // check is never replaced; the rename then replaces only that empty reservation.
        std::FILE *reserved = boost::nowide::fopen(target.c_str(), "wbx");
        if (reserved == nullptr)
            continue;
        std::fclose(reserved);
        boost::system::error_code ec;
        boost::filesystem::rename(path, target, ec);
        if (ec) {
            boost::system::error_code rm;
            boost::filesystem::remove(target, rm);
            return false;
        }
        return true;
    }
    return false;
}

Journal Journal::load(const std::string &path, bool *damaged)
{
    if (damaged != nullptr)
        *damaged = false;
    Journal journal;
    boost::system::error_code ec;
    if (!boost::filesystem::exists(path, ec))
        return journal;
    try {
        boost::nowide::ifstream in(path, std::ios::binary);
        const nlohmann::json    all = nlohmann::json::parse(in);
        for (const nlohmann::json &t : all.at("tests")) {
            Test test;
            test.id = t.at("id").get<std::string>();
            if (!kind_from_name(t.at("kind").get<std::string>(), test.kind))
                continue; // a kind this build does not know
            test.at              = t.value("at", "");
            test.printer_preset  = t.value("printer_preset", "");
            test.filament_preset = t.value("filament_preset", "");
            test.start           = t.value("start", 0.);
            test.end             = t.value("end", 0.);
            test.step            = t.value("step", 0.);
            test.pass            = t.value("pass", 0);
            journal.tests.push_back(std::move(test));
        }
        for (const nlohmann::json &r : all.at("results")) {
            Result result;
            result.test_id  = r.at("test_id").get<std::string>();
            result.at       = r.value("at", "");
            result.setting  = r.value("setting", "");
            result.value    = r.value("value", "");
            result.before   = r.value("before", "");
            result.saved_to = r.value("saved_to", "");
            result.note     = r.value("note", "");
            journal.results.push_back(std::move(result));
        }
    } catch (const std::exception &) {
        if (damaged != nullptr)
            *damaged = true;
        return Journal();
    }
    return journal;
}

bool Journal::save(const std::string &path) const
{
    nlohmann::json all;
    all["version"] = 1;
    all["tests"]   = nlohmann::json::array();
    all["results"] = nlohmann::json::array();
    for (const Test &t : tests)
        all["tests"].push_back({{"id", t.id}, {"kind", kind_name(t.kind)}, {"at", t.at}, {"printer_preset", t.printer_preset}, {"filament_preset", t.filament_preset},
                                {"start", t.start}, {"end", t.end}, {"step", t.step}, {"pass", t.pass}});
    for (const Result &r : results)
        all["results"].push_back({{"test_id", r.test_id}, {"at", r.at}, {"setting", r.setting}, {"value", r.value}, {"before", r.before},
                                  {"saved_to", r.saved_to}, {"note", r.note}});
    try {
        boost::system::error_code ec;
        const boost::filesystem::path target(path);
        boost::filesystem::create_directories(target.parent_path(), ec);
        const boost::filesystem::path next = target.string() + ".new";
        {
            boost::nowide::ofstream out(next.string(), std::ios::binary | std::ios::trunc);
            out << all.dump(1);
            out.flush();
            if (!out)
                return false;
        }
        boost::filesystem::rename(next, target, ec);
        return !ec;
    } catch (const std::exception &) {
        return false;
    }
}

std::string Journal::add_test(Test test)
{
    test.id = boost::uuids::to_string(boost::uuids::random_generator()());
    if (test.at.empty()) {
        const std::time_t now = std::time(nullptr);
        char              text[32];
        std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", std::localtime(&now));
        test.at = text;
    }
    tests.push_back(test);
    return test.id;
}

const Test *Journal::find_test(const std::string &id) const
{
    for (const Test &t : tests)
        if (t.id == id)
            return &t;
    return nullptr;
}

std::vector<const Result *> Journal::results_of(const std::string &test_id) const
{
    std::vector<const Result *> out;
    for (const Result &r : results)
        if (r.test_id == test_id)
            out.push_back(&r);
    return out;
}

}} // namespace Slic3r::CalibrationJournal
