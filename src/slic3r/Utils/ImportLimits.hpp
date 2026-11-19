#pragma once

#include <set>
#include <string>
#include <vector>

#include <boost/filesystem/path.hpp>

// What a model file cannot carry, or what this app does not take from it, said before the file is loaded.
// Nothing here loads a model: a 3MF's model part is read through for the entries that name its writer.
namespace Slic3r { namespace ImportLimits {

enum class Kind {
    None,          // nothing to say: this app's own 3MF, or a kind of file not covered here
    Stl,
    Obj,
    Step,
    ThreeMfPrusa,  // written by PrusaSlicer
    ThreeMfBambu,  // written by Bambu Studio, or by an OrcaSlicer that did not yet mark its files
    ThreeMfOther   // a 3MF with no slicer's settings in it
};

// Who wrote a 3MF, by the rules the loader classes it by: PrusaSlicer's by the loader's own check, the rest
// from the writer's entries in its model part, which is read through to its end without loading a mesh.
// Kind::None for this app's and OrcaSlicer's own files and when the file cannot be read (the loader then says why).
Kind kind_of_3mf(const boost::filesystem::path& path);

// The kind of a file by its extension, a 3MF by who wrote it.
Kind kind_of(const boost::filesystem::path& path);

// A short stable name for a kind, used to remember "do not show again". Empty for Kind::None.
std::string key(Kind kind);

// The limits of a kind as untranslated sentences marked for translation, most important first.
// `step_precision_asked` adds, for STEP, that the next window asks how finely curves are divided.
std::vector<std::string> statements(Kind kind, bool step_precision_asked = false);

// The untranslated heading for a kind, e.g. "STL".
std::string heading(Kind kind);

// The distinct kinds among `paths` that have something to say and are not named in `hidden`
// (a comma-separated list of keys), in the order they first occur.
std::vector<Kind> kinds_to_show(const std::vector<boost::filesystem::path>& paths, const std::string& hidden);

// `hidden` with the keys of `kinds` added, without repeats.
std::string hide(const std::string& hidden, const std::vector<Kind>& kinds);

// Marks kept on files while they are being loaded, each owned by the hand-over that set it: it takes its own
// marks away when it ends, however it ends, and leaves another's alone. Loads can nest (a modal window lets a
// drop or a second instance's hand-over in while one is under way), so no mark is a flag for "the load", and
// the same file can carry a mark from two hand-overs at once.
class PathMarks
{
public:
    explicit PathMarks(std::multiset<std::string>& marks) : m_marks(marks) {}
    PathMarks(const PathMarks&) = delete;
    PathMarks& operator=(const PathMarks&) = delete;
    ~PathMarks()
    {
        for (const std::string& path : m_mine) {
            const auto it = m_marks.find(path);
            if (it != m_marks.end())
                m_marks.erase(it);
        }
    }
    void add(const std::string& path) { m_marks.insert(path); m_mine.push_back(path); }

private:
    std::multiset<std::string>& m_marks;
    std::vector<std::string>    m_mine;
};

}} // namespace Slic3r::ImportLimits
