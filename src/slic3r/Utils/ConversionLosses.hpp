#pragma once

#include <cstddef>
#include <string>
#include <vector>

// What opening a project made by another slicer leaves behind, from the file itself and from what this app's
// loader reported while reading it. Shown before a converted copy is made; the source file is never changed.
namespace Slic3r { namespace ConversionLosses {

enum class Source {
    PrusaSlicer, // read by the PrusaSlicer 3MF reader, which takes the model and its per-object settings only
    BambuStudio, // read by the Bambu/Orca reader, which takes the project's settings it knows
    Other        // a 3MF without a slicer's project settings this app reads (Cura's projects among them)
};

struct Losses
{
    std::vector<std::string> unread_parts;     // parts of the file the loader does not read, by their names; preview pictures are not counted
    std::vector<std::string> project_settings; // "key = value": the source slicer's project settings, none of them used
    std::vector<std::string> unknown_settings; // setting names the loader does not know, so dropped
    std::vector<std::string> replaced_values;  // "key: old -> new": values the loader could not take as written
    bool empty() const { return unread_parts.empty() && project_settings.empty() && unknown_settings.empty() && replaced_values.empty(); }
};

// The names of the entries in a 3MF (a zip), as written; empty if it cannot be read.
std::vector<std::string> entries(const std::string &path);
// The text of one entry; empty if it is not there.
std::string entry_text(const std::string &path, const std::string &name);

// "key = value" lines of a PrusaSlicer project settings file ("; key = value" per line).
std::vector<std::string> prusa_settings(const std::string &config_text);

// One listed item as it is shown: cut after kShownMax characters (a UTF-8 character is never split), "…" added. A
// setting's value can be a whole G-code script on one line (a PrusaSlicer start G-code of 12,645 characters), and the
// message dialog's word wrap takes minutes on a line that long. The item is taken as UTF-8; malformed bytes are cut
// like characters and never read past the end.
constexpr size_t kShownMax = 100;
std::string shown(const std::string &item);

// What is lost, from the file's entries and what the loader said. For PrusaSlicer, *prusa_config* is the text of
// its project settings, which this app does not use.
Losses losses(Source source, const std::vector<std::string> &entries, const std::string &prusa_config, const std::vector<std::string> &unknown_keys,
              const std::vector<std::string> &replaced);

}} // namespace Slic3r::ConversionLosses
