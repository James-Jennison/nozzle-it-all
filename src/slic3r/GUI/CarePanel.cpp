#include "slic3r/Utils/U1ApiKeys.hpp"
#include "CarePanel.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_Utils.hpp"
#include "I18N.hpp"
#include "MsgDialog.hpp"
#include "NIALook.hpp"
#include "NIATheme.hpp"
#include "NativePrinterPanel.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/SpinInput.hpp"
#include "Widgets/StaticBox.hpp"
#include "Widgets/TextInput.hpp"
#include "format.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/Utils/CalibrationJournal.hpp"
#include "libslic3r/DeviceWorkspaceState.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/PrinterCare.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

#include <nlohmann/json.hpp>

#include <wx/datectrl.h>
#include <wx/dateevt.h>
#include <wx/datetime.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/utils.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r::GUI {

namespace {

namespace PC = PrinterCare;

/// The host part of a preset's print_host when it is a LAN address, as resolve_printer_lan_host() gives it.
std::string lan_host_of(const std::string &address)
{
    std::string host = address;
    if (const auto scheme = host.find("://"); scheme != std::string::npos)
        host = host.substr(scheme + 3);
    if (const auto slash = host.find('/'); slash != std::string::npos)
        host = host.substr(0, slash);
    return DeviceWorkspaceState::lan_host_from_address(host).empty() ? std::string() : host;
}

/// The printer preset and model saved for *host*: the selected printer's first, as the Printers side lists them.
std::pair<std::string, std::string> preset_and_model(const std::string &host)
{
    const PresetBundle *bundle = wxGetApp().preset_bundle;
    if (bundle == nullptr || host.empty())
        return {};
    const auto of = [&](const Preset &preset) -> std::pair<std::string, std::string> {
        const DynamicPrintConfig &c = preset.config;
        if (!c.has("print_host") || lan_host_of(c.opt_string("print_host")) != host)
            return {};
        return {preset.name, c.has("printer_model") ? c.opt_string("printer_model") : std::string()};
    };
    if (auto found = of(bundle->printers.get_edited_preset()); !found.first.empty())
        return found;
    for (const Preset &preset : bundle->printers)
        if (preset.is_visible && !preset.is_default)
            if (auto found = of(preset); !found.first.empty())
                return found;
    return {};
}

std::string record_file(const std::string &host) { return PC::record_path(data_dir(), U1Jobs::printer_key(host)); }

/// Reads the record at *path* to change it. A damaged one is first moved aside, never overwritten, and *aside* names
/// where it went; false (and the user told) when it could not be.
bool load_for_change(wxWindow *parent, const std::string &path, PC::Record &record, std::string &aside)
{
    bool damaged = false;
    record       = PC::Record::load(path, &damaged);
    aside.clear();
    if (damaged) {
        aside = PC::Record::set_aside(path, (long long) std::time(nullptr));
        if (aside.empty()) {
            show_error(parent, _L("This printer's care record could not be read, and it could not be moved aside to keep it. Nothing was changed."));
            return false;
        }
    }
    return true;
}

/// Saves *record* to *path*, or tells the user it could not, naming where an unreadable earlier record was kept.
void save_or_say(wxWindow *parent, const PC::Record &record, const std::string &path, const std::string &aside)
{
    if (record.save(path))
        return;
    show_error(parent, aside.empty() ? _L("The care record could not be saved.") :
                                       format_wxstr(_L("The care record could not be saved. The unreadable earlier record is kept as %1%."),
                                                    from_path(aside)));
}

wxString day(long long when) { return when > 0 ? wxDateTime(time_t(when)).Format("%Y-%m-%d") : wxString(); }

wxString interval_words(const PC::Item &item)
{
    if (item.source == PC::Source::Maker)
        return from_u8(item.interval_text);
    if (item.every_hours > 0)
        // TRN %1% is a number of hours the printer spent printing.
        return format_wxstr(_L_PLURAL("Every %1% print hour", "Every %1% print hours", item.every_hours), item.every_hours);
    if (item.every_days > 0)
        return format_wxstr(_L_PLURAL("Every %1% day", "Every %1% days", item.every_days), item.every_days);
    return _L("No schedule");
}

wxString state_words(const PC::Item &item, const PC::Status &st)
{
    // Calendar days between today and the due date, in local time: due at noon tomorrow is "in 1 day", not 0.
    const wxDateTime due  = wxDateTime(time_t(wxDateTime::Now().GetTicks() + st.seconds_left)).GetDateOnly();
    // Signed: negative when the due date is past. Rounded: a DST day is 23 or 25 hours.
    const long long ahead = std::llround(due.GetJDN() - wxDateTime::Today().GetJDN());
    const long long days  = std::llabs(ahead);
    switch (st.state) {
    case PC::State::NotRecorded: return _L("Not recorded yet: mark it done the next time, or on the day it was last done.");
    case PC::State::NoSchedule: return _L("No schedule");
    case PC::State::Overdue:
        if (st.by_hours)
            // TRN %1% is a number of print hours.
            return format_wxstr(_L("Overdue: %1% print hours since (your schedule)."), int(std::floor(st.hours_since)));
        // Overdue means the due moment has passed, so its date is today or earlier.
        return ahead >= 0 ? _L("Overdue: it was due earlier today.") :
                            format_wxstr(_L_PLURAL("Overdue by %1% day.", "Overdue by %1% days.", days), days);
    case PC::State::DueSoon:
        if (st.by_hours)
            return format_wxstr(_L("Due soon: %1% of %2% print hours."), int(std::floor(st.hours_since)), item.every_hours);
        return ahead <= 0 ? _L("Due today.") : format_wxstr(_L_PLURAL("Due in %1% day.", "Due in %1% days.", days), days);
    case PC::State::Ok:
        if (item.every_days > 0)
            return ahead <= 0 ? _L("Due today.") : format_wxstr(_L_PLURAL("Due in %1% day.", "Due in %1% days.", days), days);
        return format_wxstr(_L("%1% of %2% print hours."), int(std::floor(std::max(0., st.hours_since))), item.every_hours);
    }
    return {};
}

/// The text role that carries a care state: danger when overdue, caution when due soon, good when fine, else muted.
NIALook::Role state_role(PC::State state)
{
    switch (state) {
    case PC::State::Overdue: return NIALook::Role::Danger;
    case PC::State::DueSoon: return NIALook::Role::Warn;
    case PC::State::Ok: return NIALook::Role::Good;
    default: return NIALook::Role::Note;
    }
}

wxString kind_words(CalibrationJournal::Kind kind)
{
    using K = CalibrationJournal::Kind;
    switch (kind) {
    case K::FlowRatio: return _L("Flow ratio");
    case K::PressureAdvance: return _L("Pressure advance");
    case K::Temperature: return _L("Temperature");
    case K::MaxVolumetricSpeed: return _L("Max volumetric speed");
    case K::Retraction: return _L("Retraction");
    case K::Cornering: return _L("Cornering");
    case K::InputShapingFreq: return _L("Input shaping frequency");
    case K::InputShapingDamp: return _L("Input shaping damping");
    case K::VFA: return _L("VFA");
    }
    return {};
}

/// When an item was done, and a note: today by default; a date in the past for work done before it was recorded.
class DoneDialog : public DPIDialog
{
public:
    DoneDialog(wxWindow *parent, const wxString &name)
        : DPIDialog(parent, wxID_ANY, _L("Mark as done"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    {
        using NIALook::Role;
        SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
        SetFont(Label::Body_14);
        const int pad = FromDIP(NIALook::kPad);
        auto *s = new wxBoxSizer(wxVERTICAL);
        s->Add(NIALook::text(this, name, Role::Heading, 320), 0, wxALL, pad);
        s->Add(NIALook::text(this, _L("Done on"), Role::Note), 0, wxLEFT | wxRIGHT, pad);
        m_date = new wxDatePickerCtrl(this, wxID_ANY, wxDateTime::Today(), wxDefaultPosition, wxDefaultSize, wxDP_DROPDOWN | wxDP_SHOWCENTURY);
        m_date->SetRange(wxDateTime(1, wxDateTime::Jan, 2015), wxDateTime::Today());
        s->Add(m_date, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, pad);
        s->Add(NIALook::text(this, _L("Note (optional)"), Role::Note), 0, wxLEFT | wxRIGHT, pad);
        m_note = new ::TextInput(this, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(320), -1));
        s->Add(m_note, 0, wxALL, pad);
        auto *btns = new DialogButtons(this, {"OK", "Cancel"});
        btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        s->Add(btns, 0, wxEXPAND);
        SetSizerAndFit(s);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
        NIALook::retheme(this);
    }
    /// The day picked, as Unix seconds: now for today, noon of that day for one in the past.
    long long when() const
    {
        const wxDateTime picked = m_date->GetValue();
        if (!picked.IsValid() || picked.IsSameDate(wxDateTime::Today()))
            return (long long) std::time(nullptr);
        wxDateTime noon = picked;
        noon.SetHour(12);
        return (long long) noon.GetTicks();
    }
    bool        today() const { return m_date->GetValue().IsSameDate(wxDateTime::Today()); }
    std::string note() const { return into_u8(m_note->GetTextCtrl()->GetValue().Trim().Trim(false)); }

protected:
    void on_sys_color_changed() override { NIALook::retheme(this); }
    void on_dpi_changed(const wxRect &) override
    {
        m_note->Rescale();
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

private:
    wxDatePickerCtrl *m_date{nullptr};
    ::TextInput      *m_note{nullptr};
};

/// A schedule of the user's own: what, and every so many days or print hours.
class ScheduleDialog : public DPIDialog
{
public:
    explicit ScheduleDialog(wxWindow *parent)
        : DPIDialog(parent, wxID_ANY, _L("Add your own schedule"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    {
        using NIALook::Role;
        SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
        SetFont(Label::Body_14);
        const int width = FromDIP(320);
        const int pad   = FromDIP(NIALook::kPad);
        auto     *s     = new wxBoxSizer(wxVERTICAL);
        s->Add(NIALook::text(this, _L("What is looked after (for example \"Nozzle\" or \"Bed\")"), Role::Note, 320), 0, wxLEFT | wxRIGHT | wxTOP, pad);
        m_name = new ::TextInput(this, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(width, -1));
        s->Add(m_name, 0, wxALL, pad);
        s->Add(NIALook::text(this, _L("What is done (optional)"), Role::Note), 0, wxLEFT | wxRIGHT, pad);
        m_action = new ::TextInput(this, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(width, -1));
        s->Add(m_action, 0, wxALL, pad);
        s->Add(NIALook::text(this, _L("Every"), Role::Note), 0, wxLEFT | wxRIGHT, pad);
        auto *every = new wxBoxSizer(wxHORIZONTAL);
        m_count     = new SpinInput(this, "30", "", wxDefaultPosition, wxSize(FromDIP(90), -1), 0, 1, PC::kEveryMax, 30);
        m_unit      = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(160), -1), 0, nullptr, wxCB_READONLY);
        m_unit->Append(_L("days"));
        m_unit->Append(_L("print hours"));
        m_unit->SetSelection(0);
        every->Add(m_count, 0, wxRIGHT, FromDIP(NIALook::kGap));
        every->Add(m_unit, 0);
        s->Add(every, 0, wxALL, pad);
        m_error = NIALook::text(this, wxEmptyString, Role::Danger);
        s->Add(m_error, 0, wxLEFT | wxRIGHT, pad);
        auto *btns = new DialogButtons(this, {"OK", "Cancel"});
        btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
            if (name().empty()) {
                m_error->SetLabel(_L("Give it a name."));
                Layout();
                return;
            }
            EndModal(wxID_OK);
        });
        btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        s->Add(btns, 0, wxEXPAND);
        SetSizerAndFit(s);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
        NIALook::retheme(this);
    }
    std::string name() const { return into_u8(m_name->GetTextCtrl()->GetValue().Trim().Trim(false)); }
    PC::Item    item() const
    {
        PC::Item i;
        i.name   = name();
        i.action = into_u8(m_action->GetTextCtrl()->GetValue().Trim().Trim(false));
        const int n = std::clamp(m_count->GetValue(), 1, PC::kEveryMax);
        (m_unit->GetSelection() == 1 ? i.every_hours : i.every_days) = n;
        return i;
    }

protected:
    void on_sys_color_changed() override { NIALook::retheme(this); }
    void on_dpi_changed(const wxRect &) override
    {
        m_name->Rescale();
        m_action->Rescale();
        m_count->Rescale();
        m_unit->Rescale();
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

private:
    ::TextInput  *m_name{nullptr};
    ::TextInput  *m_action{nullptr};
    SpinInput    *m_count{nullptr};
    ::ComboBox   *m_unit{nullptr};
    wxStaticText *m_error{nullptr};
};

} // namespace

CarePanel::CarePanel(wxWindow *parent)
    : wxScrolledWindow(parent, wxID_ANY)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_reading(std::make_shared<std::atomic<bool>>(false))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    SetScrollRate(0, FromDIP(12));
    auto *outer = new wxBoxSizer(wxVERTICAL);
    m_rows      = new wxBoxSizer(wxVERTICAL);
    outer->Add(m_rows, 0, wxEXPAND | wxALL, FromDIP(NIALook::kPad));
    SetSizer(outer);
    on_sys_color_changed();
}

CarePanel::~CarePanel()
{
    m_alive->store(false);
    m_stop->store(true);
    if (m_reader.joinable())
        m_reader.join();
}

void CarePanel::reload()
{
    m_host = viewed_printer_lan_host();
    const auto pm = preset_and_model(m_host);
    m_preset      = pm.first;
    m_model       = pm.second;
    m_total_s     = -1;
    m_total_jobs  = -1;
    rebuild();
    read_totals();
}

void CarePanel::set_active(bool active)
{
    if (active)
        reload();
}

void CarePanel::on_sys_color_changed()
{
    // rebuild() ends with NIALook::retheme(), which sets the panel's colours and those of every piece in it.
    rebuild();
}

void CarePanel::read_totals()
{
    const std::string host = m_host;
    if (host.empty() || m_reading->exchange(true))
        return;
    if (m_reader.joinable())
        m_reader.join();
    m_reader = std::thread([this, host, alive = m_alive, reading = m_reading, stop = m_stop] {
        long long total = -1;
        int       jobs  = -1;
        // "host", "host:port", "[v6]:port" or a bare IPv6 literal, as the Printer tab's monitor addresses it.
        const bool bare_v6 = std::count(host.begin(), host.end(), ':') > 1 && host.front() != '[';
        U1ApiKeys::get("http://" + (bare_v6 ? "[" + host + "]" : host) + "/server/history/totals")
            .timeout_connect(5)
            .timeout_max(5)
            .size_limit(64 * 1024) // a totals reply is a few hundred bytes
            .on_progress([stop](Http::Progress, bool &cancel) { cancel = stop->load(); })
            .on_complete([&](std::string body, unsigned) {
                const auto doc = nlohmann::json::parse(body, nullptr, false);
                if (doc.is_discarded() || !doc.is_object() || !doc.contains("result") || !doc["result"].is_object())
                    return;
                const auto &t = doc["result"].contains("job_totals") ? doc["result"]["job_totals"] : nlohmann::json();
                if (t.is_object() && t.contains("total_print_time") && t["total_print_time"].is_number() && t["total_print_time"].get<double>() >= 0. &&
                    t["total_print_time"].get<double>() < 1e12) // beyond that it is not a print time; also keeps the cast defined
                    total = (long long) t["total_print_time"].get<double>();
                // Moonraker sends the count as a number that may be a float (140.0 from a Centauri Carbon, read 2026-12-11).
                if (t.is_object() && t.contains("total_jobs") && t["total_jobs"].is_number() && t["total_jobs"].get<double>() >= 0. &&
                    t["total_jobs"].get<double>() < 1e9)
                    jobs = int(std::llround(t["total_jobs"].get<double>()));
            })
            .on_error([](std::string, std::string, unsigned) {})
            .perform_sync();
        reading->store(false);
        if (stop->load())
            return;
        wxGetApp().CallAfter([this, alive, host, total, jobs] {
            if (!alive->load() || wxGetApp().is_closing())
                return;
            if (host != m_host) { // the printer changed while this read ran: that read was refused, so read the new one now
                read_totals();
                return;
            }
            m_total_s    = total;
            m_total_jobs = jobs;
            if (total >= 0) {
                // Kept in the printer's own record, with when it was read, for the send window (PC::fresh_total). Not
                // written into a damaged record.
                bool              damaged = false;
                const std::string path    = record_file(host);
                PC::Record        record  = PC::Record::load(path, &damaged);
                if (!damaged) {
                    record.total_s  = total;
                    record.total_at = (long long) std::time(nullptr);
                    record.save(path);
                }
            }
            rebuild();
        });
    });
}

void CarePanel::rebuild()
{
    if (m_rows == nullptr)
        return;
    const bool dark = wxGetApp().dark_mode();
    Freeze();
    m_rows->Clear(true);
    using NIALook::Role;
    // A text in its role, wrapped at *wrap* DIP, added to *sizer* with *bottom* DIP under it.
    auto add_text = [&](wxWindow *parent, wxSizer *sizer, const wxString &text, Role role, int bottom = NIALook::kSmall, int wrap = 760) {
        auto *t = NIALook::text(parent, text, role, wrap);
        sizer->Add(t, 0, wxBOTTOM, FromDIP(bottom));
        return t;
    };
    // The panel's colours and every piece's, last, once the pieces exist.
    auto finish = [&]() {
        Layout();
        FitInside();
        wxGetApp().UpdateDarkUIWin(this);
        NIALook::retheme(this);
        Thaw();
    };
    if (m_host.empty()) {
        add_text(this, m_rows, _L("No printer address is set for the shown printer, so there is nothing to keep a care record for."), Role::Note);
        finish();
        return;
    }

    add_text(this, m_rows, _L("Care"), Role::Title);
    add_text(this, m_rows,
             _L("What to look after and when, as the printer's maker publishes it and as you schedule it. Overdue care is only said; "
                "it never stops a print."),
             Role::Note, NIALook::kPad);
    bool             damaged = false;
    const PC::Record record  = PC::Record::load(record_file(m_host), &damaged);
    const long long  now     = (long long) std::time(nullptr);
    // The printer's own count, read from its job history: the only figure here that is not a schedule. When it cannot
    // be read now, the one last read (at most PC::kTotalFreshS old) is used and said to be that, as the send window does.
    const long long kept  = PC::fresh_total(record, now);
    const long long total = m_total_s >= 0 ? m_total_s : kept;
    // The printer's print time: one card.
    wxBoxSizer *print_time = nullptr;
    StaticBox  *time_card  = NIALook::card(this, _L("Print time"), print_time);
    if (m_total_s >= 0)
        add_text(time_card, print_time,
                 m_total_jobs >= 0 ?
                     // TRN %1% is hours with one decimal, %2% a number of prints.
                     format_wxstr(_L("Print time the printer has recorded: %1% hours over %2% prints (from the printer's own history)."),
                                  wxString::Format("%.1f", double(m_total_s) / 3600.), m_total_jobs) :
                     // TRN %1% is hours with one decimal.
                     format_wxstr(_L("Print time the printer has recorded: %1% hours (from the printer's own history)."),
                                  wxString::Format("%.1f", double(m_total_s) / 3600.)),
                 Role::Body, 0, 520);
    else {
        if (kept >= 0)
            add_text(time_card, print_time,
                     // TRN %1% is hours with one decimal, %2% a date.
                     format_wxstr(_L("Print time the printer had recorded when last read, on %2%: %1% hours. Print hours below count from that "
                                     "(a reading is used for %3% days)."),
                                  wxString::Format("%.1f", double(kept) / 3600.), day(record.total_at), int(PC::kTotalFreshS / 86400)),
                     Role::Body, NIALook::kGap, 520);
        add_text(time_card, print_time, _L("The printer's own print time could not be read (it needs a Klipper printer's job history)."), Role::Note,
                 NIALook::kGap, 520);
        auto *again = NIALook::button(time_card, _L("Read again"));
        again->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CallAfter([this] { read_totals(); }); });
        print_time->Add(again, 0);
    }
    m_rows->Add(time_card, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kPad));

    if (damaged)
        add_text(this, m_rows, format_wxstr(_L("This printer's care record could not be read; nothing in it is shown. The file is %1%. It is kept: the first "
                                 "change made here renames it with \".damaged-\" and the time added, and starts a new record."),
                              from_path(record_file(m_host))),
                 Role::Danger, NIALook::kPad);
    // One care item: a card of its own (never a card in a card), its words on the left, its buttons at the right.
    auto add_item = [&](const PC::Item &item) {
        StaticBox  *row  = NIALook::card(this);
        wxBoxSizer *body = NIALook::body(row);
        auto *line = new wxBoxSizer(wxHORIZONTAL);
        auto *text = new wxBoxSizer(wxVERTICAL);
        add_text(row, text, from_u8(item.name), Role::Heading, NIALook::kSmall, 440);
        if (!item.action.empty())
            add_text(row, text, from_u8(item.action), Role::Body, NIALook::kSmall, 440);
        add_text(row, text,
                 interval_words(item) + wxString::FromUTF8(" · ") + (item.source == PC::Source::Maker ? _L("the maker's guidance") : _L("your schedule")),
                 Role::Note, NIALook::kSmall, 440);
        if (!item.note.empty())
            add_text(row, text, from_u8(item.note), Role::Warn, NIALook::kSmall, 440);
        const PC::Done  *last = record.last_done(item.id);
        const PC::Status st   = PC::status(item, last, now, total);
        if (last != nullptr) {
            wxString done = format_wxstr(_L("Last done %1%."), day(last->when));
            if (st.hours_since >= 0.)
                // TRN %1% is a number of hours; the figure is worked out from the printer's own job history.
                done += " " + format_wxstr(_L("%1% print hours since (from the printer's history)."), int(std::floor(st.hours_since)));
            else if (item.every_hours > 0 && last->print_s < 0)
                done += " " + _L("Print hours since are not counted: it was marked done for an earlier day, when the printer's print time "
                                 "is not known. Mark it done on the day it is done to count print hours.");
            else if (st.hours_went_back && item.every_hours > 0)
                done += " " + _L("The printer's recorded print time is now less than when this was marked done, so the print hours since "
                                 "cannot be counted. Mark it done again to count from now.");
            if (!last->note.empty())
                done += " " + from_u8(last->note);
            add_text(row, text, done, Role::Note, NIALook::kSmall, 440);
        }
        add_text(row, text, state_words(item, st), state_role(st.state), 0, 440);
        line->Add(text, 1, wxRIGHT, FromDIP(NIALook::kPad));
        auto *buttons = new wxBoxSizer(wxVERTICAL);
        auto *done    = NIALook::button(row, _L("Mark done"));
        const std::string id   = item.id;
        const wxString    name = from_u8(item.name);
        done->Bind(wxEVT_BUTTON, [this, id, name](wxCommandEvent &) {
            // Not on the stack of the click: the dialog is modal and the rows are rebuilt after it.
            CallAfter([this, id, name] { mark_done(id, name); });
        });
        buttons->Add(done, 0, wxBOTTOM, FromDIP(NIALook::kGap));
        if (item.source == PC::Source::Yours) {
            auto *remove = NIALook::button(row, _L("Remove"));
            remove->Bind(wxEVT_BUTTON, [this, id, name](wxCommandEvent &) { CallAfter([this, id, name] { remove_schedule(id, name); }); });
            buttons->Add(remove, 0);
        }
        line->Add(buttons, 0, wxALIGN_CENTER_VERTICAL);
        body->Add(line, 1, wxEXPAND);
        m_rows->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    };

    // The maker's guidance, with where it comes from.
    const std::vector<PC::Item> maker = PC::maker_items(m_model);
    if (!maker.empty()) {
        add_text(this, m_rows, _L("From the maker"), Role::Heading);
        auto *source = NIALook::text(this, format_wxstr(_L("Source: %1% (read %2%)"), from_u8(maker.front().source_title), from_u8(maker.front().source_read)),
                                     Role::Note);
        source->SetWindowStyleFlag(source->GetWindowStyleFlag() | LB_HYPERLINK);
        // Not a role-tagged text, so that retheme() leaves the link's own colour.
        source->SetName("nia:link");
        source->SetForegroundColour(NIATheme::accent(dark));
        source->SetBackgroundColour(NIATheme::surface(dark));
        const std::string url = maker.front().source_url;
        source->Bind(wxEVT_LEFT_UP, [url](wxMouseEvent &e) {
            wxLaunchDefaultBrowser(from_u8(url));
            e.Skip();
        });
        m_rows->Add(source, 0, wxBOTTOM, FromDIP(NIALook::kGap));
        for (const PC::Item &item : maker)
            add_item(item);
    } else {
        add_text(this, m_rows,
                 m_model.empty() ? _L("This printer's model is not known here, so there is no maker's guidance to show.") :
                                   format_wxstr(_L("No maintenance schedule from the maker of the %1% is known to this app."), from_u8(m_model)),
                 Role::Note, NIALook::kGap);
    }

    // The user's own schedules.
    m_rows->AddSpacer(FromDIP(NIALook::kGap));
    add_text(this, m_rows, _L("Your schedules"), Role::Heading, NIALook::kGap);
    for (const PC::Item &item : record.yours)
        add_item(item);
    auto *add = NIALook::button(this, _L("Add your own schedule"));
    add->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CallAfter([this] { add_schedule(); }); });
    m_rows->Add(add, 0, wxBOTTOM, FromDIP(NIALook::kSection));

    // Calibration: when the maker says to run it again, and the latest ones made with this printer's preset.
    wxBoxSizer *calibration = nullptr;
    StaticBox  *cal_card    = NIALook::card(this, _L("Calibration"), calibration);
    for (const std::string &note : PC::maker_calibration_notes(m_model))
        add_text(cal_card, calibration, from_u8(note), Role::Body, NIALook::kSmall, 520);
    bool                             journal_damaged = false;
    const CalibrationJournal::Journal journal = CalibrationJournal::Journal::load(CalibrationJournal::journal_path(data_dir()), &journal_damaged);
    int                              shown   = 0;
    for (auto it = journal.tests.rbegin(); it != journal.tests.rend() && shown < 5; ++it) {
        if (m_preset.empty() || it->printer_preset != m_preset)
            continue;
        wxString line = kind_words(it->kind) + wxString::FromUTF8(" · ") + from_u8(it->at);
        const auto results = journal.results_of(it->id);
        if (!results.empty())
            // TRN %1% is what a person read from a printed calibration test.
            line += wxString::FromUTF8(" · ") + format_wxstr(_L("result %1%"), from_u8(results.back()->value));
        add_text(cal_card, calibration, line, Role::Note, NIALook::kSmall, 520);
        ++shown;
    }
    if (shown == 0)
        add_text(cal_card, calibration,
                 m_preset.empty() ? _L("No calibration is recorded for this printer.") :
                                    format_wxstr(_L("No calibration test made with \"%1%\" is recorded yet."), from_u8(m_preset)),
                 Role::Note, NIALook::kSmall, 520);
    m_rows->Add(cal_card, 0, wxEXPAND);

    finish();
}

void CarePanel::mark_done(const std::string &item_id, const wxString &name)
{
    DoneDialog dlg(this, name);
    if (dlg.ShowModal() != wxID_OK)
        return;
    const std::string path = record_file(m_host);
    PC::Record        record;
    std::string       aside;
    if (!load_for_change(this, path, record, aside))
        return;
    PC::Done   done;
    done.item_id = item_id;
    done.when    = dlg.when();
    // The printer's total now applies only to work done today; for an earlier day it is not known.
    done.print_s = dlg.today() ? m_total_s : -1;
    done.note    = dlg.note();
    record.done.push_back(done);
    save_or_say(this, record, path, aside);
    rebuild();
}

void CarePanel::add_schedule()
{
    ScheduleDialog dlg(this);
    if (dlg.ShowModal() != wxID_OK)
        return;
    const std::string path = record_file(m_host);
    PC::Record        record;
    std::string       aside;
    if (!load_for_change(this, path, record, aside))
        return;
    if (record.add_yours(dlg.item()).empty()) {
        show_error(this, _L("No more schedules can be added to this printer's care record."));
        return;
    }
    save_or_say(this, record, path, aside);
    rebuild();
}

void CarePanel::remove_schedule(const std::string &id, const wxString &name)
{
    MessageDialog ask(this, format_wxstr(_L("Remove \"%1%\" and what was recorded as done for it?"), name), _L("Remove a schedule"),
                      wxYES_NO | wxICON_QUESTION);
    ask.SetButtonLabel(wxID_YES, _L("Remove"));
    ask.SetButtonLabel(wxID_NO, _L("Keep it"), true);
    if (ask.ShowModal() != wxID_YES)
        return;
    const std::string path = record_file(m_host);
    PC::Record        record;
    std::string       aside;
    if (!load_for_change(this, path, record, aside))
        return;
    record.remove_yours(id);
    save_or_say(this, record, path, aside);
    rebuild();
}

wxString care_reminder(const std::string &host)
{
    if (host.empty())
        return {};
    const auto pm = preset_and_model(host);
    bool       damaged = false;
    const PC::Record record = PC::Record::load(record_file(host), &damaged);
    if (damaged)
        return _L("This printer's care record could not be read, so what is due is not known. See the Printer tab's Care side.");
    std::vector<PC::Item> items = PC::maker_items(pm.second);
    items.insert(items.end(), record.yours.begin(), record.yours.end());
    // The printer is not asked here: print-hour schedules count from the total last read on the Care side, kept in the
    // record, when it is at most PC::kTotalFreshS old; otherwise they are left out (calendar schedules always count).
    const long long now   = (long long) std::time(nullptr);
    const long long total = PC::fresh_total(record, now);
    const PC::State worst = PC::worst(items, record, now, total);
    // A print-hour schedule that would count from a done entry, but no recent total to count with: said, so no line is
    // never read as "nothing is due".
    bool uncounted = false;
    if (total < 0)
        for (const PC::Item &item : record.yours)
            if (const PC::Done *last = record.last_done(item.id); item.every_hours > 0 && last != nullptr && last->print_s >= 0)
                uncounted = true;
    const int      fresh_days = int(PC::kTotalFreshS / 86400);
    const wxString hours_note = format_wxstr(_L_PLURAL("Print-hour schedules are not counted here: the printer's print time was not read on "
                                                       "the Care side in the last %1% day.",
                                                       "Print-hour schedules are not counted here: the printer's print time was not read on "
                                                       "the Care side in the last %1% days.",
                                                       fresh_days),
                                             fresh_days);
    if (worst != PC::State::Overdue && worst != PC::State::DueSoon)
        return uncounted ? hours_note : wxString();
    wxString names;
    for (const PC::Item &item : items) {
        const PC::State st = PC::status(item, record.last_done(item.id), now, total).state;
        if (st == PC::State::Overdue || st == PC::State::DueSoon)
            names += (names.empty() ? wxString() : wxString(", ")) + from_u8(item.name);
    }
    // TRN %1% lists care items, for example "Timing belts, Pogo pins".
    const wxString due = format_wxstr(worst == PC::State::Overdue ?
                                          _L("Care overdue on this printer: %1%. See the Printer tab's Care side; printing is not blocked.") :
                                          _L("Care due soon on this printer: %1%. See the Printer tab's Care side."),
                                      names);
    return uncounted ? due + " " + hours_note : due;
}

} // namespace Slic3r::GUI
