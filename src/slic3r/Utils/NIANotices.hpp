#pragma once

#include <optional>
#include <string>
#include <vector>

#include "libslic3r/SpoolInventory.hpp"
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
    TimeLeft,   ///< a printer card's time left for a job this app sent (the Printers side)
    SpoolForecast, ///< a spool's line: how long it lasts at the recent rate (the Spools list)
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

/// A printing job's time left: the slicer's estimate for the job (*estimate_s*, as sent) times *factor* (the
/// printer's own scale from its finished prints, "Estimates and finished prints"; 0 or less for none: the estimate
/// as it is) times the part not yet printed (*progress* 0..1, by the printer). -1 when the estimate is unknown.
long long remaining_s(long long estimate_s, double factor, double progress);

/// How long a spool lasts at the rate the job records give: the grams jobs sent from this app took from it over the
/// last kForecastDays (or since the spool was added, when that is later), at least kForecastPrints of them.
constexpr int kForecastDays   = 30;
constexpr int kForecastPrints = 3;
struct SpoolForecast
{
    int    prints    = 0;   ///< job uses in the window
    double grams     = 0.;  ///< what they took
    double days      = 0.;  ///< the window's length in days
    double days_left = 0.;  ///< what is left (Spools::remaining) at grams / days per day
    bool   since_added = false; ///< the window starts when the spool was added (later than kForecastDays ago)
};
/// Empty when fewer than kForecastPrints jobs took from the spool in the window, or nothing is left.
std::optional<SpoolForecast> spool_forecast(const Spools::Spool &spool, long long now_ms);

}} // namespace Slic3r::NIANotices
