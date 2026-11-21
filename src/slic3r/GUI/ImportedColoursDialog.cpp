#include "ImportedColoursDialog.hpp"

#include <algorithm>

#include <wx/bitmap.h>
#include <wx/brush.h>
#include <wx/colour.h>
#include <wx/combobox.h>
#include <wx/dcclient.h>
#include <wx/gdicmn.h>
#include <wx/pen.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/string.h>
#include <wx/window.h>

#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/GUI/wxExtensions.hpp"

namespace Slic3r { namespace GUI {

namespace {
// A square of one of the file's colours. Painted by itself, so that the dark theme does not take a white or a
// black from the file for one of its own and change it.
class ColourSwatch : public wxWindow
{
public:
    ColourSwatch(wxWindow* parent, const wxColour& colour, const wxSize& size) : wxWindow(parent, wxID_ANY, wxDefaultPosition, size), m_colour(colour)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(size);
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxPaintDC dc(this);
            dc.SetPen(wxPen(wxColour("#6B6B6B")));
            dc.SetBrush(wxBrush(m_colour));
            dc.DrawRectangle(wxRect(GetClientSize()));
        });
    }

private:
    wxColour m_colour;
};
} // namespace

ImportedColoursDialog::ImportedColoursDialog(wxWindow* parent, const ImportedColours& colours, const std::vector<wxString>& filament_names, const std::vector<std::string>& filament_colours)
    : DPIDialog(parent ? parent : static_cast<wxWindow*>(wxGetApp().mainframe), wxID_ANY, _L("Colors in this file"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);

    auto* sizer   = new wxBoxSizer(wxVERTICAL);
    auto* content = new wxBoxSizer(wxVERTICAL);

    auto* intro = new Label(this, Label::Body_14,
                            _L("This file was written by another program and gives its models colors. No filament has been chosen for them yet. "
                               "This is the filament each color would print from; change any of them, then assign."));
    m_wrapped.push_back(intro);
    content->Add(intro, 0, wxTOP, FromDIP(10));

    // The headings, in a row of their own so that they stay when the list under them scrolls.
    auto* head = new wxBoxSizer(wxHORIZONTAL);
    const auto heading = [&](const wxString& text) {
        auto* label = new Label(this, Label::Body_13, text);
        label->SetForegroundColour(wxColour("#6B6B6B"));
        m_headings.push_back(label);
        head->Add(label, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(16));
    };
    heading(wxEmptyString);
    heading(_L("Color"));
    // TRN Column heading: how many whole parts of the file have the color of this row.
    heading(_L("Whole parts"));
    // TRN Column heading: how many single triangles of the file have the color of this row.
    heading(_L("Triangles"));
    heading(_L("Filament"));
    content->Add(head, 0, wxTOP, FromDIP(12));

    // The colours, one under the other. With many of them the list scrolls, so that the buttons stay on the screen.
    m_list = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    m_list->SetBackgroundColour(*wxWHITE);
    auto* grid = new wxFlexGridSizer(5, FromDIP(8), FromDIP(16));

    const std::vector<wxBitmap*>             icons = get_extruder_color_icons();
    const std::vector<ImportedColours::Use> uses  = colours.uses();
    for (size_t i = 0; i < colours.colours.size(); ++i) {
        std::vector<wxWindow*> row;
        row.push_back(new ColourSwatch(m_list, wxColour(from_u8(colours.colours[i])), wxSize(FromDIP(22), FromDIP(22))));
        row.push_back(new Label(m_list, Label::Body_14, from_u8(colours.colours[i])));
        row.push_back(new Label(m_list, Label::Body_14, wxString::Format("%d", uses[i].parts)));
        row.push_back(new Label(m_list, Label::Body_14, wxString::Format("%zu", uses[i].faces)));
        auto* choice = new ::ComboBox(m_list, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(260), -1), 0, nullptr, wxCB_READONLY);
        for (size_t f = 0; f < filament_names.size(); ++f)
            // TRN A filament of the project in a list: its number, then its name.
            choice->Append(format_wxstr(_L("%1%: %2%"), f + 1, filament_names[f]), f < icons.size() && icons[f] != nullptr ? *icons[f] : wxNullBitmap);
        // The filament nearest in colour; the first when none of them has a colour to compare with.
        choice->SetSelection(std::max(0, nearest_filament(colours.colours[i], filament_colours)));
        m_choices.push_back(choice);
        row.push_back(choice);
        for (wxWindow* cell : row)
            grid->Add(cell, 0, wxALIGN_CENTER_VERTICAL);
        m_rows.push_back(std::move(row));
    }
    m_list->SetSizer(grid);
    content->Add(m_list, 1, wxEXPAND | wxTOP, FromDIP(6));

    auto* paint = new Label(this, Label::Body_13,
                            _L("Triangles of one part that get different filaments become color painting on that part, which the color painting tool can change. "
                               "Colors that get the same filament are not told apart afterwards."));
    paint->SetForegroundColour(wxColour("#6B6B6B"));
    m_wrapped.push_back(paint);
    content->Add(paint, 0, wxTOP, FromDIP(12));

    wrap_and_size_list();
    sizer->Add(content, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(20));

    auto* btns = new DialogButtons(this, {"OK", "No", "Cancel"});
    btns->GetOK()->SetLabel(_L("Assign filaments"));
    btns->GetNO()->SetLabel(_L("Import without colors"));
    btns->UpdateButtons(); // sized again for the longer texts
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
    btns->GetNO()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_NO); });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

std::vector<int> ImportedColoursDialog::filament_of_colour() const
{
    std::vector<int> out;
    out.reserve(m_choices.size());
    for (const ::ComboBox* choice : m_choices)
        out.push_back(choice->GetSelection() + 1);
    return out;
}

void ImportedColoursDialog::size_columns()
{
    // The row of headings and the rows of the list keep to the same columns: the gap above the swatches is as wide
    // as a swatch, and each text column is as wide as the widest of its heading and its cells. The last column
    // needs no width set; nothing stands to the right of it.
    if (m_headings.size() != 5)
        return;
    m_headings[0]->SetMinSize(wxSize(m_rows.empty() ? FromDIP(22) : m_rows.front()[0]->GetMinSize().x, -1));
    for (size_t column = 1; column <= 3; ++column) {
        std::vector<wxWindow*> cells{m_headings[column]};
        for (const std::vector<wxWindow*>& row : m_rows)
            cells.push_back(row[column]);
        int width = 0;
        for (wxWindow* cell : cells) {
            cell->SetMinSize(wxDefaultSize);
            width = std::max(width, cell->GetBestSize().x);
        }
        for (wxWindow* cell : cells)
            cell->SetMinSize(wxSize(width, -1));
    }
}

void ImportedColoursDialog::wrap_and_size_list()
{
    size_columns();
    // As tall as its colours up to a limit, then scrolling; wide enough for its rows and a scroll bar.
    m_list->SetScrollRate(0, FromDIP(12));
    const wxSize all_rows = m_list->GetSizer()->GetMinSize();
    const int    tallest  = FromDIP(320);
    m_list->SetMinSize(wxSize(all_rows.x + (all_rows.y > tallest ? wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, this) + FromDIP(4) : 0), std::min(all_rows.y, tallest)));
    m_list->ShowScrollbars(wxSHOW_SB_NEVER, all_rows.y > tallest ? wxSHOW_SB_ALWAYS : wxSHOW_SB_NEVER);
    m_list->FitInside();
    for (Label* label : m_wrapped)
        label->Wrap(std::max(FromDIP(440), m_list->GetMinSize().x));
}

void ImportedColoursDialog::on_dpi_changed(const wxRect&)
{
    for (::ComboBox* choice : m_choices)
        choice->Rescale();
    wrap_and_size_list();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
