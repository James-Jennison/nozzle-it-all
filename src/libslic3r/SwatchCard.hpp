#pragma once

#include <array>
#include <string>
#include <vector>

#include "FilamentKit.hpp"

namespace Slic3r {

// A colour-kit swatch card (NIA): square tiles laid out in rows, each printed with one filament of the kit or one mix of
// them, photographed and read back to fit the kit's Kubelka-Munk optics (FilamentKit.hpp). A mix alternates layers, so
// it shows on a printed wall, not on a top surface (the last layer's filament): cards are made standing, one wall of
// touching tiles photographed from the front. Cards saved before that are flat tiles photographed from above. The card
// is kept as JSON in data_dir()/filament_mixing/cards so a photo taken later is read against the layout it was made with.
constexpr size_t kMaxSwatchTiles    = 64;    ///< a card file with more is refused
constexpr double kMinWhiteLuminance = 0.05;  ///< linear; a darker "white paper" is not used to balance

/// A card id that is safe as a file name: 1-64 ASCII letters, digits, '-' or '_'.
bool swatch_card_id_is_safe(const std::string &id);

struct SwatchTile
{
    std::vector<size_t> filaments; ///< indices into the card's filaments
    std::vector<int>    ratios;    ///< percent, summing to 100, as set on the mixed filament
};

struct SwatchCard
{
    std::string              id;          ///< e.g. "card-20261213-142233"
    std::string              kit_name;    ///< the name the fitted kit gets
    std::vector<KitFilament> filaments;   ///< the kit's filaments (name and hex) in the project's order
    std::vector<int>         slots;       ///< the project's 1-based filament number for each filament, when made
    bool                     sublayer = false; ///< "Mixed color sublayer" when the card was made
    bool                     standing = false; ///< one wall of tiles, rows going down, seen from the front (else flat)
    int                      columns  = 6;
    double                   tile     = 14.;   ///< tile side, mm
    double                   pitch    = 18.;   ///< distance between tile centres, mm
    double                   height   = 3.;    ///< tile thickness, mm (the wall's, standing)
    std::vector<SwatchTile>  tiles;            ///< row by row from tile 1 (back left as it lies on the plate)
};

/// The tiles for a kit of *n* filaments (2 to 4), most useful first, at most *max_tiles*: each filament alone, each pair
/// at 50/50 and 25/75 both ways, each three at a third each, all four at a quarter each, and with sub-layers each pair at
/// 10/90 both ways. Shares are ones that print as set (20 % or more when whole layers alternate).
std::vector<SwatchTile> swatch_card_tiles(size_t n, bool sublayer, size_t max_tiles);

/// Where tile *index* lies on the card, mm from tile 1's centre: x along a row, y towards later rows.
std::array<double, 2> swatch_tile_offset(const SwatchCard &card, size_t index);

std::string swatch_card_to_json(const SwatchCard &card);
bool        swatch_card_from_json(const std::string &json_text, SwatchCard &out);
/// data_dir()/filament_mixing/cards, "" when NIA has no data folder.
std::string swatch_cards_dir();
bool        save_swatch_card(const SwatchCard &card, const std::string &dir);
/// Removes a saved card (a card whose making failed). False when there was none or it could not be removed.
bool        remove_swatch_card(const std::string &id, const std::string &dir);
/// Every readable card in *dir*, newest id first.
std::vector<SwatchCard> load_swatch_cards(const std::string &dir);

/// Tile centres in a photo, from the centre of tile 1 (*first*) and the centre of the last tile of the first row
/// (*row_end*), both in image pixels. Later rows lie a quarter turn clockwise from the row's direction, as on a card
/// photographed from above with tile 1 at the top left.
std::vector<std::array<double, 2>> swatch_tile_centres(const SwatchCard &card, const std::array<double, 2> &first,
                                                       const std::array<double, 2> &row_end);
/// The sampling radius in pixels for those clicks: a quarter of a tile's side, so the edges and gaps are left out.
double swatch_sample_radius(const SwatchCard &card, const std::array<double, 2> &first, const std::array<double, 2> &row_end);

/// The median colour of the pixels within *radius* of *centre* in an 8-bit RGB image (*width* x *height*, rows packed),
/// as "#RRGGBB"; "" when the circle lies outside the image.
std::string sample_photo_color(const unsigned char *rgb, int width, int height, const std::array<double, 2> &centre, double radius);
/// *hex* with each channel scaled so that *white_hex* (a white paper in the same photo) would read neutral at its own
/// lightness: a white balance. *hex* unchanged when *white_hex* is empty, unreadable or too dark (kMinWhiteLuminance).
std::string white_balanced(const std::string &hex, const std::string &white_hex);

struct SwatchFit
{
    bool                ok = false;
    std::string         error;
    FilamentKit         kit;          ///< fitted, named after the card
    std::vector<double> tile_error;   ///< dE76 between each tile as photographed and as the fitted kit predicts it
    double              mean_error = 0.;
    double              max_error  = 0.;
};

/// Fits two-constant Kubelka-Munk optics (absorption per linear R, G, B and one scattering per filament) to the tiles
/// as photographed (*measured*, "#RRGGBB" per tile, "" for a tile not read), each mix taken at its shares as they print.
/// Needs every filament alone or in some read tile and at least as many read tiles as filaments plus three.
SwatchFit fit_swatch_card(const SwatchCard &card, const std::vector<std::string> &measured);

} // namespace Slic3r
