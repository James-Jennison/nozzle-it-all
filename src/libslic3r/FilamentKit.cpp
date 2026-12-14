#include "FilamentKit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include <boost/filesystem.hpp>
#include <nlohmann/json.hpp>

#include "Utils.hpp"

namespace Slic3r {
namespace {

// "#RRGGBB" in upper case, or "" when *hex* is not a 6-digit colour.
std::string canonical_hex(const std::string &hex)
{
    if (hex.size() != 7 || hex[0] != '#')
        return {};
    std::string out = "#";
    for (size_t i = 1; i < 7; ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(hex[i])))
            return {};
        out += static_cast<char>(std::toupper(static_cast<unsigned char>(hex[i])));
    }
    return out;
}

double linear_to_srgb(double x)
{
    x = std::clamp(x, 0., 1.);
    return x >= 0.0031308 ? 1.055 * std::pow(x, 1. / 2.4) - 0.055 : 12.92 * x;
}

} // namespace

bool FilamentKit::fitted() const
{
    return !filaments.empty() && std::all_of(filaments.begin(), filaments.end(), [](const KitFilament &f) { return f.fitted; });
}

int FilamentKit::find(const std::string &hex) const
{
    const std::string h = canonical_hex(hex);
    if (h.empty())
        return -1;
    for (size_t i = 0; i < filaments.size(); ++i)
        if (filaments[i].hex == h)
            return int(i);
    return -1;
}

bool parse_filament_kit(const std::string &json_text, const std::string &id, FilamentKit &out)
{
    const nlohmann::json root = nlohmann::json::parse(json_text, nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("filaments") || !root["filaments"].is_array())
        return false;
    FilamentKit kit;
    kit.id     = id;
    kit.name   = root.value("kit", id);
    kit.source = root.value("source", "");
    for (const nlohmann::json &item : root["filaments"]) {
        if (!item.is_object() || !item.contains("hex") || !item["hex"].is_string())
            return false;
        KitFilament f;
        f.name = item.value("name", "");
        f.hex  = canonical_hex(item["hex"].get<std::string>());
        if (f.hex.empty())
            return false;
        if (item.contains("td") && item["td"].is_number())
            f.td = std::max(0., item["td"].get<double>());
        if (item.contains("K") && item["K"].is_array() && item["K"].size() == 3 && item.contains("S") && item["S"].is_number()) {
            bool ok = true;
            for (size_t c = 0; c < 3; ++c) {
                ok = ok && item["K"][c].is_number() && item["K"][c].get<double>() >= 0.;
                if (ok)
                    f.K[c] = item["K"][c].get<double>();
            }
            f.S      = item["S"].get<double>();
            f.fitted = ok && f.S > 0. && std::isfinite(f.S);
        }
        kit.filaments.push_back(std::move(f));
    }
    if (kit.filaments.empty())
        return false;
    out = std::move(kit);
    return true;
}

std::vector<FilamentKit> load_filament_kits(const std::string &dir)
{
    namespace fs = boost::filesystem;
    std::vector<FilamentKit> kits;
    boost::system::error_code ec;
    if (!fs::is_directory(dir, ec))
        return kits;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        if (p.extension() != ".json" || !fs::is_regular_file(p, ec))
            continue;
        std::ifstream ifs(p.string());
        std::stringstream ss;
        ss << ifs.rdbuf();
        FilamentKit kit;
        if (parse_filament_kit(ss.str(), p.stem().string(), kit))
            kits.push_back(std::move(kit));
    }
    std::sort(kits.begin(), kits.end(), [](const FilamentKit &a, const FilamentKit &b) { return a.id < b.id; });
    return kits;
}

const std::vector<FilamentKit> &filament_kits()
{
    static const std::vector<FilamentKit> kits = load_filament_kits(resources_dir() + "/filament_mixing/kits");
    return kits;
}

std::string kit_mix_color(const FilamentKit &kit, const std::vector<size_t> &indices, const std::vector<double> &weights)
{
    if (indices.empty() || indices.size() != weights.size())
        return {};
    std::array<double, 3> K{};
    double S = 0., total = 0.;
    for (size_t i = 0; i < indices.size(); ++i) {
        if (indices[i] >= kit.filaments.size() || !kit.filaments[indices[i]].fitted)
            return {};
        const double w = std::max(0., weights[i]);
        const KitFilament &f = kit.filaments[indices[i]];
        for (size_t c = 0; c < 3; ++c)
            K[c] += w * f.K[c];
        S += w * f.S;
        total += w;
    }
    if (total <= 0. || S <= 0.)
        return {};
    char buf[8];
    int  rgb[3];
    for (size_t c = 0; c < 3; ++c) {
        const double ks = K[c] / S;
        const double R  = 1. + ks - std::sqrt(ks * ks + 2. * ks);
        rgb[c]          = int(std::lround(linear_to_srgb(R) * 255.));
    }
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", rgb[0], rgb[1], rgb[2]);
    return buf;
}

std::string kit_blend_color(const std::vector<FilamentKit> &kits, const std::vector<std::string> &hex_colors,
                            const std::vector<int> &weights)
{
    if (hex_colors.size() < 2 || hex_colors.size() != weights.size())
        return {};
    for (const FilamentKit &kit : kits) {
        if (!kit.fitted())
            continue;
        std::vector<size_t> indices;
        std::vector<double> w;
        bool all = true;
        for (size_t i = 0; i < hex_colors.size() && all; ++i) {
            if (weights[i] <= 0)
                continue;
            const int idx = kit.find(hex_colors[i]);
            all = idx >= 0;
            if (all) {
                indices.push_back(size_t(idx));
                w.push_back(double(weights[i]));
            }
        }
        if (all && !indices.empty())
            return kit_mix_color(kit, indices, w);
    }
    return {};
}

} // namespace Slic3r
