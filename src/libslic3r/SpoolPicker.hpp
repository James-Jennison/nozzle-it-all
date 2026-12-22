#ifndef slic3r_SpoolPicker_hpp_
#define slic3r_SpoolPicker_hpp_

#include <string>
#include <vector>

#include "ColorPlan.hpp"

namespace Slic3r {

// Which four spools to load for a model: from the person's own spools, the loadouts that come nearest the colors the paint
// is meant to give, keeping the project's color rules, with what must be swapped on the printer to get each one. Every part
// is judged on the spool nearest its target color (CIE76), weighted by its share of the surface. A prediction, as the rest
// of the color plan is: nothing here says a spool prints the color it is recorded as.
namespace SpoolPicker {

struct Candidate
{
    int         number{0};       // the app's own number for the spool
    std::string name;            // what the person calls it
    std::string color;           // "#RRGGBB"
    int         loaded_slot{-1}; // the toolhead (from 0) of the chosen printer it is on, -1 when it is not on it
};

enum class Pool { All, LoadedOnly, LoadedPlusSwaps };

struct Options
{
    Pool   pool{Pool::All};
    int    swaps{2};     // LoadedPlusSwaps: the most spools that may differ from what is loaded
    int    slots{4};
    size_t keep{5};      // how many loadouts are returned (the loadout loaded now is always among them when there is one)
};

struct Loadout
{
    std::vector<int>          spools;        // candidate indexes, one per toolhead, in toolhead order
    double                    error{0.};     // area-weighted CIE76 distance of the parts from their targets
    bool                      rules_kept{true};
    std::vector<size_t>       broken_rules;  // indexes into the plan's rules
    std::vector<std::string>  part_spool;    // per plan part: the number of the candidate it is judged on
    std::vector<int>          part_candidate; // per plan part: the candidate index
    std::vector<int>          swaps;         // toolheads whose spool is not the one loaded there now
    bool                      loaded_now{false};
};

// Best first: loadouts that keep the rules, nearest first, then those that break one. Empty when there are no candidates or no
// part with a target color.
std::vector<Loadout> pick(const ColorPlan::Plan &plan, const std::vector<Candidate> &candidates, const Options &options);

} // namespace SpoolPicker
} // namespace Slic3r

#endif
