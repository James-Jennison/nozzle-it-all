#include "U1MixCheck.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <sstream>
#include <string>
#include <utility>

#include "libslic3r/Config.hpp"
#include "libslic3r/FilamentMixer.hpp"

namespace Slic3r { namespace U1MixCheck {

namespace {
// The numbers of a comma-separated list; a part that is no number ends the list.
std::vector<double> numbers(const std::string &text)
{
    std::vector<double> out;
    std::stringstream   in(text);
    std::string         part;
    while (std::getline(in, part, ',')) {
        try {
            out.push_back(std::stod(part));
        } catch (const std::exception &) {
            break;
        }
    }
    return out;
}

std::string value_at(const ConfigOptionStrings *option, size_t i)
{
    return option != nullptr && i < option->values.size() ? option->values[i] : std::string();
}
} // namespace

std::vector<Mix> mixes_used(const ConfigBase &config, const std::vector<int> &used)
{
    const auto *is_mixed   = config.option<ConfigOptionBools>("filament_is_mixed");
    const auto *components = config.option<ConfigOptionStrings>("filament_mixed_components");
    const auto *ratios     = config.option<ConfigOptionStrings>("filament_mixed_sublayer_ratios");
    const auto *gradient   = config.option<ConfigOptionBools>("filament_mixed_gradient");
    const auto *range      = config.option<ConfigOptionStrings>("filament_mixed_gradient_range");
    const auto *curve      = config.option<ConfigOptionStrings>("filament_mixed_gradient_curve");
    std::vector<Mix> out;
    if (is_mixed == nullptr || components == nullptr)
        return out;
    std::vector<int> wanted = used;
    std::sort(wanted.begin(), wanted.end());
    wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
    for (const int number : wanted) {
        const size_t slot = size_t(number - 1);
        if (number < 1 || slot >= is_mixed->values.size() || !is_mixed->values[slot])
            continue;
        Mix mix;
        mix.filament = number;
        for (const double component : numbers(value_at(components, slot))) {
            const int id = int(component);
            // A component is a filament of the project that is not itself mixed.
            if (id >= 1 && size_t(id - 1) < is_mixed->values.size() && !is_mixed->values[size_t(id - 1)])
                mix.components.push_back(id);
        }
        if (mix.components.size() < 2)
            continue;
        mix.gradient = gradient != nullptr && slot < gradient->values.size() && gradient->values[slot] && mix.components.size() == 2;
        if (mix.gradient) {
            // The first component's share runs along the curve when there is one, else from one end of the range
            // to the other; the second has the rest.
            const GradientCurve drawn = parse_gradient_curve(value_at(curve, slot));
            double              least = 1.;
            if (!drawn.empty()) {
                for (int step = 0; step <= 100; ++step) {
                    const double first = sample_gradient_curve(drawn, step / 100.);
                    least              = std::min({least, first, 1. - first});
                }
            } else {
                const std::vector<double> ends = numbers(value_at(range, slot));
                const double from = ends.size() == 2 ? ends[0] : kGradientMinRatio, to = ends.size() == 2 ? ends[1] : kGradientMaxRatio;
                least = std::min({from, to, 1. - from, 1. - to});
            }
            mix.least_share = std::clamp(least, 0., 1.);
        } else {
            mix.shares = numbers(value_at(ratios, slot));
            if (mix.shares.size() != mix.components.size())
                // No shares given, or not one for each component: the engine gives each the same.
                mix.shares.assign(mix.components.size(), 1. / double(mix.components.size()));
            mix.least_share = std::clamp(*std::min_element(mix.shares.begin(), mix.shares.end()), 0., 1.);
        }
        out.push_back(std::move(mix));
    }
    return out;
}

std::vector<Finding> check(const std::vector<Mix> &mixes, const std::vector<int> &filament_to_toolhead, bool sublayers, double layer_height,
                           const std::vector<double> &thinnest_layer)
{
    const auto toolhead_of = [&](int filament) {
        return filament >= 1 && size_t(filament - 1) < filament_to_toolhead.size() ? filament_to_toolhead[size_t(filament - 1)] : -1;
    };
    std::vector<Finding> out;
    for (const Mix &mix : mixes) {
        for (size_t a = 0; a < mix.components.size(); ++a)
            for (size_t b = a + 1; b < mix.components.size(); ++b)
                if (const int toolhead = toolhead_of(mix.components[a]); toolhead >= 0 && toolhead == toolhead_of(mix.components[b])) {
                    Finding finding;
                    finding.kind       = Finding::Kind::SameToolhead;
                    finding.filament   = mix.filament;
                    finding.components = {mix.components[a], mix.components[b]};
                    finding.toolhead   = toolhead;
                    out.push_back(std::move(finding));
                }
        // Only a gradient's lines are its shares of each layer. Any other mix carries a share too thin for one layer
        // over to a later one (ToolOrdering::resolve_mixed_filaments), so none of its lines is under the thinnest layer.
        if (!sublayers || !mix.gradient || layer_height <= 0. || mix.least_share <= 0.)
            continue;
        // The thinnest line any toolhead of this mix may be asked for, against the thinnest layer the profile
        // allows for the toolheads the mix prints from (the largest of them: any of the components may get it).
        double allowed = 0.;
        for (const int component : mix.components)
            if (const int toolhead = toolhead_of(component); toolhead >= 0 && size_t(toolhead) < thinnest_layer.size())
                allowed = std::max(allowed, thinnest_layer[size_t(toolhead)]);
        const double line = mix.least_share * layer_height;
        if (allowed > 0. && line < allowed - 1e-9) {
            Finding finding;
            finding.kind             = Finding::Kind::ThinSublayer;
            finding.filament         = mix.filament;
            finding.sublayer         = line;
            finding.thinnest_allowed = allowed;
            finding.least_share      = mix.least_share;
            out.push_back(std::move(finding));
        }
    }
    return out;
}

StripeRisk stripe_risk(const Mix &mix, double layer_height)
{
    StripeRisk risk;
    if (mix.gradient || mix.components.size() < 2)
        return risk;
    const bool many = mix.components.size() >= 3;
    const bool thin = mix.least_share > 0. && mix.least_share < 0.2 - 1e-9;
    if (!many && !thin)
        return risk;
    risk.likely = true;
    if (mix.least_share > 0. && layer_height > 0.)
        risk.period = layer_height / mix.least_share;
    return risk;
}

}} // namespace Slic3r::U1MixCheck
