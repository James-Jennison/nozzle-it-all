#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace Slic3r {

// A colour-mixing kit (NIA): the filaments one mixes colours from, e.g. Bambu PLA Basic CMYW or a translucent CMY set,
// as resources/filament_mixing/kits/<id>.json describes it. A kit is *fitted* when every filament carries Kubelka-Munk
// optics (absorption K per linear R, G, B and one scattering S) fitted to printed, measured mixes; then a mix of its
// filaments is predicted by the two-constant Kubelka-Munk model. A kit seeded from published data (3D Filament Profiles,
// spool tags: name, hex, transmission distance) is not fitted: those values are where a swatch-card fit starts, and
// its mixes are predicted by NIA's general mixer, which is closer than Kubelka-Munk with published colours.
struct KitFilament
{
    std::string           name;
    std::string           hex;        ///< "#RRGGBB", upper case
    double                td = 0.;    ///< transmission distance in mm, 0 when not known
    bool                  fitted = false;
    std::array<double, 3> K{};        ///< absorption per linear R, G, B (fitted only)
    double                S = 0.;     ///< scattering (fitted only)
};

struct FilamentKit
{
    std::string              id;      ///< the file name without .json
    std::string              name;
    std::string              source;  ///< where the values come from, shown to the user
    std::vector<KitFilament> filaments;
    bool                     user = false; ///< the user's own (fitted from their swatch card), not shipped with NIA

    bool fitted() const;
    /// The index of the filament with this hex ("#RRGGBB", any case), or -1.
    int  find(const std::string &hex) const;
};

/// Reads one kit from JSON text: {"kit": name, "source": text, "filaments": [{"name", "hex", "td"?, "K"?: [r,g,b], "S"?}]}.
/// A filament is fitted when it has three non-negative K values and a positive S. False when unreadable.
bool parse_filament_kit(const std::string &json_text, const std::string &id, FilamentKit &out);

/// Every readable kit in *dir* (files *.json), sorted by id. Unreadable files are skipped.
std::vector<FilamentKit> load_filament_kits(const std::string &dir);

/// The kits NIA predicts with: the user's own (data_dir()/filament_mixing/kits, fitted from swatch-card photos) first,
/// then those shipped in resources_dir()/filament_mixing/kits. Loaded on first use; a snapshot, safe to keep while
/// reload_filament_kits() replaces it.
std::shared_ptr<const std::vector<FilamentKit>> filament_kits();
/// Reads both folders again (after a kit was saved) and counts a new generation.
void reload_filament_kits();
/// Changes whenever the kits are reloaded, for caches of predicted mixes.
unsigned filament_kits_generation();
/// The folder the user's own kits are saved in, "" when NIA has no data folder.
std::string user_filament_kits_dir();

/// The kit as JSON text, in the form parse_filament_kit() reads.
std::string filament_kit_to_json(const FilamentKit &kit);
/// Writes the kit to *dir*/<kit.id>.json (the folder made when missing). False when it cannot be written.
bool save_filament_kit(const FilamentKit &kit, const std::string &dir);
/// A file-name-safe id from a kit's name: lower case letters, digits and dashes.
std::string filament_kit_id(const std::string &name);

/// The two-constant Kubelka-Munk mix of the kit's filaments *indices* at *weights* (any positive scale):
/// K = sum w K_i, S = sum w S_i, R = 1 + K/S - sqrt((K/S)^2 + 2 K/S) per linear channel. "#RRGGBB"; "" when the kit
/// is not fitted, an index is out of range or the weights do not sum to a positive value.
/// With *balanced*, each linear channel is first multiplied by kit_white_balance(kit).
std::string kit_mix_color(const FilamentKit &kit, const std::vector<size_t> &indices, const std::vector<double> &weights,
                          bool balanced = false);

/// The per-channel gains (linear R, G, B) that put a kit's predictions in the light its filaments' colours are given in.
/// A kit the user fitted from a photo of a printed swatch card predicts colours as that camera saw the card: a lighter or
/// darker exposure, a colour cast. Its lightest filament (by predicted luminance), on its own, is then scaled to read as
/// that filament's own colour, so a white spool predicts as its white and every mix is compared with wanted colours in
/// the same light. Each gain within 0.2-5; a channel the reference reflects under 1 % keeps 1. {1, 1, 1} for a kit
/// shipped with NIA (fitted to measured colours, not a photo), a kit that is not fitted, and a kit whose lightest
/// filament is not white (its own colour darker than L* 70 or more coloured than chroma 20).
std::array<double, 3> kit_white_balance(const FilamentKit &kit);

/// The colour of a mix of *hex_colors* at *weights* from the fitted kit that holds every colour with a positive weight,
/// white balanced (kit_white_balance): the user's own kits are asked first (one refitted from the user's card replaces a shipped one), then the shipped
/// ones. "" when no kit holds them all, or when two kits of the same kind do (they cannot be told apart by colour).
std::string kit_blend_color(const std::vector<FilamentKit> &kits, const std::vector<std::string> &hex_colors,
                            const std::vector<int> &weights);

} // namespace Slic3r
