#include "ProjectHistoryDialog.hpp"

#include <algorithm>
#include <ctime>
#include <regex>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/listctrl.h>
#include <wx/mstream.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/textctrl.h>

#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/ConversionLosses.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {
std::string versions_folder()
{
    Plater *plater = wxGetApp().plater();
    return ProjectVersions::folder(data_dir(), into_u8(plater->get_project_filename(".3mf")), into_u8(plater->get_project_name()));
}

wxString when(long long ms)
{
    const std::time_t t = std::time_t(ms / 1000);
    char              text[32];
    std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", std::localtime(&t));
    return text;
}

wxString kind_text(const std::string &kind)
{
    if (kind == "saved") return _L("Saved");
    if (kind == "sent") return _L("Sent to a printer");
    return _L("Saved by name");
}

long long now_ms() { return (long long) std::time(nullptr) * 1000; }
} // namespace

ProjectVersions::Version keep_project_version(const std::string &kind, const std::string &label)
{
    Plater           *plater = wxGetApp().plater();
    const std::string folder = versions_folder();
    const std::string copy   = ProjectVersions::new_copy_path(folder);
    if (plater == nullptr || plater->model().objects.empty() || !plater->export_3mf_copy(copy)) {
        boost::system::error_code ec;
        fs::remove(copy, ec);
        BOOST_LOG_TRIVIAL(warning) << "project history: no version kept (" << kind << ")";
        return {};
    }
    const ProjectVersions::Version v = ProjectVersions::keep(folder, copy, kind, label, into_u8(plater->get_project_filename(".3mf")), now_ms());
    BOOST_LOG_TRIVIAL(info) << "project history: kept " << kind << " version " << v.id << " \"" << label << "\" in " << folder;
    return v;
}

ProjectHistoryDialog::ProjectHistoryDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Project history"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);
    auto *sizer = new wxBoxSizer(wxVERTICAL);

    auto *intro = new Label(this, _L("Versions of this project are kept when it is saved and when it is sent to a printer, with what became of each "
                                     "print. A version opens as a copy: the project's own file is not replaced."),
                            LB_AUTO_WRAP);
    intro->SetMinSize(wxSize(FromDIP(760), -1));
    sizer->Add(intro, 0, wxEXPAND | wxALL, FromDIP(12));

    auto *name_row = new wxBoxSizer(wxHORIZONTAL);
    m_name         = new ::TextInput(this, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(300), -1));
    m_name->GetTextCtrl()->SetHint(_L("A name for this version"));
    name_row->Add(m_name, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_save = new ::Button(this, _L("Save a version"));
    m_save->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    name_row->Add(m_save, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(name_row, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    auto *middle = new wxBoxSizer(wxHORIZONTAL);
    m_list       = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(480), FromDIP(260)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_list->AppendColumn(_L("When"), wxLIST_FORMAT_LEFT, FromDIP(150));
    m_list->AppendColumn(_L("What"), wxLIST_FORMAT_LEFT, FromDIP(170));
    m_list->AppendColumn(_L("Print"), wxLIST_FORMAT_LEFT, FromDIP(150));
    middle->Add(m_list, 1, wxEXPAND | wxRIGHT, FromDIP(10));
    auto *preview = new wxBoxSizer(wxVERTICAL);
    m_picture     = new wxStaticBitmap(this, wxID_ANY, wxBitmap(FromDIP(200), FromDIP(200)));
    preview->Add(m_picture, 0, wxBOTTOM, FromDIP(6));
    m_details = new Label(this, wxEmptyString, LB_AUTO_WRAP);
    m_details->SetMinSize(wxSize(FromDIP(260), -1));
    preview->Add(m_details, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    m_open = new ::Button(this, _L("Open this version"));
    m_open->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    preview->Add(m_open, 0);
    middle->Add(preview, 0, wxEXPAND);
    sizer->Add(middle, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

    sizer->Add(new Label(this, _L("Undo steps in this session, newest first (Edit > Undo goes back through them):")), 0, wxLEFT | wxRIGHT | wxTOP,
               FromDIP(12));
    m_undo = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, FromDIP(90)), wxTE_MULTILINE | wxTE_READONLY);
    sizer->Add(m_undo, 0, wxEXPAND | wxALL, FromDIP(12));

    auto *buttons = new DialogButtons(this, {"OK"});
    buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    sizer->Add(buttons, 0, wxEXPAND);

    m_save->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        wxString name = m_name->GetTextCtrl()->GetValue().Strip(wxString::both);
        if (name.IsEmpty())
            name = _L("Saved by name");
        const auto v = keep_project_version("named", into_u8(name));
        if (v.id.empty())
            show_error(this, _L("The version could not be kept."), false);
        m_name->GetTextCtrl()->SetValue(wxEmptyString);
        reload();
    });
    m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent &e) {
        show_selected();
        e.Skip();
    });
    m_open->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        const int i = selected();
        if (i < 0)
            return;
        const ProjectVersions::Version v    = m_versions[size_t(i)];
        const wxString                 path = from_path(fs::path(m_folder) / v.file);
        const wxString name = format_wxstr(_L("%1% (version of %2%)"), wxGetApp().plater()->get_project_name(), when(v.created_ms));
        BOOST_LOG_TRIVIAL(info) << "project history: opening version " << v.id;
        EndModal(wxID_OK);
        wxGetApp().CallAfter([path, name]() {
            if (!wxGetApp().is_closing())
                wxGetApp().plater()->open_project_as_copy(path, name);
        });
    });

    // Undo steps: Orca's own stack, read through the plater.
    wxString steps;
    for (int i = 0;; ++i) {
        const char *text = nullptr;
        if (!wxGetApp().plater()->undo_redo_string_getter(true, i, &text) || text == nullptr)
            break;
        steps += (steps.empty() ? "" : "\n") + from_u8(text);
    }
    m_undo->SetValue(steps.empty() ? _L("None yet.") : steps);

    reload();
    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

void ProjectHistoryDialog::reload()
{
    m_folder   = versions_folder();
    m_versions = ProjectVersions::load(m_folder);
    std::reverse(m_versions.begin(), m_versions.end());
    m_jobs = U1Jobs::load_all();
    m_list->DeleteAllItems();
    for (size_t i = 0; i < m_versions.size(); ++i) {
        const auto &v = m_versions[i];
        const long  row = m_list->InsertItem(long(i), when(v.created_ms));
        m_list->SetItem(row, 1, v.kind == "named" ? from_u8(v.label) : kind_text(v.kind) + (v.kind == "sent" ? ": " + from_u8(v.label) : wxString()));
        m_list->SetItem(row, 2, outcome(v));
    }
    BOOST_LOG_TRIVIAL(info) << "project history: " << m_versions.size() << " versions in " << m_folder;
    if (!m_versions.empty())
        m_list->SetItemState(0, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
    show_selected();
}

int ProjectHistoryDialog::selected() const
{
    const long i = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    return i >= 0 && size_t(i) < m_versions.size() ? int(i) : -1;
}

wxString ProjectHistoryDialog::outcome(const ProjectVersions::Version &v) const
{
    // The jobs sent from this version: the printer's word on each, and the person's own verdict where given.
    wxString out;
    for (const U1Jobs::Job &job : m_jobs) {
        if (job.origin.version != v.id)
            continue;
        wxString one = from_u8(U1Jobs::state_name(job.state));
        if (!job.assessment.empty())
            one += " (" + format_wxstr(_L("judged: %1%"), from_u8(job.assessment)) + ")";
        out += (out.empty() ? "" : ", ") + one;
    }
    return out;
}

void ProjectHistoryDialog::show_selected()
{
    const int i = selected();
    m_open->Enable(i >= 0);
    if (i < 0) {
        m_details->SetLabel(m_versions.empty() ? _L("No versions kept yet.") : wxString());
        m_picture->SetBitmap(wxBitmap(FromDIP(200), FromDIP(200)));
        Layout();
        return;
    }
    const ProjectVersions::Version &v    = m_versions[size_t(i)];
    const std::string               path = (fs::path(m_folder) / v.file).string();
    // A preview from the copy itself: its first plate's picture, and how many objects and plates it holds.
    const std::string png = ConversionLosses::entry_text(path, "Metadata/plate_1.png");
    wxImage           image;
    if (!png.empty()) {
        wxMemoryInputStream stream(png.data(), png.size());
        image.LoadFile(stream, wxBITMAP_TYPE_PNG);
    }
    if (image.IsOk())
        m_picture->SetBitmap(wxBitmap(image.Rescale(FromDIP(200), FromDIP(200), wxIMAGE_QUALITY_HIGH)));
    else
        m_picture->SetBitmap(wxBitmap(FromDIP(200), FromDIP(200)));
    int                       plates = 0;
    static const std::regex   plate_png(R"(^Metadata/plate_\d+\.png$)");
    for (const std::string &e : ConversionLosses::entries(path))
        if (std::regex_match(e, plate_png))
            ++plates;
    const std::string model   = ConversionLosses::entry_text(path, "3D/3dmodel.model");
    int               objects = 0;
    for (size_t at = model.find("<item "); at != std::string::npos; at = model.find("<item ", at + 1))
        ++objects;
    boost::system::error_code ec;
    const auto                bytes = fs::file_size(path, ec);
    wxString details = format_wxstr(_L("%1%\n%2%\n%3% objects on %4% plates, %5% KB"), when(v.created_ms), v.kind == "named" ? from_u8(v.label) : kind_text(v.kind),
                                    objects, plates, ec ? 0 : int(bytes / 1024));
    const wxString printed = outcome(v);
    if (!printed.empty())
        details += "\n" + format_wxstr(_L("Print: %1%"), printed);
    m_details->SetLabel(details);
    BOOST_LOG_TRIVIAL(info) << "project history: preview of " << v.id << ": " << objects << " objects, " << plates << " plates, picture " << (image.IsOk() ? "yes" : "no");
    Layout();
}

void ProjectHistoryDialog::on_dpi_changed(const wxRect &)
{
    m_save->Rescale();
    m_open->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
