#include "SwatchCard.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>

#include <boost/filesystem.hpp>
#include <nlohmann/json.hpp>

#include "ColorDecomposeRecipe.hpp"
#include "Utils.hpp"

namespace Slic3r {
namespace {

using Rgb = std::array<double, 3>;

double srgb_to_linear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double linear_to_srgb(double x)
{
    x = std::clamp(x, 0., 1.);
    return x >= 0.0031308 ? 1.055 * std::pow(x, 1. / 2.4) - 0.055 : 12.92 * x;
}

bool hex_to_rgb8(const std::string &hex, std::array<int, 3> &out)
{
    unsigned r = 0, g = 0, b = 0;
    if (hex.size() != 7 || hex[0] != '#' || std::sscanf(hex.c_str(), "#%02x%02x%02x", &r, &g, &b) != 3)
        return false;
    out = {int(r), int(g), int(b)};
    return true;
}

std::string rgb8_to_hex(int r, int g, int b)
{
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
    return buf;
}

Rgb linear_of(const std::array<int, 3> &c) { return {srgb_to_linear(c[0] / 255.), srgb_to_linear(c[1] / 255.), srgb_to_linear(c[2] / 255.)}; }

Rgb lab_of_linear(const Rgb &l0)
{
    Rgb l;
    for (size_t i = 0; i < 3; ++i)
        l[i] = std::clamp(l0[i], 1e-6, 1.);
    const double X = (0.4124 * l[0] + 0.3576 * l[1] + 0.1805 * l[2]) / 0.95047;
    const double Y = 0.2126 * l[0] + 0.7152 * l[1] + 0.0722 * l[2];
    const double Z = (0.0193 * l[0] + 0.1192 * l[1] + 0.9505 * l[2]) / 1.08883;
    auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16. / 116.; };
    return {116. * f(Y) - 16., 500. * (f(X) - f(Y)), 200. * (f(Y) - f(Z))};
}

double distance(const Rgb &a, const Rgb &b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }

// Kubelka-Munk: the reflectance of an opaque layer with this K/S, and the K/S of a reflectance.
double km_reflectance(double ks) { return 1. + ks - std::sqrt(ks * ks + 2. * ks); }
double km_ks(double R)
{
    R = std::clamp(R, 1e-4, 0.9999);
    return (1. - R) * (1. - R) / (2. * R);
}

// Nelder-Mead minimisation of *f* from *x0* with initial steps *step*; at most *max_evals* evaluations.
std::vector<double> nelder_mead(const std::function<double(const std::vector<double> &)> &f, std::vector<double> x0, double step, int max_evals)
{
    const size_t n = x0.size();
    std::vector<std::vector<double>> pts(n + 1, x0);
    for (size_t i = 0; i < n; ++i)
        pts[i + 1][i] += step;
    std::vector<double> val(n + 1);
    int evals = 0;
    for (size_t i = 0; i <= n; ++i, ++evals)
        val[i] = f(pts[i]);
    while (evals < max_evals) {
        std::vector<size_t> order(n + 1);
        for (size_t i = 0; i <= n; ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return val[a] < val[b]; });
        const size_t best = order[0], worst = order[n], second = order[n - 1];
        if (std::abs(val[worst] - val[best]) < 1e-7 * (1. + std::abs(val[best])))
            break;
        std::vector<double> c(n, 0.);
        for (size_t i = 0; i <= n; ++i)
            if (i != worst)
                for (size_t k = 0; k < n; ++k)
                    c[k] += pts[i][k] / double(n);
        auto along = [&](double t) {
            std::vector<double> p(n);
            for (size_t k = 0; k < n; ++k)
                p[k] = c[k] + t * (pts[worst][k] - c[k]);
            return p;
        };
        std::vector<double> r = along(-1.);
        const double fr = f(r);
        ++evals;
        if (fr < val[best]) {
            std::vector<double> e = along(-2.);
            const double fe = f(e);
            ++evals;
            if (fe < fr) { pts[worst] = e; val[worst] = fe; }
            else { pts[worst] = r; val[worst] = fr; }
        } else if (fr < val[second]) {
            pts[worst] = r; val[worst] = fr;
        } else {
            std::vector<double> k = along(fr < val[worst] ? -0.5 : 0.5);
            const double fk = f(k);
            ++evals;
            if (fk < std::min(fr, val[worst])) {
                pts[worst] = k; val[worst] = fk;
            } else {
                for (size_t i = 0; i <= n; ++i)
                    if (i != best) {
                        for (size_t q = 0; q < n; ++q)
                            pts[i][q] = pts[best][q] + 0.5 * (pts[i][q] - pts[best][q]);
                        val[i] = f(pts[i]);
                        ++evals;
                    }
            }
        }
    }
    return pts[size_t(std::min_element(val.begin(), val.end()) - val.begin())];
}

bool in_range(double v, double lo, double hi) { return std::isfinite(v) && v >= lo && v <= hi; }

} // namespace

bool swatch_card_id_is_safe(const std::string &id)
{
    if (id.empty() || id.size() > 64)
        return false;
    for (const char ch : id) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (!(c < 128 && (std::isalnum(c) || c == '-' || c == '_')))
            return false;
    }
    return true;
}

std::vector<SwatchTile> swatch_card_tiles(size_t n, bool sublayer, size_t max_tiles)
{
    std::vector<SwatchTile> tiles;
    if (n < 2 || n > 4)
        return tiles;
    for (size_t i = 0; i < n; ++i)
        tiles.push_back({{i}, {100}});
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
            tiles.push_back({{i, j}, {50, 50}});
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            tiles.push_back({{i, j}, {25, 75}});
            tiles.push_back({{i, j}, {75, 25}});
        }
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
            for (size_t k = j + 1; k < n; ++k)
                tiles.push_back({{i, j, k}, {33, 33, 34}});
    if (n == 4)
        tiles.push_back({{0, 1, 2, 3}, {25, 25, 25, 25}});
    if (sublayer)
        for (size_t i = 0; i < n; ++i)
            for (size_t j = i + 1; j < n; ++j) {
                tiles.push_back({{i, j}, {10, 90}});
                tiles.push_back({{i, j}, {90, 10}});
            }
    if (tiles.size() > max_tiles)
        tiles.resize(max_tiles);
    return tiles;
}

std::array<double, 2> swatch_tile_offset(const SwatchCard &card, size_t index)
{
    const int cols = std::max(1, card.columns);
    return {double(int(index) % cols) * card.pitch, double(int(index) / cols) * card.pitch};
}

std::string swatch_card_to_json(const SwatchCard &card)
{
    nlohmann::json root;
    root["id"]       = card.id;
    root["kit_name"] = card.kit_name;
    root["sublayer"] = card.sublayer;
    root["standing"] = card.standing;
    root["columns"]  = card.columns;
    root["tile"]     = card.tile;
    root["pitch"]    = card.pitch;
    root["height"]   = card.height;
    root["filaments"] = nlohmann::json::array();
    for (size_t i = 0; i < card.filaments.size(); ++i) {
        nlohmann::json f;
        f["name"] = card.filaments[i].name;
        f["hex"]  = card.filaments[i].hex;
        if (card.filaments[i].td > 0.)
            f["td"] = card.filaments[i].td;
        if (i < card.slots.size())
            f["slot"] = card.slots[i];
        root["filaments"].push_back(f);
    }
    root["tiles"] = nlohmann::json::array();
    for (const SwatchTile &t : card.tiles)
        root["tiles"].push_back({{"filaments", t.filaments}, {"ratios", t.ratios}});
    return root.dump(1);
}

bool swatch_card_from_json(const std::string &json_text, SwatchCard &out)
{
    const nlohmann::json root = nlohmann::json::parse(json_text, nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("filaments") || !root.contains("tiles") ||
        !root["filaments"].is_array() || !root["tiles"].is_array())
        return false;
    SwatchCard card;
    try {
        card.id       = root.value("id", "");
        card.kit_name = root.value("kit_name", "");
        card.sublayer = root.value("sublayer", false);
        card.standing = root.value("standing", false); // a card saved before standing cards is flat
        card.columns  = root.value("columns", 6); // range-checked below: a bad file is refused, not repaired
        card.tile     = root.value("tile", 14.);
        card.pitch    = root.value("pitch", 18.);
        card.height   = root.value("height", 3.);
        for (const nlohmann::json &f : root["filaments"]) {
            KitFilament k;
            k.name = f.value("name", "");
            k.hex  = f.value("hex", "");
            k.td   = f.value("td", 0.);
            std::array<int, 3> rgb;
            if (!hex_to_rgb8(k.hex, rgb))
                return false;
            k.hex = rgb8_to_hex(rgb[0], rgb[1], rgb[2]); // one spelling, so colours compare
            card.filaments.push_back(k);
            card.slots.push_back(f.value("slot", 0));
        }
        for (const nlohmann::json &t : root["tiles"]) {
            SwatchTile tile;
            tile.filaments = t.at("filaments").get<std::vector<size_t>>();
            tile.ratios    = t.at("ratios").get<std::vector<int>>();
            if (tile.filaments.empty() || tile.filaments.size() > 4 || tile.filaments.size() != tile.ratios.size())
                return false;
            int sum = 0;
            for (size_t k = 0; k < tile.filaments.size(); ++k) {
                if (tile.filaments[k] >= card.filaments.size() || tile.ratios[k] <= 0 || tile.ratios[k] > 100)
                    return false;
                sum += tile.ratios[k];
            }
            if (sum != 100 || card.tiles.size() >= kMaxSwatchTiles)
                return false;
            card.tiles.push_back(tile);
        }
    } catch (const std::exception &) {
        return false;
    }
    // The file is the user's to edit: everything that sizes or places a tile must be finite and within reason.
    if (!swatch_card_id_is_safe(card.id) || card.filaments.size() < 2 || card.filaments.size() > 4 || card.tiles.empty() ||
        card.columns < 1 || card.columns > 12 || !in_range(card.tile, 2., 50.) || !in_range(card.pitch, card.tile, 100.) ||
        !in_range(card.height, 0.4, 20.))
        return false;
    for (size_t i = 0; i < card.filaments.size(); ++i) {
        if (!in_range(card.filaments[i].td, 0., 1000.))
            return false;
        for (size_t j = 0; j < i; ++j)
            if (card.filaments[j].hex == card.filaments[i].hex) // a kit tells its filaments apart by colour
                return false;
    }
    out = std::move(card);
    return true;
}

std::string swatch_cards_dir() { return data_dir().empty() ? std::string() : data_dir() + "/filament_mixing/cards"; }

bool save_swatch_card(const SwatchCard &card, const std::string &dir)
{
    namespace fs = boost::filesystem;
    if (dir.empty() || !swatch_card_id_is_safe(card.id))
        return false;
    boost::system::error_code ec;
    fs::create_directories(dir, ec);
    // Written beside and renamed over, so a reader never sees half a card.
    const fs::path path = fs::path(dir) / (card.id + ".json"), temp = fs::path(dir) / (card.id + ".json.tmp");
    {
        std::ofstream ofs(temp.string(), std::ios::binary | std::ios::trunc);
        if (!ofs)
            return false;
        ofs << swatch_card_to_json(card);
        if (!ofs.good()) {
            ofs.close();
            fs::remove(temp, ec);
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

bool remove_swatch_card(const std::string &id, const std::string &dir)
{
    namespace fs = boost::filesystem;
    if (dir.empty() || !swatch_card_id_is_safe(id))
        return false;
    boost::system::error_code ec;
    return fs::remove(fs::path(dir) / (id + ".json"), ec) && !ec;
}

std::vector<SwatchCard> load_swatch_cards(const std::string &dir)
{
    namespace fs = boost::filesystem;
    std::vector<SwatchCard> cards;
    boost::system::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec))
        return cards;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        // Plain files only: not a link, a folder or a device that happens to end in .json.
        boost::system::error_code entry_ec; // not the iteration's own: a failed status must not end the listing
        if (it->path().extension() != ".json" || fs::symlink_status(it->path(), entry_ec).type() != fs::regular_file)
            continue;
        std::ifstream ifs(it->path().string());
        std::stringstream ss;
        ss << ifs.rdbuf();
        SwatchCard card;
        if (swatch_card_from_json(ss.str(), card))
            cards.push_back(std::move(card));
    }
    std::sort(cards.begin(), cards.end(), [](const SwatchCard &a, const SwatchCard &b) { return a.id > b.id; });
    return cards;
}

std::vector<std::array<double, 2>> swatch_tile_centres(const SwatchCard &card, const std::array<double, 2> &first,
                                                       const std::array<double, 2> &row_end)
{
    std::vector<std::array<double, 2>> out;
    const int    cols = std::max(1, std::min(card.columns, int(card.tiles.size())));
    const double span = double(cols - 1) * card.pitch;
    const double dx = row_end[0] - first[0], dy = row_end[1] - first[1];
    if (cols < 2 || span <= 0. || dx * dx + dy * dy < 1.)
        return out;
    // Pixels per mm along the row, and the row direction turned a quarter clockwise (image y grows downwards).
    const double ux = dx / span, uy = dy / span;
    const double vx = -uy, vy = ux;
    for (size_t i = 0; i < card.tiles.size(); ++i) {
        const auto o = swatch_tile_offset(card, i);
        out.push_back({first[0] + o[0] * ux + o[1] * vx, first[1] + o[0] * uy + o[1] * vy});
    }
    return out;
}

double swatch_sample_radius(const SwatchCard &card, const std::array<double, 2> &first, const std::array<double, 2> &row_end)
{
    const int    cols = std::max(1, std::min(card.columns, int(card.tiles.size())));
    const double span = double(cols - 1) * card.pitch;
    if (cols < 2 || span <= 0.)
        return 0.;
    const double px_per_mm = std::hypot(row_end[0] - first[0], row_end[1] - first[1]) / span;
    return 0.25 * card.tile * px_per_mm;
}

std::string sample_photo_color(const unsigned char *rgb, int width, int height, const std::array<double, 2> &centre, double radius)
{
    if (rgb == nullptr || width <= 0 || height <= 0 || !std::isfinite(centre[0]) || !std::isfinite(centre[1]) || !std::isfinite(radius) ||
        radius < 0.5 || radius > double(std::max(width, height)))
        return {};
    const int x0 = std::max(0, int(std::floor(centre[0] - radius))), x1 = std::min(width - 1, int(std::ceil(centre[0] + radius)));
    const int y0 = std::max(0, int(std::floor(centre[1] - radius))), y1 = std::min(height - 1, int(std::ceil(centre[1] + radius)));
    std::array<std::vector<int>, 3> ch;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            if ((x - centre[0]) * (x - centre[0]) + (y - centre[1]) * (y - centre[1]) > radius * radius)
                continue;
            const unsigned char *p = rgb + (size_t(y) * size_t(width) + size_t(x)) * 3;
            for (size_t c = 0; c < 3; ++c)
                ch[c].push_back(p[c]);
        }
    if (ch[0].empty())
        return {};
    std::array<int, 3> m;
    for (size_t c = 0; c < 3; ++c) {
        auto mid = ch[c].begin() + ch[c].size() / 2;
        std::nth_element(ch[c].begin(), mid, ch[c].end());
        m[c] = *mid;
    }
    return rgb8_to_hex(m[0], m[1], m[2]);
}

std::string white_balanced(const std::string &hex, const std::string &white_hex)
{
    std::array<int, 3> c, w;
    if (!hex_to_rgb8(hex, c))
        return hex;
    if (white_hex.empty() || !hex_to_rgb8(white_hex, w))
        return hex;
    const Rgb lc = linear_of(c), lw = linear_of(w);
    const double grey = 0.2126 * lw[0] + 0.7152 * lw[1] + 0.0722 * lw[2];
    // A "white" this dark is not a paper in good light: balancing on it would amplify noise, so it is not used.
    if (grey < kMinWhiteLuminance)
        return hex;
    std::array<int, 3> out;
    for (size_t i = 0; i < 3; ++i) {
        const double gain = lw[i] > 1e-4 ? grey / lw[i] : 1.;
        out[i] = int(std::lround(linear_to_srgb(lc[i] * gain) * 255.));
    }
    return rgb8_to_hex(out[0], out[1], out[2]);
}

SwatchFit fit_swatch_card(const SwatchCard &card, const std::vector<std::string> &measured)
{
    SwatchFit fit;
    const size_t n = card.filaments.size();
    struct Read { size_t index; const SwatchTile *tile; std::vector<double> w; Rgb lab; };
    std::vector<Read> reads;
    std::vector<bool> seen(n, false);
    std::vector<int>  alone(n, -1);
    for (size_t i = 0; i < card.tiles.size() && i < measured.size(); ++i) {
        std::array<int, 3> c;
        if (!hex_to_rgb8(measured[i], c))
            continue;
        const SwatchTile &t = card.tiles[i];
        std::vector<int> shares = t.filaments.size() == 1 ? std::vector<int>{100} : mixed_shares_as_printed(t.ratios, card.sublayer);
        Read r{i, &t, {}, lab_of_linear(linear_of(c))};
        for (size_t k = 0; k < t.filaments.size(); ++k) {
            r.w.push_back(k < shares.size() ? shares[k] / 100. : 0.);
            if (r.w.back() > 0.)
                seen[t.filaments[k]] = true;
        }
        if (t.filaments.size() == 1)
            alone[t.filaments[0]] = int(i);
        reads.push_back(std::move(r));
    }
    if (n < 2 || std::find(seen.begin(), seen.end(), false) != seen.end() || reads.size() < n + 3) {
        fit.error = "Too few tiles were read to fit the kit: every filament must show in a tile read, and at least three more tiles than filaments.";
        return fit;
    }
    // Parameters: per filament log K (R, G, B) and log S; the first filament's S is 1 (only ratios between filaments matter).
    // Layout of p: [K0r K0g K0b] then for j >= 1: [Kr Kg Kb S] -> index of filament j's first K is 3 + 4 (j - 1).
    auto index_k = [](size_t j) { return j == 0 ? size_t(0) : 3 + 4 * (j - 1); };
    auto unpack2 = [&](const std::vector<double> &p, std::vector<Rgb> &K, std::vector<double> &S) {
        K.assign(n, Rgb{});
        S.assign(n, 1.);
        for (size_t j = 0; j < n; ++j) {
            const size_t b = index_k(j);
            for (size_t c = 0; c < 3; ++c)
                K[j][c] = std::exp(std::clamp(p[b + c], -14., 8.));
            if (j > 0)
                S[j] = std::exp(std::clamp(p[b + 3], -8., 8.));
        }
    };
    auto predict = [&](const Read &r, const std::vector<Rgb> &K, const std::vector<double> &S) {
        Rgb k{}, lin{};
        double s = 0.;
        for (size_t q = 0; q < r.tile->filaments.size(); ++q) {
            const size_t j = r.tile->filaments[q];
            for (size_t c = 0; c < 3; ++c)
                k[c] += r.w[q] * K[j][c];
            s += r.w[q] * S[j];
        }
        for (size_t c = 0; c < 3; ++c)
            lin[c] = km_reflectance(k[c] / std::max(s, 1e-9));
        return lin;
    };
    auto cost = [&](const std::vector<double> &p) {
        std::vector<Rgb> K;
        std::vector<double> S;
        unpack2(p, K, S);
        double sum = 0.;
        for (const Read &r : reads)
            sum += distance(lab_of_linear(predict(r, K, S)), r.lab);
        return sum / double(reads.size());
    };
    // Start: each filament's K/S from its tile alone (or its listed colour), scattering 1.
    std::vector<double> p(4 * n - 1, 0.);
    for (size_t j = 0; j < n; ++j) {
        std::array<int, 3> c;
        if (!(alone[j] >= 0 && hex_to_rgb8(measured[size_t(alone[j])], c)) && !hex_to_rgb8(card.filaments[j].hex, c))
            c = {128, 128, 128};
        const Rgb lin = linear_of(c);
        for (size_t q = 0; q < 3; ++q)
            p[index_k(j) + q] = std::log(km_ks(lin[q]));
    }
    double best = cost(p);
    for (int round = 0; round < 6; ++round) {
        std::vector<double> next = nelder_mead(cost, p, round == 0 ? 0.7 : 0.3, 4000 * int(p.size()));
        const double c = cost(next);
        const bool better = c < best - 1e-4;
        if (c < best) { best = c; p = next; }
        if (!better && round > 1)
            break;
    }
    std::vector<Rgb> K;
    std::vector<double> S;
    unpack2(p, K, S);
    fit.kit.name   = card.kit_name;
    fit.kit.id     = filament_kit_id(card.kit_name);
    for (size_t j = 0; j < n; ++j) {
        KitFilament f = card.filaments[j];
        f.fitted = true;
        f.K      = K[j];
        f.S      = S[j];
        fit.kit.filaments.push_back(f);
    }
    for (size_t i = 0; i < card.tiles.size(); ++i)
        fit.tile_error.push_back(-1.);
    // The errors reported are those of the kit returned, tile by tile; the mean is theirs.
    double sum = 0.;
    for (const Read &r : reads) {
        const double e         = distance(lab_of_linear(predict(r, K, S)), r.lab);
        fit.tile_error[r.index] = e;
        fit.max_error          = std::max(fit.max_error, e);
        sum += e;
    }
    fit.mean_error = sum / double(reads.size());
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Fitted from swatch card %s: %zu tiles, mean dE76 %.1f, worst %.1f", card.id.c_str(), reads.size(),
                  fit.mean_error, fit.max_error);
    fit.kit.source = buf;
    fit.ok         = true;
    return fit;
}

} // namespace Slic3r
