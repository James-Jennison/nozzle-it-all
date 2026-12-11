#pragma once

#include <string>
#include <vector>

// The project library on the Home page: Orca's list of recent projects, with search, a trash and each project's saved
// versions (ProjectVersions). This file holds the parts without wxWidgets: the trash and what is read from a project
// for the list. A project moved to the trash is moved, never deleted: it goes into a folder of its own under the app's
// data folder with a record of where it came from, and goes back there when restored. Only "Delete permanently"
// removes it. No wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace ProjectLibrary {

struct TrashItem
{
    std::string id;         // the item's folder name in the trash: "<ms>-<8 hex digits>"
    std::string name;       // the file's name
    std::string original;   // the path it was moved from, where Restore puts it back
    long long   trashed_ms = 0;
    std::string file;       // the file's path in the trash
};

// *data_dir*/nia/trash
std::string trash_folder(const std::string &data_dir);

// True for an id trash_move() makes; anything else (a path, "..") is refused before it reaches the filesystem.
bool valid_id(const std::string &id);

// Moves the file at *path* into *trash*. Returns the item; on failure an item with an empty id, *error* saying why, and
// the file left where it was.
TrashItem trash_move(const std::string &trash, const std::string &path, long long now_ms, std::string &error);

// The items in *trash*, newest first. An item whose record cannot be read or whose file is missing is left out.
std::vector<TrashItem> trash_list(const std::string &trash);

// The path an item is restored to: its original path, or, when a file is there now, "<stem> (restored)<ext>",
// "<stem> (restored 2)<ext>", ... beside it. Empty when no free name is found.
std::string restore_target(const std::string &original);

// Puts item *id* back (restore_target()) and removes it from the trash. Returns the path it was restored to; empty
// with *error* on failure, the item then still in the trash.
std::string trash_restore(const std::string &trash, const std::string &id, std::string &error);

// Removes item *id* and its file for good. False with *error* on failure.
bool trash_delete(const std::string &trash, const std::string &id, std::string &error);

// The printer preset a 3MF project was saved with ("printer_settings_id" in Metadata/project_settings.config); empty
// when the file is not such a project or it cannot be read. Reads at most kMaxSettingsBytes of that entry.
std::string project_printer(const std::string &path);
constexpr size_t kMaxSettingsBytes = 8 * 1024 * 1024;

}} // namespace Slic3r::ProjectLibrary
