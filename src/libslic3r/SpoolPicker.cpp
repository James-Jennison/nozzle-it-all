#include "SpoolPicker.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>

#include "ColorDecomposeRecipe.hpp"

namespace Slic3r {
namespace SpoolPicker {

namespace {

std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

struct Problem
{
    std::vector<double>              weight;     // per part, the share (never 0)
    std::vector<std::vector<double>> off;        // [part][candidate]
    std::vector<int>                 part_of_name; // unused
    const ColorPlan::Plan           *plan{nullptr};
    const std::vector<Candidate>    *candidates{nullptr};
    std::vector<size_t>              parts;      // indexes of the plan's parts that have a target color
};

int part_named(const ColorPlan::Plan &plan, const std::string &name)
{
    const std::string want = lowered(name);
    for (size_t i = 0; i < plan.parts.size(); ++i)
        if (lowered(plan.parts[i].name) == want)
            return int(i);
    return -1;
}

// One combination of candidates judged: where each part goes, the error, and the rules it breaks.
Loadout judge(const Problem &p, const std::vector<int> &combo)
{
    const ColorPlan::Plan &plan = *p.plan;
    Loadout out;
    out.spools = combo;
    out.part_candidate.assign(plan.parts.size(), -1);
    // Each part on the spool nearest it, unless a rule puts it on a named spool.
    std::vector<int> forced(plan.parts.size(), -1); // the candidate a rule puts the part on, or -2 when the rule's spool is not in the loadout
    for (size_t r = 0; r < plan.rules.size(); ++r) {
        const ColorPlan::Rule &rule = plan.rules[r];
        if (rule.kind != ColorPlan::Rule::Kind::OnSpool)
            continue;
        const int part = part_named(plan, rule.part);
        if (part < 0)
            continue;
        int found = -2;
        for (const int c : combo)
            if (lowered((*p.candidates)[size_t(c)].name).find(lowered(rule.spool)) != std::string::npos) { found = c; break; }
        forced[size_t(part)] = found;
        if (found == -2)
            out.broken_rules.push_back(r);
    }
    for (const size_t i : p.parts) {
        int best = combo.front();
        if (forced[i] >= 0)
            best = forced[i];
        else
            for (const int c : combo)
                if (p.off[i][size_t(c)] < p.off[i][size_t(best)])
                    best = c;
        out.part_candidate[i] = best;
    }
    // Parts that must differ: two on one spool, the lighter moved to the next nearest spool it may be on.
    for (size_t r = 0; r < plan.rules.size(); ++r) {
        const ColorPlan::Rule &rule = plan.rules[r];
        if (rule.kind != ColorPlan::Rule::Kind::Distinct)
            continue;
        const int a = part_named(plan, rule.part), b = part_named(plan, rule.other);
        if (a < 0 || b < 0 || out.part_candidate[size_t(a)] < 0 || out.part_candidate[size_t(b)] < 0)
            continue;
        const auto apart = [&]() {
            const Candidate &ca = (*p.candidates)[size_t(out.part_candidate[size_t(a)])], &cb = (*p.candidates)[size_t(out.part_candidate[size_t(b)])];
            return out.part_candidate[size_t(a)] != out.part_candidate[size_t(b)] &&
                   color_decompose_lab_distance(ca.color, cb.color) >= ColorPlan::k_distinct_apart;
        };
        if (apart())
            continue;
        // The part with the smaller share moves, to the spool nearest it that is not the other's and not forced.
        const bool move_a = plan.parts[size_t(a)].share < plan.parts[size_t(b)].share;
        const size_t mover = size_t(move_a ? a : b), stay = size_t(move_a ? b : a);
        if (forced[mover] < 0) {
            int alt = -1;
            for (const int c : combo)
                if (c != out.part_candidate[stay] && (alt < 0 || p.off[mover][size_t(c)] < p.off[mover][size_t(alt)])) {
                    const int saved = out.part_candidate[mover];
                    out.part_candidate[mover] = c;
                    const bool ok = [&]() {
                        const Candidate &ca = (*p.candidates)[size_t(out.part_candidate[size_t(a)])], &cb = (*p.candidates)[size_t(out.part_candidate[size_t(b)])];
                        return color_decompose_lab_distance(ca.color, cb.color) >= ColorPlan::k_distinct_apart;
                    }();
                    out.part_candidate[mover] = saved;
                    if (ok)
                        alt = c;
                }
            if (alt >= 0)
                out.part_candidate[mover] = alt;
        }
        if (!apart())
            out.broken_rules.push_back(r);
    }
    double total = 0., weight = 0.;
    for (const size_t i : p.parts) {
        total += p.weight[i] * p.off[i][size_t(out.part_candidate[i])];
        weight += p.weight[i];
    }
    out.error = weight > 0. ? total / weight : 0.;
    std::sort(out.broken_rules.begin(), out.broken_rules.end());
    out.broken_rules.erase(std::unique(out.broken_rules.begin(), out.broken_rules.end()), out.broken_rules.end());
    out.rules_kept = out.broken_rules.empty();
    return out;
}

// Each loaded spool stays on the toolhead it is on; the others fill the free toolheads in order. Swaps: the toolheads whose spool
// differs from the one loaded there now.
void place(Loadout &loadout, const std::vector<Candidate> &candidates, int slots)
{
    std::vector<int> head(size_t(slots), -1);
    std::vector<int> rest;
    for (const int c : loadout.spools) {
        const int at = candidates[size_t(c)].loaded_slot;
        if (at >= 0 && at < slots && head[size_t(at)] < 0)
            head[size_t(at)] = c;
        else
            rest.push_back(c);
    }
    size_t next = 0;
    for (int &h : head)
        if (h < 0 && next < rest.size())
            h = rest[next++];
    std::vector<int> ordered;
    for (const int h : head)
        if (h >= 0)
            ordered.push_back(h);
    loadout.spools = ordered;
    loadout.swaps.clear();
    for (size_t t = 0; t < head.size(); ++t) {
        int now = -1;
        for (size_t c = 0; c < candidates.size(); ++c)
            if (candidates[c].loaded_slot == int(t)) { now = int(c); break; }
        if (head[t] >= 0 && head[t] != now)
            loadout.swaps.push_back(int(t));
    }
}

} // namespace

std::vector<Loadout> pick(const ColorPlan::Plan &plan, const std::vector<Candidate> &all, const Options &options)
{
    std::vector<Loadout> out;
    // The spools to choose from.
    std::vector<Candidate> candidates;
    for (const Candidate &c : all) {
        ColorDecomposeRgb rgb;
        if (!color_decompose_hex_to_rgb(c.color, rgb))
            continue;
        if (options.pool == Pool::LoadedOnly && c.loaded_slot < 0)
            continue;
        candidates.push_back(c);
    }
    Problem p;
    p.plan       = &plan;
    p.candidates = &candidates;
    for (size_t i = 0; i < plan.parts.size(); ++i) {
        ColorDecomposeRgb rgb;
        if (color_decompose_hex_to_rgb(plan.parts[i].target_hex, rgb))
            p.parts.push_back(i);
    }
    if (candidates.empty() || p.parts.empty())
        return out;
    p.weight.assign(plan.parts.size(), 0.);
    p.off.assign(plan.parts.size(), std::vector<double>(candidates.size(), 0.));
    for (const size_t i : p.parts) {
        p.weight[i] = std::max(plan.parts[i].share, 1e-6);
        for (size_t c = 0; c < candidates.size(); ++c)
            p.off[i][c] = color_decompose_lab_distance(plan.parts[i].target_hex, candidates[c].color);
    }
    const size_t k = std::min(size_t(std::max(options.slots, 1)), candidates.size());
    const auto   loaded_count = [&](const std::vector<int> &combo) {
        return int(std::count_if(combo.begin(), combo.end(), [&](int c) { return candidates[size_t(c)].loaded_slot >= 0; }));
    };
    // Every k-combination, judged; the best few kept.
    std::vector<Loadout> good, bad;
    std::vector<int>     combo(k);
    std::iota(combo.begin(), combo.end(), 0);
    const auto consider = [&](const std::vector<int> &c) {
        if (options.pool == Pool::LoadedPlusSwaps && loaded_count(c) < int(k) - std::max(options.swaps, 0))
            return;
        Loadout l = judge(p, c);
        auto &bucket = l.rules_kept ? good : bad;
        bucket.push_back(std::move(l));
        // Keep the lists short: only the best 50 of each are ever needed.
        if (bucket.size() > 400) {
            std::partial_sort(bucket.begin(), bucket.begin() + 50, bucket.end(), [](const Loadout &x, const Loadout &y) { return x.error < y.error; });
            bucket.resize(50);
        }
    };
    for (;;) {
        consider(combo);
        // next combination
        int i = int(k) - 1;
        while (i >= 0 && combo[size_t(i)] == int(candidates.size() - k) + i)
            --i;
        if (i < 0)
            break;
        ++combo[size_t(i)];
        for (size_t j = size_t(i) + 1; j < k; ++j)
            combo[j] = combo[j - 1] + 1;
    }
    const auto better = [](const Loadout &x, const Loadout &y) { return x.error < y.error; };
    std::sort(good.begin(), good.end(), better);
    std::sort(bad.begin(), bad.end(), better);
    // The loadout loaded now: the spools that are on the printer, when there are as many as slots.
    std::vector<int> now;
    for (size_t c = 0; c < candidates.size(); ++c)
        if (candidates[c].loaded_slot >= 0)
            now.push_back(int(c));
    const bool have_now = now.size() == k;
    Loadout loaded;
    if (have_now) {
        loaded            = judge(p, now);
        loaded.loaded_now = true;
    }
    for (Loadout &l : good) {
        if (out.size() >= options.keep) break;
        if (have_now && l.spools == now) continue;
        out.push_back(std::move(l));
    }
    for (Loadout &l : bad) {
        if (out.size() >= options.keep) break;
        out.push_back(std::move(l));
    }
    if (have_now)
        out.insert(out.begin(), std::move(loaded));
    for (Loadout &l : out)
        place(l, candidates, options.slots);
    // The numbers of the spools: the caller reads them from the candidates' own; part_spool holds each part's.
    for (Loadout &l : out)
        for (const int c : l.part_candidate)
            l.part_spool.push_back(c >= 0 ? std::to_string(candidates[size_t(c)].number) : std::string());
    // Candidate indexes in a loadout refer to the filtered list: translate them to the caller's list.
    std::vector<size_t> back;
    for (size_t i = 0; i < all.size(); ++i) {
        ColorDecomposeRgb rgb;
        if (!color_decompose_hex_to_rgb(all[i].color, rgb)) continue;
        if (options.pool == Pool::LoadedOnly && all[i].loaded_slot < 0) continue;
        back.push_back(i);
    }
    for (Loadout &l : out) {
        for (int &c : l.spools) c = int(back[size_t(c)]);
        for (int &c : l.part_candidate) if (c >= 0) c = int(back[size_t(c)]);
    }
    return out;
}

} // namespace SpoolPicker
} // namespace Slic3r
