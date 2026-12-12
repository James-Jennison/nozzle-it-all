#pragma once

#include <string>

#include <wx/string.h>

#include "slic3r/Utils/NIANotices.hpp"

namespace Slic3r { namespace GUI {

class Plater;

/// NIA's notices (Phase 8A A5) on the GUI side. Main thread only.
/// Whether notices of *kind* are told: "nia_notices" and the kind's own switch both on (each is on unless it reads
/// false or 0). Preferences > General > Notices has both.
bool nia_notice_on(NIANotices::Kind kind);
/// "Don't tell me this again": switches *kind* off and saves the setting.
void nia_notice_mute(NIANotices::Kind kind);
/// Shows *line* (which names its source) in the 3D view's notifications with "Don't tell me this again", which
/// mutes *kind*. Says nothing when *kind* is off.
void nia_notice_tell(NIANotices::Kind kind, const wxString &line);
/// The name of the printer preset that has *printer* (host[:port]) as its address; the address when none has.
std::string nia_printer_name(const std::string &printer);
/// What a project opening is about: the project file's path (empty when it has none), the selected printer's
/// address as host[:port] (empty when it has none) and the plate shown (1-based), read when the project opened.
struct NIAProjectOpened
{
    std::string project;
    std::string printer;
    int         plate = 0;
};
NIAProjectOpened nia_project_opened_now(Plater &plater);
/// A project has been opened: how the last print of the plate shown on the selected printer ended, from Print
/// history. Nothing when the project has no file, the printer no address, or the journal no such print.
void nia_notice_project_opened(const NIAProjectOpened &opened);
/// A job's record has been written by the job watcher: a completed job with both times is told against its
/// estimate, once per job in this run of the app.
void nia_notice_job_written(const U1Jobs::Job &job);

}} // namespace Slic3r::GUI
