#ifndef slic3r_ColorPlan_hpp_
#define slic3r_ColorPlan_hpp_

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Slic3r {

// The colors a project's paint is meant to give, kept with the project so that how the print will really look can be
// shown against them: for each painted part its target color, the filament (or mix) slot it was given, and what that
// is predicted to print as. Written by whatever painted the project (AI auto-paint, a texture match, an outside script);
// read by the "How she will really look" window. A prediction is a prediction: nothing here says a mix looks as shown.
namespace ColorPlan {

// The 3MF metadata item that carries the plan.
constexpr const char *k_metadata_key = "NozzleItAll:ColorPlan";

// Where a part's recipe stands: seen on a print, predicted only, or from a kit that was never fitted.
enum class Evidence { Predicted, Printed, UnfittedKit };

struct Part
{
    std::string name;
    std::string target_hex;    // "#RRGGBB": the color wanted
    int         slot{0};       // 1-based project slot (a mix has a slot of its own), 0 = left unpainted
    std::string predicted_hex; // what a mix is predicted to print as; empty for a physical filament (its slot's color is read)
    double      share{0.};     // the part of the model's painted surface, 0..1
    std::string recipe;        // plain words, e.g. "Skin Tone spool" or "C 20 + M 20 + Y 30 + W 30"
    Evidence    evidence{Evidence::Predicted};
    bool        key{false};    // skin, hair, face: a miss matters more
    int         mix_components{1};
    double      least_share{1.}; // the smallest share any component of a mix gets, 0..1
    bool        whole_layers{true}; // a mix printed in whole layers, in turns
};

// A rule the colors must keep, saved with the project (the Owner's standing requirements for the statues).
struct Rule
{
    enum class Kind {
        OnSpool,  // *part* is always printed from a spool whose name holds *spool* (skin on Skin Tone)
        Distinct, // *part* and *other* are printed from different filaments, and look different
        OneColor, // everything lower than *below_mm* above the model's bottom is one filament (the plinth, top included)
        NeverMix  // *part* is a physical filament, never a mix
    };
    Kind        kind{Kind::OnSpool};
    std::string part;
    std::string other;
    std::string spool;
    double      below_mm{0.};
};

struct Plan
{
    std::string       reference; // path of the reference picture, empty when none was given
    std::vector<Part> parts;
    std::vector<Rule> rules;
    bool empty() const { return parts.empty(); }
};

std::string          to_json(const Plan &plan);
std::optional<Plan>  from_json(const std::string &text);

// Whether a mix printed in whole layers is likely to show as stripes, and how far apart its smallest part comes back.
// From what was seen on a U1 at 0.1 mm layers: a four-way mix and a share of one layer in twenty showed lines, a 25/75 mix
// showed none. A three-way mix was not seen either way. A mix of fewer than two colors, or one split into sub-layers, is not judged.
struct StripeRisk
{
    bool   likely{false};
    double period{0.}; // mm
};
StripeRisk stripe_risk(int components, double least_share, bool whole_layers, double layer_height);

struct Row
{
    Part        part;
    std::string predicted_hex; // what the part is predicted to print as, now
    double      off{0.};       // CIE76 distance of predicted from target
    bool        big_miss{false};
    bool        stripes{false};
    double      period{0.};
};

struct Evaluation
{
    std::vector<Row> rows;
    int              misses{0};    // parts that are large misses
    int              striped{0};   // mixes likely to show stripes
};

// *slot_colors* holds the project's filament colors, slot 1 first (mixed slots at the tail). A part on a physical slot is
// judged by that slot's color now; a part on a mix by its recorded prediction (or the slot's color when it has none).
Evaluation evaluate(const Plan &plan, const std::vector<std::string> &slot_colors, double layer_height);

// What a rule says now. *Broken* carries what was found, as words of the project's own (a spool's name, a part's name).
struct RuleResult
{
    enum class State { Kept, Broken, NotChecked } state{State::NotChecked};
    std::string found;  // Broken: what was found instead (the spool the part is on; the shared filament; the other filament)
    std::string found2; // OneColor: the filament the extra color is
};

// Where the model's lowest layers are painted: the slots used on faces lower than *below_mm* above the bottom, from the
// painted mesh; empty when it cannot be read.
using SlotsBelow = std::function<std::vector<int>(double below_mm)>;

// *slot_names* holds the project's filament names, slot 1 first. A rule about a part the plan does not have is NotChecked.
std::vector<RuleResult> check_rules(const Plan &plan, const std::vector<std::string> &slot_names, const std::vector<std::string> &slot_colors,
                                    const SlotsBelow &slots_below);

// The rules applied to a painting suggestion before it is shown. *choice* is the filament given to each part (a slot from 1; 0
// leave as it is; below 0 a proposed mix, -1 - its index in *mix_wanted*, the color the mix is for). A part kept on its spool, or
// given a plain filament where it must not be a mix, is changed in *choice*; parts that must differ and do not are only reported.
struct Slot
{
    int         index{0}; // 1-based
    std::string name;
    std::string color;
    bool        mixed{false};
};
struct Change
{
    enum class Kind { KeptOnSpool, MadePlain, SameFilament } kind{Kind::KeptOnSpool};
    std::string part;
    std::string other; // SameFilament: the second part
    std::string spool; // KeptOnSpool: the spool named by the rule
};
std::vector<Change> enforce(const std::vector<Rule> &rules, const std::vector<std::string> &part_names, std::vector<int> &choice, const std::vector<Slot> &slots,
                            const std::vector<std::string> &mix_wanted);

// A filament preset that came in a project is named "Name(project.3mf)": the spool's name is what comes before.
std::string spool_name(std::string preset_name);

// How far off counts as a miss. 25 is where the color matcher itself calls a result far; a key part gets less room.
// Two parts that must be distinct are at least this far apart (CIE76) as printed.
constexpr double k_distinct_apart = 12.;
constexpr double k_big_miss     = 25.;
constexpr double k_big_miss_key = 15.;

} // namespace ColorPlan
} // namespace Slic3r

#endif
