#include "NIANoticesGUI.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <set>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <wx/datetime.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/NotificationManager.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/PrintEvidence.hpp"

namespace Slic3r { namespace GUI {

namespace {

bool switch_on(const AppConfig &config, const char *key)
{
    const std::string value = config.get(key);
    return value != "false" && value != "0";
}

// A day as the system writes a short date, from a time in milliseconds.
wxString day_of(long long ms)
{
    return wxDateTime(static_cast<time_t>(ms / 1000)).FormatDate();
}

} // namespace

bool nia_notice_on(NIANotices::Kind kind)
{
    const AppConfig *config = wxGetApp().app_config;
    return config != nullptr && switch_on(*config, NIANotices::kAllKey) && switch_on(*config, NIANotices::config_key(kind));
}

void nia_notice_mute(NIANotices::Kind kind)
{
    AppConfig *config = wxGetApp().app_config;
    if (config == nullptr)
        return;
    config->set_bool(NIANotices::config_key(kind), false);
    config->save();
    BOOST_LOG_TRIVIAL(info) << "NIA notices: the person turned off " << NIANotices::config_key(kind);
}

void nia_notice_tell(NIANotices::Kind kind, const wxString &line)
{
    if (!nia_notice_on(kind))
        return;
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr || plater->get_notification_manager() == nullptr)
        return;
    BOOST_LOG_TRIVIAL(info) << "NIA notices: " << NIANotices::config_key(kind) << ": " << into_u8(line);
    plater->get_notification_manager()->push_notification(NotificationType::CustomNotification,
                                                           NotificationManager::NotificationLevel::ImportantNotificationLevel, into_u8(line),
                                                           _u8L("Don't tell me this again"), [kind](wxEvtHandler *) {
                                                               nia_notice_mute(kind);
                                                               return true; // the notice closes
                                                           });
}

std::string nia_printer_name(const std::string &printer)
{
    if (const PresetBundle *bundle = wxGetApp().preset_bundle)
        for (const Preset &preset : bundle->printers)
            if (preset.is_visible && preset.config.has("print_host") && !preset.config.opt_string("print_host").empty() &&
                U1Jobs::same_printer(U1Jobs::printer_key(preset.config.opt_string("print_host")), printer))
                return preset.name;
    return printer;
}

NIAProjectOpened nia_project_opened_now(Plater &plater)
{
    NIAProjectOpened opened;
    const wxString            file = plater.get_project_filename(".3mf");
    boost::system::error_code ec;
    if (!file.empty() && boost::filesystem::exists(into_path(file), ec))
        opened.project = into_u8(file);
    if (wxGetApp().preset_bundle != nullptr)
        if (const std::string host = wxGetApp().preset_bundle->printers.get_edited_preset().config.opt_string("print_host"); !host.empty())
            opened.printer = U1Jobs::printer_key(host);
    opened.plate = plater.get_partplate_list().get_curr_plate_index() + 1;
    return opened;
}

void nia_notice_project_opened(const NIAProjectOpened &opened)
{
    if (!nia_notice_on(NIANotices::Kind::LastResult) || opened.project.empty() || opened.printer.empty())
        return;
    const int plate = opened.plate;
    const std::optional<U1Jobs::Job> job = NIANotices::last_result(U1Jobs::load_all(), opened.project, plate, opened.printer);
    if (!job)
        return;
    const wxString name = from_u8(nia_printer_name(job->printer));
    const wxString day  = day_of(job->ended_ms > 0 ? job->ended_ms : job->created_ms);
    // TRN %1% is a plate number, %2% a printer's name, %3% a date.
    wxString line = format_wxstr(job->state == U1Jobs::State::Completed ? _L("The last print of plate %1% on %2% finished (%3%).") :
                                 job->state == U1Jobs::State::Cancelled ? _L("The last print of plate %1% on %2% was cancelled (%3%).") :
                                                                          _L("The last print of plate %1% on %2% failed (%3%)."),
                                 plate, name, day);
    if (job->state != U1Jobs::State::Completed && job->progress > 0.)
        // TRN %1% is a share of the print, such as "43%".
        line += " " + format_wxstr(_L("It stopped at %1%."), wxString::Format("%d%%", int(std::floor(job->progress * 100.))));
    if (job->assessment == "success")
        line += " " + _L("You judged it a success.");
    else if (job->assessment == "partial")
        line += " " + _L("You judged it partly right.");
    else if (job->assessment == "failed")
        line += " " + _L("You judged it failed.");
    line += " " + _L("From Print history.");
    nia_notice_tell(NIANotices::Kind::LastResult, line);
}

void nia_notice_job_written(const U1Jobs::Job &job)
{
    static std::set<std::string> told; // main thread only
    const std::optional<NIANotices::TimeAgainst> time = NIANotices::time_against_estimate(job);
    // A job is marked told only when its notice is shown now (on, and the 3D view's notifications are there).
    if (!time || !nia_notice_on(NIANotices::Kind::PrintTime) || wxGetApp().plater() == nullptr ||
        wxGetApp().plater()->get_notification_manager() == nullptr || !told.insert(job.id).second)
        return;
    const wxString file = from_u8(job.origin.file_name.empty() ? job.remote_path : job.origin.file_name);
    // TRN %1% is a file name, %2% a printer's name, %3% and %4% times such as "2h 3m".
    wxString line = format_wxstr(_L("%1% took %3% on %2%, from start to end; the slicer estimated %4%."), file,
                                 from_u8(nia_printer_name(job.printer)), from_u8(PrintEvidence::format_duration(time->actual_s)),
                                 from_u8(PrintEvidence::format_duration(time->estimated_s)));
    const wxString share = wxString::Format("%d%%", std::abs(time->percent));
    if (time->percent > 0)
        // TRN %1% is a share such as "12%".
        line += " " + format_wxstr(_L("That is %1% longer."), share);
    else if (time->percent < 0)
        line += " " + format_wxstr(_L("That is %1% shorter."), share);
    line += " " + _L("Times from the printer's own history.");
    nia_notice_tell(NIANotices::Kind::PrintTime, line);
}

}} // namespace Slic3r::GUI
