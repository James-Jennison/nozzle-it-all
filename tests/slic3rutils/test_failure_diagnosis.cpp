#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <initializer_list>
#include <string>

#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/FailureDiagnosis.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {
bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

// The end of a sliced file as the slicer writes it.
const std::string tail = "G1 X10\n; filament used [g] = 12.5\n"
                         "; CONFIG_BLOCK_START\n"
                         "; layer_height = 0.28\n"
                         "; wall_loops = 3\n"
                         "; sparse_infill_density = 20%\n"
                         "; enable_support = 0\n"
                         "; brim_type = no_brim\n"
                         "; nozzle_diameter = 0.4,0.4\n"
                         "; min_layer_height = 0.08,0.1\n"
                         "; max_layer_height = 0.32,0.3\n"
                         "; printer_settings_id = Snapmaker U1 (0.4 nozzle)\n"
                         "; print_settings_id = 0.28mm Draft\n"
                         "; no_such_setting_here = 7\n"
                         "; CONFIG_BLOCK_END\n";
} // namespace

TEST_CASE("Failure diagnosis reads the settings a print was sliced with from its file", "[FailureDiagnosis]")
{
    DynamicPrintConfig config;
    REQUIRE(FailureDiagnosis::config_of(tail, config));
    CHECK_THAT(config.opt_float("layer_height"), WithinAbs(0.28, 1e-9));
    CHECK(config.opt_int("wall_loops") == 3);
    CHECK_FALSE(config.has("no_such_setting_here")); // a setting the app does not know is left out

    const SettingsAdvice::Plate plate = FailureDiagnosis::plate_of(config);
    CHECK(plate.printer == "Snapmaker U1 (0.4 nozzle)");
    CHECK(plate.process == "0.28mm Draft");
    CHECK_THAT(plate.nozzle, WithinAbs(0.4, 1e-9));
    CHECK_THAT(plate.min_layer, WithinAbs(0.1, 1e-9));  // the highest minimum of the two extruders
    CHECK_THAT(plate.max_layer, WithinAbs(0.3, 1e-9));  // the lowest maximum
    bool layer = false;
    for (const auto &s : plate.settings)
        if (s.key == "layer_height")
            layer = s.value == "0.28";
    CHECK(layer);

    DynamicPrintConfig none;
    CHECK_FALSE(FailureDiagnosis::config_of("G1 X0\n; layer_height = 0.2\n", none)); // no block: nothing taken
    CHECK_FALSE(FailureDiagnosis::config_of_file("/nonexistent/file.gcode", none));
}

TEST_CASE("Failure diagnosis shows what happened, the person's words and the settings", "[FailureDiagnosis]")
{
    DynamicPrintConfig config;
    REQUIRE(FailureDiagnosis::config_of(tail, config));
    FailureDiagnosis::Case c;
    c.file_name      = "Benchy\nsecond line";
    c.reported       = "cancelled";
    c.verdict        = "failed";
    c.progress       = 0.42;
    c.fed_part       = 0.4;
    c.minutes        = 51;
    c.estimated_time = "2h 3m 4s";
    c.words          = "corners lifted";
    c.settings_known = true;
    c.plate          = FailureDiagnosis::plate_of(config);
    c.plate.filaments = {"Filament 1: Generic PLA (PLA), 12.5 g planned"};

    std::string p = FailureDiagnosis::prompt(c);
    CHECK(has(p, "Print: Benchy second line")); // one line, whatever was typed
    CHECK(has(p, "Printer reported: cancelled"));
    CHECK(has(p, "How far it got: 42% of the file; 40% of the file's filament was fed"));
    CHECK(has(p, "Ran for: 51 minutes"));
    CHECK(has(p, "The person's verdict: failed"));
    CHECK(has(p, "In their words: corners lifted"));
    CHECK(has(p, "- layer_height: 0.28"));
    CHECK(has(p, "from 0.1 to 0.3 mm on this printer"));
    CHECK_FALSE(has(p, "photo"));

    c.photo = true;
    p       = FailureDiagnosis::prompt(c);
    CHECK(has(p, "a photo of the print (attached)"));

    c.settings_known = false;
    c.plate.settings.clear();
    p = FailureDiagnosis::prompt(c);
    CHECK(has(p, "Settings: not known"));
}

TEST_CASE("Failure diagnosis takes only changes to the settings the print was sliced with", "[FailureDiagnosis]")
{
    DynamicPrintConfig config;
    REQUIRE(FailureDiagnosis::config_of(tail, config));
    const SettingsAdvice::Plate plate = FailureDiagnosis::plate_of(config);
    const auto a = SettingsAdvice::parse(R"({"summary": "Corners lifted: no brim.", "suggestions": [
        {"key": "brim_type", "value": "outer_only", "reason": "Holds the corners down."},
        {"key": "layer_height", "value": "0.31", "reason": "Outside the printer's range."},
        {"key": "made_up", "value": "1", "reason": "Not a setting."}]})",
                                         plate);
    CHECK(a.ok);
    REQUIRE(a.changes.size() == 1);
    CHECK(a.changes[0].key == "brim_type");
    CHECK(a.changes[0].now == "no_brim");
    CHECK(a.dropped == 2);
}

TEST_CASE("Failure diagnosis reads a photo's pixel size from its header before decoding it", "[FailureDiagnosis]")
{
    const auto bytes = [](std::initializer_list<int> b) {
        std::string s;
        for (int x : b)
            s.push_back(char(x));
        return s;
    };
    int w = 0, h = 0;
    // PNG: signature, IHDR length and type, width 4032, height 3024.
    const std::string png = bytes({0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0x0F, 0xC0, 0, 0, 0x0B, 0xD0});
    REQUIRE(FailureDiagnosis::picture_size(png, w, h));
    CHECK((w == 4032 && h == 3024));
    // JPEG: start, an APP1 segment of 4 bytes, then SOF0 with height 1568 and width 1176.
    const std::string jpeg = bytes({0xFF, 0xD8, 0xFF, 0xE1, 0, 4, 0, 0, 0xFF, 0xC0, 0, 17, 8, 0x06, 0x20, 0x04, 0x98, 3, 0, 0, 0});
    REQUIRE(FailureDiagnosis::picture_size(jpeg, w, h));
    CHECK((w == 1176 && h == 1568));
    // BMP stored top-down (negative height): 640 x 480.
    std::string bmp(26, '\0');
    bmp[0] = 'B'; bmp[1] = 'M';
    bmp[18] = char(0x80); bmp[19] = 0x02;                                  // 640
    bmp[22] = char(0x20); bmp[23] = char(0xFE); bmp[24] = char(0xFF); bmp[25] = char(0xFF); // -480
    REQUIRE(FailureDiagnosis::picture_size(bmp, w, h));
    CHECK((w == 640 && h == 480));
    // WebP (extended): 1000 x 750 stored less one.
    std::string webp = "RIFF" + std::string(4, '\0') + "WEBPVP8X" + std::string(8, '\0') + bytes({0xE7, 0x03, 0, 0xED, 0x02, 0});
    REQUIRE(FailureDiagnosis::picture_size(webp, w, h));
    CHECK((w == 1000 && h == 750));
    // Not a picture, a cut-short header, and a missing file.
    CHECK_FALSE(FailureDiagnosis::picture_size("hello, this is text", w, h));
    CHECK_FALSE(FailureDiagnosis::picture_size(png.substr(0, 20), w, h));
    CHECK_FALSE(FailureDiagnosis::picture_size_of_file("/nonexistent/photo.png", w, h));
}

TEST_CASE("The first-layer review asks for an observation of the photo, not a failure's causes", "[FailureDiagnosis]")
{
    FailureDiagnosis::Case c;
    c.file_name   = "Swatch card";
    c.first_layer = true;
    c.photo       = true;
    c.plate.printer  = "Snapmaker U1";
    c.plate.filaments = {"Filament 1: Snapmaker PLA Full Spectrum (PLA)"};
    const std::string text = FailureDiagnosis::prompt(c);
    CHECK(text.find("first layer") != std::string::npos);
    CHECK(text.find("second layer began") != std::string::npos);
    CHECK(text.find("do not guess") != std::string::npos);
    CHECK(text.find("Swatch card") != std::string::npos);
    CHECK(text.find("Snapmaker PLA Full Spectrum") != std::string::npos);
    CHECK(text.find("Printer reported") == std::string::npos); // nothing about how the print ended: it is still running
    CHECK(text.find("Settings: not known") != std::string::npos);
    CHECK(text.find("own words: nothing written") != std::string::npos);
    c.words = "one corner\nlifted";
    CHECK(FailureDiagnosis::prompt(c).find("own words: one corner lifted") != std::string::npos);
}
