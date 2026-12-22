#include "ColorDecomposeRecipe.hpp"

#include "FilamentMixer.hpp"
#include "Utils.hpp"
#include "nlohmann/json.hpp"
#include "FilamentKit.hpp"

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r {
namespace {

struct LabColor {
    double l{0.0};
    double a{0.0};
    double b{0.0};
};

struct StandardRecipeEntry {
    ColorDecomposeRecipeMode mode{ColorDecomposeRecipeMode::CMYW};
    std::string material;
    std::string source;
    std::vector<std::string> component_keys;
    std::vector<std::string> component_hexes;
    std::vector<int> ratios;
    std::string measured_hex;
    LabColor measured_lab;
};

static double srgb_to_linear(double v)
{
    v /= 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

static double xyz_to_lab_component(double v)
{
    constexpr double eps = 216.0 / 24389.0;
    constexpr double kappa = 24389.0 / 27.0;
    return v > eps ? std::cbrt(v) : (kappa * v + 16.0) / 116.0;
}

static LabColor rgb_to_lab(const ColorDecomposeRgb& rgb)
{
    const double r = srgb_to_linear(rgb.r);
    const double g = srgb_to_linear(rgb.g);
    const double b = srgb_to_linear(rgb.b);

    const double x = (0.4124564 * r + 0.3575761 * g + 0.1804375 * b) / 0.95047;
    const double y = (0.2126729 * r + 0.7151522 * g + 0.0721750 * b);
    const double z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * b) / 1.08883;

    const double fx = xyz_to_lab_component(x);
    const double fy = xyz_to_lab_component(y);
    const double fz = xyz_to_lab_component(z);

    return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

static std::string lab_to_srgb_hex(const LabColor& lab)
{
    constexpr double Xn = 0.95047, Yn = 1.0, Zn = 1.08883;

    auto f_inv = [](double t) -> double {
        constexpr double eps   = 216.0 / 24389.0;
        constexpr double kappa = 24389.0 / 27.0;
        const double t3 = t * t * t;
        return t3 > eps ? t3 : (t * 116.0 - 16.0) / kappa;
    };

    const double fy = (lab.l + 16.0) / 116.0;
    const double fx = lab.a / 500.0 + fy;
    const double fz = fy - lab.b / 200.0;

    const double X = Xn * f_inv(fx);
    const double Y = Yn * f_inv(fy);
    const double Z = Zn * f_inv(fz);

    double r =  3.2406 * X - 1.5372 * Y - 0.4986 * Z;
    double g = -0.9689 * X + 1.8758 * Y + 0.0415 * Z;
    double b =  0.0557 * X - 0.2040 * Y + 1.0570 * Z;

    auto gamma = [](double c) -> double {
        c = std::max(0.0, std::min(1.0, c));
        return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
    };
    auto u8 = [&](double c) -> int {
        return std::max(0, std::min(255, static_cast<int>(std::lround(gamma(c) * 255.0))));
    };

    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", u8(r), u8(g), u8(b));
    return std::string(buf);
}

static double delta_e76(const LabColor& a, const LabColor& b)
{
    return std::sqrt(std::pow(a.l - b.l, 2.0) + std::pow(a.a - b.a, 2.0) + std::pow(a.b - b.b, 2.0));
}

static bool material_matches(const std::string& a, const std::string& b)
{
    if (a.empty() || b.empty())
        return false;
    return a == b || a == b + " Basic" || b == a + " Basic";
}

// Every way of sharing 100 % among *n* filaments in 5 % steps, each share at least *least* %.
static void share_grid(size_t n, int least, int left, std::vector<int>& now, std::vector<std::vector<int>>& out)
{
    if (now.size() + 1 == n) {
        if (left >= least) {
            now.push_back(left);
            out.push_back(now);
            now.pop_back();
        }
        return;
    }
    for (int s = least; s <= left - least * int(n - now.size() - 1); s += 5) {
        now.push_back(s);
        share_grid(n, least, left - s, now, out);
        now.pop_back();
    }
}

// The smallest share a mix may have. With sub-layers a share prints as given, so 5 %. When whole layers alternate a
// small share is one layer in many of a colour that may show as stripes rather than a blend; until the Owner's
// swatch card is printed and measured, 20 % there (Owner, 2026-12-13: "Small shares only with sub-layers").
static std::atomic<bool> g_mix_stripes_allowed{false};

static int least_share(bool sublayer) { return sublayer ? 5 : 20; }

static const std::vector<std::vector<int>>& share_grid(size_t n, bool sublayer)
{
    // Both rules' grids for 2-4 filaments, made once: [0..4] when whole layers alternate, [5..9] with sub-layers.
    // (Two static arrays picked between with ?: read back empty for whole layers when built with g++ 13.3 at -O2;
    // the cause was not found. One vector made by one lambda does not show it; tested in the builder image.)
    static const std::vector<std::vector<std::vector<int>>> grids = [] {
        std::vector<std::vector<std::vector<int>>> g(10);
        for (const bool sub : {false, true})
            for (size_t count = 2; count <= 4; ++count) {
                std::vector<int> v;
                share_grid(count, least_share(sub), 100, v, g[(sub ? 5 : 0) + count]);
            }
        return g;
    }();
    return grids[(sublayer ? 5 : 0) + std::min<size_t>(n, 4)];
}

// A mix of the loaded filaments as it prints: which filaments (1-based), their shares and their colours, and what it
// makes.
struct PrintedMix {
    std::vector<unsigned int> indices;
    std::vector<std::string>  hexes;
    std::vector<int>          ratios;
    std::string               made_hex;
    LabColor                  made_lab;
};


static ColorDecomposeRecipeMode parse_mode(const std::string& s)
{
    if (s == "RYBW" || s == "RGBY")
        return ColorDecomposeRecipeMode::RYBW;
    return ColorDecomposeRecipeMode::CMYW;
}

static std::vector<StandardRecipeEntry> load_standard_entries()
{
    std::vector<StandardRecipeEntry> entries;
    const std::string path = resources_dir() + "/filament_mixing/standard_color_recipes.json";
    std::ifstream ifs(path);
    if (!ifs)
        return entries;

    nlohmann::json root = nlohmann::json::parse(ifs, nullptr, false);
    if (root.is_discarded() || !root.contains("entries") || !root["entries"].is_array())
        return entries;

    for (const auto& item : root["entries"]) {
        if (!item.is_object())
            continue;
        StandardRecipeEntry entry;
        entry.mode = parse_mode(item.value("mode", "CMYW"));
        entry.material = item.value("material", "");
        entry.source = item.value("source", "");
        entry.measured_hex = item.value("measured_rgb", "");

        if (item.contains("components") && item["components"].is_array()) {
            for (const auto& comp : item["components"]) {
                if (comp.is_object()) {
                    entry.component_keys.push_back(comp.value("key", ""));
                    entry.component_hexes.push_back(comp.value("rgb", ""));
                }
            }
        }
        if (item.contains("ratios") && item["ratios"].is_array()) {
            for (const auto& ratio : item["ratios"]) {
                if (ratio.is_number_integer())
                    entry.ratios.push_back(ratio.get<int>());
            }
        }
        if (item.contains("measured_lab") && item["measured_lab"].is_array() && item["measured_lab"].size() >= 3) {
            entry.measured_lab = {
                item["measured_lab"][0].get<double>(),
                item["measured_lab"][1].get<double>(),
                item["measured_lab"][2].get<double>()
            };
        } else {
            ColorDecomposeRgb measured_rgb;
            if (!color_decompose_hex_to_rgb(entry.measured_hex, measured_rgb))
                continue;
            entry.measured_lab = rgb_to_lab(measured_rgb);
        }

        if (entry.component_hexes.size() >= 2 && entry.component_hexes.size() == entry.ratios.size() &&
            !entry.measured_hex.empty())
            entries.push_back(std::move(entry));
    }
    return entries;
}

static const std::vector<StandardRecipeEntry>& standard_entries()
{
    static const std::vector<StandardRecipeEntry> entries = load_standard_entries();
    return entries;
}


} // namespace

std::string color_decompose_rgb_to_hex(const ColorDecomposeRgb& rgb)
{
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", rgb.r, rgb.g, rgb.b);
    return std::string(buf);
}

bool color_decompose_hex_to_rgb(const std::string& hex, ColorDecomposeRgb& out)
{
    if (hex.size() < 7 || hex[0] != '#')
        return false;
    unsigned r = 0, g = 0, b = 0;
    if (std::sscanf(hex.c_str(), "#%02x%02x%02x", &r, &g, &b) != 3)
        return false;
    out = {static_cast<unsigned char>(r), static_cast<unsigned char>(g), static_cast<unsigned char>(b)};
    return true;
}

double snap_mixed_share(double r)
{
    // The nearest fraction p/q with q up to 10; on a tie the smaller denominator (as it always was in ToolOrdering).
    double best_r   = r;
    double best_err = 1.0;
    for (int q = 1; q <= 10; ++q) {
        int p = (int) std::round(r * q);
        if (p < 0)
            p = 0;
        if (p > q)
            p = q;
        const double candidate = (double) p / q;
        const double err       = std::abs(candidate - r);
        if (err < best_err) {
            best_err = err;
            best_r   = candidate;
        }
    }
    return best_r;
}

std::vector<int> mixed_shares_as_printed(const std::vector<int>& ratios, bool sublayer)
{
    std::vector<double> shares;
    double              total = 0.;
    for (int r : ratios)
        total += std::max(0, r);
    for (int r : ratios)
        shares.push_back(total > 0. ? std::max(0, r) / total : 0.);
    if (!sublayer) {
        double sum = 0.;
        for (double& s : shares) {
            s = snap_mixed_share(s);
            sum += s;
        }
        if (sum > 0.)
            for (double& s : shares)
                s /= sum;
    }
    // Whole percent summing to 100, the largest remainders rounded up.
    std::vector<int>                    out(shares.size(), 0);
    std::vector<std::pair<double, size_t>> rest;
    int                                 given = 0;
    for (size_t i = 0; i < shares.size(); ++i) {
        out[i] = int(std::floor(shares[i] * 100. + 1e-9));
        given += out[i];
        rest.emplace_back(shares[i] * 100. - out[i], i);
    }
    std::sort(rest.begin(), rest.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t k = 0; given < 100 && k < rest.size(); ++k)
        if (shares[rest[k].second] > 0.) {
            ++out[rest[k].second];
            ++given;
        }
    return out;
}

// Every mix of these filaments, made once per set of filaments and mode: an import asks for many colours of the same
// filaments. Bounded: past 16 sets the oldest are forgotten.
static std::shared_ptr<const std::vector<PrintedMix>> printed_mixes(const std::vector<ColorDecomposePhysicalFilament>& filaments, bool sublayer)
{
    static std::mutex                                                              lock;
    static std::vector<std::pair<std::string, std::shared_ptr<const std::vector<PrintedMix>>>> made;
    // The kits' generation too: a newly fitted kit changes the predicted colours.
    // Four-color mixes are offered with sub-layers, or when stripes are allowed; the list is made once for each case.
    const bool four = sublayer || mix_stripes_allowed();
    std::string key = std::string(sublayer ? "s" : "a") + (four ? "4" : "3") + std::to_string(filament_kits_generation());
    for (const auto& f : filaments)
        key += "|" + std::to_string(f.filament_index) + f.color_hex + "/" + f.type;
    {
        std::lock_guard<std::mutex> guard(lock);
        for (const auto& [k, mixes] : made)
            if (k == key)
                return mixes;
    }
    auto       mixes = std::make_shared<std::vector<PrintedMix>>();
    std::set<std::string> seen;
    const size_t n = filaments.size();
    // 2 and 3 of all of them; 4 of the first six as given: the project's order with up to eight loaded, the nearest
    // first past eight (sorting by nearness for seven or eight would key the cache per colour and defeat it).
    const auto add = [&](const std::vector<size_t>& pick) {
        for (const std::vector<int>& grid : share_grid(pick.size(), sublayer)) {
            const std::vector<int> printed = mixed_shares_as_printed(grid, sublayer);
            PrintedMix             mix;
            for (size_t i = 0; i < pick.size(); ++i)
                if (printed[i] > 0) {
                    mix.indices.push_back(filaments[pick[i]].filament_index);
                    mix.hexes.push_back(filaments[pick[i]].color_hex);
                    mix.ratios.push_back(printed[i]);
                }
            if (mix.indices.size() < 2)
                continue;
            std::string id;
            for (size_t i = 0; i < mix.indices.size(); ++i)
                id += std::to_string(mix.indices[i]) + ":" + std::to_string(mix.ratios[i]) + ",";
            if (!seen.insert(id).second)
                continue;
            mix.made_hex = blend_color_multi(mix.hexes, mix.ratios);
            ColorDecomposeRgb rgb;
            if (!color_decompose_hex_to_rgb(mix.made_hex, rgb))
                continue;
            mix.made_lab = rgb_to_lab(rgb);
            mixes->push_back(std::move(mix));
        }
    };
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            add({i, j});
            for (size_t k = j + 1; k < n; ++k) {
                add({i, j, k});
                if (four && k < 6)
                    for (size_t l = k + 1; l < std::min<size_t>(n, 6); ++l)
                        add({i, j, k, l});
            }
        }
    std::lock_guard<std::mutex> guard(lock);
    if (made.size() >= 16)
        made.erase(made.begin());
    made.emplace_back(key, mixes);
    return mixes;
}

ColorDecomposeRecipeResult recommend_from_physical_filaments(
    const ColorDecomposeRgb& target,
    const std::vector<ColorDecomposePhysicalFilament>& physical_filaments,
    const std::string& preferred_material_type,
    bool sublayer)
{
    std::vector<ColorDecomposePhysicalFilament> candidates;
    for (const auto& filament : physical_filaments) {
        if (filament.is_mixed)
            continue;
        ColorDecomposeRgb ignored;
        if (!color_decompose_hex_to_rgb(filament.color_hex, ignored))
            continue;
        if (preferred_material_type.empty() || material_matches(filament.type, preferred_material_type))
            candidates.push_back(filament);
    }

    // Early exit: if a material-matched candidate has the exact target color,
    // return it as 100%. Downstream rejects single-component results (no mixed
    // slot created), which is correct -- the color already exists.
    const std::string target_hex = color_decompose_rgb_to_hex(target);
    for (const auto& cand : candidates) {
        ColorDecomposeRgb cand_rgb;
        if (!color_decompose_hex_to_rgb(cand.color_hex, cand_rgb))
            continue;
        if (color_decompose_rgb_to_hex(cand_rgb) == target_hex) {
            ColorDecomposeRecipeResult exact;
            exact.valid = true;
            exact.mode = ColorDecomposeRecipeMode::MaterialList;
            exact.matched_color_hex = cand.color_hex;
            ColorDecomposeRecipeComponent comp;
            comp.color_hex = cand.color_hex;
            comp.ratio = 100;
            comp.filament_index = cand.filament_index;
            exact.components.push_back(comp);
            return exact;
        }
    }

    if (candidates.size() < 2)
        candidates = physical_filaments;
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [](const auto& filament) {
        if (filament.is_mixed)
            return true;
        ColorDecomposeRgb ignored;
        return !color_decompose_hex_to_rgb(filament.color_hex, ignored);
    }), candidates.end());

    constexpr size_t kMaxCandidates = 8;
    if (candidates.size() > kMaxCandidates) {
        const LabColor target_lab = rgb_to_lab(target);
        std::sort(candidates.begin(), candidates.end(),
            [&target_lab](const ColorDecomposePhysicalFilament& a, const ColorDecomposePhysicalFilament& b) {
                ColorDecomposeRgb rgb_a, rgb_b;
                color_decompose_hex_to_rgb(a.color_hex, rgb_a);
                color_decompose_hex_to_rgb(b.color_hex, rgb_b);
                return delta_e76(target_lab, rgb_to_lab(rgb_a))
                     < delta_e76(target_lab, rgb_to_lab(rgb_b));
            });
        candidates.resize(kMaxCandidates);
    }

    ColorDecomposeRecipeResult best;
    double                     best_score = std::numeric_limits<double>::max();
    const LabColor             target_lab = rgb_to_lab(target);
    const PrintedMix*          nearest    = nullptr;
    const auto                 mixes      = printed_mixes(candidates, sublayer);
    for (const PrintedMix& mix : *mixes)
        if (const double d = delta_e76(target_lab, mix.made_lab); d < best_score) {
            best_score = d;
            nearest    = &mix;
        }
    if (nearest == nullptr)
        return best;
    best.valid             = true;
    best.mode              = ColorDecomposeRecipeMode::MaterialList;
    best.matched_color_hex = nearest->made_hex;
    for (size_t i = 0; i < nearest->indices.size(); ++i) {
        ColorDecomposeRecipeComponent comp;
        comp.color_hex      = nearest->hexes[i];
        comp.ratio          = nearest->ratios[i];
        comp.filament_index = nearest->indices[i];
        best.components.push_back(comp);
    }
    return best;
}

ColorDecomposeRecipeResult lookup_standard_recipe(
    const ColorDecomposeRgb& target,
    ColorDecomposeRecipeMode mode,
    const std::string& preferred_material_type)
{
    const LabColor target_lab = rgb_to_lab(target);
    ColorDecomposeRecipeResult best;
    double best_score = std::numeric_limits<double>::max();

    auto consider = [&](bool require_material_match) {
        for (const StandardRecipeEntry& entry : standard_entries()) {
            if (entry.mode != mode)
                continue;
            if (require_material_match && !material_matches(entry.material, preferred_material_type))
                continue;
            if (!require_material_match && !preferred_material_type.empty() && material_matches(entry.material, preferred_material_type))
                continue;

            const double score = delta_e76(target_lab, entry.measured_lab);
            if (score >= best_score)
                continue;

            best_score = score;
            best.valid = true;
            best.mode = mode;
            best.matched_color_hex = entry.measured_hex;
            best.components.clear();
            for (size_t i = 0; i < entry.component_hexes.size(); ++i) {
                ColorDecomposeRecipeComponent comp;
                comp.color_hex = entry.component_hexes[i];
                comp.base_color = i < entry.component_keys.size() ? entry.component_keys[i] : "";
                comp.ratio = entry.ratios[i];
                comp.filament_index = 0;
                best.components.push_back(comp);
            }
        }
    };

    consider(true);
    if (!best.valid)
        consider(false);
    return best;
}

std::string lookup_measured_blend_color(const std::vector<std::string>& component_hexes,
                                       const std::vector<int>& ratios)
{
    if (component_hexes.size() < 2 || component_hexes.size() != ratios.size())
        return {};

    auto normalize_hex = [](const std::string& hex) -> std::string {
        ColorDecomposeRgb rgb;
        if (!color_decompose_hex_to_rgb(hex, rgb))
            return {};
        char buf[8];
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", rgb.r, rgb.g, rgb.b);
        return std::string(buf);
    };

    // Stage 1: canonicalize input by sorting (hex, ratio) pairs so matching
    // is independent of the caller's component order.
    const size_t n = component_hexes.size();
    std::vector<std::pair<std::string, int>> in_pairs;
    in_pairs.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        std::string nh = normalize_hex(component_hexes[i]);
        if (nh.empty())
            return {};
        in_pairs.emplace_back(std::move(nh), ratios[i]);
    }
    std::sort(in_pairs.begin(), in_pairs.end());

    std::vector<std::string> in_hexes;
    std::vector<int> in_ratios;
    in_hexes.reserve(n);
    in_ratios.reserve(n);
    for (const auto& p : in_pairs) {
        in_hexes.push_back(p.first);
        in_ratios.push_back(p.second);
    }

    // Normalize ratios to sum=100 (callers may pass arbitrary weights,
    // e.g. MixedFilamentDialog uses ratio*10000).
    {
        int sum = 0;
        for (int r : in_ratios) sum += r;
        if (sum > 0 && sum != 100) {
            int new_sum = 0;
            for (size_t i = 0; i < in_ratios.size(); ++i) {
                in_ratios[i] = static_cast<int>(std::lround(
                    static_cast<double>(in_ratios[i]) * 100.0 / static_cast<double>(sum)));
                new_sum += in_ratios[i];
            }
            if (new_sum != 100) {
                auto it = std::max_element(in_ratios.begin(), in_ratios.end());
                *it += (100 - new_sum);
            }
        }
    }

    // Fall back to polynomial model for ratios outside the measured range.
    {
        bool out_of_range = false;
        if (n == 2) {
            for (int r : in_ratios)
                if (r < 20 || r > 80) { out_of_range = true; break; }
        } else {
            for (int r : in_ratios)
                if (r < 20) { out_of_range = true; break; }
        }
        if (out_of_range)
            return {};
    }

    // Stage 2: collect anchors with the same component hex set; try exact match.
    struct Anchor {
        std::vector<int> ratios;
        LabColor         lab;
        std::string      hex;
    };
    std::vector<Anchor> anchors;

    for (const StandardRecipeEntry& entry : standard_entries()) {
        if (entry.source != "measured" && entry.source != "interpolated")
            continue;
        if (entry.component_hexes.size() != n)
            continue;

        std::vector<std::pair<std::string, int>> e_pairs;
        e_pairs.reserve(n);
        for (size_t i = 0; i < n; ++i)
            e_pairs.emplace_back(normalize_hex(entry.component_hexes[i]), entry.ratios[i]);
        std::sort(e_pairs.begin(), e_pairs.end());

        bool same_set = true;
        for (size_t i = 0; i < n; ++i)
            if (e_pairs[i].first != in_hexes[i]) { same_set = false; break; }
        if (!same_set)
            continue;

        Anchor a;
        a.ratios.reserve(n);
        for (const auto& p : e_pairs) a.ratios.push_back(p.second);
        a.lab = entry.measured_lab;
        a.hex = entry.measured_hex;

        if (a.ratios == in_ratios)
            return a.hex;

        anchors.push_back(std::move(a));
    }

    if (anchors.size() < 2)
        return {};

    // Stage 3: interpolation in Lab space.
    if (n == 2) {
        // 1D linear interpolation along ratio[0].
        std::sort(anchors.begin(), anchors.end(),
                  [](const Anchor& a, const Anchor& b) { return a.ratios[0] < b.ratios[0]; });
        const double x = static_cast<double>(in_ratios[0]);
        size_t lo = 0;
        while (lo + 2 < anchors.size() && static_cast<double>(anchors[lo + 1].ratios[0]) <= x)
            ++lo;
        const Anchor& a0 = anchors[lo];
        const Anchor& a1 = anchors[lo + 1];
        const double span = static_cast<double>(a1.ratios[0] - a0.ratios[0]);
        const double t = span > 0.0 ? (x - static_cast<double>(a0.ratios[0])) / span : 0.0;
        return lab_to_srgb_hex({a0.lab.l + t * (a1.lab.l - a0.lab.l),
                                a0.lab.a + t * (a1.lab.a - a0.lab.a),
                                a0.lab.b + t * (a1.lab.b - a0.lab.b)});
    }

    // 3+ color: IDW (p=2) with 3 nearest anchors in the (ratio[0], ratio[1]) plane.
    const double ra = static_cast<double>(in_ratios[0]);
    const double rb = static_cast<double>(in_ratios[1]);
    std::vector<std::pair<double, const Anchor*>> dists;
    dists.reserve(anchors.size());
    for (const Anchor& a : anchors) {
        const double d = std::sqrt(std::pow(ra - static_cast<double>(a.ratios[0]), 2.0) +
                                   std::pow(rb - static_cast<double>(a.ratios[1]), 2.0));
        if (d == 0.0)
            return a.hex;
        dists.emplace_back(d, &a);
    }
    const size_t k = std::min(static_cast<size_t>(3), dists.size());
    std::partial_sort(dists.begin(), dists.begin() + k, dists.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
    double num_l = 0.0, num_a = 0.0, num_b = 0.0, den = 0.0;
    for (size_t j = 0; j < k; ++j) {
        const double w = 1.0 / (dists[j].first * dists[j].first);
        num_l += w * dists[j].second->lab.l;
        num_a += w * dists[j].second->lab.a;
        num_b += w * dists[j].second->lab.b;
        den += w;
    }
    return lab_to_srgb_hex({num_l / den, num_a / den, num_b / den});
}

double color_decompose_lab_distance(const std::string& a_hex, const std::string& b_hex)
{
    const auto lab = [](const std::string& hex, double out[3]) {
        ColorDecomposeRgb c;
        if (!color_decompose_hex_to_rgb(hex, c))
            return false;
        const auto lin = [](double v) { v /= 255.; return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        const double r = lin(c.r), g = lin(c.g), b = lin(c.b);
        const double x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047, y = 0.2126 * r + 0.7152 * g + 0.0722 * b,
                     z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
        const auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16. / 116.; };
        out[0] = 116. * f(y) - 16.;
        out[1] = 500. * (f(x) - f(y));
        out[2] = 200. * (f(y) - f(z));
        return true;
    };
    double p[3], q[3];
    if (!lab(a_hex, p) || !lab(b_hex, q))
        return 1e9;
    return std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
}

bool loaded_filament_preferred(double loaded_distance, double mix_distance)
{
    // About as close as the mix (within 3), or already looking right and the mix not at least twice as close (measured:
    // a planter's light grey walls went to a white-and-brown mix 6.2 from the grey although the loaded white was 10.0
    // from it).
    return loaded_distance <= mix_distance + 3.0 ||
           (loaded_distance <= kColorDecomposeLooksRight && loaded_distance <= 2.0 * mix_distance);
}

ColorDecomposeChoice choose_loaded_filament_or_mix(const std::string& wanted_hex,
                                                   const std::vector<ColorDecomposePhysicalFilament>& loaded,
                                                   bool sublayer)
{
    ColorDecomposeChoice out;
    ColorDecomposeRgb    target;
    if (!color_decompose_hex_to_rgb(wanted_hex, target))
        return out;
    const ColorDecomposeRecipeResult recipe = recommend_from_physical_filaments(target, loaded, std::string(), sublayer);
    // A loaded filament at least about as close as the mix is taken instead: a mix only where it is clearly closer
    // (measured: a near-white was given green and white 20/80 although a white filament was loaded).
    double      single_d = 1e9;
    std::string single_hex;
    for (const ColorDecomposePhysicalFilament& f : loaded)
        if (!f.is_mixed)
            if (const double d = color_decompose_lab_distance(f.color_hex, wanted_hex); d < single_d) {
                single_d           = d;
                single_hex         = f.color_hex;
                out.filament_index = f.filament_index;
            }
    out.made_hex = single_hex;
    out.is_far      = single_d > kColorDecomposeFar && single_d < 1e9;
    const double mix_d = recipe.valid && !recipe.matched_color_hex.empty() ? color_decompose_lab_distance(recipe.matched_color_hex, wanted_hex) : 1e9;
    if (out.filament_index > 0 && loaded_filament_preferred(single_d, mix_d)) {
        out.decided = true;
        return out;
    }
    if (!recipe.valid || recipe.components.empty())
        return out;
    if (recipe.components.size() == 1) { // a loaded filament is that colour already
        out.filament_index = recipe.components.front().filament_index;
        out.made_hex       = recipe.matched_color_hex;
        out.is_far            = mix_d > kColorDecomposeFar;
        out.decided        = out.filament_index > 0;
        return out;
    }
    std::vector<unsigned int> components;
    std::vector<int>          ratios;
    for (const ColorDecomposeRecipeComponent& c : recipe.components) {
        if (c.filament_index == 0) // a base colour that is not loaded: no mix of the loaded filaments
            return out;
        components.push_back(c.filament_index);
        ratios.push_back(c.ratio);
    }
    out.filament_index = 0;
    out.components     = std::move(components);
    out.ratios         = std::move(ratios);
    out.made_hex       = recipe.matched_color_hex.empty() ? wanted_hex : recipe.matched_color_hex;
    out.is_far            = mix_d > kColorDecomposeFar;
    out.decided        = true;
    return out;
}

void set_mix_stripes_allowed(bool allowed) { g_mix_stripes_allowed = allowed; }
bool mix_stripes_allowed() { return g_mix_stripes_allowed; }

} // namespace Slic3r
