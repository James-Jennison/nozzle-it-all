#include <catch2/catch_all.hpp>

#include "slic3r/Utils/U1JobJournal.hpp"
#include "slic3r/Utils/U1JobWatcher.hpp"
#include "libslic3r/U1PrintTask.hpp"

#include "test_utils.hpp"

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include <ctime>
#include <limits>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace Slic3r;
namespace fs = boost::filesystem;

namespace {

// Each test gets its own journal folder and gives the default back afterwards.
struct ScratchJournal
{
    fs::path dir = fs::temp_directory_path() / fs::unique_path("u1-jobs-%%%%-%%%%");
    ScratchJournal()
    {
        fs::create_directories(dir);
        U1Jobs::set_journal_dir_for_tests(dir);
    }
    ~ScratchJournal()
    {
        U1Jobs::set_journal_dir_for_tests({});
        boost::system::error_code ec;
        fs::remove_all(dir, ec);
    }
    void write(const std::string &name, const std::string &text) const
    {
        boost::nowide::ofstream out((dir / name).string(), std::ios::binary);
        out << text;
    }
};

const std::string SHA(64, 'a');

U1Jobs::Job new_job(const std::string &printer = "192.168.1.50")
{
    U1Jobs::Job job;
    job.id          = U1Jobs::new_id();
    job.printer     = printer;
    job.sha256      = SHA;
    job.created_ms  = U1Jobs::now_ms();
    job.remote_path = U1Jobs::remote_name("part.gcode", job.id);
    return job;
}

nlohmann::json idle_u1()
{
    return {{"print_stats", {{"state", "standby"}, {"filename", ""}}},
            {"print_task_config", {{"filament_exist", {true, true, false, true}}}},
            {"extruder", {{"nozzle_diameter", 0.4}}},
            {"extruder1", {{"nozzle_diameter", 0.4}}},
            {"extruder2", {{"nozzle_diameter", 0.4}}},
            {"extruder3", {{"nozzle_diameter", 0.6}}}};
}

} // namespace

TEST_CASE("A saved U1 job reads back as it was written", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    job.toolhead_map   = {0, 1, -1, 3};
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Uploading));
    job.start_sent = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Starting, "sent"));

    const auto jobs = U1Jobs::load_all();
    REQUIRE(jobs.size() == 1);
    CHECK(jobs[0].id == job.id);
    CHECK(jobs[0].state == U1Jobs::State::Starting);
    CHECK(jobs[0].start_sent);
    CHECK(jobs[0].toolhead_map == job.toolhead_map);
    CHECK(jobs[0].message == "sent");
    REQUIRE(jobs[0].events.size() == 2);
    CHECK(jobs[0].events[0].first == "UPLOADING");
    CHECK(jobs[0].events[1].first == "STARTING");
    // No temp files are left behind.
    for (fs::directory_iterator it(scratch.dir), end; it != end; ++it)
        CHECK(it->path().extension() != ".tmp");
}

TEST_CASE("A job whose Start was sent but not settled holds its printer", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job("192.168.1.50:7125");
    job.start_sent     = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Starting));

    CHECK(U1Jobs::unresolved("http://192.168.1.50").has_value()); // web proxy and Moonraker port are one printer
    CHECK(U1Jobs::unresolved("192.168.1.50:7125").has_value());
    CHECK_FALSE(U1Jobs::unresolved("192.168.1.51").has_value());

    REQUIRE(U1Jobs::save(job, U1Jobs::State::Held));
    CHECK(U1Jobs::unresolved("192.168.1.50").has_value());
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Printing));
    CHECK_FALSE(U1Jobs::unresolved("192.168.1.50").has_value());
}

TEST_CASE("A failed write leaves the job in memory as it was", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Verifying));
    // A file where the folder should be makes every write fail.
    const fs::path blocked = scratch.dir / "not-a-folder";
    { boost::nowide::ofstream out(blocked.string(), std::ios::binary); out << "x"; }
    U1Jobs::set_journal_dir_for_tests(blocked);
    job.start_sent = true;
    CHECK_FALSE(U1Jobs::save(job, U1Jobs::State::Starting));
    CHECK(job.state == U1Jobs::State::Verifying);
    CHECK(job.events.size() == 1);
    U1Jobs::set_journal_dir_for_tests(scratch.dir);
    // The record on disk still says the Start was not sent.
    const auto jobs = U1Jobs::load_all();
    REQUIRE(jobs.size() == 1);
    CHECK_FALSE(jobs[0].start_sent);
}

TEST_CASE("Records that cannot be trusted are reported, not guessed at", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    good = new_job();
    REQUIRE(U1Jobs::save(good, U1Jobs::State::Printing));
    const std::string id = U1Jobs::new_id();
    scratch.write(id + ".json", "{ this is not json");
    scratch.write(U1Jobs::new_id() + ".json", R"({"jobId":"x","printer":"","startSent":true,"state":"STARTING"})");
    // A well-formed record under the wrong file name is not trusted either.
    U1Jobs::Job other = new_job();
    other.start_sent  = true;
    REQUIRE(U1Jobs::save(other, U1Jobs::State::Starting));
    fs::rename(scratch.dir / (other.id + ".json"), scratch.dir / (U1Jobs::new_id() + ".json"));
    scratch.write("notes.txt", "ignored");

    std::vector<std::string> unreadable;
    const auto               jobs = U1Jobs::load_all(&unreadable);
    REQUIRE(jobs.size() == 1);
    CHECK(jobs[0].id == good.id);
    CHECK(unreadable.size() == 3);
    // A record with an empty printer can never hold every printer.
    CHECK_FALSE(U1Jobs::unresolved("192.168.1.50").has_value());
}

TEST_CASE("Updates re-read the record, so two writers cannot overwrite each other", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    job.start_sent     = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Held));

    // Another thread settles the job while this thread still holds its stale copy.
    std::thread([&] {
        U1Jobs::update(job.id, [](U1Jobs::Job &record) -> std::optional<U1Jobs::State> { return U1Jobs::State::Failed; }, "not started",
                       "USER_SAID_NOT_STARTED");
    }).join();
    const auto result = U1Jobs::update(job.id, [](U1Jobs::Job &record) -> std::optional<U1Jobs::State> {
        return record.unresolved() ? std::optional<U1Jobs::State>(U1Jobs::State::Printing) : std::nullopt;
    });
    REQUIRE(result.has_value());
    CHECK(result->state == U1Jobs::State::Failed);
    CHECK(result->message == "not started");
    CHECK(result->events.back().first == "FAILED");
    CHECK(result->events[result->events.size() - 2].first == "USER_SAID_NOT_STARTED");
    CHECK_FALSE(U1Jobs::update(U1Jobs::new_id(), [](U1Jobs::Job &) -> std::optional<U1Jobs::State> { return U1Jobs::State::Failed; }).has_value());
}

TEST_CASE("Each job's file name on the printer is its own", "[U1Jobs]")
{
    const std::string a = U1Jobs::new_id(), b = U1Jobs::new_id();
    const std::string name_a = U1Jobs::remote_name("Cube 20mm (v2).gcode", a);
    CHECK(name_a != U1Jobs::remote_name("Cube 20mm (v2).gcode", b)); // same file, different job
    CHECK(name_a == "Cube 20mm _v2_-" + a.substr(0, 8) + ".gcode"); // no digest in the name
    CHECK(U1Jobs::remote_name("", a) == "print-" + a.substr(0, 8) + ".gcode");

    U1Jobs::Job job;
    job.id          = a;
    job.remote_path = "folder/" + name_a;
    CHECK(U1Jobs::is_job_file(job, "folder/" + name_a));
    CHECK(U1Jobs::is_job_file(job, name_a)); // Moonraker may report the leaf only
    CHECK_FALSE(U1Jobs::is_job_file(job, ""));
    CHECK_FALSE(U1Jobs::is_job_file(job, U1Jobs::remote_name("Cube 20mm (v2).gcode", b)));
}

TEST_CASE("Printer addresses are matched as the same U1 only when they can be", "[U1Jobs]")
{
    CHECK(U1Jobs::printer_key("HTTP://192.168.1.50:7125/printer/info") == "192.168.1.50:7125");
    CHECK(U1Jobs::same_printer("192.168.1.50", "http://192.168.1.50:7125"));
    CHECK(U1Jobs::same_printer("192.168.1.50:80", "192.168.1.50"));
    CHECK_FALSE(U1Jobs::same_printer("192.168.1.50:8080", "192.168.1.50"));
    CHECK_FALSE(U1Jobs::same_printer("127.0.0.1:47125", "127.0.0.1:47225")); // two simulators on one host
    CHECK_FALSE(U1Jobs::same_printer("192.168.1.50", "192.168.1.51"));
    CHECK_FALSE(U1Jobs::same_printer("", ""));
    CHECK(U1Jobs::same_printer("[fd00::1]:7125", "[fd00::1]"));
}

TEST_CASE("Only one send to a printer at a time", "[U1Jobs]")
{
    ScratchJournal scratch;
    {
        U1Jobs::PrinterLock first("192.168.1.50");
        REQUIRE(first.acquired());
        CHECK(U1Jobs::sending_now("http://192.168.1.50:7125"));
        U1Jobs::PrinterLock second("192.168.1.50:7125");
        CHECK_FALSE(second.acquired());
        U1Jobs::PrinterLock other("192.168.1.51");
        CHECK(other.acquired());
    }
    CHECK_FALSE(U1Jobs::sending_now("192.168.1.50"));
    U1Jobs::PrinterLock again("192.168.1.50");
    CHECK(again.acquired());
}

TEST_CASE("The prepared G-code says what it was sliced for", "[U1Jobs]")
{
    ScratchJournal scratch;
    scratch.write("a.gcode", "G1 X1\n; nozzle_diameter = 0.4,0.4,0.6,0.4\n; printer_model = Snapmaker U1\n");
    const auto facts = U1Jobs::read_gcode_facts(scratch.dir / "a.gcode");
    CHECK(facts.printer_model == "Snapmaker U1");
    CHECK(facts.nozzles == std::vector<double>{0.4, 0.4, 0.6, 0.4});
    CHECK(U1Jobs::read_gcode_facts(scratch.dir / "missing.gcode").printer_model.empty());
}

TEST_CASE("The prepared G-code says which commands it runs", "[U1Jobs]")
{
    ScratchJournal scratch;
    scratch.write("a.gcode", "; M999 in a comment\nG28 ;home\n  m729 ;Clean Nozzle\r\nM729\nPRINT_START EXTRUDER=210 TOOL=0\nT1\n\nG1 X1;M8213\n");
    const auto facts = U1Jobs::read_gcode_facts(scratch.dir / "a.gcode");
    CHECK(facts.commands == std::set<std::string>{"G1", "G28", "M729", "PRINT_START", "T1"});
    // A line number stands before the command.
    scratch.write("n.gcode", "N1 G28\nN22 M8213 ; stock\nN3\nNOZZLE_CLEAN\nN4;x\n");
    CHECK(U1Jobs::read_gcode_facts(scratch.dir / "n.gcode").commands == std::set<std::string>{"G28", "M8213", "NOZZLE_CLEAN"});
}

TEST_CASE("A Start is refused unless the printer shows it is ready for this file", "[U1Jobs]")
{
    using Kind = U1Jobs::Blocker::Kind;
    const U1Jobs::GcodeFacts u1{"Snapmaker U1", {0.4, 0.4, 0.4, 0.4}};
    const std::vector<int>   map{0, 1, -1, -1};

    CHECK(U1Jobs::start_blocker(u1, idle_u1(), map, true).kind == Kind::None);

    SECTION("a file sliced for another machine is refused even for upload only")
    {
        for (const char *model : {"Bambu Lab X1 Carbon", "Snapmaker U10", "Snapmaker J1"}) {
            const auto blocker = U1Jobs::start_blocker({model, {0.4}}, idle_u1(), map, false);
            CHECK(blocker.kind == Kind::WrongModel);
            CHECK(blocker.detail == model);
        }
        CHECK(U1Jobs::start_blocker({"snapmaker u1", {0.4}}, idle_u1(), map, false).kind == Kind::None);
        CHECK(U1Jobs::start_blocker({"", {}}, idle_u1(), map, false).kind == Kind::None);
    }
    SECTION("upload only needs no printer state")
    {
        CHECK(U1Jobs::start_blocker(u1, nlohmann::json(), map, false).kind == Kind::None);
    }
    SECTION("no status, or a status without a print state, is a refusal")
    {
        CHECK(U1Jobs::start_blocker(u1, nlohmann::json(), map, true).kind == Kind::PrinterUnreachable);
        CHECK(U1Jobs::start_blocker(u1, nlohmann::json::object(), map, true).kind == Kind::PrinterUnreachable);
        auto status = idle_u1();
        status["print_stats"]["state"] = 3;
        CHECK(U1Jobs::start_blocker(u1, status, map, true).kind == Kind::PrinterUnreachable);
    }
    SECTION("only an idle printer is started")
    {
        for (const char *state : {"complete", "cancelled", "standby"}) {
            auto status = idle_u1();
            status["print_stats"]["state"] = state;
            CHECK(U1Jobs::start_blocker(u1, status, map, true).kind == Kind::None);
        }
        for (const char *state : {"printing", "paused", "error", "ready", ""}) {
            auto status = idle_u1();
            status["print_stats"]["state"] = state;
            const auto blocker = U1Jobs::start_blocker(u1, status, map, true);
            CHECK(blocker.kind == Kind::PrinterNotIdle);
            CHECK(blocker.detail == state);
        }
    }
    SECTION("a mapped toolhead must be reported as loaded")
    {
        const auto empty = U1Jobs::start_blocker(u1, idle_u1(), {0, 2}, true);
        CHECK(empty.kind == Kind::ToolheadEmpty);
        CHECK(empty.filament == 1);
        CHECK(empty.toolhead == 2);

        auto status = idle_u1();
        status["print_task_config"]["filament_exist"] = {1, 1, 0, 1}; // not booleans: not evidence
        CHECK(U1Jobs::start_blocker(u1, status, map, true).kind == Kind::ToolheadUnknown);
        status["print_task_config"].erase("filament_exist");
        CHECK(U1Jobs::start_blocker(u1, status, map, true).kind == Kind::ToolheadUnknown);
        status.erase("print_task_config");
        CHECK(U1Jobs::start_blocker(u1, status, map, true).kind == Kind::ToolheadUnknown);
        CHECK(U1Jobs::start_blocker(u1, idle_u1(), {7}, true).kind == Kind::ToolheadUnknown);
    }
    SECTION("the nozzle a filament was sliced for must be the one fitted")
    {
        const auto mismatch = U1Jobs::start_blocker(u1, idle_u1(), {3}, true); // filament 1 sliced for 0.4, toolhead 4 has 0.6
        CHECK(mismatch.kind == Kind::NozzleMismatch);
        CHECK(mismatch.sliced == Catch::Approx(0.4));
        CHECK(mismatch.fitted == Catch::Approx(0.6));
        CHECK(U1Jobs::start_blocker({"Snapmaker U1", {0.6}}, idle_u1(), {3}, true).kind == Kind::None);
        // A file whose nozzle line holds no number ("nan") is not plain numbers, so it is refused before any nozzle is compared.
        ScratchJournal scratch;
        scratch.write("nan.gcode", "G1 X1\n; nozzle_diameter = nan\n; printer_model = Snapmaker U1\n");
        const auto unread = U1Jobs::read_gcode_facts(scratch.dir / "nan.gcode");
        REQUIRE(unread.nozzles.size() == 1);
        CHECK(U1Jobs::start_blocker(unread, idle_u1(), {0}, true).kind == Kind::FileNotChecked);
        // A size that is no number matches nothing in the comparison itself: it is a mismatch, not a pass.
        CHECK(U1Jobs::start_blocker({"Snapmaker U1", {std::numeric_limits<double>::quiet_NaN()}}, idle_u1(), {0}, true).kind == Kind::NozzleMismatch);
        CHECK(U1Jobs::start_blocker({"Snapmaker U1", {std::numeric_limits<double>::infinity()}}, idle_u1(), {0}, true).kind == Kind::NozzleMismatch);

        auto status = idle_u1();
        status["extruder1"].erase("nozzle_diameter");
        CHECK(U1Jobs::start_blocker(u1, status, map, true).kind == Kind::NozzleUnknown);
        // A filament beyond the sliced nozzle list has no nozzle of its own to compare.
        CHECK(U1Jobs::start_blocker({"Snapmaker U1", {0.4}}, idle_u1(), {0, 3}, true).kind == Kind::None);
    }
}

TEST_CASE("The toolheads suggested for like filaments pass the readiness rules", "[U1Jobs]")
{
    using Kind = U1Jobs::Blocker::Kind;
    // The idle printer of these tests has toolhead 3 empty. Four filaments that look alike must not be
    // suggested onto it, and the suggestion must be one the Start check accepts as far as loading goes.
    const nlohmann::json status = idle_u1();
    const auto           state  = U1PrintTask::parse_printer_state(status["print_task_config"]);
    REQUIRE(state.toolheads.size() == 4);
    REQUIRE_FALSE(state.toolheads[2].present);
    const std::vector<U1PrintTask::Filament> plate(4, U1PrintTask::Filament{true, "", "", "PLA", "", "#26A69A"});
    const std::vector<int>                   suggested = U1PrintTask::suggest_mapping(plate, state.toolheads);
    for (int toolhead : suggested)
        CHECK(toolhead != 2);
    const auto blocker = U1Jobs::start_blocker({"Snapmaker U1", {}}, status, suggested, true);
    CHECK(blocker.kind != Kind::ToolheadEmpty);
    CHECK(blocker.kind != Kind::ToolheadUnknown);
}

TEST_CASE("A job's outcome is taken from the printer only when it names that job's file", "[U1Jobs]")
{
    U1Jobs::Job job = new_job();
    const auto  stats = [](const std::string &state, const std::string &file) {
        return nlohmann::json{{"print_stats", {{"state", state}, {"filename", file}}}};
    };
    CHECK(U1Jobs::outcome_from_status(job, stats("complete", job.remote_path)) == U1Jobs::State::Completed);
    CHECK(U1Jobs::outcome_from_status(job, stats("cancelled", job.remote_path)) == U1Jobs::State::Cancelled);
    CHECK(U1Jobs::outcome_from_status(job, stats("error", "gcodes/" + job.remote_path)) == U1Jobs::State::Failed);
    // Still running, another job's file, no file, no answer: nothing is known.
    CHECK_FALSE(U1Jobs::outcome_from_status(job, stats("printing", job.remote_path)));
    CHECK_FALSE(U1Jobs::outcome_from_status(job, stats("paused", job.remote_path)));
    CHECK_FALSE(U1Jobs::outcome_from_status(job, stats("complete", "someone-elses.gcode")));
    CHECK_FALSE(U1Jobs::outcome_from_status(job, stats("standby", "")));
    CHECK_FALSE(U1Jobs::outcome_from_status(job, nlohmann::json()));
    CHECK_FALSE(U1Jobs::outcome_from_status(job, nlohmann::json{{"print_stats", {{"state", 3}}}}));
}

TEST_CASE("The printer's job history gives a job its times and its outcome", "[U1Jobs]")
{
    U1Jobs::Job          job     = new_job();
    const nlohmann::json history = {{"count", 3},
                                    {"jobs",
                                     {{{"filename", "other.gcode"}, {"status", "completed"}, {"start_time", 10.0}, {"end_time", 20.0}},
                                      {{"filename", job.remote_path}, {"status", "completed"}, {"start_time", 1763000000.5}, {"end_time", 1763003600.25}},
                                      {{"filename", 7}}}}};
    const auto record = U1Jobs::record_from_history(job, history);
    REQUIRE(record);
    CHECK(record->outcome == U1Jobs::State::Completed);
    CHECK(record->started_ms == 1763000000500LL);
    CHECK(record->ended_ms == 1763003600250LL);

    // A job the history still lists as running has a start and no end, whatever the entry carries.
    const nlohmann::json running = {{"jobs", {{{"filename", job.remote_path}, {"status", "in_progress"}, {"start_time", 5.0}, {"end_time", 9.0}}}}};
    const auto           open    = U1Jobs::record_from_history(job, running);
    REQUIRE(open);
    CHECK_FALSE(open->outcome);
    CHECK(open->started_ms == 5000);
    CHECK(open->ended_ms == 0);

    const nlohmann::json shutdown = {{"jobs", {{{"filename", job.remote_path}, {"status", "klippy_shutdown"}, {"end_time", nullptr}}}}};
    const auto           failed   = U1Jobs::record_from_history(job, shutdown);
    REQUIRE(failed);
    CHECK(failed->outcome == U1Jobs::State::Failed);
    CHECK(failed->ended_ms == 0);

    CHECK_FALSE(U1Jobs::record_from_history(job, nlohmann::json{{"jobs", nlohmann::json::array()}}));
    CHECK_FALSE(U1Jobs::record_from_history(job, nlohmann::json()));
}

TEST_CASE("The printer's job history says how much of a stopped job's filament was fed", "[U1Jobs]")
{
    U1Jobs::Job job = new_job();
    const auto  entry = [&job](const char *status, nlohmann::json used, nlohmann::json metadata) {
        return nlohmann::json{{"jobs", {{{"filename", job.remote_path}, {"status", status}, {"filament_used", used}, {"metadata", metadata}}}}};
    };
    const auto cancelled = U1Jobs::record_from_history(job, entry("cancelled", 2500.0, {{"filament_total", 10000.0}}));
    REQUIRE(cancelled);
    CHECK_THAT(cancelled->fed_part, Catch::Matchers::WithinAbs(0.25, 1e-9));
    // The printer feeds a little more than the file says (purging): never more than the whole file.
    const auto over = U1Jobs::record_from_history(job, entry("completed", 71390.4, {{"filament_total", 71340.9}}));
    REQUIRE(over);
    CHECK_THAT(over->fed_part, Catch::Matchers::WithinAbs(1., 1e-9));
    // No total, a total of nothing, or a job still running: not known.
    CHECK(U1Jobs::record_from_history(job, entry("cancelled", 2500.0, nlohmann::json::object()))->fed_part < 0.);
    CHECK(U1Jobs::record_from_history(job, entry("cancelled", 2500.0, {{"filament_total", 0.0}}))->fed_part < 0.);
    CHECK(U1Jobs::record_from_history(job, entry("cancelled", "much", {{"filament_total", 10000.0}}))->fed_part < 0.);
    CHECK(U1Jobs::record_from_history(job, entry("in_progress", 2500.0, {{"filament_total", 10000.0}}))->fed_part < 0.);
}

TEST_CASE("Only a job recorded as printing takes an outcome, and a known time is not replaced", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    job.start_sent     = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Printing));
    REQUIRE(U1Jobs::printing().size() == 1);

    // Nothing known: nothing written.
    CHECK_FALSE(U1Jobs::record_outcome(job.id, {}, "nothing"));

    // A start time alone is kept while the job runs; an end time is not taken without an outcome.
    U1Jobs::PrinterRecord running;
    running.started_ms = 1000;
    running.ended_ms   = 2000;
    auto written       = U1Jobs::record_outcome(job.id, running, "running");
    REQUIRE(written);
    CHECK(written->state == U1Jobs::State::Printing);
    CHECK(written->started_ms == 1000);
    CHECK(written->ended_ms == 0);

    U1Jobs::PrinterRecord done;
    done.outcome    = U1Jobs::State::Completed;
    done.started_ms = 1500;
    done.ended_ms   = 9000;
    written         = U1Jobs::record_outcome(job.id, done, "Outcome read from the printer.");
    REQUIRE(written);
    CHECK(written->state == U1Jobs::State::Completed);
    CHECK(written->started_ms == 1000);
    CHECK(written->ended_ms == 9000);
    CHECK(written->message == "Outcome read from the printer.");
    CHECK(U1Jobs::printing().empty());

    // A later, different reading changes nothing.
    U1Jobs::PrinterRecord other;
    other.outcome  = U1Jobs::State::Failed;
    other.ended_ms = 9999;
    CHECK_FALSE(U1Jobs::record_outcome(job.id, other, "late"));
    const auto jobs = U1Jobs::load_all();
    REQUIRE(jobs.size() == 1);
    CHECK(jobs[0].state == U1Jobs::State::Completed);
    CHECK(jobs[0].ended_ms == 9000);

    // A held job is never settled by the watcher's reading.
    U1Jobs::Job held = new_job("192.168.1.51");
    held.start_sent  = true;
    REQUIRE(U1Jobs::save(held, U1Jobs::State::Held));
    CHECK_FALSE(U1Jobs::record_outcome(held.id, done, "no"));
    CHECK(U1Jobs::unresolved("192.168.1.51"));
}

TEST_CASE("A stopped job takes how much filament it fed once, with its outcome or after it", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    job.start_sent     = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Printing));
    // While the job runs nothing is taken as fed.
    U1Jobs::PrinterRecord early;
    early.fed_part = 0.1;
    CHECK_FALSE(U1Jobs::record_outcome(job.id, early, "running"));
    // The outcome read from the live state has no figure; the history gives it afterwards.
    U1Jobs::PrinterRecord stopped;
    stopped.outcome    = U1Jobs::State::Cancelled;
    stopped.started_ms = 1000;
    stopped.ended_ms   = 2000;
    auto written       = U1Jobs::record_outcome(job.id, stopped, "Cancelled.");
    REQUIRE(written);
    CHECK(written->fed_part < 0.);
    // The history's record brings other times with it: the ones already written stay.
    U1Jobs::PrinterRecord listed;
    listed.fed_part   = 0.4;
    listed.started_ms = 5000;
    listed.ended_ms   = 6000;
    written           = U1Jobs::record_outcome(job.id, listed, {});
    REQUIRE(written);
    CHECK(written->state == U1Jobs::State::Cancelled);
    CHECK(written->message == "Cancelled.");
    CHECK(written->started_ms == 1000);
    CHECK(written->ended_ms == 2000);
    CHECK_THAT(written->fed_part, Catch::Matchers::WithinAbs(0.4, 1e-9));
    // It is kept on disk, and a later figure does not replace it.
    listed.fed_part = 0.9;
    CHECK_FALSE(U1Jobs::record_outcome(job.id, listed, {}));
    const auto kept = U1Jobs::get(job.id);
    REQUIRE(kept);
    CHECK_THAT(kept->fed_part, Catch::Matchers::WithinAbs(0.4, 1e-9));
}

TEST_CASE("A job keeps where it came from and the person's own verdict, apart from the machine's state", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job          = new_job();
    job.origin.file_name        = "bracket.gcode";
    job.origin.project          = "/home/user/bracket.3mf";
    job.origin.project_saved_ms = 1763000000000LL;
    job.origin.project_changed  = true;
    job.origin.plate            = 2;
    job.origin.plate_name       = "lids";
    job.start_sent              = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Completed));

    auto judged = U1Jobs::set_assessment(job.id, "partial");
    REQUIRE(judged);
    CHECK(judged->state == U1Jobs::State::Completed);
    CHECK_FALSE(U1Jobs::set_assessment(job.id, "great"));

    const auto jobs = U1Jobs::history("192.168.1.50:7125");
    REQUIRE(jobs.size() == 1);
    CHECK(jobs[0].assessment == "partial");
    CHECK(jobs[0].state == U1Jobs::State::Completed);
    CHECK(jobs[0].origin.file_name == "bracket.gcode");
    CHECK(jobs[0].origin.project == "/home/user/bracket.3mf");
    CHECK(jobs[0].origin.project_saved_ms == 1763000000000LL);
    CHECK(jobs[0].origin.project_changed);
    CHECK(jobs[0].origin.plate == 2);
    CHECK(jobs[0].origin.plate_name == "lids");

    // Newest first, this printer only.
    U1Jobs::Job later = new_job();
    later.created_ms  = job.created_ms + 5000;
    REQUIRE(U1Jobs::save(later, U1Jobs::State::Printing));
    U1Jobs::Job elsewhere = new_job("192.168.1.99");
    REQUIRE(U1Jobs::save(elsewhere, U1Jobs::State::Printing));
    const auto both = U1Jobs::history("192.168.1.50");
    REQUIRE(both.size() == 2);
    CHECK(both[0].id == later.id);

    // A record written before these fields existed still loads.
    CHECK(U1Jobs::set_assessment(job.id, ""));
    CHECK(U1Jobs::history("192.168.1.50")[1].assessment.empty());
}

TEST_CASE("Prints the printer lists that this app did not send are kept apart and remembered", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    ours = new_job();
    REQUIRE(U1Jobs::save(ours, U1Jobs::State::Completed));

    const nlohmann::json history = {{"jobs",
                                     {{{"job_id", "00000A"}, {"filename", ours.remote_path}, {"status", "completed"}, {"start_time", 100.0}, {"end_time", 200.0}},
                                      {{"job_id", "00000B"}, {"filename", "benchy.gcode"}, {"status", "completed"}, {"start_time", 300.0}, {"end_time", 400.0}},
                                      {{"job_id", "00000C"}, {"filename", "vase.gcode"}, {"status", "in_progress"}, {"start_time", 500.0}, {"end_time", 999.0}},
                                      {{"filename", "no-id.gcode"}}}}};
    const auto outside = U1Jobs::external_from_history(history, U1Jobs::load_all());
    REQUIRE(outside.size() == 2);
    CHECK(outside[0].printer_job_id == "00000B");
    CHECK(outside[0].ended_ms == 400000);
    CHECK(outside[1].file_name == "vase.gcode");
    CHECK(outside[1].ended_ms == 0); // still running: no end

    REQUIRE(U1Jobs::remember_external("192.168.1.50", outside));
    REQUIRE(U1Jobs::set_external_assessment("192.168.1.50:7125", "00000B", "failed"));
    CHECK_FALSE(U1Jobs::set_external_assessment("192.168.1.50", "00000B", "meh"));
    CHECK_FALSE(U1Jobs::set_external_assessment("192.168.1.50", "nope", "success"));

    // The running print ends; the printer has forgotten the older one. Both stay, the verdict too.
    U1Jobs::ExternalPrint ended = outside[1];
    ended.status   = "cancelled";
    ended.ended_ms = 600000;
    REQUIRE(U1Jobs::remember_external("192.168.1.50", {ended}));
    const auto kept = U1Jobs::external_prints("192.168.1.50");
    REQUIRE(kept.size() == 2);
    CHECK(kept[0].printer_job_id == "00000C"); // newest first
    CHECK(kept[0].status == "cancelled");
    CHECK(kept[0].ended_ms == 600000);
    CHECK(kept[1].assessment == "failed");

    // Another printer has its own list, and the job records are not disturbed.
    CHECK(U1Jobs::external_prints("192.168.1.51").empty());
    std::vector<std::string> unreadable;
    CHECK(U1Jobs::load_all(&unreadable).size() == 1);
    CHECK(unreadable.empty());
}

TEST_CASE("The newest jobs keep their prepared file, and a job sent again is recorded as such", "[U1Jobs]")
{
    ScratchJournal scratch;
    const fs::path prepared = scratch.dir / "prepared.tmp";
    scratch.write("prepared.tmp", "G28\nG1 X10\n");

    // Twelve jobs, each with its own file contents by name: only the newest ten keep a file.
    std::vector<U1Jobs::Job> jobs;
    for (int i = 0; i < 12; ++i) {
        U1Jobs::Job job = new_job();
        job.sha256      = std::string(62, 'a') + (i < 10 ? "0" : "") + std::to_string(i);
        job.created_ms  = 1763000000000LL + i * 1000;
        job.origin.filaments = {{true, "Generic PLA", "PLA", "#FF0000", 12.5}, {false, "", "", "", 0.}};
        job.origin.estimated_time = "1h 2m";
        REQUIRE(U1Jobs::save(job, U1Jobs::State::Completed));
        REQUIRE(U1Jobs::keep_file(job, prepared));
        jobs.push_back(job);
    }
    CHECK_FALSE(fs::exists(U1Jobs::kept_file(jobs[0])));
    CHECK_FALSE(fs::exists(U1Jobs::kept_file(jobs[1])));
    for (int i = 2; i < 12; ++i)
        CHECK(fs::exists(U1Jobs::kept_file(jobs[i])));
    // The source is copied, not moved, and the records are still all there.
    CHECK(fs::exists(prepared));
    CHECK(U1Jobs::history("192.168.1.50").size() == 12);

    // Sent again: a new job with the same bytes. It shares the kept file and names the job it came from.
    U1Jobs::Job again       = new_job();
    again.sha256            = jobs[5].sha256;
    again.created_ms        = 1763000100000LL;
    again.origin            = jobs[5].origin;
    again.origin.reprint_of = jobs[5].id;
    REQUIRE(U1Jobs::save(again, U1Jobs::State::Printing));
    REQUIRE(U1Jobs::keep_file(again, prepared));
    CHECK(U1Jobs::kept_file(again) == U1Jobs::kept_file(jobs[5]));
    CHECK(fs::exists(U1Jobs::kept_file(again)));
    CHECK_FALSE(fs::exists(U1Jobs::kept_file(jobs[2]))); // the eleventh newest job with a file

    const auto read = U1Jobs::get(again.id);
    REQUIRE(read);
    CHECK(read->origin.reprint_of == jobs[5].id);
    CHECK(read->origin.estimated_time == "1h 2m");
    REQUIRE(read->origin.filaments.size() == 2);
    CHECK(read->origin.filaments[0].used);
    CHECK(read->origin.filaments[0].color == "#FF0000");
    CHECK(read->origin.filaments[0].grams == Catch::Approx(12.5));
    CHECK_FALSE(read->origin.filaments[1].used);
    CHECK_FALSE(U1Jobs::get("not-a-job"));

    // A file that cannot be copied is reported and nothing else changes.
    U1Jobs::Job lost = new_job();
    lost.sha256      = std::string(64, 'b');
    REQUIRE(U1Jobs::save(lost, U1Jobs::State::Completed));
    CHECK_FALSE(U1Jobs::keep_file(lost, scratch.dir / "missing.tmp"));
    CHECK(fs::exists(U1Jobs::kept_file(again)));
}

TEST_CASE("A printer that stops answering is asked on every pass at first, then once in thirty", "[U1Jobs]")
{
    std::vector<int> asked;
    for (int misses = 0; misses <= 100; ++misses)
        if (U1JobWatcher::asks_after(misses))
            asked.push_back(misses);
    CHECK(asked == std::vector<int>{0, 1, 2, 3, 4, 5, 6, 36, 66, 96});
}

TEST_CASE("A stopped job that does not say how much it fed is looked up a few times, then left", "[U1Jobs]")
{
    std::vector<int> asked;
    for (int pass = 0; pass <= 200; ++pass)
        if (U1JobWatcher::asks_fed(pass))
            asked.push_back(pass);
    CHECK(asked == std::vector<int>{0, 1, 3, 7, 15, 31});
    CHECK_FALSE(U1JobWatcher::asks_fed(-1));

    const long long now = 1763000000000LL;
    U1Jobs::Job     job = new_job();
    job.created_ms      = now - 60000;
    job.start_sent      = true;
    job.state           = U1Jobs::State::Cancelled;
    CHECK(U1JobWatcher::lacks_fed(job, now));
    job.state = U1Jobs::State::Failed;
    CHECK(U1JobWatcher::lacks_fed(job, now));
    // Not a job that finished, is still printing, never started, already has the figure, or is long past.
    for (const U1Jobs::State state : {U1Jobs::State::Completed, U1Jobs::State::Printing, U1Jobs::State::Held}) {
        U1Jobs::Job other = job;
        other.state       = state;
        CHECK_FALSE(U1JobWatcher::lacks_fed(other, now));
    }
    U1Jobs::Job refused = job;
    refused.start_sent  = false;
    CHECK_FALSE(U1JobWatcher::lacks_fed(refused, now));
    U1Jobs::Job known = job;
    known.fed_part    = 0.;
    CHECK_FALSE(U1JobWatcher::lacks_fed(known, now));
    U1Jobs::Job old = job;
    old.created_ms  = now - U1JobWatcher::FED_WINDOW_MS;
    CHECK_FALSE(U1JobWatcher::lacks_fed(old, now));
}

namespace {

fs::path prepared_file(const ScratchJournal &journal, const std::string &name, const std::string &text)
{
    journal.write(name, text);
    return journal.dir / name;
}

U1Jobs::Queued for_printer(const std::string &printer, const std::string &file_name)
{
    U1Jobs::Queued entry;
    entry.printer          = printer;
    entry.printer_name     = "Printer preset";
    entry.printer_model    = "Model";
    entry.origin.file_name = file_name;
    return entry;
}

const std::string DIGEST(64, 'a');

} // namespace

TEST_CASE("A queued file waits in the order it was added and reads back as written", "[U1Jobs][Queue]")
{
    ScratchJournal journal;
    const fs::path file = prepared_file(journal, "a.gcode.txt", "G1 X1\n");
    const auto first  = U1Jobs::queue_add(for_printer("http://192.168.1.50:7125/", "first.gcode"), file, DIGEST);
    const auto second = U1Jobs::queue_add(for_printer("192.168.1.50", "second.gcode"), file, DIGEST);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    const std::vector<U1Jobs::Queued> waiting = U1Jobs::queue("192.168.1.50");
    REQUIRE(waiting.size() == 2);
    CHECK(waiting[0].id == first->id);
    CHECK(waiting[1].id == second->id);
    CHECK(waiting[0].printer == "192.168.1.50:7125");
    CHECK(waiting[0].printer_model == "Model");
    CHECK(waiting[0].origin.file_name == "first.gcode");
    CHECK(waiting[0].bytes == 6);
    CHECK(fs::exists(U1Jobs::queued_file(waiting[0])));
}

TEST_CASE("Queue entries are not job records", "[U1Jobs][Queue]")
{
    ScratchJournal journal;
    const fs::path file = prepared_file(journal, "a.gcode.txt", "G1 X1\n");
    REQUIRE(U1Jobs::queue_add(for_printer("192.168.1.50", "first.gcode"), file, DIGEST).has_value());
    std::vector<std::string> unreadable;
    CHECK(U1Jobs::load_all(&unreadable).empty());
    CHECK(unreadable.empty());
    CHECK_FALSE(U1Jobs::unresolved("192.168.1.50").has_value());
}

TEST_CASE("A queue lists only the entries of the printer asked for", "[U1Jobs][Queue]")
{
    ScratchJournal journal;
    const fs::path file = prepared_file(journal, "a.gcode.txt", "G1 X1\n");
    REQUIRE(U1Jobs::queue_add(for_printer("192.168.1.50", "one.gcode"), file, DIGEST).has_value());
    REQUIRE(U1Jobs::queue_add(for_printer("192.168.1.60", "other.gcode"), file, DIGEST).has_value());
    CHECK(U1Jobs::queue("192.168.1.50").size() == 1);
    CHECK(U1Jobs::queue("192.168.1.60").size() == 1);
    CHECK(U1Jobs::queue().size() == 2);
}

TEST_CASE("Moving a queue entry changes places with its neighbour on the same printer", "[U1Jobs][Queue]")
{
    ScratchJournal journal;
    const fs::path file = prepared_file(journal, "a.gcode.txt", "G1 X1\n");
    const auto a     = U1Jobs::queue_add(for_printer("192.168.1.50", "a.gcode"), file, DIGEST);
    const auto other = U1Jobs::queue_add(for_printer("192.168.1.60", "other.gcode"), file, DIGEST);
    const auto b     = U1Jobs::queue_add(for_printer("192.168.1.50", "b.gcode"), file, DIGEST);
    REQUIRE(a.has_value());
    REQUIRE(other.has_value());
    REQUIRE(b.has_value());
    CHECK(U1Jobs::queue_move(b->id, true));
    std::vector<U1Jobs::Queued> waiting = U1Jobs::queue("192.168.1.50");
    REQUIRE(waiting.size() == 2);
    CHECK(waiting[0].id == b->id);
    CHECK(waiting[1].id == a->id);
    // The first of a printer has nothing before it.
    CHECK_FALSE(U1Jobs::queue_move(b->id, true));
    CHECK(U1Jobs::queue_move(b->id, false));
    waiting = U1Jobs::queue("192.168.1.50");
    REQUIRE(waiting.size() == 2);
    CHECK(waiting[0].id == a->id);
}

TEST_CASE("Removing a queue entry takes its file away", "[U1Jobs][Queue]")
{
    ScratchJournal journal;
    const fs::path file  = prepared_file(journal, "a.gcode.txt", "G1 X1\n");
    const auto     entry = U1Jobs::queue_add(for_printer("192.168.1.50", "a.gcode"), file, DIGEST);
    REQUIRE(entry.has_value());
    const fs::path kept = U1Jobs::queued_file(*entry);
    CHECK(U1Jobs::queue_remove(entry->id));
    CHECK_FALSE(fs::exists(kept));
    CHECK(U1Jobs::queue().empty());
    CHECK_FALSE(U1Jobs::queued(entry->id).has_value());
    CHECK_FALSE(U1Jobs::queue_remove(entry->id));
}

TEST_CASE("An empty file, a file without a digest or an entry without a printer is not queued", "[U1Jobs][Queue]")
{
    ScratchJournal journal;
    const fs::path empty = prepared_file(journal, "empty.gcode.txt", "");
    const fs::path file  = prepared_file(journal, "a.gcode.txt", "G1 X1\n");
    CHECK_FALSE(U1Jobs::queue_add(for_printer("192.168.1.50", "a.gcode"), empty, DIGEST).has_value());
    CHECK_FALSE(U1Jobs::queue_add(for_printer("192.168.1.50", "a.gcode"), file, "abc").has_value());
    CHECK_FALSE(U1Jobs::queue_add(for_printer("", "a.gcode"), file, DIGEST).has_value());
    CHECK(U1Jobs::queue().empty());
}

TEST_CASE("Moving a queue entry writes only the entries whose place changes", "[U1Jobs][Queue]")
{
    ScratchJournal journal;
    const fs::path file  = prepared_file(journal, "a.gcode.txt", "G1 X1\n");
    const auto     a     = U1Jobs::queue_add(for_printer("192.168.1.50", "a.gcode"), file, DIGEST);
    const auto     other = U1Jobs::queue_add(for_printer("192.168.1.60", "other.gcode"), file, DIGEST);
    const auto     b     = U1Jobs::queue_add(for_printer("192.168.1.50", "b.gcode"), file, DIGEST);
    REQUIRE(a.has_value());
    REQUIRE(other.has_value());
    REQUIRE(b.has_value());
    // The other printer's entry cannot be written: a move that leaves its place alone must not need to.
    const fs::path untouched = journal.dir / "queue" / (other->id + ".json");
    const std::time_t stamp  = fs::last_write_time(untouched) - 100;
    fs::last_write_time(untouched, stamp);
    CHECK(U1Jobs::queue_move(a->id, false));
    CHECK(fs::last_write_time(untouched) == stamp);
    const std::vector<U1Jobs::Queued> waiting = U1Jobs::queue("192.168.1.50");
    REQUIRE(waiting.size() == 2);
    CHECK(waiting[0].id == b->id);
    CHECK(waiting[1].id == a->id);
}

TEST_CASE("A job's record keeps the digest of the file as it was handed over", "[U1Jobs]")
{
    ScratchJournal journal;
    U1Jobs::Job    job = new_job();
    job.source_sha256  = std::string(64, 'b');
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Uploading));
    const auto read = U1Jobs::get(job.id);
    REQUIRE(read.has_value());
    CHECK(read->source_sha256 == std::string(64, 'b'));
    CHECK(read->sha256 == SHA);
}

TEST_CASE("Plates of a project count what the printer reported apart from what a person judged", "[U1Jobs][Plates]")
{
    const std::string project = "/home/someone/models/toys.3mf";
    auto job = [&project](int plate, U1Jobs::State state, const std::string &assessment, const std::string &of = {}) {
        U1Jobs::Job made       = new_job();
        made.origin.project    = of.empty() ? project : of;
        made.origin.plate      = plate;
        made.state             = state;
        made.assessment        = assessment;
        return made;
    };
    const std::vector<U1Jobs::Job> jobs = {
        job(2, U1Jobs::State::Completed, "success"),
        job(2, U1Jobs::State::Completed, ""),
        job(2, U1Jobs::State::Completed, "failed"),
        job(2, U1Jobs::State::Printing, ""),
        job(1, U1Jobs::State::Cancelled, "partial"),
        job(1, U1Jobs::State::Failed, ""),
        job(1, U1Jobs::State::Uploaded, ""),
        job(1, U1Jobs::State::Held, ""),
        job(3, U1Jobs::State::Completed, "success", "/home/someone/models/other.3mf"),
        job(0, U1Jobs::State::Completed, "success"),
    };
    const std::vector<U1Jobs::PlateProgress> plates = U1Jobs::plate_progress(jobs, project);
    REQUIRE(plates.size() == 2);
    CHECK(plates[0].plate == 1);
    CHECK(plates[0].waiting == 2);
    CHECK(plates[0].stopped == 2);
    CHECK(plates[0].printed == 0);
    CHECK(plates[0].accepted == 0);
    CHECK(plates[0].rejected == 1);
    CHECK(plates[1].plate == 2);
    CHECK(plates[1].printing == 1);
    CHECK(plates[1].printed == 3);
    CHECK(plates[1].accepted == 1);
    CHECK(plates[1].rejected == 1);
    CHECK(plates[1].stopped == 0);
}

TEST_CASE("A project never saved has no plate counts", "[U1Jobs][Plates]")
{
    U1Jobs::Job made  = new_job();
    made.origin.plate = 1;
    made.state        = U1Jobs::State::Completed;
    CHECK(U1Jobs::plate_progress({made}, "").empty());
}

TEST_CASE("A person's verdict on a plate's print is counted whatever the printer reported", "[U1Jobs][Plates]")
{
    // The two are kept apart on purpose: a print the printer called cancelled can still be one the person accepts.
    U1Jobs::Job made    = new_job();
    made.origin.project = "/home/someone/models/toys.3mf";
    made.origin.plate   = 1;
    made.state          = U1Jobs::State::Cancelled;
    made.assessment     = "success";
    const std::vector<U1Jobs::PlateProgress> plates = U1Jobs::plate_progress({made}, made.origin.project);
    REQUIRE(plates.size() == 1);
    CHECK(plates[0].stopped == 1);
    CHECK(plates[0].printed == 0);
    CHECK(plates[0].accepted == 1);
}

TEST_CASE("The folder of job records says when it last changed", "[U1Jobs][Plates]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Uploading));
    CHECK(U1Jobs::journal_changed_ms() > 0);
}

TEST_CASE("No job is being sent while no send holds a printer", "[U1Jobs][Plates]")
{
    CHECK_FALSE(U1Jobs::sending_any());
}

TEST_CASE("Every record written moves the journal's count on", "[U1Jobs][Plates]")
{
    ScratchJournal           scratch;
    const unsigned long long before = U1Jobs::journal_generation();
    U1Jobs::Job              job    = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Uploading));
    const unsigned long long after_one = U1Jobs::journal_generation();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Verifying));
    CHECK(after_one > before);
    CHECK(U1Jobs::journal_generation() > after_one);
}

TEST_CASE("The pauses and custom G-code of a file are read with their layer, height and commands", "[U1Jobs]")
{
    ScratchJournal scratch;
    // As the slicer writes them: the marker, what the event runs, an empty line.
    scratch.write("e.gcode", "G28\n; CHANGE_LAYER\n; Z_HEIGHT: 0.25\nG1 X1\n; CHANGE_LAYER\n; Z_HEIGHT: 0.45\n; PAUSE_PRINTING\nM600\n\nG1 X2\n"
                                   "; CHANGE_LAYER\n; Z_HEIGHT: 0.65\n; CUSTOM_GCODE\nM400\nPARK_FOR_INSERT ; nut\n\n; PAUSE_PRINTING\n\nG1 X3\n");
    const auto facts = U1Jobs::read_gcode_facts(scratch.dir / "e.gcode");
    REQUIRE(facts.layer_events.size() == 3);
    CHECK(facts.layer_events_complete);
    CHECK(facts.layer_events[0].pause);
    CHECK(facts.layer_events[0].layer == 2);
    CHECK(facts.layer_events[0].gcode == "M600\n");
    CHECK_FALSE(facts.layer_events[1].pause);
    CHECK(facts.layer_events[1].layer == 3);
    CHECK(facts.layer_events[1].gcode == "M400\nPARK_FOR_INSERT ; nut\n");
    // A pause for which the slicer wrote nothing: the preset has no pause G-code.
    CHECK(facts.layer_events[2].pause);
    CHECK(facts.layer_events[2].gcode.empty());
    // The events' commands are among the file's commands as before.
    CHECK(facts.commands.count("M600") == 1);
    CHECK(facts.commands.count("PARK_FOR_INSERT") == 1);

    CHECK(U1Jobs::read_gcode_facts(scratch.dir / "missing.gcode").layer_events.empty());

    // The markers of the slicer's other set, and a custom G-code that no empty line follows: it ends at the object's comment.
    scratch.write("o.gcode", ";LAYER_CHANGE\n;Z:0.25\nG1 X1\n;LAYER_CHANGE\n;Z:0.45\n;PAUSE_PRINT\nM600\n\n;LAYER_CHANGE\n;Z:0.65\n;CUSTOM_GCODE\nM400\nPARK_FOR_INSERT\n; printing object A id:0 copy 0\nG1 X2\n");
    const auto other = U1Jobs::read_gcode_facts(scratch.dir / "o.gcode");
    REQUIRE(other.layer_events.size() == 2);
    CHECK(other.layer_events[0].pause);
    CHECK(other.layer_events[0].layer == 2);
    CHECK(other.layer_events[0].gcode == "M600\n");
    CHECK_FALSE(other.layer_events[1].pause);
    CHECK(other.layer_events[1].layer == 3);
    CHECK(other.layer_events[1].gcode == "M400\nPARK_FOR_INSERT\n");
}

TEST_CASE("A file with carriage returns gives the same layer events, and its commands are read as before", "[U1Jobs]")
{
    ScratchJournal scratch;
    const std::string lf = ";LAYER_CHANGE\n;Z:0.25\nG1 X1\n;LAYER_CHANGE\n;Z:0.45\n;PAUSE_PRINT\nM600\n\n;CUSTOM_GCODE\nPARK_FOR_INSERT\n; printing object A id:0 copy 0\nG1 X2\n";
    std::string       crlf;
    for (const char c : lf)
        crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    scratch.write("lf.gcode", lf);
    scratch.write("crlf.gcode", crlf);
    const auto plain  = U1Jobs::read_gcode_facts(scratch.dir / "lf.gcode");
    const auto dos    = U1Jobs::read_gcode_facts(scratch.dir / "crlf.gcode");
    REQUIRE(plain.layer_events.size() == 2);
    REQUIRE(dos.layer_events.size() == 2);
    CHECK(dos.layer_events[0].gcode == "M600\n");
    CHECK(dos.layer_events[0].layer == 2);
    CHECK(dos.layer_events[1].gcode == "PARK_FOR_INSERT\n");
    // Every command of the file with line feeds is a command of the other too.
    for (const std::string &command : plain.commands)
        CHECK(dos.commands.count(command) == 1);
}

TEST_CASE("An event that runs on past the lines read of it is marked as cut short", "[U1Jobs]")
{
    ScratchJournal scratch;
    std::string    text = ";LAYER_CHANGE\n;Z:0.25\n;CUSTOM_GCODE\n";
    for (int i = 0; i < 70; ++i)
        text += "G4 P1\n";
    text += "\n;CUSTOM_GCODE\nG4 P1\n\n";
    scratch.write("long.gcode", text);
    const auto facts = U1Jobs::read_gcode_facts(scratch.dir / "long.gcode");
    REQUIRE(facts.layer_events.size() == 2);
    CHECK(facts.layer_events[0].cut_short);
    CHECK_FALSE(facts.layer_events[1].cut_short);
}

TEST_CASE("A job whose Start lost to another print is told apart from a held one", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job("192.168.1.50:7125");
    job.start_sent     = true;
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Starting));
    const std::string other = "gcodes/someone-elses-benchy.gcode";

    const auto verdict = [&job](std::initializer_list<std::pair<const char *, std::string>> reads) {
        U1Jobs::OtherPrintWatch watch;
        for (const auto &read : reads)
            watch.saw(job, read.first, read.second);
        return watch.verdict();
    };

    SECTION("only the same other file running on the last three reads says so")
    {
        CHECK(verdict({{"printing", other}, {"printing", other}, {"printing", other}}) == U1Jobs::State::OtherPrint);
        CHECK(verdict({{"standby", ""}, {"", ""}, {"printing", other}, {"paused", other}, {"printing", other}}) == U1Jobs::State::OtherPrint);
        // Too few reads, or not the last ones.
        CHECK(verdict({{"printing", other}, {"printing", other}}) == U1Jobs::State::Held);
        CHECK(verdict({{"printing", other}, {"printing", other}, {"printing", other}, {"complete", other}}) == U1Jobs::State::Held);
        CHECK(verdict({{"printing", other}, {"printing", other}, {"printing", other}, {"", ""}}) == U1Jobs::State::Held);
        // A read in between that says otherwise starts the count again.
        CHECK(verdict({{"printing", other}, {"printing", other}, {"standby", other}, {"printing", other}, {"printing", other}}) == U1Jobs::State::Held);
        // Two different other files are not one print.
        CHECK(verdict({{"printing", other}, {"printing", other}, {"printing", "gcodes/a-third.gcode"}}) == U1Jobs::State::Held);
        // Its own file is never "another print", with or without the folder; nor is a read with no file name.
        CHECK(verdict({{"printing", job.remote_path}, {"printing", job.remote_path}, {"printing", job.remote_path}}) == U1Jobs::State::Held);
        CHECK(verdict({{"printing", "gcodes/" + job.remote_path}, {"printing", other}, {"printing", other}}) == U1Jobs::State::Held);
        CHECK(verdict({{"printing", ""}, {"printing", ""}, {"printing", ""}}) == U1Jobs::State::Held);
        CHECK(verdict({{"PRINTING", other}, {"PRINTING", other}, {"PRINTING", other}}) == U1Jobs::State::Held);
        CHECK(verdict({}) == U1Jobs::State::Held);
        CHECK(U1Jobs::file_leaf(other) == "someone-elses-benchy.gcode");
        CHECK(U1Jobs::file_leaf("plain.gcode") == "plain.gcode");
    }

    SECTION("on a plate it counts as stopped on the way, not as waiting")
    {
        job.origin.project = "/tmp/p.3mf";
        job.origin.plate   = 2;
        job.state          = U1Jobs::State::OtherPrint;
        const auto plates = U1Jobs::plate_progress({job}, "/tmp/p.3mf");
        REQUIRE(plates.size() == 1);
        CHECK(plates.front().stopped == 1);
        CHECK(plates.front().waiting == 0);
    }

    SECTION("it does not hold the printer, is kept under its own name, and is read back")
    {
        REQUIRE(U1Jobs::save(job, U1Jobs::State::OtherPrint, "The printer is running another file."));
        CHECK_FALSE(job.unresolved());
        CHECK_FALSE(U1Jobs::unresolved("192.168.1.50").has_value());
        CHECK(std::string(U1Jobs::state_name(U1Jobs::State::OtherPrint)) == "OTHER_PRINT_RUNNING");
        const auto jobs = U1Jobs::load_all();
        REQUIRE(jobs.size() == 1);
        CHECK(jobs.front().state == U1Jobs::State::OtherPrint);
        CHECK(jobs.front().start_sent);
    }
}

TEST_CASE("The job records shared with the companion are read, and written back unchanged", "[U1Jobs]")
{
    const fs::path shared = fs::path(std::string(TEST_DATA_DIR)) / "u1_job_records";
    const std::string folder = GENERATE("desktop-written", "derived");
    std::vector<fs::path> files;
    for (fs::directory_iterator it(shared / folder), end; it != end; ++it)
        if (it->path().extension() == ".json")
            files.push_back(it->path());
    REQUIRE_FALSE(files.empty());
    for (const fs::path &file : files) {
        DYNAMIC_SECTION(folder << "/" << file.filename().string())
        {
            ScratchJournal             scratch;
            boost::nowide::ifstream    in(file.string());
            const nlohmann::json       given = nlohmann::json::parse(in, nullptr, false);
            REQUIRE(given.is_object());
            const std::string id = given.at("jobId").get<std::string>();
            fs::copy_file(file, scratch.dir / (id + ".json"));

            std::vector<std::string> unreadable;
            auto                     jobs = U1Jobs::load_all(&unreadable);
            CHECK(unreadable.empty());
            REQUIRE(jobs.size() == 1);
            U1Jobs::Job &job = jobs.front();
            CHECK(std::string(U1Jobs::state_name(job.state)) == given.at("state").get<std::string>());
            CHECK(job.start_sent == given.at("startSent").get<bool>());

            // Written again in the state it is in: every key the file holds comes back with the value it had.
            REQUIRE(U1Jobs::save(job, job.state));
            boost::nowide::ifstream back((scratch.dir / (id + ".json")).string());
            const nlohmann::json    written = nlohmann::json::parse(back, nullptr, false);
            REQUIRE(written.is_object());
            for (const auto &[key, value] : given.items()) {
                INFO("key " << key);
                REQUIRE(written.contains(key));
                if (key == "events") {
                    // A record whose last note is not its state gets the state noted once more; nothing before it changes.
                    REQUIRE(written[key].size() >= value.size());
                    for (size_t i = 0; i < value.size(); ++i)
                        CHECK(written[key][i] == value[i]);
                } else
                    CHECK(written[key] == value);
            }
        }
    }
}

TEST_CASE("The records neither app may trust are listed as unreadable and left as they are", "[U1Jobs]")
{
    const fs::path        shared = fs::path(std::string(TEST_DATA_DIR)) / "u1_job_records" / "untrustworthy";
    std::vector<fs::path> files;
    for (fs::directory_iterator it(shared), end; it != end; ++it)
        if (it->path().extension() == ".json")
            files.push_back(it->path());
    REQUIRE_FALSE(files.empty());
    const auto bytes_of = [](const fs::path &path) {
        boost::nowide::ifstream in(path.string(), std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    for (const fs::path &file : files) {
        DYNAMIC_SECTION(file.filename().string())
        {
            ScratchJournal scratch;
            // Under the name a good record of that id would have, where the file says one; else under its own.
            const nlohmann::json given = nlohmann::json::parse(bytes_of(file), nullptr, false);
            const std::string    name  = given.is_object() && given.contains("jobId") && given["jobId"].is_string() &&
                                                 given["jobId"].get<std::string>().find('/') == std::string::npos && !given["jobId"].get<std::string>().empty() ?
                                             given["jobId"].get<std::string>() + ".json" :
                                             file.filename().string();
            fs::copy_file(file, scratch.dir / name);
            std::vector<std::string> unreadable;
            CHECK(U1Jobs::load_all(&unreadable).empty());
            CHECK(unreadable.size() == 1);
            CHECK(bytes_of(scratch.dir / name) == bytes_of(file));
        }
    }
}

TEST_CASE("The readiness cases shared with the companion get the answers they name", "[U1Jobs]")
{
    const fs::path shared = fs::path(std::string(TEST_DATA_DIR)) / "u1_readiness_cases";
    const auto     load   = [&](const char *name) {
        boost::nowide::ifstream in((shared / name).string());
        return nlohmann::json::parse(in, nullptr, false);
    };

    SECTION("what a prepared file says about itself")
    {
        const nlohmann::json all = load("gcode-facts.json");
        REQUIRE(all.is_object());
        REQUIRE(all.at("cases").size() >= 16);
        ScratchJournal scratch;
        for (const nlohmann::json &c : all["cases"]) {
            INFO("case: " << c.at("name").get<std::string>());
            scratch.write("case.gcode", c.at("text").get<std::string>());
            const U1Jobs::GcodeFacts facts = U1Jobs::read_gcode_facts(scratch.dir / "case.gcode");
            CHECK(facts.printer_model == c.at("printer_model").get<std::string>());
            CHECK(facts.nozzles == c.at("nozzles").get<std::vector<double>>());
            CHECK(facts.commands == c.at("commands").get<std::set<std::string>>());
            CHECK(facts.commands_complete == c.at("commands_complete").get<bool>());
            if (c.contains("nozzles_plain"))
                CHECK(facts.nozzles_plain == c["nozzles_plain"].get<bool>());
        }
    }

    SECTION("when a Snapmaker U1 may be sent a start")
    {
        // The names the cases use, in the order of U1Jobs::Blocker::Kind.
        static const char *const KINDS[] = {"None", "WrongModel", "PrinterUnreachable", "PrinterNotIdle", "ToolheadUnknown", "ToolheadEmpty", "NozzleUnknown",
                                            "NozzleMismatch", "ChangerNotReady", "LaneUnknown", "LaneEmpty", "FileNotChecked", "RefusedCommand"};
        REQUIRE(int(U1Jobs::Blocker::Kind::RefusedCommand) == 12);
        const nlohmann::json all = load("u1-start.json");
        REQUIRE(all.is_object());
        REQUIRE(all.at("cases").size() >= 47);
        for (const nlohmann::json &c : all["cases"]) {
            INFO("case: " << c.at("name").get<std::string>());
            U1Jobs::GcodeFacts facts;
            facts.printer_model       = c.at("facts").at("printer_model").get<std::string>();
            facts.nozzles             = c.at("facts").at("nozzles").get<std::vector<double>>();
            facts.nozzles_plain       = c.at("facts").value("nozzles_plain", true);
            const U1Jobs::Blocker got = U1Jobs::start_blocker(facts, c.at("status"), c.at("map").get<std::vector<int>>(), c.at("start").get<bool>());
            const nlohmann::json &want = c.at("expect");
            CHECK(std::string(KINDS[int(got.kind)]) == want.at("kind").get<std::string>());
            if (want.contains("detail"))
                CHECK(got.detail == want["detail"].get<std::string>());
            if (want.contains("filament"))
                CHECK(got.filament == want["filament"].get<int>());
            if (want.contains("toolhead"))
                CHECK(got.toolhead == want["toolhead"].get<int>());
            if (want.contains("sliced"))
                CHECK_THAT(got.sliced, Catch::Matchers::WithinAbs(want["sliced"].get<double>(), 1e-9));
            if (want.contains("fitted"))
                CHECK_THAT(got.fitted, Catch::Matchers::WithinAbs(want["fitted"].get<double>(), 1e-9));
        }
    }
}

TEST_CASE("A nozzle line that is not plain numbers is never started", "[U1Jobs]")
{
    // The same lines as the companion's test (jobs/ReadinessTest.kt): what a file may say and still be started.
    ScratchJournal scratch;
    const auto     facts = [&](const std::string &line) {
        scratch.write("nozzles.gcode", "; printer_model = Snapmaker U1\n; nozzle_diameter = " + line + "\n");
        return U1Jobs::read_gcode_facts(scratch.dir / "nozzles.gcode");
    };
    const nlohmann::json status = nlohmann::json::parse(R"({"print_stats": {"state": "standby", "filename": ""},
        "print_task_config": {"filament_exist": [true, true, true, true]}, "extruder": {"nozzle_diameter": 0.4},
        "extruder1": {"nozzle_diameter": 0.4}, "extruder2": {"nozzle_diameter": 0.4}, "extruder3": {"nozzle_diameter": 0.4}})");
    const std::string line = GENERATE(as<std::string>{}, "0x1p-2", "0x1p-1070,0.4", "abc,0.4,0.6", "0.4mm", "0.4e", "nan", "inf", "1e400", "1e-320",
                                      "0.4,,0.4", "", "0.4;0.4", "0.4 0.4");
    INFO("not plain: " << line);
    const U1Jobs::GcodeFacts read = facts(line);
    CHECK_FALSE(read.nozzles_plain);
    const U1Jobs::Blocker refused = U1Jobs::start_blocker(read, status, {0, 1}, true);
    CHECK(refused.kind == U1Jobs::Blocker::Kind::FileNotChecked);
    CHECK(refused.detail == "nozzle_diameter");
    // Sending without starting, and a start that maps no filament, compare no nozzle and are not held up.
    CHECK(U1Jobs::start_blocker(read, status, {0, 1}, false).kind == U1Jobs::Blocker::Kind::None);
    CHECK(U1Jobs::start_blocker(read, status, {-1}, true).kind == U1Jobs::Blocker::Kind::None);
}

TEST_CASE("A nozzle line of plain numbers is started as before", "[U1Jobs]")
{
    ScratchJournal    scratch;
    const std::string plain = GENERATE(as<std::string>{}, "0.4,0.4", " 0.4 , 0.6\r", "+0.4,-.5,4.,1e0", "0.40");
    INFO("plain: " << plain);
    scratch.write("nozzles.gcode", "; printer_model = Snapmaker U1\n; nozzle_diameter = " + plain + "\n");
    CHECK(U1Jobs::read_gcode_facts(scratch.dir / "nozzles.gcode").nozzles_plain);
}

TEST_CASE("A file with no nozzle line counts as plain", "[U1Jobs]")
{
    ScratchJournal scratch;
    scratch.write("own.gcode", "G28\n");
    CHECK(U1Jobs::read_gcode_facts(scratch.dir / "own.gcode").nozzles_plain);
}

TEST_CASE("A nozzle size too small to hold is left out whatever the C library does with it, and a zero stays", "[U1Jobs]")
{
    ScratchJournal scratch;
    // Too small for any number; too small for a normal one, written inexactly and exactly.
    scratch.write("small.gcode", "; nozzle_diameter = 1e-400,0.4,0x1p-5000,1e-320,0x1p-1070,0.6\n");
    CHECK(U1Jobs::read_gcode_facts(scratch.dir / "small.gcode").nozzles == std::vector<double>{0.4, 0.6});
    scratch.write("zero.gcode", "; nozzle_diameter = 0,0.0,0e5,0x0p3,-0.0e9,0.4\n");
    CHECK(U1Jobs::read_gcode_facts(scratch.dir / "zero.gcode").nozzles == std::vector<double>{0., 0., 0., 0., -0., 0.4});
}

TEST_CASE("A job's notebook is kept in its record and read back", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Completed));
    const auto written = U1Jobs::set_notebook(job.id, "Tiles blended evenly.", {" perfect ", "first layer", "perfect", ""}, {"1.jpg", "camera-2.png"});
    REQUIRE(written);
    CHECK(written->tags == std::vector<std::string>{"perfect", "first layer"}); // trimmed, repeats and empties dropped
    const auto back = U1Jobs::get(job.id);
    REQUIRE(back);
    CHECK(back->notes == "Tiles blended evenly.");
    CHECK(back->tags == std::vector<std::string>{"perfect", "first layer"});
    CHECK(back->photos == std::vector<std::string>{"1.jpg", "camera-2.png"});
    CHECK(back->state == U1Jobs::State::Completed); // the notebook changes nothing else
    CHECK(back->events.back().first == "notebook"); // logged as a verdict is ("judged: ...")
}

TEST_CASE("A notebook outside its bounds is refused and the record is left as it was", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Completed));
    REQUIRE(U1Jobs::set_notebook(job.id, "kept", {"tag"}, {}));
    CHECK_FALSE(U1Jobs::set_notebook(job.id, std::string(U1Jobs::kMaxNoteChars + 1, 'x'), {}, {}));
    CHECK_FALSE(U1Jobs::set_notebook(job.id, "", {std::string(U1Jobs::kMaxTagChars + 1, 't')}, {}));
    std::vector<std::string> many;
    for (size_t i = 0; i <= U1Jobs::kMaxTags; ++i)
        many.push_back("t" + std::to_string(i));
    CHECK_FALSE(U1Jobs::set_notebook(job.id, "", many, {}));
    CHECK_FALSE(U1Jobs::set_notebook(job.id, "", {}, {"../escape.jpg"}));
    CHECK_FALSE(U1Jobs::set_notebook(job.id, "", {}, {".hidden.jpg"}));
    CHECK_FALSE(U1Jobs::set_notebook(job.id, "", {}, {"photo.exe"}));
    CHECK_FALSE(U1Jobs::set_notebook("not-a-job", "", {}, {}));
    const auto back = U1Jobs::get(job.id);
    REQUIRE(back);
    CHECK(back->notes == "kept");
    CHECK(back->tags == std::vector<std::string>{"tag"});
}

TEST_CASE("A record written before the notebook, or with a malformed notebook, still reads", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Completed));
    const fs::path path = scratch.dir / (job.id + ".json");
    nlohmann::json doc;
    {
        boost::nowide::ifstream in(path.string());
        in >> doc;
    }
    doc.erase("notes");
    doc["tags"]   = {"ok", 7, std::string(U1Jobs::kMaxTagChars + 1, 'x')};
    doc["photos"] = {"fine.jpg", "../bad.jpg"};
    scratch.write(job.id + ".json", doc.dump());
    const auto back = U1Jobs::get(job.id);
    REQUIRE(back);
    CHECK(back->notes.empty());
    CHECK(back->tags == std::vector<std::string>{"ok"});
    CHECK(back->photos == std::vector<std::string>{"fine.jpg"});
}

TEST_CASE("Changing a notebook's photos keeps those another window added", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Completed));
    REQUIRE(U1Jobs::set_notebook(job.id, "", {}, {"a.jpg", "b.jpg"}));
    // One window opened with a and b; meanwhile another added c.
    REQUIRE(U1Jobs::update_notebook(job.id, "", {}, {}, {"c.jpg"}));
    // The first window removes a and adds d: c is kept.
    const auto after = U1Jobs::update_notebook(job.id, "note", {}, {"a.jpg"}, {"d.jpg"});
    REQUIRE(after);
    CHECK(after->photos == std::vector<std::string>{"b.jpg", "c.jpg", "d.jpg"});
    // More than a print keeps is refused, and the record stays as it was.
    CHECK_FALSE(U1Jobs::update_notebook(job.id, "", {}, {}, {"e.jpg", "f.jpg", "g.jpg", "h.jpg", "i.jpg", "j.jpg"}));
    CHECK(U1Jobs::get(job.id)->photos.size() == 3);
}

TEST_CASE("Notes too long are cut at a whole character", "[U1Jobs]")
{
    const std::string two_byte = "\xC3\xA9"; // é
    std::string       text;
    for (int i = 0; i < 10; ++i)
        text += two_byte;
    CHECK(U1Jobs::utf8_prefix(text, 5) == text.substr(0, 4)); // not 5: that would split the third character
    CHECK(U1Jobs::utf8_prefix(text, 6) == text.substr(0, 6));
    CHECK(U1Jobs::utf8_prefix("plain", 99) == "plain");
}

TEST_CASE("A first-layer photo is added without touching the notebook, and its observation kept apart", "[U1Jobs]")
{
    ScratchJournal scratch;
    U1Jobs::Job    job = new_job();
    REQUIRE(U1Jobs::save(job, U1Jobs::State::Printing));
    REQUIRE(U1Jobs::set_notebook(job.id, "my words", {"first layer"}, {"a.jpg"}));
    const std::string name = std::string(U1Jobs::kFirstLayerPrefix) + "1.jpg";
    const auto added = U1Jobs::add_photo(job.id, name);
    REQUIRE(added);
    CHECK(added->photos == std::vector<std::string>{"a.jpg", name});
    CHECK(added->notes == "my words");
    CHECK(added->state == U1Jobs::State::Printing);
    CHECK_FALSE(U1Jobs::add_photo(job.id, "../x.jpg"));
    REQUIRE(U1Jobs::set_observation(job.id, "The first layer is even; one corner looks lifted."));
    const auto back = U1Jobs::get(job.id);
    REQUIRE(back);
    CHECK(back->observation == "The first layer is even; one corner looks lifted.");
    CHECK(back->notes == "my words"); // the person's words are not touched
    CHECK(back->events.back().first == "first layer observed");
}
