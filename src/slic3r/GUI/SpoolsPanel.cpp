#include "SpoolsPanel.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_Utils.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "NIALook.hpp"
#include "NIATheme.hpp"
#include "NativePrinterPanel.hpp"
#include "U1FilamentSync.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StaticBox.hpp"
#include "Widgets/TextInput.hpp"
#include "format.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/SpoolInventory.hpp"
#include "libslic3r/SpoolTags.hpp"
#include "libslic3r/U1PrintTask.hpp"
#include "libslic3r/AfcLanes.hpp"
#include "slic3r/Utils/SpoolJobs.hpp"
#include "NIANoticesGUI.hpp"
#include "slic3r/Utils/NIANotices.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"
#include "slic3r/Utils/U1LanPrintHost.hpp"

#include <boost/algorithm/string.hpp>
#include <boost/log/trivial.hpp>

#include <wx/datetime.h>
#include <wx/dcclient.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <wx/weakref.h>
#include <wx/wrapsizer.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace Slic3r::GUI {

namespace {

wxString when(long long ms) { return ms > 0 ? wxDateTime(static_cast<time_t>(ms / 1000)).Format("%Y-%m-%d %H:%M") : wxString(); }

wxString grams(double g) { return wxString::Format("%d g", int(std::lround(g))); }

// A printer the person has, by the preset that carries its address.
struct KnownPrinter
{
    std::string name;
    std::string key; ///< host[:port]
};

std::vector<KnownPrinter> known_printers()
{
    std::vector<KnownPrinter> printers;
    for (const Preset &preset : wxGetApp().preset_bundle->printers) {
        if (!preset.is_visible || preset.is_default || !preset.config.has("print_host") || preset.config.opt_string("print_host").empty())
            continue;
        const std::string key = U1Jobs::printer_key(preset.config.opt_string("print_host"));
        if (std::none_of(printers.begin(), printers.end(), [&key](const KnownPrinter &had) { return U1Jobs::same_printer(had.key, key); }))
            printers.push_back({preset.name, key});
    }
    return printers;
}

wxString where(const Spools::Location &location)
{
    switch (location.kind) {
    case Spools::Location::Kind::Dryer:
        // TRN %1% is a place the user named, such as "S4 left".
        return location.place.empty() ? _L("In a dryer") : format_wxstr(_L("Dryer: %1%"), from_u8(location.place));
    case Spools::Location::Kind::Printer: {
        std::string name = location.place;
        for (const KnownPrinter &printer : known_printers())
            if (U1Jobs::same_printer(printer.key, U1Jobs::printer_key(location.place)))
                name = printer.name;
        // TRN %1% is a printer's name, %2% a slot number counted from 1.
        return format_wxstr(_L("%1%, slot %2%"), from_u8(name), location.slot + 1);
    }
    case Spools::Location::Kind::Storage: break;
    }
    return location.place.empty() || location.place == "unplaced" ? _L("In storage") : from_u8(location.place);
}

// A small form: labelled fields, each a line of text or a choice, and OK / Cancel.
class SpoolForm final : public DPIDialog
{
public:
    struct Field
    {
        wxString              label;
        wxString              value;
        std::vector<wxString> choices; ///< not empty: a choice, *choice* the one first chosen
        int                   choice = 0;
    };

    SpoolForm(wxWindow *parent, const wxString &title, const wxString &intro, const std::vector<Field> &fields, const wxString &ok_label)
        : DPIDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    {
        using NIALook::Role;
        const int em = wxGetApp().em_unit();
        SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
        auto *root = new wxBoxSizer(wxVERTICAL);
        const int pad = FromDIP(NIALook::kPad);
        if (!intro.empty())
            root->Add(NIALook::text(this, intro, Role::Body, 760), 0, wxLEFT | wxRIGHT | wxTOP, pad);
        // The fields sit in one card.
        StaticBox *fields_card = NIALook::card(this);
        auto *grid = new wxFlexGridSizer(2, FromDIP(NIALook::kGap), FromDIP(NIALook::kPad));
        grid->AddGrowableCol(1, 1);
        for (const Field &field : fields) {
            grid->Add(NIALook::text(fields_card, field.label, Role::Body), 0, wxALIGN_CENTER_VERTICAL);
            if (field.choices.empty()) {
                auto *input = new ::TextInput(fields_card, field.value, "", "", wxDefaultPosition, wxSize(28 * em, -1));
                m_inputs.push_back(input);
                m_choices.push_back(nullptr);
                grid->Add(input, 1, wxEXPAND);
            } else {
                auto *choice = new ::ComboBox(fields_card, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(28 * em, -1), 0, nullptr, wxCB_READONLY);
                for (const wxString &entry : field.choices)
                    choice->Append(entry);
                choice->SetSelection(field.choice);
                m_inputs.push_back(nullptr);
                m_choices.push_back(choice);
                grid->Add(choice, 1, wxEXPAND);
            }
        }
        NIALook::body(fields_card)->Add(grid, 1, wxEXPAND);
        root->Add(fields_card, 0, wxALL | wxEXPAND, pad);
        auto *buttons = new DialogButtons(this, {"OK", "Cancel"});
        buttons->GetOK()->SetLabel(ok_label);
        buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        root->Add(buttons, 0, wxEXPAND);
        SetSizerAndFit(root);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
        NIALook::retheme(this);
        if (!m_inputs.empty() && m_inputs.front() != nullptr)
            m_inputs.front()->GetTextCtrl()->SetFocus();
    }

    std::string text(size_t field) const
    {
        return field < m_inputs.size() && m_inputs[field] != nullptr ? into_u8(m_inputs[field]->GetTextCtrl()->GetValue().Trim().Trim(false)) : std::string();
    }
    int choice(size_t field) const { return field < m_choices.size() && m_choices[field] != nullptr ? m_choices[field]->GetSelection() : -1; }

protected:
    void on_sys_color_changed() override { NIALook::retheme(this); }
    void on_dpi_changed(const wxRect &) override
    {
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

private:
    std::vector<::TextInput *> m_inputs;
    std::vector<::ComboBox *>  m_choices;
};

// A number of grams as a person types it ("870", "870 g", "870,5"); nothing when it is not one.
std::optional<double> grams_typed(std::string text)
{
    boost::replace_all(text, ",", ".");
    boost::ierase_all(text, "g");
    boost::trim(text);
    try {
        size_t       used  = 0;
        const double value = std::stod(text, &used);
        if (used != text.size() || !(value >= 0.) || value > 100000.)
            return std::nullopt;
        return value;
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

// Reads the inventory, lets *change* edit it and writes it back. A file that cannot be read is never written
// over: the person is told instead.
bool change_inventory(wxWindow *parent, const std::function<bool(Spools::Inventory &)> &change)
{
    switch (Spools::change(Spools::inventory_path(), change)) {
    case Spools::Changed::Saved: return true;
    case Spools::Changed::NotChanged: return false;
    case Spools::Changed::Damaged:
        MessageDialog(parent,
                      format_wxstr(_L("The spool list could not be read, so nothing was changed:\n%1%\n\nMove that file away to start a new list."),
                                   from_u8(Spools::inventory_path())),
                      _L("Spools"), wxOK | wxICON_WARNING).ShowModal();
        return false;
    case Spools::Changed::NotSaved: break;
    }
    MessageDialog(parent, _L("The spool list could not be saved."), _L("Spools"), wxOK | wxICON_WARNING).ShowModal();
    return false;
}

// A square of the spool's colour.
class ColourChip final : public wxPanel
{
public:
    ColourChip(wxWindow *parent, const std::string &colour) : wxPanel(parent, wxID_ANY, wxDefaultPosition, parent->FromDIP(wxSize(22, 22)))
    {
        SetMinSize(parent->FromDIP(wxSize(22, 22)));
        m_colour = wxColour(from_u8(colour));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, [this](wxPaintEvent &) {
            wxPaintDC dc(this);
            const bool dark = wxGetApp().dark_mode();
            dc.SetBackground(wxBrush(NIATheme::surface_raised(dark))); // the card it sits on
            dc.Clear();
            dc.SetPen(wxPen(NIATheme::line(dark)));
            dc.SetBrush(m_colour.IsOk() ? wxBrush(m_colour) : *wxTRANSPARENT_BRUSH);
            dc.DrawRoundedRectangle(wxRect(GetClientSize()).Deflate(FromDIP(1)), FromDIP(4));
        });
    }

private:
    wxColour m_colour;
};

} // namespace

SpoolsPanel::SpoolsPanel(wxWindow *parent) : wxScrolledWindow(parent, wxID_ANY)
{
    SetScrollRate(0, FromDIP(12));
    auto *outer = new wxBoxSizer(wxVERTICAL);
    // What the list is, then its two buttons on a row that wraps on a narrow window.
    auto *head  = new wxBoxSizer(wxVERTICAL);
    m_empty     = NIALook::text(this, wxEmptyString, NIALook::Role::Note);
    head->Add(m_empty, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    auto *head_buttons = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    const auto button = [&](const wxString &label, const wxString &help, void (SpoolsPanel::*act)()) {
        auto *made = NIALook::button(this, label);
        made->SetToolTip(help);
        made->Bind(wxEVT_BUTTON, [this, act](wxCommandEvent &) {
            // Not on the stack of the click: the forms are modal and the list is rebuilt.
            wxGetApp().CallAfter([self = wxWeakRef<SpoolsPanel>(this), act] {
                if (self && !wxGetApp().is_closing())
                    (self.get()->*act)();
            });
        });
        head_buttons->Add(made, 0, wxRIGHT | wxBOTTOM, FromDIP(NIALook::kGap));
    };
    button(_L("Add from the printer"), _L("Reads what is loaded in the printer shown on this tab (read requests only) and offers a spool for each loaded slot that has none recorded."),
           &SpoolsPanel::add_from_printer);
    button(_L("Add spool"), _L("Adds a spool you describe yourself."), &SpoolsPanel::add_by_hand);
    head->Add(head_buttons, 0, wxEXPAND);
    outer->Add(head, 0, wxEXPAND | wxALL, FromDIP(NIALook::kPad));
    m_rows = new wxBoxSizer(wxVERTICAL);
    outer->Add(m_rows, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(NIALook::kPad));
    SetSizer(outer);
    on_sys_color_changed();
    // The cards' text wraps to the room the panel has: built again when that room changes by more than a little.
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) {
        e.Skip();
        // One rebuild queued at a time, and only if the room still differs when it runs (several size events come
        // while the tab is shown and laid out).
        if (m_rebuild_queued || std::abs(text_room() - m_built_room) < 24)
            return;
        m_rebuild_queued = true;
        CallAfter([this] {
            m_rebuild_queued = false;
            if (std::abs(text_room() - m_built_room) >= 24)
                rebuild();
        });
    });
}

int SpoolsPanel::text_room() const
{
    // The panel less its padding, the card's padding, the colour chip and the amount column.
    const int width = ToDIP(GetClientSize().GetWidth());
    return std::clamp(width - 2 * NIALook::kPad - 2 * NIALook::kPad - (22 + NIALook::kPad) - (150 + NIALook::kPad), 240, 640);
}

void SpoolsPanel::set_active(bool active)
{
    if (active)
        rebuild();
}

void SpoolsPanel::on_sys_color_changed()
{
    // rebuild() ends with NIALook::retheme(), which sets the panel's colours and those of every piece in it.
    rebuild();
}

void SpoolsPanel::rebuild()
{
    bool                    damaged  = false;
    const Spools::Inventory inventory = Spools::Inventory::load(Spools::inventory_path(), &damaged);
    Freeze();
    m_rows->Clear(true);
    m_built_room   = text_room();
    const int room = m_built_room;
    size_t listed = 0;
    for (const Spools::Spool &spool : inventory.spools()) {
        if (spool.archived)
            continue;
        ++listed;
        // One raised card per spool: its colour, what it is and where, how much is left, and what can be done with it.
        StaticBox *row  = NIALook::card(this);
        auto      *line = new wxBoxSizer(wxHORIZONTAL);
        line->Add(new ColourChip(row, spool.color), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(NIALook::kPad));
        auto *text = new wxBoxSizer(wxVERTICAL);
        // Wrapped at a fixed width, so a long line does not widen the card.
        const auto add_text = [&](const wxString &label, NIALook::Role role) {
            text->Add(NIALook::text(row, label, role, room), 0, wxTOP, FromDIP(NIALook::kSmall));
        };
        // TRN %1% is the app's number for a spool, %2% the spool's name.
        add_text(format_wxstr(_L("Spool %1% · %2%"), spool.number, from_u8(spool.name.empty() ? spool.material : spool.name)), NIALook::Role::Heading);
        wxString what = from_u8(spool.material);
        if (!spool.vendor.empty() && !boost::icontains(spool.name, spool.vendor))
            what = from_u8(spool.vendor) + (what.empty() ? wxString() : " " + what);
        what += (what.empty() ? wxString() : wxString::FromUTF8(" · ")) + where(spool.location);
        add_text(what, NIALook::Role::Note);
        if (const Spools::Drying *session = Spools::drying_now(spool))
            // TRN %1% is a date and time.
            add_text(format_wxstr(_L("Drying since %1%"), when(session->start_ms)) + (session->place.empty() ? wxString() : " (" + from_u8(session->place) + ")"),
                     NIALook::Role::Warn);
        else if (!spool.drying.empty())
            add_text(format_wxstr(_L("Last dried until %1%"), when(spool.drying.back().end_ms)), NIALook::Role::Note);
        // How long it lasts at the rate the jobs sent from this app took from it lately (NIA A5), saying over which
        // time: the last 30 days, or since the spool was added when that is later.
        if (const auto forecast = nia_notice_on(NIANotices::Kind::SpoolForecast) ? NIANotices::spool_forecast(spool, U1Jobs::now_ms()) :
                                                                                      std::nullopt) {
            const int  days  = int(std::floor(forecast->days_left));
            const int  weeks = days / 7;
            const bool added = forecast->since_added;
            wxString   said;
            if (forecast->days_left < 1.)
                said = added ? _L("Less than a day left at this rate (prints from this app since the spool was added).") :
                               _L("Less than a day left at this rate (prints from this app over the last 30 days).");
            else if (days < 2)
                said = added ? _L("About a day left at this rate (prints from this app since the spool was added).") :
                               _L("About a day left at this rate (prints from this app over the last 30 days).");
            else if (days < 14)
                said = format_wxstr(added ? _L_PLURAL("About %1% day left at this rate (prints from this app since the spool was added).",
                                                      "About %1% days left at this rate (prints from this app since the spool was added).", days) :
                                            _L_PLURAL("About %1% day left at this rate (prints from this app over the last 30 days).",
                                                      "About %1% days left at this rate (prints from this app over the last 30 days).", days),
                                    days);
            else if (weeks <= 8)
                said = format_wxstr(added ? _L_PLURAL("About %1% week left at this rate (prints from this app since the spool was added).",
                                                      "About %1% weeks left at this rate (prints from this app since the spool was added).", weeks) :
                                            _L_PLURAL("About %1% week left at this rate (prints from this app over the last 30 days).",
                                                      "About %1% weeks left at this rate (prints from this app over the last 30 days).", weeks),
                                    weeks);
            else
                said = added ? _L("More than two months left at this rate (prints from this app since the spool was added).") :
                               _L("More than two months left at this rate (prints from this app over the last 30 days).");
            add_text(said, NIALook::Role::Note);
        }
        line->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(NIALook::kPad));

        const Spools::Remaining left     = Spools::remaining(spool);
        auto                   *left_col = new wxBoxSizer(wxVERTICAL);
        // What is left is the figure of the card; one at or below nothing is said as a failure.
        const wxString amount_text = (left.measured ? wxString() : wxString::FromUTF8("≈ ")) + grams(left.grams);
        auto          *amount      = NIALook::text(row, amount_text, left.grams <= 0. ? NIALook::Role::Danger : NIALook::Role::Figure);
        // What kind of figure it is, always said: a weighing, or an estimate from the jobs sent from this app and,
        // for a spool added from a printer that counts what it feeds, from that printer's count when it was added.
        const bool counted = std::any_of(spool.uses.begin(), spool.uses.end(), [](const Spools::Use &use) { return use.job_id.empty() && use.grams > 0.; });
        auto *kind = NIALook::text(row, left.measured ? format_wxstr(_L("weighed %1%"), when(spool.weighings.back().at_ms)) :
                                                         !spool.weighings.empty() ? _L("estimated since the last weighing") :
                                                         counted ? _L("estimated from the printer's count and jobs") : _L("estimated from jobs"),
                                   NIALook::Role::Note, 150);
        left_col->Add(amount, 0, wxALIGN_RIGHT);
        left_col->Add(kind, 0, wxALIGN_RIGHT | wxTOP, FromDIP(NIALook::kSmall));
        line->Add(left_col, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(NIALook::kPad));

        const int  number     = spool.number;
        // The actions under the text, on a row that wraps on a narrow window.
        auto      *actions    = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        const auto add_button = [&](const wxString &label, const wxString &help, void (SpoolsPanel::*act)(int)) {
            auto *made = NIALook::button(row, label);
            made->SetToolTip(help);
            made->Bind(wxEVT_BUTTON, [this, act, number](wxCommandEvent &) {
                wxGetApp().CallAfter([self = wxWeakRef<SpoolsPanel>(this), act, number] {
                    if (self && !wxGetApp().is_closing())
                        (self.get()->*act)(number);
                });
            });
            actions->Add(made, 0, wxRIGHT | wxTOP, FromDIP(NIALook::kGap));
        };
        add_button(_L("Weigh"), _L("Records what is left on the spool by your own weighing. It replaces the estimate."), &SpoolsPanel::weigh);
        add_button(_L("Move"), _L("Records where the spool is now: storage, a dryer, or a printer's slot."), &SpoolsPanel::move);
        add_button(Spools::drying_now(spool) != nullptr ? _L("End drying") : _L("Dry"),
                   _L("Records a drying session. It is a note of when and where; the app does not control a dryer and does not say the filament is dry."),
                   &SpoolsPanel::dry);
        add_button(_L("Archive"), _L("Takes the spool off this list (used up, given away). Its record is kept."), &SpoolsPanel::archive);
        NIALook::body(row)->Add(line, 0, wxEXPAND);
        NIALook::body(row)->Add(actions, 0, wxEXPAND | wxLEFT, FromDIP(22 + NIALook::kPad)); // under the text
        m_rows->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    }
    m_empty->SetLabel(damaged      ? _L("The spool list could not be read. Nothing is changed until that file is moved away.") :
                      listed == 0  ? _L("No spools yet. Add one yourself, or from what is loaded in the printer shown on this tab.") :
                                     _L("Your spools. What is left is an estimate until you weigh a spool: from the jobs sent from this app and, for a spool added from a printer, from what that printer reported. None of this stops a print."));
    m_empty->Wrap(FromDIP(std::clamp(ToDIP(GetClientSize().GetWidth()) - 2 * NIALook::kPad, 240, 760))); // the panel's width
    BOOST_LOG_TRIVIAL(warning) << "Spools: " << listed << " listed";
    wxGetApp().UpdateDarkUIWin(this);
    NIALook::retheme(this);
    Thaw();
    FitInside();
    Layout();
}

void SpoolsPanel::add_by_hand()
{
    SpoolForm form(wxGetApp().mainframe, _L("Add spool"), _L("Describe the spool. The app gives it a number of its own."),
                   {{_L("Name"), wxEmptyString, {}, 0},
                    {_L("Brand"), wxEmptyString, {}, 0},
                    {_L("Material"), "PLA", {}, 0},
                    {_L("Color (#RRGGBB)"), wxEmptyString, {}, 0},
                    {_L("Filament on it (g)"), "1000", {}, 0}},
                   _L("Add"));
    // The form is the main frame's; this panel may be gone by the time it closes.
    const wxWeakRef<SpoolsPanel> self(this);
    if (form.ShowModal() != wxID_OK || !self)
        return;
    const std::optional<double> initial = grams_typed(form.text(4));
    std::string                 colour  = form.text(3);
    if (!colour.empty() && colour.front() != '#')
        colour = "#" + colour;
    if (form.text(2).empty() || !initial || (!colour.empty() && !wxColour(from_u8(colour)).IsOk())) {
        MessageDialog(this, _L("A spool needs a material and an amount in grams; a color, when given, is written like #D93B90. Nothing was added."), _L("Spools"),
                      wxOK | wxICON_WARNING).ShowModal();
        return;
    }
    Spools::Spool spool;
    spool.vendor    = form.text(1);
    spool.material  = form.text(2);
    spool.name      = form.text(0).empty() ? (spool.vendor.empty() ? spool.material : spool.vendor + " " + spool.material) : form.text(0);
    spool.color     = colour;
    spool.initial_g = *initial;
    if (change_inventory(this, [&](Spools::Inventory &inventory) { return inventory.add(spool, U1Jobs::now_ms()) > 0; }))
        rebuild();
}

void SpoolsPanel::add_from_printer()
{
    const std::string host = viewed_printer_lan_host();
    if (host.empty()) {
        MessageDialog(this, _L("The printer shown on this tab has no address, so it cannot be read."), _L("Spools"), wxOK | wxICON_WARNING).ShowModal();
        return;
    }
    // What the printer reports per slot: a Snapmaker U1's toolheads, or the slots of a filament changer.
    struct Loaded
    {
        int         slot = 0;
        std::string vendor, material, colour, tag;
        double      full_g = 0.; ///< what the spool held when new, by its tag or the printer; 0 when not reported
        double      left_g = 0.; ///< what the printer counts as left on it; 0 when not reported
    };
    std::vector<Loaded> loaded;
    wxString            error;
    {
        wxBusyCursor wait;
        if (const auto report = U1LanPrintHost::query_filament_report(host, error)) {
            const std::vector<U1ReportedFilament> slots = parse_u1_filament_report(*report);
            for (size_t i = 0; i < slots.size(); ++i)
                if (slots[i].present)
                    loaded.push_back({int(i), slots[i].vendor, slots[i].type + (slots[i].sub_type.empty() ? "" : " " + slots[i].sub_type), slots[i].color, slots[i].tag_id,
                                      slots[i].tag_weight_g, 0.});
        } else {
            std::string base;
            if (const auto state = U1LanPrintHost::query_afc_printer(host, base, error)) {
                std::vector<std::string>      tags;
                std::vector<AfcLanes::Weight> weights;
                U1LanPrintHost::query_afc_brands(base, &tags, &weights);
                for (size_t i = 0; i < state->toolheads.size(); ++i)
                    if (state->toolheads[i].present)
                        loaded.push_back({int(i), state->toolheads[i].vendor, state->toolheads[i].type, state->toolheads[i].color,
                                          i < tags.size() ? SpoolTags::normalized(tags[i]) : std::string(), i < weights.size() ? weights[i].initial_g : 0.,
                                          i < weights.size() ? weights[i].left_g : 0.});
            }
        }
    }
    if (loaded.empty()) {
        MessageDialog(this, format_wxstr(_L("The printer at %1% did not report any loaded filament.\n\n%2%"), from_u8(host), error), _L("Spools"),
                      wxOK | wxICON_WARNING).ShowModal();
        return;
    }
    const std::string key = U1Jobs::printer_key(host);
    bool              damaged = false;
    const Spools::Inventory now = Spools::Inventory::load(Spools::inventory_path(), &damaged);
    std::vector<Loaded>     to_add;
    wxString                list;
    for (const Loaded &slot : loaded) {
        const bool taken = std::any_of(now.spools().begin(), now.spools().end(), [&](const Spools::Spool &spool) {
            return !spool.archived && spool.location.kind == Spools::Location::Kind::Printer && spool.location.slot == slot.slot &&
                   U1Jobs::same_printer(U1Jobs::printer_key(spool.location.place), key);
        });
        if (taken)
            continue;
        to_add.push_back(slot);
        const wxString what = from_u8(boost::trim_copy(slot.vendor + " " + slot.material));
        // Where each figure comes from is said: the printer's own count, the tag, or nothing reported.
        if (slot.left_g > 0. && (slot.full_g <= 0. || slot.left_g < slot.full_g))
            // TRN %1% is a slot number, %2% a brand and material such as "Snapmaker PLA", %3% a weight such as "742 g".
            list += "\n" + format_wxstr(_L("Slot %1%: %2%, %3% left by the printer's own count"), slot.slot + 1, what, grams(slot.left_g));
        else if (slot.full_g > 0.)
            // TRN %1% is a slot number, %2% a brand and material, %3% a weight such as "1000 g".
            list += "\n" + format_wxstr(_L("Slot %1%: %2%, %3% when new by the printer's report"), slot.slot + 1, what, grams(slot.full_g));
        else
            // TRN %1% is a slot number, %2% a brand and material, %3% a weight such as "1000 g".
            list += "\n" + format_wxstr(_L("Slot %1%: %2%, no weight reported, taken as %3%"), slot.slot + 1, what, grams(SpoolJobs::ASSUMED_FULL_G));
    }
    if (to_add.empty()) {
        MessageDialog(this, _L("Every loaded slot of this printer already has a spool recorded."), _L("Spools"), wxOK | wxICON_INFORMATION).ShowModal();
        return;
    }
    if (MessageDialog(this,
                      _L("Add a spool for each of these slots, as the printer reports them?") + "\n" + list + "\n\n" +
                          _L("These figures are estimates; weigh a spool to correct one. Nothing is sent to the printer."),
                      _L("Spools"), wxYES_NO | wxYES_DEFAULT | wxICON_QUESTION).ShowModal() != wxID_YES)
        return;
    if (change_inventory(this, [&](Spools::Inventory &inventory) {
            for (const Loaded &slot : to_add) {
                Spools::Spool spool;
                spool.vendor    = slot.vendor;
                spool.material  = slot.material;
                spool.name      = boost::trim_copy(slot.vendor + " " + slot.material);
                spool.color     = slot.colour;
                SpoolJobs::set_reported_weight(spool, slot.full_g, slot.left_g, U1Jobs::now_ms());
                // A product number names the product, not this one spool: it is not kept as the spool's tag.
                if (!slot.tag.empty() && !boost::starts_with(slot.tag, "SKU"))
                    spool.tags.push_back(slot.tag);
                spool.location = Spools::Location{Spools::Location::Kind::Printer, key, slot.slot};
                inventory.add(spool, U1Jobs::now_ms());
            }
            return true;
        }))
        rebuild();
}

void SpoolsPanel::weigh(int number)
{
    SpoolForm form(wxGetApp().mainframe, _L("Weigh spool"),
                   _L("Type how much filament is left on the spool, in grams: what the scale shows less the weight of the empty spool."),
                   {{_L("Filament left (g)"), wxEmptyString, {}, 0}}, _L("Record"));
    // The form is the main frame's; this panel may be gone by the time it closes.
    const wxWeakRef<SpoolsPanel> self(this);
    if (form.ShowModal() != wxID_OK || !self)
        return;
    const std::optional<double> left = grams_typed(form.text(0));
    if (!left) {
        MessageDialog(this, _L("That is not an amount in grams. Nothing was recorded."), _L("Spools"), wxOK | wxICON_WARNING).ShowModal();
        return;
    }
    if (change_inventory(this, [&](Spools::Inventory &inventory) { return inventory.weigh(number, *left, U1Jobs::now_ms()); }))
        rebuild();
}

void SpoolsPanel::move(int number)
{
    const std::vector<KnownPrinter> printers = known_printers();
    std::vector<wxString>           places   = {_L("Storage"), _L("A dryer")};
    for (const KnownPrinter &printer : printers)
        // TRN %1% is a printer's name.
        places.push_back(format_wxstr(_L("Printer: %1%"), from_u8(printer.name)));
    SpoolForm form(wxGetApp().mainframe, _L("Move spool"),
                   // TRN %1% is the highest slot number.
                   format_wxstr(_L("Say where the spool is now. For storage or a dryer, name the place in your own words. For a printer, type the slot number (1 to %1%)."),
                                U1PrintTask::PHYSICAL_EXTRUDER_COUNT),
                   {{_L("Where"), wxEmptyString, places, 0}, {_L("Place, or slot number"), wxEmptyString, {}, 0}}, _L("Move"));
    // The form is the main frame's; this panel may be gone by the time it closes.
    const wxWeakRef<SpoolsPanel> self(this);
    if (form.ShowModal() != wxID_OK || !self)
        return;
    const int        chosen = form.choice(0);
    Spools::Location to;
    if (chosen >= 2 && size_t(chosen - 2) < printers.size()) {
        int slot = 0;
        try {
            slot = std::stoi(form.text(1));
        } catch (const std::exception &) {
        }
        if (slot < 1 || slot > U1PrintTask::PHYSICAL_EXTRUDER_COUNT) {
            MessageDialog(this, format_wxstr(_L("For a printer, type the slot number, 1 to %1%. The spool was not moved."), U1PrintTask::PHYSICAL_EXTRUDER_COUNT), _L("Spools"),
                          wxOK | wxICON_WARNING).ShowModal();
            return;
        }
        to = Spools::Location{Spools::Location::Kind::Printer, printers[size_t(chosen - 2)].key, slot - 1};
    } else
        to = Spools::Location{chosen == 1 ? Spools::Location::Kind::Dryer : Spools::Location::Kind::Storage, form.text(1), -1};
    int displaced = 0;
    if (!change_inventory(this, [&](Spools::Inventory &inventory) {
            if (inventory.find(number) == nullptr)
                return false;
            displaced = inventory.move(number, to);
            return true;
        }))
        return;
    rebuild();
    if (displaced != 0)
        // TRN %1% is the app's number for a spool.
        MessageDialog(this, format_wxstr(_L("Spool %1% was recorded in that slot and is now in storage."), displaced), _L("Spools"), wxOK | wxICON_INFORMATION).ShowModal();
}

void SpoolsPanel::dry(int number)
{
    bool                    damaged = false;
    const Spools::Inventory now     = Spools::Inventory::load(Spools::inventory_path(), &damaged);
    const Spools::Spool    *spool   = now.find(number);
    if (damaged || spool == nullptr)
        return rebuild();
    const bool ending = Spools::drying_now(*spool) != nullptr;
    SpoolForm  form(wxGetApp().mainframe, ending ? _L("End drying") : _L("Start drying"),
                    ending ? _L("Ends the drying session and keeps a note with it. This records that the spool was in a dryer, not that the filament is dry.") :
                             _L("Starts a drying session for this spool. The app does not control a dryer."),
                    {{ending ? _L("Notes") : _L("Dryer or position"), wxEmptyString, {}, 0}}, ending ? _L("End") : _L("Start"));
    // The form is the main frame's; this panel may be gone by the time it closes.
    const wxWeakRef<SpoolsPanel> self(this);
    if (form.ShowModal() != wxID_OK || !self)
        return;
    if (change_inventory(this, [&](Spools::Inventory &inventory) {
            return ending ? inventory.end_drying(number, form.text(0), U1Jobs::now_ms()) : inventory.start_drying(number, form.text(0), U1Jobs::now_ms());
        }))
        rebuild();
}

void SpoolsPanel::archive(int number)
{
    // TRN %1% is the app's number for a spool.
    if (MessageDialog(this, format_wxstr(_L("Take spool %1% off the list? Its record is kept."), number), _L("Spools"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION)
            .ShowModal() != wxID_YES)
        return;
    if (change_inventory(this, [&](Spools::Inventory &inventory) {
            Spools::Spool *spool = inventory.find(number);
            if (spool == nullptr)
                return false;
            spool->archived = true;
            return true;
        }))
        rebuild();
}

} // namespace Slic3r::GUI
