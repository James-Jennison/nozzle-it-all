#include <catch2/catch_test_macros.hpp>

#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/Printability.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"

using namespace Slic3r;

namespace {
bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

SettingsAdvice::Plate plate()
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({{"layer_height", "0.2"}, {"wall_loops", "2"}, {"sparse_infill_density", "15%"}, {"brim_type", "no_brim"},
                                   {"enable_support", "0"}, {"top_shell_layers", "3"},
                                   {"bottom_shell_layers", "3"}, {"brim_width", "5"}, {"support_threshold_angle", "30"}});
    SettingsAdvice::Plate p;
    p.printer   = "Snapmaker U1 (0.4 nozzle)";
    p.nozzle    = 0.4;
    p.process   = "0.20mm Standard";
    p.filaments = {"Generic PLA (PLA)"};
    p.objects   = {"Benchy: 60 x 31 x 48 mm"};
    p.settings  = SettingsAdvice::settings_of(config);
    return p;
}

const SettingsAdvice::Change *find(const SettingsAdvice::Advice &a, const std::string &key)
{
    for (const auto &c : a.changes)
        if (c.key == key)
            return &c;
    return nullptr;
}
} // namespace

TEST_CASE("Settings advice lists only scalar process settings, each with its value and what it may be", "[SettingsAdvice]")
{
    const SettingsAdvice::Plate p = plate();
    REQUIRE(p.settings.size() == SettingsAdvice::keys().size());
    for (const auto &s : p.settings) {
        CHECK_FALSE(s.label.empty());
        CHECK_FALSE(s.allowed.empty());
    }
    const std::string text = SettingsAdvice::prompt(p);
    CHECK(has(text, "Printer: Snapmaker U1 (0.4 nozzle), nozzle 0.4 mm"));
    CHECK(has(text, "- Benchy: 60 x 31 x 48 mm"));
    CHECK(has(text, "- none found"));
    CHECK(has(text, "- layer_height: 0.2; Layer height;"));
    CHECK(has(text, "- sparse_infill_density: 15%;"));
    CHECK(has(text, "- brim_type: no_brim;"));
    CHECK(has(text, "one of \"auto_brim\", "));
    CHECK(has(text, "\"no ironing\""));
    CHECK(has(text, "a whole number from 0 to 1000"));
    CHECK(has(text, "a percentage from 0 to 100%"));
    CHECK(has(text, "- enable_support: 0;"));
    CHECK(has(text, "1 (on) or 0 (off)"));
    CHECK_FALSE(has(text, "outer_wall_speed")); // a per-extruder list: not offered
}

TEST_CASE("Settings advice names each likely problem in English", "[SettingsAdvice]")
{
    Printability::Finding f{Printability::Kind::Adhesion, 0, 120.4, 48.};
    CHECK(SettingsAdvice::finding_text(f, "Benchy") == "Benchy: 48 mm tall on 120 mm2 of contact with the bed.");
    f = {Printability::Kind::ThinWall, 0, 33., 0.314};
    CHECK(SettingsAdvice::finding_text(f, "Vase") == "Vase: about 33 mm2 of wall is thinner than two lines (thinnest 0.31 mm).");
}

TEST_CASE("Settings advice takes only changes to the listed settings that they can take", "[SettingsAdvice]")
{
    const SettingsAdvice::Plate p = plate();
    const std::string reply = "Here is my advice:\n```json\n"
                              "{\"summary\": \"Tall and narrow on the bed.\", \"suggestions\": ["
                              "{\"key\": \"brim_type\", \"value\": \"outer_only\", \"reason\": \"Holds the base down.\"},"
                              "{\"key\": \"wall_loops\", \"value\": 3, \"reason\": \"Stronger walls.\"},"
                              "{\"key\": \"enable_support\", \"value\": true, \"reason\": \"Overhangs.\"},"
                              "{\"key\": \"sparse_infill_density\", \"value\": \"20\", \"reason\": \"A little stiffer.\"},"
                              "{\"key\": \"outer_wall_speed\", \"value\": \"60\", \"reason\": \"Not offered.\"},"
                              "{\"key\": \"made_up_setting\", \"value\": \"1\", \"reason\": \"Not real.\"},"
                              "{\"key\": \"brim_type\", \"value\": \"brim_ears\", \"reason\": \"A repeat.\"},"
                              "{\"key\": \"seam_position\", \"value\": \"everywhere\", \"reason\": \"Not a choice.\"},"
                              "{\"key\": \"layer_height\", \"value\": \"0.6\", \"reason\": \"Thicker than the nozzle.\"},"
                              "{\"key\": \"wall_loops\", \"value\": \"-1\", \"reason\": \"Out of range and a repeat.\"},"
                              "{\"key\": \"top_shell_layers\", \"value\": \"4\", \"reason\": \"\"}"
                              "]}\n```";
    const SettingsAdvice::Advice a = SettingsAdvice::parse(reply, p);
    REQUIRE(a.ok);
    CHECK(a.summary == "Tall and narrow on the bed.");
    REQUIRE(a.changes.size() == 4);
    REQUIRE(find(a, "brim_type"));
    CHECK(find(a, "brim_type")->now == "no_brim");
    CHECK(find(a, "brim_type")->proposed == "outer_only");
    CHECK(find(a, "brim_type")->reason == "Holds the base down.");
    REQUIRE(find(a, "wall_loops"));
    CHECK(find(a, "wall_loops")->proposed == "3");
    REQUIRE(find(a, "enable_support"));
    CHECK(find(a, "enable_support")->proposed == "1");
    REQUIRE(find(a, "sparse_infill_density"));
    CHECK(find(a, "sparse_infill_density")->proposed == "20%");
    // Dropped: the speed, the made-up key, the repeat, the unknown choice, the thick layer, the second wall_loops, and
    // top_shell_layers, which gives no reason.
    CHECK(a.dropped == 7);
    CHECK_FALSE(find(a, "top_shell_layers"));
    CHECK_FALSE(find(a, "outer_wall_speed"));
    CHECK_FALSE(find(a, "made_up_setting"));
    CHECK_FALSE(find(a, "seam_position"));
    CHECK_FALSE(find(a, "layer_height"));
}

TEST_CASE("Settings advice drops a change to the same value and keeps at most five", "[SettingsAdvice]")
{
    const SettingsAdvice::Plate p = plate();
    const std::string reply = "{\"summary\": \"S\", \"suggestions\": ["
                              "{\"key\": \"layer_height\", \"value\": \"0.2\", \"reason\": \"Same.\"},"
                              "{\"key\": \"layer_height\", \"value\": \"0.16\", \"reason\": \"A repeat of a dropped one.\"},"
                              "{\"key\": \"wall_loops\", \"value\": \"3\", \"reason\": \"1\"},"
                              "{\"key\": \"top_shell_layers\", \"value\": \"6\", \"reason\": \"2\"},"
                              "{\"key\": \"bottom_shell_layers\", \"value\": \"5\", \"reason\": \"3\"},"
                              "{\"key\": \"brim_width\", \"value\": \"8\", \"reason\": \"4\"},"
                              "{\"key\": \"support_threshold_angle\", \"value\": \"40\", \"reason\": \"5\"},"
                              "{\"key\": \"ironing_type\", \"value\": \"top\", \"reason\": \"6\"}"
                              "]}";
    const SettingsAdvice::Advice a = SettingsAdvice::parse(reply, p);
    REQUIRE(a.ok);
    CHECK(a.changes.size() == SettingsAdvice::kMaxChanges);
    CHECK(a.dropped == 3);
    CHECK_FALSE(find(a, "layer_height"));
    CHECK_FALSE(find(a, "ironing_type"));
}

TEST_CASE("Settings advice says when the answer is not of the expected form", "[SettingsAdvice]")
{
    const SettingsAdvice::Plate p = plate();
    CHECK_FALSE(SettingsAdvice::parse("I think you should add a brim.", p).ok);
    CHECK_FALSE(SettingsAdvice::parse("{\"answer\": \"add a brim\"}", p).ok);
    const SettingsAdvice::Advice none = SettingsAdvice::parse("{\"summary\": \"Looks fine as set.\", \"suggestions\": []}", p);
    CHECK(none.ok);
    CHECK(none.changes.empty());
    CHECK(none.dropped == 0);
}

TEST_CASE("Settings advice reads any reply in bounded work", "[SettingsAdvice]")
{
    const SettingsAdvice::Plate p = plate();
    const std::string answer = "{\"summary\": \"S\", \"suggestions\": [{\"key\": \"wall_loops\", \"value\": \"3\", \"reason\": \"R\"}]}";

    // Deep nesting is passed over without being parsed; an answer after it is still found.
    const std::string deep = std::string(30000, '{') + "\"x\"" + std::string(30000, '}');
    CHECK_FALSE(SettingsAdvice::parse(deep, p).ok);
    CHECK(SettingsAdvice::parse(std::string(20, '[') + std::string(20, ']') + answer, p).changes.size() == 1);

    // Braces that never close: a later answer is still found while the starts examined stay under the bound.
    CHECK(SettingsAdvice::parse(std::string(100, '{') + " " + answer, p).changes.size() == 1);
    CHECK_FALSE(SettingsAdvice::parse(std::string(60000, '{'), p).ok);

    // Only the first kMaxReplyBytes are read.
    const std::string padding(SettingsAdvice::kMaxReplyBytes, 'x');
    CHECK(SettingsAdvice::parse(answer + padding, p).ok);
    CHECK_FALSE(SettingsAdvice::parse(padding + answer, p).ok);

    // Values of other types are dropped, never thrown on.
    CHECK_FALSE(SettingsAdvice::parse("{\"summary\": 5, \"suggestions\": []}", p).ok);
    const SettingsAdvice::Advice odd = SettingsAdvice::parse(
        "{\"summary\": \"S\", \"suggestions\": [null, 3, [1], {\"key\": null, \"value\": \"3\", \"reason\": \"R\"},"
        " {\"key\": \"wall_loops\", \"value\": {\"a\": 1}, \"reason\": \"R\"}, {\"key\": \"wall_loops\", \"value\": 3, \"reason\": [\"R\"]}]}",
        p);
    CHECK(odd.ok);
    CHECK(odd.changes.empty());
    CHECK(odd.dropped == 6);

    // Text that is not UTF-8 is not an answer.
    CHECK_FALSE(SettingsAdvice::parse("{\"summary\": \"\xff\xfe\", \"suggestions\": []}", p).ok);
}

TEST_CASE("Settings advice clips text without cutting a character", "[SettingsAdvice]")
{
    CHECK(SettingsAdvice::clipped("abc", 10) == "abc");
    CHECK(SettingsAdvice::clipped("ab\xc3\xa9", 3) == "ab");
    CHECK(SettingsAdvice::clipped("ab\xc3\xa9", 4) == "ab\xc3\xa9");
}

TEST_CASE("Settings advice keeps a layer height inside the printer's range", "[SettingsAdvice]")
{
    SettingsAdvice::Plate p = plate();
    p.min_layer = 0.08;
    p.max_layer = 0.28;
    CHECK(has(SettingsAdvice::prompt(p), "and from 0.08 to 0.28 mm on this printer"));
    const auto one = [&p](const std::string &value) {
        return SettingsAdvice::parse("{\"summary\": \"S\", \"suggestions\": [{\"key\": \"layer_height\", \"value\": \"" + value +
                                         "\", \"reason\": \"R\"}]}",
                                     p);
    };
    CHECK(one("0.28").changes.size() == 1);
    CHECK(one("0.32").changes.empty()); // thinner than the 0.4 nozzle, thicker than the printer allows
    CHECK(one("0.06").changes.empty());
}

TEST_CASE("Settings advice keeps a change to a setting the objects print differently", "[SettingsAdvice]")
{
    SettingsAdvice::Plate p = plate();
    for (auto &s : p.settings)
        if (s.key == "wall_loops")
            s.varies = true; // one object has its own value, the others print the process's 2
    CHECK(has(SettingsAdvice::prompt(p), "- wall_loops: differs by object (see their own settings above), 2 where an object has none;"));
    const SettingsAdvice::Advice a =
        SettingsAdvice::parse("{\"summary\": \"S\", \"suggestions\": [{\"key\": \"wall_loops\", \"value\": \"2\", \"reason\": \"R\"}]}", p);
    REQUIRE(a.changes.size() == 1);
    CHECK(a.changes.front().proposed == "2");
    CHECK(a.changes.front().now.empty()); // shown as "differs by object"
    for (auto &s : p.settings)
        if (s.key == "wall_loops")
            s.value.clear(); // every object has its own value
    CHECK(has(SettingsAdvice::prompt(p), "- wall_loops: differs by object (see their own settings above); Wall loops;"));
}

TEST_CASE("Settings advice names the printer's layer range as far as it is known", "[SettingsAdvice]")
{
    SettingsAdvice::Plate p = plate();
    p.min_layer = 0.08;
    CHECK(has(SettingsAdvice::prompt(p), "and at least 0.08 mm on this printer"));
    p.min_layer = 0.;
    p.max_layer = 0.28;
    CHECK(has(SettingsAdvice::prompt(p), "and at most 0.28 mm on this printer"));
    p.max_layer = 0.;
    CHECK_FALSE(has(SettingsAdvice::prompt(p), "on this printer"));
}
