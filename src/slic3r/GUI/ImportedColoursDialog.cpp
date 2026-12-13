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
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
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
            dc.SetPen(wxPen(NIATheme::line_strong(wxGetApp().dark_mode())));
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
    using namespace NIALook;
    SetFont(Label::Body_14);
    const bool dark = wxGetApp().dark_mode();
    SetBackgroundColour(NIATheme::surface(dark));

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto* b     = new wxBoxSizer(wxVERTICAL);

    auto* intro = text(m_body, _L("This file gives its models colors. Choose the filament each color prints from."), Role::Body);
    m_wrapped.push_back(intro);
    b->Add(intro, 0, wxBOTTOM, FromDIP(kSmall));
    auto* how = text(m_body, _L("The file was written by another program, and no filament has been chosen for its colors yet."), Role::Note);
    m_wrapped.push_back(how);
    b->Add(how, 0, wxBOTTOM, FromDIP(kPad));

    wxBoxSizer* content = nullptr;
    StaticBox*  ccard   = card(m_body, _L("Colors"), content);

    // The headings, in a row of their own so that they stay when the list under them scrolls.
    auto* head = new wxBoxSizer(wxHORIZONTAL);
    const auto heading = [&](const wxString& label) {
        auto* l = text(ccard, label, Role::Note);
        m_headings.push_back(l);
        head->Add(l, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kPad));
    };
    heading(wxEmptyString);
    heading(_L("Color"));
    // TRN Column heading: how many whole parts of the file have the color of this row.
    heading(_L("Whole parts"));
    // TRN Column heading: how many single triangles of the file have the color of this row.
    heading(_L("Triangles"));
    heading(_L("Filament"));
    content->Add(head, 0);

    // The colours, one under the other. With many of them the list scrolls, so that the buttons stay on the screen.
    m_list = new wxScrolledWindow(ccard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    m_list->SetBackgroundColour(NIATheme::surface_raised(dark));
    auto* grid = new wxFlexGridSizer(5, FromDIP(kGap), FromDIP(kPad));

    const std::vector<wxBitmap*>             icons = get_extruder_color_icons();
    const std::vector<ImportedColours::Use> uses  = colours.uses();
    for (size_t i = 0; i < colours.colours.size(); ++i) {
        std::vector<wxWindow*> row;
        row.push_back(new ColourSwatch(m_list, wxColour(from_u8(colours.colours[i])), wxSize(FromDIP(22), FromDIP(22))));
        row.push_back(text(m_list, from_u8(colours.colours[i]), Role::Body));
        row.push_back(text(m_list, wxString::Format("%d", uses[i].parts), Role::Body));
        row.push_back(text(m_list, wxString::Format("%zu", uses[i].faces), Role::Body));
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
    content->Add(m_list, 1, wxEXPAND | wxTOP, FromDIP(kGap));
    b->Add(ccard, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));

    auto* paint = text(m_body,
                       _L("Triangles of one part that get different filaments become color painting on that part, which the color painting tool can change. "
                          "Colors that get the same filament are not told apart afterwards."),
                       Role::Note);
    m_wrapped.push_back(paint);
    b->Add(paint, 0, wxTOP, FromDIP(kSmall));

    wrap_and_size_list();
    auto* pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(b, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);

    auto* btns = new DialogButtons(this, {"OK", "No", "Cancel"});
    btns->GetOK()->SetLabel(_L("Assign filaments"));
    btns->GetNO()->SetLabel(_L("Import without colors"));
    btns->UpdateButtons(); // sized again for the longer texts
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
    btns->GetNO()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_NO); });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    SetSizerAndFit(sizer);
    fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    retheme(this);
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
    NIALook::fit_window(this, m_body);
    Refresh();
}

void ImportedColoursDialog::on_sys_color_changed() { NIALook::retheme(this); }

}} // namespace Slic3r::GUI
