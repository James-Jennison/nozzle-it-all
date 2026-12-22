#pragma once

#include <string>
#include <vector>

namespace Slic3r {

class ConfigBase;

/// What a plate's mixed filaments ask of a printer with a toolhead per filament (the Snapmaker U1), judged before a
/// send from the project's settings and the filament-to-toolhead map chosen in the send window. The engine checks
/// a mixed filament for itself (its components, their types, the tower); it does not know which toolhead each
/// component will print from. Nothing here says a mix will look as its preview does.
namespace U1MixCheck {

struct Mix
{
    int                 filament = 0; ///< the mixed filament's own number in the project, counted from 1
    std::vector<int>    components;   ///< the filaments it is printed from, counted from 1, as the project lists them
    std::vector<double> shares;       ///< the part of a layer each component gets, as the project gives them; a gradient has none
    bool                gradient = false;
    /// The smallest part of a layer any component gets on any layer: of the shares, or of a gradient's whole run.
    double least_share = 0.;
};

/// The mixed filaments among *used*, the filament numbers (from 1) a plate prints with, mixed ones not expanded.
/// A mixed filament with fewer than two components that are filaments of the project is left out: the engine
/// refuses it.
std::vector<Mix> mixes_used(const ConfigBase &config, const std::vector<int> &used);

struct Finding
{
    enum class Kind {
        SameToolhead, ///< two components are to print from one toolhead: nothing is mixed
        ThinSublayer, ///< a gradient component's part of a layer is thinner than the thinnest layer the profile allows
    };
    Kind             kind;
    int              filament = 0;  ///< the mixed filament
    std::vector<int> components;    ///< SameToolhead: the two components concerned, counted from 1
    int              toolhead = -1; ///< SameToolhead: the toolhead both are mapped to, counted from 0
    double           sublayer = 0.; ///< ThinSublayer: the thinnest line, mm
    double           thinnest_allowed = 0.; ///< ThinSublayer: the profile's thinnest layer for the nozzle concerned, mm
    double           least_share = 0.;      ///< ThinSublayer: the share that gives the thinnest line

    bool operator==(const Finding &other) const
    {
        return kind == other.kind && filament == other.filament && components == other.components && toolhead == other.toolhead;
    }
};

/// *filament_to_toolhead* is indexed by filament number less one and holds a toolhead counted from 0, or a negative
/// number for a filament that is not mapped. A layer is split into sublayers only when *sublayers* is set; then a
/// gradient component's line is its share of *layer_height*. Other mixes are not judged for thin lines: the engine
/// carries a share too thin for one layer over to a later one. *thinnest_layer* is indexed by toolhead; a toolhead it has no
/// entry for, or an entry of 0, is not judged.
std::vector<Finding> check(const std::vector<Mix> &mixes, const std::vector<int> &filament_to_toolhead, bool sublayers, double layer_height,
                           const std::vector<double> &thinnest_layer);

/// Whether a mix printed in whole layers, in turns, is likely to show as horizontal stripes. From what the Owner saw on
/// the U1 at 0.1 mm layers: a four-way mix (C20 M20 Y30 W30) showed regular light lines across a whole leg, and a
/// share of one layer in twenty showed as lines on a skin card; a two-way 25/75 mix showed none. So: three or more
/// components, or a smallest share under 20 %. A three-way mix was not seen either way. A gradient changes slowly
/// by design and is not judged. *period* is how far apart the smallest share's layers are, mm.
struct StripeRisk
{
    bool   likely = false;
    double period = 0.;
};
StripeRisk stripe_risk(const Mix &mix, double layer_height);

} // namespace U1MixCheck
} // namespace Slic3r
