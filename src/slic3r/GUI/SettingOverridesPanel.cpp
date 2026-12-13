#include "SettingOverridesPanel.hpp"

#include <algorithm>
#include <utility>

#include <wx/colour.h>
#include <wx/cursor.h>
#include <wx/font.h>
#include <wx/gdicmn.h>
#include <wx/event.h>
#include <wx/scrolwin.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/window.h>

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "NIALook.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StaticBox.hpp"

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

    // One card holds the heading and the list.
    m_card = NIALook::card(this);
    wxBoxSizer* content = NIALook::body(m_card);
    m_heading = NIALook::text(m_card, wxEmptyString, NIALook::Role::Heading);
    m_list    = new wxScrolledWindow(m_card, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    m_list->SetBackgroundColour(m_card->GetBackgroundColour());
    m_list->SetScrollRate(0, FromDIP(8));
    content->Add(m_heading, 0, wxEXPAND);
    // The list starts under the heading, on the same left edge.
    content->AddSpacer(FromDIP(NIALook::kGap));
    content->Add(m_list, 0, wxEXPAND);

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(k_side_margin / 2));
    SetSizer(sizer);
    m_card->Hide(); // shown once there is something to say
    apply_colours();

    Bind(wxEVT_SIZE, &SettingOverridesPanel::on_size, this);
}

// The card's own colours; the panel itself keeps the colour of the page it sits on, which shows at the card's corners.
void SettingOverridesPanel::apply_colours()
{
    NIALook::retheme(this);
    const wxColour page = GetParent() != nullptr ? GetParent()->GetBackgroundColour() : GetBackgroundColour();
    SetBackgroundColour(page);
    m_card->SetBackgroundColour(page);
    Refresh();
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
    m_wrapped_width = 0;
    fill_rows();
    apply_colours();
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

    const int      value_w   = FromDIP(k_value_width);
    int            row_h     = 0;

    for (const Row& row : m_rows) {
        auto cell = [this, &row](const wxString& text, NIALook::Role role, int max_width) {
            // A label in the role's font that is cut with an ellipsis; it carries the role's tag, so retheme() recolours it.
            ::Label* tag = NIALook::text(m_list, text, role);
            auto*    st  = new ::Label(m_list, tag->GetFont(), text, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
            st->SetName(tag->GetName());
            st->SetForegroundColour(tag->GetForegroundColour());
            st->SetBackgroundColour(tag->GetBackgroundColour());
            delete tag;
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
        wxStaticText* name = cell(row.label, NIALook::Role::Body, 0);
        grid->Add(name, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        wxStaticText* here  = cell(row.here, NIALook::Role::Heading, value_w);
        wxStaticText* other = cell(row.otherwise, NIALook::Role::Note, FromDIP(k_other_width));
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
    // Nothing to say: no empty card.
    m_card->Show(rows > 0 || !m_heading_text.IsEmpty());

    const int width = GetClientSize().GetWidth() - heading_margin();
    m_heading->SetLabel(m_heading_text);
    if (width > FromDIP(40)) {
        m_heading->Wrap(width);
        m_wrapped_width = width;
    }
    Layout();
}

// What the heading's width is short of the panel's: the space around the card and the card's own padding.
int SettingOverridesPanel::heading_margin() const { return 2 * FromDIP(k_side_margin / 2) + 2 * FromDIP(NIALook::kPad); }

void SettingOverridesPanel::on_size(wxSizeEvent& event)
{
    event.Skip();
    const int width = event.GetSize().GetWidth() - heading_margin();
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
