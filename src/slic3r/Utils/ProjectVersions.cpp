#include "ProjectVersions.hpp"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <nlohmann/json.hpp>

#include "slic3r/Utils/NozzleSession.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace ProjectVersions {

namespace {
// FNV-1a: stable across runs and builds, so a project keeps its folder.
std::string key_of(const std::string &text)
{
    std::uint64_t h = 1469598103934665603ULL;
    for (const unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char out[17];
    std::snprintf(out, sizeof(out), "%016llx", static_cast<unsigned long long>(h));
    return out;
}

bool write_index(const std::string &folder, const std::vector<Version> &all)
{
    nlohmann::json j;
    j["version"]  = 1;
    j["versions"] = nlohmann::json::array();
    for (const Version &v : all)
        j["versions"].push_back({{"id", v.id}, {"kind", v.kind}, {"label", v.label}, {"created_ms", v.created_ms}, {"file", v.file},
                                 {"sha256", v.sha256}, {"project", v.project}});
    try {
        const fs::path target = fs::path(folder) / "index.json";
        const fs::path next   = target.string() + ".new";
        {
            boost::nowide::ofstream out(next.string(), std::ios::binary | std::ios::trunc);
            out << j.dump(1);
            out.flush();
            if (!out)
                return false;
        }
        boost::system::error_code ec;
        fs::rename(next, target, ec);
        return !ec;
    } catch (const std::exception &) {
        return false;
    }
}
} // namespace

std::string folder(const std::string &data_dir, const std::string &project_path, const std::string &project_name)
{
    const std::string key = project_path.empty() ? "unsaved-" + key_of(project_name) : key_of(project_path);
    return (fs::path(data_dir) / "nia" / "versions" / key).string();
}

std::vector<Version> load(const std::string &folder)
{
    std::vector<Version> out;
    try {
        boost::nowide::ifstream in((fs::path(folder) / "index.json").string(), std::ios::binary);
        if (!in)
            return out;
        const nlohmann::json j = nlohmann::json::parse(in);
        for (const auto &v : j.at("versions")) {
            Version one;
            one.id         = v.value("id", std::string());
            one.kind       = v.value("kind", std::string());
            one.label      = v.value("label", std::string());
            one.created_ms = v.value("created_ms", 0LL);
            one.file       = v.value("file", std::string());
            one.sha256     = v.value("sha256", std::string());
            one.project    = v.value("project", std::string());
            if (!one.id.empty() && !one.file.empty())
                out.push_back(std::move(one));
        }
    } catch (const std::exception &) {
        out.clear();
    }
    return out;
}

std::string new_copy_path(const std::string &folder)
{
    boost::system::error_code ec;
    fs::create_directories(folder, ec);
    return (fs::path(folder) / ("incoming-" + boost::uuids::to_string(boost::uuids::random_generator()()) + ".3mf")).string();
}

Version keep(const std::string &folder, const std::string &copy, const std::string &kind, const std::string &label, const std::string &project,
             long long now_ms)
{
    Version v;
    boost::system::error_code ec;
    if (!fs::exists(copy, ec) || fs::file_size(copy, ec) == 0 || ec)
        return v;
    fs::create_directories(folder, ec);
    const std::string id   = boost::uuids::to_string(boost::uuids::random_generator()());
    const fs::path    dest = fs::path(folder) / (id + ".3mf");
    fs::rename(copy, dest, ec);
    if (ec) {
        ec.clear();
        fs::copy_file(copy, dest, fs::copy_options::overwrite_existing, ec);
        if (ec)
            return v;
    }
    v.id         = id;
    v.kind       = kind;
    v.label      = label;
    v.created_ms = now_ms;
    v.file       = dest.filename().string();
    v.sha256     = NozzleSession::sha256_file_hex(dest.string());
    v.project    = project;
    std::vector<Version> all = load(folder);
    all.push_back(v);
    if (!write_index(folder, all)) {
        fs::remove(dest, ec);
        return Version();
    }
    return v;
}

}} // namespace Slic3r::ProjectVersions
