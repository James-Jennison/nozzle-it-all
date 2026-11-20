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
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"

namespace Slic3r { namespace GUI {

RepairPreviewDialog::RepairPreviewDialog(wxWindow* parent, const std::vector<MeshRepairSummary>& repaired)
    : DPIDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, _L("Keep the repair?"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);

    auto* sizer   = new wxBoxSizer(wxVERTICAL);
    auto* content = new wxBoxSizer(wxVERTICAL);

    // With several models the list below scrolls, and a scroll bar may not show until the pointer is on it: say so.
    auto* intro = new Label(this, Label::Body_14,
                            repaired.size() == 1 ? _L("The repaired model is on the plate behind this window. This is what the repair changed.") :
                                                   format_wxstr(_L_PLURAL("%1% repaired model is on the plate behind this window. This is what the repair changed.",
                                                                          "%1% repaired models are on the plate behind this window. This is what the repair changed for each of them; scroll to see them all.",
                                                                          repaired.size()), repaired.size()));
    m_wrapped.push_back(intro);
    content->Add(intro, 0, wxTOP, FromDIP(10));

    // The models, one under the other. With many of them the list scrolls, so that the window and its two
    // buttons stay on the screen.
    auto* list = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    list->SetBackgroundColour(*wxWHITE);
    list->SetScrollRate(0, FromDIP(12));
    auto* models = new wxBoxSizer(wxVERTICAL);

    for (const MeshRepairSummary& model : repaired) {
        // A long name is wrapped like the other texts, so that it does not make the window wider.
        auto* name = new Label(list, Label::Head_14, from_u8(model.name));
        m_wrapped.push_back(name);
        models->Add(name, 0, wxTOP, FromDIP(12));
        if (model.parts > 1) {
            // The figures of a model of several parts are those of all its parts together.
            auto* together = new Label(list, Label::Body_13, format_wxstr(_L_PLURAL("%1% part, counted together", "%1% parts, counted together", model.parts), model.parts));
            together->SetForegroundColour(wxColour("#6B6B6B"));
            models->Add(together, 0, wxTOP, FromDIP(2));
        }
        auto* grid = new wxFlexGridSizer(3, FromDIP(4), FromDIP(18));
        const auto cell = [list, grid](const wxString& text, bool strong, const wxColour* colour = nullptr) {
            auto* label = new Label(list, strong ? Label::Head_13 : Label::Body_13, text);
            if (colour != nullptr)
                label->SetForegroundColour(*colour);
            grid->Add(label, 0, wxALIGN_CENTER_VERTICAL);
        };
        const wxColour grey("#6B6B6B");
        cell(wxEmptyString, false);
        cell(_L("Before"), false, &grey);
        cell(_L("Repaired"), false, &grey);
        for (const MeshRepairRow& row : model.rows) {
            cell(_L(row.what), false);
            cell(from_u8(row.before), false);
            // What differs is set in heavier type; what the repair left alone is not.
            cell(from_u8(row.after), row.changed);
        }
        models->Add(grid, 0, wxTOP, FromDIP(4));
        if (model.painting_removed) {
            auto* note = new Label(list, Label::Body_13, _L("The paint on this model did not fit the repaired surface and is removed with the repair."));
            m_wrapped.push_back(note);
            models->Add(note, 0, wxTOP, FromDIP(6));
        }
    }
    list->SetSizer(models);
    m_list = list;
    content->Add(list, 1, wxEXPAND);

    auto* outro = new Label(this, Label::Body_13, _L_PLURAL("Discarding puts the model back exactly as it was.", "Discarding puts the models back exactly as they were.", repaired.size()));
    m_wrapped.push_back(outro);
    content->Add(outro, 0, wxTOP, FromDIP(14));
    wrap_and_size_list();

    sizer->Add(content, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(20));

    auto* btns = new DialogButtons(this, {"OK", "Cancel"});
    btns->GetOK()->SetLabel(_L("Keep the repair"));
    btns->GetCANCEL()->SetLabel(_L("Discard it"));
    btns->UpdateButtons(); // sized again for the longer texts
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    SetSizerAndFit(sizer);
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
}

void RepairPreviewDialog::wrap_and_size_list()
{
    for (Label* label : m_wrapped)
        label->Wrap(FromDIP(440));
    // As tall as its models up to a limit, then scrolling; wide enough for its rows and a scroll bar.
    m_list->SetScrollRate(0, FromDIP(12));
    const wxSize all_models = m_list->GetSizer()->GetMinSize();
    const int    tallest    = FromDIP(300);
    m_list->SetMinSize(wxSize(all_models.x + (all_models.y > tallest ? wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, this) + FromDIP(4) : 0), std::min(all_models.y, tallest)));
    // The scroll bar stands there whenever there is more than is shown, not only under the pointer.
    m_list->ShowScrollbars(wxSHOW_SB_NEVER, all_models.y > tallest ? wxSHOW_SB_ALWAYS : wxSHOW_SB_NEVER);
    m_list->FitInside();
}

void RepairPreviewDialog::on_dpi_changed(const wxRect&)
{
    wrap_and_size_list();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
