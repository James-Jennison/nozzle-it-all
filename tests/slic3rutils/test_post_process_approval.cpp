#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "slic3r/Utils/PostProcessApproval.hpp"

using namespace Slic3r;

TEST_CASE("The scripts are taken as the runner runs them: each line trimmed, blank ones left out", "[PostProcessApproval]")
{
    const std::vector<std::string> entries = {"  /usr/bin/a --x  \n\n/usr/bin/b", "", "   ", "\r\n/usr/bin/c\r\n"};
    CHECK(PostProcessApproval::scripts_that_run(entries) == std::vector<std::string>{"/usr/bin/a --x", "/usr/bin/b", "/usr/bin/c"});
    CHECK(PostProcessApproval::scripts_that_run({}).empty());
    CHECK(PostProcessApproval::scripts_that_run({"", " \n\t"}).empty());
}

TEST_CASE("A list of scripts is allowed by its digest, and any change makes it another list", "[PostProcessApproval]")
{
    PostProcessApproval::load("");
    const std::string one = PostProcessApproval::digest({"/usr/bin/a", "/usr/bin/b"});
    REQUIRE(one.size() == 64);
    CHECK(one == PostProcessApproval::digest({"/usr/bin/a", "/usr/bin/b"}));
    CHECK(one != PostProcessApproval::digest({"/usr/bin/b", "/usr/bin/a"})); // the order is part of it
    CHECK(one != PostProcessApproval::digest({"/usr/bin/a", "/usr/bin/b --more"}));
    CHECK(one != PostProcessApproval::digest({"/usr/bin/a/usr/bin/b"}));     // not the same text run together

    CHECK_FALSE(PostProcessApproval::is_allowed(one));
    const std::string stored = PostProcessApproval::allow(one);
    CHECK(PostProcessApproval::is_allowed(one));
    CHECK_FALSE(PostProcessApproval::is_allowed(PostProcessApproval::digest({"/usr/bin/a"})));

    // What is stored is read back; anything in it that is no digest is passed over.
    PostProcessApproval::load("");
    CHECK_FALSE(PostProcessApproval::is_allowed(one));
    PostProcessApproval::load(stored + ";not-a-digest;" + std::string(64, 'z'));
    CHECK(PostProcessApproval::is_allowed(one));
    CHECK_FALSE(PostProcessApproval::is_allowed(std::string(64, 'z')));
    CHECK_FALSE(PostProcessApproval::is_allowed(""));
    PostProcessApproval::load("");
}
