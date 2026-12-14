#include "FailureDiagnosis.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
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
    if (size < 0) // not a file whose size can be read
        return false;
    const std::streamoff from = size > 4 * 1024 * 1024 ? size - 4 * 1024 * 1024 : 0;
    in.seekg(from);
    std::string tail(size_t(size - from), '\0');
    in.read(&tail[0], std::streamsize(tail.size()));
    tail.resize(size_t(in.gcount()));
    return config_of(tail, out);
}

bool picture_size(const std::string &h, int &width, int &height)
{
    const auto u8  = [&h](size_t i) { return unsigned(static_cast<unsigned char>(h[i])); };
    const auto be2 = [&u8](size_t i) { return (u8(i) << 8) | u8(i + 1); };
    const auto le2 = [&u8](size_t i) { return u8(i) | (u8(i + 1) << 8); };
    const auto be4 = [&u8](size_t i) { return (u8(i) << 24) | (u8(i + 1) << 16) | (u8(i + 2) << 8) | u8(i + 3); };
    const auto le4 = [&u8](size_t i) { return u8(i) | (u8(i + 1) << 8) | (u8(i + 2) << 16) | (u8(i + 3) << 24); };
    const auto set = [&width, &height](unsigned long long w, unsigned long long h) {
        if (w == 0 || h == 0 || w > 1000000 || h > 1000000)
            return false;
        width  = int(w);
        height = int(h);
        return true;
    };
    const size_t n = h.size();
    if (n >= 24 && h.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0 && h.compare(12, 4, "IHDR") == 0)
        return set(be4(16), be4(20));
    if (n >= 26 && h[0] == 'B' && h[1] == 'M') {
        const long long hh = static_cast<int32_t>(le4(22)); // negative for a top-down bitmap
        return set(static_cast<int32_t>(le4(18)) > 0 ? le4(18) : 0, hh < 0 ? -hh : hh);
    }
    if (n >= 30 && h.compare(0, 4, "RIFF") == 0 && h.compare(8, 4, "WEBP") == 0) {
        if (h.compare(12, 4, "VP8 ") == 0)
            return set(le2(26) & 0x3FFF, le2(28) & 0x3FFF);
        if (h.compare(12, 4, "VP8L") == 0 && n >= 25)
            return set(1 + (u8(21) | ((u8(22) & 0x3F) << 8)), 1 + ((u8(22) >> 6) | (u8(23) << 2) | ((u8(24) & 0x0F) << 10)));
        if (h.compare(12, 4, "VP8X") == 0)
            return set(1 + (u8(24) | (u8(25) << 8) | (u8(26) << 16)), 1 + (u8(27) | (u8(28) << 8) | (u8(29) << 16)));
        return false;
    }
    if (n >= 4 && u8(0) == 0xFF && u8(1) == 0xD8) { // JPEG: the first start-of-frame marker holds the size
        size_t i = 2;
        while (i + 9 < n) {
            if (u8(i) != 0xFF) {
                ++i;
                continue;
            }
            const unsigned m = u8(i + 1);
            if (m == 0xFF) {
                ++i;
                continue;
            }
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)
                return set(be2(i + 7), be2(i + 5));
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { // markers with no length
                i += 2;
                continue;
            }
            const size_t len = be2(i + 2);
            if (len < 2)
                return false;
            i += 2 + len;
        }
    }
    return false;
}

bool picture_size_of_file(const std::string &path, int &width, int &height)
{
    boost::nowide::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::string head(1024 * 1024, '\0');
    in.read(&head[0], std::streamsize(head.size()));
    head.resize(size_t(in.gcount()));
    return picture_size(head, width, height);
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
    if (c.first_layer) {
        // First-layer photo review (NIA Phase 9 item 8): an observation of the attached photo, said as one.
        o << "You look at a photo of the first layer of a 3D print, in the app Nozzle It All. The printer's own camera took "
             "it when the second layer began, so the print was still running. Say what you observe about the first layer "
             "in one to five short sentences, each saying where in the photo you see it (adhesion to the bed, lines too far "
             "apart or squashed, gaps, lifting corners, blobs, stringing); say what the photo does not show clearly enough "
             "to judge. Describe; do not guess at what you cannot see. Then propose at most "
          << SettingsAdvice::kMaxChanges
          << " changes to the listed settings for the next print, only where something you observed calls for it, each "
             "with a one-sentence reason. Use only the listed settings and values each allows. Proposing no change is a "
             "valid answer. Answer with one JSON object and nothing else, in this form:\n"
             "{\"summary\": \"...\", \"suggestions\": [{\"key\": \"setting key\", \"value\": \"new value\", \"reason\": \"...\"}]}\n\n";
        o << "Print: " << (c.file_name.empty() ? std::string("no name") : one_line(c.file_name)) << "\n";
        o << "The person's own words: " << (c.words.empty() ? std::string("nothing written") : one_line(c.words)) << "\n";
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
