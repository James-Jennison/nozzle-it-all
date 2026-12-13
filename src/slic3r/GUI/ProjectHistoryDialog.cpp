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
#include <wx/scrolwin.h>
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
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/Utils/ProjectLibrary.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/ConversionLosses.hpp"
#include "slic3r/Utils/InputFingerprint.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r_version.h"
#include "slic3r/GUI/PartPlate.hpp"
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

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
    if (kind == "sent") return _L("Send started"); // kept as a send starts; its outcome says whether a job came of it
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

namespace {
nlohmann::json read_inputs(const std::string &folder, const std::string &id)
{
    try {
        boost::nowide::ifstream in((fs::path(folder) / (id + ".inputs.json")).string(), std::ios::binary);
        if (in)
            return nlohmann::json::parse(in);
    } catch (const std::exception &) {}
    return nlohmann::json();
}
} // namespace

void keep_print_inputs(const ProjectVersions::Version &version, const std::vector<int> &toolhead_map)
{
    if (version.id.empty())
        return;
    Plater       *plater = wxGetApp().plater();
    PresetBundle &bundle = *wxGetApp().preset_bundle;
    PartPlateList &plates = plater->get_partplate_list();
    const int      index  = plates.get_curr_plate_index();
    PartPlate     *plate  = plates.get_curr_plate();
    InputFingerprint::PlateObjects objects;
    const Model &model = plater->model();
    for (size_t o = 0; o < model.objects.size(); ++o) {
        std::vector<int> instances;
        for (size_t i = 0; i < model.objects[o]->instances.size(); ++i)
            if (plate != nullptr && plate->contain_instance(int(o), int(i)))
                instances.push_back(int(i));
        if (!instances.empty())
            objects.emplace_back(model.objects[o], instances);
    }
    const std::string text = InputFingerprint::canonical(bundle.full_config(), objects, index + 1);
    nlohmann::json    j;
    j["fingerprint_version"] = InputFingerprint::kVersion;
    j["fingerprint"]         = InputFingerprint::sha256_hex(text);
    j["canonical"]           = text;
    j["engine"]              = std::string("NIA ") + NIA_DESKTOP_VERSION + ", engine " + SoftFever_VERSION + ", build " + SLIC3R_BUILD_ID;
    j["plate"]               = index + 1;
    j["printer"]             = bundle.printers.get_edited_preset().name;
    j["process"]             = bundle.prints.get_edited_preset().name;
    j["filaments"]           = bundle.filament_presets;
    j["toolhead_map"]        = toolhead_map;
    try {
        const std::string folder = fs::path(versions_folder()).string();
        boost::nowide::ofstream out((fs::path(folder) / (version.id + ".inputs.json")).string(), std::ios::binary | std::ios::trunc);
        out << j.dump(1);
        BOOST_LOG_TRIVIAL(info) << "project history: inputs of " << version.id << ": fingerprint " << j["fingerprint"].get<std::string>() << ", plate " << index + 1;
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(error) << "project history: inputs of " << version.id << " not kept: " << ex.what();
    }
}

ProjectHistoryDialog::ProjectHistoryDialog(wxWindow *parent, const std::string &project_path)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Project history"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    using namespace NIALook;
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    SetFont(Label::Body_14);
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);

    // A project chosen on the Home page is shown as the open one when it is the open one.
    Plater *plater = wxGetApp().plater();
    if (!project_path.empty() && (plater == nullptr || !ProjectLibrary::same_path(into_u8(plater->get_project_filename(".3mf")), project_path)))
        m_path = project_path;
    m_project_name = !m_path.empty() ? from_path(fs::path(m_path).stem()) : plater != nullptr ? plater->get_project_name() : wxString();
    if (!m_path.empty())
        SetTitle(format_wxstr(_L("Project history: %1%"), m_project_name));
    b->Add(text(m_body, _L("Versions of this project are kept when it is saved and when it is sent to a printer, with what became of each print."),
                Role::Body, 640),
           0, wxBOTTOM, FromDIP(kSmall));
    b->Add(text(m_body, _L("A version opens as a copy: the project's own file is not replaced."), Role::Note, 640), 0, wxBOTTOM, FromDIP(kPad));

    auto *middle = new wxBoxSizer(wxHORIZONTAL);

    // The versions, newest first, and where one is saved by name.
    wxBoxSizer *content  = nullptr;
    StaticBox  *versions = card(m_body, _L("Versions"), content);
    auto *name_row = new wxBoxSizer(wxHORIZONTAL);
    m_name         = new ::TextInput(versions, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(260), -1));
    m_name->GetTextCtrl()->SetHint(_L("A name for this version"));
    name_row->Add(m_name, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
    m_save = button(versions, _L("Save a version"));
    name_row->Add(m_save, 0, wxALIGN_CENTER_VERTICAL);
    content->Add(name_row, 0, wxBOTTOM, FromDIP(kGap));
    content->Show(name_row, m_path.empty()); // a version is saved from the open project only
    m_list = new wxListCtrl(versions, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(440), FromDIP(260)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_list->AppendColumn(_L("When"), wxLIST_FORMAT_LEFT, FromDIP(140));
    m_list->AppendColumn(_L("What"), wxLIST_FORMAT_LEFT, FromDIP(160));
    m_list->AppendColumn(_L("Print"), wxLIST_FORMAT_LEFT, FromDIP(130));
    content->Add(m_list, 1, wxEXPAND);
    middle->Add(versions, 1, wxEXPAND | wxRIGHT, FromDIP(kGap));

    // The one selected, with its picture, and the action that belongs to it.
    StaticBox *preview = card(m_body, _L("This version"), content);
    m_picture          = new wxStaticBitmap(preview, wxID_ANY, wxBitmap(FromDIP(200), FromDIP(200)));
    content->Add(m_picture, 0, wxBOTTOM, FromDIP(kGap));
    // Wraps again whenever its text changes, and carries the Body role's tag so retheme() recolours it.
    m_details = new ::Label(preview, Label::Body_14, wxEmptyString, LB_AUTO_WRAP);
    {
        ::Label *tag = text(preview, wxEmptyString, Role::Body);
        m_details->SetName(tag->GetName());
        delete tag;
    }
    m_details->SetMinSize(wxSize(FromDIP(240), -1));
    content->Add(m_details, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    m_open = button(preview, _L("Open this version"), true);
    content->Add(m_open, 0);
    middle->Add(preview, 0, wxEXPAND);
    b->Add(middle, 1, wxEXPAND | wxBOTTOM, FromDIP(kGap));

    // The Undo steps belong to the open project.
    StaticBox *undo_card = card(m_body, _L("Undo steps in this session"), content);
    content->Add(text(undo_card, _L("Newest first. Edit > Undo goes back through them."), Role::Note), 0, wxBOTTOM, FromDIP(kGap));
    m_undo = new wxTextCtrl(undo_card, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, FromDIP(90)), wxTE_MULTILINE | wxTE_READONLY);
    text_box(m_undo);
    content->Add(m_undo, 0, wxEXPAND);
    undo_card->Show(m_path.empty());
    b->Add(undo_card, 0, wxEXPAND);

    auto *pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(b, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);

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
        const wxString name = format_wxstr(_L("%1% (version of %2%)"), m_project_name, when(v.created_ms));
        BOOST_LOG_TRIVIAL(info) << "project history: opening version " << v.id;
        EndModal(wxID_OK);
        wxGetApp().CallAfter([path, name]() {
            if (!wxGetApp().is_closing())
                wxGetApp().plater()->open_project_as_copy(path, name);
        });
    });

    // Undo steps: Orca's own stack, read through the plater.
    wxString steps;
    for (int i = 0; m_path.empty(); ++i) {
        const char *text = nullptr;
        if (!wxGetApp().plater()->undo_redo_string_getter(true, i, &text) || text == nullptr)
            break;
        steps += (steps.empty() ? "" : "\n") + from_u8(text);
    }
    m_undo->SetValue(steps.empty() ? _L("None yet.") : steps);

    SetSizerAndFit(sizer);
    reload();
    fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    retheme(this);
}

void ProjectHistoryDialog::reload()
{
    m_folder   = m_path.empty() ? versions_folder() : ProjectVersions::folder(data_dir(), m_path, std::string());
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
    // The version is kept as the send starts; with no job recorded the send did not finish or was only queued.
    if (out.empty() && v.kind == "sent")
        out = _L("No print job recorded: the send did not finish, or the file is waiting in the queue");
    return out;
}

void ProjectHistoryDialog::show_selected()
{
    const int i = selected();
    m_open->Enable(i >= 0);
    if (i < 0) {
        m_details->SetLabel(m_versions.empty() ? _L("No versions kept yet.") : wxString());
        m_picture->SetBitmap(wxBitmap(FromDIP(200), FromDIP(200)));
        m_body->Layout();
        m_body->FitInside();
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
    // TRN %3% and %4% are counts, %5% a size in KB.
    wxString details = format_wxstr(_L("%1%\n%2%\nObjects: %3%, plates: %4%, %5% KB"), when(v.created_ms), v.kind == "named" ? from_u8(v.label) : kind_text(v.kind),
                                    objects, plates, ec ? 0 : int(bytes / 1024));
    const wxString printed = outcome(v);
    if (!printed.empty())
        details += "\n" + format_wxstr(_L("Print: %1%"), printed);
    const wxString against = compared(size_t(i));
    if (!against.empty())
        details += "\n\n" + against;
    m_details->SetLabel(details);
    BOOST_LOG_TRIVIAL(info) << "project history: preview of " << v.id << ": " << objects << " objects, " << plates << " plates, picture " << (image.IsOk() ? "yes" : "no");
    m_body->Layout();
    m_body->FitInside();
}

wxString ProjectHistoryDialog::compared(size_t index) const
{
    // A send is compared with the send before it of the same plate: the inputs by their fingerprints, the known
    // differences named, and the outputs by the digests of the files the printer was sent.
    const ProjectVersions::Version &v      = m_versions[index];
    const nlohmann::json            inputs = read_inputs(m_folder, v.id);
    if (v.kind != "sent" || !inputs.is_object())
        return {};
    wxString text = format_wxstr(_L("Inputs %1% (%2%); %3%; printer %4%, process %5%"), inputs.value("fingerprint", std::string()).substr(0, 12),
                                 from_u8(inputs.value("fingerprint_version", std::string())), from_u8(inputs.value("engine", std::string())),
                                 from_u8(inputs.value("printer", std::string())), from_u8(inputs.value("process", std::string())));
    auto outputs = [this](const std::string &id) {
        std::vector<std::string> out;
        for (const U1Jobs::Job &job : m_jobs)
            if (job.origin.version == id)
                out.push_back(job.source_sha256.empty() ? job.sha256 : job.source_sha256);
        return out;
    };
    const std::vector<std::string> mine = outputs(v.id);
    if (!mine.empty())
        text += "\n" + format_wxstr(_L("Output %1%"), from_u8(mine.front().substr(0, 12)));
    for (size_t k = index + 1; k < m_versions.size(); ++k) { // older, as the list is newest first
        const nlohmann::json before = read_inputs(m_folder, m_versions[k].id);
        if (m_versions[k].kind != "sent" || !before.is_object() || before.value("plate", 0) != inputs.value("plate", -1))
            continue;
        const std::vector<std::string> diff = InputFingerprint::differences(before.value("canonical", std::string()), inputs.value("canonical", std::string()));
        const std::vector<std::string> theirs = outputs(m_versions[k].id);
        text += "\n" + format_wxstr(_L("Against the send of %1%:"), when(m_versions[k].created_ms));
        if (diff.empty())
            text += " " + _L("same inputs.");
        else {
            text += " " + format_wxstr(_L_PLURAL("%1% input differs:", "%1% inputs differ:", diff.size()), diff.size());
            for (size_t d = 0; d < diff.size() && d < 12; ++d)
                text += "\n    " + from_u8(diff[d]);
            if (diff.size() > 12)
                text += "\n    …";
        }
        if (!mine.empty() && !theirs.empty())
            text += "\n" + (mine.front() == theirs.front() ? _L("Output: the same bytes.") : _L("Output: different bytes. Each print's own file is kept."));
        BOOST_LOG_TRIVIAL(info) << "project history: " << v.id << " against " << m_versions[k].id << ": " << diff.size() << " input differences, output "
                                << (mine.empty() || theirs.empty() ? "unknown" : mine.front() == theirs.front() ? "same" : "different");
        break;
    }
    return text;
}

void ProjectHistoryDialog::on_dpi_changed(const wxRect &)
{
    m_save->Rescale();
    m_open->Rescale();
    NIALook::fit_window(this, m_body);
    Refresh();
}

}} // namespace Slic3r::GUI
