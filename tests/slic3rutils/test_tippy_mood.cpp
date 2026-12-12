#include <catch2/catch_test_macros.hpp>

#include "slic3r/Utils/TippyMood.hpp"

using namespace Slic3r;
using Tippy::Cause;
using Tippy::Mood;

namespace {
Tippy::Printer printer(const char *name, Fleet::Look look, double progress = 0.)
{
    Tippy::Printer p;
    p.name     = name;
    p.look     = look;
    p.progress = progress;
    return p;
}
} // namespace

TEST_CASE("Tippy: idle with nothing going on, asleep when the person is away", "[Tippy]")
{
    Tippy::Inputs in;
    in.printers = {printer("U1", Fleet::Look::Ready), printer("CC1", Fleet::Look::Offline)};
    auto v      = Tippy::decide(in);
    CHECK(v.mood == Mood::Idle);
    REQUIRE(v.causes.size() == 1);
    CHECK(v.causes[0].kind == Cause::Kind::Quiet);
    CHECK(v.causes[0].count == 2);
    CHECK(v.progress < 0.);

    in.away_ms = Tippy::kAsleepAfterMs - 1;
    CHECK(Tippy::decide(in).mood == Mood::Idle);
    in.away_ms = Tippy::kAsleepAfterMs;
    v          = Tippy::decide(in);
    CHECK(v.mood == Mood::Asleep);
    CHECK(v.causes.back().kind == Cause::Kind::Away);

    // No printer at all: the same.
    CHECK(Tippy::decide(Tippy::Inputs{}).mood == Mood::Idle);
}

TEST_CASE("Tippy: something wrong comes first", "[Tippy]")
{
    Tippy::Inputs in;
    in.slicing = true;
    in.printers = {printer("U1", Fleet::Look::Printing, 0.4), printer("CC1", Fleet::Look::NeedsYou)};
    in.printers[1].reason           = Fleet::Reason::FirmwareNotReady;
    in.printers[1].firmware_message = "MCU shutdown";
    in.away_ms                      = Tippy::kAsleepAfterMs * 2;
    const auto v = Tippy::decide(in);
    CHECK(v.mood == Mood::Error);
    REQUIRE(v.causes.size() == 3);
    CHECK(v.causes[0].kind == Cause::Kind::NeedsYou);
    CHECK(v.causes[0].printer == "CC1");
    CHECK(v.causes[0].detail == "MCU shutdown");
    CHECK(v.causes[0].reason == Fleet::Reason::FirmwareNotReady);
    CHECK(v.causes[1].kind == Cause::Kind::Slicing);
    CHECK(v.causes[2].kind == Cause::Kind::Printing);

    Tippy::Inputs failed;
    failed.slice_error = true;
    CHECK(Tippy::decide(failed).mood == Mood::Error);
    CHECK(Tippy::decide(failed).causes[0].kind == Cause::Kind::SliceError);
}

TEST_CASE("Tippy: slicing, then printing with the furthest progress", "[Tippy]")
{
    Tippy::Inputs in;
    in.slicing  = true;
    in.printers = {printer("U1", Fleet::Look::Printing, 0.2)};
    CHECK(Tippy::decide(in).mood == Mood::Slicing);

    in.slicing  = false;
    in.printers = {printer("U1", Fleet::Look::Printing, 0.2), printer("U2", Fleet::Look::Printing, 0.7),
                   printer("CC1", Fleet::Look::Heating), printer("X", Fleet::Look::Printing, 1.5)};
    in.printers[0].filename = "squid.gcode";
    auto v = Tippy::decide(in);
    CHECK(v.mood == Mood::Printing);
    CHECK(v.progress == 1.); // clamped
    CHECK(v.causes[0].detail == "squid.gcode");

    // Heating alone counts as printing, with no progress yet.
    in.printers = {printer("CC1", Fleet::Look::Heating)};
    v           = Tippy::decide(in);
    CHECK(v.mood == Mood::Printing);
    CHECK(v.progress < 0.);
    CHECK(v.causes[0].kind == Cause::Kind::Heating);

    // A busy printer keeps Tippy awake.
    in.away_ms = Tippy::kAsleepAfterMs * 3;
    CHECK(Tippy::decide(in).mood == Mood::Printing);
}

TEST_CASE("Tippy: finished until the person has been away", "[Tippy]")
{
    Tippy::Inputs in;
    in.printers             = {printer("U1", Fleet::Look::Done), printer("CC1", Fleet::Look::Ready)};
    in.printers[0].filename = "cube.gcode";
    auto v                  = Tippy::decide(in);
    CHECK(v.mood == Mood::Finished);
    REQUIRE(v.causes.size() == 1);
    CHECK(v.causes[0].kind == Cause::Kind::Done);
    CHECK(v.causes[0].detail == "cube.gcode");

    in.away_ms = Tippy::kAsleepAfterMs;
    v          = Tippy::decide(in);
    CHECK(v.mood == Mood::Asleep);
    REQUIRE(v.causes.size() == 2);
    CHECK(v.causes[0].kind == Cause::Kind::Done);
    CHECK(v.causes[1].kind == Cause::Kind::Away);
}

TEST_CASE("Tippy: every mood has its picture name", "[Tippy]")
{
    CHECK(std::string(Tippy::mood_name(Mood::Idle)) == "idle");
    CHECK(std::string(Tippy::mood_name(Mood::Slicing)) == "slicing");
    CHECK(std::string(Tippy::mood_name(Mood::Printing)) == "printing");
    CHECK(std::string(Tippy::mood_name(Mood::Finished)) == "finished");
    CHECK(std::string(Tippy::mood_name(Mood::Error)) == "error");
    CHECK(std::string(Tippy::mood_name(Mood::Asleep)) == "asleep");
}
