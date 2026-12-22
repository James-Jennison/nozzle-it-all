#include <catch2/catch_all.hpp>

#include "slic3r/Utils/U1ApiKeys.hpp"

using namespace Slic3r;

TEST_CASE("A saved printer's Moonraker key is found by any URL for that printer and no other", "[U1ApiKeys]")
{
    U1ApiKeys::set_all({{"http://192.168.1.114", "key-cc"}, {"192.168.1.243:7125", "key-u1"}});

    SECTION("a base URL, a request URL and a bare address all find the key")
    {
        CHECK(U1ApiKeys::for_url("http://192.168.1.114") == "key-cc");
        CHECK(U1ApiKeys::for_url("http://192.168.1.114/printer/objects/query?print_stats") == "key-cc");
        CHECK(U1ApiKeys::for_url("192.168.1.114") == "key-cc");
        CHECK(U1ApiKeys::for_url("http://192.168.1.243/server/files/upload") == "key-u1");
    }
    SECTION("another host never gets a key")
    {
        CHECK(U1ApiKeys::for_url("http://192.168.1.50/printer/info").empty());
        CHECK(U1ApiKeys::for_url("http://example.com/printer/info").empty());
        CHECK(U1ApiKeys::for_url("").empty());
    }
    SECTION("a printer saved without a key sends none, and replacing the list forgets the old keys")
    {
        U1ApiKeys::set_all({{"http://192.168.1.114", ""}});
        CHECK(U1ApiKeys::for_url("http://192.168.1.114/printer/info").empty());
        CHECK(U1ApiKeys::for_url("http://192.168.1.243/printer/info").empty());
    }
}
