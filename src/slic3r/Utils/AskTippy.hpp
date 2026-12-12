#pragma once

#include <functional>
#include <string>
#include <vector>

#include "libslic3r/SpoolInventory.hpp"
#include "slic3r/Utils/FleetStatus.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

// Ask Tippy (NIA Phase 8A A6): a typed question about the workshop, answered from NIA's own records and worded by the
// AI service the person chose (Preferences > AI services). This part only gathers the records into plain text and
// builds the prompt the person sees before anything is sent; nothing here sends anything or changes any record. No
// wxWidgets dependency, so it is unit-tested directly.
namespace Slic3r { namespace AskTippy {

/// One printer as the Printers side reads it, at the moment the question is prepared.
struct Printer
{
    std::string    name;
    std::string    host;
    bool           read = false; ///< a read was made (false: not asked)
    Fleet::Reading reading;
};

struct Records
{
    long long                  now_ms = 0;
    std::vector<Printer>       printers;
    std::vector<U1Jobs::Job>   jobs;   ///< prints this app sent (the job journal)
    std::vector<Spools::Spool> spools; ///< the spool list
    std::vector<std::string>   care;   ///< one line per printer with care due or unknown, as the send dialog says it
};

/// At most this many prints are listed, newest first.
constexpr size_t kMaxJobs = 40;
/// A question is at most this long, in bytes of UTF-8.
constexpr size_t kMaxQuestion = 2000;

/// The records as plain text, in English (what the AI reads); *printer_name* gives a printer's name for its
/// host[:port], or an empty string for an address no printer here has. Times are local, "YYYY-MM-DD HH:MM".
std::string records_text(const Records &records, const std::function<std::string(const std::string &host)> &printer_name);

/// The whole prompt: how to answer, the records, and the question (trimmed, at most kMaxQuestion bytes, never cutting a
/// UTF-8 character).
std::string prompt(const std::string &question, const std::string &records);

/// The answer as plain text: Markdown bold marks ("**") taken out.
std::string plain(std::string answer);

/// "YYYY-MM-DD HH:MM" in local time; empty for 0.
std::string local_time(long long ms);

}} // namespace Slic3r::AskTippy
