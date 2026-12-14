#include "NIALook.hpp"

#include <algorithm>
#include <string>

#include <wx/event.h>
#include <wx/bitmap.h>
#include <wx/dcmemory.h>
#include <wx/gdicmn.h>
#include <wx/image.h>
#include <wx/statbmp.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/window.h>

#include "libslic3r/ImageOrientation.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/CheckBox.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StateColor.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"

namespace Slic3r { namespace GUI { namespace NIALook {

namespace {
// Each piece carries its role in its window name, so retheme() can find it again: "nia:role:<n>", "nia:card",
// "nia:chip", "nia:box".
const char *const kCard = "nia:card";
const char *const kChip = "nia:chip";
const char *const kBox  = "nia:box";
const char *const kButton = "nia:button";

void colour_button(::Button *b, bool dark)
{
    b->SetBackgroundColor(StateColor(std::make_pair(NIATheme::surface_sunken(dark), (int) StateColor::Pressed),
                                     std::make_pair(NIATheme::accent_soft(dark), (int) StateColor::Hovered),
                                     std::make_pair(NIATheme::surface(dark), (int) StateColor::Normal)));
    b->SetBorderColor(StateColor(std::make_pair(NIATheme::line(dark), (int) StateColor::Disabled),
                                 std::make_pair(NIATheme::accent(dark), (int) StateColor::Hovered),
                                 std::make_pair(NIATheme::line_strong(dark), (int) StateColor::Normal)));
    b->SetTextColor(StateColor(std::make_pair(NIATheme::text_muted(dark), (int) StateColor::Disabled),
                               std::make_pair(NIATheme::text(dark), (int) StateColor::Normal)));
}

wxString role_name(Role role) { return wxString::Format("nia:role:%d", int(role)); }

bool role_of(const wxWindow *w, Role &role)
{
    const wxString name = w->GetName();
    long           n    = 0;
    if (!name.StartsWith("nia:role:") || !name.Mid(9).ToLong(&n))
        return false;
    role = Role(n);
    return true;
}

const wxFont &font_of(Role role)
{
    switch (role) {
    case Role::Title: return Label::Head_18;
    case Role::Heading: return Label::Head_14;
    case Role::FigureLabel: return Label::Body_12;
    case Role::Figure: return Label::Head_20;
    case Role::Note: return Label::Body_13;
    case Role::Good:
    case Role::Warn:
    case Role::Danger: return Label::Body_13;
    case Role::Body: break;
    }
    return Label::Body_14;
}

wxColour colour_of(Role role, bool dark)
{
    switch (role) {
    case Role::Note:
    case Role::FigureLabel: return NIATheme::text_muted(dark);
    case Role::Good: return NIATheme::ready(dark);
    case Role::Warn: return NIATheme::heat(dark);
    case Role::Danger: return NIATheme::danger(dark);
    default: break;
    }
    return NIATheme::text(dark);
}

void colour_card(StaticBox *box, bool dark, const wxColour &behind)
{
    const bool chip = box->GetName() == kChip;
    box->SetBackgroundColour(behind); // the corners outside the rounding
    box->SetBackgroundColor(StateColor(std::make_pair(chip ? NIATheme::accent_soft(dark) : NIATheme::surface_raised(dark), (int) StateColor::Normal)));
    box->SetBorderColor(StateColor(std::make_pair(chip ? NIATheme::accent_soft(dark) : NIATheme::line(dark), (int) StateColor::Normal)));
}

// The colour a child sits on: a card's surface, or its parent's background.
wxColour behind_children(wxWindow *w, bool dark)
{
    const wxString name = w->GetName();
    if (name == kCard)
        return NIATheme::surface_raised(dark);
    if (name == kChip)
        return NIATheme::accent_soft(dark);
    return w->GetBackgroundColour();
}

void retheme_children(wxWindow *parent, bool dark)
{
    const wxColour behind = behind_children(parent, dark);
    for (wxWindow *w : parent->GetChildren()) {
        if (w->IsTopLevel())
            continue;
        Role role;
        if (auto *b = dynamic_cast<::Button *>(w); b != nullptr && w->GetName() == kButton) {
            colour_button(b, dark);
            w->SetBackgroundColour(behind);
        } else if (auto *box = dynamic_cast<StaticBox *>(w); box != nullptr && (w->GetName() == kCard || w->GetName() == kChip))
            colour_card(box, dark, behind);
        else if (role_of(w, role)) {
            w->SetBackgroundColour(behind);
            w->SetForegroundColour(parent->GetName() == kChip ? NIATheme::accent(dark) : colour_of(role, dark));
        } else if (w->GetName() == kBox) {
            w->SetBackgroundColour(NIATheme::surface_sunken(dark));
            w->SetForegroundColour(NIATheme::text(dark));
        } else if (dynamic_cast<wxPanel *>(w) != nullptr || dynamic_cast<wxScrolledWindow *>(w) != nullptr)
            w->SetBackgroundColour(behind); // plain containers take the colour they sit on
        retheme_children(w, dark);
        w->Refresh();
    }
}
} // namespace

::Label *text(wxWindow *parent, const wxString &s, Role role, int wrap)
{
    auto *l = new ::Label(parent, font_of(role), s);
    l->SetName(role_name(role));
    if (wrap > 0) {
        const int width = parent->FromDIP(wrap);
        l->SetMinSize(wxSize(width, -1));
        l->Wrap(width);
    }
    const bool dark = wxGetApp().dark_mode();
    l->SetForegroundColour(colour_of(role, dark));
    l->SetBackgroundColour(behind_children(parent, dark));
    return l;
}

void set_role(::Label *label, Role role)
{
    label->SetName(role_name(role));
    label->SetFont(font_of(role));
    label->SetForegroundColour(colour_of(role, wxGetApp().dark_mode()));
    label->Refresh();
}

StaticBox *card(wxWindow *parent)
{
    auto *box = new StaticBox(parent);
    box->SetName(kCard);
    box->SetCornerRadius(parent->FromDIP(kRadius));
    box->SetBorderWidth(1);
    colour_card(box, wxGetApp().dark_mode(), parent->GetBackgroundColour());
    auto *outer = new wxBoxSizer(wxVERTICAL);
    auto *inner = new wxBoxSizer(wxVERTICAL);
    outer->Add(inner, 1, wxEXPAND | wxALL, parent->FromDIP(kPad));
    box->SetSizer(outer);
    return box;
}

wxBoxSizer *body(StaticBox *card)
{
    return static_cast<wxBoxSizer *>(card->GetSizer()->GetItem(size_t(0))->GetSizer());
}

StaticBox *card(wxWindow *parent, const wxString &heading, wxBoxSizer *&content)
{
    StaticBox *box = card(parent);
    content        = body(box);
    content->Add(text(box, heading, Role::Heading), 0, wxBOTTOM, parent->FromDIP(kGap));
    return box;
}

StaticBox *chip(wxWindow *parent, const wxString &s)
{
    auto *box = new StaticBox(parent);
    box->SetName(kChip);
    box->SetCornerRadius(parent->FromDIP(10));
    box->SetBorderWidth(0);
    colour_card(box, wxGetApp().dark_mode(), behind_children(parent, wxGetApp().dark_mode()));
    auto *l = new ::Label(box, Label::Head_12, s);
    l->SetName(role_name(Role::Note));
    l->SetBackgroundColour(NIATheme::accent_soft(wxGetApp().dark_mode()));
    l->SetForegroundColour(NIATheme::accent(wxGetApp().dark_mode()));
    auto *sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->Add(l, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, parent->FromDIP(kSmall));
    box->SetSizer(sizer);
    box->Hide();
    return box;
}

::Button *button(wxWindow *parent, const wxString &label, bool primary)
{
    auto *b = new ::Button(parent, label);
    b->SetStyle(primary ? ButtonStyle::Confirm : ButtonStyle::Regular, ButtonType::Choice);
    if (!primary) {
        b->SetName(kButton);
        colour_button(b, wxGetApp().dark_mode());
    }
    return b;
}

int chip_height(wxWindow *parent)
{
    int w = 0, h = 0;
    parent->GetTextExtent("Ag", &w, &h, nullptr, nullptr, &Label::Head_12);
    return h + 2 * parent->FromDIP(kSmall);
}

Figure figure(wxWindow *parent, wxBoxSizer *into, const wxString &name)
{
    Figure f;
    f.name  = text(parent, name, Role::FigureLabel);
    f.value = text(parent, wxString::FromUTF8("—"), Role::Figure);
    f.line  = text(parent, wxEmptyString, Role::Note);
    into->Add(f.name, 0, wxTOP, parent->FromDIP(kGap));
    into->Add(f.value, 0);
    into->Add(f.line, 0);
    return f;
}

CardRow::CardRow(wxWindow *parent) : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHSCROLL)
{
    SetBackgroundColour(parent->GetBackgroundColour());
    SetScrollRate(FromDIP(10), 0);
    m_row = new wxBoxSizer(wxHORIZONTAL);
    SetSizer(m_row);
    Bind(wxEVT_MOUSEWHEEL, &CardRow::on_wheel, this);
}

void CardRow::on_wheel(wxMouseEvent &evt)
{
    if (evt.GetWheelAxis() != wxMOUSE_WHEEL_VERTICAL || evt.ShiftDown() || evt.GetWheelDelta() <= 0) {
        evt.Skip();
        return;
    }
    for (wxWindow *w = GetParent(); w != nullptr && !w->IsTopLevel(); w = w->GetParent()) {
        auto *scrolled = dynamic_cast<wxScrolledWindow *>(w);
        int   unit_x = 0, unit_y = 0;
        if (scrolled == nullptr)
            continue;
        scrolled->GetScrollPixelsPerUnit(&unit_x, &unit_y);
        if (unit_y <= 0 || scrolled->GetVirtualSize().y <= scrolled->GetClientSize().y)
            continue; // nothing to scroll up and down here

        m_wheel += evt.GetWheelRotation();
        const int lines = m_wheel / evt.GetWheelDelta();
        m_wheel -= lines * evt.GetWheelDelta();
        int x = 0, y = 0;
        scrolled->GetViewStart(&x, &y);
        scrolled->Scroll(x, std::max(0, y - lines * std::max(1, evt.GetLinesPerAction())));
        return;
    }
    evt.Skip();
}

StaticBox *CardRow::add(int width, wxBoxSizer *&content)
{
    StaticBox *box = card(this);
    box->SetMinSize(wxSize(FromDIP(width), -1));
    content = body(box);
    m_row->Add(box, 0, wxEXPAND | wxRIGHT, FromDIP(kGap));
    return box;
}

void CardRow::clear()
{
    m_row->Clear(true);
    refit();
}

void CardRow::refit()
{
    Layout();
    FitInside();
    // As wide as all the cards, to 90 % of the screen (past that the row scrolls sideways), and as tall as the tallest
    // card plus room for the sideways scroll bar.
    const wxSize need = m_row->GetMinSize();
    SetMinSize(wxSize(std::min(need.x, wxGetDisplaySize().x * 9 / 10 - FromDIP(2 * kPad + 20)), need.y + FromDIP(18)));
}

wxScrolledWindow *scroll_body(wxWindow *window)
{
    auto *body = new wxScrolledWindow(window, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    body->SetBackgroundColour(window->GetBackgroundColour());
    body->SetScrollRate(0, window->FromDIP(12));
    return body;
}

void fit_window(wxWindow *window, wxScrolledWindow *body)
{
    body->Layout();
    body->FitInside();
    const wxSize content = body->GetSizer() ? body->GetSizer()->GetMinSize() : body->GetVirtualSize();
    const wxSize screen  = wxGetDisplaySize();
    // What the window needs besides the body (its buttons and frame), measured as it stands.
    const int rest_y = std::max(0, window->GetSize().y - body->GetSize().y);
    const int width  = std::min(content.x + window->FromDIP(20), screen.x * 9 / 10);
    const int height = std::min(content.y, screen.y * 9 / 10 - rest_y);
    body->SetMinSize(wxSize(width, std::max(window->FromDIP(120), height)));
    window->GetSizer()->SetSizeHints(window);
    window->Fit();
    window->Layout();
}

wxScrolledWindow *check_list(wxWindow *parent, const std::vector<std::pair<wxString, bool>> &items, std::vector<::CheckBox *> &checks, size_t visible,
                             const std::vector<wxColour> &swatches)
{
    auto *list = new wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    list->SetBackgroundColour(behind_children(parent, wxGetApp().dark_mode()));
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    int   row_h = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto &[label, on] = items[i];
        auto *row   = new wxBoxSizer(wxHORIZONTAL);
        auto *check = new ::CheckBox(list);
        check->SetValue(on);
        row->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, parent->FromDIP(kGap));
        if (i < swatches.size() && swatches[i].IsOk()) {
            // A drawn square, not a coloured panel: the dark theme recolours panels, never a bitmap's pixels.
            const int  side = parent->FromDIP(18);
            wxBitmap   square(side, side);
            wxMemoryDC dc(square);
            dc.SetBrush(wxBrush(swatches[i]));
            dc.SetPen(wxPen(NIATheme::text_muted(wxGetApp().dark_mode()), 1));
            dc.DrawRectangle(0, 0, side, side);
            dc.SelectObject(wxNullBitmap);
            row->Add(new wxStaticBitmap(list, wxID_ANY, square), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, parent->FromDIP(kSmall));
        }
        row->Add(text(list, label, Role::Body), 1, wxALIGN_CENTER_VERTICAL);
        sizer->Add(row, 0, wxEXPAND | wxBOTTOM, parent->FromDIP(kSmall));
        checks.push_back(check);
        row_h = std::max(row_h, row->GetMinSize().y + parent->FromDIP(kSmall));
    }
    list->SetSizer(sizer);
    list->SetScrollRate(0, std::max(1, row_h));
    const wxSize all = sizer->GetMinSize();
    list->SetMinSize(wxSize(all.x + parent->FromDIP(20), std::min<int>(all.y, int(std::max<size_t>(1, visible)) * row_h)));
    list->FitInside();
    return list;
}

void retheme(wxWindow *root)
{
    const bool dark = wxGetApp().dark_mode();
    root->SetBackgroundColour(NIATheme::surface(dark));
    root->SetForegroundColour(NIATheme::text(dark));
    retheme_children(root, dark);
    root->Refresh();
}

void text_box(wxTextCtrl *box)
{
    box->SetName(kBox);
    const bool dark = wxGetApp().dark_mode();
    box->SetBackgroundColour(NIATheme::surface_sunken(dark));
    box->SetForegroundColour(NIATheme::text(dark));
}

void make_upright(wxImage &image, int orientation)
{
    if (!image.IsOk())
        return;
    switch (orientation) {
    case 2: image = image.Mirror(true); break;
    case 3: image = image.Rotate180(); break;
    case 4: image = image.Mirror(false); break;
    case 5: image = image.Mirror(true).Rotate90(false); break; // transposed
    case 6: image = image.Rotate90(true); break;
    case 7: image = image.Mirror(true).Rotate90(true); break;  // transversed
    case 8: image = image.Rotate90(false); break;
    default: break;
    }
}

bool load_photo_upright(wxImage &image, const wxString &path)
{
    if (!image.LoadFile(path) || !image.IsOk())
        return false;
    make_upright(image, Slic3r::file_exif_orientation(into_u8(path)));
    return true;
}

}}} // namespace Slic3r::GUI::NIALook
