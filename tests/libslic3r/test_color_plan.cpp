#include <catch2/catch_all.hpp>

#include "test_utils.hpp"
#include "libslic3r/ColorPlan.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/Semver.hpp"

#include <string>
#include <vector>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {
ColorPlan::Plan sample_plan()
{
    ColorPlan::Plan plan;
    plan.reference = "/pictures/blanche.png";
    ColorPlan::Part skin;
    skin.name = "Skin"; skin.target_hex = "#F2C9A8"; skin.slot = 2; skin.share = 0.08; skin.recipe = "Skin Tone spool"; skin.key = true;
    ColorPlan::Part trousers;
    trousers.name = "Trousers"; trousers.target_hex = "#B8A27A"; trousers.slot = 5; trousers.predicted_hex = "#B0A07F"; trousers.share = 0.07;
    trousers.mix_components = 4; trousers.least_share = 0.2; trousers.whole_layers = true; trousers.recipe = "C 20 + M 20 + Y 30 + W 30";
    ColorPlan::Part kimono;
    kimono.name = "Kimono"; kimono.target_hex = "#50D3B2"; kimono.slot = 1; kimono.share = 0.41;
    plan.parts = {skin, trousers, kimono};
    return plan;
}
} // namespace

TEST_CASE("A color plan keeps every field through its text form", "[ColorPlan]")
{
    const ColorPlan::Plan plan = sample_plan();
    const auto            back = ColorPlan::from_json(ColorPlan::to_json(plan));
    REQUIRE(back.has_value());
    CHECK(back->reference == plan.reference);
    REQUIRE(back->parts.size() == 3);
    CHECK(back->parts[0].name == "Skin");
    CHECK(back->parts[0].key);
    CHECK(back->parts[1].mix_components == 4);
    CHECK_THAT(back->parts[1].least_share, WithinAbs(0.2, 1e-9));
    CHECK(back->parts[1].predicted_hex == "#B0A07F");
    CHECK(back->parts[2].slot == 1);
    CHECK_FALSE(ColorPlan::from_json("not json").has_value());
    CHECK_FALSE(ColorPlan::from_json("{\"parts\": 3}").has_value());
}

TEST_CASE("A color plan is judged by the colors loaded now, and says what is a miss and what will stripe", "[ColorPlan]")
{
    const ColorPlan::Plan plan = sample_plan();
    // Slot 2 holds a strong yellow where the skin was meant to be pale: a large miss on a key part.
    const std::vector<std::string> slots = {"#50D3B2", "#E6B04B", "#623412", "#AA2E37", "#B0A07F"};
    const ColorPlan::Evaluation    eval  = ColorPlan::evaluate(plan, slots, 0.1);
    REQUIRE(eval.rows.size() == 3);
    CHECK(eval.rows[0].big_miss);
    CHECK(eval.rows[0].off > ColorPlan::k_big_miss_key);
    CHECK(eval.rows[0].predicted_hex == "#E6B04B");
    CHECK_FALSE(eval.rows[1].big_miss);
    CHECK(eval.rows[1].stripes);                                    // a four-way mix in whole layers
    CHECK_THAT(eval.rows[1].period, WithinAbs(0.5, 1e-9));
    CHECK(eval.rows[2].off < 1.);                                   // the kimono is on the color it asked for
    CHECK_FALSE(eval.rows[2].stripes);
    CHECK(eval.misses == 1);
    CHECK(eval.striped == 1);

    // Swap the skin spool for the right one: the miss is gone.
    const std::vector<std::string> fixed = {"#50D3B2", "#F5DDC8", "#623412", "#AA2E37", "#B0A07F"};
    const ColorPlan::Evaluation    again = ColorPlan::evaluate(plan, fixed, 0.1);
    CHECK(again.misses == 0);
}

TEST_CASE("A mix that is split into sub-layers or has fewer than two colors is not judged for stripes", "[ColorPlan]")
{
    CHECK_FALSE(ColorPlan::stripe_risk(4, 0.2, false, 0.1).likely);
    CHECK_FALSE(ColorPlan::stripe_risk(1, 0.05, true, 0.1).likely);
    CHECK_FALSE(ColorPlan::stripe_risk(2, 0.25, true, 0.1).likely);
    CHECK(ColorPlan::stripe_risk(2, 0.05, true, 0.1).likely);
}

TEST_CASE("A color plan stored with a project comes back with it", "[ColorPlan][3mf]")
{
    ScopedTemporaryDir backup{"orca_color_plan"};
    Model              model;
    model.set_backup_path(backup.string());
    auto *object = model.add_object();
    object->name = "plan round trip";
    object->add_volume(make_cube(20, 20, 2));
    object->add_instance();
    model.model_info = std::make_shared<ModelInfo>();
    const std::string text = ColorPlan::to_json(sample_plan());
    model.model_info->metadata_items[ColorPlan::k_metadata_key] = text;

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_key_value("filament_settings_id", new ConfigOptionStrings(std::vector<std::string>{"A", "B"}));
    ScopedTemporaryFile file{".3mf"};
    StoreParams params;
    params.path     = file.string().c_str();
    params.model    = &model;
    params.config   = &config;
    params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
    REQUIRE(store_bbs_3mf(params));

    Model                             loaded;
    DynamicPrintConfig                loaded_config = DynamicPrintConfig::full_print_config();
    ConfigSubstitutionContext         substitutions{ForwardCompatibilitySubstitutionRule::Enable};
    PlateDataPtrs                     plates;
    std::vector<Preset *>             presets;
    bool                              bbs = false, orca = false;
    Semver                            version;
    REQUIRE(load_bbs_3mf(file.string().c_str(), &loaded_config, &substitutions, &loaded, &plates, &presets, &bbs, &orca, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    release_PlateData_list(plates);
    for (auto *preset : presets)
        delete preset;
    REQUIRE(loaded.model_info != nullptr);
    const auto found = loaded.model_info->metadata_items.find(ColorPlan::k_metadata_key);
    REQUIRE(found != loaded.model_info->metadata_items.end());
    const auto back = ColorPlan::from_json(found->second);
    REQUIRE(back.has_value());
    CHECK(back->parts.size() == 3);
    CHECK(back->reference == "/pictures/blanche.png");
}

TEST_CASE("Color rules are kept with the plan and say which of them hold", "[ColorPlan][Rules]")
{
    ColorPlan::Plan plan = sample_plan();
    ColorPlan::Rule on_skin;      on_skin.kind = ColorPlan::Rule::Kind::OnSpool;  on_skin.part = "skin"; on_skin.spool = "Skin Tone";
    ColorPlan::Rule distinct;     distinct.kind = ColorPlan::Rule::Kind::Distinct; distinct.part = "Skin"; distinct.other = "Kimono";
    ColorPlan::Rule plinth;       plinth.kind = ColorPlan::Rule::Kind::OneColor;  plinth.below_mm = 8.3;
    ColorPlan::Rule never_mix;    never_mix.kind = ColorPlan::Rule::Kind::NeverMix; never_mix.part = "Trousers";
    ColorPlan::Rule unknown_part; unknown_part.kind = ColorPlan::Rule::Kind::NeverMix; unknown_part.part = "Shoes";
    plan.rules = {on_skin, distinct, plinth, never_mix, unknown_part};

    SECTION("they survive the text form")
    {
        const auto back = ColorPlan::from_json(ColorPlan::to_json(plan));
        REQUIRE(back.has_value());
        REQUIRE(back->rules.size() == 5);
        CHECK(back->rules[0].kind == ColorPlan::Rule::Kind::OnSpool);
        CHECK(back->rules[0].spool == "Skin Tone");
        CHECK(back->rules[2].kind == ColorPlan::Rule::Kind::OneColor);
        CHECK_THAT(back->rules[2].below_mm, WithinAbs(8.3, 1e-9));
        CHECK(back->rules[3].part == "Trousers");
        // A plan without rules is read as before.
        CHECK(ColorPlan::from_json("{\"parts\": []}")->rules.empty());
    }

    SECTION("a rule is kept, broken or not checked by what the project holds now")
    {
        const std::vector<std::string> names  = {"Mika3D PLA Cyan", "Gryddle PLA Skin Tone", "Sunlu Coffee Brown", "Mika3D PLA Red", "Mix"};
        const std::vector<std::string> colors = {"#50D3B2", "#F5DDC8", "#623412", "#AA2E37", "#B0A07F"};
        const auto one_slot = [](double) { return std::vector<int>{3}; };
        auto r = ColorPlan::check_rules(plan, names, colors, one_slot);
        REQUIRE(r.size() == 5);
        CHECK(r[0].state == ColorPlan::RuleResult::State::Kept);     // skin is on slot 2, Skin Tone
        CHECK(r[1].state == ColorPlan::RuleResult::State::Kept);     // skin pale, kimono cyan
        CHECK(r[2].state == ColorPlan::RuleResult::State::Kept);     // the plinth is all slot 3
        CHECK(r[3].state == ColorPlan::RuleResult::State::Broken);   // the trousers are a four-color mix
        CHECK(r[4].state == ColorPlan::RuleResult::State::NotChecked); // no part called Shoes

        // The skin spool swapped for another: the rule is broken and says what the skin is on.
        const std::vector<std::string> swapped = {"Mika3D PLA Cyan", "Panchroma PLA Peach", "Sunlu Coffee Brown", "Mika3D PLA Red", "Mix"};
        r = ColorPlan::check_rules(plan, swapped, colors, one_slot);
        CHECK(r[0].state == ColorPlan::RuleResult::State::Broken);
        CHECK(r[0].found == "Panchroma PLA Peach");

        // A plinth with the top ring in another filament.
        r = ColorPlan::check_rules(plan, names, colors, [](double) { return std::vector<int>{1, 3}; });
        CHECK(r[2].state == ColorPlan::RuleResult::State::Broken);
        CHECK(r[2].found == "Mika3D PLA Cyan");
        CHECK(r[2].found2 == "Sunlu Coffee Brown");

        // Skin and kimono on one filament are not distinct.
        ColorPlan::Plan same = plan;
        same.parts[2].slot = 2;
        r = ColorPlan::check_rules(same, names, colors, one_slot);
        CHECK(r[1].state == ColorPlan::RuleResult::State::Broken);
    }
}

TEST_CASE("Color rules are applied to a painting suggestion before it is shown", "[ColorPlan][Rules]")
{
    ColorPlan::Rule on_skin;   on_skin.kind = ColorPlan::Rule::Kind::OnSpool;  on_skin.part = "Skin"; on_skin.spool = "Skin Tone";
    ColorPlan::Rule never_mix; never_mix.kind = ColorPlan::Rule::Kind::NeverMix; never_mix.part = "Hair";
    ColorPlan::Rule distinct;  distinct.kind = ColorPlan::Rule::Kind::Distinct; distinct.part = "Skin"; distinct.other = "Kimono";
    const std::vector<ColorPlan::Slot> slots = {{1, "Mika3D PLA Cyan", "#50D3B2", false}, {2, "Gryddle PLA Skin Tone", "#F5DDC8", false},
                                                {3, "Sunlu Coffee Brown", "#623412", false}, {4, "Mix of 1 and 3", "#6A7A55", true}};
    const std::vector<std::string> parts = {"skin", "Hair", "Kimono", "Shoes"};

    SECTION("a part is kept on its spool, a part that must not be a mix gets the nearest plain filament")
    {
        std::vector<int> choice = {1, -1, 1, 0}; // skin on cyan, hair a proposed mix (for a brown), kimono on cyan
        const auto changes = ColorPlan::enforce({on_skin, never_mix}, parts, choice, slots, {"#6B4A2E"});
        REQUIRE(changes.size() == 2);
        CHECK(changes[0].kind == ColorPlan::Change::Kind::KeptOnSpool);
        CHECK(changes[0].spool == "Skin Tone");
        CHECK(changes[1].kind == ColorPlan::Change::Kind::MadePlain);
        CHECK(choice[0] == 2);   // Skin Tone
        CHECK(choice[1] == 3);   // Coffee Brown is nearest to the brown the mix was for
        CHECK(choice[2] == 1);   // the kimono is untouched
        CHECK(choice[3] == 0);
    }
    SECTION("parts that must differ are reported, never changed")
    {
        std::vector<int> choice = {2, 3, 2, 0};
        const auto changes = ColorPlan::enforce({distinct}, parts, choice, slots, {});
        REQUIRE(changes.size() == 1);
        CHECK(changes[0].kind == ColorPlan::Change::Kind::SameFilament);
        CHECK(changes[0].other == "Kimono");
        CHECK(choice == std::vector<int>{2, 3, 2, 0});
    }
    SECTION("a suggestion that already keeps the rules is left as it is")
    {
        std::vector<int> choice = {2, 3, 1, 0};
        CHECK(ColorPlan::enforce({on_skin, never_mix, distinct}, parts, choice, slots, {}).empty());
        CHECK(choice == std::vector<int>{2, 3, 1, 0});
    }
}

TEST_CASE("A spool's name is the preset's name without the project it came in", "[ColorPlan]")
{
    CHECK(ColorPlan::spool_name("Sunlu PLA+ Coffee Brown(Blanche11-plan4.3mf)") == "Sunlu PLA+ Coffee Brown");
    CHECK(ColorPlan::spool_name("Gryddle PLA Skin Tone") == "Gryddle PLA Skin Tone");
    CHECK(ColorPlan::spool_name("Generic PLA (draft)") == "Generic PLA (draft)");
    CHECK(ColorPlan::spool_name("(x.3mf)") == "(x.3mf)");
}
