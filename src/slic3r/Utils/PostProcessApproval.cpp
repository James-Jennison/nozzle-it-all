#include "PostProcessApproval.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <openssl/evp.h>

namespace Slic3r { namespace PostProcessApproval {

namespace {
std::mutex            g_mutex;
std::set<std::string> g_allowed;
} // namespace

std::string digest(const std::vector<std::string> &scripts)
{
    std::string text;
    for (const std::string &s : scripts)
        text += s + "\n";
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int  length = 0;
    EVP_MD_CTX   *ctx    = EVP_MD_CTX_new();
    const bool    ok     = ctx != nullptr && EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 && EVP_DigestUpdate(ctx, text.data(), text.size()) == 1 &&
                    EVP_DigestFinal_ex(ctx, out, &length) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok)
        return {};
    std::string hex;
    char        two[3];
    for (unsigned int i = 0; i < length; ++i) {
        std::snprintf(two, sizeof(two), "%02x", out[i]);
        hex += two;
    }
    return hex;
}

void load(const std::string &stored)
{
    std::set<std::string> allowed;
    std::stringstream     in(stored);
    std::string           one;
    while (std::getline(in, one, ';'))
        if (one.size() == 64 && std::all_of(one.begin(), one.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
            allowed.insert(one);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_allowed = std::move(allowed);
}

bool is_allowed(const std::string &d)
{
    if (d.empty())
        return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_allowed.count(d) > 0;
}

std::string allow(const std::string &d)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!d.empty())
        g_allowed.insert(d);
    std::string text;
    for (const std::string &one : g_allowed)
        text += (text.empty() ? "" : ";") + one;
    return text;
}

std::vector<std::string> scripts_that_run(const std::vector<std::string> &post_process)
{
    // As the runner takes them: each entry split into lines, each line trimmed, empty lines passed over.
    std::vector<std::string> out;
    for (const std::string &entry : post_process) {
        std::string line;
        const auto  flush = [&] {
            const auto first = std::find_if(line.begin(), line.end(), [](unsigned char c) { return std::isspace(c) == 0; });
            const auto last  = std::find_if(line.rbegin(), line.rend(), [](unsigned char c) { return std::isspace(c) == 0; }).base();
            if (first < last)
                out.emplace_back(first, last);
            line.clear();
        };
        for (const char c : entry) {
            if (c == '\r' || c == '\n')
                flush();
            else
                line += c;
        }
        flush();
    }
    return out;
}

}} // namespace Slic3r::PostProcessApproval
