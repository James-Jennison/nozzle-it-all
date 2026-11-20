#include "SettingOverrides.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"

namespace Slic3r {

namespace {

// The option of one opt_id in a configuration; null when it is not set there. index is -1 for a whole option.
const ConfigOption* option_of(const DynamicPrintConfig& config, const std::string& key, int index)
{
    const ConfigOption* opt = config.option(key);
    if (opt == nullptr || index < 0)
        return opt;
    const auto* vec = dynamic_cast<const ConfigOptionVectorBase*>(opt);
    if (vec == nullptr || size_t(index) >= vec->size() || vec->is_nil(size_t(index)))
        return nullptr;
    return opt;
}

// Whether two configurations set one opt_id to the same value. Both must set it.
bool same_value(const DynamicPrintConfig& a, const DynamicPrintConfig& b, const std::string& key, int index)
{
    const ConfigOption* oa = a.option(key);
    const ConfigOption* ob = b.option(key);
    if (index < 0)
        return *oa == *ob;
    // One element: compare what the two write for it.
    const auto* va = dynamic_cast<const ConfigOptionVectorBase*>(oa);
    const auto* vb = dynamic_cast<const ConfigOptionVectorBase*>(ob);
    if (va == nullptr || vb == nullptr || va->type() != vb->type())
        return false;
    const std::vector<std::string> sa = va->vserialize();
    const std::vector<std::string> sb = vb->vserialize();
    return size_t(index) < sa.size() && size_t(index) < sb.size() && sa[size_t(index)] == sb[size_t(index)];
}

} // namespace

std::vector<SettingOverride> list_setting_overrides(const std::vector<const DynamicPrintConfig*>& selected,
                                                    const std::vector<std::string>&               applicable_keys,
                                                    const DynamicPrintConfig*                     object_settings)
{
    // opt_id -> (key, index), for every setting at least one selected item sets.
    std::map<std::string, std::pair<std::string, int>> ids;
    const std::unordered_set<std::string>              applicable(applicable_keys.begin(), applicable_keys.end());
    for (const DynamicPrintConfig* config : selected) {
        if (config == nullptr)
            continue;
        for (const std::string& key : config->keys()) {
            if (applicable.count(key) == 0)
                continue;
            const ConfigOption* opt = config->option(key);
            if (const auto* vec = dynamic_cast<const ConfigOptionVectorBase*>(opt)) {
                for (size_t i = 0; i < vec->size(); ++i)
                    if (!vec->is_nil(i))
                        ids.emplace(key + "#" + std::to_string(i), std::make_pair(key, int(i)));
            } else
                ids.emplace(key, std::make_pair(key, -1));
        }
    }

    std::vector<SettingOverride> out;
    out.reserve(ids.size());
    for (const auto& [opt_id, where] : ids) {
        const auto& [key, index] = where;
        SettingOverride o;
        o.opt_id                = opt_id;
        o.inherited_from_object = object_settings != nullptr && option_of(*object_settings, key, index) != nullptr;
        const DynamicPrintConfig* first = nullptr;
        for (const DynamicPrintConfig* config : selected) {
            if (config == nullptr)
                continue;
            if (option_of(*config, key, index) == nullptr) {
                o.differs_in_selection = true;
                break;
            }
            if (first == nullptr)
                first = config;
            else if (!same_value(*first, *config, key, index)) {
                o.differs_in_selection = true;
                break;
            }
        }
        out.push_back(std::move(o));
    }
    return out;
}

} // namespace Slic3r
