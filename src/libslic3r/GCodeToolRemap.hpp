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
/// reads another filament's temperature, or none at all; a file whose list cannot be rewritten, or that has
/// two, is refused like any other line this code does not understand.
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
    size_t      temperature_lines = 0; ///< temperature lists whose order changed
    size_t      failed_line = 0;  ///< 1-based line number of the first refusal, 0 if none
    LineResult  failure = LineResult::Unchanged;
    bool        temperature_failure = false; ///< the refused line is a temperature list, or a second one
    std::string failed_text;      ///< that line, shortened
    std::string io_error;         ///< set when a file could not be read or written
};

enum class TemperatureLine {
    None,          ///< the line holds no temperature list Moonraker would read
    Unchanged,     ///< the list is already in tool order and no longer than the highest used tool needs: left byte for byte
    Rewritten,     ///< the list was put into tool order
    NotUnderstood  ///< Moonraker would read a list here that this code cannot put into tool order
};

/// Puts the temperature list Moonraker reports as `filament_temps` into tool order. Moonraker reads the first
/// match of `;\s(?:nozzle_)?temperature\s=\s(.*)` and splits it on `,` and `;`; Orca writes it as the settings
/// line `; nozzle_temperature = a,b,...`, one entry per filament in filament order, the same order as its other
/// per-filament settings and as the `T<n>` numbers it writes before any renumbering. Rewritten, entry `t` is the
/// temperature of the filament printing from tool `t`, and the list ends at the highest tool the map uses, so a
/// tool past it still gets AFC's own fallback to the lane's temperature.
///
/// Two decisions, both because AFC reads one number per tool and applies 0 if it is given 0:
/// - a tool below the highest one that no printed filament uses gets the hottest printed temperature. The file
///   never selects it (remap_line refuses a tool change to a filament the map has no tool for, so the rewritten
///   file selects only mapped tools); only a lane loaded by hand on it during the print would read that entry,
///   and it is heated no colder than the file prints. A 0 in the list is a temperature like any other.
/// - two filaments printing from one tool are one spool: the tool gets the higher of their temperatures.
///
/// Refused (NotUnderstood): the pattern anywhere but at the start of a line on its own, an empty list, a value
/// that is not a whole number from 0 to 9999 written in digits only (Moonraker's int() would also take a sign, a
/// leading `+` or more digits; none is a temperature Orca writes, so such a file is refused, not guessed at), or a
/// map naming a filament the list has no entry for. Spaces and tabs around a value are allowed; any other white
/// space there is refused (Moonraker would strip it). remap_file also refuses a second matching line and a match that
/// runs across a line break. Moonraker searches only the first and last MiB of a file; every line is checked here,
/// which can refuse a file Moonraker would read correctly, never the other way round.
TemperatureLine remap_temperature_line(std::string &line, const std::vector<int> &filament_to_tool);

/// True when every used filament prints from the tool of its own number, so the file needs no rewriting.
bool is_identity(const std::vector<int> &filament_to_tool);

/// Copies `source` to `target` with the tool numbers and the temperature list rewritten. Every other byte,
/// line endings included, is copied as it is. On a refusal `target` is removed and `ok` is false.
Result remap_file(const std::string &source, const std::string &target, const std::vector<int> &filament_to_tool);

} // namespace GCodeToolRemap
} // namespace Slic3r
