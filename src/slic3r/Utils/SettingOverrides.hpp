#pragma once

#include <string>
#include <vector>

// The settings an object, a part or a height range sets for itself, with where each would otherwise come from.
// For the panel that shows a selection's own settings next to the values they replace.
namespace Slic3r {

class DynamicPrintConfig;

struct SettingOverride
{
    // The option's key; for one element of a per-variant option, the key, '#' and the element's index.
    std::string opt_id;
    // The object the selection belongs to sets this too, so that is what the selection would fall back to.
    // False: it would fall back to the process preset.
    bool        inherited_from_object = false;
    // With several items selected: not set in every one of them, or not to the same value.
    bool        differs_in_selection = false;
};

// selected: the own settings of each selected item (at least one). applicable_keys: the keys this kind of item can
// set; others are left out. object_settings: the own settings of the object a part or a height range belongs to;
// null for an object. An element of a per-variant option that is nil is not set. Sorted by opt_id.
std::vector<SettingOverride> list_setting_overrides(const std::vector<const DynamicPrintConfig*>& selected,
                                                    const std::vector<std::string>&               applicable_keys,
                                                    const DynamicPrintConfig*                     object_settings);

} // namespace Slic3r
