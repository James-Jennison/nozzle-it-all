#include "ColorPlan.hpp"

#include <algorithm>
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
