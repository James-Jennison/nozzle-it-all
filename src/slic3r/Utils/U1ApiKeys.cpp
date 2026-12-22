#include "U1ApiKeys.hpp"

#include <mutex>
#include <vector>

#include "U1JobJournal.hpp"

namespace Slic3r {
namespace U1ApiKeys {

namespace {
std::mutex                                               s_mutex;
std::vector<std::pair<std::string, std::string>>         s_keys; // (printer address as typed, key)
}

void set_all(std::vector<std::pair<std::string, std::string>> keys)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_keys = std::move(keys);
}

std::string for_url(const std::string &url)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    for (const auto &entry : s_keys)
        if (!entry.second.empty() && U1Jobs::same_printer(entry.first, url))
            return entry.second;
    return {};
}

} // namespace U1ApiKeys
} // namespace Slic3r
