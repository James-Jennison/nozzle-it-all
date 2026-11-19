#include "RepairPreviewDialog.hpp"

#include <wx/sizer.h>
#include <wx/string.h>
#include <wx/window.h>

#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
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

    const int wrap = FromDIP(440);
    auto* sizer   = new wxBoxSizer(wxVERTICAL);
    auto* content = new wxBoxSizer(wxVERTICAL);

    auto* intro = new Label(this, Label::Body_14, _L("The repaired model is on the plate behind this window. This is what the repair changed."));
    intro->Wrap(wrap);
    content->Add(intro, 0, wxTOP, FromDIP(10));

    for (const MeshRepairSummary& model : repaired) {
        content->Add(new Label(this, Label::Head_14, from_u8(model.name)), 0, wxTOP, FromDIP(12));
        auto* grid = new wxFlexGridSizer(3, FromDIP(4), FromDIP(18));
        const auto cell = [this, grid](const wxString& text, bool strong, const wxColour* colour = nullptr) {
            auto* label = new Label(this, strong ? Label::Head_13 : Label::Body_13, text);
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
        content->Add(grid, 0, wxTOP, FromDIP(4));
        if (model.painting_removed) {
            auto* note = new Label(this, Label::Body_13, _L("The paint on this model did not fit the repaired surface and is removed with the repair."));
            note->Wrap(wrap);
            content->Add(note, 0, wxTOP, FromDIP(6));
        }
    }

    auto* outro = new Label(this, Label::Body_13, _L("Discarding puts the model back exactly as it was."));
    outro->Wrap(wrap);
    content->Add(outro, 0, wxTOP, FromDIP(14));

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
        Move(origin.x + FromDIP(24), origin.y + FromDIP(150));
    }
    wxGetApp().UpdateDlgDarkUI(this);
}

void RepairPreviewDialog::on_dpi_changed(const wxRect&)
{
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
