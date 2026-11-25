#pragma once

#include <string>
#include <vector>

// Everyday names for what a person wants done, each leading to the settings or the tool that does it. The Speed
// Dial lists them beside the settings, with the technical names shown, so either kind of name finds the same place.
namespace Slic3r { namespace TaskNames {

struct Setting
{
    const char *key;  // a key of the print, filament or printer settings
    char        kind; // 'p' process, 'f' filament, 'm' printer: the tab it is on
};

struct Task
{
    const char          *id;          // stable, for the Speed Dial's remembered use; never shown
    const char          *name;        // marked for translation with L()
    const char          *explanation; // marked for translation with L()
    std::vector<Setting> settings;    // the first is where the task leads; all are named beside it
    const char          *command;     // instead of settings: a tool, by name ("negative_cylinder")
};

const std::vector<Task> &tasks();

}} // namespace Slic3r::TaskNames
