#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <string>

#include "slic3r/Utils/NIATextSize.hpp"

using namespace Slic3r;

TEST_CASE("The text size setting reads only the offered sizes, and anything else is 100%", "[NIATextSize]")
{
    CHECK(NIATextSize::choices().front() == 100);
    CHECK(NIATextSize::choices().back() == 200);
    for (const int percent : NIATextSize::choices())
        CHECK(NIATextSize::parse(std::to_string(percent)) == percent);
    const std::string other = GENERATE(as<std::string>{}, "", "0", "99", "120", "201", "1000", "-150", "150%", " 150", "abc", "150.0");
    CHECK(NIATextSize::parse(other) == 100);
}

namespace {
// The factor is process-wide: each test case that sets it puts it back to 100% however the case ends.
struct ResetTextSize
{
    ResetTextSize() { NIATextSize::set_percent(100); }
    ~ResetTextSize() { NIATextSize::set_percent(100); }
};
} // namespace

TEST_CASE("The text size factor scales font point sizes, rounded and at least 1", "[NIATextSize]")
{
    const ResetTextSize reset;
    NIATextSize::set_percent(150);
    CHECK(NIATextSize::scale() == 1.5f);
    CHECK(NIATextSize::scaled_points(10) == 15);
    CHECK(NIATextSize::scaled_points(11) == 17); // 16.5 rounds up
    NIATextSize::set_percent(200);
    CHECK(NIATextSize::scaled_points(8) == 16);
    NIATextSize::set_percent(125);
    CHECK(NIATextSize::scaled_points(0) == 1);
    // A percent that is not offered leaves the text at 100%.
    NIATextSize::set_percent(130);
    CHECK(NIATextSize::scale() == 1.f);
    CHECK(NIATextSize::scaled_points(12) == 12);
}
