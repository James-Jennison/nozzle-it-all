#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include <boost/nowide/fstream.hpp>

#include "slic3r/Utils/ModelSources.hpp"

using namespace Slic3r;
namespace MS = ModelSources;

namespace {
std::string fixture(const std::string &name)
{
    boost::nowide::ifstream in(std::string(TEST_DATA_DIR) + "/model_sources/" + name, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
} // namespace

// The fixtures are real answers, saved on 2026-11-25 and cut down.
TEST_CASE("Wikimedia Commons answers are read with the file, its creator and whether credit is required", "[ModelSources]")
{
    const MS::Page p = MS::parse_commons(fixture("commons-search.json"));
    CHECK(p.error.empty());
    CHECK(p.more); // the answer carries "continue"
    REQUIRE(p.items.size() == 3);
    for (size_t i = 1; i < p.items.size(); ++i)
        CHECK_FALSE(p.items[i].name.empty());
    const auto skull = std::find_if(p.items.begin(), p.items.end(), [](const MS::Item &i) { return i.id == "File:Archaeotherium mortoni Leidy, 1850 A Skull.stl"; });
    REQUIRE(skull != p.items.end());
    CHECK(skull->name == "Archaeotherium mortoni Leidy, 1850 A Skull");
    CHECK(skull->creator == "Smithsonian");
    CHECK(skull->licence == "CC0");
    CHECK_FALSE(skull->attribution_required);
    REQUIRE(skull->files.size() == 1);
    CHECK(skull->files[0].size == 189283884);
    CHECK(skull->files[0].url.rfind("https://upload.wikimedia.org/", 0) == 0);
    CHECK(skull->url == "https://commons.wikimedia.org/wiki/File:Archaeotherium_mortoni_Leidy,_1850_A_Skull.stl");

    CHECK(MS::commons_search_url("cable clip", 24).find("gsrsearch=filetype%3A3d%20cable%20clip&") != std::string::npos);
    CHECK(MS::commons_search_url("x", 24).find("&gsroffset=24&") != std::string::npos);
    CHECK_FALSE(MS::parse_commons(R"({"error": {"code": "x", "info": "Too many"}})").error.empty());
    CHECK(MS::parse_commons(R"({"batchcomplete": ""})").items.empty());
}

TEST_CASE("Smithsonian answers list only files the app can open, and mark the ones made for printing", "[ModelSources]")
{
    const MS::Page p = MS::parse_smithsonian(fixture("smithsonian-search.json"));
    CHECK(p.error.empty());
    CHECK(p.total == 795);
    REQUIRE(p.items.size() == 1);
    const MS::Item &h = p.items[0];
    CHECK(h.name == "Hesperocyon sp");
    CHECK(h.creator == "NMNH - Paleobiology Dept.");
    CHECK(h.licence == "CC0");
    CHECK_FALSE(h.attribution_required);
    CHECK(h.url == "http://n2t.net/ark:/65665/3c6da70bf-20aa-4906-9593-6b7e7f162f9c");
    CHECK_FALSE(h.thumbnail.empty());
    // Six resources: the USDZ and the Draco-compressed glTF are left out.
    CHECK(h.files.size() == 4);
    for (const MS::File &f : h.files) {
        CHECK(f.name.find(".usdz") == std::string::npos);
        CHECK(f.name.find("draco") == std::string::npos);
        CHECK(f.note.find("scale in m") != std::string::npos);
        CHECK_FALSE(f.printable); // none of these is marked watertight or print-ready
    }
    const std::string url = MS::smithsonian_search_url("skull", 0);
    CHECK(url.find("q=skull%20AND%20online_media_type%3A%223D%20Models%22&start=0&rows=24") != std::string::npos);
    CHECK(url.find("api_key") == std::string::npos); // the key goes in a header
    CHECK_FALSE(MS::parse_smithsonian(R"({"error": {"code": "API_KEY_MISSING", "message": "No api_key was supplied."}})").error.empty());
}

TEST_CASE("NASA's printable models are its folders, each with its files and picture, and are searched by name", "[ModelSources]")
{
    const auto all = MS::parse_nasa_tree(fixture("nasa-tree.json"));
    REQUIRE(all.size() == 2); // the 3D Models folder is not for printing
    const MS::Item &apollo = all[0];
    CHECK(apollo.name == "Apollo 11 - Landing Site");
    CHECK(apollo.creator == "NASA");
    CHECK(apollo.url == "https://github.com/nasa/NASA-3D-Resources/tree/master/3D%20Printing/Apollo%2011%20-%20Landing%20Site");
    CHECK(apollo.thumbnail == "https://raw.githubusercontent.com/nasa/NASA-3D-Resources/master/3D%20Printing/Apollo%2011%20-%20Landing%20Site/Apollo%2011%20-%20Landing%20Site.png");
    REQUIRE(apollo.files.size() == 1);
    CHECK(apollo.files[0].size == 7138484);

    CHECK(MS::nasa_search(all, "bennu", 1).items.size() == 1);
    CHECK(MS::nasa_search(all, "APOLLO landing", 1).items.size() == 1);
    CHECK(MS::nasa_search(all, "", 1).items.size() == 2);
    CHECK(MS::nasa_search(all, "mars", 1).items.empty());
}

TEST_CASE("The credit line names the model, its creator, the source, its page and licence", "[ModelSources]")
{
    MS::Item it;
    it.name = "Skull";
    it.creator = "Smithsonian";
    it.url = "https://commons.wikimedia.org/wiki/File:Skull.stl";
    it.licence = "CC0";
    CHECK(MS::attribution(it, "Wikimedia Commons") == "\"Skull\" by Smithsonian, from Wikimedia Commons, https://commons.wikimedia.org/wiki/File:Skull.stl. Licence: CC0");
    CHECK(MS::strip_html("<a href=\"x\">A &amp; B</a> ") == "A & B");
}

TEST_CASE("A key or token is sent only to the service's own https address or to this computer", "[ModelSources]")
{
    CHECK(MS::may_send_secret("https://www.myminifactory.com/api/v2/search", "myminifactory.com"));
    CHECK(MS::may_send_secret("https://auth.MyMiniFactory.com/v1/oauth/tokens", "myminifactory.com"));
    CHECK(MS::may_send_secret("https://myminifactory.com", "myminifactory.com"));
    CHECK(MS::may_send_secret("http://127.0.0.1:8765/api/v2", "myminifactory.com"));
    CHECK(MS::may_send_secret("http://localhost:8765/x", "myminifactory.com"));
    CHECK(MS::may_send_secret("http://[::1]:8765/x", "myminifactory.com"));
    CHECK_FALSE(MS::may_send_secret("http://www.myminifactory.com/api/v2", "myminifactory.com"));
    CHECK_FALSE(MS::may_send_secret("https://evilmyminifactory.com/api", "myminifactory.com"));
    CHECK_FALSE(MS::may_send_secret("https://myminifactory.com.example.org/api", "myminifactory.com"));
    CHECK_FALSE(MS::may_send_secret("https://www.myminifactory.com@example.org/api", "myminifactory.com"));
    CHECK_FALSE(MS::may_send_secret("https://example.org/?u=https://www.myminifactory.com", "myminifactory.com"));
    CHECK_FALSE(MS::may_send_secret("ftp://localhost/x", "myminifactory.com"));
    CHECK_FALSE(MS::may_send_secret("www.myminifactory.com", "myminifactory.com"));
}
