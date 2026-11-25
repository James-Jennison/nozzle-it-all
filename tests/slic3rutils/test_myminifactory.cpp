#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "slic3r/Utils/MyMiniFactory.hpp"

using namespace Slic3r;

// Shapes as MyMiniFactory's OpenAPI description (myminifactory-api.yaml, v2) gives them.
TEST_CASE("Search results are read with their designer, picture and licences", "[MyMiniFactory]")
{
    const std::string body = R"({"total_count": 2, "items": [
        {"id": 123, "name": "Benchy", "url": "https://www.myminifactory.com/object/3d-print-benchy-123",
         "designer": {"username": "maker", "name": "A Maker", "profile_url": "https://www.myminifactory.com/users/maker"},
         "images": [{"id": 1, "is_primary": false, "thumbnail": {"url": "https://x/1-thumb.jpg"}},
                    {"id": 2, "is_primary": true, "thumbnail": {"url": "https://x/2-thumb.jpg"}}],
         "license": "Creative Commons Attribution",
         "licenses": [{"type": "mention", "value": true}, {"type": "remix", "value": false}]},
        {"id": 124, "name": "No pictures"}]})";
    const auto page = MyMiniFactory::parse_search(body);
    CHECK(page.error.empty());
    CHECK(page.total == 2);
    REQUIRE(page.items.size() == 2);
    const auto &b = page.items[0];
    CHECK(b.id == 123);
    CHECK(b.designer == "maker");
    CHECK(b.designer_name == "A Maker");
    CHECK(b.thumbnail == "https://x/2-thumb.jpg"); // the primary picture
    CHECK(b.remix() == 0);
    CHECK(page.items[1].remix() == -1);
    CHECK(page.items[1].thumbnail.empty());
    CHECK(MyMiniFactory::attribution(b) ==
          "\"Benchy\" by A Maker on MyMiniFactory, https://www.myminifactory.com/object/3d-print-benchy-123. Licence: Creative Commons Attribution");

    CHECK_FALSE(MyMiniFactory::parse_search("not json").error.empty());
    CHECK(MyMiniFactory::parse_search(R"({"error": "Invalid key"})").error == "Invalid key");
}

TEST_CASE("An object's files are read; a download link is there only for a person signed in", "[MyMiniFactory]")
{
    const std::string body = R"({"total_count": 2, "items": [
        {"id": 9, "filename": "benchy.stl", "size": "11285384", "download_url": "https://dl/9", "thumbnail_url": "https://t/9"},
        {"id": 10, "filename": "benchy-base.3mf", "size": "oops"}]})";
    std::string error;
    const auto  files = MyMiniFactory::parse_files(body, &error);
    CHECK(error.empty());
    REQUIRE(files.size() == 2);
    CHECK(files[0].size == 11285384);
    CHECK(files[0].download_url == "https://dl/9");
    CHECK(files[1].size == -1);
    CHECK(files[1].download_url.empty());
}

TEST_CASE("Addresses carry the key as the API asks, and file names stay names", "[MyMiniFactory]")
{
    CHECK(MyMiniFactory::search_url("https://www.myminifactory.com/api/v2", "k&1", "cable clip", 2, 24) ==
          "https://www.myminifactory.com/api/v2/search?q=cable%20clip&page=2&per_page=24&key=k%261");
    CHECK(MyMiniFactory::files_url("https://b/api/v2", "", 5) == "https://b/api/v2/objects/5/files");
    CHECK(MyMiniFactory::safe_filename("../../etc/passwd") == "passwd");
    CHECK(MyMiniFactory::safe_filename("a:b?.stl") == "a_b_.stl");
    CHECK(MyMiniFactory::safe_filename("") == "model");
}
