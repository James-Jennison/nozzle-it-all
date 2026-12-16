#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "slic3r/Utils/SettingsSearch.hpp"

using namespace Slic3r;

namespace {
// A small catalog: the keys the problem list names, and a few with tooltips only.
std::vector<SettingsSearch::Setting> catalog()
{
    return {{"brim_type", 'p', "Brim type", "Controls the brim around the first layer."},
            {"brim_width", 'p', "Brim width", "Distance from the model to the outermost brim line."},
            {"initial_layer_speed", 'p', "First layer speed", "Speed of the first layer."},
            {"retraction_length", 'm', "Length", "Some material is pulled back before a travel move."},
            {"retraction_speed", 'm', "Retraction speed", "Speed of retractions."},
            {"nozzle_temperature", 'f', "Nozzle", "Nozzle temperature for layers after the first."},
            {"wall_loops", 'p', "Wall loops", "Number of walls of every layer."},
            {"sparse_infill_density", 'p', "Sparse infill density", "Density of internal sparse infill."},
            {"raft_layers", 'p', "Raft layers", "The object is raised by this number of support layers, a raft under it."},
            {"chamber_temperature", 'f', "Chamber temperature", "A heated chamber keeps the print warm so layers bond and corners do not warp."}};
}
bool has(const std::vector<SettingsSearch::Hit> &hits, const std::string &key)
{
    return std::any_of(hits.begin(), hits.end(), [&key](const SettingsSearch::Hit &h) { return h.key == key; });
}
} // namespace

TEST_CASE("Settings search reads the words that carry meaning", "[SettingsSearch]")
{
    const auto w = SettingsSearch::words_of("My corners are LIFTING off the bed!");
    CHECK(w == std::vector<std::string>{"corner", "lift", "bed"});
    CHECK(SettingsSearch::words_of("stringing") == SettingsSearch::words_of("strings"));
    CHECK(SettingsSearch::words_of("the of and").empty());
}

TEST_CASE("Settings search answers an everyday problem with its settings and reasons", "[SettingsSearch]")
{
    const auto hits = SettingsSearch::answer("corners are lifting", catalog());
    REQUIRE(!hits.empty());
    CHECK(hits.front().key == "brim_type");
    CHECK(hits.front().from_problem);
    CHECK(!hits.front().reason.empty());
    CHECK(has(hits, "brim_width"));
    CHECK(SettingsSearch::confident(hits));
    // A setting the problem names but the catalog does not have is left out.
    CHECK(!has(SettingsSearch::answer("strings between parts", catalog()), "wipe"));
    CHECK(SettingsSearch::answer("strings between parts", catalog()).front().key == "retraction_length");
    CHECK(SettingsSearch::answer("make it stronger", catalog()).front().key == "wall_loops");
}

TEST_CASE("Settings search finds settings by their own tooltips when no problem matches", "[SettingsSearch]")
{
    const auto hits = SettingsSearch::answer("heated chamber warm", catalog());
    REQUIRE(!hits.empty());
    CHECK(hits.front().key == "chamber_temperature");
    CHECK(!SettingsSearch::confident(hits)); // the AI service is offered
    CHECK(SettingsSearch::answer("zzz qqq", catalog()).empty());
    CHECK(SettingsSearch::answer("", catalog()).empty());
    CHECK(SettingsSearch::answer(std::string(100000, 'a'), catalog()).empty());
}

TEST_CASE("Settings search takes only listed settings from the AI service's answer", "[SettingsSearch]")
{
    const auto list = catalog();
    const std::string prompt = SettingsSearch::ai_prompt("why does my print wobble", list);
    CHECK(prompt.find("why does my print wobble") != std::string::npos);
    CHECK(prompt.find("raft_layers: Raft layers") != std::string::npos);

    size_t dropped = 0;
    const auto hits = SettingsSearch::parse_ai("Sure! {\"settings\": [{\"key\": \"raft_layers\", \"reason\": \"A raft holds it.\"},"
                                               "{\"key\": \"made_up\", \"reason\": \"x\"}, {\"key\": \"raft_layers\", \"reason\": \"again\"},"
                                               "{\"key\": \"wall_loops\"}, {\"key\": \"brim_type\", \"reason\": \"A brim.\"}]} done",
                                               list, &dropped);
    REQUIRE(hits.size() == 2);
    CHECK(hits[0].key == "raft_layers");
    CHECK(hits[1].key == "brim_type");
    CHECK(dropped == 3);
    CHECK(SettingsSearch::parse_ai("no json here", list).empty());
    CHECK(SettingsSearch::parse_ai(std::string(200000, '{'), list).empty());
    CHECK(SettingsSearch::parse_ai("{\"settings\": \"not a list\"}", list).empty());
}

TEST_CASE("A setting two tabs list is named with its tab, and the answer opens that tab's", "[SettingsSearch]")
{
    std::vector<SettingsSearch::Setting> list = catalog();
    list.push_back({"inherits", 'p', "Inherits profile", "Name of the parent profile."});
    list.push_back({"inherits", 'f', "Inherits profile", "Name of the parent profile."});

    const std::string prompt = SettingsSearch::ai_prompt("which profile is this filament based on?", list);
    CHECK(prompt.find("inherits@print: ") != std::string::npos);
    CHECK(prompt.find("inherits@filament: ") != std::string::npos);
    CHECK(prompt.find("\ninherits: ") == std::string::npos);
    // A key only one tab lists is written as before.
    CHECK(prompt.find("\nbrim_type: Brim type\n") != std::string::npos);

    const auto filament = SettingsSearch::parse_ai(R"({"settings": [{"key": "inherits@filament", "reason": "The parent profile."}]})", list, nullptr);
    REQUIRE(filament.size() == 1);
    CHECK(filament[0].key == "inherits");
    CHECK(filament[0].kind == 'f');

    // Both tabs' settings may be named in one answer; the same one twice counts once.
    size_t     dropped = 0;
    const auto both    = SettingsSearch::parse_ai(R"({"settings": [{"key": "inherits@print", "reason": "a."}, {"key": "inherits@filament", "reason": "b."},
        {"key": "inherits@filament", "reason": "c."}]})", list, &dropped);
    REQUIRE(both.size() == 2);
    CHECK(both[0].kind == 'p');
    CHECK(both[1].kind == 'f');
    CHECK(dropped == 1);

    // A plain key that two tabs list still opens the first tab's, as before.
    const auto plain = SettingsSearch::parse_ai(R"({"settings": [{"key": "inherits", "reason": "The parent profile."}]})", list, nullptr);
    REQUIRE(plain.size() == 1);
    CHECK(plain[0].kind == 'p');
    // A tab named for a key only one tab lists is not a key from the list.
    CHECK(SettingsSearch::parse_ai(R"({"settings": [{"key": "brim_type@print", "reason": "x."}]})", list, nullptr).empty());
}
