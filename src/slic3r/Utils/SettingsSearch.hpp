#pragma once

#include <string>
#include <vector>

// Settings search in plain words (NIA Phase 9 item 3): a question or a problem typed in the Speed Dial ("corners are
// lifting", "strings between parts") is matched to the settings that answer it. Offline: a list of everyday problems,
// each naming its settings with a reason, and every setting's own name and tooltip. With the user's AI service, only on
// request: the question and the names of the settings are sent, and the answer may only name settings from that list.
// Nothing here changes a setting.
namespace Slic3r { namespace SettingsSearch {

/// A setting that can be answered with: its key, the tab it is on and the words it is known by.
struct Setting
{
    std::string key;
    char        kind = 'p'; ///< 'p' process, 'f' filament, 'm' printer
    std::string label;      ///< its name, in English
    std::string tooltip;    ///< its tooltip, in English
};

/// A setting found for a question, with the reason it answers it.
struct Hit
{
    std::string key;
    char        kind = 'p';
    std::string reason;  ///< English; marked for translation when it comes from the problem list, the tooltip's first sentence otherwise
    bool        from_problem = false; ///< matched an everyday problem (a confident answer), not only words of a tooltip
    int         score = 0;
};

/// At most this many settings are answered.
constexpr size_t kMaxHits = 8;
/// At most this many settings are taken from the AI service's answer.
constexpr size_t kMaxAiHits = 6;

/// The words of *text* that carry meaning: lower case, split at anything not a letter or digit, common words left out
/// and simple endings taken off ("lifting" -> "lift", "corners" -> "corner").
std::vector<std::string> words_of(const std::string &text);

/// The settings answering *question*, best first, among *settings* (a problem's setting not in *settings* is left out).
/// Empty for a question of fewer than two meaningful words that matches no problem.
std::vector<Hit> answer(const std::string &question, const std::vector<Setting> &settings);

/// Whether *hits* hold an answer from the problem list, not only tooltip words: when not, the AI service is offered.
bool confident(const std::vector<Hit> &hits);

/// What is sent to the AI service: how to answer, the question, and the settings' keys and names, one per line.
std::string ai_prompt(const std::string &question, const std::vector<Setting> &settings);

/// The settings named in *reply*: the first JSON object with "settings" [{key, reason}], keeping only keys of
/// *settings*, with a reason, no repeat, at most kMaxAiHits. *dropped* counts the rest. Bounded on any reply.
std::vector<Hit> parse_ai(const std::string &reply, const std::vector<Setting> &settings, size_t *dropped = nullptr);

}} // namespace Slic3r::SettingsSearch
