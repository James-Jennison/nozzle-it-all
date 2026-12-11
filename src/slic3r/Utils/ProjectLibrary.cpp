#include "ProjectLibrary.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <exception>
#include <random>
#include <regex>
#include <string>
#include <vector>

#include <boost/algorithm/string/case_conv.hpp>
#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <stdio.h> // renamex_np, RENAME_EXCL
#else
#include <fcntl.h> // AT_FDCWD
#include <sys/syscall.h>
#include <unistd.h>
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1 << 0) // linux/fs.h
#endif
#endif

#include "miniz.h"
#include "libslic3r/miniz_extension.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace ProjectLibrary {

namespace {
const char *const kRecord = "item.json";

std::string hex8()
{
    std::random_device rd;
    char               hex[9];
    std::snprintf(hex, sizeof(hex), "%08x", unsigned(rd()));
    return hex;
}

std::string new_id(long long now_ms) { return std::to_string(now_ms < 0 ? 0 : now_ms) + "-" + hex8(); }

// True only when nothing at all is at *p* (not a file, folder or link); a path that cannot be checked is not free.
// The error code is not used for this: Boost sets it for "not found" too.
bool is_free(const fs::path &p)
{
    boost::system::error_code ec;
    return fs::symlink_status(p, ec).type() == fs::file_not_found;
}

// *state* is "moving" while the file is being taken in, then "in_trash".
bool write_record(const fs::path &dir, const TrashItem &item, const char *state)
{
    nlohmann::json j;
    j["id"]         = item.id;
    j["name"]       = item.name;
    j["original"]   = item.original;
    j["trashed_ms"] = item.trashed_ms;
    j["state"]      = state;
    const fs::path tmp = dir / (std::string(kRecord) + ".tmp");
    {
        boost::nowide::ofstream out(tmp.string(), std::ios::binary | std::ios::trunc);
        out << j.dump(1);
        out.close();
        if (!out)
            return false;
    }
    boost::system::error_code ec;
    fs::rename(tmp, dir / kRecord, ec);
    return !ec;
}

bool read_record(const fs::path &dir, TrashItem &item, std::string *state = nullptr)
{
    try {
        boost::nowide::ifstream in((dir / kRecord).string(), std::ios::binary);
        if (!in)
            return false;
        const nlohmann::json j = nlohmann::json::parse(in);
        item.id         = dir.filename().string();
        if (j.at("id").get<std::string>() != item.id)
            return false;
        item.name       = j.at("name").get<std::string>();
        item.original   = j.at("original").get<std::string>();
        item.trashed_ms = j.at("trashed_ms").get<long long>();
        if (state != nullptr)
            *state = j.value("state", std::string("in_trash"));
    } catch (const std::exception &) {
        return false;
    }
    // The file's name is joined to the item's folder: it must be a plain name. The record must be the folder's own,
    // and the original an absolute path, as trash_move() writes it.
    const fs::path name(item.name);
    if (item.name.empty() || name.filename() != name || item.name == "." || item.name == ".." || item.original.empty() ||
        !fs::path(item.original).is_absolute())
        return false;
    item.file = (dir / item.name).string();
    return true;
}

bool same_bytes(const fs::path &a, const fs::path &b)
{
    boost::system::error_code ea, eb;
    if (fs::file_size(a, ea) != fs::file_size(b, eb) || ea || eb)
        return false; // sizes first: a listing never reads two files of different sizes
    boost::nowide::ifstream fa(a.string(), std::ios::binary), fb(b.string(), std::ios::binary);
    if (!fa || !fb)
        return false;
    std::vector<char> ba(1 << 16), bb(1 << 16);
    for (;;) {
        fa.read(ba.data(), std::streamsize(ba.size()));
        fb.read(bb.data(), std::streamsize(bb.size()));
        const std::streamsize na = fa.gcount(), nb = fb.gcount();
        if (na != nb || !std::equal(ba.begin(), ba.begin() + na, bb.begin()))
            return false;
        if (na == 0)
            return fa.eof() && fb.eof();
    }
}

// Renames *from* to *to* only if nothing is at *to*, in one step (Error::NameTaken otherwise). Where the system has no
// such rename (an old Linux kernel, a filesystem that refuses it), nothing is done and Error::NotMoved is reported:
// a file is never written over to complete a move.
bool rename_no_replace(const fs::path &from, const fs::path &to, Problem &problem)
{
#ifdef _WIN32
    // Without MOVEFILE_REPLACE_EXISTING, MoveFileEx fails when the name is taken.
    if (::MoveFileExW(from.wstring().c_str(), to.wstring().c_str(), MOVEFILE_WRITE_THROUGH))
        return true;
    const DWORD err = ::GetLastError();
    problem = (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) ? Problem{Error::NameTaken, {}} : Problem{Error::NotMoved, std::to_string(err)};
    return false;
#elif defined(__APPLE__)
    if (::renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0)
        return true;
#else
    if (::syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0)
        return true;
#endif
#ifndef _WIN32
    const int err = errno;
    problem = err == EEXIST ? Problem{Error::NameTaken, {}} : Problem{Error::NotMoved, std::strerror(err)};
    return false;
#endif
}

// The last step of place_file(): *to* holds the file, *from* is removed. If that fails and *from* is still there,
// *to* is taken away again (the person keeps the file where it was); if *from* is gone all the same, *to* stays, so
// the only copy is never removed.
bool remove_original(const fs::path &from, const fs::path &to, Problem &problem)
{
    boost::system::error_code ec, ignored;
    fs::remove(from, ec);
    if (!ec)
        return true;
    if (is_free(from))
        return true; // gone despite the error: *to* is now the file
    problem = {Error::OriginalNotRemoved, ec.message()};
    fs::remove(to, ignored);
    return false;
}

// Puts the file at *from* at *to*, never writing over anything at *to* (Error::NameTaken then), and removes *from* only
// once *to* holds the same bytes. On failure *from* is unchanged and nothing of this call is left at *to*.
bool place_file(const fs::path &from, const fs::path &to, Problem &problem)
{
    boost::system::error_code ec, ignored;
    // A hard link: one step, and it fails when the name is taken.
    fs::create_hard_link(from, to, ec);
    if (!ec)
        return remove_original(from, to, problem);
    if (ec == boost::system::errc::file_exists) {
        problem = {Error::NameTaken, {}};
        return false;
    }
    // Another filesystem, or one without links: a copy under a temporary name beside *to*, compared with the original.
    const fs::path tmp = to.parent_path() / ("." + to.filename().string() + ".nia-part-" + hex8());
    fs::copy_file(from, tmp, fs::copy_options::none, ec); // none: fails if the temporary name exists
    if (ec) {
        problem = {Error::NotMoved, ec.message()};
        fs::remove(tmp, ignored);
        return false;
    }
    if (!same_bytes(from, tmp)) {
        problem = {Error::CopyDiffers, {}};
        fs::remove(tmp, ignored);
        return false;
    }
    fs::create_hard_link(tmp, to, ec);
    if (ec == boost::system::errc::file_exists) {
        problem = {Error::NameTaken, {}};
        fs::remove(tmp, ignored);
        return false;
    }
    if (ec) {
        // No links on this filesystem (FAT, some network shares): a rename that fails when the name is taken.
        if (!rename_no_replace(tmp, to, problem)) {
            fs::remove(tmp, ignored);
            return false;
        }
    } else
        fs::remove(tmp, ignored);
    return remove_original(from, to, problem);
}
} // namespace

bool same_path(const std::string &a, const std::string &b)
{
    if (a.empty() || b.empty())
        return false;
    std::string pa = fs::path(a).lexically_normal().generic_string(), pb = fs::path(b).lexically_normal().generic_string();
#if defined(_WIN32) || defined(__APPLE__)
    // Windows and macOS (APFS and HFS+ as set up by default) ignore case in file names. On a case-sensitive macOS
    // volume two names differing only in case then count as one: the open project is refused for both.
    boost::algorithm::to_lower(pa);
    boost::algorithm::to_lower(pb);
#endif
    if (pa == pb)
        return true;
    // Two spellings of one existing file (a link in the path, another mount of it) are the same file too.
    boost::system::error_code ec;
    return fs::equivalent(fs::path(a), fs::path(b), ec) && !ec;
}

bool same_document(const std::string &shown, const std::string &home)
{
    const auto document = [](const std::string &url) {
        std::string doc = url.substr(0, url.find_first_of("?#"));
        std::string out;
        for (size_t i = 0; i < doc.size(); ++i) {
            if (doc[i] == '%' && i + 2 < doc.size() && std::isxdigit((unsigned char) doc[i + 1]) && std::isxdigit((unsigned char) doc[i + 2])) {
                out += char(std::stoi(doc.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else
                out += doc[i];
        }
#if defined(_WIN32) || defined(__APPLE__)
        boost::algorithm::to_lower(out);
#endif
        return out;
    };
    return !shown.empty() && !home.empty() && document(shown) == document(home);
}

std::string trash_folder(const std::string &data_dir) { return (fs::path(data_dir) / "nia" / "trash").string(); }

bool valid_id(const std::string &id)
{
    static const std::regex re(R"(^[0-9]{1,19}-[0-9a-f]{8}$)");
    return std::regex_match(id, re);
}

TrashItem trash_move(const std::string &trash, const std::string &path, long long now_ms, Problem &problem)
{
    problem = {};
    boost::system::error_code ec;
    const fs::path            from(path);
    if (path.empty() || !fs::is_regular_file(from, ec)) {
        problem = {Error::NoFile, {}};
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
        problem = {Error::NoTrashFolder, ec ? ec.message() : std::string()};
        return {};
    }
    item.name       = from.filename().string();
    item.original   = fs::absolute(from).lexically_normal().string();
    item.trashed_ms = now_ms;
    item.file       = (dir / item.name).string();
    // The record says "moving" until the file is in: an item interrupted while its original is still in place is not
    // listed (trash_list()), so nothing is shown as trashed that was not taken.
    if (!write_record(dir, item, "moving")) {
        problem = {Error::RecordNotWritten, {}};
        fs::remove_all(dir, ec);
        return {};
    }
    if (!place_file(from, item.file, problem)) {
        fs::remove_all(dir, ec);
        BOOST_LOG_TRIVIAL(warning) << "project library: " << path << " not moved to the trash (" << int(problem.error) << "): " << problem.detail;
        return {};
    }
    if (!write_record(dir, item, "in_trash"))
        // Still listed: its original is gone (trash_list()).
        BOOST_LOG_TRIVIAL(warning) << "project library: " << item.id << " is in the trash, its record still says moving";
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
        TrashItem   item;
        std::string state;
        if (!read_record(it->path(), item, &state) || !fs::is_regular_file(item.file, e2))
            continue;
        if (state == "moving" && !is_free(item.original)) {
            // Interrupted before the original was removed: hidden while the original is still that same file, as it
            // was never taken from the person; listed when another file has taken its place.
            boost::system::error_code e3;
            if (fs::equivalent(item.original, item.file, e3) || same_bytes(item.original, item.file))
                continue;
        }
        out.push_back(item);
    }
    std::sort(out.begin(), out.end(), [](const TrashItem &a, const TrashItem &b) {
        return a.trashed_ms != b.trashed_ms ? a.trashed_ms > b.trashed_ms : a.id > b.id;
    });
    return out;
}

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

std::string trash_restore(const std::string &trash, const std::string &id, Problem &problem)
{
    problem = {};
    TrashItem                 item;
    const fs::path            dir = fs::path(trash) / id;
    boost::system::error_code ec;
    if (!valid_id(id) || !read_record(dir, item) || !fs::is_regular_file(item.file, ec)) {
        problem = {Error::NotInTrash, {}};
        return {};
    }
    std::string target;
    // A name can be taken between choosing it and placing the file: place_file() never writes over it, and the
    // next free name is chosen.
    for (int attempt = 0; attempt < 5; ++attempt) {
        target = restore_target(item.original);
        if (target.empty()) {
            problem = {Error::NoFreeName, {}};
            return {};
        }
        const fs::path parent = fs::path(target).parent_path();
        if (!fs::is_directory(parent, ec)) {
            fs::create_directories(parent, ec);
            if (ec || !fs::is_directory(parent)) {
                problem = {Error::NotMoved, ec ? ec.message() : std::string()};
                return {};
            }
        }
        if (place_file(item.file, target, problem))
            break;
        if (problem.error != Error::NameTaken) {
            BOOST_LOG_TRIVIAL(warning) << "project library: " << id << " not restored (" << int(problem.error) << "): " << problem.detail;
            return {};
        }
        target.clear();
    }
    if (target.empty())
        return {};
    problem = {};
    // The record goes first: if the folder then cannot be removed, the item is no longer listed, so it is never
    // restored a second time.
    fs::remove(dir / kRecord, ec);
    if (ec)
        BOOST_LOG_TRIVIAL(warning) << "project library: restored " << id << " but its record stays: " << ec.message();
    fs::remove_all(dir, ec);
    if (ec)
        BOOST_LOG_TRIVIAL(warning) << "project library: restored " << id << " but its trash folder stays: " << ec.message();
    BOOST_LOG_TRIVIAL(info) << "project library: " << id << " restored to " << target;
    return target;
}

bool trash_delete(const std::string &trash, const std::string &id, Problem &problem)
{
    problem = {};
    const fs::path            dir = fs::path(trash) / id;
    boost::system::error_code ec;
    if (!valid_id(id) || !fs::is_directory(dir, ec)) {
        problem = {Error::NotInTrash, {}};
        return false;
    }
    fs::remove_all(dir, ec);
    if (ec) {
        problem = {Error::NotDeleted, ec.message()};
        BOOST_LOG_TRIVIAL(warning) << "project library: " << id << " not deleted: " << problem.detail;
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
