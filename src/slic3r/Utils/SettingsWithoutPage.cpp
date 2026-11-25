#include "SettingsWithoutPage.hpp"

#include <algorithm>
#include <cctype>
#include <string>

#include "libslic3r/Config.hpp"

namespace Slic3r { namespace SettingsWithoutPage {

bool is_secret(const std::string &opt_key)
{
    std::string key = opt_key.substr(0, opt_key.find('#'));
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char *part : {"password", "apikey", "api_key", "token", "secret", "authorization", "printhost_user", "serial_number"})
        if (key.find(part) != std::string::npos)
            return true;
    return false;
}

std::string shown_value(const ConfigBase &config, const std::string &opt_key, size_t limit, bool *held)
{
    const std::string key = opt_key.substr(0, opt_key.find('#'));
    const bool        has = config.has(key);
    if (held != nullptr)
        *held = has;
    if (!has || is_secret(key))
        return {};
    std::string value = config.opt_serialize(key);
    if (limit > 0 && value.size() > limit) {
        // Not inside a character of several bytes.
        size_t cut = limit;
        while (cut > 0 && (static_cast<unsigned char>(value[cut]) & 0xC0) == 0x80)
            --cut;
        value = value.substr(0, cut) + "\xE2\x80\xA6";
    }
    return value;
}

}} // namespace Slic3r::SettingsWithoutPage
