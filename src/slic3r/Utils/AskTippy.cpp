#include "AskTippy.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <sstream>

#include "slic3r/Utils/NIANotices.hpp"
#include "slic3r/Utils/PrintEvidence.hpp"

namespace Slic3r { namespace AskTippy {

std::string local_time(long long ms)
{
    if (ms <= 0)
        return {};
    const std::time_t t = std::time_t(ms / 1000);
    std::tm           tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
    return buf;
}

namespace {

std::string state_words(U1Jobs::State state)
{
    switch (state) {
    case U1Jobs::State::Completed: return "finished";
    case U1Jobs::State::Cancelled: return "cancelled";
    case U1Jobs::State::Failed: return "failed";
    case U1Jobs::State::Printing: return "printing";
    case U1Jobs::State::Uploaded: return "uploaded, not started";
    case U1Jobs::State::OtherPrint: return "not started (the printer was busy with another print)";
    case U1Jobs::State::Held:
    case U1Jobs::State::Starting:
    case U1Jobs::State::StartUnconfirmed: return "start not confirmed";
    default: break;
    }
    return "being sent";
}

std::string printer_words(const Printer &p)
{
    if (!p.read)
        return "not read";
    const Fleet::Reading &r = p.reading;
    if (!r.has_address)
        return "no address";
    if (!r.reached)
        return "not answering";
    if (!r.moonraker)
        return "answers, but not as a Klipper printer";
    if (!r.ready)
        return "firmware not ready" + (r.firmware_message.empty() ? std::string() : ": " + r.firmware_message);
    std::ostringstream o;
    if (r.print_state == "printing" || r.print_state == "paused")
        o << r.print_state << " " << r.filename << ", " << int(std::lround(std::clamp(r.progress, 0., 1.) * 100.)) << "% done";
    else if (r.print_state == "complete")
        o << "idle; its last print (" << r.filename << ") completed";
    else if (r.print_state == "cancelled")
        o << "idle; its last print (" << r.filename << ") was cancelled";
    else if (r.print_state == "error")
        o << "its last print ended with an error";
    else
        o << "idle";
    std::string heating;
    for (const Fleet::Reading::Heater &h : r.heaters)
        if (h.temperature >= 0. && h.target > 0.)
            heating += (heating.empty() ? "" : ", ") + Fleet::heater_label(h.name) + " " + std::to_string(int(std::lround(h.temperature))) + " of " +
                       std::to_string(int(std::lround(h.target))) + " C";
    if (!heating.empty())
        o << "; heating: " << heating;
    return o.str();
}

// A project's file name from its path, either separator.
std::string project_name(const std::string &path)
{
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

} // namespace

std::string records_text(const Records &records, const std::function<std::string(const std::string &host)> &printer_name)
{
    const auto name_of = [&](const std::string &host) {
        const std::string n = printer_name ? printer_name(host) : std::string();
        return n.empty() ? host : n;
    };
    std::ostringstream o;
    o << "Now: " << local_time(records.now_ms) << " (local time)\n";

    o << "\nPrinters (read just now):\n";
    if (records.printers.empty())
        o << "- none with an address\n";
    for (const Printer &p : records.printers)
        o << "- " << p.name << " (" << p.host << "): " << printer_words(p) << "\n";

    std::vector<const U1Jobs::Job *> jobs;
    for (const U1Jobs::Job &j : records.jobs)
        jobs.push_back(&j);
    std::stable_sort(jobs.begin(), jobs.end(), [](const U1Jobs::Job *a, const U1Jobs::Job *b) { return a->created_ms > b->created_ms; });
    o << "\nPrints sent from this app (newest first";
    if (jobs.size() > kMaxJobs)
        o << "; the newest " << kMaxJobs << " of " << jobs.size();
    o << "):\n";
    if (jobs.empty())
        o << "- none recorded\n";
    for (size_t i = 0; i < jobs.size() && i < kMaxJobs; ++i) {
        const U1Jobs::Job &j    = *jobs[i];
        const std::string  file = j.origin.file_name.empty() ? j.remote_path : j.origin.file_name;
        o << "- " << local_time(j.created_ms) << " " << file << " on " << name_of(j.printer) << ": " << state_words(j.state);
        if (j.state != U1Jobs::State::Completed && j.progress > 0.)
            o << " at " << int(std::floor(j.progress * 100.)) << "%";
        if (const auto t = NIANotices::time_against_estimate(j))
            o << "; took " << PrintEvidence::format_duration(t->actual_s) << " (slicer estimate " << PrintEvidence::format_duration(t->estimated_s) << ")";
        else if (!j.origin.estimated_time.empty())
            o << "; slicer estimate " << j.origin.estimated_time;
        // The project by its file name only: where it lies on this computer is no business of the AI service.
        if (!j.origin.project.empty())
            o << "; project " << project_name(j.origin.project) << (j.origin.plate > 0 ? ", plate " + std::to_string(j.origin.plate) : std::string());
        if (!j.assessment.empty())
            o << "; the person judged it: " << j.assessment;
        o << "\n";
    }

    o << "\nSpools (the person's spool list):\n";
    size_t listed = 0;
    for (const Spools::Spool &s : records.spools) {
        if (s.archived)
            continue;
        ++listed;
        const Spools::Remaining left = Spools::remaining(s);
        o << "- Spool " << s.number << " " << (s.name.empty() ? s.material : s.name) << " (" << s.vendor << (s.vendor.empty() ? "" : " ") << s.material
          << (s.color.empty() ? "" : " " + s.color) << "): " << (left.measured ? "weighed at " : "about ") << int(std::lround(left.grams)) << " g left";
        switch (s.location.kind) {
        case Spools::Location::Kind::Printer: o << "; in " << name_of(s.location.place) << " slot " << s.location.slot + 1; break;
        case Spools::Location::Kind::Dryer: o << "; in a dryer" << (s.location.place.empty() ? "" : " (" + s.location.place + ")"); break;
        case Spools::Location::Kind::Storage: o << "; stored" << (s.location.place.empty() ? "" : " (" + s.location.place + ")"); break;
        }
        if (const auto f = NIANotices::spool_forecast(s, records.now_ms))
            o << "; about " << int(std::floor(f->days_left)) << " days left at the rate of the last " << int(std::lround(f->days)) << " days";
        o << "\n";
    }
    if (listed == 0)
        o << "- none recorded\n";

    o << "\nCare (maintenance due, as the Care side counts it):\n";
    if (records.care.empty())
        o << "- nothing due\n";
    for (const std::string &line : records.care)
        o << "- " << line << "\n";
    return o.str();
}

std::string prompt(const std::string &question, const std::string &records)
{
    std::string q = question;
    const auto  not_space = [](unsigned char c) { return !std::isspace(c); };
    q.erase(q.begin(), std::find_if(q.begin(), q.end(), not_space));
    q.erase(std::find_if(q.rbegin(), q.rend(), not_space).base(), q.end());
    if (q.size() > kMaxQuestion) {
        // At most kMaxQuestion bytes, never cutting a UTF-8 character: back to the start of the one that would be cut.
        size_t end = kMaxQuestion;
        while (end > 0 && (static_cast<unsigned char>(q[end]) & 0xC0) == 0x80)
            --end;
        q.resize(end);
    }
    std::ostringstream o;
    o << "You are Tippy, the helper in the 3D printing app Nozzle It All. Answer the person's question about their "
         "workshop from the records below only. If the records do not say, say so plainly; never guess or make up a "
         "number, a date or a cause. You cannot do anything for the person, only answer. Answer in a few short "
         "sentences, in the language of the question, as plain text without Markdown.\n\n"
      << "Records:\n"
      << records << "\nQuestion: " << q << "\n";
    return o.str();
}

std::string plain(std::string answer)
{
    // Bold marks some services add anyway ("**about 2 g**"): the window shows plain text. Only "**": "__" can be part
    // of a file name.
    for (size_t at = answer.find("**"); at != std::string::npos; at = answer.find("**", at))
        answer.erase(at, 2);
    return answer;
}

}} // namespace Slic3r::AskTippy
