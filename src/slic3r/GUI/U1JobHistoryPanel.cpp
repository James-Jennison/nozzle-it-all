#include "U1JobHistoryPanel.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "NIATheme.hpp"
#include "NativePrinterPanel.hpp"
#include "NIALook.hpp"
#include "Plater.hpp"
#include "PrintGoalDialog.hpp"
#include "PrintNotebookDialog.hpp"
#include "SettingsAdviceDialog.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StaticBox.hpp"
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
#include <wx/wrapsizer.h>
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

// A label in its role that is cut with an ellipsis when it is longer than the room (NIALook::text does not clip). It
// carries the role's tag, so NIALook::retheme() recolours it.
::Label *clipped(wxWindow *parent, const wxString &s, NIALook::Role role, long ellipsize)
{
    auto *l = new ::Label(parent, s, ellipsize);
    NIALook::set_role(l, role);
    return l;
}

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
    const FailureDiagnosis::Case c = diagnosis_case(*found);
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

FailureDiagnosis::Case diagnosis_case(const U1Jobs::Job &job)
{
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
    return c;
}

U1JobHistoryPanel::U1JobHistoryPanel(wxWindow *parent)
    : wxScrolledWindow(parent, wxID_ANY)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_reading(std::make_shared<std::atomic<bool>>(false))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    SetScrollRate(0, FromDIP(12));
    auto *outer = new wxBoxSizer(wxVERTICAL);
    m_empty     = NIALook::text(this, wxEmptyString, NIALook::Role::Note);
    outer->Add(m_empty, 0, wxALL, FromDIP(NIALook::kPad));
    m_rows = new wxBoxSizer(wxVERTICAL);
    outer->Add(m_rows, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(NIALook::kPad));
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
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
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
                 std::to_string(job.ended_ms) + (can_print_again(job) ? ":kept" : "") + ":" + std::to_string(std::hash<std::string>()(job.notes)) +
                 ":" + std::to_string(job.tags.size()) + ":" + std::to_string(job.photos.size()) + ":" +
                 std::to_string(std::hash<std::string>()(job.observation));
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
    using NIALook::Role;
    // The printer's own state and, apart from it, the person's result, as two figures side by side. Returns the
    // "Your result" list, which the caller binds and registers.
    const auto add_figures = [this](StaticBox *card, wxBoxSizer *body, const wxString &state, Role state_role, const std::string &assessment) -> ::ComboBox * {
        auto *figures       = new wxBoxSizer(wxHORIZONTAL);
        auto *machine_col   = new wxBoxSizer(wxVERTICAL);
        machine_col->Add(NIALook::text(card, _L("Printer reported"), Role::FigureLabel));
        machine_col->Add(NIALook::text(card, state, state_role), 0, wxTOP, FromDIP(NIALook::kSmall));
        figures->Add(machine_col, 0, wxRIGHT, FromDIP(NIALook::kSection));

        auto *verdict_col = new wxBoxSizer(wxVERTICAL);
        verdict_col->Add(NIALook::text(card, _L("Your result"), Role::FigureLabel));
        auto *verdict = new ::ComboBox(card, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(130), -1), 0, nullptr, wxCB_READONLY);
        verdict->Append(_L("Not judged"));
        verdict->Append(_L("Success"));
        verdict->Append(_L("Partial"));
        verdict->Append(_L("Failed"));
        int selected = 0;
        for (size_t i = 0; i < VERDICTS.size(); ++i)
            if (assessment == VERDICTS[i])
                selected = int(i);
        verdict->SetSelection(selected);
        verdict_col->Add(verdict, 0, wxTOP, FromDIP(NIALook::kSmall));
        figures->Add(verdict_col, 0);
        body->Add(figures, 0, wxTOP, FromDIP(NIALook::kGap));
        return verdict;
    };
    // A card for one row: the file name as its heading, then what is known of where it came from.
    const auto add_title = [](StaticBox *card, wxBoxSizer *body, const wxString &name) {
        body->Add(clipped(card, name, Role::Heading, wxST_ELLIPSIZE_MIDDLE), 0, wxEXPAND);
    };
    const auto add_note = [this](StaticBox *card, wxBoxSizer *body, const wxString &s, Role role, long ellipsize) {
        if (!s.empty())
            body->Add(clipped(card, s, role, ellipsize), 0, wxEXPAND | wxTOP, FromDIP(NIALook::kSmall));
    };

    for (const U1Jobs::Job &job : jobs) {
        StaticBox  *row  = NIALook::card(this);
        wxBoxSizer *body = NIALook::body(row);
        add_title(row, body, job.origin.file_name.empty() ? leaf(job.remote_path) : from_u8(job.origin.file_name));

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
        add_note(row, body, origin, Role::Note, wxST_ELLIPSIZE_END);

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
        add_note(row, body, times, Role::Note, 0);

        const Role state_role = job.state == U1Jobs::State::Completed ? Role::Good :
                                job.state == U1Jobs::State::Failed || job.state == U1Jobs::State::Held || job.state == U1Jobs::State::OtherPrint ? Role::Danger :
                                                                                                                                                  Role::Body;
        ::ComboBox *verdict = add_figures(row, body, machine_state(job.state), state_role, job.assessment);
        m_verdicts.push_back(verdict);
        const std::string id = job.id;
        verdict->Bind(wxEVT_COMBOBOX, [this, verdict, id](wxCommandEvent &event) {
            const int choice = verdict->GetSelection();
            if (choice >= 0 && choice < int(VERDICTS.size()) && !U1Jobs::set_assessment(id, VERDICTS[size_t(choice)]))
                show_error(this, _L("Your result could not be saved."));
            event.Skip();
        });

        // The actions of this job, at the card's foot.
        auto *actions = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        // The same prepared file, sent as a new job after the send dialog. Without a kept file there is no button.
        if (can_print_again(job)) {
            auto *again = NIALook::button(row, _L("Print again"));
            again->Bind(wxEVT_BUTTON, [id](wxCommandEvent &) {
                // Not on the stack of the click: the send dialog is modal and the list may be rebuilt under it.
                wxGetApp().CallAfter([id] {
                    if (!wxGetApp().is_closing() && wxGetApp().plater() != nullptr)
                        wxGetApp().plater()->reprint_u1_job(id);
                });
            });
            actions->Add(again, 0, wxRIGHT | wxBOTTOM, FromDIP(NIALook::kGap));
        }
        if (can_diagnose(job)) {
            auto *diagnose_button = NIALook::button(row, _L("Diagnose") + dots);
            diagnose_button->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent &) {
                // Not on the stack of the click: the window is modal and the list may be rebuilt under it.
                wxGetApp().CallAfter([weak = wxWeakRef<wxWindow>(this), id] {
                    if (!wxGetApp().is_closing() && weak)
                        diagnose(weak.get(), id);
                });
            });
            actions->Add(diagnose_button, 0, wxRIGHT | wxBOTTOM, FromDIP(NIALook::kGap));
        }
        // The print notebook: notes, tags and photos kept with this job.
        {
            const bool has_notes = !job.notes.empty() || !job.tags.empty() || !job.photos.empty();
            auto *notes_button   = NIALook::button(row, (has_notes ? _L("Notes") : _L("Add notes")) + dots);
            notes_button->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent &) {
                // Not on the stack of the click: the window is modal and the list may be rebuilt under it.
                wxGetApp().CallAfter([weak = wxWeakRef<wxWindow>(this), id] {
                    if (wxGetApp().is_closing() || !weak)
                        return;
                    const std::optional<U1Jobs::Job> current = U1Jobs::get(id);
                    if (!current)
                        return;
                    PrintNotesDialog dlg(weak.get(), *current);
                    dlg.ShowModal();
                });
            });
            actions->Add(notes_button, 0, wxRIGHT | wxBOTTOM, FromDIP(NIALook::kGap));
        }
        if (!job.notes.empty() || !job.tags.empty()) {
            wxString said;
            for (const std::string &t : job.tags)
                said += (said.empty() ? wxString() : wxString::FromUTF8(" · ")) + from_u8(t);
            if (!job.notes.empty()) {
                wxString note = from_u8(job.notes);
                note.Replace("\n", " ");
                if (note.length() > 140)
                    note = note.Left(140) + wxString::FromUTF8("…");
                said += (said.empty() ? wxString() : wxString::FromUTF8(" · ")) + note;
            }
            add_note(row, body, said, Role::Note, 0);
        }
        if (!job.observation.empty()) {
            wxString seen = from_u8(job.observation);
            seen.Replace("\n", " ");
            if (seen.length() > 140)
                seen = seen.Left(140) + wxString::FromUTF8("…");
            // TRN %1% is what the person's AI service said it saw in the photo of a print's first layer.
            add_note(row, body, format_wxstr(_L("First layer, your AI service: %1%"), seen), Role::Note, 0);
        }
        if (actions->GetItemCount() > 0)
            body->Add(actions, 0, wxEXPAND | wxTOP, FromDIP(NIALook::kGap));
        else
            delete actions;

        rows.emplace_back(job.started_ms > 0 ? job.started_ms : job.created_ms, row);
    }

    for (const U1Jobs::ExternalPrint &print : outside) {
        StaticBox  *row  = NIALook::card(this);
        wxBoxSizer *body = NIALook::body(row);
        add_title(row, body, leaf(print.file_name));
        add_note(row, body, _L("Not sent from this app: started at the printer or from another program."), Role::Warn, 0);
        wxString times;
        if (print.started_ms > 0 && print.ended_ms > 0)
            times = format_wxstr(_L("Started %1% · ended %2% (printer's record)"), when(print.started_ms), when(print.ended_ms));
        else if (print.started_ms > 0)
            times = format_wxstr(_L("Started %1% (printer's record)"), when(print.started_ms));
        add_note(row, body, times, Role::Note, 0);

        const bool finished = print.status == "completed";
        const bool running  = print.status == "in_progress";
        ::ComboBox *verdict = add_figures(row, body,
                                          finished ? _L("Finished") : running ? _L("Printing") : print.status == "cancelled" ? _L("Cancelled") : _L("Failed"),
                                          finished ? Role::Good : running || print.status == "cancelled" ? Role::Body : Role::Danger, print.assessment);
        m_verdicts.push_back(verdict);
        const std::string printer_job_id = print.printer_job_id;
        verdict->Bind(wxEVT_COMBOBOX, [this, verdict, host, printer_job_id](wxCommandEvent &event) {
            const int choice = verdict->GetSelection();
            if (choice >= 0 && choice < int(VERDICTS.size()) && !U1Jobs::set_external_assessment(host, printer_job_id, VERDICTS[size_t(choice)]))
                show_error(this, _L("Your result could not be saved."));
            event.Skip();
        });
        rows.emplace_back(print.started_ms, row);
    }

    // What waits in the queue for this printer, first to print first, above what was printed. Nothing of it has
    // been sent; each is released by hand through the checked send.
    for (size_t i = 0; i < waiting.size(); ++i) {
        const U1Jobs::Queued &entry = waiting[i];
        StaticBox  *row  = NIALook::card(this);
        wxBoxSizer *body = NIALook::body(row);
        add_title(row, body, from_u8(entry.origin.file_name));
        wxString origin;
        if (entry.origin.plate > 0)
            origin = format_wxstr(_L("Plate %1%"), entry.origin.plate);
        if (!entry.origin.project.empty())
            origin += (origin.empty() ? "" : wxString::FromUTF8(" · ")) + leaf(entry.origin.project);
        if (!entry.origin.estimated_time.empty())
            origin += (origin.empty() ? "" : wxString::FromUTF8(" · ")) + from_u8(entry.origin.estimated_time);
        add_note(row, body, origin, Role::Note, wxST_ELLIPSIZE_END);
        // TRN %1% is a place in a queue, counted from 1; %2% a date and time.
        add_note(row, body, format_wxstr(_L("Waiting in the queue, place %1% · added %2% · nothing has been sent"), i + 1, when(entry.added_ms)), Role::Warn, 0);

        const std::string id      = entry.id;
        auto             *actions = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        const auto add_button = [&](const wxString &label, const wxString &help, bool enabled, std::function<void()> act, bool primary = false) {
            auto *button = NIALook::button(row, label, primary);
            button->SetToolTip(help);
            button->Enable(enabled);
            button->Bind(wxEVT_BUTTON, [act = std::move(act)](wxCommandEvent &) {
                // Not on the stack of the click: the list is rebuilt, and the send dialog is modal.
                wxGetApp().CallAfter([act] {
                    if (!wxGetApp().is_closing())
                        act();
                });
            });
            actions->Add(button, 0, wxRIGHT | wxBOTTOM, FromDIP(NIALook::kGap));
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
        }, true);
        body->Add(actions, 0, wxEXPAND | wxTOP, FromDIP(NIALook::kGap));
        m_rows->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    }

    std::stable_sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &entry : rows)
        m_rows->Add(entry.second, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    NIALook::retheme(this);
    FitInside();
    Layout();
    Thaw();
}

} // namespace Slic3r::GUI
