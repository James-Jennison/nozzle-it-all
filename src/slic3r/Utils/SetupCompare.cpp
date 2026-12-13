#include "SetupCompare.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <boost/log/trivial.hpp>
#include <wx/stdpaths.h>

#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/GUI.hpp"

namespace Slic3r { namespace SetupCompare {

namespace {
std::vector<double> numbers(const std::string &list)
{
    std::vector<double> out;
    std::stringstream   in(list);
    std::string         one;
    while (std::getline(in, one, ','))
        try {
            out.push_back(std::stod(one));
        } catch (const std::exception &) {
            return {};
        }
    return out;
}
} // namespace

Estimate read_gcode_text(const std::string &text)
{
    Estimate    e;
    std::smatch m;
    // The time: the normal mode's estimate, or, where the slicer writes only the line of a Bambu file, its total.
    static const std::regex time_normal(R"(^; estimated printing time \(normal mode\) = ([^\r\n]+))", std::regex::multiline);
    static const std::regex time_total(R"(^; model printing time: [^;\r\n]*; total estimated time: ([^\r\n]+))", std::regex::multiline);
    static const std::regex total_g(R"(^; total filament used \[g\] = ([0-9.]+))", std::regex::multiline);
    static const std::regex each_g(R"(^; filament used \[g\] = ([0-9., ]+))", std::regex::multiline);
    static const std::regex changes(R"(^; total filament change = ([0-9]+))", std::regex::multiline);
    static const std::regex flush(R"(^; (?:total )?flush(?:ed)? filament(?: used)? \[g\] = ([0-9.]+))", std::regex::multiline);
    if (std::regex_search(text, m, time_normal) || std::regex_search(text, m, time_total))
        e.time = m[1].str();
    if (std::regex_search(text, m, each_g))
        e.filament_g = numbers(m[1].str());
    if (std::regex_search(text, m, total_g))
        e.total_g = std::stod(m[1].str());
    else
        for (const double g : e.filament_g)
            e.total_g += g;
    if (std::regex_search(text, m, changes))
        e.filament_changes = std::stoi(m[1].str());
    if (std::regex_search(text, m, flush))
        e.flush_g = std::stod(m[1].str());
    e.ok = !e.time.empty() && (e.total_g > 0. || !e.filament_g.empty());
    return e;
}

Estimate read_gcode(const std::string &path)
{
    boost::nowide::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::string head(64 * 1024, '\0');
    in.read(&head[0], std::streamsize(head.size()));
    head.resize(size_t(in.gcount()));
    in.clear();
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    const std::streamoff from = size > 512 * 1024 ? size - 512 * 1024 : 0;
    in.seekg(from);
    std::string tail(size_t(size - from), '\0');
    in.read(&tail[0], std::streamsize(tail.size()));
    tail.resize(size_t(in.gcount()));
    return read_gcode_text(head + "\n" + tail);
}

double seconds_of(const std::string &time)
{
    static const std::regex part(R"(\s*([0-9]{1,9})([dhms]))"); // at most 9 digits: stod always holds it
    double      seconds = 0.;
    std::smatch m;
    auto        from = time.cbegin();
    bool        any  = false;
    while (std::regex_search(from, time.cend(), m, part, std::regex_constants::match_continuous)) {
        const double n = std::stod(m[1].str());
        const char   u = m[2].str()[0];
        seconds += u == 'd' ? n * 86400. : u == 'h' ? n * 3600. : u == 'm' ? n * 60. : n;
        from += m.length(0);
        any = true;
    }
    const bool rest_blank = std::all_of(from, time.cend(), [](char c) { return c == ' ' || c == '\t'; });
    return any && rest_blank ? seconds : -1.;
}

Cost cost_of(const Estimate &estimate, const std::vector<double> &cost_per_kg, double watts, double price_kwh, double per_hour)
{
    Cost       c;
    const auto per_kg = [&cost_per_kg](size_t i) { return cost_per_kg.empty() ? 0. : cost_per_kg[std::min(i, cost_per_kg.size() - 1)]; };
    if (!estimate.filament_g.empty())
        for (size_t i = 0; i < estimate.filament_g.size(); ++i)
            c.filament += estimate.filament_g[i] / 1000. * per_kg(i);
    else
        c.filament = estimate.total_g / 1000. * per_kg(0);
    const double hours = std::max(0., seconds_of(estimate.time)) / 3600.;
    c.electricity      = std::max(0., watts) / 1000. * hours * std::max(0., price_kwh);
    c.machine          = hours * std::max(0., per_hour);
    return c;
}

std::vector<std::string> differing_settings(const DynamicPrintConfig &a, const DynamicPrintConfig &b)
{
    static const std::set<std::string> bookkeeping = {"inherits", "name", "from", "version", "print_settings_id", "printer_settings_id",
                                                      "filament_settings_id", "compatible_printers", "compatible_printers_condition",
                                                      "setting_id", "post_process", "print_compatible_printers", "notes"};
    std::vector<std::string> out;
    for (const std::string &key : a.diff(b)) {
        const ConfigOptionDef *def = print_config_def.get(key);
        if (def != nullptr && !def->label.empty() && bookkeeping.count(key) == 0)
            out.push_back(key);
    }
    for (const auto &pair : {std::make_pair(&a, &b), std::make_pair(&b, &a)}) // a setting only one of them has
        for (const std::string &key : pair.first->keys())
            if (!pair.second->has(key) && bookkeeping.count(key) == 0 && print_config_def.get(key) != nullptr &&
                !print_config_def.get(key)->label.empty())
                out.push_back(key);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

Outcome read_outcome(const std::string &json, const std::string &printed)
{
    Outcome o;
    auto    add = [&o](const std::string &w) {
        if (!w.empty() && std::find(o.warnings.begin(), o.warnings.end(), w) == o.warnings.end())
            o.warnings.push_back(w);
    };
    if (!json.empty())
        try {
            const nlohmann::json j = nlohmann::json::parse(json);
            o.result_file          = true;
            o.return_code          = j.value("return_code", 0);
            o.error                = j.value("error_string", std::string());
            if (j.contains("sliced_plates") && j["sliced_plates"].is_array())
                for (const auto &plate : j["sliced_plates"])
                    if (plate.contains("warning_message") && plate["warning_message"].is_string())
                        add(plate["warning_message"].get<std::string>());
            if (j.contains("warnings") && j["warnings"].is_array())
                for (const auto &w : j["warnings"])
                    if (w.is_object()) {
                        std::string one = w.value("class", std::string());
                        if (w.contains("key") && w["key"].is_string())
                            one += ": " + w["key"].get<std::string>();
                        add(one);
                    }
        } catch (const std::exception &) {
            o.result_file = false;
        }
    std::stringstream in(printed);
    std::string       line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.rfind("warning: ", 0) == 0)
            add(line.substr(9));
    }
    return o;
}

std::vector<std::string> slicer_arguments(const std::string &project, const std::string &outdir, const std::string &datadir, const std::string &printer_file,
                                          const std::string &process_file, const std::vector<std::string> &filament_files)
{
    std::string filaments;
    for (const std::string &f : filament_files)
        filaments += (filaments.empty() ? "" : ";") + f;
    std::vector<std::string> args = {"--datadir", datadir, "--slice", "0", "--outputdir", outdir, "--load-settings", printer_file + ";" + process_file};
    if (!filaments.empty()) {
        args.push_back("--load-filaments");
        args.push_back(filaments);
    }
    args.push_back(project);
    return args;
}

std::string self_executable()
{
#ifdef __linux__
    if (const char *appimage = std::getenv("APPIMAGE"))
        return appimage;
#endif
    return GUI::into_u8(wxStandardPaths::Get().GetExecutablePath());
}

bool write_config(const DynamicPrintConfig &config, const std::string &name, const char *type, const std::string &path)
{
    try {
        std::ostringstream text;
        config.save_to_json(text, name, "User", "2.5.0.0");
        nlohmann::json j = nlohmann::json::parse(text.str());
        j.erase("inherits");
        j.erase("post_process");
        j["type"] = type;
        boost::nowide::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << j.dump(1);
        return bool(out);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(error) << "setup compare: could not write " << path << ": " << ex.what();
        return false;
    }
}

}} // namespace Slic3r::SetupCompare
