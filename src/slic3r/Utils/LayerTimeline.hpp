#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace Slic3r {

// What the Preview's layer slider shows beside its per-layer events, and whether the printer can run such an event.
// No GUI and no model types here: the callers hand in plain figures.

// A stretch of the print's height, bottom to top, in print Z.
struct TimelineSpan
{
    double z_low { 0. };
    double z_high { 0. };
};

// One printed layer of one object: where its top is and how high it is.
struct TimelineLayer
{
    double print_z { 0. };
    double height { 0. };
};

// The stretches of an object whose layers are not as high as the object's own layer height: a variable layer
// height profile, or a height range with its own layer height. The first layer is left out when it has the
// height the process gives first layers. Neighbouring layers are joined into one stretch.
std::vector<TimelineSpan> varied_height_spans(const std::vector<TimelineLayer>& layers, double layer_height, double first_layer_height);

// For a layer between z_bottom and z_top of an object that reaches up to object_top, with the height ranges the object
// already has (each bottom to top, in rising order, not overlapping):
// - the range the layer's middle lies in, if any (found = true);
// - else the range that can be added for it: from the layer's bottom, or from the top of a range that reaches into
//   the layer, up to the next range above or the object's top. It overlaps no range and does not pass the object.
//   possible is false when that leaves less than min_height.
struct RangeForLayer
{
    bool         found { false };
    bool         possible { false };
    TimelineSpan range;
    int          position { 0 }; // how many of the object's ranges lie under it
};
RangeForLayer range_for_layer(const std::vector<TimelineSpan>& ranges, double z_bottom, double z_top, double object_top, double min_height);

enum class LayerEventKind { Pause, Template, Custom };

enum class LayerEventSupport {
    Supported,   // every command of the event is in the list the printer gave
    Unsupported, // nothing would be written for the event, or the printer does not list a command that only a listing can vouch for
    Unknown      // the printer was not asked or did not answer, or a plain G/M code is not in its list
};

struct LayerEventVerdict
{
    LayerEventSupport        support { LayerEventSupport::Unknown };
    bool                     nothing_written { false };  // the G-code of the event is empty: it would not be in the file
    bool                     printer_asked { false };    // a list of the printer's commands was at hand
    std::vector<std::string> commands;                   // the commands of the event, in order, each once
    std::vector<std::string> not_listed;                 // those of them the printer's list does not hold
    std::vector<std::string> not_listed_extended;        // those of not_listed that are not plain G, M or T codes
};

// The command word of each line of a G-code text, upper case, each once and in order. Comments, empty lines and
// lines that are only placeholder logic ({if ...}, {endif}) are left out.
std::vector<std::string> gcode_commands(const std::string& gcode);

// Whether a command is a plain G, M or T code (G4, M600, T1). Klipper's list of commands names its extended
// commands and macros; most plain codes it runs are not in it, so their absence proves nothing.
bool is_plain_code(const std::string& command);

// The verdict for one event. gcode is what the event writes: the profile's pause or template G-code, or the text
// typed for a custom event. known_commands is the printer's own list (upper case), absent when it was not read.
LayerEventVerdict judge_layer_event(const std::string& gcode, const std::optional<std::set<std::string>>& known_commands);

} // namespace Slic3r
