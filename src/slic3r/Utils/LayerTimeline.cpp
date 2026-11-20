#include "LayerTimeline.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <sstream>

namespace Slic3r {

namespace {
const double k_height_tolerance = 1e-4; // mm; layer heights are rounded finer than this
}

std::vector<TimelineSpan> varied_height_spans(const std::vector<TimelineLayer>& layers, double layer_height, double first_layer_height)
{
    std::vector<TimelineSpan> spans;
    bool                      open = false;
    for (size_t i = 0; i < layers.size(); ++i) {
        const TimelineLayer& layer   = layers[i];
        const double         nominal = (i == 0 && std::abs(layer.height - first_layer_height) <= k_height_tolerance) ? first_layer_height : layer_height;
        const bool           varied  = std::abs(layer.height - nominal) > k_height_tolerance;
        if (!varied) {
            open = false;
            continue;
        }
        const double bottom = layer.print_z - layer.height;
        if (open && std::abs(spans.back().z_high - bottom) <= k_height_tolerance)
            spans.back().z_high = layer.print_z;
        else
            spans.push_back({bottom, layer.print_z});
        open = true;
    }
    return spans;
}

std::vector<std::string> gcode_commands(const std::string& gcode)
{
    std::vector<std::string> commands;
    std::istringstream       lines(gcode);
    std::string              line;
    while (std::getline(lines, line)) {
        const size_t comment = line.find(';');
        if (comment != std::string::npos)
            line.erase(comment);
        size_t begin = 0;
        while (begin < line.size() && std::isspace(static_cast<unsigned char>(line[begin])))
            ++begin;
        if (begin == line.size() || line[begin] == '{')
            continue;
        size_t end = begin;
        while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end])) && line[end] != '{')
            ++end;
        std::string word = line.substr(begin, end - begin);
        // A line number in front of the command (N12 G1 ...) is not the command.
        std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        if (word.empty())
            continue;
        if (std::find(commands.begin(), commands.end(), word) == commands.end())
            commands.push_back(std::move(word));
    }
    return commands;
}

bool is_plain_code(const std::string& command)
{
    if (command.size() < 2 || (command[0] != 'G' && command[0] != 'M' && command[0] != 'T'))
        return false;
    for (size_t i = 1; i < command.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(command[i])) && command[i] != '.')
            return false;
    return true;
}

LayerEventVerdict judge_layer_event(const std::string& gcode, const std::optional<std::set<std::string>>& known_commands)
{
    LayerEventVerdict verdict;
    verdict.commands      = gcode_commands(gcode);
    verdict.printer_asked = known_commands.has_value();
    if (verdict.commands.empty()) {
        verdict.nothing_written = true;
        verdict.support         = LayerEventSupport::Unsupported;
        return verdict;
    }
    if (!known_commands)
        return verdict;

    bool extended_missing = false;
    for (const std::string& command : verdict.commands)
        if (known_commands->count(command) == 0) {
            verdict.not_listed.push_back(command);
            if (!is_plain_code(command)) {
                verdict.not_listed_extended.push_back(command);
                extended_missing = true;
            }
        }
    if (verdict.not_listed.empty())
        verdict.support = LayerEventSupport::Supported;
    else if (extended_missing)
        verdict.support = LayerEventSupport::Unsupported;
    return verdict;
}

} // namespace Slic3r
