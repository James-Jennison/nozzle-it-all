#pragma once

#include <optional>
#include <string>
#include <vector>

#include "slic3r/Utils/U1JobJournal.hpp"

// NIA's notices (Phase 8A A5, "It notices"): one line when it matters, each from a record and naming it, each with
// "Don't tell me this again". What each notice says is decided here from the records alone; the GUI side
// (GUI/NIANoticesGUI) words it and shows it. No wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace NIANotices {

enum class Kind {
    LastResult, ///< on opening a project: how this plate's last print on this printer ended (Print history)
    SpoolShort, ///< before sending: a spool short for the print (the spool list and the slice estimate)
    PrintTime,  ///< after a print: its time against the slicer's estimate (the printer's own history)
    Background, ///< a print ended while NIA was not in front: a desktop notification
};
/// The AppConfig switch of one kind ("nia_notice_..."), on unless it reads false or 0.
const char *config_key(Kind kind);
/// The switch of them all.
constexpr const char *kAllKey = "nia_notices";

/// The newest print of plate *plate* (1-based) of *project* (the project file's path, as the journal records it)
/// on *printer* that ended: completed, cancelled or failed, by when it was sent. Empty when there is none.
std::optional<U1Jobs::Job> last_result(const std::vector<U1Jobs::Job> &jobs, const std::string &project, int plate, const std::string &printer);

struct TimeAgainst
{
    long long actual_s    = 0; ///< from start to end, by the printer's own history (pauses included)
    long long estimated_s = 0; ///< the slicer's estimate as the job recorded it
    int       percent     = 0; ///< (actual - estimated) / estimated in percent, toward zero; negative when quicker
};
/// For a completed job whose record has both times and a readable estimate; empty otherwise.
std::optional<TimeAgainst> time_against_estimate(const U1Jobs::Job &job);

}} // namespace Slic3r::NIANotices
