#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <boost/filesystem/operations.hpp>
#include <fstream>
#include <string>
#include <vector>

#include "slic3r/Utils/PrinterCare.hpp"

using namespace Slic3r;
namespace PC = PrinterCare;
using Catch::Matchers::WithinAbs;

namespace {
constexpr long long DAY = 86400;
}

TEST_CASE("The makers' published care schedules are known for the U1 and the Centauri Carbon only", "[PrinterCare]")
{
    const auto u1 = PC::maker_items("Snapmaker U1");
    REQUIRE(u1.size() == 6);
    for (const PC::Item &item : u1) {
        CHECK(item.source == PC::Source::Maker);
        CHECK(item.every_days > 0);
        CHECK(item.every_hours == 0); // the makers give calendar intervals, not print hours
        CHECK_FALSE(item.source_url.empty());
        CHECK(item.source_read == "2026-12-10");
    }
    CHECK(PC::maker_items("Elegoo Centauri Carbon").size() == 1);
    CHECK(PC::maker_items("Elegoo Centauri Carbon (COSMOS AFC)").size() == 1);
    CHECK(PC::maker_items("Elegoo Centauri Carbon 2").empty()); // another printer
    CHECK(PC::maker_items("Bambu Lab X1 Carbon").empty());
    CHECK(PC::maker_items("").empty());
    CHECK_FALSE(PC::maker_calibration_notes("Snapmaker U1").empty());
}

TEST_CASE("A care item is due by the calendar, by print hours, or not known until it is first marked done", "[PrinterCare]")
{
    PC::Item monthly;
    monthly.id         = "m";
    monthly.every_days = 30;
    const long long now = 1796900000;

    CHECK(PC::status(monthly, nullptr, now, -1).state == PC::State::NotRecorded);

    PC::Done done;
    done.item_id = "m";
    done.when    = now - 10 * DAY;
    PC::Status st = PC::status(monthly, &done, now, -1);
    CHECK(st.state == PC::State::Ok);
    CHECK(st.seconds_left == 20 * DAY);

    done.when = now - 28 * DAY; // the last 3 days of a month (a tenth is less than 3 days)
    CHECK(PC::status(monthly, &done, now, -1).state == PC::State::DueSoon);
    done.when = now - 31 * DAY;
    st        = PC::status(monthly, &done, now, -1);
    CHECK(st.state == PC::State::Overdue);
    CHECK(st.seconds_left == -DAY);

    // Print hours come from the printer's own total at the time it was done and now.
    PC::Item hours;
    hours.id          = "h";
    hours.every_hours = 100;
    PC::Done d2;
    d2.item_id = "h";
    d2.when    = now - DAY;
    d2.print_s = 1000 * 3600;
    st = PC::status(hours, &d2, now, 1095 * 3600);
    CHECK(st.state == PC::State::DueSoon);
    CHECK(st.by_hours);
    CHECK_THAT(st.hours_since, WithinAbs(95., 1e-9));
    CHECK(PC::status(hours, &d2, now, 1101 * 3600).state == PC::State::Overdue);
    // The printer's total not known now, or not when it was done: print hours are not known, so it is not due by them.
    CHECK(PC::status(hours, &d2, now, -1).state == PC::State::Ok);
    CHECK_FALSE(PC::status(hours, &d2, now, -1).hours_went_back);
    // The printer's total now below the one recorded (its history cleared, or another printer): said, not counted.
    st = PC::status(hours, &d2, now, 500 * 3600);
    CHECK(st.hours_went_back);
    CHECK(st.hours_since < 0.);
    CHECK(st.state == PC::State::Ok);
    d2.print_s = -1;
    CHECK(PC::status(hours, &d2, now, 1101 * 3600).state == PC::State::Ok);

    PC::Item none;
    none.id = "n";
    CHECK(PC::status(none, &done, now, -1).state == PC::State::NoSchedule);
}

TEST_CASE("A care record keeps the user's schedules and what was done, and reads back what it wrote", "[PrinterCare]")
{
    namespace fs = boost::filesystem;
    const fs::path dir  = fs::temp_directory_path() / fs::unique_path("nia-care-%%%%-%%%%");
    const std::string path = PC::record_path(dir.string(), "192.168.1.243:80");
    CHECK(fs::path(path).filename().string() == "192.168.1.243_3a80.json");
    // Two keys never share a file: ':' and '_' are written differently.
    CHECK(PC::record_path(dir.string(), "a:b") != PC::record_path(dir.string(), "a_b"));

    PC::Record r;
    PC::Item   nozzle;
    nozzle.name       = "Nozzle";
    nozzle.every_days = 60;
    const std::string a = r.add_yours(nozzle);
    PC::Item   bed;
    bed.name        = "Bed";
    bed.every_hours = 200;
    const std::string b = r.add_yours(bed);
    CHECK(a == "yours-1");
    {
        PC::Record full;
        PC::Item   last;
        last.name       = "Last";
        last.every_days = 1;
        last.id         = "yours-999999999";
        full.yours.push_back(last);
        CHECK(full.add_yours(nozzle).empty()); // no id left that load() would read
        CHECK(full.yours.size() == 1);
    }
    CHECK(b == "yours-2");
    r.done.push_back({a, 1796000000, 3600, "replaced"});
    r.done.push_back({a, 1796500000, -1, ""});
    r.done.push_back({"u1-pogo-pins", 1796400000, -1, ""});
    r.total_s  = 7200;
    r.total_at = 1796500000;
    REQUIRE(r.save(path));

    bool damaged = true;
    const PC::Record back = PC::Record::load(path, &damaged);
    CHECK_FALSE(damaged);
    REQUIRE(back.yours.size() == 2);
    CHECK(back.yours[1].every_hours == 200);
    CHECK(back.done.size() == 3);
    CHECK(back.total_s == 7200);
    // Saving again replaces the file (on Windows too: a rename over an existing file), and reads back the new content.
    PC::Record again = back;
    again.done.push_back({b, 1796600000, -1, "second save"});
    REQUIRE(again.save(path));
    CHECK(PC::Record::load(path, &damaged).done.size() == 4);
    CHECK_FALSE(damaged);
    REQUIRE(back.save(path));
    CHECK(PC::Record::load(path, &damaged).done.size() == 3);
    // Nothing beyond what load() accepts is written: the file is left as it was.
    PC::Record huge = back;
    huge.done.assign(50001, PC::Done{a, 1796000000, -1, ""});
    CHECK_FALSE(huge.save(path));
    CHECK(PC::Record::load(path, &damaged).done.size() == 3);
    CHECK(back.total_at == 1796500000);
    // The total counts for the send window for a week after it was read, then not.
    CHECK(PC::fresh_total(back, 1796500000 + 7 * DAY) == 7200);
    CHECK(PC::fresh_total(back, 1796500000 + 7 * DAY + 1) == -1);
    CHECK(PC::fresh_total(back, 1796500000 - 1) == -1);
    CHECK(PC::fresh_total(PC::Record(), 1796500000) == -1);
    REQUIRE(back.last_done(a) != nullptr);
    CHECK(back.last_done(a)->when == 1796500000); // the latest
    CHECK(back.last_done("nothing") == nullptr);

    // Removing a schedule removes what was recorded for it.
    PC::Record edited = back;
    CHECK(edited.remove_yours(a));
    CHECK(edited.last_done(a) == nullptr);
    CHECK(edited.done.size() == 1);
    CHECK_FALSE(edited.remove_yours("u1-pogo-pins")); // only the user's own

    // A file that is not a record is read as empty and said to be damaged; nothing in it is used.
    { std::ofstream(path) << "not json"; }
    const PC::Record bad = PC::Record::load(path, &damaged);
    CHECK(damaged);
    CHECK(bad.done.empty());
    // Anything the app would not have written makes the whole record damaged; nothing in it is used.
    const char *odd[] = {
        R"({"yours":[{"id":"yours-1","name":"X","every_days":99999999}]})", // a schedule beyond kEveryMax
        R"({"done":[{"item":"yours-1","when":-5}]})",                       // a time before 1970
        R"({"yours":{"id":"yours-1"}})",                                     // not a list
        R"({"done":"none"})",                                                // not a list
        R"({"yours":[{"id":"yours-1","name":"X","every_days":7},{"id":"yours-1","name":"Y","every_days":7}]})", // one id twice
        R"({"yours":[{"id":"maker","name":"X","every_days":7}]})",          // not an id of the user's own
        R"({"yours":[{"id":"yours-x","name":"X","every_days":7}]})",        // not a number after "yours-"
        R"({"yours":[{"id":"yours-07","name":"X","every_days":7}]})",       // a leading zero, which add_yours never writes
        R"({"yours":[{"id":"yours-0","name":"X","every_days":7}]})",        // zero
        R"({"yours":[{"id":"yours-1","name":"X"}]})",                       // no schedule
        R"({"done":[{"item":"a","when":"yesterday"}]})",                    // not a time
        R"({"done":[1]})",                                                  // not an entry
        R"({"total_s":"lots","total_at":1})",                               // not a number
    };
    for (const char *text : odd) {
        { std::ofstream(path) << text; }
        const PC::Record back_odd = PC::Record::load(path, &damaged);
        CHECK(damaged);
        CHECK(back_odd.yours.empty());
        CHECK(back_odd.done.empty());
    }
    fs::remove_all(dir);
}

TEST_CASE("Only items recorded as done remind, and the worst one decides", "[PrinterCare]")
{
    const long long now   = 1796900000;
    const auto      items = PC::maker_items("Snapmaker U1");
    PC::Record      r;
    CHECK(PC::worst(items, r, now, -1) == PC::State::Ok); // nothing recorded: nothing is known to be due
    r.done.push_back({"u1-lead-screws", now - 89 * DAY, -1, ""});
    CHECK(PC::worst(items, r, now, -1) == PC::State::DueSoon);
    r.done.push_back({"u1-timing-belts", now - 40 * DAY, -1, ""});
    CHECK(PC::worst(items, r, now, -1) == PC::State::Overdue);
}

TEST_CASE("A record file the app would not have written is read as damaged and can be moved aside", "[PrinterCare]")
{
    namespace fs = boost::filesystem;
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("nia-care-%%%%-%%%%");
    fs::create_directories(dir);
    const std::string path = (dir / "printer.json").string();
    bool damaged = true;

    // No file: an empty record, not damaged.
    CHECK(PC::Record::load(path, &damaged).done.empty());
    CHECK_FALSE(damaged);

    // Larger than the app writes: damaged, whatever it holds.
    { std::ofstream(path) << R"({"done":[]})" << std::string(size_t(5) << 20, ' '); }
    PC::Record::load(path, &damaged);
    CHECK(damaged);

    // More done entries than the app writes: damaged, nothing used.
    {
        std::ofstream out(path);
        out << R"({"done":[)";
        for (int i = 0; i < 50001; ++i)
            out << (i ? "," : "") << R"({"item":"a","when":1796000000})";
        out << "]}";
    }
    CHECK(PC::Record::load(path, &damaged).done.empty());
    CHECK(damaged);

    // A folder where the record should be: damaged, not missing.
    const std::string folder = (dir / "folder.json").string();
    fs::create_directories(folder);
    PC::Record::load(folder, &damaged);
    CHECK(damaged);

    // The longest schedule the app writes is read back; one longer makes the record damaged.
    { std::ofstream(path) << R"({"yours":[{"id":"yours-2","name":"Y","every_hours":3650}]})"; }
    const PC::Record r = PC::Record::load(path, &damaged);
    CHECK_FALSE(damaged);
    REQUIRE(r.yours.size() == 1);
    CHECK(r.yours[0].every_hours == PC::kEveryMax);
    { std::ofstream(path) << R"({"yours":[{"id":"yours-2","name":"Y","every_hours":3651}]})"; }
    PC::Record::load(path, &damaged);
    CHECK(damaged);

    // Set aside: the file keeps its content under a new name, and the record's own name is free.
    { std::ofstream(path) << "not json"; }
    const std::string aside = PC::Record::set_aside(path, 1796900000);
    CHECK(aside == path + ".damaged-1796900000");
    CHECK_FALSE(fs::exists(path));
    CHECK(fs::exists(aside));
    // Never over an earlier one: a second in the same second gets the next free name.
    { std::ofstream(path) << "not json either"; }
    CHECK(PC::Record::set_aside(path, 1796900000) == path + ".damaged-1796900000-2");
    CHECK_FALSE(fs::exists(path));
    CHECK(fs::exists(aside));
    fs::remove_all(dir);
}
