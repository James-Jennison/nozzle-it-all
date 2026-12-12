#include "NIANotices.hpp"

#include "slic3r/Utils/PrintEvidence.hpp"

#include <algorithm>
#include <cmath>

namespace Slic3r { namespace NIANotices {

const char *config_key(Kind kind)
{
    switch (kind) {
    case Kind::SpoolShort: return "nia_notice_spool_short";
    case Kind::PrintTime: return "nia_notice_print_time";
    case Kind::Background: return "nia_notice_background";
    case Kind::TimeLeft: return "nia_notice_time_left";
    case Kind::SpoolForecast: return "nia_notice_spool_forecast";
    case Kind::LastResult: break;
    }
    return "nia_notice_last_result";
}

std::optional<U1Jobs::Job> last_result(const std::vector<U1Jobs::Job> &jobs, const std::string &project, int plate, const std::string &printer)
{
    if (project.empty() || plate <= 0 || printer.empty())
        return std::nullopt;
    const U1Jobs::Job *newest = nullptr;
    for (const U1Jobs::Job &job : jobs) {
        if (job.state != U1Jobs::State::Completed && job.state != U1Jobs::State::Cancelled && job.state != U1Jobs::State::Failed)
            continue;
        if (job.origin.project != project || job.origin.plate != plate || !U1Jobs::same_printer(job.printer, printer))
            continue;
        if (newest == nullptr || job.created_ms > newest->created_ms)
            newest = &job;
    }
    if (newest == nullptr)
        return std::nullopt;
    return *newest;
}

std::optional<TimeAgainst> time_against_estimate(const U1Jobs::Job &job)
{
    if (job.state != U1Jobs::State::Completed || job.started_ms <= 0 || job.ended_ms <= job.started_ms)
        return std::nullopt;
    const long long estimated = PrintEvidence::parse_duration(job.origin.estimated_time);
    if (estimated <= 0)
        return std::nullopt;
    TimeAgainst out;
    out.actual_s    = (job.ended_ms - job.started_ms) / 1000;
    out.estimated_s = estimated;
    // Toward zero, so a print that took any time is never "100% shorter".
    out.percent     = int(100. * double(out.actual_s - estimated) / double(estimated));
    return out;
}

long long remaining_s(long long estimate_s, double factor, double progress)
{
    if (estimate_s <= 0)
        return -1;
    const double scale = factor > 0. ? factor : 1.;
    return std::llround(double(estimate_s) * scale * (1. - std::clamp(progress, 0., 1.)));
}

std::optional<SpoolForecast> spool_forecast(const Spools::Spool &spool, long long now_ms)
{
    const long long day_ms = 24LL * 3600 * 1000;
    long long       from   = now_ms - kForecastDays * day_ms;
    SpoolForecast out;
    if (spool.created_ms > from && spool.created_ms <= now_ms) {
        from            = spool.created_ms;
        out.since_added = true;
    }
    for (const Spools::Use &use : spool.uses)
        // Uses by jobs only: an entry without a job is a printer's count when the spool was added.
        if (!use.job_id.empty() && use.grams > 0. && use.at_ms >= from && use.at_ms <= now_ms) {
            ++out.prints;
            out.grams += use.grams;
        }
    const double left = Spools::remaining(spool).grams;
    if (out.prints < kForecastPrints || out.grams <= 0. || left <= 0.)
        return std::nullopt;
    out.days      = std::max(1., double(now_ms - from) / double(day_ms));
    out.days_left = left / (out.grams / out.days);
    return out;
}

}} // namespace Slic3r::NIANotices
