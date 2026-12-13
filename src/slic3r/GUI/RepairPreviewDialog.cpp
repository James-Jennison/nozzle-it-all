#include "RepairPreviewDialog.hpp"

#include <algorithm>

#include <wx/display.h>
#include <wx/gdicmn.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/string.h>
#include <wx/window.h>

#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"

namespace Slic3r { namespace GUI {

RepairPreviewDialog::RepairPreviewDialog(wxWindow* parent, const std::vector<MeshRepairSummary>& repaired)
    : DPIDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, _L("Keep the repair?"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto* b     = new wxBoxSizer(wxVERTICAL);

    // With several models the content scrolls, and a scroll bar may not show until the pointer is on it: say so.
    b->Add(text(m_body,
                repaired.size() == 1 ? _L("The repaired model is on the plate behind this window. This is what the repair changed.") :
                                       format_wxstr(_L_PLURAL("%1% repaired model is on the plate behind this window. This is what the repair changed.",
                                                              "%1% repaired models are on the plate behind this window. This is what the repair changed for each of them; scroll to see them all.",
                                                              repaired.size()), repaired.size()),
                Role::Body, 440),
           0, wxBOTTOM, FromDIP(kPad));

    // The models, a card each, one under the other.
    for (const MeshRepairSummary& model : repaired) {
        StaticBox*  mcard   = card(m_body);
        wxBoxSizer* content = body(mcard);
        // A long name is wrapped like the other texts, so that it does not make the window wider.
        content->Add(text(mcard, from_u8(model.name), Role::Heading, 408), 0);
        if (model.parts > 1)
            // The figures of a model of several parts are those of all its parts together.
            content->Add(text(mcard, format_wxstr(_L_PLURAL("%1% part, counted together", "%1% parts, counted together", model.parts), model.parts), Role::Note), 0, wxTOP, FromDIP(kSmall));
        auto* grid = new wxFlexGridSizer(3, FromDIP(kSmall), FromDIP(kPad + 2));
        const auto cell = [mcard, grid](const wxString& label, Role role) { grid->Add(text(mcard, label, role), 0, wxALIGN_CENTER_VERTICAL); };
        cell(wxEmptyString, Role::Note);
        cell(_L("Before"), Role::Note);
        cell(_L("Repaired"), Role::Note);
        for (const MeshRepairRow& row : model.rows) {
            cell(_L(row.what), Role::Body);
            cell(from_u8(row.before), Role::Body);
            // What differs is set in heavier type; what the repair left alone is not.
            cell(from_u8(row.after), row.changed ? Role::Heading : Role::Body);
        }
        content->Add(grid, 0, wxTOP, FromDIP(kGap));
        if (model.painting_removed)
            content->Add(text(mcard, _L("The paint on this model did not fit the repaired surface and is removed with the repair."), Role::Warn, 408), 0, wxTOP, FromDIP(kGap));
        b->Add(mcard, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    }

    b->Add(text(m_body, _L_PLURAL("Discarding puts the model back exactly as it was.", "Discarding puts the models back exactly as they were.", repaired.size()), Role::Note, 440), 0, wxTOP, FromDIP(kSmall));

    auto* pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(b, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);

    auto* btns = new DialogButtons(this, {"OK", "Cancel"});
    btns->GetOK()->SetLabel(_L("Keep the repair"));
    btns->GetCANCEL()->SetLabel(_L("Discard it"));
    btns->UpdateButtons(); // sized again for the longer texts
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    SetSizerAndFit(sizer);
    fit_window(this, m_body);
    // Not in the middle, where the repaired model stands on the plate: at the left of the main window, over
    // the sidebar, so that the model can be seen while the choice is made. (Under Wayland a window cannot be
    // placed by the app and it comes up where the desktop puts it.)
    CenterOnParent();
    if (wxWindow* frame = wxGetApp().mainframe) {
        const wxPoint origin = frame->GetScreenPosition();
        wxPoint       at(origin.x + FromDIP(24), origin.y + FromDIP(150));
        // Kept on the screen the main window is on.
        const int display = wxDisplay::GetFromWindow(frame);
        if (display != wxNOT_FOUND) {
            const wxRect area = wxDisplay(static_cast<unsigned int>(display)).GetClientArea();
            const wxSize size = GetSize();
            at.x = std::max(area.x, std::min(at.x, area.GetRight() - size.x));
            at.y = std::max(area.y, std::min(at.y, area.GetBottom() - size.y));
        }
        Move(at);
    }
    wxGetApp().UpdateDlgDarkUI(this);
    retheme(this);
}

void RepairPreviewDialog::on_dpi_changed(const wxRect&)
{
    NIALook::fit_window(this, m_body);
    Refresh();
}

void RepairPreviewDialog::on_sys_color_changed() { NIALook::retheme(this); }

}} // namespace Slic3r::GUI
