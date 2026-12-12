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
    CHECK(fader.update(false, 0) == 0.);
    CHECK_FALSE(fader.moving());
    // After a pause (no frames drawn) the first frame starts the motion: at most kMaxStepMs of it.
    CHECK_THAT(fader.update(true, 5000), WithinAbs(0.4, 1e-12));
    CHECK(fader.moving());
    CHECK_THAT(fader.update(true, 5020), WithinAbs(0.6, 1e-12));
    for (int64_t t = 5040; t <= 5200; t += 20)
        fader.update(true, t);
    CHECK(fader.amount() == 1.);
    CHECK_FALSE(fader.moving());
    CHECK_THAT(fader.update(false, 5225), WithinAbs(0.75, 1e-12));
    CHECK(fader.moving());
    for (int64_t t = 5245; t <= 5400; t += 20)
        fader.update(false, t);
    CHECK(fader.amount() == 0.);
    CHECK_FALSE(fader.moving());
    // A clock that goes back does not move it.
    fader.update(true, 2050);
    const double at = fader.amount();
    CHECK(fader.update(true, 1000) == at);
    fader.jump(true, 3000);
    CHECK(fader.amount() == 1.);
    fader.jump(false, 3000);
    CHECK(fader.amount() == 0.);
}
