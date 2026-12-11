#include "NIATextSize.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Slic3r { namespace NIATextSize {

namespace {
int g_percent = 100;
}

const std::vector<int> &choices()
{
    static const std::vector<int> values{100, 125, 150, 175, 200};
    return values;
}

int parse(const std::string &value)
{
    if (value.empty() || value.size() > 3 || !std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return 100;
    const int percent = std::stoi(value);
    const auto &all   = choices();
    return std::find(all.begin(), all.end(), percent) != all.end() ? percent : 100;
}

void set_percent(int percent)
{
    const auto &all = choices();
    g_percent       = std::find(all.begin(), all.end(), percent) != all.end() ? percent : 100;
}

float scale() { return float(g_percent) / 100.f; }

int scaled_points(int points) { return std::max(1, int(std::lround(double(points) * double(g_percent) / 100.))); }

}} // namespace Slic3r::NIATextSize
