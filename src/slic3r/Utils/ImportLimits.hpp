#pragma once

#include <string>
#include <vector>

#include <boost/filesystem/path.hpp>

// What a model file cannot carry, or what this app does not take from it, said before the file is loaded.
// Nothing here loads a model: a 3MF is only opened far enough to read who wrote it.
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

// Who wrote a 3MF, read from the head of its model part the way the loader classifies it.
// Kind::None for this app's and OrcaSlicer's own files, when the file cannot be read (the loader then says why),
// and when the part of the file that was read names no writer while the file goes on beyond it.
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

}} // namespace Slic3r::ImportLimits
