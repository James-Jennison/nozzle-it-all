#include "ColorPlan.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include <nlohmann/json.hpp>

#include "ColorDecomposeRecipe.hpp"

namespace Slic3r {
namespace ColorPlan {

using json = nlohmann::json;

static const char *evidence_word(Evidence e) { return e == Evidence::Printed ? "printed" : e == Evidence::UnfittedKit ? "unfitted" : "predicted"; }
static Evidence     evidence_of(const std::string &s) { return s == "printed" ? Evidence::Printed : s == "unfitted" ? Evidence::UnfittedKit : Evidence::Predicted; }

std::string to_json(const Plan &plan)
{
    json out;
    out["version"] = 1;
    if (!plan.reference.empty())
        out["reference"] = plan.reference;
    json parts = json::array();
    for (const Part &p : plan.parts)
        parts.push_back({{"name", p.name}, {"target", p.target_hex}, {"slot", p.slot}, {"predicted", p.predicted_hex}, {"share", p.share},
                         {"recipe", p.recipe}, {"evidence", evidence_word(p.evidence)}, {"key", p.key}, {"components", p.mix_components},
                         {"least_share", p.least_share}, {"whole_layers", p.whole_layers}});
    out["parts"] = parts;
    json rules = json::array();
    for (const Rule &r : plan.rules)
        rules.push_back({{"kind", int(r.kind)}, {"part", r.part}, {"other", r.other}, {"spool", r.spool}, {"below_mm", r.below_mm}});
    if (!rules.empty())
        out["rules"] = rules;
    return out.dump();
}

std::optional<Plan> from_json(const std::string &text)
{
    const json doc = json::parse(text, nullptr, false);
    if (doc.is_discarded() || !doc.is_object() || !doc.contains("parts") || !doc["parts"].is_array())
        return std::nullopt;
    Plan plan;
    if (doc.contains("reference") && doc["reference"].is_string())
        plan.reference = doc["reference"].get<std::string>();
    const auto str = [](const json &j, const char *k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
    const auto num = [](const json &j, const char *k, double d) { return j.contains(k) && j[k].is_number() ? j[k].get<double>() : d; };
    const auto flag = [](const json &j, const char *k, bool d) { return j.contains(k) && j[k].is_boolean() ? j[k].get<bool>() : d; };
    for (const json &j : doc["parts"]) {
        if (!j.is_object())
            continue;
        Part p;
        p.name           = str(j, "name").substr(0, 80);
        p.target_hex     = str(j, "target");
        p.slot           = int(num(j, "slot", 0));
        p.predicted_hex  = str(j, "predicted");
        p.share          = std::clamp(num(j, "share", 0.), 0., 1.);
        p.recipe         = str(j, "recipe").substr(0, 160);
        p.evidence       = evidence_of(str(j, "evidence"));
        p.key            = flag(j, "key", false);
        p.mix_components = std::max(1, int(num(j, "components", 1)));
        p.least_share    = std::clamp(num(j, "least_share", 1.), 0., 1.);
        p.whole_layers   = flag(j, "whole_layers", true);
        plan.parts.push_back(std::move(p));
    }
    if (doc.contains("rules") && doc["rules"].is_array())
        for (const json &j : doc["rules"]) {
            if (!j.is_object())
                continue;
            const int kind = int(num(j, "kind", 0));
            if (kind < 0 || kind > int(Rule::Kind::NeverMix))
                continue;
            Rule r;
            r.kind     = Rule::Kind(kind);
            r.part     = str(j, "part").substr(0, 80);
            r.other    = str(j, "other").substr(0, 80);
            r.spool    = str(j, "spool").substr(0, 80);
            r.below_mm = std::clamp(num(j, "below_mm", 0.), 0., 1000.);
            plan.rules.push_back(std::move(r));
        }
    return plan;
}

StripeRisk stripe_risk(int components, double least_share, bool whole_layers, double layer_height)
{
    StripeRisk risk;
    if (!whole_layers || components < 2)
        return risk;
    const bool many = components >= 3;
    const bool thin = least_share > 0. && least_share < 0.2 - 1e-9;
    if (!many && !thin)
        return risk;
    risk.likely = true;
    if (least_share > 0. && layer_height > 0.)
        risk.period = layer_height / least_share;
    return risk;
}

static std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

static const Part *find_part(const Plan &plan, const std::string &name)
{
    const std::string want = lowered(name);
    for (const Part &p : plan.parts)
        if (lowered(p.name) == want)
            return &p;
    return nullptr;
}

std::vector<RuleResult> check_rules(const Plan &plan, const std::vector<std::string> &slot_names, const std::vector<std::string> &slot_colors,
                                    const SlotsBelow &slots_below)
{
    const auto name_of = [&](int slot) { return slot >= 1 && size_t(slot) <= slot_names.size() ? slot_names[size_t(slot - 1)] : "filament " + std::to_string(slot); };
    std::vector<RuleResult> out;
    for (const Rule &rule : plan.rules) {
        RuleResult result;
        const Part *a = rule.kind == Rule::Kind::OneColor ? nullptr : find_part(plan, rule.part);
        switch (rule.kind) {
        case Rule::Kind::OnSpool:
            if (a != nullptr && a->slot >= 1 && size_t(a->slot) <= slot_names.size() && !rule.spool.empty()) {
                const bool kept = lowered(slot_names[size_t(a->slot - 1)]).find(lowered(rule.spool)) != std::string::npos;
                result.state = kept ? RuleResult::State::Kept : RuleResult::State::Broken;
                result.found = name_of(a->slot);
            }
            break;
        case Rule::Kind::Distinct: {
            const Part *b = find_part(plan, rule.other);
            if (a != nullptr && b != nullptr && a->slot >= 1 && b->slot >= 1) {
                const bool same_slot = a->slot == b->slot;
                const std::string ca = size_t(a->slot) <= slot_colors.size() ? slot_colors[size_t(a->slot - 1)] : std::string();
                const std::string cb = size_t(b->slot) <= slot_colors.size() ? slot_colors[size_t(b->slot - 1)] : std::string();
                const double apart = ca.empty() || cb.empty() ? 1e9 : color_decompose_lab_distance(ca, cb);
                const bool kept = !same_slot && apart >= k_distinct_apart;
                result.state = kept ? RuleResult::State::Kept : RuleResult::State::Broken;
                result.found = name_of(a->slot);
                result.found2 = name_of(b->slot);
            }
            break;
        }
        case Rule::Kind::OneColor:
            if (slots_below && rule.below_mm > 0.) {
                const std::vector<int> slots = slots_below(rule.below_mm);
                if (!slots.empty()) {
                    std::vector<int> distinct = slots;
                    std::sort(distinct.begin(), distinct.end());
                    distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
                    result.state = distinct.size() == 1 ? RuleResult::State::Kept : RuleResult::State::Broken;
                    if (distinct.size() > 1) {
                        result.found  = name_of(distinct[0]);
                        result.found2 = name_of(distinct[1]);
                    }
                }
            }
            break;
        case Rule::Kind::NeverMix:
            if (a != nullptr) {
                result.state = a->mix_components >= 2 ? RuleResult::State::Broken : RuleResult::State::Kept;
                result.found = a->recipe;
            }
            break;
        }
        out.push_back(std::move(result));
    }
    return out;
}

std::vector<Change> enforce(const std::vector<Rule> &rules, const std::vector<std::string> &part_names, std::vector<int> &choice, const std::vector<Slot> &slots,
                            const std::vector<std::string> &mix_wanted)
{
    std::vector<Change> out;
    const auto parts_named = [&](const std::string &name) {
        std::vector<size_t> found;
        for (size_t i = 0; i < part_names.size() && i < choice.size(); ++i)
            if (!part_names[i].empty() && lowered(part_names[i]) == lowered(name))
                found.push_back(i);
        return found;
    };
    for (const Rule &rule : rules) {
        switch (rule.kind) {
        case Rule::Kind::OnSpool: {
            int slot = 0;
            for (const Slot &s : slots)
                if (!s.mixed && !rule.spool.empty() && lowered(s.name).find(lowered(rule.spool)) != std::string::npos) { slot = s.index; break; }
            if (slot <= 0)
                break;
            for (const size_t i : parts_named(rule.part))
                if (choice[i] != slot) {
                    choice[i] = slot;
                    out.push_back({Change::Kind::KeptOnSpool, rule.part, {}, rule.spool});
                }
            break;
        }
        case Rule::Kind::NeverMix:
            for (const size_t i : parts_named(rule.part))
                if (choice[i] < 0) {
                    const size_t m = size_t(-1 - choice[i]);
                    const std::string wanted = m < mix_wanted.size() ? mix_wanted[m] : std::string();
                    int    best = 0;
                    double near = 1e18;
                    for (const Slot &s : slots)
                        if (!s.mixed)
                            if (const double d = color_decompose_lab_distance(s.color, wanted); d < near) { near = d; best = s.index; }
                    if (best > 0) {
                        choice[i] = best;
                        out.push_back({Change::Kind::MadePlain, rule.part, {}, {}});
                    }
                }
            break;
        case Rule::Kind::Distinct:
            for (const size_t a : parts_named(rule.part))
                for (const size_t b : parts_named(rule.other))
                    if (choice[a] > 0 && choice[a] == choice[b])
                        out.push_back({Change::Kind::SameFilament, rule.part, rule.other, {}});
            break;
        case Rule::Kind::OneColor: break; // a matter of faces, not parts
        }
    }
    return out;
}

std::string spool_name(std::string name)
{
    const size_t open = name.rfind('(');
    if (open != std::string::npos && open > 0 && name.size() > 5 && name.compare(name.size() - 5, 5, ".3mf)") == 0)
        name.erase(open);
    return name;
}

Evaluation evaluate(const Plan &plan, const std::vector<std::string> &slot_colors, double layer_height)
{
    Evaluation out;
    for (const Part &part : plan.parts) {
        Row row;
        row.part = part;
        const bool is_mix = part.mix_components >= 2;
        if (is_mix && !part.predicted_hex.empty())
            row.predicted_hex = part.predicted_hex;
        else if (part.slot >= 1 && size_t(part.slot) <= slot_colors.size())
            row.predicted_hex = slot_colors[size_t(part.slot - 1)];
        else
            row.predicted_hex = part.predicted_hex;
        row.off = row.predicted_hex.empty() || part.target_hex.empty() ? 0. : color_decompose_lab_distance(part.target_hex, row.predicted_hex);
        if (row.off > 1e8)
            row.off = 0.; // a color that could not be read is not a miss
        row.big_miss = row.off > (part.key ? k_big_miss_key : k_big_miss);
        if (is_mix) {
            const StripeRisk risk = stripe_risk(part.mix_components, part.least_share, part.whole_layers, layer_height);
            row.stripes = risk.likely;
            row.period  = risk.period;
        }
        if (row.big_miss)
            ++out.misses;
        if (row.stripes)
            ++out.striped;
        out.rows.push_back(std::move(row));
    }
    return out;
}

} // namespace ColorPlan
} // namespace Slic3r
