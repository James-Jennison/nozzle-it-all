#include "GCodeToolRemap.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/system/error_code.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <initializer_list>
#include <ios>
#include <string>
#include <string_view>
#include <vector>

namespace Slic3r {
namespace GCodeToolRemap {

namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_space(char c) { return c == ' ' || c == '\t'; }
char upper(char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }

bool starts_with_word(std::string_view text, std::string_view word)
{
    if (text.size() < word.size())
        return false;
    for (size_t i = 0; i < word.size(); ++i)
        if (upper(text[i]) != word[i])
            return false;
    return text.size() == word.size() || is_space(text[word.size()]);
}

// Reads the digits at `pos`; false when there are none or more than a tool number can have.
bool read_number(std::string_view text, size_t pos, int &value, size_t &end)
{
    end = pos;
    value = 0;
    while (end < text.size() && is_digit(text[end]) && end - pos < 4)
        value = value * 10 + (text[end++] - '0');
    return end > pos && (end == text.size() || !is_digit(text[end]));
}

int mapped(const std::vector<int> &filament_to_tool, int filament)
{
    return filament >= 0 && static_cast<size_t>(filament) < filament_to_tool.size() ? filament_to_tool[filament] : UNMAPPED;
}

// True when a word of the code part is `T<digits>` or holds `TOOL=<digit>`: a tool named as a parameter.
bool names_a_tool(std::string_view code, size_t from)
{
    size_t i = from;
    while (i < code.size()) {
        while (i < code.size() && is_space(code[i]))
            ++i;
        size_t word_end = i;
        while (word_end < code.size() && !is_space(code[word_end]))
            ++word_end;
        const std::string_view word = code.substr(i, word_end - i);
        if (word.size() >= 2 && upper(word[0]) == 'T' && is_digit(word[1])) {
            size_t k = 1;
            while (k < word.size() && is_digit(word[k]))
                ++k;
            if (k == word.size())
                return true;
        }
        if (word.size() > 5 && starts_with_word(std::string(word.substr(0, 4)), "TOOL") && word[4] == '=' && is_digit(word[5]))
            return true;
        // A lane named outright ("LANE=CANVAS_2"): the source is chosen past the tool numbers.
        if (word.size() > 5 && starts_with_word(std::string(word.substr(0, 4)), "LANE") && word[4] == '=')
            return true;
        i = word_end;
    }
    return false;
}

// Commands that choose a filament source, or change which lane answers to a tool number, without a tool number
// this file's renumbering could follow.
bool selects_a_source(std::string_view code)
{
    for (const std::string_view command : {"CHANGE_TOOL", "SET_MAP", "ACTIVATE_EXTRUDER", "TOOL_LOAD", "SET_LANE_LOADED", "AFC_SWAP_MAPPING",
                                           "AFC_ADD_MAPPING", "AFC_REMOVE_MAPPING", "AFC_RESET_MAPPING", "AFC_ENABLE_MULTIPLE_MAPPING"})
        if (starts_with_word(code, command))
            return true;
    return false;
}

} // namespace

LineResult remap_line(std::string &line, const std::vector<int> &filament_to_tool)
{
    size_t start = 0;
    while (start < line.size() && is_space(line[start]))
        ++start;
    if (start == line.size() || line[start] == ';')
        return LineResult::Unchanged;
    // The code part ends at a comment; a trailing carriage return stays outside it.
    size_t code_end = line.find(';', start);
    if (code_end == std::string::npos)
        code_end = line.size();
    while (code_end > start && (line[code_end - 1] == '\r' || is_space(line[code_end - 1])))
        --code_end;
    const std::string_view code(line.data() + start, code_end - start);

    // "T<n>", alone or followed by parameters (AFC's "T1 PURGE_LENGTH=...").
    if (upper(code[0]) == 'T' && code.size() >= 2 && is_digit(code[1])) {
        int    filament = 0;
        size_t end = 0;
        if (!read_number(code, 1, filament, end) || (end < code.size() && !is_space(code[end])))
            return LineResult::NotUnderstood;
        if (names_a_tool(code, end))
            return LineResult::NotUnderstood;
        const int tool = mapped(filament_to_tool, filament);
        if (tool < 0)
            return LineResult::NoTool;
        line.replace(start + 1, end - 1, std::to_string(tool));
        return LineResult::Rewritten;
    }

    // "PRINT_START ... TOOL=<n> ...": the lane the print starts from.
    if (starts_with_word(code, "PRINT_START")) {
        size_t found = std::string::npos;
        size_t i = 11;
        while (i < code.size()) {
            while (i < code.size() && is_space(code[i]))
                ++i;
            size_t word_end = i;
            while (word_end < code.size() && !is_space(code[word_end]))
                ++word_end;
            const std::string_view word = code.substr(i, word_end - i);
            if (word.size() > 5 && starts_with_word(std::string(word.substr(0, 4)), "TOOL") && word[4] == '=') {
                if (found != std::string::npos)
                    return LineResult::NotUnderstood;
                found = i + 5;
            } else if (word.size() >= 2 && upper(word[0]) == 'T' && is_digit(word[1]) && names_a_tool(word, 0))
                return LineResult::NotUnderstood;
            i = word_end;
        }
        if (found == std::string::npos)
            return LineResult::Unchanged;
        int    filament = 0;
        size_t end = 0;
        if (!read_number(code, found, filament, end) || (end < code.size() && !is_space(code[end])))
            return LineResult::NotUnderstood;
        const int tool = mapped(filament_to_tool, filament);
        if (tool < 0)
            return LineResult::NoTool;
        line.replace(start + found, end - found, std::to_string(tool));
        return LineResult::Rewritten;
    }

    return names_a_tool(code, 0) || selects_a_source(code) ? LineResult::NotUnderstood : LineResult::Unchanged;
}

namespace {

bool is_regex_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

// Finds Moonraker's temperature-list pattern, `;\s(?:nozzle_)?temperature\s=\s`, anywhere in `line`, from `from` on.
// Returns where the `;` is and sets `value` to where the list starts, or npos.
size_t find_temperature_key(std::string_view line, size_t from, size_t &value)
{
    for (size_t semi = line.find(';', from); semi != std::string_view::npos; semi = line.find(';', semi + 1)) {
        size_t i = semi + 1;
        if (i >= line.size() || !is_regex_space(line[i]))
            continue;
        ++i;
        if (line.compare(i, 7, "nozzle_") == 0)
            i += 7;
        if (line.compare(i, 11, "temperature") != 0)
            continue;
        i += 11;
        if (i + 2 < line.size() && is_regex_space(line[i]) && line[i + 1] == '=' && is_regex_space(line[i + 2])) {
            value = i + 3;
            return semi;
        }
    }
    return std::string_view::npos;
}

// True when Moonraker's pattern matches across the line break between `previous` and `next`: one of its `\s`
// is the newline itself. Only the ends of the two lines can take part; the pattern is 23 characters at most.
bool temperature_key_spans_lines(std::string_view previous, std::string_view next)
{
    const size_t     keep = 24;
    const std::string joined = std::string(previous.substr(previous.size() > keep ? previous.size() - keep : 0)) + '\n' +
                               std::string(next.substr(0, keep));
    const size_t     newline = std::min(previous.size(), keep);
    size_t           value = 0;
    for (size_t from = 0;;) {
        const size_t semi = find_temperature_key(joined, from, value);
        if (semi == std::string::npos)
            return false;
        if (semi < newline && newline < value)
            return true;
        from = semi + 1;
    }
}

// The first `max` bytes of `text`, cut back to a whole UTF-8 character.
std::string utf8_prefix(const std::string &text, size_t max)
{
    if (text.size() <= max)
        return text;
    size_t n = max;
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80)
        --n;
    return text.substr(0, n);
}

} // namespace

TemperatureLine remap_temperature_line(std::string &line, const std::vector<int> &filament_to_tool)
{
    size_t value = 0;
    const size_t semi = find_temperature_key(line, 0, value);
    if (semi == std::string::npos)
        return TemperatureLine::None;
    // Only the settings comment's own form is rewritten: the key at the start of the line, nothing else on it.
    size_t probe = 0;
    if (semi != 0 || find_temperature_key(line, value, probe) != std::string::npos)
        return TemperatureLine::NotUnderstood;
    size_t end = line.size();
    if (end > value && line[end - 1] == '\r')
        --end;

    // Moonraker splits on ',' and ';' and strips white space around each value.
    std::vector<int> temps;
    for (size_t i = value; i <= end;) {
        size_t sep = line.find_first_of(",;", i);
        if (sep == std::string::npos || sep > end)
            sep = end;
        size_t b = i, e = sep;
        while (b < e && is_space(line[b]))
            ++b;
        while (e > b && is_space(line[e - 1]))
            --e;
        int    t = 0;
        size_t number_end = 0;
        if (!read_number(std::string_view(line).substr(0, e), b, t, number_end) || number_end != e)
            return TemperatureLine::NotUnderstood;
        temps.push_back(t);
        i = sep + 1;
    }

    int max_tool = -1;
    int hottest  = 0;
    for (size_t f = 0; f < temps.size(); ++f)
        if (const int tool = mapped(filament_to_tool, static_cast<int>(f)); tool >= 0) {
            hottest  = std::max(hottest, temps[f]);
            max_tool = std::max(max_tool, tool);
        }
    // A map naming filaments the list has no temperature for: the file and the map disagree.
    for (size_t f = temps.size(); f < filament_to_tool.size(); ++f)
        if (filament_to_tool[f] != UNMAPPED)
            return TemperatureLine::NotUnderstood;
    if (max_tool < 0)
        return TemperatureLine::NotUnderstood;
    std::vector<int> by_tool(static_cast<size_t>(max_tool) + 1, -1);
    for (size_t f = 0; f < temps.size(); ++f)
        if (const int tool = mapped(filament_to_tool, static_cast<int>(f)); tool >= 0)
            by_tool[tool] = std::max(by_tool[tool], temps[f]);
    std::vector<int> result(by_tool.size());
    for (size_t t = 0; t < by_tool.size(); ++t)
        result[t] = by_tool[t] < 0 ? hottest : by_tool[t];
    if (result == temps)
        return TemperatureLine::Unchanged;

    std::string list;
    for (size_t t = 0; t < result.size(); ++t) {
        if (t != 0)
            list += ',';
        list += std::to_string(result[t]);
    }
    line.replace(value, end - value, list);
    return TemperatureLine::Rewritten;
}

bool is_identity(const std::vector<int> &filament_to_tool)
{
    for (size_t f = 0; f < filament_to_tool.size(); ++f)
        if (filament_to_tool[f] != UNMAPPED && filament_to_tool[f] != static_cast<int>(f))
            return false;
    return true;
}

Result remap_file(const std::string &source, const std::string &target, const std::vector<int> &filament_to_tool)
{
    Result result;
    boost::nowide::ifstream in(source, std::ios::binary);
    if (!in) {
        result.io_error = "cannot read " + source;
        return result;
    }
    boost::nowide::ofstream out(target, std::ios::binary | std::ios::trunc);
    if (!out) {
        result.io_error = "cannot write " + target;
        return result;
    }

    std::string line;
    std::string previous;
    size_t      number = 0;
    size_t      temperature_seen = 0;
    while (std::getline(in, line)) {
        ++number;
        const bool        had_newline = !in.eof();
        const std::string before = line;
        // Moonraker reads the first temperature list it finds: a second one, one that runs across a line break, or
        // one this code cannot put into tool order, would leave AFC reading filament order for renumbered tools, so
        // the file is refused instead.
        if (number > 1 && temperature_key_spans_lines(previous, before)) {
            // Reported at the line the key starts on.
            result.failed_line = number - 1;
            result.failure = LineResult::NotUnderstood;
            result.temperature_failure = true;
            result.failed_text = utf8_prefix(previous, 120);
            break;
        }
        previous = before;
        if (const TemperatureLine t = remap_temperature_line(line, filament_to_tool); t != TemperatureLine::None) {
            if (t == TemperatureLine::NotUnderstood || ++temperature_seen > 1) {
                result.failed_line = number;
                result.failure = LineResult::NotUnderstood;
                result.temperature_failure = true;
                result.failed_text = utf8_prefix(before, 120);
                break;
            }
            if (t == TemperatureLine::Rewritten)
                ++result.temperature_lines;
            out.write(line.data(), static_cast<std::streamsize>(line.size()));
            if (had_newline)
                out.put('\n');
            continue;
        }
        const LineResult  r = remap_line(line, filament_to_tool);
        if (r == LineResult::NotUnderstood || r == LineResult::NoTool) {
            result.failed_line = number;
            result.failure = r;
            result.failed_text = utf8_prefix(before, 120);
            break;
        }
        if (r == LineResult::Rewritten) {
            ++result.tool_lines;
            if (line != before)
                ++result.changed_lines;
        }
        out.write(line.data(), static_cast<std::streamsize>(line.size()));
        if (had_newline)
            out.put('\n');
    }
    const bool read_failed = in.bad();
    out.close();
    if (result.failed_line == 0 && !read_failed && !out.fail()) {
        result.ok = true;
        return result;
    }
    if (result.failed_line == 0)
        result.io_error = read_failed ? "reading " + source + " failed" : "writing " + target + " failed";
    boost::system::error_code ec;
    boost::filesystem::remove(boost::filesystem::path(target), ec);
    return result;
}

} // namespace GCodeToolRemap
} // namespace Slic3r
