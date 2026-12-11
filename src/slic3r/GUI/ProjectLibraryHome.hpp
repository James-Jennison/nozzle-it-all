#pragma once

#include <string>

#include <boost/property_tree/ptree_fwd.hpp>

// The Home page's project library: Orca's recent-projects list with search, a trash and each project's saved versions.
// What the page asks for arrives through GUI_App's script messages (the "library_*" commands); these functions do it
// and answer the page. The trash itself is ProjectLibrary (no wxWidgets). Main thread only.
namespace Slic3r { namespace GUI { namespace ProjectLibraryHome {

// Adds to one item of the recent list what the library shows and searches: "printer" (the printer preset the project
// was saved with) and "versions" (how many saved versions are kept). *path* is the item's file.
void add_fields(const std::wstring &path, boost::property_tree::wptree &item);

// Moves the project at *path* to the trash and takes it off the recent list; the page is told, with Undo. The open
// project is refused.
void move_to_trash(const std::string &path);
// Puts trash item *id* back and onto the recent list.
void restore(const std::string &id);
// Asks, then removes trash item *id* for good.
void delete_permanently(const std::string &id);
// Sends the page the items in the trash ("library_trash").
void send_trash();
// Shows the saved versions of the project at *path*.
void show_versions(const std::string &path);

}}} // namespace Slic3r::GUI::ProjectLibraryHome
