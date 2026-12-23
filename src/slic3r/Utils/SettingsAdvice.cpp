#include "SettingsAdvice.hpp"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <string_view>
#include <memory>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#include "libslic3r/Config.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/Printability.hpp"

namespace Slic3r { namespace SettingsAdvice {

namespace {
// With a decimal point whatever the locale: the text is read by a program, and a German locale would write "0,2".
std::string number(double v) { return float_to_string_decimal_point(v); }

std::string trimmed(std::string s)
{
    const auto not_space = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
    return s;
}


bool scalar(ConfigOptionType type)
{
    return type == coFloat || type == coInt || type == coPercent || type == coBool || type == coEnum;
}

// The value as the configuration writes it, if the setting can take it; empty otherwise.
std::string accepted(const ConfigOptionDef &def, std::string value, const Plate &plate)
{
    value = trimmed(value);
    if (value.empty() || value.size() > 40)
        return {};
    if (def.type == coBool) {
        if (value == "true" || value == "on")
            value = "1";
        else if (value == "false" || value == "off")
            value = "0";
        if (value != "1" && value != "0")
            return {};
    }
    if (def.type == coEnum && !def.has_enum_value(value))
        return {};
    std::unique_ptr<ConfigOption> opt(def.create_default_option());
    if (!opt || !opt->deserialize(value))
        return {};
    if (def.type == coFloat || def.type == coPercent || def.type == coInt) {
        const double v = def.type == coInt ? double(opt->getInt()) : opt->getFloat();
        if (!(v == v) || v < def.min || v > def.max)
            return {};
        // A layer cannot be thicker than the nozzle is wide; the slicer would refuse it.
        if ((def.opt_key == "layer_height" || def.opt_key == "initial_layer_print_height") && (v <= 0. || v > plate.nozzle))
            return {};
        // Nor outside the range the printer's profile gives for its layers.
        if (def.opt_key == "layer_height" && ((plate.min_layer > 0. && v < plate.min_layer) || (plate.max_layer > 0. && v > plate.max_layer)))
            return {};
    }
    return opt->serialize();
}

std::string allowed_of(const ConfigOptionDef &def)
{
    switch (def.type) {
    case coBool: return "1 (on) or 0 (off)";
    case coEnum: {
        // Quoted, since a value can hold a space ("no ironing").
        std::string s = "one of";
        for (size_t i = 0; i < def.enum_values.size(); ++i)
            s += (i == 0 ? " \"" : ", \"") + def.enum_values[i] + "\"";
        return s;
    }
    default: {
        const std::string unit = def.type == coPercent ? "%" : def.sidetext.empty() ? "" : " " + def.sidetext;
        std::string       s    = def.type == coInt ? "a whole number" : def.type == coPercent ? "a percentage" : "a number";
        if (def.min > -FLT_MAX && def.max < FLT_MAX)
            s += " from " + number(def.min) + " to " + number(def.max) + unit;
        else if (def.min > -FLT_MAX)
            s += " of at least " + number(def.min) + unit;
        else if (def.max < FLT_MAX)
            s += " of at most " + number(def.max) + unit;
        else if (!unit.empty())
            s += ", in" + unit;
        return s;
    }
    }
}

// The JSON objects in *text*, in order: an answer may come in a code block or after a sentence. The work is bounded
// whatever comes back: only the first kMaxReplyBytes are read, a candidate nested deeper than kMaxDepth is passed over
// without being parsed, at most kMaxCandidates candidates are parsed and at most kMaxScans starts are examined.
std::vector<nlohmann::json> objects_in(const std::string &reply)
{
    const std::string_view text(reply.data(), std::min(reply.size(), kMaxReplyBytes));
    std::vector<nlohmann::json> out;
    size_t                      candidates = 0, scans = 0;
    for (size_t pos = text.find('{'); pos != std::string_view::npos && candidates < kMaxCandidates && scans++ < kMaxScans;
         pos = text.find('{', pos + 1)) {
        int    depth = 0, deepest = 0;
        bool   in_str = false, esc = false;
        size_t end    = std::string_view::npos;
        for (size_t i = pos; i < text.size() && end == std::string_view::npos; ++i) {
            const char c = text[i];
            if (in_str) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') in_str = false;
            } else if (c == '"') in_str = true;
            else if (c == '{' || c == '[') deepest = std::max(deepest, ++depth);
            else if ((c == '}' || c == ']') && --depth == 0) end = i;
        }
        if (end == std::string_view::npos)
            continue; // not closed from here; a later '{' may still start one
        if (text[end] != '}' || deepest > kMaxDepth) {
            pos = end; // not an object, or too deep to read: skip all of it
            continue;
        }
        ++candidates;
        nlohmann::json j = nlohmann::json::parse(text.substr(pos, end - pos + 1), nullptr, false);
        if (!j.is_discarded() && j.is_object()) {
            out.push_back(std::move(j));
            pos = end;
        }
    }
    return out;
}

std::string text_of(const nlohmann::json &v)
{
    if (v.is_string())
        return v.get<std::string>();
    if (v.is_boolean())
        return v.get<bool>() ? "1" : "0";
    if (v.is_number_integer())
        return std::to_string(v.get<long long>());
    if (v.is_number())
        return number(v.get<double>());
    return {};
}
} // namespace

const std::vector<std::string> &keys()
{
    static const std::vector<std::string> list = {
        "layer_height",  "initial_layer_print_height", "wall_loops",   "top_shell_layers",        "bottom_shell_layers", "sparse_infill_density",
        "sparse_infill_pattern", "top_surface_pattern", "only_one_wall_top", "enable_support", "support_type",        "support_threshold_angle",
        "brim_type",     "brim_width",                 "seam_position", "ironing_type"};
    return list;
}

std::string finding_text(const Printability::Finding &f, const std::string &name)
{
    using K = Printability::Kind;
    const auto round = [](double v, double step) { return number(std::round(v / step) * step); };
    switch (f.kind) {
    case K::Overhang: return name + ": about " + round(f.amount, 1) + " mm2 of surface leans out more than 45 degrees.";
    case K::Bridge: return name + ": about " + round(f.amount, 1) + " mm2 faces straight down above the bed.";
    case K::ThinWall: return name + ": about " + round(f.amount, 1) + " mm2 of wall is thinner than two lines (thinnest " + round(f.other, .01) + " mm).";
    case K::Adhesion: return name + ": " + round(f.other, 1) + " mm tall on " + round(f.amount, 1) + " mm2 of contact with the bed.";
    case K::TooClose: return name + ": " + round(f.amount, .1) + " mm from another object.";
    case K::OffBed: return name + ": reaches past the edge of the printable area.";
    case K::TooTall: return name + ": " + round(f.amount, 1) + " mm tall, more than the printer's " + round(f.other, 1) + " mm.";
    case K::OpenEdges: return name + ": the surface has " + round(f.amount, 1) + " open edges and " + round(f.other, 1) + " edges shared by more than two faces.";
    case K::UnevenBottom: return name + ": the bottom is not flat: it touches the bed on " + round(f.amount, 1) + " mm2 of about " + round(f.other, 1) + " mm2.";
    }
    return name;
}

std::vector<Setting> settings_of(const DynamicPrintConfig &config)
{
    std::vector<Setting> out;
    for (const std::string &key : keys()) {
        const ConfigOptionDef *def = print_config_def.get(key);
        if (def == nullptr || !scalar(def->type) || !config.has(key))
            continue;
        out.push_back({key, def->full_label.empty() ? def->label : def->full_label, config.opt_serialize(key), allowed_of(*def)});
    }
    return out;
}

std::string clipped(std::string s, size_t limit)
{
    if (s.size() <= limit)
        return s;
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80)
        --end;
    s.resize(end);
    return s;
}

std::string prompt(const Plate &plate)
{
    std::ostringstream o;
    o << "You advise on 3D printing settings in the app Nozzle It All. Below are a plate about to be sliced, the likely "
         "problems the app read from the models' shapes (estimates, not measurements), and some of the print settings "
         "with their current values. Say in one to three short sentences what matters most for this plate, then propose "
         "at most "
      << kMaxChanges
      << " changes to the listed settings, only where a change helps this plate, each with a one-sentence reason. Use "
         "only the listed settings and values each allows. Proposing no change is a valid answer. Never claim the print "
         "will succeed. Answer with one JSON object and nothing else, in this form:\n"
         "{\"summary\": \"...\", \"suggestions\": [{\"key\": \"setting key\", \"value\": \"new value\", \"reason\": \"...\"}]}\n\n";
    o << "Printer: " << (plate.printer.empty() ? std::string("not known") : plate.printer) << ", nozzle " << number(plate.nozzle) << " mm\n";
    o << "Process preset: " << (plate.process.empty() ? std::string("not known") : plate.process) << "\n";
    o << "Filaments:\n";
    if (plate.filaments.empty())
        o << "- not known\n";
    for (const std::string &f : plate.filaments)
        o << "- " << f << "\n";
    o << "Objects on the plate:\n";
    if (plate.objects.empty())
        o << "- none\n";
    for (const std::string &line : plate.objects)
        o << "- " << line << "\n";
    o << "Likely problems:\n";
    if (plate.findings.empty())
        o << "- none found\n";
    for (const std::string &line : plate.findings)
        o << "- " << line << "\n";
    o << settings_section(plate);
    return o.str();
}

std::string settings_section(const Plate &plate)
{
    std::ostringstream o;
    o << "Settings (key: current value; name; what it may be set to):\n";
    for (const Setting &s : plate.settings)
    {
        std::string range; // the printer's layer range, as far as its profile gives it
        if (s.key == "layer_height")
            range = plate.min_layer > 0. && plate.max_layer > 0. ? ", and from " + number(plate.min_layer) + " to " + number(plate.max_layer) + " mm on this printer" :
                    plate.min_layer > 0.                          ? ", and at least " + number(plate.min_layer) + " mm on this printer" :
                    plate.max_layer > 0.                          ? ", and at most " + number(plate.max_layer) + " mm on this printer" : "";
        o << "- " << s.key << ": " << (!s.varies         ? s.value :
                                      s.value.empty() ? std::string("differs by object (see their own settings above)") :
                                                        "differs by object (see their own settings above), " + s.value + " where an object has none")
          << "; " << s.label << "; " << s.allowed << range << "\n";
    }
    return o.str();
}

Advice parse(const std::string &reply, const Plate &plate)
{
    Advice out;
    for (const nlohmann::json &j : objects_in(reply)) {
        if (!j.contains("summary") || !j["summary"].is_string() || !j.contains("suggestions") || !j["suggestions"].is_array())
            continue;
        out.ok      = true;
        out.summary = clipped(trimmed(j["summary"].get<std::string>()), 800);
        std::set<std::string> seen;
        for (const nlohmann::json &item : j["suggestions"]) {
            const auto take = [&]() -> bool {
                if (!item.is_object() || out.changes.size() >= kMaxChanges)
                    return false;
                const std::string key = item.contains("key") ? text_of(item["key"]) : std::string();
                const auto setting = std::find_if(plate.settings.begin(), plate.settings.end(), [&key](const Setting &s) { return s.key == key; });
                const ConfigOptionDef *def = print_config_def.get(key);
                if (setting == plate.settings.end() || def == nullptr || !seen.insert(key).second)
                    return false;
                const std::string value = accepted(*def, item.contains("value") ? text_of(item["value"]) : std::string(), plate);
                if (value.empty() || (!setting->varies && value == setting->value)) // a setting that differs by object changes some
                    return false;
                const std::string reason = item.contains("reason") ? clipped(trimmed(text_of(item["reason"])), 300) : std::string();
                if (reason.empty())
                    return false;
                out.changes.push_back({key, setting->label, setting->varies ? std::string() : setting->value, value, reason});
                return true;
            };
            if (!take())
                ++out.dropped;
        }
        break;
    }
    return out;
}

}} // namespace Slic3r::SettingsAdvice
