#include <catch2/catch_test_macros.hpp>

#include <string>

#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/SettingsWithoutPage.hpp"

using namespace Slic3r;

TEST_CASE("A credential or an account is never shown, whatever the preset holds", "[SettingsWithoutPage]")
{
    for (const char *key : {"printhost_password", "printhost_apikey", "printhost_authorization_type", "printhost_user", "flashforge_serial_number",
                            "PrintHost_Password#0"})
        CHECK(SettingsWithoutPage::is_secret(key));
    for (const char *key : {"travel_speed_z", "print_host", "inherits", "printhost_port", "printhost_cafile"})
        CHECK_FALSE(SettingsWithoutPage::is_secret(key));

    DynamicPrintConfig config;
    config.set_key_value("printhost_password", new ConfigOptionString("hunter2"));
    bool held = false;
    CHECK(SettingsWithoutPage::shown_value(config, "printhost_password", 100, &held).empty());
    CHECK(held);
}

TEST_CASE("A setting's value is shown as a preset file writes it, cut when long", "[SettingsWithoutPage]")
{
    DynamicPrintConfig config;
    config.set_key_value("travel_speed_z", new ConfigOptionFloat(12.5));
    config.set_key_value("inherits", new ConfigOptionString(std::string(50, 'a')));

    bool held = false;
    CHECK(SettingsWithoutPage::shown_value(config, "travel_speed_z", 100, &held) == "12.5");
    CHECK(held);
    // Of a per-variant key, the setting as a whole.
    CHECK(SettingsWithoutPage::shown_value(config, "travel_speed_z#0", 100) == "12.5");

    const std::string cut = SettingsWithoutPage::shown_value(config, "inherits", 10);
    CHECK(cut == std::string(10, 'a') + "\xE2\x80\xA6");

    // A key the configuration does not hold: nothing, and said so.
    CHECK(SettingsWithoutPage::shown_value(config, "fan_speedup_time", 100, &held).empty());
    CHECK_FALSE(held);
}

TEST_CASE("A long value is not cut inside a character", "[SettingsWithoutPage]")
{
    DynamicPrintConfig config;
    // "é" is two bytes: a cut after 3 bytes would fall inside the second one.
    config.set_key_value("inherits", new ConfigOptionString("\xC3\xA9\xC3\xA9\xC3\xA9"));
    CHECK(SettingsWithoutPage::shown_value(config, "inherits", 3) == "\xC3\xA9\xE2\x80\xA6");
}
