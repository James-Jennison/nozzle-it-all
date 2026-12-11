#include "ProjectLibraryHome.hpp"

#include <ctime>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/property_tree/ptree.hpp>
#include <nlohmann/json.hpp>
#include <wx/datetime.h>
#include <wx/string.h>

#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/ProjectHistoryDialog.hpp"
#include "slic3r/GUI/WebViewDialog.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/ProjectLibrary.hpp"
#include "slic3r/Utils/ProjectVersions.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI { namespace ProjectLibraryHome {

namespace {
std::string trash() { return ProjectLibrary::trash_folder(data_dir()); }

long long now_ms() { return (long long) std::time(nullptr) * 1000; }

void post(const nlohmann::json &message)
{
    if (WebViewPanel *home = WebViewPanel::if_built())
        home->RunScript(wxString::Format("window.postMessage(%s)", from_u8(message.dump())));
}

// A line above the list; *undo_id* names the trash item an Undo button restores.
void notice(const std::string &text, bool warning, const std::string &undo_id = {})
{
    post({{"command", "library_notice"}, {"data", {{"text", text}, {"warning", warning}, {"undo", undo_id}}}});
}

void refresh_recent()
{
    if (WebViewPanel *home = WebViewPanel::if_built())
        home->SendRecentList(-1);
}

std::string name_of(const std::string &path) { return fs::path(path).filename().string(); }
} // namespace

void add_fields(const std::wstring &path, boost::property_tree::wptree &item)
{
    // Read once per file and time it was written: the list is sent again after every change to it.
    static std::map<std::wstring, std::pair<std::time_t, std::string>> printers;
    boost::system::error_code ec;
    const std::time_t         written = fs::last_write_time(fs::path(path), ec);
    if (ec)
        return;
    auto it = printers.find(path);
    if (it == printers.end() || it->second.first != written)
        it = printers.insert_or_assign(path, std::make_pair(written, ProjectLibrary::project_printer(fs::path(path).string()))).first;
    if (!it->second.second.empty())
        item.put(L"printer", from_u8(it->second.second).ToStdWstring());
    const std::string folder = ProjectVersions::folder(data_dir(), fs::path(path).string(), std::string());
    item.put(L"versions", std::to_wstring(ProjectVersions::load(folder).size()));
}

void move_to_trash(const std::string &path)
{
    Plater *plater = wxGetApp().plater();
    if (plater != nullptr && !path.empty() && fs::path(into_u8(plater->get_project_filename(".3mf"))) == fs::path(path)) {
        notice(_u8L("This project is open. Open another project or start a new one before moving it to the trash."), true);
        return;
    }
    std::string                        error;
    const ProjectLibrary::TrashItem    item = ProjectLibrary::trash_move(trash(), path, now_ms(), error);
    if (item.id.empty()) {
        // TRN %1% is a file name, %2% the reason.
        notice(format(_u8L("\"%1%\" could not be moved to the trash: %2%"), name_of(path), error), true);
        return;
    }
    if (MainFrame *frame = wxGetApp().mainframe)
        frame->remove_recent_project(size_t(-1), from_u8(path));
    notice(format(_u8L("\"%1%\" was moved to the trash."), item.name), false, item.id);
    send_trash();
}

void restore(const std::string &id)
{
    std::string name;
    std::string original;
    for (const auto &item : ProjectLibrary::trash_list(trash()))
        if (item.id == id) {
            name     = item.name;
            original = item.original;
        }
    std::string       error;
    const std::string restored = ProjectLibrary::trash_restore(trash(), id, error);
    if (restored.empty()) {
        // TRN %1% is a file name (may be empty), %2% the reason.
        notice(format(_u8L("\"%1%\" could not be restored: %2%"), name, error), true);
        send_trash();
        return;
    }
    if (MainFrame *frame = wxGetApp().mainframe)
        frame->add_to_recent_projects(from_u8(restored));
    if (fs::path(restored) == fs::path(original))
        // TRN %1% is a file name, %2% its folder.
        notice(format(_u8L("\"%1%\" was restored to %2%."), name, fs::path(restored).parent_path().string()), false);
    else
        // TRN %1% is a file name, %2% the full path it was restored to under another name.
        notice(format(_u8L("\"%1%\" was restored as %2%, because a file of that name is there now."), name, restored), false);
    refresh_recent();
    send_trash();
}

void delete_permanently(const std::string &id)
{
    std::string name;
    for (const auto &item : ProjectLibrary::trash_list(trash()))
        if (item.id == id)
            name = item.name;
    if (name.empty()) {
        send_trash();
        return;
    }
    MessageDialog dialog(wxGetApp().mainframe, format_wxstr(_L("Delete \"%1%\" permanently? This cannot be undone."), from_u8(name)),
                         _L("Delete permanently"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    if (dialog.ShowModal() != wxID_YES)
        return;
    std::string error;
    if (ProjectLibrary::trash_delete(trash(), id, error))
        notice(format(_u8L("\"%1%\" was deleted permanently."), name), false);
    else
        notice(format(_u8L("\"%1%\" could not be deleted: %2%"), name, error), true);
    send_trash();
}

void send_trash()
{
    nlohmann::json items = nlohmann::json::array();
    for (const auto &item : ProjectLibrary::trash_list(trash()))
        items.push_back({{"id", item.id},
                         {"name", item.name},
                         {"original", item.original},
                         {"trashed", into_u8(wxDateTime(std::time_t(item.trashed_ms / 1000)).FormatISOCombined(' '))}});
    post({{"command", "library_trash"}, {"response", items}});
}

void show_versions(const std::string &path)
{
    if (path.empty())
        return;
    ProjectHistoryDialog dialog(wxGetApp().mainframe, path);
    dialog.ShowModal();
    refresh_recent(); // a version saved from the dialog changes the count on the card
}

}}} // namespace Slic3r::GUI::ProjectLibraryHome
