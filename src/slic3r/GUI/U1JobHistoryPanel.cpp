#include "U1JobHistoryPanel.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "NIATheme.hpp"
#include "NativePrinterPanel.hpp"
#include "Plater.hpp"
#include "PrintGoalDialog.hpp"
#include "SettingsAdviceDialog.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/Label.hpp"
#include "format.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/Utils/FailureDiagnosis.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>

#include <wx/datetime.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/weakref.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <functional>
#include <thread>
#include <utility>
#include <vector>

namespace Slic3r::GUI {

namespace {

constexpr int REFRESH_MS = 10000;

// Stored value, in the order the choices are listed.
const std::array<const char *, 4> VERDICTS = {"", "success", "partial", "failed"};

wxString when(long long ms)
{
    return ms > 0 ? wxDateTime(static_cast<time_t>(ms / 1000)).Format("%Y-%m-%d %H:%M") : wxString();
}

wxString machine_state(U1Jobs::State state)
{
    switch (state) {
    case U1Jobs::State::Uploading: return _L("Uploading");
    case U1Jobs::State::Verifying: return _L("Checking the uploaded file");
    case U1Jobs::State::Starting: return _L("Start sent");
    case U1Jobs::State::StartUnconfirmed: return _L("Start not confirmed");
    case U1Jobs::State::Held: return _L("Held: Start not confirmed");
    case U1Jobs::State::Printing: return _L("Printing");
    case U1Jobs::State::Uploaded: return _L("Uploaded, not started");
    case U1Jobs::State::Completed: return _L("Finished");
    case U1Jobs::State::Cancelled: return _L("Cancelled");
    case U1Jobs::State::Failed: return _L("Failed");
    case U1Jobs::State::OtherPrint: return _L("Not started: another print was running");
    }
    return {};
}

// The job's prepared file is still kept here, and the printer is not being sent to or left open by this job.
bool can_print_again(const U1Jobs::Job &job)
{
    boost::system::error_code ec;
    return job.state != U1Jobs::State::Uploading && job.state != U1Jobs::State::Verifying && !job.unresolved() &&
           boost::filesystem::exists(U1Jobs::kept_file(job), ec);
}

wxString leaf(const std::string &path) { return from_u8(boost::filesystem::path(path).filename().string()); }

// A print that has ended, well or not, can be diagnosed.
bool can_diagnose(const U1Jobs::Job &job)
{
    return job.state == U1Jobs::State::Completed || job.state == U1Jobs::State::Cancelled || job.state == U1Jobs::State::Failed;
}

// Failure diagnosis: what is known about the job, with the settings read from its kept file, shown and sent from the
// advice window; changes it proposes go to the print goals window for the plate open now.
void diagnose(wxWindow *parent, const std::string &id)
{
    const std::optional<U1Jobs::Job> found = U1Jobs::get(id);
    if (!found)
        return;
    const U1Jobs::Job &job = *found;
    FailureDiagnosis::Case c;
    c.file_name = job.origin.file_name.empty() ? boost::filesystem::path(job.remote_path).filename().string() : job.origin.file_name;
    c.reported  = job.state == U1Jobs::State::Completed ? "finished" : job.state == U1Jobs::State::Cancelled ? "cancelled" : "failed";
    c.message   = job.message;
    c.verdict   = job.assessment;
    c.progress  = job.state == U1Jobs::State::Completed ? 1. : job.progress > 0. ? job.progress : -1.;
    c.fed_part  = job.fed_part;
    if (job.started_ms > 0 && job.ended_ms > job.started_ms)
        c.minutes = (job.ended_ms - job.started_ms) / 60000;
    c.estimated_time = job.origin.estimated_time;
    DynamicPrintConfig config;
    boost::system::error_code ec;
    const boost::filesystem::path kept = U1Jobs::kept_file(job);
    c.settings_known = boost::filesystem::exists(kept, ec) && FailureDiagnosis::config_of_file(kept.string(), config);
    if (c.settings_known)
        c.plate = FailureDiagnosis::plate_of(config);
    for (size_t i = 0; i < job.origin.filaments.size(); ++i) {
        const auto &f = job.origin.filaments[i];
        if (f.used)
            c.plate.filaments.push_back("Filament " + std::to_string(i + 1) + ": " + f.name + (f.type.empty() ? "" : " (" + f.type + ")") +
                                        (f.grams > 0. ? ", " + float_to_string_decimal_point(std::round(f.grams * 10.) / 10.) + " g planned" : ""));
    }
    BOOST_LOG_TRIVIAL(info) << "Failure diagnosis: job " << job.id.substr(0, 8) << ", settings " << (c.settings_known ? "read from its file" : "not known");
    SettingsAdviceDialog dlg(parent, c.plate, {[c](const std::string &words, bool photo) {
                                 FailureDiagnosis::Case k = c;
                                 k.words                  = words;
                                 k.photo                  = photo;
                                 return FailureDiagnosis::prompt(k);
                             }});
    if (dlg.ShowModal() != wxID_OK || dlg.changes().empty())
        return;
    PrintGoalDialog goals(wxGetApp().mainframe);
    goals.take_advice(dlg.changes(), dlg.summary());
    goals.ShowModal();
}

} // namespace

U1JobHistoryPanel::U1JobHistoryPanel(wxWindow *parent)
    : wxScrolledWindow(parent, wxID_ANY)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_reading(std::make_shared<std::atomic<bool>>(false))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    SetScrollRate(0, FromDIP(12));
    auto *outer = new wxBoxSizer(wxVERTICAL);
    m_empty     = new wxStaticText(this, wxID_ANY, wxEmptyString);
    outer->Add(m_empty, 0, wxALL, FromDIP(16));
    m_rows = new wxBoxSizer(wxVERTICAL);
    outer->Add(m_rows, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));
    SetSizer(outer);
    m_timer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) {
        rebuild(false);
        read_printer_history();
    });
    on_sys_color_changed();
}

U1JobHistoryPanel::~U1JobHistoryPanel()
{
    m_alive->store(false);
    // The read is told to stop and waited for, so no thread of this panel outlives it. The request's progress
    // callback sees the flag within about a second.
    m_stop->store(true);
    if (m_reader.joinable())
        m_reader.join();
}

void U1JobHistoryPanel::read_printer_history()
{
    const std::string host = viewed_printer_lan_host();
    if (host.empty() || m_reading->exchange(true))
        return;
    if (m_reader.joinable())
        m_reader.join(); // the previous read has finished: its flag was clear
    m_reader = std::thread([host, alive = m_alive, reading = m_reading, stop = m_stop, panel = this] {
        nlohmann::json history;
        std::vector<U1Jobs::Job> fed; // stopped jobs that have just been given how much they fed
        Http::get("http://" + host + "/server/history/list?limit=50&order=desc")
            .timeout_connect(5)
            .timeout_max(5)
            .on_progress([stop](Http::Progress, bool &cancel) { cancel = stop->load(); })
            .on_complete([&history](std::string body, unsigned) {
                const auto doc = nlohmann::json::parse(body, nullptr, false);
                if (!doc.is_discarded() && doc.is_object() && doc.contains("result"))
                    history = doc["result"];
            })
            .on_error([](std::string, std::string, unsigned) {})
            .perform_sync();
        // No answer, or a printer without a job history: nothing is known and nothing is stored.
        if (history.is_object() && !stop->load()) {
            const std::vector<U1Jobs::Job> jobs = U1Jobs::history(host);
            U1Jobs::remember_external(host, U1Jobs::external_from_history(history, jobs));
            // A job whose end was recorded from the printer's live state has no times yet: the history has them,
            // and for a job that stopped before its end how much of its filament was fed. Only these are written
            // here, never an outcome.
            for (const U1Jobs::Job &job : jobs) {
                const bool stopped = job.start_sent && (job.state == U1Jobs::State::Cancelled || job.state == U1Jobs::State::Failed);
                if (job.state != U1Jobs::State::Printing && (job.started_ms == 0 || job.ended_ms == 0 || (stopped && job.fed_part < 0.)))
                    if (auto listed = U1Jobs::record_from_history(job, history)) {
                        listed->outcome.reset();
                        if (const auto written = U1Jobs::record_outcome(job.id, *listed, {}); written && stopped && job.fed_part < 0. && written->fed_part >= 0.)
                            fed.push_back(*written);
                    }
            }
        }
        // The panel joins this thread before it goes, so the application is still there for this call. The
        // rebuild itself runs on the main thread and checks again that the panel is.
        if (!stop->load())
            wxGetApp().CallAfter([alive, panel, fed] {
                if (wxGetApp().is_closing())
                    return;
                // What such a job took goes to its spools here too, as when the job watcher finds the figure: whichever
                // reads it first writes it, and the spool list keeps one use for a job however often it is told.
                if (wxGetApp().mainframe != nullptr)
                    for (const U1Jobs::Job &job : fed)
                        wxGetApp().mainframe->record_u1_job_use(job);
                if (alive->load())
                    panel->rebuild(false);
            });
        reading->store(false);
    });
}

void U1JobHistoryPanel::set_active(bool active)
{
    if (active) {
        rebuild(false);
        read_printer_history();
        m_timer.Start(REFRESH_MS);
    } else
        m_timer.Stop();
}

void U1JobHistoryPanel::reload()
{
    rebuild(true);
    if (m_timer.IsRunning())
        read_printer_history();
}

void U1JobHistoryPanel::on_sys_color_changed()
{
    SetBackgroundColour(NIATheme::background(wxGetApp().dark_mode()));
    rebuild(true);
}

void U1JobHistoryPanel::rebuild(bool force)
{
    const bool        dark = wxGetApp().dark_mode();
    const std::string host = viewed_printer_lan_host();
    const std::vector<U1Jobs::Job> jobs = host.empty() ? std::vector<U1Jobs::Job>() : U1Jobs::history(host);

    // The rows hold a control the person may be using: rebuild only when what they show changed.
    std::string shown = host + "|" + viewed_printer_name() + (dark ? "|dark" : "|light");
    for (const U1Jobs::Job &job : jobs)
        shown += "|" + job.id + ":" + U1Jobs::state_name(job.state) + ":" + job.assessment + ":" + std::to_string(job.started_ms) + ":" +
                 std::to_string(job.ended_ms) + (can_print_again(job) ? ":kept" : "");
    const std::vector<U1Jobs::Queued> waiting = host.empty() ? std::vector<U1Jobs::Queued>() : U1Jobs::queue(host);
    for (const U1Jobs::Queued &entry : waiting)
        shown += "|q" + entry.id;
    const std::vector<U1Jobs::ExternalPrint> outside = host.empty() ? std::vector<U1Jobs::ExternalPrint>() : U1Jobs::external_prints(host);
    for (const U1Jobs::ExternalPrint &print : outside)
        shown += "|x" + print.printer_job_id + ":" + print.status + ":" + print.assessment + ":" + std::to_string(print.ended_ms);
    force = force || m_rebuild_pending;
    if (!force && shown == m_shown)
        return;
    // A row whose "Your result" list is open is not destroyed under it, whoever asks: the next refresh does it.
    for (::ComboBox *verdict : m_verdicts)
        if (verdict->is_drop_down()) {
            m_rebuild_pending = m_rebuild_pending || force;
            return;
        }
    m_rebuild_pending = false;
    m_verdicts.clear();
    m_shown = shown;

    Freeze();
    m_rows->Clear(true);
    m_empty->SetForegroundColour(NIATheme::text_muted(dark));
    // A printer opened from the Printers side is named: Print again here sends to it, not to the selected one.
    if (const std::string other = viewed_printer_name(); !other.empty())
        // TRN %1% is a printer's name.
        m_empty->SetLabel(jobs.empty() && outside.empty() ?
                              format_wxstr(_L("%1% (not the printer selected for slicing): no job has been sent to it from this app yet."), from_u8(other)) :
                              format_wxstr(_L("Prints on %1% (not the printer selected for slicing), newest first. Print again sends to this printer."), from_u8(other)));
    else
        m_empty->SetLabel(host.empty() ? _L("No printer address is set for the selected printer.") :
                          jobs.empty() && outside.empty() && waiting.empty() ? _L("No job has been sent to this printer from this app yet.") :
                                                            _L("Prints on this printer, newest first."));

    std::vector<std::pair<long long, wxWindow *>> rows; // newest first once sorted
    for (const U1Jobs::Job &job : jobs) {
        auto *row = new wxPanel(this);
        row->SetBackgroundColour(NIATheme::surface(dark));
        auto *line = new wxBoxSizer(wxHORIZONTAL);
        auto *text = new wxBoxSizer(wxVERTICAL);

        auto *name = new wxStaticText(row, wxID_ANY, job.origin.file_name.empty() ? leaf(job.remote_path) : from_u8(job.origin.file_name),
                                      wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
        name->SetFont(Label::Head_14);
        name->SetForegroundColour(NIATheme::text(dark));
        text->Add(name, 0, wxEXPAND);

        // Where it came from: project, plate, and which state of the project.
        wxString origin;
        if (job.origin.plate > 0)
            // TRN %1% is a plate number.
            origin = format_wxstr(_L("Plate %1%"), job.origin.plate);
        if (!job.origin.plate_name.empty())
            origin += " (" + from_u8(job.origin.plate_name) + ")";
        if (!job.origin.project.empty()) {
            origin += (origin.empty() ? "" : wxString::FromUTF8(" · ")) + leaf(job.origin.project);
            if (job.origin.project_saved_ms > 0)
                // TRN %1% is a date and time. Follows a project file name.
                origin += ", " + format_wxstr(job.origin.project_changed ? _L("saved %1%, with later changes not saved") : _L("saved %1%"),
                                              when(job.origin.project_saved_ms));
        } else if (job.origin.plate > 0)
            origin += wxString::FromUTF8(" · ") + _L("project not saved");
        if (!job.origin.reprint_of.empty())
            // TRN %1% is a short job id. Follows the plate and project a print came from.
            origin += (origin.empty() ? "" : wxString::FromUTF8(" · ")) + format_wxstr(_L("printed again from job %1%"), job.origin.reprint_of.substr(0, 8));
        if (!origin.empty()) {
            auto *from = new wxStaticText(row, wxID_ANY, origin, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            from->SetForegroundColour(NIATheme::text_muted(dark));
            text->Add(from, 0, wxEXPAND | wxTOP, FromDIP(2));
        }

        // Times are the printer's own; the send time is this computer's and says so.
        wxString times;
        if (job.started_ms > 0 && job.ended_ms > 0)
            // TRN %1% and %2% are dates with times.
            times = format_wxstr(_L("Started %1% · ended %2% (printer's record)"), when(job.started_ms), when(job.ended_ms));
        else if (job.started_ms > 0)
            times = format_wxstr(_L("Started %1% (printer's record)"), when(job.started_ms));
        else
            times = format_wxstr(_L("Sent %1%"), when(job.created_ms));
        // TRN %1% is a short job id.
        times += wxString::FromUTF8(" · ") + format_wxstr(_L("job %1%"), job.id.substr(0, 8));
        auto *time_line = new wxStaticText(row, wxID_ANY, times);
        time_line->SetForegroundColour(NIATheme::text_muted(dark));
        text->Add(time_line, 0, wxTOP, FromDIP(2));
        line->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));

        auto *machine_col   = new wxBoxSizer(wxVERTICAL);
        auto *machine_title = new wxStaticText(row, wxID_ANY, _L("Printer reported"));
        machine_title->SetForegroundColour(NIATheme::text_muted(dark));
        auto *machine = new wxStaticText(row, wxID_ANY, machine_state(job.state));
        machine->SetFont(Label::Head_14);
        machine->SetForegroundColour(job.state == U1Jobs::State::Completed ? NIATheme::ready(dark) :
                                     job.state == U1Jobs::State::Failed || job.state == U1Jobs::State::Held || job.state == U1Jobs::State::OtherPrint ? NIATheme::danger(dark) :
                                                                                                              NIATheme::text(dark));
        machine_col->Add(machine_title);
        machine_col->Add(machine, 0, wxTOP, FromDIP(2));
        line->Add(machine_col, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));

        auto *verdict_col   = new wxBoxSizer(wxVERTICAL);
        auto *verdict_title = new wxStaticText(row, wxID_ANY, _L("Your result"));
        verdict_title->SetForegroundColour(NIATheme::text_muted(dark));
        auto *verdict = new ::ComboBox(row, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(130), -1), 0, nullptr, wxCB_READONLY);
        verdict->Append(_L("Not judged"));
        verdict->Append(_L("Success"));
        verdict->Append(_L("Partial"));
        verdict->Append(_L("Failed"));
        int selected = 0;
        for (size_t i = 0; i < VERDICTS.size(); ++i)
            if (job.assessment == VERDICTS[i])
                selected = int(i);
        verdict->SetSelection(selected);
        m_verdicts.push_back(verdict);
        const std::string id = job.id;
        verdict->Bind(wxEVT_COMBOBOX, [this, verdict, id](wxCommandEvent &event) {
            const int choice = verdict->GetSelection();
            if (choice >= 0 && choice < int(VERDICTS.size()) && !U1Jobs::set_assessment(id, VERDICTS[size_t(choice)]))
                show_error(this, _L("Your result could not be saved."));
            event.Skip();
        });
        verdict_col->Add(verdict_title);
        verdict_col->Add(verdict, 0, wxTOP, FromDIP(2));
        line->Add(verdict_col, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));

        // The same prepared file, sent as a new job after the send dialog. Without a kept file there is no button.
        if (can_print_again(job)) {
            auto *again = new ::Button(row, _L("Print again"));
            again->SetStyle(ButtonStyle::Regular, ButtonType::Window);
            again->Bind(wxEVT_BUTTON, [id](wxCommandEvent &) {
                // Not on the stack of the click: the send dialog is modal and the list may be rebuilt under it.
                wxGetApp().CallAfter([id] {
                    if (!wxGetApp().is_closing() && wxGetApp().plater() != nullptr)
                        wxGetApp().plater()->reprint_u1_job(id);
                });
            });
            line->Add(again, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));
        }
        if (can_diagnose(job)) {
            auto *diagnose_button = new ::Button(row, _L("Diagnose") + dots);
            diagnose_button->SetStyle(ButtonStyle::Regular, ButtonType::Window);
            diagnose_button->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent &) {
                // Not on the stack of the click: the window is modal and the list may be rebuilt under it.
                wxGetApp().CallAfter([weak = wxWeakRef<wxWindow>(this), id] {
                    if (!wxGetApp().is_closing() && weak)
                        diagnose(weak.get(), id);
                });
            });
            line->Add(diagnose_button, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));
        }

        row->SetSizer(line);
        rows.emplace_back(job.started_ms > 0 ? job.started_ms : job.created_ms, row);
    }

    for (const U1Jobs::ExternalPrint &print : outside) {
        auto *row = new wxPanel(this);
        row->SetBackgroundColour(NIATheme::surface(dark));
        auto *line = new wxBoxSizer(wxHORIZONTAL);
        auto *text = new wxBoxSizer(wxVERTICAL);
        auto *name = new wxStaticText(row, wxID_ANY, leaf(print.file_name), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
        name->SetFont(Label::Head_14);
        name->SetForegroundColour(NIATheme::text(dark));
        text->Add(name, 0, wxEXPAND);
        auto *from = new wxStaticText(row, wxID_ANY, _L("Not sent from this app: started at the printer or from another program."));
        from->SetForegroundColour(NIATheme::heat(dark));
        text->Add(from, 0, wxTOP, FromDIP(2));
        wxString times;
        if (print.started_ms > 0 && print.ended_ms > 0)
            times = format_wxstr(_L("Started %1% · ended %2% (printer's record)"), when(print.started_ms), when(print.ended_ms));
        else if (print.started_ms > 0)
            times = format_wxstr(_L("Started %1% (printer's record)"), when(print.started_ms));
        auto *time_line = new wxStaticText(row, wxID_ANY, times);
        time_line->SetForegroundColour(NIATheme::text_muted(dark));
        text->Add(time_line, 0, wxTOP, FromDIP(2));
        line->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));

        const bool finished = print.status == "completed";
        const bool running  = print.status == "in_progress";
        auto *machine_col   = new wxBoxSizer(wxVERTICAL);
        auto *machine_title = new wxStaticText(row, wxID_ANY, _L("Printer reported"));
        machine_title->SetForegroundColour(NIATheme::text_muted(dark));
        auto *machine = new wxStaticText(row, wxID_ANY, finished ? _L("Finished") : running ? _L("Printing") :
                                                        print.status == "cancelled" ? _L("Cancelled") : _L("Failed"));
        machine->SetFont(Label::Head_14);
        machine->SetForegroundColour(finished ? NIATheme::ready(dark) : running || print.status == "cancelled" ? NIATheme::text(dark) :
                                                                                                                  NIATheme::danger(dark));
        machine_col->Add(machine_title);
        machine_col->Add(machine, 0, wxTOP, FromDIP(2));
        line->Add(machine_col, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));

        auto *verdict_col   = new wxBoxSizer(wxVERTICAL);
        auto *verdict_title = new wxStaticText(row, wxID_ANY, _L("Your result"));
        verdict_title->SetForegroundColour(NIATheme::text_muted(dark));
        auto *verdict = new ::ComboBox(row, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(130), -1), 0, nullptr, wxCB_READONLY);
        verdict->Append(_L("Not judged"));
        verdict->Append(_L("Success"));
        verdict->Append(_L("Partial"));
        verdict->Append(_L("Failed"));
        int selected = 0;
        for (size_t i = 0; i < VERDICTS.size(); ++i)
            if (print.assessment == VERDICTS[i])
                selected = int(i);
        verdict->SetSelection(selected);
        m_verdicts.push_back(verdict);
        const std::string printer_job_id = print.printer_job_id;
        verdict->Bind(wxEVT_COMBOBOX, [this, verdict, host, printer_job_id](wxCommandEvent &event) {
            const int choice = verdict->GetSelection();
            if (choice >= 0 && choice < int(VERDICTS.size()) && !U1Jobs::set_external_assessment(host, printer_job_id, VERDICTS[size_t(choice)]))
                show_error(this, _L("Your result could not be saved."));
            event.Skip();
        });
        verdict_col->Add(verdict_title);
        verdict_col->Add(verdict, 0, wxTOP, FromDIP(2));
        line->Add(verdict_col, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));
        row->SetSizer(line);
        rows.emplace_back(print.started_ms, row);
    }

    // What waits in the queue for this printer, first to print first, above what was printed. Nothing of it has
    // been sent; each is released by hand through the checked send.
    for (size_t i = 0; i < waiting.size(); ++i) {
        const U1Jobs::Queued &entry = waiting[i];
        auto *row = new wxPanel(this);
        row->SetBackgroundColour(NIATheme::surface(dark));
        auto *line = new wxBoxSizer(wxHORIZONTAL);
        auto *text = new wxBoxSizer(wxVERTICAL);
        auto *name = new wxStaticText(row, wxID_ANY, from_u8(entry.origin.file_name), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
        name->SetFont(Label::Head_14);
        name->SetForegroundColour(NIATheme::text(dark));
        text->Add(name, 0, wxEXPAND);
        wxString origin;
        if (entry.origin.plate > 0)
            origin = format_wxstr(_L("Plate %1%"), entry.origin.plate);
        if (!entry.origin.project.empty())
            origin += (origin.empty() ? "" : wxString::FromUTF8(" · ")) + leaf(entry.origin.project);
        if (!entry.origin.estimated_time.empty())
            origin += (origin.empty() ? "" : wxString::FromUTF8(" · ")) + from_u8(entry.origin.estimated_time);
        if (!origin.empty()) {
            auto *from = new wxStaticText(row, wxID_ANY, origin, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            from->SetForegroundColour(NIATheme::text_muted(dark));
            text->Add(from, 0, wxEXPAND | wxTOP, FromDIP(2));
        }
        // TRN %1% is a place in a queue, counted from 1; %2% a date and time.
        auto *place = new wxStaticText(row, wxID_ANY, format_wxstr(_L("Waiting in the queue, place %1% · added %2% · nothing has been sent"), i + 1, when(entry.added_ms)));
        place->SetForegroundColour(NIATheme::heat(dark));
        text->Add(place, 0, wxTOP, FromDIP(2));
        line->Add(text, 1, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(10));

        const std::string id = entry.id;
        const auto add_button = [&](const wxString &label, const wxString &help, bool enabled, std::function<void()> act) {
            auto *button = new ::Button(row, label);
            button->SetStyle(ButtonStyle::Regular, ButtonType::Window);
            button->SetToolTip(help);
            button->Enable(enabled);
            button->Bind(wxEVT_BUTTON, [act = std::move(act)](wxCommandEvent &) {
                // Not on the stack of the click: the list is rebuilt, and the send dialog is modal.
                wxGetApp().CallAfter([act] {
                    if (!wxGetApp().is_closing())
                        act();
                });
            });
            line->Add(button, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM | wxRIGHT, FromDIP(10));
        };
        // Main thread only: the panel may be gone by the time a click's work runs.
        const auto reload_all = [self = wxWeakRef<U1JobHistoryPanel>(this)] {
            if (self)
                self->rebuild(true);
        };
        add_button(_L("Earlier"), _L("Moves this file one place earlier in this printer's queue."), i > 0, [id, reload_all] {
            U1Jobs::queue_move(id, true);
            reload_all();
        });
        add_button(_L("Later"), _L("Moves this file one place later in this printer's queue."), i + 1 < waiting.size(), [id, reload_all] {
            U1Jobs::queue_move(id, false);
            reload_all();
        });
        add_button(_L("Remove"), _L("Takes this file out of the queue. Nothing was sent to the printer."), true, [id, reload_all] {
            if (MessageDialog(static_cast<wxWindow *>(wxGetApp().mainframe), _L("Take this file out of the queue? Nothing of it was sent to the printer."),
                              _L("Queue"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION).ShowModal() == wxID_YES)
                U1Jobs::queue_remove(id);
            reload_all();
        });
        add_button(_L("Review and start"), _L("Opens the print window for this file: the printer is checked, and nothing is sent until you confirm."), true, [id, reload_all] {
            if (wxGetApp().plater() != nullptr)
                wxGetApp().plater()->start_queued_u1_job(id);
            reload_all();
        });
        row->SetSizer(line);
        m_rows->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    }

    std::stable_sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &entry : rows)
        m_rows->Add(entry.second, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    FitInside();
    Layout();
    Thaw();
}

} // namespace Slic3r::GUI
