#include "TippyMood.hpp"

#include <algorithm>

namespace Slic3r { namespace Tippy {

const char *mood_name(Mood mood)
{
    switch (mood) {
    case Mood::Slicing: return "slicing";
    case Mood::Printing: return "printing";
    case Mood::Finished: return "finished";
    case Mood::Error: return "error";
    case Mood::Asleep: return "asleep";
    case Mood::Idle: break;
    }
    return "idle";
}

Verdict decide(const Inputs &inputs)
{
    std::vector<Cause> wrong, busy, done;
    if (inputs.slice_error)
        wrong.push_back({Cause::Kind::SliceError});
    if (inputs.slicing)
        busy.push_back({Cause::Kind::Slicing});
    double furthest = -1.;
    int    quiet    = 0;
    for (const Printer &p : inputs.printers) {
        switch (p.look) {
        case Fleet::Look::NeedsYou: {
            Cause c{Cause::Kind::NeedsYou, p.name, p.firmware_message};
            c.reason = p.reason;
            wrong.push_back(c);
            break;
        }
        case Fleet::Look::Printing: {
            Cause c{Cause::Kind::Printing, p.name, p.filename};
            c.progress = std::clamp(p.progress, 0., 1.);
            busy.push_back(c);
            furthest = std::max(furthest, c.progress);
            break;
        }
        case Fleet::Look::Heating: busy.push_back({Cause::Kind::Heating, p.name}); break;
        case Fleet::Look::Done: done.push_back({Cause::Kind::Done, p.name, p.filename}); break;
        case Fleet::Look::Ready:
        case Fleet::Look::Offline: ++quiet; break;
        }
    }

    Verdict v;
    const bool away = inputs.away_ms >= kAsleepAfterMs;
    if (!wrong.empty())
        v.mood = Mood::Error;
    else if (inputs.slicing)
        v.mood = Mood::Slicing;
    else if (!busy.empty())
        v.mood = Mood::Printing;
    else if (away)
        v.mood = Mood::Asleep;
    else if (!done.empty())
        v.mood = Mood::Finished;
    else
        v.mood = Mood::Idle;
    if (v.mood == Mood::Printing)
        v.progress = furthest;

    // Everything going on, the most important first: what is wrong, what is busy, what finished.
    v.causes = wrong;
    v.causes.insert(v.causes.end(), busy.begin(), busy.end());
    v.causes.insert(v.causes.end(), done.begin(), done.end());
    // Asleep says why even when a finished print is listed; Idle says so only when nothing else is.
    if (v.mood == Mood::Asleep || v.causes.empty()) {
        Cause c{v.mood == Mood::Asleep ? Cause::Kind::Away : Cause::Kind::Quiet};
        c.count = quiet;
        v.causes.push_back(c);
    }
    return v;
}

}} // namespace Slic3r::Tippy
