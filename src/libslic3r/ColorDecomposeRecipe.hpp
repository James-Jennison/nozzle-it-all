#ifndef SLIC3R_COLOR_DECOMPOSE_RECIPE_HPP
#define SLIC3R_COLOR_DECOMPOSE_RECIPE_HPP

#include <string>
#include <vector>

namespace Slic3r {

enum class ColorDecomposeRecipeMode {
    MaterialList,
    CMYW,
    RYBW
};

struct ColorDecomposeRgb {
    unsigned char r{0};
    unsigned char g{0};
    unsigned char b{0};
};

struct ColorDecomposePhysicalFilament {
    std::string  color_hex;
    std::string  name;
    std::string  type;
    bool         is_mixed{false};
    unsigned int filament_index{0}; // 1-based physical filament index
};

struct ColorDecomposeRecipeComponent {
    std::string  color_hex;
    std::string  base_color;
    int          ratio{0};
    unsigned int filament_index{0}; // 1-based for physical filaments, 0 for standard base colors
};

struct ColorDecomposeRecipeResult {
    bool valid{false};
    ColorDecomposeRecipeMode mode{ColorDecomposeRecipeMode::MaterialList};
    std::string matched_color_hex;
    std::vector<ColorDecomposeRecipeComponent> components;
};

std::string color_decompose_rgb_to_hex(const ColorDecomposeRgb& rgb);
bool color_decompose_hex_to_rgb(const std::string& hex, ColorDecomposeRgb& out);

// The share of one filament in a mix as the layers print it. Without "Mixed color sublayer" a mix alternates whole
// layers, so each share is taken as the nearest fraction with a denominator up to 10 (a 5 % share prints as none, 15 %
// as 1/7); with it the shares print as given. ToolOrdering::resolve_mixed_filaments() uses this, and the colour
// matcher judges a mix by it.
double snap_mixed_share(double share);
// Shares in percent as they print (see snap_mixed_share), summing to 100; a share that prints as none is 0.
std::vector<int> mixed_shares_as_printed(const std::vector<int>& ratios, bool sublayer);

// Stripe guard. A mix printed in whole layers, in turns, of four colors showed regular lines on a U1 (a four-way khaki
// across a whole leg); a three-way mix was not seen either way and a two-way 25/75 mix showed none. So with whole layers
// the matcher offers mixes of at most three colors, unless stripes are wanted: with sub-layers every mix is blended
// within a layer and nothing is held back. The Owner's rule (2026-12-19): avoid stripes unless asked for.
void set_mix_stripes_allowed(bool allowed);
bool mix_stripes_allowed();

// The mix of the loaded filaments nearest a colour: 2, 3 or 4 of them (4 among the first six: as the project lists them with up to eight loaded, the six nearest past eight), shares in 5 % steps,
// each mix judged by its shares as they print (see snap_mixed_share) and returned with those shares. *sublayer* is the
// enable_mixed_color_sublayer setting: with it shares from 5 %; without it (whole layers alternate) from 20 %, since a
// smaller share may print as stripes. A colour one filament already has comes back as that filament at 100 %.
ColorDecomposeRecipeResult recommend_from_physical_filaments(
    const ColorDecomposeRgb& target,
    const std::vector<ColorDecomposePhysicalFilament>& physical_filaments,
    const std::string& preferred_material_type,
    bool sublayer = false);

ColorDecomposeRecipeResult lookup_standard_recipe(
    const ColorDecomposeRgb& target,
    ColorDecomposeRecipeMode mode,
    const std::string& preferred_material_type);

// Look up the measured blend color for an exact (component_hexes, ratios) match
// in the standard color recipe table. Returns the measured hex color if found
// with reliable source data ("measured" or "interpolated"), empty string otherwise.
// CIE L*a*b* difference (1976) of two "#RRGGBB" colours, the measure the colour recipes are judged by; 1e9 when either is
// not a colour.
double color_decompose_lab_distance(const std::string& a_hex, const std::string& b_hex);

// How a wanted colour is printed with what is loaded: a loaded filament that is about as close as the slicer's mix of the
// loaded filaments (within 3), or that already looks right (within kColorDecomposeLooksRight) and is no more than twice as
// far as the mix, or else that mix. Measured for AI Auto-paint on red/green/white/yellow and red/green/
// yellow/black: what looks right comes within 4.4-17.9 of the colour, visibly another colour from 27.6; `is_far` is set
// past 25.
struct ColorDecomposeChoice {
    unsigned int              filament_index{0}; // 1-based loaded filament, or 0 for a mix
    std::vector<unsigned int> components;        // the mix: 1-based loaded filaments
    std::vector<int>          ratios;
    std::string               made_hex;          // what it prints as
    bool                      is_far{false};        // made_hex is past kColorDecomposeFar from the colour wanted
    // false when neither rule decided (no mix of the loaded filaments comes out of the mixer): filament_index is then the
    // nearest loaded filament, a fallback.
    bool                      decided{false};
};
constexpr double kColorDecomposeFar = 25.;
constexpr double kColorDecomposeLooksRight = 18.; // the right-looking range measured above ends at 17.9
// The rule above for one loaded filament and one mix, by their CIE76 distances to the colour wanted.
bool loaded_filament_preferred(double loaded_distance, double mix_distance);
ColorDecomposeChoice choose_loaded_filament_or_mix(const std::string& wanted_hex,
                                                   const std::vector<ColorDecomposePhysicalFilament>& loaded,
                                                   bool sublayer = false);

std::string lookup_measured_blend_color(const std::vector<std::string>& component_hexes,
                                       const std::vector<int>& ratios);

} // namespace Slic3r

#endif // SLIC3R_COLOR_DECOMPOSE_RECIPE_HPP
