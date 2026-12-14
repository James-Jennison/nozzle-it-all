#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <nlohmann/json.hpp>

#include <array>
#include <functional>
#include <limits>
#include <cmath>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>

#include "libslic3r/ColorDecomposeRecipe.hpp"
#include "libslic3r/FilamentKit.hpp"
#include "libslic3r/SwatchCard.hpp"

using namespace Slic3r;

namespace {
std::array<double, 3> swatch_test_lab(const std::string &hex)
{
    auto lin = [](double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
    double l[3];
    for (int i = 0; i < 3; ++i)
        l[i] = lin(std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16) / 255.);
    const double X = (0.4124 * l[0] + 0.3576 * l[1] + 0.1805 * l[2]) / 0.95047, Y = 0.2126 * l[0] + 0.7152 * l[1] + 0.0722 * l[2],
                 Z = (0.0193 * l[0] + 0.1192 * l[1] + 0.9505 * l[2]) / 1.08883;
    auto f = [](double v) { return v > 0.008856 ? std::cbrt(v) : 7.787 * v + 16. / 116.; };
    return {116. * f(Y) - 16., 500. * (f(X) - f(Y)), 200. * (f(Y) - f(Z))};
}
double swatch_test_de(const std::string &a, const std::string &b)
{
    const auto p = swatch_test_lab(a), q = swatch_test_lab(b);
    return std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
}
// Bambu PLA Basic C, M, Y, W optics as shipped (resources/filament_mixing/kits/bambu-pla-basic.json).
FilamentKit swatch_test_truth()
{
    FilamentKit kit;
    kit.name = "truth";
    auto add = [&](const char *name, const char *hex, std::array<double, 3> K, double S) {
        KitFilament f;
        f.name = name; f.hex = hex; f.K = K; f.S = S; f.fitted = true;
        kit.filaments.push_back(f);
    };
    add("Cyan", "#0086D6", {5.05765, 0.61827, 0.11467}, 0.63788);
    add("Magenta", "#EC008C", {0.30171, 5.6781, 1.00681}, 1.8646);
    add("Yellow", "#F4EE2A", {0.0, 0.04960, 9.50800}, 1.07700);
    add("White", "#FFFFFF", {0.04890, 0.03330, 0.0}, 0.96700);
    return kit;
}
SwatchCard swatch_test_card(bool sublayer)
{
    SwatchCard card;
    card.id       = "card-test";
    card.kit_name = "Test CMYW";
    card.sublayer = sublayer;
    for (const KitFilament &f : swatch_test_truth().filaments) {
        KitFilament k;
        k.name = f.name;
        k.hex  = f.hex;
        card.filaments.push_back(k);
    }
    card.slots = {1, 2, 3, 4};
    card.tiles = swatch_card_tiles(4, sublayer, 28);
    return card;
}
// The colour each tile would photograph as, if the filaments had the true optics: the mix at its shares as they print.
std::vector<std::string> swatch_test_photo(const SwatchCard &card, const FilamentKit &truth)
{
    std::vector<std::string> out;
    for (const SwatchTile &t : card.tiles) {
        std::vector<int> shares = t.filaments.size() == 1 ? std::vector<int>{100} : mixed_shares_as_printed(t.ratios, card.sublayer);
        std::vector<double> w(shares.begin(), shares.end());
        out.push_back(kit_mix_color(truth, t.filaments, w));
    }
    return out;
}
} // namespace

TEST_CASE("A swatch card holds each filament alone, then pairs, threes and all four", "[SwatchCard]")
{
    const auto whole = swatch_card_tiles(4, false, 100);
    CHECK(whole.size() == 4 + 6 + 12 + 4 + 1);
    for (size_t i = 0; i < 4; ++i) {
        REQUIRE(whole[i].filaments == std::vector<size_t>{i});
        CHECK(whole[i].ratios == std::vector<int>{100});
    }
    // Whole layers alternate: no share under 20 %.
    for (const SwatchTile &t : whole)
        for (int r : t.ratios)
            CHECK(r >= 20);
    const auto sub = swatch_card_tiles(4, true, 100);
    CHECK(sub.size() == whole.size() + 12);
    CHECK(sub.back().ratios == std::vector<int>{90, 10});
    // Held to the slots there are, most useful first.
    CHECK(swatch_card_tiles(4, true, 20).size() == 20);
    CHECK(swatch_card_tiles(2, false, 100).size() == 2 + 1 + 2);
    CHECK(swatch_card_tiles(1, false, 100).empty());
    CHECK(swatch_card_tiles(5, false, 100).empty());
}

TEST_CASE("A swatch card is kept and read back as it was made", "[SwatchCard]")
{
    const SwatchCard card = swatch_test_card(true);
    SwatchCard back;
    REQUIRE(swatch_card_from_json(swatch_card_to_json(card), back));
    CHECK(back.id == card.id);
    CHECK(back.kit_name == card.kit_name);
    CHECK(back.sublayer);
    CHECK_FALSE(back.standing);
    CHECK(back.slots == card.slots);
    REQUIRE(back.tiles.size() == card.tiles.size());
    CHECK(back.tiles[7].filaments == card.tiles[7].filaments);
    CHECK(back.tiles[7].ratios == card.tiles[7].ratios);
    CHECK(back.filaments[2].hex == "#F4EE2A");
    SwatchCard bad;
    CHECK_FALSE(swatch_card_from_json("{}", bad));
    CHECK_FALSE(swatch_card_from_json(R"({"id": "x", "filaments": [{"hex": "#000000"}, {"hex": "#FFFFFF"}], "tiles": [{"filaments": [2], "ratios": [100]}]})", bad));
}

TEST_CASE("Tile centres in a photo follow the two clicks, turned and scaled", "[SwatchCard]")
{
    SwatchCard card = swatch_test_card(false); // 27 tiles, 6 to a row, 18 mm apart
    // 2 px per mm, the card straight: the row's last tile 5 x 18 x 2 = 180 px right of tile 1.
    auto c = swatch_tile_centres(card, {100., 100.}, {280., 100.});
    REQUIRE(c.size() == card.tiles.size());
    CHECK(std::abs(c[5][0] - 280.) < 1e-9);
    CHECK(std::abs(c[6][0] - 100.) < 1e-9);
    CHECK(std::abs(c[6][1] - 136.) < 1e-9); // the next row 36 px further down
    CHECK(std::abs(swatch_sample_radius(card, {100., 100.}, {280., 100.}) - 7.) < 1e-9);
    // The card turned a quarter clockwise in the photo: rows run down, later rows to the left.
    c = swatch_tile_centres(card, {300., 100.}, {300., 280.});
    CHECK(std::abs(c[6][0] - 264.) < 1e-9);
    CHECK(std::abs(c[6][1] - 100.) < 1e-9);
    CHECK(swatch_tile_centres(card, {1., 1.}, {1., 1.}).empty());
}

TEST_CASE("A tile's colour is the median inside its circle, and a white paper balances the photo", "[SwatchCard]")
{
    const int w = 40, h = 30;
    std::vector<unsigned char> img(size_t(w * h * 3), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            unsigned char *p = &img[size_t((y * w + x) * 3)];
            p[0] = 200; p[1] = 100; p[2] = 50;
        }
    img[size_t((15 * w + 20) * 3)] = 0; // one dark speck does not move a median
    CHECK(sample_photo_color(img.data(), w, h, {20., 15.}, 5.) == "#C86432");
    CHECK(sample_photo_color(img.data(), w, h, {500., 500.}, 5.).empty());
    // A warm paper reads neutral after balancing, at its own lightness.
    const std::string paper = white_balanced("#F0E0D0", "#F0E0D0");
    const auto lab = swatch_test_lab(paper);
    CHECK(std::abs(lab[1]) < 1.5);
    CHECK(std::abs(lab[2]) < 1.5);
    CHECK(white_balanced("#123456", "") == "#123456");
}

TEST_CASE("A kit fitted from a swatch card's tiles predicts mixes the card did not hold", "[SwatchCard]")
{
    const FilamentKit truth = swatch_test_truth();
    const SwatchCard  card  = swatch_test_card(false);
    const SwatchFit   fit   = fit_swatch_card(card, swatch_test_photo(card, truth));
    REQUIRE(fit.ok);
    CHECK(fit.kit.fitted());
    CHECK(fit.kit.name == "Test CMYW");
    CHECK(fit.kit.id == "test-cmyw");
    CHECK(fit.mean_error < 1.5);
    // Mixes not on the card: small shares (as sub-layers print them) and other three-filament mixes.
    const std::vector<std::pair<std::vector<size_t>, std::vector<double>>> others = {
        {{0, 3}, {10, 90}}, {{1, 3}, {15, 85}}, {{2, 3}, {5, 95}}, {{0, 1, 3}, {20, 30, 50}}, {{0, 1, 2, 3}, {10, 20, 20, 50}}, {{1, 2}, {60, 40}}};
    double worst = 0.;
    for (const auto &[idx, w] : others)
        worst = std::max(worst, swatch_test_de(kit_mix_color(fit.kit, idx, w), kit_mix_color(truth, idx, w)));
    CHECK(worst < 4.);

    // Too few tiles read: no fit, and it says why.
    std::vector<std::string> few(card.tiles.size());
    few[0] = "#0086D6";
    few[1] = "#EC008C";
    const SwatchFit none = fit_swatch_card(card, few);
    CHECK_FALSE(none.ok);
    CHECK_FALSE(none.error.empty());
}

TEST_CASE("A fitted kit is saved, read back and named safely", "[SwatchCard][FilamentKit]")
{
    FilamentKit kit = swatch_test_truth();
    kit.name   = "My U1 kit";
    kit.id     = filament_kit_id(kit.name);
    kit.source = "test";
    CHECK(kit.id == "my-u1-kit");
    CHECK(filament_kit_id("  ") == "kit");
    CHECK(filament_kit_id("Full Spectrum / Pearl White!") == "full-spectrum-pearl-white");
    FilamentKit back;
    REQUIRE(parse_filament_kit(filament_kit_to_json(kit), kit.id, back));
    CHECK(back.fitted());
    CHECK(back.name == "My U1 kit");
    REQUIRE(back.filaments.size() == 4);
    CHECK(std::abs(back.filaments[1].K[1] - 5.6781) < 1e-9);
    CHECK(kit_mix_color(back, {0, 3}, {1., 1.}) == kit_mix_color(kit, {0, 3}, {1., 1.}));
}

TEST_CASE("A card file that is malformed or out of range is refused", "[SwatchCard]")
{
    const SwatchCard good = swatch_test_card(false);
    SwatchCard back;
    REQUIRE(swatch_card_from_json(swatch_card_to_json(good), back));
    auto refused = [&](const std::function<void(SwatchCard &)> &spoil) {
        SwatchCard c = good;
        spoil(c);
        SwatchCard out;
        return !swatch_card_from_json(swatch_card_to_json(c), out);
    };
    CHECK(refused([](SwatchCard &c) { c.tiles[5].ratios = {0, 100}; }));
    CHECK(refused([](SwatchCard &c) { c.tiles[5].ratios = {50, 40}; }));
    CHECK(refused([](SwatchCard &c) { c.tiles[5].ratios = {-10, 110}; }));
    CHECK(refused([](SwatchCard &c) { c.id = "../outside"; }));
    CHECK(refused([](SwatchCard &c) { c.id = "a/b"; }));
    CHECK(refused([](SwatchCard &c) { c.tile = 0.; }));
    CHECK(refused([](SwatchCard &c) { c.pitch = c.tile - 1.; }));
    CHECK(refused([](SwatchCard &c) { c.height = 1000.; }));
    CHECK(refused([](SwatchCard &c) { c.columns = 0; }));
    CHECK(refused([](SwatchCard &c) { c.filaments.push_back(c.filaments[0]); c.filaments.push_back(c.filaments[0]); }));
    CHECK(swatch_card_id_is_safe("card-20261213-142233"));
    CHECK_FALSE(swatch_card_id_is_safe(""));
    CHECK_FALSE(swatch_card_id_is_safe(".."));
}

TEST_CASE("Sampling and balancing refuse what they cannot use", "[SwatchCard]")
{
    std::vector<unsigned char> img(size_t(10 * 10 * 3), 200);
    CHECK(sample_photo_color(img.data(), 10, 10, {std::nan(""), 5.}, 2.).empty());
    CHECK(sample_photo_color(img.data(), 10, 10, {5., 5.}, std::numeric_limits<double>::infinity()).empty());
    CHECK(sample_photo_color(img.data(), 10, 10, {5., 5.}, 2.) == "#C8C8C8");
    // A near-black "white paper" is not used to balance.
    CHECK(white_balanced("#806040", "#0A0805") == "#806040");
}

TEST_CASE("A fit's reported errors are those of the kit it returns", "[SwatchCard]")
{
    const FilamentKit truth = swatch_test_truth();
    const SwatchCard  card  = swatch_test_card(false);
    std::vector<std::string> photo = swatch_test_photo(card, truth);
    photo[9] = "#7F7F7F"; // one tile off, so the errors are not all near zero
    const SwatchFit fit = fit_swatch_card(card, photo);
    REQUIRE(fit.ok);
    double sum = 0., worst = 0.;
    for (size_t i = 0; i < card.tiles.size(); ++i) {
        std::vector<int> shares = card.tiles[i].filaments.size() == 1 ? std::vector<int>{100} : mixed_shares_as_printed(card.tiles[i].ratios, false);
        const double e = swatch_test_de(kit_mix_color(fit.kit, card.tiles[i].filaments, std::vector<double>(shares.begin(), shares.end())), photo[i]);
        CHECK(std::abs(e - fit.tile_error[i]) < 1.); // 8-bit rounding of the predicted colour
        sum += fit.tile_error[i];
        worst = std::max(worst, fit.tile_error[i]);
    }
    CHECK(std::abs(fit.mean_error - sum / double(card.tiles.size())) < 1e-9);
    CHECK(fit.max_error == worst);
}

TEST_CASE("A kit saved under a name in use keeps the one it replaces, and cards are saved and removed whole", "[SwatchCard][FilamentKit]")
{
    namespace fs = boost::filesystem;
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("nia-kits-%%%%-%%%%");
    FilamentKit kit = swatch_test_truth();
    kit.name = "Mine";
    kit.id   = "mine";
    REQUIRE(save_filament_kit(kit, dir.string()));
    kit.filaments[0].S = 0.5;
    REQUIRE(save_filament_kit(kit, dir.string()));
    CHECK(fs::exists(dir / "mine.json.previous"));
    CHECK_FALSE(fs::exists(dir / "mine.json.tmp"));
    const std::vector<FilamentKit> loaded = load_filament_kits(dir.string());
    REQUIRE(loaded.size() == 1); // the previous one is kept, not loaded
    CHECK(loaded[0].filaments[0].S == 0.5);

    SwatchCard card = swatch_test_card(false);
    REQUIRE(save_swatch_card(card, dir.string()));
    CHECK(load_swatch_cards(dir.string()).size() == 1);
    CHECK(remove_swatch_card(card.id, dir.string()));
    CHECK(load_swatch_cards(dir.string()).empty());
    CHECK_FALSE(remove_swatch_card("../x", dir.string()));
    // Two filaments of one colour cannot make a card: a kit tells its filaments apart by colour.
    card.filaments[1].hex = "#0086d6";
    SwatchCard back;
    CHECK_FALSE(swatch_card_from_json(swatch_card_to_json(card), back));
    boost::system::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("A standing card is read back standing, and a card saved before standing cards reads as flat", "[SwatchCard]")
{
    SwatchCard card = swatch_test_card(false);
    card.standing   = true;
    card.pitch      = card.tile; // standing tiles touch
    SwatchCard back;
    REQUIRE(swatch_card_from_json(swatch_card_to_json(card), back));
    CHECK(back.standing);
    CHECK_THAT(back.pitch, Catch::Matchers::WithinAbs(card.tile, 1e-9));
    nlohmann::json old = nlohmann::json::parse(swatch_card_to_json(card));
    old.erase("standing");
    SwatchCard older;
    REQUIRE(swatch_card_from_json(old.dump(), older));
    CHECK_FALSE(older.standing);
}
