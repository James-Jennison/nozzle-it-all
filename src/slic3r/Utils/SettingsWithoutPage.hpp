#pragma once

#include <string>

namespace Slic3r {

class ConfigBase;

/// Settings that no settings page shows. The search lists them so that every setting a preset holds can be found;
/// picking one shows its value, which this reads.
namespace SettingsWithoutPage {

/// The category these settings are listed under in the search, in English. Picking a result of this category shows
/// the setting instead of opening a page.
constexpr const char *category = "Not on a settings page";

/// A setting whose value is a credential or names an account: its value is never shown.
bool is_secret(const std::string &opt_key);

/// The value of *opt_key* in *config* as the preset file writes it, cut to *limit* characters with "…" at the end.
/// Empty for a secret, and for a key *config* does not hold; *held* says which.
std::string shown_value(const ConfigBase &config, const std::string &opt_key, size_t limit, bool *held = nullptr);

} // namespace SettingsWithoutPage
} // namespace Slic3r
