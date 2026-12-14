#pragma once

#include <cstddef>
#include <string>
#include <vector>

// Saved versions of a project: a copy of the project file kept each time it is saved, each time a plate of it is sent
// to a printer, and when a person saves one by name. Kept apart from the project, under the app's data folder, one
// folder per project; a print job names the version it was sent from, so its outcome is found from the version.
// No wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace ProjectVersions {

struct Version
{
    std::string id;
    std::string kind;    // "saved", "sent" or "named"
    std::string label;   // what it is: the name given, or what the app did ("Sent to …")
    long long   created_ms = 0;
    std::string file;    // the copy's file name, in the project's folder of versions
    std::string sha256;  // of the copy
    std::string project; // the project's path when the copy was made; empty for one never saved
};

// The folder of versions of one project: *data_dir*/nia/versions/<key>, the key made from the project's path, or for
// a project never saved, from its name.
std::string folder(const std::string &data_dir, const std::string &project_path, const std::string &project_name);

// The versions recorded in *folder*, oldest first; none if there is no record or it cannot be read.
std::vector<Version> load(const std::string &folder);

// How many copies made by saving are kept per project; the oldest beyond this are removed when a new one is kept.
constexpr size_t kKeepSaved = 30;

// Keeps *copy* (a project file already written) as a new version in *folder*: the file is moved in, its digest taken,
// and the record written. A record that cannot be read is moved aside ("index.json.unreadable-<ms>") first. Returns
// the version, or one with an empty id when it could not be kept.
Version keep(const std::string &folder, const std::string &copy, const std::string &kind, const std::string &label, const std::string &project,
             long long now_ms);

// The version *id* of any project, searched in every folder under *data_dir*/nia/versions; its folder in *found_folder*.
// One with an empty id when there is none, or when its copy is no longer kept.
Version find(const std::string &data_dir, const std::string &id, std::string &found_folder);

// A path in *folder* for a copy to be written before keep() takes it.
std::string new_copy_path(const std::string &folder);

}} // namespace Slic3r::ProjectVersions
