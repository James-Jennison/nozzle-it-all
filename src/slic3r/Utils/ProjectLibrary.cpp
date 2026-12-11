#include "ProjectLibrary.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <random>
#include <regex>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include "miniz.h"
#include "libslic3r/miniz_extension.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace ProjectLibrary {

namespace {
const char *const kRecord = "item.json";

std::string new_id(long long now_ms)
{
    std::random_device rd;
    char               hex[9];
    std::snprintf(hex, sizeof(hex), "%08x", unsigned(rd()));
    return std::to_string(now_ms < 0 ? 0 : now_ms) + "-" + hex;
}

bool write_record(const fs::path &dir, const TrashItem &item, std::string &error)
{
    nlohmann::json j;
    j["id"]         = item.id;
    j["name"]       = item.name;
    j["original"]   = item.original;
    j["trashed_ms"] = item.trashed_ms;
    const fs::path tmp = dir / (std::string(kRecord) + ".tmp");
    {
        boost::nowide::ofstream out(tmp.string(), std::ios::binary | std::ios::trunc);
        out << j.dump(1);
        out.close();
        if (!out) {
            error = "the trash record could not be written";
            return false;
        }
    }
    boost::system::error_code ec;
    fs::rename(tmp, dir / kRecord, ec);
    if (ec) {
        error = "the trash record could not be written: " + ec.message();
        return false;
    }
    return true;
}

bool read_record(const fs::path &dir, TrashItem &item)
{
    try {
        boost::nowide::ifstream in((dir / kRecord).string(), std::ios::binary);
        if (!in)
            return false;
        const nlohmann::json j = nlohmann::json::parse(in);
        item.id         = dir.filename().string();
        item.name       = j.at("name").get<std::string>();
        item.original   = j.at("original").get<std::string>();
        item.trashed_ms = j.at("trashed_ms").get<long long>();
    } catch (const std::exception &) {
        return false;
    }
    // The file's name is joined to the item's folder: it must be a plain name.
    const fs::path name(item.name);
    if (item.name.empty() || name.filename() != name || item.name == "." || item.name == ".." || item.original.empty())
        return false;
    item.file = (dir / item.name).string();
    return true;
}

// Moves *from* to *to* (which must not exist): a rename, or across filesystems a copy that is checked, then the original
// removed. On failure nothing is left at *to* and *from* is unchanged.
bool move_file(const fs::path &from, const fs::path &to, std::string &error)
{
    boost::system::error_code ec;
    fs::rename(from, to, ec);
    if (!ec)
        return true;
    const std::string rename_error = ec.message();
    const fs::path    part         = to.string() + ".part";
    fs::remove(part, ec);
    fs::copy_file(from, part, ec);
    boost::system::error_code size_ec;
    if (ec || fs::file_size(part, size_ec) != fs::file_size(from, size_ec) || size_ec) {
        error = "the file could not be moved (" + rename_error + ") or copied" + (ec ? " (" + ec.message() + ")" : std::string());
        fs::remove(part, size_ec);
        return false;
    }
    fs::rename(part, to, ec);
    if (ec) {
        error = "the copy could not be put in place: " + ec.message();
        fs::remove(part, ec);
        return false;
    }
    fs::remove(from, ec);
    if (ec) {
        error = "the file was copied but could not be removed from where it was: " + ec.message();
        fs::remove(to, ec);
        return false;
    }
    return true;
}
} // namespace

std::string trash_folder(const std::string &data_dir) { return (fs::path(data_dir) / "nia" / "trash").string(); }

bool valid_id(const std::string &id)
{
    static const std::regex re(R"(^[0-9]{1,19}-[0-9a-f]{8}$)");
    return std::regex_match(id, re);
}

TrashItem trash_move(const std::string &trash, const std::string &path, long long now_ms, std::string &error)
{
    error.clear();
    boost::system::error_code ec;
    const fs::path            from(path);
    if (path.empty() || !fs::is_regular_file(from, ec)) {
        error = "there is no file at that path";
        return {};
    }
    fs::create_directories(trash, ec);
    TrashItem item;
    fs::path  dir;
    for (int attempt = 0; attempt < 10 && item.id.empty(); ++attempt) {
        const std::string id = new_id(now_ms);
        dir                  = fs::path(trash) / id;
        if (fs::create_directory(dir, ec) && !ec)
            item.id = id;
    }
    if (item.id.empty()) {
        error = "no folder could be made in the trash" + (ec ? ": " + ec.message() : std::string());
        return {};
    }
    item.name       = from.filename().string();
    item.original   = fs::absolute(from).lexically_normal().string();
    item.trashed_ms = now_ms;
    item.file       = (dir / item.name).string();
    if (!write_record(dir, item, error) || !move_file(from, item.file, error)) {
        fs::remove_all(dir, ec);
        BOOST_LOG_TRIVIAL(warning) << "project library: " << path << " not moved to the trash: " << error;
        return {};
    }
    BOOST_LOG_TRIVIAL(info) << "project library: " << path << " moved to the trash as " << item.id;
    return item;
}

std::vector<TrashItem> trash_list(const std::string &trash)
{
    std::vector<TrashItem>    out;
    boost::system::error_code ec;
    if (!fs::is_directory(trash, ec))
        return out;
    for (fs::directory_iterator it(trash, ec), end; !ec && it != end; it.increment(ec)) {
        boost::system::error_code e2;
        if (!fs::is_directory(it->path(), e2) || !valid_id(it->path().filename().string()))
            continue;
        TrashItem item;
        if (read_record(it->path(), item) && fs::is_regular_file(item.file, e2))
            out.push_back(item);
    }
    std::sort(out.begin(), out.end(), [](const TrashItem &a, const TrashItem &b) {
        return a.trashed_ms != b.trashed_ms ? a.trashed_ms > b.trashed_ms : a.id > b.id;
    });
    return out;
}

namespace {
// True only when nothing at all is at *p* (not a file, folder or link); a path that cannot be checked is not free.
// The error code is not used for this: Boost sets it for "not found" too.
bool is_free(const fs::path &p)
{
    boost::system::error_code ec;
    return fs::symlink_status(p, ec).type() == fs::file_not_found;
}
} // namespace

std::string restore_target(const std::string &original)
{
    const fs::path p(original);
    if (is_free(p))
        return original;
    const std::string stem = p.stem().string();
    const std::string ext  = p.extension().string();
    for (int n = 1; n <= 100; ++n) {
        const fs::path candidate = p.parent_path() / (stem + (n == 1 ? " (restored)" : " (restored " + std::to_string(n) + ")") + ext);
        if (is_free(candidate))
            return candidate.string();
    }
    return {};
}

std::string trash_restore(const std::string &trash, const std::string &id, std::string &error)
{
    error.clear();
    TrashItem item;
    const fs::path dir = fs::path(trash) / id;
    boost::system::error_code ec;
    if (!valid_id(id) || !read_record(dir, item) || !fs::is_regular_file(item.file, ec)) {
        error = "that project is not in the trash";
        return {};
    }
    const std::string target = restore_target(item.original);
    if (target.empty()) {
        error = "no free file name was found beside " + item.original;
        return {};
    }
    fs::create_directories(fs::path(target).parent_path(), ec);
    if (!move_file(item.file, target, error)) {
        BOOST_LOG_TRIVIAL(warning) << "project library: " << id << " not restored: " << error;
        return {};
    }
    fs::remove_all(dir, ec);
    if (ec)
        BOOST_LOG_TRIVIAL(warning) << "project library: restored " << id << " but its trash folder stays: " << ec.message();
    BOOST_LOG_TRIVIAL(info) << "project library: " << id << " restored to " << target;
    return target;
}

bool trash_delete(const std::string &trash, const std::string &id, std::string &error)
{
    error.clear();
    const fs::path            dir = fs::path(trash) / id;
    boost::system::error_code ec;
    if (!valid_id(id) || !fs::is_directory(dir, ec)) {
        error = "that project is not in the trash";
        return false;
    }
    fs::remove_all(dir, ec);
    if (ec) {
        error = ec.message();
        BOOST_LOG_TRIVIAL(warning) << "project library: " << id << " not deleted: " << error;
        return false;
    }
    BOOST_LOG_TRIVIAL(info) << "project library: " << id << " deleted from the trash";
    return true;
}

std::string project_printer(const std::string &path)
{
    std::string    out;
    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    if (!open_zip_reader(&zip, path))
        return out;
    const int index = mz_zip_reader_locate_file(&zip, "Metadata/project_settings.config", nullptr, 0);
    mz_zip_archive_file_stat stat;
    if (index >= 0 && mz_zip_reader_file_stat(&zip, mz_uint(index), &stat) && stat.m_uncomp_size <= kMaxSettingsBytes) {
        size_t size = 0;
        if (void *data = mz_zip_reader_extract_to_heap(&zip, mz_uint(index), &size, 0)) {
            try {
                const nlohmann::json j = nlohmann::json::parse(static_cast<const char *>(data), static_cast<const char *>(data) + size);
                const auto           it = j.find("printer_settings_id");
                if (it != j.end() && it->is_string())
                    out = it->get<std::string>();
            } catch (const std::exception &) {}
            mz_free(data);
        }
    }
    close_zip_reader(&zip);
    return out;
}

}} // namespace Slic3r::ProjectLibrary
