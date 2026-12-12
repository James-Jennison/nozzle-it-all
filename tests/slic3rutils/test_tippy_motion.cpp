#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "slic3r/Utils/TippyMotion.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;
using Tippy::Mood;
using Tippy::Reaction;

TEST_CASE("Tippy breathes, and bounces only while slicing", "[TippyMotion]")
{
    Tippy::Motion motion;
    float         lowest = 2.f, highest = 0.f;
    for (int64_t t = 0; t < 4000; t += 50) {
        const Tippy::Pose p = motion.pose(Mood::Idle, t);
        lowest              = std::min(lowest, p.sy);
        highest             = std::max(highest, p.sy);
        CHECK(p.dy == 0.f);
        CHECK(p.zs < 0.f);
    }
    CHECK_THAT(lowest, WithinAbs(1.f, 0.002));
    CHECK_THAT(highest, WithinAbs(1.02f, 0.002));
    float up = 0.f;
    for (int64_t t = 0; t < 900; t += 25)
        up = std::min(up, motion.pose(Mood::Slicing, t).dy);
    CHECK(up < -0.02f);
    // Asleep: slower, deeper breaths and drifting z's.
    CHECK(motion.pose(Mood::Asleep, 1200).zs >= 0.f);
}

TEST_CASE("Tippy blinks at random intervals, only with open eyes", "[TippyMotion]")
{
    Tippy::Motion motion(12345);
    int           blinks = 0;
    bool          was    = false;
    for (int64_t t = 0; t < 60000; t += 20) {
        const bool now = motion.pose(Mood::Idle, t).blink;
        if (now && !was)
            ++blinks;
        was = now;
    }
    // One blink every 2.5 to 6.5 s: between 9 and 24 in a minute.
    CHECK(blinks >= 9);
    CHECK(blinks <= 24);
    Tippy::Motion asleep(12345);
    for (int64_t t = 0; t < 60000; t += 20) {
        CHECK_FALSE(asleep.pose(Mood::Asleep, t).blink);
        CHECK_FALSE(asleep.pose(Mood::Finished, t).blink);
    }
}

TEST_CASE("Tippy's eyes follow the cursor, then go back to the middle", "[TippyMotion]")
{
    Tippy::Motion motion;
    motion.pose(Mood::Idle, 0);
    motion.look_at(1.f, -0.5f, 0);
    const Tippy::Pose looking = motion.pose(Mood::Idle, 1000);
    CHECK_THAT(looking.look_x, WithinAbs(1.f, 0.01));
    CHECK_THAT(looking.look_y, WithinAbs(-0.5f, 0.01));
    const Tippy::Pose later = motion.pose(Mood::Idle, Tippy::kLookHoldMs + 2000);
    CHECK_THAT(later.look_x, WithinAbs(0.f, 0.01));
    // Printing watches its progress below.
    CHECK(motion.pose(Mood::Printing, Tippy::kLookHoldMs + 4000).look_y > 0.5f);
    // Pupils move within their room, each way.
    const Tippy::Travel room{4.f, 6.f, 3.f, 8.f};
    CHECK(Tippy::pupil_offset(-1.f, -1.f, room) == std::make_pair(-4.f, -3.f));
    CHECK(Tippy::pupil_offset(2.f, 2.f, room) == std::make_pair(6.f, 8.f));
    CHECK(Tippy::pupil_offset(0.5f, 0.f, room) == std::make_pair(3.f, 0.f));
}

TEST_CASE("Tippy reacts to a finished print, an error, waking and a click", "[TippyMotion]")
{
    CHECK(Tippy::reaction_to(Mood::Printing, Mood::Finished) == Reaction::Hop);
    CHECK(Tippy::reaction_to(Mood::Idle, Mood::Error) == Reaction::Wince);
    CHECK(Tippy::reaction_to(Mood::Asleep, Mood::Idle) == Reaction::Stretch);
    CHECK(Tippy::reaction_to(Mood::Idle, Mood::Slicing) == Reaction::None);
    CHECK(Tippy::reaction_to(Mood::Idle, Mood::Idle) == Reaction::None);

    Tippy::Motion motion;
    motion.react(Reaction::Hop, 1000);
    CHECK(motion.pose(Mood::Finished, 1300).dy < -0.1f); // up at the middle of the hop
    CHECK(motion.reaction(1000 + Tippy::kReactionMs[int(Reaction::Hop)]) == Reaction::None);
    motion.react(Reaction::Nod, 5000);
    CHECK(motion.pose(Mood::Idle, 5225).dy > 0.03f); // down at the middle of the nod
    motion.react(Reaction::Stretch, 9000);
    CHECK(motion.pose(Mood::Idle, 9450).sy > 1.07f);
}

namespace {
U1Jobs::Job finished(const char *printer, long long at)
{
    U1Jobs::Job job;
    job.id         = U1Jobs::new_id();
    job.printer    = printer;
    job.state      = U1Jobs::State::Completed;
    job.created_ms = at;
    job.ended_ms   = at + 10;
    return job;
}
} // namespace

TEST_CASE("Tippy's milestones count finished prints per printer and over all", "[TippyMotion]")
{
    std::vector<U1Jobs::Job> jobs;
    for (int i = 0; i < 12; ++i)
        jobs.push_back(finished(i % 2 == 0 ? "192.168.1.50" : "192.168.1.51", 1000 + i));
    U1Jobs::Job cancelled = finished("192.168.1.50", 5000);
    cancelled.state       = U1Jobs::State::Cancelled; // not a finished print
    jobs.push_back(cancelled);
    std::vector<std::string> ids;
    for (const Tippy::Milestone &m : Tippy::milestones(jobs))
        ids.push_back(m.id);
    // Each printer's first, the first over all, and the tenth over all.
    CHECK(ids == std::vector<std::string>{"printer:192.168.1.50:1", "all:1", "printer:192.168.1.51:1", "all:10"});
}
