#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Slic3r {

/// Renumbering of the tools a sliced G-code file selects.
///
/// A single-nozzle printer fed from several lanes (a Centauri Carbon on COSMOS with a CANVAS driven by AFC)
/// loads the lane whose tool number a `T<n>` line names, and starts from the one its start macro is given as
/// `TOOL=<n>`. Printing a project's filament from another lane than its own number therefore means writing
/// other numbers into the file; nothing is changed on the printer. Only those two forms are rewritten, and a
/// file that names a tool in any other way is refused, so a map is either applied in full or not at all.
///
/// The per-filament temperature list in the file's settings comment (`; nozzle_temperature = a,b,...`) is
/// rewritten into tool order with it: Moonraker reports that list as the file's `filament_temps`, and AFC
/// heats for a tool change from the entry at the tool's number. Left in filament order, a renumbered tool
/// reads another filament's temperature, or none at all.
///
/// No wxWidgets or network dependency, so it can be unit-tested directly.
namespace GCodeToolRemap {

/// Marks a filament the map has no tool for.
constexpr int UNMAPPED = -1;

enum class LineResult {
    Unchanged,     ///< nothing in the line names a tool
    Rewritten,     ///< a tool number was replaced (or was already the mapped one)
    NotUnderstood, ///< the line names a tool in a form this code does not rewrite
    NoTool         ///< the line selects a filament the map has no tool for
};

/// Rewrites one line (without its line ending) in place. `filament_to_tool[f]` is the tool filament `f` prints from.
LineResult remap_line(std::string &line, const std::vector<int> &filament_to_tool);

struct Result
{
    bool        ok = false;
    size_t      tool_lines = 0;   ///< lines that select a tool, rewritten or already right
    size_t      changed_lines = 0;///< of those, lines whose number changed
    size_t      temperature_lines = 0; ///< temperature lists put into tool order
    size_t      failed_line = 0;  ///< 1-based line number of the first refusal, 0 if none
    LineResult  failure = LineResult::Unchanged;
    std::string failed_text;      ///< that line, shortened
    std::string io_error;         ///< set when a file could not be read or written
};

/// Rewrites a `; nozzle_temperature = ...` (or `; temperature = ...`) settings line so entry `t` is the
/// temperature of the filament printing from tool `t`. A tool no filament prints from gets the highest
/// temperature of the filaments the file prints, so a lane loaded by hand during the print is never set colder than the file
/// prints. Two filaments on one tool give it the higher of their two. Any other line, a list that is not
/// all whole numbers, or a map that leaves no filament on a tool, is left as it is; returns whether the
/// line was rewritten.
bool remap_temperature_line(std::string &line, const std::vector<int> &filament_to_tool);

/// True when every used filament prints from the tool of its own number, so the file needs no rewriting.
bool is_identity(const std::vector<int> &filament_to_tool);

/// Copies `source` to `target` with the tool numbers and the temperature list rewritten. Every other byte,
/// line endings included, is copied as it is. On a refusal `target` is removed and `ok` is false.
Result remap_file(const std::string &source, const std::string &target, const std::vector<int> &filament_to_tool);

} // namespace GCodeToolRemap
} // namespace Slic3r
