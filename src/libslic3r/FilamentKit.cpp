#include "FilamentKit.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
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

namespace {
std::mutex                                       g_kits_lock;
std::shared_ptr<const std::vector<FilamentKit>>  g_kits;
std::atomic<unsigned>                            g_kits_generation{0};

std::shared_ptr<const std::vector<FilamentKit>> read_all_kits()
{
    std::vector<FilamentKit> kits;
    if (const std::string user = user_filament_kits_dir(); !user.empty())
        kits = load_filament_kits(user);
    for (FilamentKit &k : kits)
        k.user = true;
    if (!resources_dir().empty())
        for (FilamentKit &k : load_filament_kits(resources_dir() + "/filament_mixing/kits"))
            kits.push_back(std::move(k));
    return std::make_shared<const std::vector<FilamentKit>>(std::move(kits));
}
} // namespace

std::string user_filament_kits_dir()
{
    return data_dir().empty() ? std::string() : data_dir() + "/filament_mixing/kits";
}

std::shared_ptr<const std::vector<FilamentKit>> filament_kits()
{
    std::lock_guard<std::mutex> guard(g_kits_lock);
    if (!g_kits)
        g_kits = read_all_kits();
    return g_kits;
}

void reload_filament_kits()
{
    auto kits = read_all_kits();
    std::lock_guard<std::mutex> guard(g_kits_lock);
    g_kits = std::move(kits);
    ++g_kits_generation;
}

unsigned filament_kits_generation() { return g_kits_generation.load(); }

std::string filament_kit_to_json(const FilamentKit &kit)
{
    nlohmann::json root;
    root["kit"]    = kit.name;
    root["source"] = kit.source;
    root["filaments"] = nlohmann::json::array();
    for (const KitFilament &f : kit.filaments) {
        nlohmann::json item;
        item["name"] = f.name;
        item["hex"]  = f.hex;
        if (f.td > 0.)
            item["td"] = f.td;
        if (f.fitted) {
            item["K"] = {f.K[0], f.K[1], f.K[2]};
            item["S"] = f.S;
        }
        root["filaments"].push_back(item);
    }
    return root.dump(1);
}

bool save_filament_kit(const FilamentKit &kit, const std::string &dir)
{
    namespace fs = boost::filesystem;
    if (dir.empty() || kit.id.empty())
        return false;
    boost::system::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path path = fs::path(dir) / (kit.id + ".json");
    const fs::path temp = fs::path(dir) / (kit.id + ".json.tmp");
    {
        std::ofstream ofs(temp.string(), std::ios::binary | std::ios::trunc);
        if (!ofs)
            return false;
        ofs << filament_kit_to_json(kit);
        if (!ofs.good()) {
            ofs.close();
            fs::remove(temp, ec);
            return false;
        }
    }
    // A kit saved under a name already used replaces it; the one replaced is kept beside it as <id>.json.previous.
    // If it cannot be kept, nothing is replaced: the old kit stays and the save is reported as failed.
    if (fs::exists(path, ec)) {
        boost::system::error_code copy_ec;
        fs::copy_file(path, fs::path(dir) / (kit.id + ".json.previous"), fs::copy_options::overwrite_existing, copy_ec);
        if (copy_ec) {
            boost::system::error_code ignored;
            fs::remove(temp, ignored);
            return false;
        }
    }
    fs::rename(temp, path, ec);
    if (ec) {
        boost::system::error_code ignored;
        fs::remove(temp, ignored);
        return false;
    }
    return true;
}

std::string filament_kit_id(const std::string &name)
{
    std::string id;
    for (const char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) && c < 128)
            id += static_cast<char>(std::tolower(c));
        else if (!id.empty() && id.back() != '-')
            id += '-';
    }
    while (!id.empty() && id.back() == '-')
        id.pop_back();
    return id.empty() ? std::string("kit") : id.substr(0, 64);
}

namespace {

// The two-constant Kubelka-Munk reflectance of the mix per linear channel; false when it cannot be predicted.
bool kit_mix_linear(const FilamentKit &kit, const std::vector<size_t> &indices, const std::vector<double> &weights,
                    std::array<double, 3> &out)
{
    if (indices.empty() || indices.size() != weights.size())
        return false;
    std::array<double, 3> K{};
    double S = 0., total = 0.;
    for (size_t i = 0; i < indices.size(); ++i) {
        if (indices[i] >= kit.filaments.size() || !kit.filaments[indices[i]].fitted)
            return false;
        const double w = std::max(0., weights[i]);
        const KitFilament &f = kit.filaments[indices[i]];
        for (size_t c = 0; c < 3; ++c)
            K[c] += w * f.K[c];
        S += w * f.S;
        total += w;
    }
    if (total <= 0. || S <= 0.)
        return false;
    for (size_t c = 0; c < 3; ++c) {
        const double ks = K[c] / S;
        out[c]          = 1. + ks - std::sqrt(ks * ks + 2. * ks);
    }
    return true;
}

constexpr double kWhiteReferenceMinL      = 70.; ///< CIE L*: lighter than a light grey
constexpr double kWhiteReferenceMaxChroma = 20.; ///< CIE a*b* chroma: off-whites and naturals, not a pastel

double srgb_to_linear(double x) { return x > 0.04045 ? std::pow((x + 0.055) / 1.055, 2.4) : x / 12.92; }

} // namespace

std::array<double, 3> kit_white_balance(const FilamentKit &kit)
{
    std::array<double, 3> gain{1., 1., 1.};
    if (!kit.user || !kit.fitted())
        return gain;
    // The lightest filament as the kit predicts it on its own.
    int                   lightest = -1;
    double                best     = -1.;
    std::array<double, 3> lightest_r{};
    for (size_t i = 0; i < kit.filaments.size(); ++i) {
        std::array<double, 3> r{};
        if (!kit_mix_linear(kit, {i}, {1.}, r))
            continue;
        const double y = 0.2126 * r[0] + 0.7152 * r[1] + 0.0722 * r[2];
        if (y > best) {
            best       = y;
            lightest   = int(i);
            lightest_r = r;
        }
    }
    const std::string hex = lightest >= 0 ? canonical_hex(kit.filaments[size_t(lightest)].hex) : std::string();
    if (hex.empty())
        return gain;
    std::array<double, 3> own{};
    for (size_t c = 0; c < 3; ++c)
        own[c] = srgb_to_linear(std::stoi(hex.substr(1 + 2 * c, 2), nullptr, 16) / 255.);
    // Only a white (light, nearly neutral) filament is a reference for the light: a kit without one (e.g. translucent
    // C, M, Y only) is left as fitted. CIE L*a*b* of the filament's own colour, D65.
    const auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16. / 116.; };
    const double X = (0.4124 * own[0] + 0.3576 * own[1] + 0.1805 * own[2]) / 0.95047;
    const double Y = 0.2126 * own[0] + 0.7152 * own[1] + 0.0722 * own[2];
    const double Z = (0.0193 * own[0] + 0.1192 * own[1] + 0.9505 * own[2]) / 1.08883;
    const double L = 116. * f(Y) - 16., a = 500. * (f(X) - f(Y)), b = 200. * (f(Y) - f(Z));
    if (L < kWhiteReferenceMinL || std::hypot(a, b) > kWhiteReferenceMaxChroma)
        return gain;
    // A channel the reference barely reflects says nothing about the light in it: left unscaled.
    for (size_t c = 0; c < 3; ++c)
        if (lightest_r[c] > 0.01)
            gain[c] = std::clamp(own[c] / lightest_r[c], 0.2, 5.);
    return gain;
}

std::string kit_mix_color(const FilamentKit &kit, const std::vector<size_t> &indices, const std::vector<double> &weights,
                          bool balanced)
{
    std::array<double, 3> R{};
    if (!kit_mix_linear(kit, indices, weights, R))
        return {};
    const std::array<double, 3> gain = balanced ? kit_white_balance(kit) : std::array<double, 3>{1., 1., 1.};
    char buf[8];
    int  rgb[3];
    for (size_t c = 0; c < 3; ++c)
        rgb[c] = int(std::lround(linear_to_srgb(R[c] * gain[c]) * 255.));
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", rgb[0], rgb[1], rgb[2]);
    return buf;
}

std::string kit_blend_color(const std::vector<FilamentKit> &kits, const std::vector<std::string> &hex_colors,
                            const std::vector<int> &weights)
{
    if (hex_colors.size() < 2 || hex_colors.size() != weights.size())
        return {};
    // A filament is known by its colour only. The user's own kits come first: a kit fitted from the user's card for
    // filaments NIA also ships (Bambu PLA Basic refitted) is what their printer made, so it replaces the shipped one.
    // Two kits of the same kind holding every colour of the mix (e.g. two translucent CMY sets whose spools carry the
    // same hexes) cannot be told apart: neither is used, and the mix keeps the general mixer, as it would with no kit.
    for (const bool users : {true, false}) {
        std::string found;
        int         holding = 0;
        for (const FilamentKit &kit : kits) {
            if (!kit.fitted() || kit.user != users)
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
            if (all && !indices.empty()) {
                if (++holding > 1)
                    return {};
                found = kit_mix_color(kit, indices, w, /*balanced=*/true);
            }
        }
        if (holding == 1)
            return found;
    }
    return {};
}

} // namespace Slic3r
