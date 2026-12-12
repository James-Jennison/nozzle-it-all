#include <catch2/catch_test_macros.hpp>

#include "slic3r/Utils/AskTippy.hpp"

using namespace Slic3r;

namespace {
bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

U1Jobs::Job job(const char *file, U1Jobs::State state, long long created_ms)
{
    U1Jobs::Job j;
    j.id               = U1Jobs::new_id();
    j.printer          = "192.168.1.50";
    j.state            = state;
    j.created_ms       = created_ms;
    j.origin.file_name = file;
    return j;
}
} // namespace

TEST_CASE("Ask Tippy's records name printers, prints, spools and care as NIA has them", "[AskTippy]")
{
    const long long   day = 24LL * 3600 * 1000, now = 400 * day;
    AskTippy::Records r;
    r.now_ms = now;
    AskTippy::Printer printing;
    printing.name              = "Spare";
    printing.host              = "192.168.1.50";
    printing.read              = true;
    printing.reading.has_address = true;
    printing.reading.reached   = true;
    printing.reading.moonraker = true;
    printing.reading.ready     = true;
    printing.reading.print_state = "printing";
    printing.reading.filename  = "cube.gcode";
    printing.reading.progress  = 0.42;
    AskTippy::Printer away;
    away.name                = "Old";
    away.host                = "192.168.1.60";
    away.read                = true;
    away.reading.has_address = true;
    r.printers               = {printing, away};

    U1Jobs::Job done = job("benchy.gcode", U1Jobs::State::Completed, now - 2 * day);
    done.origin.estimated_time = "1h 40m";
    done.started_ms            = now - 2 * day;
    done.ended_ms              = done.started_ms + 110LL * 60 * 1000;
    done.assessment            = "success";
    done.origin.project        = "/home/someone/projects/benchy.3mf";
    done.origin.plate          = 2;
    U1Jobs::Job stopped = job("vase.gcode", U1Jobs::State::Cancelled, now - day);
    stopped.progress    = 0.435;
    r.jobs              = {done, stopped};

    Spools::Spool red;
    red.number    = 3;
    red.name      = "Red PLA";
    red.material  = "PLA";
    red.initial_g = 800.;
    red.location  = {Spools::Location::Kind::Printer, "192.168.1.50", 1};
    Spools::Spool gone = red;
    gone.number   = 4;
    gone.archived = true; // used up: not listed
    r.spools      = {red, gone};
    r.care        = {"Spare: Care due soon on this printer: Timing belts."};

    const std::string text = AskTippy::records_text(r, [](const std::string &host) { return host == "192.168.1.50" ? "Spare" : ""; });
    CHECK(has(text, "Spare (192.168.1.50): printing cube.gcode, 42% done"));
    CHECK(has(text, "Old (192.168.1.60): not answering"));
    CHECK(has(text, "benchy.gcode on Spare: finished; took 1h 50m (slicer estimate 1h 40m)"));
    CHECK(has(text, "the person judged it: success"));
    // The project by its file name only.
    CHECK(has(text, "project benchy.3mf, plate 2"));
    CHECK_FALSE(has(text, "/home/someone"));
    CHECK(has(text, "vase.gcode on Spare: cancelled at 43%"));
    // Newest first.
    CHECK(text.find("vase.gcode") < text.find("benchy.gcode"));
    CHECK(has(text, "Spool 3 Red PLA"));
    CHECK(has(text, "about 800 g left; in Spare slot 2"));
    CHECK_FALSE(has(text, "Spool 4"));
    CHECK(has(text, "Timing belts"));
}

TEST_CASE("Ask Tippy's records say plainly when there is nothing, and list at most the newest prints", "[AskTippy]")
{
    AskTippy::Records empty;
    empty.now_ms           = 1;
    const std::string none = AskTippy::records_text(empty, {});
    CHECK(has(none, "- none with an address"));
    CHECK(has(none, "- none recorded"));
    CHECK(has(none, "- nothing due"));

    AskTippy::Records many;
    many.now_ms = 1000000;
    for (size_t i = 0; i < AskTippy::kMaxJobs + 5; ++i)
        many.jobs.push_back(job(("part" + std::to_string(i) + ".gcode").c_str(), U1Jobs::State::Completed, 1000 + static_cast<long long>(i)));
    const std::string text = AskTippy::records_text(many, {});
    CHECK(has(text, "the newest 40 of 45"));
    CHECK(has(text, "part44.gcode"));
    CHECK_FALSE(has(text, "part0.gcode"));
}

TEST_CASE("Ask Tippy's prompt holds the rules, the records and the trimmed question", "[AskTippy]")
{
    const std::string p = AskTippy::prompt("  what failed last week?  \n", "RECORDS-HERE");
    CHECK(has(p, "from the records below only"));
    CHECK(has(p, "never guess"));
    CHECK(has(p, "RECORDS-HERE"));
    CHECK(has(p, "Question: what failed last week?\n"));
    const std::string longer = AskTippy::prompt(std::string(AskTippy::kMaxQuestion + 100, 'x'), "R");
    CHECK(longer.find(std::string(AskTippy::kMaxQuestion, 'x')) != std::string::npos);
    CHECK(longer.find(std::string(AskTippy::kMaxQuestion + 1, 'x')) == std::string::npos);
    // A cut never splits a UTF-8 character: 1999 bytes of x and then two-byte letters keep only the x's.
    const std::string wide = AskTippy::prompt(std::string(AskTippy::kMaxQuestion - 1, 'x') + "\xC3\xA9\xC3\xA9", "R");
    CHECK(wide.find("Question: " + std::string(AskTippy::kMaxQuestion - 1, 'x') + "\n") != std::string::npos);
}

TEST_CASE("Ask Tippy shows answers as plain text", "[AskTippy]")
{
    CHECK(AskTippy::plain("Spool 1 has **about 2 g** left; my__part.gcode stays.") == "Spool 1 has about 2 g left; my__part.gcode stays.");
    CHECK(AskTippy::plain("no marks") == "no marks");
    CHECK(AskTippy::plain("3 * 4 = 12") == "3 * 4 = 12");
    CHECK(has(AskTippy::prompt("q", "r"), "without Markdown"));
}
