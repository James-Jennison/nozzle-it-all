#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>
#include <vector>

#include "slic3r/Utils/PrintEvidence.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

TEST_CASE("Durations are read and written as the slicer writes them", "[PrintEvidence]")
{
    CHECK(PrintEvidence::parse_duration("1h 55m 56s") == 6956);
    CHECK(PrintEvidence::parse_duration("1d 2h") == 93600);
    CHECK(PrintEvidence::parse_duration("56s") == 56);
    CHECK(PrintEvidence::parse_duration("") == -1);
    CHECK(PrintEvidence::parse_duration("soon") == -1);
    CHECK(PrintEvidence::format_duration(8400) == "2h 20m");
    CHECK(PrintEvidence::format_duration(2700) == "45m");
    CHECK(PrintEvidence::format_duration(30) == "30s");
}

TEST_CASE("Finished prints on one printer give the middle ratio of actual to estimate, from three on", "[PrintEvidence]")
{
    auto job = [](const std::string &id, const std::string &printer, U1Jobs::State state, const std::string &estimate, long long minutes, double fed,
                  const std::string &verdict) {
        U1Jobs::Job j;
        j.id                    = id;
        j.printer               = printer;
        j.state                 = state;
        j.origin.estimated_time = estimate;
        j.started_ms            = 1000000;
        j.ended_ms              = j.started_ms + minutes * 60000;
        j.fed_part              = fed;
        j.assessment            = verdict;
        j.created_ms            = std::stoll(id);
        U1Jobs::Origin::Filament f;
        f.grams = 100.;
        j.origin.filaments.push_back(f);
        return j;
    };
    std::vector<U1Jobs::Job> jobs = {job("1", "192.168.1.9", U1Jobs::State::Completed, "1h", 66, 0.98, "success"),
                                     job("2", "192.168.1.9", U1Jobs::State::Completed, "1h", 72, 1.0, ""),
                                     job("3", "192.168.1.9:80", U1Jobs::State::Failed, "1h", 10, 0.1, "failed"),
                                     job("4", "10.0.0.2", U1Jobs::State::Completed, "1h", 30, 1.0, "")};
    auto r = PrintEvidence::rows(jobs, "192.168.1.9");
    REQUIRE(r.size() == 2); // the failed one and the other printer's are not counted
    CHECK(r.front().id == "2");
    CHECK(r.front().actual_s == 72 * 60);
    CHECK(r.back().person == "success");
    CHECK(r.back().machine == "COMPLETED");
    auto s = PrintEvidence::summarize(r);
    CHECK(s.prints == 2);
    CHECK(s.time_ratio == 0.); // too few to say

    jobs.push_back(job("5", "192.168.1.9", U1Jobs::State::Completed, "2h", 132, 0.95, "partial"));
    s = PrintEvidence::summarize(PrintEvidence::rows(jobs, "192.168.1.9"));
    CHECK(s.prints == 3);
    CHECK_THAT(s.time_ratio, WithinAbs(1.1, 1e-9)); // 1.1, 1.2 and 1.1
    CHECK_THAT(s.material_ratio, WithinAbs(0.98, 1e-9));
}
