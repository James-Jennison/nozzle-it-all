#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <boost/filesystem.hpp>

#include "slic3r/Utils/NIANotices.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"
#include "slic3r/Utils/U1JobWatcher.hpp"

using namespace Slic3r;
namespace fs = boost::filesystem;

namespace {

U1Jobs::Job ended(const char *printer, const char *project, int plate, U1Jobs::State state, long long created_ms)
{
    U1Jobs::Job job;
    job.id             = U1Jobs::new_id();
    job.printer        = printer;
    job.origin.project = project;
    job.origin.plate   = plate;
    job.state          = state;
    job.created_ms     = created_ms;
    return job;
}

} // namespace

TEST_CASE("The last result is the newest ended print of that plate on that printer", "[NIANotices]")
{
    const std::vector<U1Jobs::Job> jobs = {
        ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::Completed, 100),
        ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::Cancelled, 300),
        ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::Printing, 400),   // not ended
        ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::OtherPrint, 500), // lost on the way: not a result
        ended("192.168.1.50", "/p/a.3mf", 2, U1Jobs::State::Failed, 600),     // another plate
        ended("192.168.1.51", "/p/a.3mf", 1, U1Jobs::State::Failed, 700),     // another printer
        ended("192.168.1.50", "/p/b.3mf", 1, U1Jobs::State::Failed, 800),     // another project
    };
    const auto last = NIANotices::last_result(jobs, "/p/a.3mf", 1, "192.168.1.50");
    REQUIRE(last);
    CHECK(last->created_ms == 300);
    CHECK(last->state == U1Jobs::State::Cancelled);
    // The same printer on Moonraker's own port.
    const auto by_port = NIANotices::last_result(jobs, "/p/a.3mf", 1, "192.168.1.50:7125");
    REQUIRE(by_port);
    CHECK(by_port->created_ms == 300);
    CHECK_FALSE(NIANotices::last_result(jobs, "/p/a.3mf", 3, "192.168.1.50"));
    CHECK_FALSE(NIANotices::last_result(jobs, "", 1, "192.168.1.50"));
    CHECK_FALSE(NIANotices::last_result(jobs, "/p/a.3mf", 1, ""));
}

TEST_CASE("A completed print's time is told against its estimate only with both times known", "[NIANotices]")
{
    U1Jobs::Job job                = ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::Completed, 100);
    job.origin.estimated_time      = "1h 40m";
    job.started_ms                 = 1'000'000;
    job.ended_ms                   = job.started_ms + 110LL * 60 * 1000; // 1h 50m
    const auto time                = NIANotices::time_against_estimate(job);
    REQUIRE(time);
    CHECK(time->actual_s == 110 * 60);
    CHECK(time->estimated_s == 100 * 60);
    CHECK(time->percent == 10);

    U1Jobs::Job quick = job;
    quick.ended_ms    = quick.started_ms + 80LL * 60 * 1000;
    REQUIRE(NIANotices::time_against_estimate(quick));
    CHECK(NIANotices::time_against_estimate(quick)->percent == -20);
    // 39 s against 3h 19m: never "100% shorter".
    U1Jobs::Job brief = job;
    brief.origin.estimated_time = "3h 19m 26s";
    brief.ended_ms              = brief.started_ms + 39000;
    REQUIRE(NIANotices::time_against_estimate(brief));
    CHECK(NIANotices::time_against_estimate(brief)->percent == -99);

    U1Jobs::Job no_end = job;
    no_end.ended_ms    = 0;
    CHECK_FALSE(NIANotices::time_against_estimate(no_end));
    U1Jobs::Job no_estimate        = job;
    no_estimate.origin.estimated_time = "";
    CHECK_FALSE(NIANotices::time_against_estimate(no_estimate));
    U1Jobs::Job cancelled = job;
    cancelled.state       = U1Jobs::State::Cancelled;
    CHECK_FALSE(NIANotices::time_against_estimate(cancelled));
}

TEST_CASE("Each kind of notice has its own switch", "[NIANotices]")
{
    using K = NIANotices::Kind;
    const std::vector<std::string> keys = {NIANotices::config_key(K::LastResult), NIANotices::config_key(K::SpoolShort),
                                           NIANotices::config_key(K::PrintTime),  NIANotices::config_key(K::Background),
                                           NIANotices::config_key(K::TimeLeft),   NIANotices::config_key(K::SpoolForecast)};
    for (size_t i = 0; i < keys.size(); ++i) {
        CHECK(keys[i].rfind("nia_notice_", 0) == 0);
        for (size_t j = i + 1; j < keys.size(); ++j)
            CHECK(keys[i] != keys[j]);
    }
    CHECK(std::string(NIANotices::kAllKey) == "nia_notices");
}

TEST_CASE("A job that ends is recorded with the last progress seen, and only with its outcome", "[NIANotices]")
{
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("nia-notices-%%%%-%%%%");
    fs::create_directories(dir);
    U1Jobs::set_journal_dir_for_tests(dir);

    U1Jobs::Job job = ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::Printing, U1Jobs::now_ms());
    job.sha256      = std::string(64, 'a');
    job.remote_path = U1Jobs::remote_name("part.gcode", job.id);
    job.start_sent  = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Printing));

    // Progress alone is not written while the job runs.
    U1Jobs::PrinterRecord running;
    running.progress = 0.3;
    CHECK_FALSE(U1Jobs::record_outcome(job.id, running, "running"));

    U1Jobs::PrinterRecord stopped;
    stopped.outcome  = U1Jobs::State::Cancelled;
    stopped.progress = 0.43;
    const auto written = U1Jobs::record_outcome(job.id, stopped, "cancelled");
    REQUIRE(written);
    CHECK_THAT(written->progress, Catch::Matchers::WithinAbs(0.43, 1e-9));
    const auto read = U1Jobs::get(job.id);
    REQUIRE(read);
    CHECK_THAT(read->progress, Catch::Matchers::WithinAbs(0.43, 1e-9));

    U1Jobs::set_journal_dir_for_tests({});
    boost::system::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("A job that ended without its times is looked up again in the printer's history", "[NIANotices]")
{
    const long long now = 1763000000000LL;
    U1Jobs::Job     job = ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::Completed, now - 60000);
    job.start_sent      = true;
    job.started_ms      = now - 50000;
    CHECK(U1JobWatcher::lacks_times(job, now)); // the end is missing
    for (const U1Jobs::State state : {U1Jobs::State::Cancelled, U1Jobs::State::Failed}) {
        U1Jobs::Job stopped = job;
        stopped.state       = state;
        CHECK(U1JobWatcher::lacks_times(stopped, now));
    }
    U1Jobs::Job timed = job;
    timed.ended_ms    = now - 1000;
    CHECK_FALSE(U1JobWatcher::lacks_times(timed, now));
    U1Jobs::Job printing = job;
    printing.state       = U1Jobs::State::Printing;
    CHECK_FALSE(U1JobWatcher::lacks_times(printing, now));
    U1Jobs::Job refused = job;
    refused.start_sent  = false;
    CHECK_FALSE(U1JobWatcher::lacks_times(refused, now));
    U1Jobs::Job old = job;
    old.created_ms  = now - U1JobWatcher::FED_WINDOW_MS;
    CHECK_FALSE(U1JobWatcher::lacks_times(old, now));
}

TEST_CASE("A completed job's end time is taken from the history after its outcome", "[NIANotices]")
{
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("nia-notices-%%%%-%%%%");
    fs::create_directories(dir);
    U1Jobs::set_journal_dir_for_tests(dir);

    U1Jobs::Job job = ended("192.168.1.50", "/p/a.3mf", 1, U1Jobs::State::Printing, U1Jobs::now_ms());
    job.sha256      = std::string(64, 'a');
    job.remote_path = U1Jobs::remote_name("part.gcode", job.id);
    job.start_sent  = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Printing));
    U1Jobs::PrinterRecord done;
    done.outcome    = U1Jobs::State::Completed;
    done.started_ms = 1000;
    REQUIRE(U1Jobs::record_outcome(job.id, done, "complete"));
    // Later the history has the end: it is taken without an outcome.
    U1Jobs::PrinterRecord later;
    later.started_ms = 1000;
    later.ended_ms   = 61000;
    const auto written = U1Jobs::record_outcome(job.id, later, {});
    REQUIRE(written);
    CHECK(written->state == U1Jobs::State::Completed);
    CHECK(written->ended_ms == 61000);

    U1Jobs::set_journal_dir_for_tests({});
    boost::system::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("A printing job's time left is its estimate scaled by the printer's prints for the part not printed", "[NIANotices]")
{
    CHECK(NIANotices::remaining_s(3600, 0., 0.25) == 2700);   // no scale kept: the estimate as it is
    CHECK(NIANotices::remaining_s(3600, 1.2, 0.25) == 3240);  // 3600 * 1.2 * 0.75
    CHECK(NIANotices::remaining_s(3600, 1.2, 1.5) == 0);      // a progress past the end is the end
    CHECK(NIANotices::remaining_s(-1, 1.2, 0.25) == -1);      // no estimate: nothing said
    CHECK(NIANotices::remaining_s(0, 1.2, 0.25) == -1);
}

TEST_CASE("A spool's forecast comes from at least three job uses over the last thirty days", "[NIANotices]")
{
    const long long day = 24LL * 3600 * 1000, now = 400 * day;
    Spools::Spool   spool;
    spool.number     = 1;
    spool.initial_g  = 1000.;
    spool.created_ms = now - 100 * day;
    // Two job uses in the window: not enough.
    spool.uses = {{"a", 100., false, now - 20 * day}, {"b", 100., false, now - 10 * day}};
    CHECK_FALSE(NIANotices::spool_forecast(spool, now));
    // A third, and one older than the window and a printer's count (no job), neither counted.
    spool.uses.push_back({"c", 100., false, now - 1 * day});
    spool.uses.push_back({"d", 400., false, now - 40 * day});
    spool.uses.push_back({"", 50., false, now - 5 * day});
    const auto forecast = NIANotices::spool_forecast(spool, now);
    REQUIRE(forecast);
    CHECK(forecast->prints == 3);
    CHECK_THAT(forecast->grams, Catch::Matchers::WithinAbs(300., 1e-9));
    CHECK_THAT(forecast->days, Catch::Matchers::WithinAbs(30., 1e-9));
    CHECK_FALSE(forecast->since_added);
    // Left: 1000 - (100 * 3 + 400 + 50) = 250 g, at 10 g a day: 25 days.
    CHECK_THAT(forecast->days_left, Catch::Matchers::WithinAbs(25., 1e-6));
    // A spool added ten days ago: the window is those ten days.
    Spools::Spool recent = spool;
    recent.created_ms    = now - 10 * day;
    recent.uses          = {{"a", 50., false, now - 9 * day}, {"b", 50., false, now - 5 * day}, {"c", 50., false, now - 1 * day}};
    const auto short_window = NIANotices::spool_forecast(recent, now);
    REQUIRE(short_window);
    CHECK_THAT(short_window->days, Catch::Matchers::WithinAbs(10., 1e-9));
    CHECK(short_window->since_added);
    CHECK_THAT(short_window->days_left, Catch::Matchers::WithinAbs(850. / 15., 1e-6));
    // Nothing left: no forecast.
    Spools::Spool empty = spool;
    empty.initial_g     = 300.;
    CHECK_FALSE(NIANotices::spool_forecast(empty, now));
}
