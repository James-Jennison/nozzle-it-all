#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "slic3r/Utils/NIAMotion.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

TEST_CASE("NIA motion: the setting is on unless it says off", "[NIAMotion]")
{
    CHECK(NIAMotion::setting_on(""));
    CHECK(NIAMotion::setting_on("true"));
    CHECK(NIAMotion::setting_on("1"));
    CHECK_FALSE(NIAMotion::setting_on("false"));
    CHECK_FALSE(NIAMotion::setting_on("0"));
    CHECK_FALSE(NIAMotion::setting_on(" False "));
    CHECK_FALSE(NIAMotion::setting_on("off"));
    CHECK_FALSE(NIAMotion::setting_on("NO"));
    CHECK(NIAMotion::setting_on("TRUE"));
}

TEST_CASE("NIA motion: ease-out runs from 0 to 1 and stays there", "[NIAMotion]")
{
    CHECK(NIAMotion::ease_out(-1.) == 0.);
    CHECK(NIAMotion::ease_out(0.) == 0.);
    CHECK(NIAMotion::ease_out(1.) == 1.);
    CHECK(NIAMotion::ease_out(2.) == 1.);
    CHECK_THAT(NIAMotion::ease_out(0.5), WithinAbs(0.875, 1e-12));
    double last = 0.;
    for (int i = 1; i <= 100; ++i) {
        const double v = NIAMotion::ease_out(i / 100.);
        CHECK(v >= last);
        last = v;
    }
}

TEST_CASE("NIA motion: an added object settles from a small height within the time limit", "[NIAMotion]")
{
    CHECK(NIAMotion::kDurationMs < 250);
    CHECK(NIAMotion::settle_drop(5.) == 5.);
    CHECK(NIAMotion::settle_drop(16.) == 8.);
    CHECK(NIAMotion::settle_drop(500.) == 12.);
    CHECK(NIAMotion::settle_offset(4., 0) == 4.);
    CHECK(NIAMotion::settle_offset(4., -5) == 4.);
    CHECK(NIAMotion::settle_offset(4., NIAMotion::kDurationMs) == 0.);
    CHECK(NIAMotion::settle_offset(4., 10'000) == 0.);
    const double half = NIAMotion::settle_offset(4., NIAMotion::kDurationMs / 2);
    CHECK(half > 0.);
    CHECK(half < 1.);
}

TEST_CASE("NIA motion: a follower moves to its target over the time limit", "[NIAMotion]")
{
    NIAMotion::Follower f;
    f.set(0., 0, true);
    CHECK(f.value(0) == 0.);
    CHECK_FALSE(f.moving(0));

    f.set(0.5, 1000, false);
    CHECK(f.value(1000) == 0.);
    CHECK(f.moving(1000));
    const double mid = f.value(1000 + NIAMotion::kDurationMs / 2);
    CHECK(mid > 0.);
    CHECK(mid < 0.5);
    CHECK(f.value(1000 + NIAMotion::kDurationMs) == 0.5);
    CHECK_FALSE(f.moving(1000 + NIAMotion::kDurationMs));

    // A new target while moving starts from where the value is then.
    f.set(0.5, 2000, false);
    f.set(0.8, 2000 + NIAMotion::kDurationMs / 2, false);
    CHECK(f.value(2000 + NIAMotion::kDurationMs / 2) == 0.5);
    CHECK(f.value(2000 + NIAMotion::kDurationMs * 2) == 0.8);

    // A clock that goes back before the motion began ends it at the target: no jump back, no frames asked for.
    NIAMotion::Follower back;
    back.set(0.2, 100, true);
    back.set(0.6, 1000, false);
    CHECK(back.value(500) == 0.6);
    CHECK_FALSE(back.moving(500));

    // The same target again does not restart the motion.
    f.set(0.8, 5000, false);
    CHECK_FALSE(f.moving(5000));

    // A lower target (a new run) or motion off: at once.
    f.set(0.1, 6000, false);
    CHECK(f.value(6000) == 0.1);
    CHECK_FALSE(f.moving(6000));
    f.set(0.9, 7000, true);
    CHECK(f.value(7000) == 0.9);
    CHECK_FALSE(f.moving(7000));
}

TEST_CASE("NIA motion: a fader rises while on and falls while off", "[NIAMotion]")
{
    NIAMotion::Fader fader(100);
    // At rest at 0 from the start: the first update while off does not move it.
    CHECK(fader.update(false, 0) == 0.);
    CHECK_FALSE(fader.moving());
    // After a pause (no frames drawn) the first frame that sees the cursor starts the clock; the lift then runs on wall
    // time, so it ends within the span however few frames are drawn.
    CHECK(fader.update(true, 5000) == 0.);
    CHECK(fader.moving());
    CHECK_THAT(fader.update(true, 5050), WithinAbs(0.5, 1e-12));
    CHECK(fader.update(true, 5100) == 1.);
    CHECK_FALSE(fader.moving());
    // One slow frame (300 ms) finishes it, it does not stretch it.
    fader.update(false, 9000);
    CHECK(fader.moving());
    CHECK(fader.update(false, 9300) == 0.);
    CHECK_FALSE(fader.moving());
    // A change halfway turns back from where it is.
    fader.update(true, 10000);
    CHECK_THAT(fader.update(true, 10040), WithinAbs(0.4, 1e-12));
    CHECK_THAT(fader.update(false, 10040), WithinAbs(0.4, 1e-12));
    CHECK_THAT(fader.update(false, 10060), WithinAbs(0.2, 1e-12));
    CHECK(fader.update(false, 10100) == 0.);
    // The first update of a new fader while the cursor is already on it starts a lift, not a jump.
    NIAMotion::Fader fresh(100);
    CHECK(fresh.update(true, 20000) == 0.);
    CHECK(fresh.moving());
    // A clock that goes back does not move it; the lift then goes on from where it is.
    CHECK(fresh.update(true, 19000) == 0.);
    CHECK_THAT(fresh.update(true, 19050), WithinAbs(0.5, 1e-12));
    // Also in the middle of a motion: it neither jumps back nor stalls.
    NIAMotion::Fader mid(100);
    mid.update(true, 30000);
    CHECK_THAT(mid.update(true, 30040), WithinAbs(0.4, 1e-12));
    CHECK_THAT(mid.update(true, 29000), WithinAbs(0.4, 1e-12));
    CHECK_THAT(mid.update(true, 29030), WithinAbs(0.7, 1e-12));
    CHECK(mid.update(true, 29060) == 1.);
    fader.jump(true, 3000);
    CHECK(fader.amount() == 1.);
    CHECK_FALSE(fader.moving());
    fader.jump(false, 3000);
    CHECK(fader.amount() == 0.);
    CHECK_FALSE(fader.moving());
}
