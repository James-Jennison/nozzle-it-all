#include "ImportLimitsDialog.hpp"

#include <algorithm>
#include <string>

#include <boost/log/trivial.hpp>

#include <wx/display.h>
#include <wx/gdicmn.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/string.h>
#include <wx/window.h>

#include "libslic3r/AppConfig.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/CheckBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"

namespace Slic3r { namespace GUI {

namespace {
// The app setting that lists the kinds of file this window is no longer shown for.
const char* const HIDDEN_KEY = "import_limits_hidden";
}

ImportLimitsDialog::ImportLimitsDialog(wxWindow* parent, const std::vector<ImportLimits::Kind>& kinds, const std::vector<boost::filesystem::path>& paths, bool step_precision_asked)
    : DPIDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, _L("Before importing"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);

    const int wrap = FromDIP(460);
    auto* sizer   = new wxBoxSizer(wxVERTICAL);
    auto* content = new wxBoxSizer(wxVERTICAL);

    for (ImportLimits::Kind kind : kinds) {
        // The files of this kind, by name; more than three are counted, not listed.
        std::vector<wxString> names;
        for (const boost::filesystem::path& path : paths)
            if (ImportLimits::kind_of(path) == kind)
                names.push_back(from_path(path.filename()));
        wxString files;
        for (size_t i = 0; i < names.size() && i < 3; ++i)
            files += (i == 0 ? "" : ", ") + names[i];
        if (names.size() > 3)
            // TRN %1% is a list of file names, %2% a count of further files
            files = format_wxstr(_L_PLURAL("%1% and %2% more file", "%1% and %2% more files", names.size() - 3), files, names.size() - 3);

        auto* head = new Label(this, Label::Head_14, _L(ImportLimits::heading(kind)));
        content->Add(head, 0, wxTOP, FromDIP(10));
        // Wrapped here and now, not by the label as it is laid out: the dialog's size is then known before it
        // is shown, which placing it on the screen needs.
        auto* which = new Label(this, Label::Body_12, files);
        which->SetForegroundColour(wxColour("#6B6B6B"));
        which->Wrap(wrap);
        content->Add(which, 0, wxTOP, FromDIP(2));
        for (const std::string& line : ImportLimits::statements(kind, step_precision_asked)) {
            auto* text = new Label(this, Label::Body_14, _L(line));
            text->Wrap(wrap);
            content->Add(text, 0, wxTOP, FromDIP(6));
        }
    }

    auto* hide_row = new wxBoxSizer(wxHORIZONTAL);
    m_hide = new ::CheckBox(this);
    hide_row->Add(m_hide, 0, wxALIGN_CENTER_VERTICAL);
    auto* hide_label = new Label(this, Label::Body_13, kinds.size() == 1 ? _L("Do not show this again for this kind of file") : _L("Do not show this again for these kinds of file"));
    hide_label->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& e) { m_hide->SetValue(!m_hide->GetValue()); e.Skip(); });
    hide_row->Add(hide_label, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
    content->Add(hide_row, 0, wxTOP, FromDIP(16));

    sizer->Add(content, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(20));

    auto* btns = new DialogButtons(this, {"OK", "Cancel"});
    btns->GetOK()->SetLabel(_L("Import"));
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    SetSizerAndFit(sizer);
    CenterOnParent();
    // The main window can be larger than the screen it is on; the dialog is then moved back onto the screen.
    {
        const int   index = wxDisplay::GetFromWindow(GetParent() ? GetParent() : this);
        const wxRect area = wxDisplay(index == wxNOT_FOUND ? 0u : unsigned(index)).GetClientArea();
        wxRect       rect = GetRect();
        // The size known here is without the title bar the window manager adds.
        rect.height += FromDIP(40);
        rect.x = std::max(area.x, std::min(rect.x, area.GetRight() - rect.width + 1));
        rect.y = std::max(area.y, std::min(rect.y, area.GetBottom() - rect.height + 1));
        if (rect.GetPosition() != GetPosition())
            Move(rect.GetPosition());
    }
    wxGetApp().UpdateDlgDarkUI(this);
}

bool ImportLimitsDialog::hide_from_now_on() const { return m_hide != nullptr && m_hide->GetValue(); }

void ImportLimitsDialog::on_dpi_changed(const wxRect&)
{
    GetSizer()->SetSizeHints(this);
    Refresh();
}

bool confirm_import_limits(wxWindow* parent, const std::vector<boost::filesystem::path>& paths, std::set<std::string>* said_prusa)
{
    if (said_prusa != nullptr)
        said_prusa->clear();
    AppConfig* config = wxGetApp().app_config;
    if (!config->get_bool("show_import_limits"))
        return true;
    const std::string hidden = config->get(HIDDEN_KEY);
    const std::vector<ImportLimits::Kind> kinds = ImportLimits::kinds_to_show(paths, hidden);
    if (kinds.empty())
        return true;

    // The kinds shown and the answer go to the log; file names do not.
    const std::string shown = ImportLimits::hide("", kinds);
    BOOST_LOG_TRIVIAL(info) << "import limits: shown for " << shown;

    const bool step_asked = config->get_bool("enable_step_mesh_setting");
    ImportLimitsDialog dlg(parent, kinds, paths, step_asked);
    if (dlg.ShowModal() != wxID_OK) {
        BOOST_LOG_TRIVIAL(info) << "import limits: " << shown << " -> given up";
        return false;
    }
    if (dlg.hide_from_now_on()) {
        config->set(HIDDEN_KEY, ImportLimits::hide(hidden, kinds));
        config->save();
    }
    BOOST_LOG_TRIVIAL(info) << "import limits: " << shown << " -> import" << (dlg.hide_from_now_on() ? ", not shown again for these" : "");
    // Only when that kind was among those shown: a kind that is switched off was not said.
    if (said_prusa != nullptr && std::find(kinds.begin(), kinds.end(), ImportLimits::Kind::ThreeMfPrusa) != kinds.end())
        for (const boost::filesystem::path& path : paths)
            if (ImportLimits::kind_of(path) == ImportLimits::Kind::ThreeMfPrusa)
                said_prusa->insert(path.string());
    return true;
}

}} // namespace Slic3r::GUI
