#pragma once

#include <string>
#include <vector>

// The project library on the Home page: Orca's list of recent projects, with search, a trash and each project's saved
// versions (ProjectVersions). This file holds the parts without wxWidgets: the trash and what is read from a project
// for the list. A project moved to the trash is moved, never deleted: it goes into a folder of its own under the app's
// data folder with a record of where it came from, and goes back there when restored. Only "Delete permanently"
// removes it. No wxWidgets dependency, so it is unit-tested directly.
//
// A file is never written over: it is placed by a hard link, which fails when the name is taken, or, where that cannot
// be done (another filesystem), by a copy made under a temporary name, compared byte for byte with the original, then
// linked to the name. On a filesystem without links the name is checked and the copy renamed onto it, which leaves a
// moment in which a file made at that name would be written over. The original is removed only after the copy is in
// place, and the copy is taken away again only while the original is still there.
namespace Slic3r { namespace ProjectLibrary {

struct TrashItem
{
    std::string id;         // the item's folder name in the trash: "<ms>-<8 hex digits>"
    std::string name;       // the file's name
    std::string original;   // the path it was moved from, where Restore puts it back
    long long   trashed_ms = 0;
    std::string file;       // the file's path in the trash
};

// What went wrong; the app words each kind for the person. *detail* is the system's own text, when there is one.
enum class Error { None, NoFile, NoTrashFolder, RecordNotWritten, NameTaken, NotMoved, CopyDiffers, OriginalNotRemoved, NotInTrash, NoFreeName, NotDeleted };
struct Problem
{
    Error       error = Error::None;
    std::string detail;
    explicit operator bool() const { return error != Error::None; }
};

// *data_dir*/nia/trash
std::string trash_folder(const std::string &data_dir);

// True for an id trash_move() makes; anything else (a path, "..") is refused before it reaches the filesystem.
bool valid_id(const std::string &id);

// Moves the file at *path* into *trash*. Returns the item; on failure an item with an empty id, *problem* set, and the
// file left where it was.
TrashItem trash_move(const std::string &trash, const std::string &path, long long now_ms, Problem &problem);

// The items in *trash*, newest first. Left out: an item whose record cannot be read or whose file is missing, and one
// whose move did not finish while the original is still in its place (the file was never taken from the person).
std::vector<TrashItem> trash_list(const std::string &trash);

// Left out of trash_list() as well: an item whose move did not finish while the original is still the same file
// (a hard link to it, or the same bytes); if the original was replaced by another file, the item is listed, so the
// earlier file is never hidden.
//
// The path an item is restored to: its original path, or, when something is there now, "<stem> (restored)<ext>",
// "<stem> (restored 2)<ext>", ... beside it. Empty when no free name is found.
std::string restore_target(const std::string &original);

// Puts item *id* back (restore_target(); a name taken meanwhile moves on to the next) and removes it from the trash.
// Returns the path it was restored to; empty with *problem* set on failure, the item then still in the trash.
std::string trash_restore(const std::string &trash, const std::string &id, Problem &problem);

// Removes item *id* and its file for good. False with *problem* set on failure.
bool trash_delete(const std::string &trash, const std::string &id, Problem &problem);

// True when *a* and *b* name the same file: compared whole, separators made one, and on Windows and macOS without case;
// or, when both exist, when the filesystem says they are one file (a link in the path, another mount of it).
bool same_path(const std::string &a, const std::string &b);

// True when the page *shown* (a URL) is the document *home* (a URL): both without query and fragment and with their
// %-escapes decoded, compared whole; on Windows and macOS without case. The Home page's library commands are taken only then.
bool same_document(const std::string &shown, const std::string &home);

// The printer preset a 3MF project was saved with ("printer_settings_id" in Metadata/project_settings.config); empty
// when the file is not such a project, it cannot be read, or that entry is larger than kMaxSettingsBytes.
std::string project_printer(const std::string &path);
constexpr size_t kMaxSettingsBytes = 2 * 1024 * 1024;

}} // namespace Slic3r::ProjectLibrary
