#include <catch2/catch_all.hpp>
#include <algorithm>

#include "libslic3r/ColorPlan.hpp"
#include "libslic3r/SpoolPicker.hpp"

using namespace Slic3r;

namespace {
SpoolPicker::Candidate spool(int number, const char *name, const char *color, int slot = -1)
{
    SpoolPicker::Candidate c;
    c.number = number; c.name = name; c.color = color; c.loaded_slot = slot;
    return c;
}
ColorPlan::Part part(const char *name, const char *hex, double share)
{
    ColorPlan::Part p;
    p.name = name; p.target_hex = hex; p.share = share;
    return p;
}
} // namespace

TEST_CASE("Spool picker ranks the loadout nearest the plan first", "[SpoolPicker]")
{
    ColorPlan::Plan plan;
    plan.parts = {part("Dress", "#CC2222", 0.5), part("Hair", "#EEEEEE", 0.3), part("Skin", "#F2C9A8", 0.2)};
    std::vector<SpoolPicker::Candidate> spools = {
        spool(1, "Red", "#CC2222"), spool(2, "White", "#F0F0F0"), spool(3, "Skin Tone", "#F2C9A8"),
        spool(4, "Blue", "#2222CC"), spool(5, "Black", "#111111"), spool(6, "Green", "#22AA22")};
    SpoolPicker::Options o;
    const auto out = SpoolPicker::pick(plan, spools, o);
    REQUIRE_FALSE(out.empty());
    CHECK(out.front().rules_kept);
    CHECK(out.front().error < 3.);
    for (size_t i = 1; i < out.size(); ++i)
        CHECK(out[i - 1].error <= out[i].error + 1e-9);
    // the three spools that match are all in the best loadout
    for (const int want : {0, 1, 2})
        CHECK(std::find(out.front().spools.begin(), out.front().spools.end(), want) != out.front().spools.end());
}

TEST_CASE("Spool picker keeps the on-spool rule and counts swaps", "[SpoolPicker]")
{
    ColorPlan::Plan plan;
    plan.parts = {part("Skin", "#E0B090", 0.4), part("Dress", "#CC2222", 0.6)};
    ColorPlan::Rule rule;
    rule.kind = ColorPlan::Rule::Kind::OnSpool; rule.part = "Skin"; rule.spool = "Skin Tone";
    plan.rules.push_back(rule);
    std::vector<SpoolPicker::Candidate> spools = {
        spool(1, "Red", "#CC2222", 0), spool(2, "Tan", "#E0B090", 1), spool(3, "Skin Tone", "#F2C9A8"),
        spool(4, "Blue", "#2222CC", 2), spool(5, "Black", "#111111", 3)};
    SpoolPicker::Options o;
    const auto out = SpoolPicker::pick(plan, spools, o);
    REQUIRE_FALSE(out.empty());
    // best loadout that keeps the rule holds the Skin Tone spool
    const auto &best = out.front().loaded_now ? out[1] : out.front();
    CHECK(best.rules_kept);
    CHECK(std::find(best.spools.begin(), best.spools.end(), 2) != best.spools.end());
    // the loaded-now loadout is offered, breaks the rule (no Skin Tone loaded), and needs no swaps
    const auto now = std::find_if(out.begin(), out.end(), [](const auto &l) { return l.loaded_now; });
    REQUIRE(now != out.end());
    CHECK_FALSE(now->rules_kept);
    CHECK(now->swaps.empty());
    CHECK_FALSE(best.swaps.empty());
}

TEST_CASE("Spool picker only-loaded pool and empty inputs", "[SpoolPicker]")
{
    ColorPlan::Plan plan;
    plan.parts = {part("A", "#CC2222", 1.)};
    SpoolPicker::Options o;
    CHECK(SpoolPicker::pick(plan, {}, o).empty());
    CHECK(SpoolPicker::pick(ColorPlan::Plan{}, {spool(1, "Red", "#CC2222")}, o).empty());
    std::vector<SpoolPicker::Candidate> spools = {spool(1, "Red", "#CC2222"), spool(2, "Blue", "#2222CC", 0)};
    o.pool = SpoolPicker::Pool::LoadedOnly;
    const auto out = SpoolPicker::pick(plan, spools, o);
    REQUIRE_FALSE(out.empty());
    CHECK(out.front().spools == std::vector<int>{1});
}
