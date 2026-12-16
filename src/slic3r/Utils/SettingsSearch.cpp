#include "SettingsSearch.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>

#include <nlohmann/json.hpp>

// Marked for translation here, translated where shown.
#ifndef L
#define L(s) s
#endif

namespace Slic3r { namespace SettingsSearch {

namespace {

struct Answer
{
    const char *key;
    char        kind;
    const char *reason;
};

// An everyday problem or wish: the words it is said with, and the settings that answer it, the first most directly.
struct Problem
{
    const char         *triggers; // words, space separated; matched after words_of() on both sides
    std::vector<Answer> answers;
};

// TRN Reasons shown beside a setting found by the Speed Dial's plain-words search: why this setting answers the question.
const std::vector<Problem> &problems()
{
    static const std::vector<Problem> list = {
        {"corner corners lift lifting warp warping curl curling peel peeling",
         {{"brim_type", 'p', L("A brim around the first layer holds corners and edges down on the bed.")},
          {"brim_width", 'p', L("A wider brim holds the edges down more firmly.")},
          {"initial_layer_speed", 'p', L("A slower first layer sticks to the bed better.")}}},
        {"stick sticking adhesion adhere loose detach",
         {{"initial_layer_speed", 'p', L("A slower first layer sticks to the bed better.")},
          {"initial_layer_print_height", 'p', L("A thicker first layer is more forgiving of a bed that is not quite level.")},
          {"initial_layer_line_width", 'p', L("Wider first-layer lines press more plastic onto the bed.")},
          {"brim_type", 'p', L("A brim adds area on the bed for the first layer to hold on to.")}}},
        {"string strings stringing hair hairs wisp wisps ooze oozing cobweb",
         {{"retraction_length", 'm', L("Pulling the filament back further before a travel move stops it oozing on the way.")},
          {"retraction_speed", 'm', L("A faster pull-back leaves less time for the filament to ooze.")},
          {"nozzle_temperature", 'f', L("A slightly cooler nozzle oozes less.")},
          {"wipe", 'm', L("Wiping the nozzle before a travel move leaves less behind.")}}},
        {"stronger strong strength weak break breaks snap snaps sturdy durable",
         {{"wall_loops", 'p', L("More walls make the outside of a part stronger.")},
          {"sparse_infill_density", 'p', L("Denser infill makes the inside stronger.")},
          {"top_shell_layers", 'p', L("More top and bottom layers make the flat faces stronger.")},
          {"sparse_infill_pattern", 'p', L("Some infill patterns, such as gyroid or cubic, are strong in every direction.")}}},
        {"faster fast quick quicker speed slow long hours",
         {{"layer_height", 'p', L("Thicker layers mean fewer layers and a shorter print.")},
          {"sparse_infill_density", 'p', L("Less infill prints faster.")},
          {"sparse_infill_speed", 'p', L("Infill is hidden inside, so it can print faster without showing.")},
          {"inner_wall_speed", 'p', L("Inner walls are hidden behind the outer one and can print faster.")}}},
        {"top pillow pillowing iron ironing",
         {{"ironing_type", 'p', L("Ironing passes the hot nozzle over the top surface again to smooth it.")},
          {"top_shell_layers", 'p', L("More top layers close the gaps over the infill.")},
          {"top_surface_pattern", 'p', L("The pattern of the top layer changes how it looks and feels.")}}},
        {"detail details fine finer resolution quality visible lines",
         {{"layer_height", 'p', L("Thinner layers show finer detail and smoother sides; the print takes longer.")},
          {"outer_wall_speed", 'p', L("A slower outer wall looks cleaner.")}}},
        {"seam seams zit zits scar",
         {{"seam_position", 'p', L("Where each layer starts and ends: aligned, at the back, at the nearest point or scattered.")},
          {"seam_gap", 'p', L("A small gap where the loop closes keeps the seam from bulging.")}}},
        {"elephant foot flare flared wider spread",
         {{"elefant_foot_compensation", 'p', L("Shrinks the first layer so the bottom edge is not wider than the rest.")},
          {"initial_layer_print_height", 'p', L("A thinner first layer is squashed out less.")}}},
        {"overhang overhangs droop drooping sag sagging underside",
         {{"enable_support", 'p', L("Supports hold up parts of the model that would otherwise print in the air.")},
          {"support_threshold_angle", 'p', L("The steepness from which a part gets supports.")},
          {"overhang_fan_speed", 'f', L("More cooling on overhangs makes them set before they droop.")}}},
        {"support supports remove removal",
         {{"support_top_z_distance", 'p', L("A larger gap between support and part makes the supports come off more easily.")},
          {"support_interface_top_layers", 'p', L("Interface layers give the support a smoother top that parts from the model cleanly.")},
          {"support_type", 'p', L("Tree supports touch the model in fewer places.")}}},
        {"bridge bridges bridging span",
         {{"bridge_speed", 'p', L("A slower bridge sags less.")},
          {"bridge_flow", 'p', L("Less flow on bridges makes thinner strands that sag less.")},
          {"overhang_fan_speed", 'f', L("More cooling sets the bridge strands before they sag.")}}},
        {"cheaper cheap cost save saving waste lighter material",
         {{"sparse_infill_density", 'p', L("Less infill saves the most filament.")},
          {"wall_loops", 'p', L("Fewer walls use less filament.")},
          {"top_shell_layers", 'p', L("Fewer top and bottom layers use less filament.")}}},
        {"hole holes fit fits tight tolerance dimension dimensions accurate accuracy undersized oversized",
         {{"xy_hole_compensation", 'p', L("Makes holes larger or smaller so pins and screws fit.")},
          {"xy_contour_compensation", 'p', L("Makes outer edges larger or smaller so parts fit together.")}}},
        {"gap gaps underextrusion underextruded thin missing",
         {{"filament_flow_ratio", 'f', L("More flow fills gaps in walls and between lines.")},
          {"detect_thin_wall", 'p', L("Prints a wall too thin for two lines as one line instead of leaving it out.")}}},
        {"color colour colors colours bleed purge tower contamination",
         {{"enable_prime_tower", 'p', L("A prime tower takes the purged filament at each color change, away from the model.")}}},
        {"ghost ghosting through",
         {{"wall_loops", 'p', L("More walls keep the infill from showing through.")},
          {"infill_wall_overlap", 'p', L("Less overlap keeps the infill from pressing through the walls.")}}},
        {"small tiny melt melting deform deformed blob blobs blobby cool cooling",
         {{"slow_down_layer_time", 'f', L("A minimum time per layer gives small parts time to cool.")},
          {"fan_min_speed", 'f', L("More fan cools small parts.")}}},
    };
    return list;
}

const std::set<std::string> &common_words()
{
    static const std::set<std::string> words = {"a",     "an",    "the",   "is",    "are",  "was",   "were",  "be",    "been",  "my",
                                                "it",    "its",   "this",  "that",  "to",   "too",   "of",    "on",    "in",    "at",
                                                "and",   "or",    "but",   "how",   "do",   "does",  "i",     "me",    "can",   "get",
                                                "gets",  "keep",  "keeps", "make",  "so",   "very",  "with",  "from",  "for",   "not",
                                                "no",    "there", "their", "them",  "they", "what",  "why",   "when",  "where", "should",
                                                "would", "could", "our",   "your",  "just", "like",  "some",  "all",   "more",  "less",
                                                "much",  "lot",   "lots",  "between", "parts", "part", "print", "prints", "printing",
                                                "printed", "model", "stop", "want", "need", "help", "fix", "after", "before", "off", "up", "out",
                                                "into", "onto", "over", "keeps", "still", "always", "every", "really"};
    return words;
}

std::string stem(std::string w)
{
    const auto ends = [&w](const char *s) {
        const std::string e(s);
        return w.size() > e.size() && w.compare(w.size() - e.size(), e.size(), e) == 0;
    };
    if (ends("ing") && w.size() > 5)
        w.resize(w.size() - 3);
    else if (ends("ies") && w.size() > 4)
        w = w.substr(0, w.size() - 3) + "y";
    else if (ends("ed") && w.size() > 4)
        w.resize(w.size() - 2);
    else if (ends("s") && !ends("ss") && w.size() > 3)
        w.resize(w.size() - 1);
    // "stringing" -> "string", "string" -> "string"; "oozing" -> "ooz", "ooze" -> "ooz"
    if (ends("e") && w.size() > 3)
        w.resize(w.size() - 1);
    return w;
}

std::string first_sentence(const std::string &text)
{
    const size_t end = text.find(". ");
    std::string  s   = end == std::string::npos ? text : text.substr(0, end + 1);
    if (s.size() > 200) {
        s.resize(200);
        while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) // not inside a UTF-8 character
            s.pop_back();
        if (!s.empty() && static_cast<unsigned char>(s.back()) >= 0xC0)
            s.pop_back();
        s += "…";
    }
    return s;
}

} // namespace

std::vector<std::string> words_of(const std::string &text)
{
    std::vector<std::string> out;
    std::string              w;
    const auto               flush = [&]() {
        if (!w.empty() && common_words().count(w) == 0) {
            const std::string s = stem(w);
            if (s.size() >= 2 && std::find(out.begin(), out.end(), s) == out.end())
                out.push_back(s);
        }
        w.clear();
    };
    for (unsigned char c : text.substr(0, 400)) { // a question, not a document
        if (std::isalnum(c))
            w.push_back(char(std::tolower(c)));
        else
            flush();
    }
    flush();
    return out;
}

std::vector<Hit> answer(const std::string &question, const std::vector<Setting> &settings)
{
    const std::vector<std::string> asked = words_of(question);
    if (asked.empty())
        return {};
    std::unordered_map<std::string, const Setting *> known;
    for (const Setting &s : settings)
        known.emplace(s.key, &s);

    std::vector<Hit> hits;
    const auto       add = [&hits](const std::string &key, char kind, const std::string &reason, bool from_problem, int score) {
        auto it = std::find_if(hits.begin(), hits.end(), [&key, kind](const Hit &h) { return h.key == key && h.kind == kind; });
        if (it == hits.end())
            hits.push_back({key, kind, reason, from_problem, score});
        else if (score > it->score) {
            it->score        = score;
            it->reason       = reason;
            it->from_problem = from_problem;
        }
    };

    // Everyday problems: each word of the question that is one of a problem's words counts.
    for (const Problem &p : problems()) {
        const std::vector<std::string> triggers = words_of(p.triggers);
        int                            matched  = 0;
        for (const std::string &w : asked)
            if (std::find(triggers.begin(), triggers.end(), w) != triggers.end())
                ++matched;
        if (matched == 0)
            continue;
        for (size_t i = 0; i < p.answers.size(); ++i)
            if (known.count(p.answers[i].key) != 0)
                add(p.answers[i].key, p.answers[i].kind, p.answers[i].reason, true, 100 * matched + 20 - int(i));
    }

    // The settings' own names and tooltips, for a question of two words or more: a word in the name counts more.
    if (asked.size() >= 2)
        for (const Setting &s : settings) {
            const std::vector<std::string> label = words_of(s.label), tip = words_of(s.tooltip);
            int                            score = 0, distinct = 0;
            for (const std::string &w : asked) {
                const bool in_label = std::find(label.begin(), label.end(), w) != label.end();
                const bool in_tip   = std::find(tip.begin(), tip.end(), w) != tip.end();
                if (in_label || in_tip)
                    ++distinct;
                score += in_label ? 3 : in_tip ? 1 : 0;
            }
            // Two different words of the question, or one in the name and another in the tooltip.
            if (distinct >= 2 && score >= 3)
                add(s.key, s.kind, first_sentence(s.tooltip.empty() ? s.label : s.tooltip), false, score);
        }

    std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) { return a.score > b.score; });
    if (hits.size() > kMaxHits)
        hits.resize(kMaxHits);
    return hits;
}

bool confident(const std::vector<Hit> &hits)
{
    return std::any_of(hits.begin(), hits.end(), [](const Hit &h) { return h.from_problem; });
}

namespace {
// A key that more than one tab lists (compatible_printers, inherits) is named with its tab in the list sent to the AI
// service ("inherits@filament"), so that an answer naming it says which tab's setting it means.
const char *kind_name(char kind) { return kind == 'f' ? "filament" : kind == 'm' ? "printer" : "print"; }

std::unordered_map<std::string, int> kinds_per_key(const std::vector<Setting> &settings)
{
    std::unordered_map<std::string, int> count;
    for (const Setting &st : settings)
        ++count[st.key];
    return count;
}
} // namespace

std::string ai_prompt(const std::string &question, const std::vector<Setting> &settings)
{
    std::ostringstream s;
    s << "Someone using a 3D-printing slicer asked the question below. Name the slicer settings from the list that they "
         "would look at to answer it, the most useful first, at most "
      << kMaxAiHits
      << ", each with one sentence saying why. Name only settings from the list, by their key. Answer with one JSON object "
         "and nothing else:\n{\"settings\": [{\"key\": \"<key from the list>\", \"reason\": \"<one sentence>\"}]}\n\n"
         "Question: "
      << question.substr(0, 400) << "\n\nSettings (key: name):\n";
    const std::unordered_map<std::string, int> count = kinds_per_key(settings);
    for (const Setting &st : settings)
        s << st.key << (count.at(st.key) > 1 ? std::string("@") + kind_name(st.kind) : std::string()) << ": " << st.label << "\n";
    return s.str();
}

std::vector<Hit> parse_ai(const std::string &reply, const std::vector<Setting> &settings, size_t *dropped)
{
    std::vector<Hit> out;
    size_t           lost = 0;
    const std::string text = reply.substr(0, 64 * 1024);
    nlohmann::json    found;
    // The first object with "settings": tried from each '{', at most 32 places.
    size_t start = text.find('{');
    for (int tries = 0; start != std::string::npos && tries < 32; ++tries, start = text.find('{', start + 1)) {
        int  depth = 0;
        bool in_string = false, escaped = false;
        size_t end = std::string::npos;
        for (size_t i = start; i < text.size(); ++i) {
            const char c = text[i];
            if (in_string) {
                if (escaped)
                    escaped = false;
                else if (c == '\\')
                    escaped = true;
                else if (c == '"')
                    in_string = false;
            } else if (c == '"')
                in_string = true;
            else if (c == '{')
                ++depth;
            else if (c == '}' && --depth == 0) {
                end = i;
                break;
            }
            if (depth > 16)
                break;
        }
        if (end == std::string::npos)
            continue;
        nlohmann::json j = nlohmann::json::parse(text.substr(start, end - start + 1), nullptr, false);
        if (j.is_object() && j.contains("settings") && j["settings"].is_array()) {
            found = std::move(j);
            break;
        }
    }
    if (found.is_null()) {
        if (dropped)
            *dropped = 0;
        return out;
    }
    // The key as listed: plain, or with its tab where more than one tab lists it. A plain key that more than one tab
    // lists takes the first, as before the tab was named.
    std::unordered_map<std::string, std::pair<std::string, char>> known;
    const std::unordered_map<std::string, int>                    count = kinds_per_key(settings);
    for (const Setting &st : settings) {
        known.emplace(st.key, std::make_pair(st.key, st.kind));
        if (count.at(st.key) > 1)
            known.emplace(st.key + "@" + kind_name(st.kind), std::make_pair(st.key, st.kind));
    }
    for (const nlohmann::json &item : found["settings"]) {
        const std::string named  = item.is_object() && item.contains("key") && item["key"].is_string() ? item["key"].get<std::string>() : std::string();
        std::string       reason = item.is_object() && item.contains("reason") && item["reason"].is_string() ? item["reason"].get<std::string>() : std::string();
        const auto        it     = known.find(named);
        const bool        repeat = it != known.end() && std::any_of(out.begin(), out.end(), [&it](const Hit &h) {
                                return h.key == it->second.first && h.kind == it->second.second;
                            });
        if (it == known.end() || reason.empty() || repeat || out.size() >= kMaxAiHits) {
            ++lost;
            continue;
        }
        out.push_back({it->second.first, it->second.second, first_sentence(reason), false, int(kMaxAiHits - out.size())});
    }
    if (dropped)
        *dropped = lost;
    return out;
}

}} // namespace Slic3r::SettingsSearch
