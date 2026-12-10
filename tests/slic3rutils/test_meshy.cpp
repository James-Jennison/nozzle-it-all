#include <catch2/catch_test_macros.hpp>
#include <ctime>
#include <fstream>
#include <boost/filesystem/operations.hpp>

#include <string>

#include <nlohmann/json.hpp>

#include "slic3r/Utils/Meshy.hpp"

using namespace Slic3r;

TEST_CASE("A Meshy request is one call for an untextured Meshy 7.5 STL", "[Meshy]")
{
    Meshy::Request r;
    r.prompt = "a small owl on a book";
    const nlohmann::json full = nlohmann::json::parse(Meshy::request_body(r));
    CHECK(full.at("prompt") == "a small owl on a book");
    CHECK(full.at("ai_model") == "meshy-7.5");
    CHECK(full.at("should_texture") == false);
    CHECK(full.at("target_formats") == nlohmann::json::array({"stl"}));
    CHECK_FALSE(full.contains("mode")); // the preview and refine steps stop working on 15 March 2027
    CHECK_FALSE(full.contains("should_remesh"));

    r.detail = Meshy::Detail::Reduced;
    const nlohmann::json reduced = nlohmann::json::parse(Meshy::request_body(r));
    CHECK(reduced.at("should_remesh") == true);
    CHECK(reduced.at("topology") == "triangle");
    CHECK(reduced.at("target_polycount") == 300000);
    CHECK(Meshy::estimated_credits(r) == 20);

    // With the model's colours: textured by Meshy 7 and sent back as a GLB, for 10 credits more.
    Meshy::Request coloured;
    coloured.prompt  = "a small owl on a book";
    coloured.colours = true;
    const nlohmann::json c = nlohmann::json::parse(Meshy::request_body(coloured));
    CHECK(c.at("should_texture") == true);
    CHECK(c.at("texture_model") == "meshy-7");
    CHECK(c.at("target_formats") == nlohmann::json::array({"glb"}));
    CHECK_FALSE(c.contains("texture_resolution")); // 2K, Meshy's default
    CHECK(Meshy::estimated_credits(coloured) == 30);
}

TEST_CASE("A Meshy description is checked before anything is sent", "[Meshy]")
{
    CHECK_FALSE(Meshy::prompt_problem("").empty());
    CHECK_FALSE(Meshy::prompt_problem("  \n\t ").empty());
    CHECK(Meshy::prompt_problem("a cat").empty());
    CHECK(Meshy::prompt_problem(std::string(800, 'a')).empty());
    CHECK_FALSE(Meshy::prompt_problem(std::string(801, 'a')).empty());
    // Characters are counted, not bytes: 800 two-byte characters are allowed.
    std::string wide;
    for (int i = 0; i < 800; ++i)
        wide += "\xC3\xA9";
    CHECK(Meshy::prompt_problem(wide).empty());
}

TEST_CASE("Meshy's task object is read as its documentation describes it", "[Meshy]")
{
    Meshy::Task t;
    REQUIRE(Meshy::parse_task(R"({"id":"018a210d-8ba4-705c-b111-1f1776f7f578","type":"text-to-3d","status":"PENDING","progress":0,
        "preceding_tasks":3,"consumed_credits":20,"task_error":null,"output":null,"result":"018a210d-8ba4-705c-b111-1f1776f7f578"})", t));
    CHECK(t.id == "018a210d-8ba4-705c-b111-1f1776f7f578");
    CHECK(t.status == Meshy::Status::Pending);
    CHECK(t.queue == 3);
    CHECK(t.credits == 20);
    CHECK(t.stl_url.empty());

    // A task with the model's colours gives its GLB; one at a plain http address away from this computer is not taken.
    REQUIRE(Meshy::parse_task(R"({"id":"018a210d-8ba4-705c-b111-1f1776f7f578","status":"SUCCEEDED","progress":100,
        "output":{"model_urls":{"glb":"https://assets.meshy.ai/abc/model.glb"}}})", t));
    CHECK(t.glb_url == "https://assets.meshy.ai/abc/model.glb");
    CHECK(t.stl_url.empty());
    REQUIRE(Meshy::parse_task(R"({"id":"018a210d-8ba4-705c-b111-1f1776f7f578","status":"SUCCEEDED","progress":100,
        "output":{"model_urls":{"glb":"http://example.com/model.glb"}}})", t));
    CHECK(t.glb_url.empty());

    REQUIRE(Meshy::parse_task(R"({"id":"abc","status":"IN_PROGRESS","progress":145})", t));
    CHECK(t.status == Meshy::Status::InProgress);
    CHECK(t.progress == 100); // kept within 0 to 100
    CHECK(t.credits == -1);   // not said

    REQUIRE(Meshy::parse_task(R"({"id":"abc","status":"SUCCEEDED","progress":100,"consumed_credits":20,
        "output":{"model_urls":{"glb":"https://assets.meshy.ai/x/model.glb","stl":"https://assets.meshy.ai/x/model.stl?Expires=1&Signature=a"}}})", t));
    CHECK(t.status == Meshy::Status::Succeeded);
    CHECK(t.stl_url == "https://assets.meshy.ai/x/model.stl?Expires=1&Signature=a");

    // A succeeded task whose STL address is not https gives no address to download.
    REQUIRE(Meshy::parse_task(R"({"id":"abc","status":"SUCCEEDED","output":{"model_urls":{"stl":"ftp://example.com/a.stl"}}})", t));
    CHECK(t.stl_url.empty());

    REQUIRE(Meshy::parse_task(R"({"id":"abc","status":"FAILED","consumed_credits":0,"task_error":{"message":"words of Meshy's"}})", t));
    CHECK(t.status == Meshy::Status::Failed);
    REQUIRE(Meshy::parse_task(R"({"id":"abc","status":"CANCELED"})", t));
    CHECK(t.status == Meshy::Status::Canceled);
    REQUIRE(Meshy::parse_task(R"({"id":"abc","status":"SOMETHING_NEW"})", t));
    CHECK(t.status == Meshy::Status::Unknown);

    // Not a task: no id, an id that cannot go in an address, no status, not JSON.
    CHECK_FALSE(Meshy::parse_task(R"({"status":"PENDING"})", t));
    CHECK_FALSE(Meshy::parse_task(R"({"id":"../balance","status":"PENDING"})", t));
    CHECK_FALSE(Meshy::parse_task(R"({"id":"abc"})", t));
    CHECK_FALSE(Meshy::parse_task("<html>", t));
}

TEST_CASE("Meshy's balance, wait and download addresses", "[Meshy]")
{
    int b = -1;
    CHECK(Meshy::parse_balance(R"({"balance":1234,"monthly_credits":1000,"permanent_credits":234,"monthly_resets_at":null})", b));
    CHECK(b == 1234);
    CHECK_FALSE(Meshy::parse_balance(R"({"credits":1})", b));
    CHECK(Meshy::parse_balance(R"({"balance":-40})", b));
    CHECK(b == -40); // an overdrawn account is shown as it is

    CHECK(Meshy::retry_after("HTTP/1.1 202 Accepted\r\nRetry-After: 12\r\n") == 12);
    CHECK(Meshy::retry_after("HTTP/1.1 200 OK\r\n") == 5);
    CHECK(Meshy::retry_after("retry-after: 0\r\n") == 1);
    CHECK(Meshy::retry_after("Retry-After: 3600\r\n") == 60);

    CHECK(Meshy::acceptable_file_url("https://assets.meshy.ai/a/model.stl?Signature=x"));
    CHECK(Meshy::acceptable_file_url("http://127.0.0.1:8443/files/a.stl")); // a stand-in service on this computer
    CHECK_FALSE(Meshy::acceptable_file_url("http://assets.meshy.ai/a/model.stl"));
    CHECK_FALSE(Meshy::acceptable_file_url("https://user:pw@assets.meshy.ai/a.stl"));
    CHECK_FALSE(Meshy::acceptable_file_url("file:///etc/passwd"));
}

TEST_CASE("A downloaded Meshy file is checked as the kind asked for", "[Meshy]")
{
    std::string stl(84 + 50, '\0');
    stl[80] = 1; // one triangle
    std::string glb = std::string("glTF") + std::string("\x02\0\0\0", 4) + std::string("\x14\0\0\0", 4) + std::string(8, 'x');
    REQUIRE(glb.size() == 20);
    CHECK(Meshy::looks_like_model(stl, false));
    CHECK(Meshy::looks_like_model("solid cube\nendsolid", false));
    CHECK(Meshy::looks_like_model(glb, true));
    CHECK_FALSE(Meshy::looks_like_model(glb, false)); // an STL was asked for
    CHECK_FALSE(Meshy::looks_like_model(stl, true));  // a GLB was asked for
    CHECK_FALSE(Meshy::looks_like_model(glb.substr(0, 19), true)); // shorter than it says
    std::string v1 = glb;
    v1[4] = 1;
    CHECK_FALSE(Meshy::looks_like_model(v1, true));
    CHECK_FALSE(Meshy::looks_like_model("<html>not a model</html>", true));
    CHECK_FALSE(Meshy::looks_like_model("glTF", true));
}

TEST_CASE("The Meshy key goes only to Meshy's https address or a stand-in on this computer", "[Meshy]")
{
    CHECK(Meshy::may_send_key("https://api.meshy.ai/openapi/v2"));
    CHECK(Meshy::may_send_key("https://127.0.0.1:9443/openapi/v2"));
    CHECK_FALSE(Meshy::may_send_key("http://api.meshy.ai/openapi/v2"));
    CHECK_FALSE(Meshy::may_send_key("https://api.meshy.ai.example.com/openapi/v2"));
    CHECK_FALSE(Meshy::may_send_key("https://example.com/openapi/v2"));
    CHECK_FALSE(Meshy::may_send_key("https://assets.meshy.ai/openapi/v2")); // only the API host, not every meshy.ai host
}

TEST_CASE("Meshy's errors are said in fixed words of ours", "[Meshy]")
{
    for (unsigned status : {0u, 400u, 401u, 402u, 403u, 404u, 409u, 429u, 500u, 418u})
        CHECK_FALSE(Meshy::status_text(status).empty());
    CHECK(Meshy::status_text(401) != Meshy::status_text(402));
}

TEST_CASE("Meshy's task list is read so a task whose number never arrived can be found", "[Meshy]")
{
    std::vector<Meshy::Recent> tasks;
    REQUIRE(Meshy::parse_task_list(R"({"data":[
        {"id":"b2","type":"text-to-3d","status":"IN_PROGRESS","created_at":1796745000000,"input":{"prompt":"an owl"}},
        {"id":"../x","created_at":1,"input":{"prompt":"an owl"}},
        {"id":"a1","created_at":1796744000000,"input":{"prompt":"a cat"}}],"has_more":false})", tasks));
    REQUIRE(tasks.size() == 2); // the id that cannot go into an address is left out
    CHECK(tasks[0].id == "b2");
    CHECK(tasks[0].prompt == "an owl");
    CHECK(tasks[0].created_ms == 1796745000000LL);
    CHECK(tasks[1].prompt == "a cat");
    CHECK_FALSE(Meshy::parse_task_list(R"({"tasks":[]})", tasks));
}

TEST_CASE("A request whose task number never arrived is matched by description, model and time", "[Meshy]")
{
    const long long sent = 1796745000000LL;
    std::vector<Meshy::Recent> tasks = {
        {"later-same", "an owl", "meshy-7.5", sent + 30000},
        {"nearest", "an owl", "meshy-7.5", sent + 2000},
        {"other-model", "an owl", "meshy-6", sent + 1000},
        {"other-text", "a cat", "meshy-7.5", sent + 1000},
        {"too-early", "an owl", "meshy-7.5", sent - 300000},
        {"too-late", "an owl", "meshy-7.5", sent + 900000},
    };
    int matches = 0;
    CHECK(Meshy::match_sent_task(tasks, "an owl", sent, &matches) == "nearest"); // the nearest to the send, not the newest
    CHECK(matches == 2);
    CHECK(Meshy::match_sent_task(tasks, "", sent).empty());      // no description recorded: nothing is matched
    CHECK(Meshy::match_sent_task(tasks, "an owl", 0).empty());   // no send time recorded: nothing is matched
    CHECK(Meshy::match_sent_task(tasks, "a dog", sent).empty());

    bool more = false;
    std::vector<Meshy::Recent> got;
    REQUIRE(Meshy::parse_task_list(R"({"data":[{"id":"a","created_at":5,"input":{"prompt":"x","ai_model":"meshy-7.5"}}],"has_more":true})", got, &more));
    CHECK(more);
    REQUIRE(got.size() == 1);
    CHECK(got[0].ai_model == "meshy-7.5");
}

TEST_CASE("A Meshy request from pictures sends them inside the request and asks for the shape only", "[Meshy]")
{
    Meshy::Picture png;
    png.name   = "front.png";
    png.bytes  = std::string("\x89PNG\r\n\x1a\n", 8) + std::string(100, 'x');
    png.mime   = Meshy::picture_mime(png.bytes);
    png.width  = 640;
    png.height = 480;
    CHECK(png.mime == "image/png");
    CHECK(Meshy::picture_problem(png).empty());
    CHECK(Meshy::picture_mime(std::string("\xFF\xD8\xFF\xE0", 4)) == "image/jpeg");
    CHECK(Meshy::picture_mime(std::string("RIFF....WEBPVP8 ", 16)) == "image/webp");
    CHECK(Meshy::picture_mime("GIF89a").empty());

    Meshy::Picture tiny = png;
    tiny.width = 20;
    CHECK_FALSE(Meshy::picture_problem(tiny).empty()); // under 32 pixels

    Meshy::Request one;
    one.pictures = {png};
    CHECK(one.kind() == Meshy::Kind::Image);
    CHECK(std::string(Meshy::task_type(one.kind())) == "image-to-3d");
    const nlohmann::json j = nlohmann::json::parse(Meshy::request_body(one));
    CHECK(j.at("image_url").get<std::string>().rfind("data:image/png;base64,", 0) == 0);
    CHECK(j.at("should_texture") == false); // a picture request textures unless told not to
    CHECK(j.at("ai_model") == "meshy-7.5");
    CHECK_FALSE(j.contains("prompt"));
    // For display the picture is named, not shown as base64.
    CHECK(Meshy::request_body(one, true).find("front.png") != std::string::npos);

    Meshy::Request two;
    two.pictures = {png, png};
    CHECK(two.kind() == Meshy::Kind::MultiImage);
    CHECK(nlohmann::json::parse(Meshy::request_body(two)).at("image_urls").size() == 2);

    // A picture request is matched by model and time only.
    const long long sent = 1796745000000LL;
    std::vector<Meshy::Recent> tasks = {{"pic", "", "meshy-7.5", sent + 3000}, {"old", "", "meshy-7.5", sent - 400000}};
    CHECK(Meshy::match_sent_task(tasks, "2 pictures: a.jpg, b.jpg", sent, nullptr, false) == "pic");
}

TEST_CASE("Each Meshy model is kept with what was asked, when and what it cost, to be loaded again", "[Meshy][MeshyHistory]")
{
    namespace fs = boost::filesystem;
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("nia-meshy-history-%%%%-%%%%");
    fs::create_directories(dir);
    const auto write = [](const fs::path &p, const std::string &text) { std::ofstream(p.string(), std::ios::binary) << text; };

    // A model fetched with its record.
    write(dir / "01a2-text.stl", "solid x\nendsolid x\n");
    Meshy::HistoryEntry e;
    e.task    = "01a2-text";
    e.kind    = Meshy::task_type(Meshy::Kind::Text);
    e.asked   = "a small dragon";
    e.model   = Meshy::kModel;
    e.file    = "01a2-text.stl";
    e.size_mm = 60;
    e.credits = 20;
    e.sent    = 1796900000;
    e.fetched = 1796900200;
    std::string error;
    REQUIRE(Meshy::save_history(dir.string(), e, error));

    // A newer model with the model's colours, and an older file without a record (fetched before the history was kept).
    write(dir / "01a3-pics.glb", "glTF");
    Meshy::HistoryEntry p = e;
    p.task    = "01a3-pics";
    p.kind    = Meshy::task_type(Meshy::Kind::MultiImage);
    p.asked   = "front (3 pictures)";
    p.file    = "01a3-pics.glb";
    p.colours = true;
    p.credits = 30;
    p.fetched = 1796900900;
    REQUIRE(Meshy::save_history(dir.string(), p, error));
    write(dir / "01a1-old.stl", "solid y\nendsolid y\n");
    fs::last_write_time(dir / "01a1-old.stl", std::time_t(1796800000));

    const auto list = Meshy::history(dir.string());
    REQUIRE(list.size() == 3);
    CHECK(list[0].task == "01a3-pics"); // newest first
    CHECK(list[0].colours);
    CHECK(list[0].credits == 30);
    CHECK(list[1].task == "01a2-text");
    CHECK(list[1].recorded);
    CHECK(list[1].asked == "a small dragon");
    CHECK(list[1].size_mm == 60);
    CHECK(list[1].sent == 1796900000);
    CHECK(list[2].task == "01a1-old");
    CHECK_FALSE(list[2].recorded);
    CHECK(list[2].fetched == 1796800000);
    CHECK(list[2].credits == -1);

    // A record that names another file, or whose file is gone, is not listed; nothing is loaded from it.
    write(dir / "01a4-bad.json", R"({"task":"01a4-bad","file":"../elsewhere.stl"})");
    write(dir / "01a5-gone.json", R"({"task":"01a5-gone","file":"01a5-gone.stl"})");
    CHECK(Meshy::history(dir.string()).size() == 3);

    // A task number that cannot name a file is refused.
    Meshy::HistoryEntry bad = e;
    bad.task = "../x";
    CHECK_FALSE(Meshy::save_history(dir.string(), bad, error));
    CHECK_FALSE(Meshy::valid_task_id(""));
    CHECK_FALSE(Meshy::valid_task_id("a/b"));
    CHECK(Meshy::valid_task_id("01a25c4b-00f2-7796-93b1-d88717ad6a52"));

    // Delete removes the model and its record.
    REQUIRE(Meshy::remove_history(dir.string(), "01a2-text", error));
    CHECK_FALSE(fs::exists(dir / "01a2-text.stl"));
    CHECK_FALSE(fs::exists(dir / "01a2-text.json"));
    CHECK(Meshy::history(dir.string()).size() == 2);
    CHECK_FALSE(Meshy::remove_history(dir.string(), "../x", error));

    // A record is local, editable text: a size outside what NIA asks for is read as none, a newer format is skipped.
    write(dir / "01a7-size.stl", "solid z\nendsolid z\n");
    write(dir / "01a7-size.json", R"({"version":1,"task":"01a7-size","file":"01a7-size.stl","kind":"text-to-3d","size_mm":100000,"fetched":1796901000})");
    write(dir / "01a8-new.stl", "solid w\nendsolid w\n");
    write(dir / "01a8-new.json", R"({"version":99,"task":"01a8-new","file":"01a8-new.stl","fetched":1796902000})");
    for (const auto &h : Meshy::history(dir.string())) {
        if (h.task == "01a7-size") {
            CHECK(h.recorded);
            CHECK(h.size_mm == 0);
        }
        if (h.task == "01a8-new")
            CHECK_FALSE(h.recorded); // listed by its file only
    }

    // A number that would wrap when narrowed, and a time past 2100, are read as unknown.
    write(dir / "01aa-wrap.stl", "solid v\nendsolid v\n");
    write(dir / "01aa-wrap.json", R"({"version":1,"task":"01aa-wrap","file":"01aa-wrap.stl","size_mm":4294967376,"credits":4294967316,"sent":99999999999,"fetched":1796904000})");
    for (const auto &h : Meshy::history(dir.string()))
        if (h.task == "01aa-wrap") {
            CHECK(h.size_mm == 0);
            CHECK(h.credits == -1);
            CHECK(h.sent == 0);
            CHECK(h.fetched == 1796904000);
        }

    // A "model" that is a folder is not deleted, and its record stays.
    fs::create_directories(dir / "01a9-dir.stl");
    write(dir / "01a9-dir.json", R"({"version":1,"task":"01a9-dir","file":"01a9-dir.stl","fetched":1796903000})");
    CHECK_FALSE(Meshy::remove_history(dir.string(), "01a9-dir", error));
    CHECK(fs::exists(dir / "01a9-dir.stl"));
    CHECK(fs::exists(dir / "01a9-dir.json"));
    fs::remove_all(dir);
}
