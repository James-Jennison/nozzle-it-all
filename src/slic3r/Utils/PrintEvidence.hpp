#pragma once

#include <string>
#include <vector>

#include "slic3r/Utils/U1JobJournal.hpp"

// What finished prints say about the slicer's estimates: each print's estimated and actual time (from the printer's
// own history, never this computer's clock) and filament, and the middle ratio over a printer's prints. The printer's
// word on a job and the person's verdict are kept apart. No wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace PrintEvidence {

// "1d 2h 3m 4s", "1h 55m 56s", "56s" → seconds; -1 when it cannot be read.
long long parse_duration(const std::string &text);
// Seconds as the slicer writes them, to the minute past an hour: "2h 20m", "45m", "30s".
std::string format_duration(long long seconds);

struct Row
{
    std::string id, file;
    long long   estimated_s = -1, actual_s = -1;
    double      estimated_g = 0., fed_g = -1.; // fed: the printer's share of the file's filament, times the estimate
    std::string machine;                       // the printer's word: the job's state
    std::string person;                        // the person's verdict, empty while not judged
};

// The jobs that finished on *printer* (Completed), newest first, with what is known of each.
std::vector<Row> rows(const std::vector<U1Jobs::Job> &jobs, const std::string &printer);

struct Summary
{
    int    prints = 0;        // with both times known
    double time_ratio = 0.;   // middle of actual / estimated time; 0 with fewer than three prints
    int    weighed = 0;       // with both filament figures known
    double material_ratio = 0.;
};
constexpr int kEnough = 3; // fewer prints than this give no ratio

Summary summarize(const std::vector<Row> &rows);

}} // namespace Slic3r::PrintEvidence
