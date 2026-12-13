#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "libslic3r/SemanticPaint.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include <boost/filesystem.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>


using namespace Slic3r;
namespace SP = Slic3r::SemanticPaint;

TEST_CASE("SemanticPaint: a cube splits into its six sides", "[SemanticPaint]")
{
    const TriangleMesh cube = make_cube(10., 10., 10.);
    const auto seg = SP::segment_mesh(cube.its);
    REQUIRE(seg.segments.size() == 6);
    REQUIRE(seg.face_segment.size() == cube.its.indices.size());
    double total = 0.;
    for (const auto &s : seg.segments) {
        CHECK(s.area_fraction == Catch::Approx(1. / 6.).margin(1e-6));
        total += s.area_fraction;
    }
    CHECK(total == Catch::Approx(1.).margin(1e-6));
}

TEST_CASE("SemanticPaint: many floating specks neither use up the parts nor stay apart, they take the side they sit on", "[SemanticPaint]")
{
    // A cactus's spines can come as hundreds of separate shells; they used to count against the part budget until
    // the rest of the model had been merged into one part.
    TriangleMesh model = make_cube(10., 10., 10.);
    const size_t cube_faces = model.its.indices.size();
    for (int i = 0; i < 40; ++i) {
        TriangleMesh speck = make_cube(0.2, 0.2, 0.2);
        speck.translate(float(1 + (i % 8)), float(1 + (i / 8) * 2), 10.3f);
        model.merge(speck);
    }
    const SP::SegmentParams params;
    const auto              seg = SP::segment_mesh(model.its, params);
    // The cube keeps its six sides; specks keep parts of their own only while the budget lasts.
    std::set<int> sides;
    int           top = -1;
    for (size_t f = 0; f < cube_faces; ++f) {
        sides.insert(seg.face_segment[f]);
        if (its_face_normal(model.its, int(f)).z() > 0.9f)
            top = seg.face_segment[f];
    }
    CHECK(sides.size() == 6);
    REQUIRE(top >= 0);
    CHECK(seg.segments.size() == params.max_segments);
    size_t on_top = 0;
    for (size_t f = cube_faces; f < model.its.indices.size(); f += 12) {
        const int s = seg.face_segment[f];
        for (size_t g = f; g < f + 12; ++g)
            CHECK(seg.face_segment[g] == s); // a speck is never split
        if (s == top)
            ++on_top;
        else
            CHECK(sides.count(s) == 0);
    }
    CHECK(on_top == 40 - (params.max_segments - 6));
}

TEST_CASE("SemanticPaint: floating shells large enough to be parts keep them beyond the budget", "[SemanticPaint]")
{
    // A flexi figure's links: each a shell of its own, each at least min_area_fraction of the surface.
    TriangleMesh model = make_cube(10., 10., 10.);
    const size_t cube_faces = model.its.indices.size();
    for (int i = 0; i < 40; ++i) {
        TriangleMesh link = make_cube(1., 1., 1.);
        link.translate(float(12 + (i % 8) * 2), float((i / 8) * 2), 0.f);
        model.merge(link);
    }
    const SP::SegmentParams params;
    const auto              seg = SP::segment_mesh(model.its, params);
    std::set<int>           sides;
    for (size_t f = 0; f < cube_faces; ++f)
        sides.insert(seg.face_segment[f]);
    CHECK(sides.size() == 6);
    CHECK(seg.segments.size() == 6 + 40);
}

TEST_CASE("SemanticPaint: a sphere stays in few segments", "[SemanticPaint]")
{
    const TriangleMesh sphere = make_sphere(10., 0.2);
    const auto seg = SP::segment_mesh(sphere.its);
    CHECK(seg.segments.size() >= 1);
    CHECK(seg.segments.size() <= 32);
}

TEST_CASE("SemanticPaint: views render non-empty and encode to PNG", "[SemanticPaint]")
{
    const TriangleMesh cube = make_cube(10., 20., 30.);
    const auto seg = SP::segment_mesh(cube.its);
    for (const auto &view : SP::default_views()) {
        const SP::Image img = SP::render_view(cube.its, seg, view, 128);
        REQUIRE(img.rgb.size() == 128u * 128u * 3u);
        size_t background = 0;
        for (size_t i = 0; i < img.rgb.size(); i += 3)
            background += img.rgb[i] == 235 && img.rgb[i + 1] == 235 && img.rgb[i + 2] == 235;
        CHECK(background < 128u * 128u);
        CHECK(background > 0);
        const std::string png = SP::encode_png(img);
        REQUIRE(png.size() > 8);
        CHECK(png.substr(1, 3) == "PNG");
    }
}

TEST_CASE("SemanticPaint: base64", "[SemanticPaint]")
{
    CHECK(SP::base64_encode("") == "");
    CHECK(SP::base64_encode("f") == "Zg==");
    CHECK(SP::base64_encode("fo") == "Zm8=");
    CHECK(SP::base64_encode("foo") == "Zm9v");
    CHECK(SP::base64_encode("foobar") == "Zm9vYmFy");
}

TEST_CASE("SemanticPaint: colour names", "[SemanticPaint]")
{
    CHECK(SP::color_name("#000000") == "black");
    CHECK(SP::color_name("#FFFFFF") == "white");
    CHECK(SP::color_name("#FF0000") == "red");
    CHECK(SP::color_name("#0000FF") == "blue");
    CHECK(SP::color_name("#00C800") == "green");
    // Browns and tans by their names: a brown filament is not "dark red", a tan one not "light yellow".
    CHECK(SP::color_name("#7D6556") == "brown");
    CHECK(SP::color_name("#5A3A36") == "brown");
    CHECK(SP::color_name("#8B4513") == "brown");
    CHECK(SP::color_name("#D2B48C") == "tan");
    CHECK(SP::color_name("#E8DBB7") == "beige");
    CHECK(SP::color_name("#FFA500") == "orange");
    CHECK(SP::color_name("#FFFF00") == "yellow");
}

TEST_CASE("SemanticPaint: prompt", "[SemanticPaint]")
{
    const TriangleMesh cube = make_cube(10., 10., 10.);
    const auto seg = SP::segment_mesh(cube.its);
    const std::vector<SP::FilamentInfo> fil{{1, "PLA", "#FF0000", "Red"}, {2, "PLA", "#FFFFFF", ""}};
    const std::string prompt = SP::build_prompt(seg, fil, "box", {"front", "top"}, "make it festive");
    CHECK(prompt.find("box") != std::string::npos);
    CHECK(prompt.find("festive") != std::string::npos);
    CHECK(prompt.find("#FF0000") != std::string::npos);
}

TEST_CASE("SemanticPaint: assignment parsing", "[SemanticPaint]")
{
    const std::string reply = "Sure! ```json\n{\"object\":\"a {weird} box\",\"assignments\":[{\"segment\":0,\"filament\":2},"
                              "{\"segment\":\"1\",\"filament\":1},{\"segment\":2,\"filament\":9},{\"segment\":7,\"filament\":1}]}\n```";
    const auto out = SP::parse_assignments(reply, 3, 2);
    REQUIRE(out.has_value());
    CHECK(*out == std::vector<int>{2, 1, 0});
    CHECK_FALSE(SP::parse_assignments("no json here", 3, 2).has_value());
    CHECK_FALSE(SP::parse_assignments("{\"foo\":1}", 3, 2).has_value());

    const TriangleMesh cube = make_cube(1., 1., 1.);
    const auto seg = SP::segment_mesh(cube.its);
    const auto faces = SP::face_filaments(seg, std::vector<int>(seg.segments.size(), 2));
    REQUIRE(faces.size() == cube.its.indices.size());
    for (int f : faces) CHECK(f == 2);
}

TEST_CASE("SemanticPaint: command provider helpers", "[SemanticPaint]")
{
    const std::string p = SP::command_prompt("question", {"/tmp/a.png", "/tmp/b.png"});
    CHECK(p.find("/tmp/a.png") != std::string::npos);
    CHECK(p.find("/tmp/b.png") != std::string::npos);
    CHECK(p.find("question") != std::string::npos);
    CHECK(p.find("rendered") == std::string::npos); // the prompt says what its pictures are, not this line
    CHECK(SP::command_reply_text(R"({"type":"result","is_error":false,"result":"answer"})") == "answer");
    CHECK(SP::command_reply_text(R"({"is_error":true,"result":"boom"})").empty());
    CHECK(SP::command_reply_text("plain text answer") == "plain text answer");
    CHECK(SP::command_reply_text(R"({"assignments":[]})") == R"({"assignments":[]})");
    // A question without pictures goes as it is (Ask Tippy).
    CHECK(SP::command_prompt("just text", {}) == "just text");
}

TEST_CASE("SemanticPaint: OpenAI-compatible provider helpers", "[SemanticPaint]")
{
    const auto req = nlohmann::json::parse(SP::openai_request_json("m", "q", {"AAAA", "BBBB"}));
    CHECK(req["model"] == "m");
    const auto &content = req["messages"][0]["content"];
    REQUIRE(content.size() == 3);
    CHECK(content[0]["text"] == "q");
    CHECK(content[1]["image_url"]["url"] == "data:image/png;base64,AAAA");
    CHECK(SP::openai_reply_text(R"({"choices":[{"message":{"role":"assistant","content":"hi"}}]})") == "hi");
    CHECK(SP::openai_reply_text(R"({"choices":[]})").empty());
    CHECK(SP::openai_reply_text("nope").empty());
    // Text alone is a plain string.
    const auto text_only = nlohmann::json::parse(SP::openai_request_json("m", "just text", {}));
    CHECK(text_only["messages"][0]["content"] == "just text");
}

namespace {

// A flat sheet of 20 x 20 squares, two triangles each; faces 2c and 2c+1 belong to square c = y * 20 + x.
indexed_triangle_set sheet()
{
    const int w = 20;
    indexed_triangle_set its;
    for (int y = 0; y <= w; ++y)
        for (int x = 0; x <= w; ++x)
            its.vertices.emplace_back(float(x), float(y), 0.f);
    for (int y = 0; y < w; ++y)
        for (int x = 0; x < w; ++x) {
            const int a = y * (w + 1) + x, b = a + 1, c = a + w + 1, d = c + 1;
            its.indices.emplace_back(a, b, d);
            its.indices.emplace_back(a, d, c);
        }
    return its;
}

// Left half filament 1, right half filament 2, and one triangle of filament 1 poking into the right half.
std::vector<int> halves_with_tip(const indexed_triangle_set &its, int &tip)
{
    std::vector<int> slots(its.indices.size());
    for (size_t f = 0; f < slots.size(); ++f)
        slots[f] = (f / 2) % 20 < 10 ? 1 : 2;
    tip        = (10 * 20 + 10) * 2 + 1;
    slots[tip] = 1;
    return slots;
}

// A cube from 0 to `size` with every side cut into n by n squares of two faces each, sharing their corners.
indexed_triangle_set gridded_cube(double size, int n)
{
    indexed_triangle_set          its;
    std::map<std::array<int, 3>, int> at;
    const auto corner = [&](int i, int j, int k) {
        const auto found = at.find({i, j, k});
        if (found != at.end())
            return found->second;
        its.vertices.emplace_back(float(size * i / n), float(size * j / n), float(size * k / n));
        return at[{i, j, k}] = int(its.vertices.size()) - 1;
    };
    // For each axis and each of its two sides: the squares, wound so that the faces look outwards.
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side)
            for (int u = 0; u < n; ++u)
                for (int v = 0; v < n; ++v) {
                    const auto point = [&](int a, int b) {
                        std::array<int, 3> p{};
                        p[size_t(axis)]           = side * n;
                        p[size_t((axis + 1) % 3)] = a;
                        p[size_t((axis + 2) % 3)] = b;
                        return corner(p[0], p[1], p[2]);
                    };
                    const int a = point(u, v), b = point(u + 1, v), c = point(u + 1, v + 1), d = point(u, v + 1);
                    if (side == 1) {
                        its.indices.emplace_back(a, b, c);
                        its.indices.emplace_back(a, c, d);
                    } else {
                        its.indices.emplace_back(a, c, b);
                        its.indices.emplace_back(a, d, c);
                    }
                }
    return its;
}

} // namespace

TEST_CASE("Boundary cleanup takes back one triangle poking into another colour", "[SemanticPaint]")
{
    const indexed_triangle_set its = sheet();
    int                        tip = 0;
    const std::vector<int>     slots = halves_with_tip(its, tip);
    const std::vector<int>     before = slots;
    const std::vector<int>     cleaned = SP::clean_paint_boundaries(its, slots);
    CHECK(cleaned[tip] == 2);
    CHECK(slots == before);
    size_t changed = 0;
    for (size_t f = 0; f < slots.size(); ++f)
        changed += cleaned[f] != slots[f];
    CHECK(changed < 20);
}

TEST_CASE("Boundary cleanup keeps small details, faces left as they are, and open edges", "[SemanticPaint]")
{
    const indexed_triangle_set its = sheet();
    std::vector<int>           slots(its.indices.size(), 1);
    const int                  detail = (10 * 20 + 10) * 2;
    slots[detail] = 2;
    CHECK(SP::clean_paint_boundaries(its, slots) == slots);
    slots[detail] = 0;
    CHECK(SP::clean_paint_boundaries(its, slots) == slots);

    indexed_triangle_set lone;
    lone.vertices = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}};
    lone.indices.emplace_back(0, 1, 2);
    CHECK(SP::clean_paint_boundaries(lone, {2}) == std::vector<int>{2});
}

TEST_CASE("Boundary cleanup gives the same answer for a mesh stored as loose triangles", "[SemanticPaint]")
{
    const indexed_triangle_set its = sheet();
    indexed_triangle_set       soup;
    for (const auto &t : its.indices) {
        const int at = int(soup.vertices.size());
        for (int k = 0; k < 3; ++k)
            soup.vertices.push_back(its.vertices[t(k)]);
        soup.indices.emplace_back(at, at + 1, at + 2);
    }
    int                    tip = 0;
    const std::vector<int> slots = halves_with_tip(its, tip);
    CHECK(SP::clean_paint_boundaries(its, slots) == SP::clean_paint_boundaries(soup, slots));
}

TEST_CASE("Boundary cleanup decides each face from the paint as it was, whatever order the faces are stored in", "[SemanticPaint]")
{
    const indexed_triangle_set its = sheet();
    int                        tip = 0;
    std::vector<int>           slots = halves_with_tip(its, tip);
    // A second single triangle beside the first: neither is judged by what became of the other.
    slots[size_t(tip) + 2] = 1;
    indexed_triangle_set turned = its;
    std::reverse(turned.indices.begin(), turned.indices.end());
    std::vector<int> turned_slots(slots.rbegin(), slots.rend());
    std::vector<int> cleaned = SP::clean_paint_boundaries(its, slots);
    std::reverse(cleaned.begin(), cleaned.end());
    CHECK(SP::clean_paint_boundaries(turned, turned_slots) == cleaned);
}

TEST_CASE("Boundary cleanup never moves a colour across a sharp crease", "[SemanticPaint]")
{
    indexed_triangle_set folded = sheet();
    for (stl_vertex &v : folded.vertices)
        if (v.x() > 10.f)
            v.z() = (v.x() - 10.f) * 2.f;
    int                    tip = 0;
    const std::vector<int> slots = halves_with_tip(folded, tip);
    CHECK(SP::clean_paint_boundaries(folded, slots)[tip] == 1);
}

TEST_CASE("Boundary cleanup returns its input when the list does not match the mesh", "[SemanticPaint]")
{
    const indexed_triangle_set its = sheet();
    CHECK(SP::clean_paint_boundaries(its, {1, 2, 3}) == std::vector<int>{1, 2, 3});
}

TEST_CASE("A painted draft is drawn in the filaments' own colours, kept faces in grey", "[SemanticPaint]")
{
    const std::vector<SP::FilamentInfo> filaments = {{1, "PLA", "#FF0000", ""}, {2, "PLA", "#0000ff", ""}, {3, "PLA", "not a colour", ""}};
    const std::vector<SP::FaceColor>    colors = SP::draft_face_colors({0, 1, 2, 3, 9}, filaments);
    const SP::FaceColor                 grey{200, 200, 200};
    REQUIRE(colors.size() == 5);
    CHECK(colors[0] == grey);
    CHECK(colors[1] == SP::FaceColor{255, 0, 0});
    CHECK(colors[2] == SP::FaceColor{0, 0, 255});
    CHECK(colors[3] == grey);
    CHECK(colors[4] == grey);
}

TEST_CASE("A draft view shows the model in the colours given, and there is a view from underneath", "[SemanticPaint]")
{
    const TriangleMesh cube = make_cube(10., 10., 10.);
    const auto         views = SP::draft_views();
    REQUIRE(views.size() == SP::default_views().size());
    CHECK(views.back().name == "underneath");
    // The question shows the underside too: a belly that faces the bed can be seen.
    CHECK(SP::default_views().back().name == "underneath");

    const std::vector<SP::FaceColor> red(cube.its.indices.size(), SP::FaceColor{255, 0, 0});
    const SP::Image                  img = SP::render_draft(cube.its, views.back(), red, 64);
    REQUIRE(img.rgb.size() == size_t(64) * 64 * 3);
    // The middle of the picture is the cube's underside: red, shaded, with no green or blue in it.
    const size_t mid = (size_t(32) * 64 + 32) * 3;
    CHECK(img.rgb[mid] > 100);
    CHECK(img.rgb[mid + 1] == 0);
    CHECK(img.rgb[mid + 2] == 0);
}

TEST_CASE("SemanticPaint: a view says which numbers it carries, and each is a black-on-white badge", "[SemanticPaint]")
{
    const TriangleMesh cube = make_cube(10., 20., 30.);
    const auto         seg  = SP::segment_mesh(cube.its);
    REQUIRE(seg.segments.size() == 6);
    const std::vector<SP::View> views = SP::default_views();
    std::set<int>               seen;
    for (const SP::View &view : views) {
        std::vector<int> labelled{99}; // overwritten, never appended to
        const SP::Image  img = SP::render_view(cube.its, seg, view, 256, &labelled);
        // A straight-on view of a box shows one face, the isometric view three.
        CHECK(labelled.size() == (view.name == "isometric" ? 3u : 1u));
        CHECK(std::is_sorted(labelled.begin(), labelled.end()));
        seen.insert(labelled.begin(), labelled.end());
        size_t white = 0;
        for (size_t i = 0; i < img.rgb.size(); i += 3)
            white += img.rgb[i] == 255 && img.rgb[i + 1] == 255 && img.rgb[i + 2] == 255;
        CHECK(white > 20 * labelled.size());
    }
    // Every face of the box is numbered in some view, the underside too.
    CHECK(seen.size() == 6);

    const std::vector<SP::FilamentInfo> fil = {{1, "PLA", "#FF0000", "Red"}, {2, "PLA", "#FFFFFF", "White"}};
    const std::string prompt = SP::build_prompt(seg, fil, "box", {"front", "top"}, {}, {{2}, {}});
    CHECK(prompt.find("Numbers drawn in each view") != std::string::npos);
    CHECK(prompt.find("  front: 2\n") != std::string::npos);
    CHECK(prompt.find("  top: none\n") != std::string::npos);
    CHECK(prompt.find("\"parts\":[{\"segment\":0,\"name\"") != std::string::npos);
    // A list that does not match the views is left out, not shown wrongly.
    CHECK(SP::build_prompt(seg, fil, "box", {"front", "top"}, {}, {{2}}).find("Numbers drawn") == std::string::npos);
}

TEST_CASE("SemanticPaint: a crowded view drops badges before it lets them cover each other", "[SemanticPaint]")
{
    // Thirty small squares in a row: at this size only some of their numbers fit beside each other.
    indexed_triangle_set its;
    SP::Segmentation     seg;
    seg.segments.resize(30);
    for (int i = 0; i < 30; ++i) {
        const float x0 = float(i), x1 = float(i) + 1.f;
        const int   v  = int(its.vertices.size());
        its.vertices.emplace_back(x0, 0.f, 0.f);
        its.vertices.emplace_back(x1, 0.f, 0.f);
        its.vertices.emplace_back(x1, 0.f, 1.f);
        its.vertices.emplace_back(x0, 0.f, 1.f);
        its.indices.emplace_back(v, v + 1, v + 2);
        its.indices.emplace_back(v, v + 2, v + 3);
        seg.face_segment.push_back(i);
        seg.face_segment.push_back(i);
        seg.segments[size_t(i)].id = i;
    }
    std::vector<int> labelled;
    SP::render_view(its, seg, SP::default_views().front(), 256, &labelled);
    CHECK(!labelled.empty());
    CHECK(labelled.size() < 30);
}

TEST_CASE("SemanticPaint: an answer given as two blocks keeps the notes of the second", "[SemanticPaint]")
{
    const std::string two = "```json\n{\"object\":\"manta\",\"parts\":[{\"segment\":0,\"filament\":1}],\"spots\":[]}\n```\n\n"
                            "```json\n{\"notes\":\"The belly is a white spot underneath.\"}\n```";
    const auto parsed = SP::parse_suggestion(two, 1, 2, {"front"});
    REQUIRE(parsed);
    CHECK(parsed->filament == std::vector<int>{1});
    CHECK(parsed->notes == "The belly is a white spot underneath.");
    // A later block that is more than the notes (an example, a second answer) does not lend its notes.
    const auto other = SP::parse_suggestion(R"({"parts":[{"segment":0,"filament":1}]} {"parts":[],"notes":"another answer"})", 1, 2, {"front"});
    REQUIRE(other);
    CHECK(other->notes.empty());
}

TEST_CASE("SemanticPaint: an answer with part names and doubts is read, and so is the earlier shape", "[SemanticPaint]")
{
    const std::string reply = "Here you go:\n```json\n{\"object\":\"a cat\",\"parts\":[{\"segment\":0,\"name\":\"body\",\"filament\":2,\"sure\":true},"
                              "{\"segment\":1,\"name\":\"left\\near\\u0007\",\"filament\":1,\"sure\":false},"
                              "{\"segment\":2,\"name\":\"tail\",\"filament\":9},{\"segment\":7,\"name\":\"nothing\",\"filament\":1}]}\n```";
    const auto out = SP::parse_suggestion(reply, 3, 2);
    REQUIRE(out.has_value());
    CHECK(out->object == "a cat");
    CHECK(out->filament == std::vector<int>{2, 1, 0}); // a filament that does not exist leaves the part as it is
    CHECK(out->name[0] == "body");
    CHECK(out->name[1] == "leftear"); // control characters never reach the screen
    CHECK(out->name[2] == "tail");
    CHECK(out->unsure == std::vector<char>{0, 1, 0});

    const auto old = SP::parse_suggestion("{\"assignments\":[{\"segment\":1,\"filament\":2}]}", 3, 2);
    REQUIRE(old.has_value());
    CHECK(old->filament == std::vector<int>{0, 2, 0});
    CHECK(old->name[1].empty());
    CHECK_FALSE(SP::parse_suggestion("{\"foo\":1}", 3, 2).has_value());

    // A long name is cut, and never inside a character.
    std::string longname;
    for (int i = 0; i < 30; ++i)
        longname += "\xC3\xA9"; // é
    const auto cut = SP::parse_suggestion("{\"parts\":[{\"segment\":0,\"name\":\"" + longname + "\",\"filament\":1}]}", 1, 1);
    REQUIRE(cut.has_value());
    CHECK(cut->name[0].size() <= 40);
    CHECK(cut->name[0].size() % 2 == 0);
    CHECK(cut->name[0].size() >= 30);
    // What the object is taken to be has room for a sentence, and a limit too.
    const auto long_object = SP::parse_suggestion("{\"object\":\"" + std::string(100, 'a') + std::string(100, 'b') + "\",\"parts\":[]}", 1, 1);
    REQUIRE(long_object.has_value());
    CHECK(long_object->object.size() > 100);
    CHECK(long_object->object.size() <= 160);
}

TEST_CASE("SemanticPaint: a part no view numbers is not asked about and follows the part around it", "[SemanticPaint]")
{
    // A | m | B side by side, the narrow middle one unseen, and a strip C that touches nothing. m shares its whole
    // left edge (length 10) with A and only a part of its right edge (length 4) with B.
    indexed_triangle_set its;
    SP::Segmentation     seg;
    seg.segments.resize(4);
    const auto face = [&](int a, int b, int c, int segment) {
        its.indices.emplace_back(a, b, c);
        seg.face_segment.push_back(segment);
    };
    its.vertices = {{0.f, 0.f, 0.f},  {10.f, 0.f, 0.f}, {10.f, 0.f, 10.f}, {0.f, 0.f, 10.f},                    // 0-3: A
                    {11.f, 0.f, 0.f}, {11.f, 0.f, 10.f}, {11.f, 0.f, 4.f},                                       // 4-6: m's right edge
                    {20.f, 0.f, 0.f}, {20.f, 0.f, 4.f},                                                          // 7-8: B
                    {40.f, 0.f, 0.f}, {50.f, 0.f, 0.f}, {50.f, 0.f, 10.f}, {40.f, 0.f, 10.f}};                   // 9-12: C
    face(0, 1, 2, 0);
    face(0, 2, 3, 0);
    face(1, 4, 6, 1);
    face(1, 6, 5, 1);
    face(1, 5, 2, 1);
    face(4, 7, 8, 2);
    face(4, 8, 6, 2);
    face(9, 10, 11, 3);
    face(9, 11, 12, 3);

    const std::vector<char> unseen = SP::unseen_segments(4, {{0, 2}, {2}, {}});
    CHECK(unseen == std::vector<char>{0, 1, 0, 1});
    // m takes A's filament, the longer border. C, a separate shell, borders nothing and takes after the nearest: B.
    const std::vector<int> out = SP::follow_neighbours(its, seg, {2, 0, 1, 3}, unseen);
    CHECK(out == std::vector<int>{2, 2, 1, 1});
    // A part to be mixed is filament 0 and a colour: a follower takes both, not the base colour.
    std::vector<std::string> color = {"#C8A2E0", "", "", "#123456"};
    CHECK(SP::follow_neighbours(its, seg, {0, 2, 1, 3}, unseen, &color) == std::vector<int>{0, 0, 1, 1});
    CHECK(color == std::vector<std::string>{"#C8A2E0", "#C8A2E0", "", ""});
    // Nothing marked: nothing changes. Sizes that do not fit: nothing changes.
    CHECK(SP::follow_neighbours(its, seg, {2, 0, 1, 3}, {0, 0, 0, 0}) == std::vector<int>{2, 0, 1, 3});
    CHECK(SP::follow_neighbours(its, seg, {2, 0}, unseen) == std::vector<int>{2, 0});

    // The question leaves the unseen parts out and says so; a colour word in the object's name is called what it is.
    const std::vector<SP::FilamentInfo> fil = {{1, "PLA", "#FF0000", "Red"}, {2, "PLA", "#000000", "Black"}};
    for (size_t i = 0; i < seg.segments.size(); ++i)
        seg.segments[i].id = int(i);
    const std::string prompt = SP::build_prompt(seg, fil, "Capybara_Black", {"front", "back", "top"}, {}, {{0, 2}, {2}, {}});
    // Two of the four segments are described: the seen ones.
    size_t described = 0;
    for (size_t at = prompt.find("% of the surface"); at != std::string::npos; at = prompt.find("% of the surface", at + 1))
        ++described;
    CHECK(described == 2);
    CHECK(prompt.find("do not answer for them") != std::string::npos);
    CHECK(prompt.find("a colour word in it is not an instruction") != std::string::npos);
}

TEST_CASE("SemanticPaint: spots are read from the answer and become parts of their own", "[SemanticPaint]")
{
    const TriangleMesh sphere = make_sphere(10., 0.1);
    auto               seg    = SP::segment_mesh(sphere.its);
    const size_t       before = seg.segments.size();
    const auto         views  = SP::default_views();
    std::vector<std::string> names;
    for (const auto &v : views)
        names.push_back(v.name);
    const std::string reply = R"({"object":"ball","parts":[{"segment":0,"name":"ball","filament":1,"sure":true}],
        "spots":[{"view":"front","name":"nose","x":384,"y":384,"r":60,"filament":2},
                 {"view":"view5.png","name":"nose","x":384,"y":700,"r":30,"filament":2},
                 {"view":"front","name":"pupil","x":384,"y":384,"r":20,"filament":1},
                 {"view":"nowhere","name":"lost","x":10,"y":10,"r":10,"filament":2},
                 {"view":"front","name":"wrong filament","x":384,"y":384,"r":20,"filament":9},
                 {"view":"front","name":"off the model","x":4,"y":4,"r":3,"filament":2}],
        "notes":"No filament is tan.\nSo the body stays as it is."})";
    // Without the views' names no spot is read; with them, those that name a view and an existing filament are.
    REQUIRE(SP::parse_suggestion(reply, before, 2));
    CHECK(SP::parse_suggestion(reply, before, 2)->spots.empty());
    auto parsed = SP::parse_suggestion(reply, before, 2, names);
    REQUIRE(parsed);
    REQUIRE(parsed->spots.size() == 4);
    CHECK(parsed->spots[1].view == 4);
    CHECK(parsed->notes == "No filament is tan.So the body stays as it is.");

    // "nose" marked in two views, near each other, is one patch; "pupil", listed later, goes over it; the mark off the model gives nothing.
    int                              not_placed = -1;
    const std::vector<SP::SpotPatch> patches    = SP::apply_spots(sphere.its, seg, *parsed, views, 768, nullptr, &not_placed);
    // The mark off the model lies on nothing, and is counted so that the user can be told.
    CHECK(not_placed == 1);
    REQUIRE(patches.size() == 2);
    CHECK(patches[0].segment == int(before));
    CHECK(patches[1].segment == int(before + 1));
    // Each starts from a face inside its ball, which belongs to a marked part.
    for (const SP::SpotPatch &patch : patches) {
        REQUIRE((patch.seed_face >= 0 && size_t(patch.seed_face) < sphere.its.indices.size()));
        const auto &t = sphere.its.indices[size_t(patch.seed_face)];
        CHECK((patch.center - (sphere.its.vertices[t(0)] + sphere.its.vertices[t(1)] + sphere.its.vertices[t(2)]) / 3.f).norm() <= patch.radius);
        CHECK(seg.face_segment[size_t(patch.seed_face)] >= int(before));
    }
    // The front view looks at the ball's front: the nose is there. The pupil, one mark of 20 pixels in a 768-pixel picture that shows
    // 20 units across 88% of its width, is a ball of that size on the surface.
    CHECK(double(patches[0].center.cast<double>().normalized().dot(views[0].view_dir.normalized())) < -0.95);
    CHECK(double(patches[1].radius) == Catch::Approx(20. * 20. / (768. * 0.88)).epsilon(0.02));
    CHECK(patches[1].radius < patches[0].radius);
    REQUIRE(seg.segments.size() == before + 2);
    REQUIRE(parsed->filament.size() == before + 2);
    CHECK(parsed->name[before] == "nose");
    CHECK(parsed->filament[before] == 2);
    CHECK(parsed->name[before + 1] == "pupil");
    CHECK(parsed->filament[before + 1] == 1);
    const size_t nose  = size_t(std::count(seg.face_segment.begin(), seg.face_segment.end(), int(before)));
    const size_t pupil = size_t(std::count(seg.face_segment.begin(), seg.face_segment.end(), int(before + 1)));
    CHECK(nose > 0);
    CHECK(pupil > 0);
    CHECK(seg.segments[before].faces == nose);
    CHECK(seg.segments[before + 1].area_fraction > 0.);
    CHECK(seg.segments[before].area_fraction < 0.25);
    // Every face still belongs to a part that exists.
    for (const int s : seg.face_segment)
        CHECK((s >= 0 && size_t(s) < seg.segments.size()));
}

TEST_CASE("SemanticPaint: the question asks for spots and for what could not be done", "[SemanticPaint]")
{
    const TriangleMesh cube = make_cube(10., 10., 10.);
    const auto         seg  = SP::segment_mesh(cube.its);
    const std::string  text = SP::build_prompt(seg, {{1, "PLA", "#000000", ""}, {2, "PLA", "#FFFFFF", ""}}, "cube", {"front", "back"}, "black eyes", {}, 512);
    CHECK(text.find("\"spots\"") != std::string::npos);
    CHECK(text.find("512 by 512 pixels") != std::string::npos);
    CHECK(text.find("None is passed over in silence") != std::string::npos);
    // The base filament is said only when it is known.
    CHECK(text.find("The object is printed in slot") == std::string::npos);
    const std::string based = SP::build_prompt(seg, {{1, "PLA", "#000000", ""}, {2, "PLA", "#FFFFFF", ""}}, "cube", {"front", "back"}, "black eyes", {}, 512, 2);
    CHECK(based.find("The object is printed in slot 2 (white) wherever it is not painted") != std::string::npos);
}

TEST_CASE("SemanticPaint: a marked feature is filled up to the model's edges, and is a ball where there are none", "[SemanticPaint]")
{
    const auto               views = SP::default_views();
    std::vector<std::string> names;
    for (const auto &v : views)
        names.push_back(v.name);
    // A cube seen from the front fills 88% of a 768-pixel picture with one of its sides: a mark in the middle, 300 pixels in radius.
    const TriangleMesh cube = make_cube(10., 10., 10.);
    auto               seg  = SP::segment_mesh(cube.its);
    const size_t       before = seg.segments.size();
    auto parsed = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"door","x":384,"y":384,"r":300,"filament":2}]})", before, 2, names);
    REQUIRE(parsed);
    const auto patches = SP::apply_spots(cube.its, seg, *parsed, views);
    REQUIRE(patches.size() == 1);
    // The fill stops at the side's four edges: the feature is the side's two faces, and the faces round the corner are named as not reached.
    REQUIRE(patches[0].faces.size() == 2);
    CHECK(!patches[0].excluded.empty());
    for (const int t : patches[0].faces) {
        const auto &tri = cube.its.indices[size_t(t)];
        const Vec3f n   = (cube.its.vertices[tri(1)] - cube.its.vertices[tri(0)]).cross(cube.its.vertices[tri(2)] - cube.its.vertices[tri(0)]).normalized();
        CHECK(double(n.cast<double>().dot(views[0].view_dir.normalized())) == Catch::Approx(-1.).margin(1e-6));
        CHECK(seg.face_segment[size_t(t)] == int(before));
    }
    CHECK(std::count(seg.face_segment.begin(), seg.face_segment.end(), int(before)) == 2);
    // The ball is wider than the mark there, to let the fill reach the edges.
    CHECK(double(patches[0].radius) == Catch::Approx(1.6 * 300. * 10. / (768. * 0.88)).epsilon(0.02));

    // The same cube with every side cut into a grid, and a mark whose wider ball reaches the side's edges in the
    // middle of each but not at its corners: there the fill is stopped only by how far it may go. Its end is then no
    // outline, and the feature is the ball, for the round brush to paint with a smooth edge.
    {
        const indexed_triangle_set cut     = gridded_cube(10., 24);
        auto                       cut_seg = SP::segment_mesh(cut);
        auto knob = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"knob","x":384,"y":384,"r":237,"filament":2}]})", cut_seg.segments.size(), 2, names);
        REQUIRE(knob);
        const auto patch = SP::apply_spots(cut, cut_seg, *knob, views);
        REQUIRE(patch.size() == 1);
        CHECK(!patch[0].by_faces);
        CHECK(patch[0].excluded.empty());
        // With a mark large enough for the wider ball to hold the whole side, the edges stop the fill all the way round.
        auto door = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"door","x":384,"y":384,"r":300,"filament":2}]})", cut_seg.segments.size(), 2, names);
        REQUIRE(door);
        auto       again = SP::segment_mesh(cut);
        const auto whole = SP::apply_spots(cut, again, *door, views);
        REQUIRE(whole.size() == 1);
        CHECK(whole[0].by_faces);
        CHECK(whole[0].faces.size() == size_t(2 * 24 * 24));
    }

    // A ball has no edges: the feature is the ball of the mark's own size, and no face is named as not reached.
    const TriangleMesh sphere = make_sphere(10., 0.1);
    auto               round  = SP::segment_mesh(sphere.its);
    const size_t       parts  = round.segments.size();
    auto marked = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"nose","x":384,"y":384,"r":60,"filament":2}]})", parts, 2, names);
    REQUIRE(marked);
    const auto on_ball = SP::apply_spots(sphere.its, round, *marked, views);
    REQUIRE(on_ball.size() == 1);
    CHECK(on_ball[0].excluded.empty());
    CHECK(on_ball[0].faces.size() > 1);
    CHECK(double(on_ball[0].radius) == Catch::Approx(60. * 20. / (768. * 0.88)).epsilon(0.02));
}

TEST_CASE("SemanticPaint: one feature marked in several views is one patch that holds all its marks", "[SemanticPaint]")
{
    const auto               views = SP::default_views();
    std::vector<std::string> names;
    for (const auto &v : views)
        names.push_back(v.name);
    // The front of a ball, marked from the front and, a little round the corner, from above and from the left.
    const TriangleMesh sphere = make_sphere(10., 0.1);
    auto               seg    = SP::segment_mesh(sphere.its);
    const size_t       before = seg.segments.size();
    auto parsed = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"nose","x":384,"y":384,"r":40,"filament":2},
        {"view":"top","name":"nose","x":384,"y":710,"r":40,"filament":2},{"view":"left","name":"nose","x":710,"y":384,"r":40,"filament":2},
        {"view":"back","name":"nose","x":384,"y":384,"r":40,"filament":2}]})", before, 2, names);
    REQUIRE(parsed);
    REQUIRE(parsed->spots.size() == 4);
    const auto patches = SP::apply_spots(sphere.its, seg, *parsed, views);
    // The three at the front are one patch; the one at the back, far from them, is another of the same part.
    REQUIRE(patches.size() == 2);
    CHECK(seg.segments.size() == before + 1);
    CHECK(patches[0].segment == patches[1].segment);
    // Its ball is around the marks' mean, which lies inside the model, and is larger than one mark.
    CHECK(double(patches[0].center.norm()) < 9.9);
    CHECK(double(patches[0].radius) > 40. * 20. / (768. * 0.88));
    CHECK(double(patches[0].center.cast<double>().normalized().dot(views[0].view_dir.normalized())) < -0.9);
    CHECK(patches[0].faces.size() > patches[1].faces.size());

    // A feature is known by where it is and its filament, not by its name, which changes from view to view: two marks
    // of one filament at one place are one patch, and a mark of another filament at the same place is another.
    auto again = SP::segment_mesh(sphere.its);
    auto named = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"left eye pupil","x":384,"y":384,"r":20,"filament":1},
        {"view":"front","name":"eye pupil","x":390,"y":380,"r":20,"filament":1},{"view":"front","name":"eye white","x":384,"y":384,"r":20,"filament":2}]})", before, 2, names);
    REQUIRE(named);
    const auto two = SP::apply_spots(sphere.its, again, *named, views);
    REQUIRE(two.size() == 2);
    CHECK(again.segments.size() == before + 2);
    CHECK(named->name[before] == "left eye pupil");
    CHECK(named->name[before + 1] == "eye white");
}

TEST_CASE("SemanticPaint: a marked place with pieces of its own gets a close-up, whose answer colours the pieces", "[SemanticPaint]")
{
    const auto               views = SP::default_views();
    std::vector<std::string> names;
    for (const auto &v : views)
        names.push_back(v.name);
    // A cube's corner, seen from the isometric view in the middle of the picture: three sides meet there, each a piece.
    const TriangleMesh cube   = make_cube(10., 10., 10.);
    auto               seg    = SP::segment_mesh(cube.its);
    const size_t       before = seg.segments.size();
    auto parsed = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"isometric","name":"corner","x":384,"y":384,"r":110,"filament":2}]})", before, 2, names);
    REQUIRE(parsed);
    const auto closeups = SP::find_closeups(cube.its, *parsed, views);
    REQUIRE(closeups.size() == 1);
    CHECK(closeups[0].name == "corner");
    CHECK(closeups[0].spots == std::vector<int>{0});
    REQUIRE(closeups[0].pieces.size() == 3);
    // No face is in two pieces, and a piece's faces all face one way.
    std::set<int> all;
    for (const auto &piece : closeups[0].pieces) {
        REQUIRE(!piece.empty());
        const auto normal = [&cube](int t) {
            const auto &tri = cube.its.indices[size_t(t)];
            return (cube.its.vertices[tri(1)] - cube.its.vertices[tri(0)]).cross(cube.its.vertices[tri(2)] - cube.its.vertices[tri(0)]).normalized();
        };
        for (const int t : piece) {
            CHECK(all.insert(t).second);
            CHECK(double(normal(t).dot(normal(piece.front()))) == Catch::Approx(1.).margin(1e-6));
        }
    }
    // It is looked at straight on, and its second picture carries the three numbers.
    CHECK(double(closeups[0].view.view_dir.normalized().dot(views[5].view_dir.normalized())) > 0.9);
    std::vector<int> shown;
    const auto [bare, numbered] = SP::render_closeup(cube.its, closeups[0], 256, &shown);
    CHECK(shown == std::vector<int>{1, 2, 3});
    CHECK(bare.rgb.size() == size_t(256) * 256 * 3);
    CHECK(numbered.rgb != bare.rgb);
    CHECK(SP::encode_png(numbered).size() > 100);

    const std::string question = SP::build_closeup_prompt(closeups, {shown}, {{1, "PLA", "#000000", ""}, {2, "PLA", "#FFFFFF", ""}}, "a box", "a white top");
    CHECK(question.find("close-up 1 (marked as: corner): pictures 1 and 2") != std::string::npos);
    CHECK(question.find("Numbers in close-up 1: 1, 2, 3") != std::string::npos);
    CHECK(question.find("a white top") != std::string::npos);
    CHECK(question.find("must stay visible") != std::string::npos);
    CHECK(question.find("\"closeups\"") != std::string::npos);

    // The answer: piece 1 white, piece 2 left as it is, a piece that does not exist and a filament that does not exist are passed over.
    const std::string reply = R"(Here: {"closeups":[{"closeup":1,"pieces":[{"piece":1,"name":"top","filament":2},{"piece":2,"name":"side","filament":0},
        {"piece":7,"name":"none","filament":1},{"piece":3,"name":"front","filament":9}]},{"closeup":4,"pieces":[{"piece":1,"filament":1}]}],"notes":"done"})";
    const auto answer = SP::parse_closeups(reply, closeups, 2);
    REQUIRE(answer);
    REQUIRE(answer->pieces.size() == 1);
    REQUIRE(answer->pieces[0].size() == 3);
    CHECK(answer->pieces[0][0].filament == 2);
    CHECK(answer->pieces[0][0].name == "top");
    CHECK(answer->pieces[0][1].filament == 0);
    CHECK(answer->pieces[0][2].filament == 0);
    CHECK(answer->notes == "done");
    CHECK(!SP::parse_closeups(R"({"parts":[]})", closeups, 2));
    // No piece of the corner is most of what was looked at, so none is taken to be the surface around a feature.
    CHECK(closeups.front().around == -1);
    // Where one is, a filament the answer gives it is not taken: painted, it would end where the looking stopped.
    auto with_surface = closeups;
    with_surface.front().around = 0;
    const auto kept_out = SP::parse_closeups(R"({"closeups":[{"closeup":1,"pieces":[{"piece":1,"name":"surface","filament":2},{"piece":2,"name":"detail","filament":2}]}]})", with_surface, 2);
    REQUIRE(kept_out);
    CHECK(kept_out->pieces[0][0].filament == 0);
    CHECK(kept_out->pieces[0][0].name == "surface");
    CHECK(kept_out->pieces[0][1].filament == 2);
    CHECK(kept_out->left_out == 1);
    CHECK(answer->left_out == 0);
    // The question names that piece, so that the service is not asked for a colour that will not be used.
    CHECK(SP::build_closeup_prompt(with_surface, {shown}, {{1, "PLA", "#000000", ""}, {2, "PLA", "#FFFFFF", ""}}, "a box").find("Number 1 is the surface around the feature") != std::string::npos);
    CHECK(question.find("is the surface around the feature, cut off") == std::string::npos);

    // The close-up stands in for the mark at its place: the mark makes no patch, the coloured piece makes one, painted by its faces.
    const std::vector<char> replaced = SP::spots_replaced(parsed->spots.size(), closeups, *answer);
    CHECK(replaced == std::vector<char>{1});
    CHECK(SP::apply_spots(cube.its, seg, *parsed, views, 768, &replaced).empty());
    const auto patches = SP::apply_closeups(cube.its, seg, *parsed, closeups, *answer);
    REQUIRE(patches.size() == 1);
    CHECK(patches[0].by_faces);
    CHECK(patches[0].faces == closeups[0].pieces[0]);
    REQUIRE(seg.segments.size() == before + 1);
    CHECK(parsed->name[before] == "top");
    CHECK(parsed->filament[before] == 2);
    for (const int t : patches[0].faces)
        CHECK(seg.face_segment[size_t(t)] == int(before));
    // A mark gives way only where the coloured pieces hold a fair share of what it covers: with nine tenths of it on
    // a piece that got no filament (a nose on a smooth snout, a strip of the mouth's edge under it), the mark stays.
    auto mostly_elsewhere = closeups;
    mostly_elsewhere[0].cover = {{0.1f, 0.9f, 0.f}};
    CHECK(SP::spots_replaced(parsed->spots.size(), mostly_elsewhere, *answer) == std::vector<char>{0});
    mostly_elsewhere[0].cover = {{0.6f, 0.4f, 0.f}};
    CHECK(SP::spots_replaced(parsed->spots.size(), mostly_elsewhere, *answer) == std::vector<char>{1});
    // An answer that colours nothing leaves the marks as they were.
    SP::CloseUpAnswer nothing;
    nothing.pieces.assign(1, std::vector<SP::PieceChoice>(3));
    CHECK(SP::spots_replaced(parsed->spots.size(), closeups, nothing) == std::vector<char>{0});

    // A ball has no edges: a mark on it has no pieces, and gets no close-up.
    const TriangleMesh sphere = make_sphere(10., 0.1);
    auto on_ball = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"nose","x":384,"y":384,"r":60,"filament":2}]})", 1, 2, names);
    REQUIRE(on_ball);
    CHECK(SP::find_closeups(sphere.its, *on_ball, views).empty());
}

TEST_CASE("A part may ask for a colour no filament has, and a mixed filament is named as a mix", "[SemanticPaint]")
{
    const TriangleMesh cube = make_cube(10., 10., 10.);
    const auto         seg  = SP::segment_mesh(cube.its);
    const std::vector<SP::FilamentInfo> fil{{1, "PLA", "#FF0000", "", ""}, {2, "PLA", "#FFFFFF", "", ""}, {3, "PLA", "#FF8080", "", "1 and 2"}};
    const std::string prompt = SP::build_prompt(seg, fil, "box", {"front", "top"});
    CHECK(prompt.find("a mix of slots 1 and 2") != std::string::npos);
    CHECK(prompt.find("\"color\"") != std::string::npos);

    const auto out = SP::parse_suggestion(R"({"object":"x","parts":[
        {"segment":0,"filament":0,"color":"#e8b4c8"},
        {"segment":1,"filament":2,"color":"#123456"},
        {"segment":2,"filament":0,"color":"pink"},
        {"segment":3,"filament":0,"color":"A0B0C0"}]})", 4, 3);
    REQUIRE(out.has_value());
    REQUIRE(out->color.size() == 4);
    CHECK(out->color[0] == "#E8B4C8"); // read, made upper case
    CHECK(out->color[1].empty());      // a filament was given: the colour does not count
    CHECK(out->color[2].empty());      // not "#RRGGBB"
    CHECK(out->color[3] == "#A0B0C0"); // the "#" may be left out
}

TEST_CASE("A face marked as a whole gets one close-up that takes its marks, and colours no filament has are kept", "[SemanticPaint]")
{
    const auto               views = SP::default_views();
    std::vector<std::string> names;
    for (const auto &v : views)
        names.push_back(v.name);
    // The grooved ball of the test above, standing in for a face with an eye in the middle.
    TriangleMesh ball   = make_sphere(10., 0.02);
    const Vec3d  facing = -views[0].view_dir.normalized();
    auto         groove = [](double angle, double at) { return std::exp(-std::pow((angle - at) / 0.025, 2.)); };
    for (Vec3f &p : ball.its.vertices) {
        const Vec3d  d     = p.cast<double>().normalized();
        const double angle = std::acos(std::clamp(d.dot(facing), -1., 1.));
        p                  = (d * (10. - 0.04 * (groove(angle, 0.12) + groove(angle, 0.28)))).cast<float>();
    }
    auto seg    = SP::segment_mesh(ball.its);
    // The eye is marked a little off its place, with a colour no filament has; the face is marked round it.
    auto parsed = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"iris","x":400,"y":380,"r":20,"filament":0,"color":"#3a2a20"},
        {"view":"front","name":"bad","x":400,"y":380,"r":20,"filament":0,"color":"brown"}],
        "faces":[{"view":"front","x":384,"y":384,"r":130},{"view":"top","x":5000,"y":1,"r":3}]})", seg.segments.size(), 2, names);
    REQUIRE(parsed);
    REQUIRE(parsed->spots.size() == 1); // a colour that is no "#RRGGBB" with filament 0 is no mark
    CHECK(parsed->spots[0].filament == 0);
    CHECK(parsed->spots[0].color == "#3A2A20");
    REQUIRE(parsed->faces.size() == 1); // a circle outside its view is left out
    const auto closeups = SP::find_closeups(ball.its, *parsed, views);
    REQUIRE(closeups.size() == 1);
    CHECK(closeups[0].face);
    CHECK(closeups[0].spots == std::vector<int>{0});
    REQUIRE(closeups[0].cover.size() == 1);
    REQUIRE(closeups[0].pieces.size() >= 3);
    const std::string question = SP::build_closeup_prompt(closeups, {{1, 2, 3}}, {{1, "PLA", "#000000", ""}, {2, "PLA", "#FFFFFF", ""}}, "a ball");
    CHECK(question.find("a whole face") != std::string::npos);
    CHECK(question.find("\"color\"") != std::string::npos);

    // Given the parts the first question was asked with, no piece crosses from one into another.
    SP::Segmentation halves = seg;
    halves.segments.resize(2);
    for (size_t t = 0; t < ball.its.indices.size(); ++t)
        halves.face_segment[t] = ball.its.vertices[ball.its.indices[t](0)].x() > 0.f ? 1 : 0;
    const auto split = SP::find_closeups(ball.its, *parsed, views, 768, &halves);
    REQUIRE(split.size() == 1);
    for (const auto &piece : split[0].pieces) {
        std::set<int> parts_of;
        for (const int t : piece)
            parts_of.insert(halves.face_segment[size_t(t)]);
        CHECK(parts_of.size() == 1);
    }

    // A face marked with no spots on it (its eyes are parts of their own already) still gets its close-up.
    auto bare_face = SP::parse_suggestion(R"({"parts":[],"spots":[],"faces":[{"view":"front","x":384,"y":384,"r":130}]})", seg.segments.size(), 2, names);
    REQUIRE(bare_face);
    const auto only_face = SP::find_closeups(ball.its, *bare_face, views);
    REQUIRE(only_face.size() == 1);
    CHECK(only_face[0].face);
    CHECK(only_face[0].spots.empty());

    // A face's circles from several views land up to about its size to either side (on the cheeks, seen from the
    // sides): circles linked by a chain of near ones are one face, though the outer two are far apart. Here the views
    // are turned 20 degrees either way from the front, so each circle lands on the point that faces its view.
    {
        auto turned = [&](double deg) {
            const double a = deg * M_PI / 180.;
            const Vec3d  d = views[0].view_dir;
            return Vec3d(d.x() * std::cos(a) - d.y() * std::sin(a), d.x() * std::sin(a) + d.y() * std::cos(a), d.z());
        };
        const std::vector<SP::View> three = {views[0], {"left20", turned(20.), views[0].up}, {"right20", turned(-20.), views[0].up}};
        auto spread = SP::parse_suggestion(R"({"parts":[],"spots":[],"faces":[{"view":"front","x":384,"y":384,"r":100},
            {"view":"left20","x":384,"y":384,"r":100},{"view":"right20","x":384,"y":384,"r":100}]})", seg.segments.size(), 2,
                                           {"front", "left20", "right20"});
        REQUIRE(spread);
        const auto one_face = SP::find_closeups(ball.its, *spread, three);
        CHECK(std::count_if(one_face.begin(), one_face.end(), [](const SP::CloseUp &c) { return c.face; }) == 1);
        // Two circles in one view are two faces, however near: a face is listed once in each view.
        auto two = SP::parse_suggestion(R"({"parts":[],"spots":[],"faces":[{"view":"front","x":324,"y":384,"r":100},
            {"view":"front","x":444,"y":384,"r":100}]})", seg.segments.size(), 2, names);
        REQUIRE(two);
        const auto two_faces = SP::find_closeups(ball.its, *two, views);
        CHECK(std::count_if(two_faces.begin(), two_faces.end(), [](const SP::CloseUp &c) { return c.face; }) == 2);
    }

    // A piece given a colour no filament has counts as coloured: the marks on the face give way, and the colour is kept.
    const auto answer = SP::parse_closeups(R"({"closeups":[{"closeup":1,"pieces":[{"piece":2,"name":"iris","filament":0,"color":"5A3A2A"},
        {"piece":3,"name":"nothing","filament":0}]}]})", closeups, 2);
    REQUIRE(answer);
    CHECK(answer->pieces[0][1].color == "#5A3A2A");
    CHECK(answer->pieces[0][2].given() == false);
    CHECK(SP::spots_replaced(1, closeups, *answer, &parsed->spots) == std::vector<char>{1}); // the iris, in a near colour

    // A mark the close-up took up in no piece, as a cheek's blush on skin left as it is, stays: a piece away from the
    // mark coloured in another colour does not take it away; one under it does.
    const std::vector<float> &cover = closeups[0].cover[0];
    REQUIRE(cover.size() == closeups[0].pieces.size());
    const size_t under = size_t(std::max_element(cover.begin(), cover.end()) - cover.begin());
    const size_t away  = size_t(std::min_element(cover.begin(), cover.end()) - cover.begin());
    REQUIRE(cover[under] >= 0.3f);
    REQUIRE(cover[away] < 0.3f);
    auto piece_json = [](size_t k, const char *color) {
        return R"({"closeups":[{"closeup":1,"pieces":[{"piece":)" + std::to_string(k + 1) + R"(,"name":"x","filament":0,"color":")" + color + R"("}]}]})";
    };
    const auto elsewhere = SP::parse_closeups(piece_json(away, "#FFFFFF"), closeups, 2);
    REQUIRE(elsewhere);
    CHECK(SP::spots_replaced(1, closeups, *elsewhere, &parsed->spots) == std::vector<char>{0});
    const auto on_it = SP::parse_closeups(piece_json(under, "#FFFFFF"), closeups, 2);
    REQUIRE(on_it);
    CHECK(SP::spots_replaced(1, closeups, *on_it, &parsed->spots) == std::vector<char>{1});

    // Seen close, the answer may say a mark is not to be painted (eyes sculpted closed): it gives way, even when no piece
    // got a colour; one it keeps, or does not mention, stays.
    {
        const auto drop = SP::parse_closeups(R"({"closeups":[{"closeup":1,"pieces":[],"marks":[{"mark":"iris","keep":false}]}]})", closeups, 2);
        REQUIRE(drop);
        REQUIRE(drop->dropped.size() == 1);
        CHECK(drop->dropped[0].count("iris") == 1);
        CHECK(SP::spots_replaced(1, closeups, *drop, &parsed->spots) == std::vector<char>{1});
        const auto keep = SP::parse_closeups(R"({"closeups":[{"closeup":1,"pieces":[],"marks":[{"mark":"iris","keep":true}]}]})", closeups, 2);
        REQUIRE(keep);
        CHECK(SP::spots_replaced(1, closeups, *keep, &parsed->spots) == std::vector<char>{0});
        const auto other = SP::parse_closeups(R"({"closeups":[{"closeup":1,"pieces":[],"marks":[{"mark":"lips","keep":false}]}]})", closeups, 2);
        REQUIRE(other);
        CHECK(SP::spots_replaced(1, closeups, *other, &parsed->spots) == std::vector<char>{0});
    }

    // A feature no piece is (lips that are no shape of their own) is marked by the answer in the close-up's own picture
    // and painted where it lands there, sized from that picture; one outside the picture is counted, not placed. What the
    // answer could not paint is read with it.
    {
        const auto added = SP::parse_closeups(R"({"closeups":[{"closeup":1,"pieces":[],"add":[{"name":"lips","x":384,"y":384,"r":20,"filament":1},
            {"name":"beside","x":-60,"y":-60,"r":20,"filament":1},{"name":"no colour","x":384,"y":384,"r":20,"filament":0}]}],
            "not_done":["blue eyes: sculpted shut"]})", closeups, 2);
        REQUIRE(added);
        REQUIRE(added->added.size() == 1);
        REQUIRE(added->added[0].size() == 2); // a mark with no filament and no colour is no mark
        CHECK(added->not_done == std::vector<std::string>{"blue eyes: sculpted shut"});
        SP::Suggestion with = *parsed;
        const size_t   before_spots = with.spots.size();
        CHECK(SP::place_closeup_marks(ball.its, with, closeups, *added, 768) == 1);
        REQUIRE(with.spots.size() == before_spots + 1);
        const SP::Spot &lips = with.spots.back();
        CHECK(lips.placed);
        CHECK(lips.name == "lips");
        // The picture's middle is the close-up's own middle, on the face; 20 pixels are 20 / 768 of the picture's width.
        CHECK((lips.at - closeups[0].center).norm() < 0.2 * closeups[0].half);
        CHECK(lips.at_radius == Catch::Approx(20. / 768. * 2. * closeups[0].half).epsilon(0.02));
        SP::Segmentation painted = seg;
        std::vector<char> skip(with.spots.size(), 1);
        skip.back()              = 0;
        int        not_placed    = -1;
        const auto lip_patches   = SP::apply_spots(ball.its, painted, with, views, 768, &skip, &not_placed);
        REQUIRE(lip_patches.size() == 1);
        CHECK(not_placed == 0);
        CHECK(with.filament.back() == 1);
        CHECK(!lip_patches[0].faces.empty());
    }

    // A feature the close-up marks itself sits on pieces (an iris on the white of an eye): it is painted after them.
    {
        std::string all_white = R"({"closeups":[{"closeup":1,"pieces":[)";
        for (size_t k = 0; k < closeups[0].pieces.size(); ++k)
            all_white += (k ? "," : "") + std::string(R"({"piece":)") + std::to_string(k + 1) + R"(,"filament":2})";
        all_white += R"(],"add":[{"name":"iris","x":384,"y":384,"r":12,"filament":1}]}]})";
        const auto answer_iris = SP::parse_closeups(all_white, closeups, 2);
        REQUIRE(answer_iris);
        SP::Suggestion   with    = *parsed;
        SP::Segmentation painted = seg;
        int              missed  = -1;
        const auto       patches = SP::apply_closeup_answer(ball.its, painted, with, closeups, *answer_iris, views, 768, nullptr, &missed);
        CHECK(missed == 0);
        REQUIRE(!patches.empty());
        const SP::Spot &iris = with.spots.back();
        REQUIRE(iris.placed);
        // The face under the iris's middle shows the iris, not the white piece under it.
        size_t under = 0;
        double best  = 1e30;
        for (size_t t = 0; t < ball.its.indices.size(); ++t) {
            const Vec3d m = (ball.its.vertices[ball.its.indices[t](0)] + ball.its.vertices[ball.its.indices[t](1)] + ball.its.vertices[ball.its.indices[t](2)])
                                .cast<double>() / 3.;
            if ((m - iris.at).squaredNorm() < best) {
                best  = (m - iris.at).squaredNorm();
                under = t;
            }
        }
        const int part = painted.face_segment[under];
        REQUIRE(part >= 0);
        REQUIRE(size_t(part) < with.filament.size());
        CHECK(with.filament[size_t(part)] == 1);
        CHECK(with.name[size_t(part)] == "iris");
    }

    // The close-up question says where each piece is and how it is shaped (a groove round the middle is a ring), and
    // names the first answer's marks on the face, asking which are painted.
    {
        std::vector<SP::CloseUp> described = closeups;
        std::vector<int>         shown;
        SP::render_closeup(ball.its, described[0], 768, &shown, &described[0].looks);
        REQUIRE(described[0].looks.size() == described[0].pieces.size());
        REQUIRE(!shown.empty());
        size_t rings = 0, solid = 0;
        for (const int number : shown) {
            const std::string &look = described[0].looks[size_t(number - 1)];
            CHECK(!look.empty());
            (look.find("ring or arc") != std::string::npos ? rings : solid) += 1;
        }
        CHECK(rings >= 1);
        CHECK(solid >= 1);
        const std::string question = SP::build_closeup_prompt(described, {shown}, {{1, "PLA", "#000000", ""}, {2, "PLA", "#FFFFFF", ""}}, "a ball", {},
                                                              &*parsed);
        CHECK(question.find("Pieces of close-up 1 as its second picture shows them") != std::string::npos);
        CHECK(question.find("ring or arc") != std::string::npos);
        CHECK(question.find("Marks the first answer put on close-up 1") != std::string::npos);
        CHECK(question.find("\"iris\"") != std::string::npos);
        CHECK(question.find("\"marks\":[{\"mark\"") != std::string::npos);
        CHECK(question.find("\"add\":[{\"name\"") != std::string::npos);
        CHECK(question.find("768 by 768") != std::string::npos);
        CHECK(question.find("\"not_done\"") != std::string::npos);
    }
    // A piece in the mark's own colour away from it (eyes painted near-black, a dark-brown nose mark between them)
    // is another feature: the mark stays.
    REQUIRE(closeups[0].nearby.size() == 1);
    const auto far_one = std::find(closeups[0].nearby[0].begin(), closeups[0].nearby[0].end(), char(0));
    REQUIRE(far_one != closeups[0].nearby[0].end());
    const auto same_far = SP::parse_closeups(piece_json(size_t(far_one - closeups[0].nearby[0].begin()), "#3A2A20"), closeups, 2);
    REQUIRE(same_far);
    CHECK(SP::spots_replaced(1, closeups, *same_far, &parsed->spots) == std::vector<char>{0});
    // A mark given a filament slot and a piece given a colour asked for are compared by the slot's colour; a colour
    // that is no "#RRGGBB" matches nothing and throws nothing.
    size_t near_light = closeups[0].nearby[0].size();
    for (size_t k = 0; k < closeups[0].nearby[0].size(); ++k)
        if (closeups[0].nearby[0][k] && cover[k] < 0.3f)
            near_light = k;
    REQUIRE(near_light < closeups[0].nearby[0].size());
    std::vector<SP::Spot> slot_mark = parsed->spots;
    slot_mark[0].filament = 1; // "#000000" below
    slot_mark[0].color.clear();
    const auto dark = SP::parse_closeups(piece_json(near_light, "#101010"), closeups, 2);
    REQUIRE(dark);
    const std::vector<SP::FilamentInfo> slots = {{1, "PLA", "#000000", ""}, {2, "PLA", "#FFFFFF", ""}};
    CHECK(SP::spots_replaced(1, closeups, *dark, &slot_mark, &slots) == std::vector<char>{1});
    CHECK(SP::spots_replaced(1, closeups, *dark, &slot_mark) == std::vector<char>{0}); // the slot's colour unknown
    std::vector<SP::Spot> bad_mark = parsed->spots;
    bad_mark[0].color = "#GGGGGG";
    CHECK(SP::spots_replaced(1, closeups, *dark, &bad_mark, &slots) == std::vector<char>{0});
    const size_t before  = seg.segments.size();
    auto         patches = SP::apply_closeups(ball.its, seg, *parsed, closeups, *answer);
    REQUIRE(patches.size() == 1);
    REQUIRE(parsed->color.size() == before + 1);
    CHECK(parsed->color.back() == "#5A3A2A");
    CHECK(parsed->filament.back() == 0);

    // Without the close-up's answer the mark itself is a patch, with its colour.
    auto again   = SP::segment_mesh(ball.its);
    auto marked  = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"iris","x":384,"y":384,"r":20,"filament":0,"color":"#3A2A20"}]})",
                                        again.segments.size(), 2, names);
    REQUIRE(marked);
    const size_t parts = again.segments.size();
    REQUIRE(SP::apply_spots(ball.its, again, *marked, views).size() == 1);
    REQUIRE(marked->color.size() == parts + 1);
    CHECK(marked->color.back() == "#3A2A20");
}


namespace {
// A box whose every side is an n by n grid of squares: a dense mesh with sharp edges.
indexed_triangle_set dense_box(double size, int n)
{
    indexed_triangle_set its;
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side) {
            const int  u = (axis + 1) % 3, v = (axis + 2) % 3;
            const auto base = int(its.vertices.size());
            for (int i = 0; i <= n; ++i)
                for (int j = 0; j <= n; ++j) {
                    Vec3f p;
                    p(axis) = float(side * size);
                    p(u)    = float(size * i / n);
                    p(v)    = float(size * j / n);
                    its.vertices.push_back(p);
                }
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < n; ++j) {
                    const int a = base + i * (n + 1) + j, b = a + n + 1, c = b + 1, d = a + 1;
                    // Outward on both sides.
                    if (side == 1) {
                        its.indices.emplace_back(a, b, c);
                        its.indices.emplace_back(a, c, d);
                    } else {
                        its.indices.emplace_back(a, c, b);
                        its.indices.emplace_back(a, d, c);
                    }
                }
        }
    its_merge_vertices(its);
    return its;
}
} // namespace

TEST_CASE("A dense mesh is split at its folds, judged on a simplified copy", "[SemanticPaint]")
{
    const indexed_triangle_set box = dense_box(20., 60);
    REQUIRE(box.indices.size() > 40000);
    const auto seg = SP::segment_mesh(box);
    REQUIRE(seg.segments.size() == 6);
    for (const auto &s : seg.segments)
        CHECK(s.area_fraction == Catch::Approx(1. / 6.).margin(0.01));

    // A smooth ball has no fold anywhere, however it faces: one part.
    const TriangleMesh ball = make_sphere(10., 0.02);
    REQUIRE(ball.its.indices.size() > 40000);
    CHECK(SP::segment_mesh(ball.its).segments.size() == 1);
}

TEST_CASE("Shallow grooves round a marked place give its close-up pieces", "[SemanticPaint]")
{
    const auto               views = SP::default_views();
    std::vector<std::string> names;
    for (const auto &v : views)
        names.push_back(v.name);
    // A dense ball with two shallow ring grooves round the point the front view looks at, like the rims of an eye's
    // iris and of the eye on a face: too gentle anywhere for the fill tool's 30 degrees to stop at.
    TriangleMesh  ball   = make_sphere(10., 0.02);
    const Vec3d   facing = -views[0].view_dir.normalized();
    auto          groove = [](double angle, double at) { return std::exp(-std::pow((angle - at) / 0.025, 2.)); };
    for (Vec3f &p : ball.its.vertices) {
        const Vec3d  d     = p.cast<double>().normalized();
        const double angle = std::acos(std::clamp(d.dot(facing), -1., 1.));
        p                  = (d * (10. - 0.04 * (groove(angle, 0.12) + groove(angle, 0.28)))).cast<float>();
    }
    // Nowhere does the surface bend by 30 degrees from one face to the next.
    const auto neighbors = its_face_neighbors(ball.its);
    const auto normal    = [&ball](int t) {
        const auto &tri = ball.its.indices[size_t(t)];
        return Vec3f((ball.its.vertices[tri(1)] - ball.its.vertices[tri(0)]).cross(ball.its.vertices[tri(2)] - ball.its.vertices[tri(0)]).normalized());
    };
    double sharpest = 1.;
    for (size_t t = 0; t < ball.its.indices.size(); ++t)
        for (int k = 0; k < 3; ++k)
            if (neighbors[t](k) >= 0)
                sharpest = std::min(sharpest, double(normal(int(t)).dot(normal(neighbors[t](k)))));
    REQUIRE(sharpest > std::cos(30. * M_PI / 180.));

    auto       seg    = SP::segment_mesh(ball.its);
    auto       parsed = SP::parse_suggestion(R"({"parts":[],"spots":[{"view":"front","name":"eye","x":384,"y":384,"r":60,"filament":2}]})",
                                             seg.segments.size(), 2, names);
    REQUIRE(parsed);
    const auto closeups = SP::find_closeups(ball.its, *parsed, views);
    REQUIRE(closeups.size() == 1);
    REQUIRE(closeups[0].pieces.size() >= 3);
    // One piece is the disc inside the inner groove, and none crosses a groove.
    auto angle_of = [&](int t) {
        const auto &tri = ball.its.indices[size_t(t)];
        const Vec3d m   = ((ball.its.vertices[tri(0)] + ball.its.vertices[tri(1)] + ball.its.vertices[tri(2)]) / 3.f).cast<double>().normalized();
        return std::acos(std::clamp(m.dot(facing), -1., 1.));
    };
    bool disc = false;
    for (const auto &piece : closeups[0].pieces) {
        double lo = 10., hi = 0.;
        for (const int t : piece) {
            lo = std::min(lo, angle_of(t));
            hi = std::max(hi, angle_of(t));
        }
        disc = disc || (lo < 0.02 && hi < 0.16);
        const bool crosses_inner = lo < 0.08 && hi > 0.16;
        const bool crosses_outer = lo < 0.24 && hi > 0.32;
        CHECK_FALSE(crosses_inner);
        CHECK_FALSE(crosses_outer);
    }
    CHECK(disc);
}

TEST_CASE("SemanticPaint: the same question gets the answer it got before, another question does not", "[SemanticPaint]")
{
    const std::vector<std::string> pictures = {std::string("\x89PNG one", 8), std::string("\x89PNG two\0x", 10)};
    const std::string key = SP::question_key("command\nclaude -p\n\n", "Which colour?", pictures);
    REQUIRE(key.size() == 64);
    CHECK(SP::question_key("command\nclaude -p\n\n", "Which colour?", pictures) == key); // the same question, the same key
    // Anything else asked, or another service or model asked, is another question.
    CHECK(SP::question_key("command\nclaude -p\nopus\n", "Which colour?", pictures) != key);
    CHECK(SP::question_key("command\nclaude -p\n\n", "Which colour? ", pictures) != key);
    CHECK(SP::question_key("command\nclaude -p\n\n", "Which colour?", {pictures[0], std::string("\x89PNG two\0y", 10)}) != key);
    CHECK(SP::question_key("command\nclaude -p\n\n", "Which colour?", {pictures[1], pictures[0]}) != key);
    CHECK(SP::question_key("command\nclaude -p\n\n", "Which colour?", {pictures[0]}) != key);
    // Pieces are kept apart: moving a character from one piece to the next is another question.
    CHECK(SP::question_key("ab", "c", {}) != SP::question_key("a", "bc", {}));

    const boost::filesystem::path dir = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("nia-answers-%%%%-%%%%");
    CHECK_FALSE(SP::stored_answer(dir.string(), key));                     // nothing kept yet, and no folder
    REQUIRE(SP::store_answer(dir.string(), key, "{\"parts\":[]}"));      // the folder is made
    CHECK(SP::stored_answer(dir.string(), key) == std::optional<std::string>("{\"parts\":[]}"));
    REQUIRE(SP::store_answer(dir.string(), key, "{\"parts\":[1]}"));     // asked again: the new answer takes its place
    CHECK(SP::stored_answer(dir.string(), key) == std::optional<std::string>("{\"parts\":[1]}"));
    CHECK_FALSE(boost::filesystem::exists(dir / (key + ".part")));
    // Only a key as question_key() makes one names a file: no path, no other text, no empty answer.
    CHECK_FALSE(SP::store_answer(dir.string(), "../escape", "x"));
    CHECK_FALSE(SP::store_answer(dir.string(), std::string(64, 'G'), "x"));
    CHECK_FALSE(SP::store_answer(dir.string(), key, ""));
    CHECK_FALSE(SP::store_answer(dir.string(), "", "x")); // a question that could not be hashed is never kept
    CHECK_FALSE(SP::stored_answer(dir.string(), "../escape"));
    CHECK_FALSE(SP::stored_answer("", key));
    boost::filesystem::remove_all(dir);
}
