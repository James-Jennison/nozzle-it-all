#include "FailureDiagnosis.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <ios>
#include <sstream>
#include <string>

#include <boost/nowide/fstream.hpp>

#include "libslic3r/Config.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/PrintConfig.hpp"

namespace Slic3r { namespace FailureDiagnosis {

namespace {
std::string number(double v) { return float_to_string_decimal_point(v); }

std::string percent(double part) { return number(std::round(std::clamp(part, 0., 1.) * 100.)) + "%"; }

std::string one_line(std::string s)
{
    std::replace(s.begin(), s.end(), '\r', ' ');
    std::replace(s.begin(), s.end(), '\n', ' ');
    return s;
}
} // namespace

bool config_of(const std::string &text, DynamicPrintConfig &out)
{
    static const std::string start = "; CONFIG_BLOCK_START", end = "; CONFIG_BLOCK_END";
    const size_t from = text.rfind(start);
    if (from == std::string::npos)
        return false;
    const size_t to = text.find(end, from);
    std::istringstream in(text.substr(from + start.size(), to == std::string::npos ? std::string::npos : to - from - start.size()));
    ConfigSubstitutionContext ctx{ForwardCompatibilitySubstitutionRule::Enable};
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 2 || line[0] != ';')
            continue;
        const size_t eq = line.find(" = ");
        if (eq == std::string::npos)
            continue;
        std::string key = line.substr(1, eq - 1);
        key.erase(0, key.find_first_not_of(' '));
        std::string value = line.substr(eq + 3);
        if (!value.empty() && value.back() == '\r')
            value.pop_back();
        if (print_config_def.get(key) == nullptr)
            continue;
        try {
            out.set_deserialize(key, value, ctx);
        } catch (const std::exception &) {
            // a value this version cannot read: left out
        }
    }
    return true;
}

bool config_of_file(const std::string &path, DynamicPrintConfig &out)
{
    boost::nowide::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    const std::streamoff from = size > 4 * 1024 * 1024 ? size - 4 * 1024 * 1024 : 0;
    in.seekg(from);
    std::string tail(size_t(size - from), '\0');
    in.read(&tail[0], std::streamsize(tail.size()));
    tail.resize(size_t(in.gcount()));
    return config_of(tail, out);
}

SettingsAdvice::Plate plate_of(const DynamicPrintConfig &config)
{
    SettingsAdvice::Plate plate;
    if (const auto *v = config.option<ConfigOptionString>("printer_settings_id"))
        plate.printer = v->value;
    if (const auto *v = config.option<ConfigOptionString>("print_settings_id"))
        plate.process = v->value;
    if (const auto *v = config.option<ConfigOptionFloats>("nozzle_diameter"); v && !v->values.empty())
        plate.nozzle = v->values.front();
    if (const auto *v = config.option<ConfigOptionFloats>("min_layer_height"); v && !v->values.empty())
        plate.min_layer = *std::max_element(v->values.begin(), v->values.end());
    if (const auto *v = config.option<ConfigOptionFloats>("max_layer_height"); v && !v->values.empty())
        plate.max_layer = *std::min_element(v->values.begin(), v->values.end());
    plate.settings = SettingsAdvice::settings_of(config);
    return plate;
}

std::string prompt(const Case &c)
{
    std::ostringstream o;
    o << "You help find out why a 3D print did not come out as wanted, in the app Nozzle It All. Below is what is known "
         "about one print: what the printer reported, the person's own verdict and words"
      << (c.photo ? ", a photo of the print (attached)" : "")
      << ", and the settings it was sliced with. Name the likely causes, most likely first, in one to five short "
         "sentences, each saying what in this data"
      << (c.photo ? " or the photo" : "")
      << " points to it; where the data does not show the cause, say so. Then propose at most "
      << SettingsAdvice::kMaxChanges
      << " changes to the listed settings for the next print, only where a change addresses a likely cause, each with a "
         "one-sentence reason. Use only the listed settings and values each allows. Proposing no change is a valid "
         "answer. Never claim the next print will succeed. Answer with one JSON object and nothing else, in this form:\n"
         "{\"summary\": \"...\", \"suggestions\": [{\"key\": \"setting key\", \"value\": \"new value\", \"reason\": \"...\"}]}\n\n";
    o << "Print: " << (c.file_name.empty() ? std::string("no name") : one_line(c.file_name)) << "\n";
    o << "Printer reported: " << (c.reported.empty() ? std::string("not known") : c.reported) << "\n";
    if (!c.message.empty())
        o << "Last message recorded: " << one_line(c.message) << "\n";
    o << "How far it got: " << (c.progress >= 0. ? percent(c.progress) + " of the file" : std::string("not known"));
    if (c.fed_part >= 0.)
        o << "; " << percent(c.fed_part) << " of the file's filament was fed, by the printer's record";
    o << "\n";
    if (c.minutes >= 0)
        o << "Ran for: " << c.minutes << " minutes, by the printer's record\n";
    if (!c.estimated_time.empty())
        o << "Slicer's estimate for the whole print: " << c.estimated_time << "\n";
    o << "The person's verdict: " << (c.verdict.empty() ? std::string("not given") : c.verdict) << "\n";
    o << "In their words: " << (c.words.empty() ? std::string("nothing written") : one_line(c.words)) << "\n";
    o << "Printer preset: " << (c.plate.printer.empty() ? std::string("not known") : c.plate.printer) << ", nozzle " << number(c.plate.nozzle) << " mm\n";
    o << "Process preset: " << (c.plate.process.empty() ? std::string("not known") : c.plate.process) << "\n";
    o << "Filaments used:\n";
    if (c.plate.filaments.empty())
        o << "- not known\n";
    for (const std::string &f : c.plate.filaments)
        o << "- " << f << "\n";
    if (!c.settings_known)
        o << "Settings: not known (the file this print was sent from was not kept)\n";
    else
        o << SettingsAdvice::settings_section(c.plate);
    return o.str();
}

}} // namespace Slic3r::FailureDiagnosis
