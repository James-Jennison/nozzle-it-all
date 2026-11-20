#include "SettingOverridesPanel.hpp"

#include <algorithm>
#include <utility>

#include <wx/colour.h>
#include <wx/cursor.h>
#include <wx/font.h>
#include <wx/gdicmn.h>
#include <wx/event.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/window.h>

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StateColor.hpp"

namespace Slic3r { namespace GUI {

namespace {
const int k_rows_shown   = 5;   // more than this scrolls
const int k_value_width  = 124; // DIP, the most the selection's own value takes
const int k_other_width  = 160; // DIP, the most the value it replaces takes
const int k_side_margin  = 12;  // DIP
} // namespace

SettingOverridesPanel::SettingOverridesPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    SetBackgroundColour(parent->GetBackgroundColour());

    m_heading = new Label(this, Label::Body_13, wxEmptyString);
    m_list    = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    m_list->SetBackgroundColour(GetBackgroundColour());
    m_list->SetScrollRate(0, FromDIP(8));

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_heading, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(k_side_margin));
    // The list starts under the heading, on the same left edge.
    sizer->AddSpacer(FromDIP(k_side_margin / 2));
    sizer->Add(m_list, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(k_side_margin));
    sizer->AddSpacer(FromDIP(k_side_margin / 2));
    SetSizer(sizer);

    Bind(wxEVT_SIZE, &SettingOverridesPanel::on_size, this);
}

void SettingOverridesPanel::set_content(const wxString& heading, const std::vector<Row>& rows, std::function<void(const std::string&)> on_choose)
{
    m_on_choose = std::move(on_choose);
    const bool same_rows = rows.size() == m_rows.size() &&
                           std::equal(rows.begin(), rows.end(), m_rows.begin(), [](const Row& a, const Row& b) {
                               return a.opt_id == b.opt_id && a.label == b.label && a.here == b.here && a.otherwise == b.otherwise;
                           });
    if (same_rows && heading == m_heading_text)
        return;
    m_heading_text = heading;
    m_rows         = rows;
    rebuild();
}

void SettingOverridesPanel::rebuild()
{
    Freeze();
    SetBackgroundColour(GetParent()->GetBackgroundColour());
    m_list->SetBackgroundColour(GetBackgroundColour());
    m_heading->SetFont(Label::Body_13);
    m_heading->SetForegroundColour(wxGetApp().get_label_clr_default());
    m_wrapped_width = 0;
    fill_rows();
    Thaw();
    // The height changed: the panels around this one are laid out again.
    if (wxWindow* top = GetParent()) {
        top->Layout();
        if (wxWindow* outer = top->GetParent())
            outer->Layout();
    }
}

void SettingOverridesPanel::fill_rows()
{
    m_list->DestroyChildren();
    m_list->SetSizer(nullptr);

    auto* grid = new wxFlexGridSizer(3, FromDIP(4), FromDIP(8));
    grid->AddGrowableCol(0, 1);

    const wxColour text_clr  = wxGetApp().get_label_clr_default();
    const wxColour faint_clr = StateColor::darkModeColorFor(wxColour("#6B6B6B"));
    const int      value_w   = FromDIP(k_value_width);
    int            row_h     = 0;

    for (const Row& row : m_rows) {
        auto cell = [this, &row](const wxString& text, const wxFont& font, const wxColour& colour, int max_width) {
            auto* st = new wxStaticText(m_list, wxID_ANY, text, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
            st->SetFont(font);
            st->SetForegroundColour(colour);
            st->SetBackgroundColour(m_list->GetBackgroundColour());
            wxSize best = st->GetTextExtent(text);
            if (max_width > 0)
                best.x = std::min(best.x, max_width);
            st->SetMinSize(max_width > 0 ? best : wxSize(FromDIP(40), best.y));
            // The whole text, for a value or a name that is cut short.
            st->SetToolTip(row.label + "\n" + row.here + "\n" + row.otherwise);
            st->SetCursor(wxCursor(wxCURSOR_HAND));
            const std::string opt_id = row.opt_id;
            st->Bind(wxEVT_LEFT_UP, [this, opt_id](wxMouseEvent& event) {
                event.Skip();
                // Showing the setting changes pages: not on the stack of the mouse event.
                CallAfter([this, opt_id] {
                    if (m_on_choose && !wxGetApp().is_closing())
                        m_on_choose(opt_id);
                });
            });
            return st;
        };
        wxStaticText* name = cell(row.label, Label::Body_13, text_clr, 0);
        grid->Add(name, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        wxStaticText* here  = cell(row.here, Label::Head_13, text_clr, value_w);
        wxStaticText* other = cell(row.otherwise, Label::Body_13, faint_clr, FromDIP(k_other_width));
        grid->Add(here, 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(other, 0, wxALIGN_CENTER_VERTICAL);
        // A row is as high as its highest cell; the heavier type of the value may be the higher one.
        row_h = std::max({row_h, name->GetMinSize().y, here->GetMinSize().y, other->GetMinSize().y});
    }

    m_list->SetSizer(grid);
    const int rows   = int(m_rows.size());
    const int gap    = FromDIP(4);
    const int height = rows == 0 ? 0 : std::min(rows, k_rows_shown) * (row_h + gap) - (rows <= k_rows_shown ? gap : gap / 2);
    m_list->SetMinSize(wxSize(-1, height));
    m_list->SetMaxSize(wxSize(-1, height));
    // The list moves by whole rows, so that none is shown cut through.
    m_list->SetScrollRate(0, std::max(1, row_h + gap));
    m_list->Show(rows > 0);
    m_list->FitInside();

    const int width = GetClientSize().GetWidth() - 2 * FromDIP(k_side_margin);
    m_heading->SetLabel(m_heading_text);
    if (width > FromDIP(40)) {
        m_heading->Wrap(width);
        m_wrapped_width = width;
    }
    Layout();
}

void SettingOverridesPanel::on_size(wxSizeEvent& event)
{
    event.Skip();
    const int width = event.GetSize().GetWidth() - 2 * FromDIP(k_side_margin);
    if (width <= FromDIP(40) || width == m_wrapped_width)
        return;
    // The heading is wrapped to the width the panel now has; its height may change with it.
    m_wrapped_width = width;
    m_heading->SetLabel(m_heading_text);
    m_heading->Wrap(width);
    CallAfter([this] {
        if (wxGetApp().is_closing())
            return;
        Layout();
        if (wxWindow* top = GetParent()) {
            top->Layout();
            if (wxWindow* outer = top->GetParent())
                outer->Layout();
        }
    });
}

}} // namespace Slic3r::GUI
