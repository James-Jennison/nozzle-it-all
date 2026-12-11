#include "ProjectLibraryHome.hpp"

#include <cstdint>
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
#include "libslic3r/AppConfig.hpp"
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

// The page names a project by its path; only one on the recent list is acted on, whatever the page sends.
bool on_recent_list(const std::string &path)
{
    for (const std::string &recent : wxGetApp().app_config->get_recent_projects())
        if (ProjectLibrary::same_path(recent, path))
            return true;
    BOOST_LOG_TRIVIAL(warning) << "project library: " << path << " is not on the recent list; nothing done";
    return false;
}

// Why a trash action failed, in the person's language, with the system's own words after it when there are any.
std::string reason(const ProjectLibrary::Problem &problem)
{
    using E = ProjectLibrary::Error;
    std::string text;
    switch (problem.error) {
    case E::NoFile: text = _u8L("there is no file at that path"); break;
    case E::NoTrashFolder: text = _u8L("no folder could be made in the trash"); break;
    case E::RecordNotWritten: text = _u8L("the trash record could not be written"); break;
    case E::NameTaken: text = _u8L("a file of that name is already there"); break;
    case E::NotMoved: text = _u8L("the file could not be moved"); break;
    case E::CopyDiffers: text = _u8L("the copy did not match the original, so the original was kept"); break;
    case E::OriginalNotRemoved: text = _u8L("the file could not be removed from where it was, so it was left there"); break;
    case E::NotInTrash: text = _u8L("it is not in the trash"); break;
    case E::NoFreeName: text = _u8L("no free file name was found beside where it was"); break;
    case E::NotDeleted: text = _u8L("the file could not be deleted"); break;
    case E::None: break;
    }
    if (!problem.detail.empty())
        text += " (" + problem.detail + ")";
    return text;
}
} // namespace

void add_fields(const std::wstring &path, boost::property_tree::wptree &item)
{
    // Read once per file, time it was written and size: the list is sent again after every change to it. The cache
    // holds at most kCached files; past that it starts again.
    struct Read { std::time_t written; std::uintmax_t size; std::string printer; };
    static std::map<std::wstring, Read> printers;
    constexpr size_t kCached = 500;
    boost::system::error_code ec, size_ec;
    const std::time_t         written = fs::last_write_time(fs::path(path), ec);
    const std::uintmax_t      size    = fs::file_size(fs::path(path), size_ec);
    if (ec || size_ec)
        return;
    auto it = printers.find(path);
    if (it == printers.end() || it->second.written != written || it->second.size != size) {
        if (printers.size() >= kCached)
            printers.clear();
        it = printers.insert_or_assign(path, Read{written, size, ProjectLibrary::project_printer(fs::path(path).string())}).first;
    }
    if (!it->second.printer.empty())
        item.put(L"printer", from_u8(it->second.printer).ToStdWstring());
    // A version is kept without the project file changing (a send, "Save a version"), so the count is read each time:
    // one small index.json per card.
    const std::string folder = ProjectVersions::folder(data_dir(), fs::path(path).string(), std::string());
    item.put(L"versions", std::to_wstring(ProjectVersions::load(folder).size()));
}

void move_to_trash(const std::string &path)
{
    if (!on_recent_list(path))
        return;
    Plater *plater = wxGetApp().plater();
    if (plater != nullptr && ProjectLibrary::same_path(into_u8(plater->get_project_filename(".3mf")), path)) {
        notice(_u8L("This project is open. Open another project or start a new one before moving it to the trash."), true);
        return;
    }
    ProjectLibrary::Problem         problem;
    const ProjectLibrary::TrashItem item = ProjectLibrary::trash_move(trash(), path, now_ms(), problem);
    if (item.id.empty()) {
        // TRN %1% is a file name, %2% the reason.
        notice(format(_u8L("\"%1%\" could not be moved to the trash: %2%"), name_of(path), reason(problem)), true);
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
    ProjectLibrary::Problem problem;
    const std::string       restored = ProjectLibrary::trash_restore(trash(), id, problem);
    if (restored.empty()) {
        // TRN %1% is a file name (may be empty), %2% the reason.
        if (name.empty())
            notice(format(_u8L("The project could not be restored: %1%"), reason(problem)), true);
        else
            notice(format(_u8L("\"%1%\" could not be restored: %2%"), name, reason(problem)), true);
        refresh_recent();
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
    // Orca's message dialog gives Yes the focus whatever the style says; No takes it here, so Enter keeps the file.
    dialog.SetButtonLabel(wxID_NO, _L("No"), true);
    if (dialog.ShowModal() != wxID_YES)
        return;
    ProjectLibrary::Problem problem;
    if (ProjectLibrary::trash_delete(trash(), id, problem))
        notice(format(_u8L("\"%1%\" was deleted permanently."), name), false);
    else
        notice(format(_u8L("\"%1%\" could not be deleted: %2%"), name, reason(problem)), true);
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
    if (!on_recent_list(path))
        return;
    ProjectHistoryDialog dialog(wxGetApp().mainframe, path);
    dialog.ShowModal();
    refresh_recent(); // a version saved from the dialog changes the count on the card
}

}}} // namespace Slic3r::GUI::ProjectLibraryHome
