#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "FleetStatus.hpp"

// Tippy's moods (NIA Phase 8A A4): the one mood Tippy shows in the 3D view and the things it is reacting to, decided
// from states the app already knows (slicing, a slicing error, what each printer reported, how long the person has
// been away). Nothing here asks an AI. No wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace Tippy {

enum class Mood { Idle, Slicing, Printing, Finished, Error, Asleep };

/// The name a mood's picture is stored under: resources/images/tippy/tippy_<name>.png.
const char *mood_name(Mood mood);

/// After this long without the person using the app, and with no printer busy, Tippy falls asleep.
constexpr int64_t kAsleepAfterMs = 5 * 60 * 1000;

/// One printer as last read (Fleet's own reading of it, the same as its card on the Printers side).
struct Printer
{
    std::string    name;    ///< the preset's name
    Fleet::Look    look = Fleet::Look::Offline;
    Fleet::Reason  reason = Fleet::Reason::None; ///< why it needs you, for NeedsYou
    double         progress = 0.;                ///< 0..1
    std::string    filename;
    std::string    firmware_message;
};

struct Inputs
{
    bool                 slicing     = false;
    bool                 slice_error = false;
    std::vector<Printer> printers;          ///< every printer read; empty when none is set up or none read yet
    int64_t              away_ms = 0;       ///< how long since the person last used the app
};

/// One thing Tippy is reacting to; the app words it for the person.
struct Cause
{
    enum class Kind {
        SliceError, ///< the last slice failed
        NeedsYou,   ///< *printer* needs a person; *reason* and *detail* (the firmware's own words) say why
        Slicing,
        Printing,   ///< *printer* prints *detail* (the file), *progress*
        Heating,    ///< *printer* is heating up
        Done,       ///< *printer* finished *detail* (the file)
        Quiet,      ///< nothing is going on; *count* printers are idle or away
        Away        ///< as Quiet, and the person has been away for kAsleepAfterMs
    };
    Kind          kind = Kind::Quiet;
    std::string   printer;
    std::string   detail;
    Fleet::Reason reason   = Fleet::Reason::None;
    double        progress = 0.;
    int           count    = 0;
};

struct Verdict
{
    Mood               mood = Mood::Idle;
    double             progress = -1.; ///< 0..1 of the furthest print while Printing, else -1
    std::vector<Cause> causes;         ///< what Tippy is reacting to, most important first
};

/// The mood and its causes. In order: something wrong (a failed slice, a printer that needs you) shows Error; else
/// slicing shows Slicing; else a printer printing or heating shows Printing; else, when the person has been away for
/// kAsleepAfterMs, Asleep; else a printer that finished shows Finished; else Idle.
Verdict decide(const Inputs &inputs);

}} // namespace Slic3r::Tippy
