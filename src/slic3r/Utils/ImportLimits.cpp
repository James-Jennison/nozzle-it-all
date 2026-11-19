#include "ImportLimits.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/algorithm/string/split.hpp>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/join.hpp>

#include <miniz.h>

#include "libslic3r/miniz_extension.hpp"
#include "libslic3r/Format/3mf.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Semver.hpp"
#include "slic3r/GUI/I18N.hpp"

namespace Slic3r { namespace ImportLimits {

namespace {

// What the model part of a 3MF says of its writer, read from the whole part in pieces. The loader reads these
// entries wherever they stand in the part, so the whole of it is looked through; only the entries are kept.
struct WriterMarks
{
    std::vector<std::string> applications; // every <metadata name="Application">
    std::vector<std::string> orca_marks;   // every <metadata name="OrcaSlicer">
    bool                     published = false; // settings published without a writer's name
    bool                     complete  = false; // the part was read to its end
};

// The <metadata> entries that end within `text`, their names and texts; the two that name a writer are kept in
// `marks`. `from` is where in the part `text` begins and `seen_to` how far entries have been taken already, so
// that an entry seen twice, in two overlapping pieces, counts once. Either kind of quote is read.
void collect(const std::string& text, size_t from, WriterMarks& marks, size_t& seen_to)
{
    static const std::string open = "<metadata";
    for (size_t at = text.find(open); at != std::string::npos; at = text.find(open, at + 1)) {
        if (from + at < seen_to)
            continue;
        const size_t gt = text.find('>', at);
        if (gt == std::string::npos)
            return; // cut off by the end of this piece: the next piece begins before it
        const std::string tag = text.substr(at, gt - at);
        std::string name;
        const size_t n = tag.find("name");
        if (n != std::string::npos) {
            const size_t q = tag.find_first_of("\"'", n);
            const size_t e = q == std::string::npos ? q : tag.find(tag[q], q + 1);
            if (e != std::string::npos)
                name = tag.substr(q + 1, e - q - 1);
        }
        if (text[gt - 1] == '/') { // an empty entry
            seen_to = from + at + 1;
            continue;
        }
        const size_t lt = text.find('<', gt);
        if (lt == std::string::npos)
            return; // its text is cut off: taken from the next piece
        seen_to = from + at + 1;
        if (name == "Application")
            marks.applications.push_back(text.substr(gt + 1, lt - gt - 1));
        else if (name == "OrcaSlicer")
            marks.orca_marks.push_back(text.substr(gt + 1, lt - gt - 1));
    }
}

WriterMarks read_writer_marks(mz_zip_archive& archive, const char* name)
{
    // A piece at a time, each begun with the end of the one before, so that an entry lying across two is whole in
    // one of them. An entry longer than the overlap is not a writer's name.
    constexpr size_t PIECE   = 1024 * 1024;
    constexpr size_t OVERLAP = 16 * 1024;
    // A part larger than this is not looked through; nothing is then said of the file.
    constexpr mz_uint64 LARGEST = mz_uint64(4) * 1024 * 1024 * 1024;

    WriterMarks marks;
    const int index = mz_zip_reader_locate_file(&archive, name, nullptr, 0);
    if (index < 0)
        return marks;
    mz_zip_archive_file_stat stat;
    if (!mz_zip_reader_file_stat(&archive, mz_uint(index), &stat) || stat.m_uncomp_size > LARGEST)
        return marks;
    mz_zip_reader_extract_iter_state* iter = mz_zip_reader_extract_iter_new(&archive, mz_uint(index), 0);
    if (iter == nullptr)
        return marks;

    std::string text;      // the end of the piece before, then this piece
    size_t      begun = 0; // where in the part `text` begins
    size_t      read  = 0;
    size_t      seen_to = 0;
    std::string piece(PIECE, '\0');
    for (;;) {
        const size_t got = mz_zip_reader_extract_iter_read(iter, piece.data(), piece.size());
        if (got == 0)
            break;
        text.append(piece, 0, got);
        read += got;
        collect(text, begun, marks, seen_to);
        if (text.find(ORCA_PUBLISHED_CONFIG_TAG) != std::string::npos)
            marks.published = true;
        if (text.size() > OVERLAP) {
            begun += text.size() - OVERLAP;
            text.erase(0, text.size() - OVERLAP);
        }
    }
    mz_zip_reader_extract_iter_free(iter);
    marks.complete = read == size_t(stat.m_uncomp_size);
    return marks;
}

} // namespace

Kind kind_of_3mf(const boost::filesystem::path& path)
{
    // PrusaSlicer's: decided by the loader's own check, the very one Model::read_from_archive asks first.
    if (PrusaFileParser().check_3mf_from_prusa(path.string()))
        return Kind::ThreeMfPrusa;

    mz_zip_archive archive;
    mz_zip_zero_struct(&archive);
    if (!open_zip_reader(&archive, path.string()))
        return Kind::None;
    const WriterMarks marks        = read_writer_marks(archive, "3D/3dmodel.model");
    const bool        has_settings = mz_zip_reader_locate_file(&archive, "Metadata/project_settings.config", nullptr, 0) >= 0;
    close_zip_reader(&archive);
    // Not read to its end (no model part, a damaged or an outsized one): nothing is said, and the loader reports
    // what is wrong with the file.
    if (!marks.complete)
        return Kind::None;

    // The rest as the 3MF importer decides it. OrcaSlicer, and this app with it, marks its files with its own
    // version, and a file is OrcaSlicer's own when such a mark reads as a version. Up to 2.3.2 it wrote no mark
    // and named BambuStudio (earlier still, itself) as the writer, which the loader handles as it does Bambu
    // Studio's files; the two cannot be told apart and share a kind.
    for (const std::string& mark : marks.orca_marks)
        if (Semver::parse(mark))
            return Kind::None;
    // A file published without its writer's name still carries settings this app reads.
    if (marks.published)
        return Kind::None;
    for (const std::string& application : marks.applications)
        if (boost::starts_with(application, "BambuStudio-") || boost::starts_with(application, "OrcaSlicer-"))
            return Kind::ThreeMfBambu;
    return has_settings ? Kind::None : Kind::ThreeMfOther;
}

Kind kind_of(const boost::filesystem::path& path)
{
    const std::string name = path.filename().string();
    if (boost::iends_with(name, ".stl"))
        return Kind::Stl;
    if (boost::iends_with(name, ".obj"))
        return Kind::Obj;
    if (boost::iends_with(name, ".stp") || boost::iends_with(name, ".step"))
        return Kind::Step;
    if (boost::iends_with(name, ".3mf"))
        return kind_of_3mf(path);
    return Kind::None;
}

std::string key(Kind kind)
{
    switch (kind) {
    case Kind::Stl:          return "stl";
    case Kind::Obj:          return "obj";
    case Kind::Step:         return "step";
    case Kind::ThreeMfPrusa: return "3mf_prusa";
    case Kind::ThreeMfBambu: return "3mf_bambu";
    case Kind::ThreeMfOther: return "3mf_other";
    case Kind::None:         break;
    }
    return {};
}

std::string heading(Kind kind)
{
    switch (kind) {
    case Kind::Stl:          return "STL";
    case Kind::Obj:          return "OBJ";
    case Kind::Step:         return "STEP";
    case Kind::ThreeMfPrusa: return L("3MF written by PrusaSlicer");
    case Kind::ThreeMfBambu: return L("3MF written by Bambu Studio, or by OrcaSlicer up to 2.3.2");
    case Kind::ThreeMfOther: return L("3MF without a slicer's settings");
    case Kind::None:         break;
    }
    return {};
}

std::vector<std::string> statements(Kind kind, bool step_precision_asked)
{
    const char* no_unit = L("It names no unit of length. Sizes are taken as millimetres; if an object comes out very small, you are asked whether it was saved in inches or metres.");
    switch (kind) {
    case Kind::Stl:
        return { L("An STL file holds a surface and nothing else: no colours, no separate parts and no settings."), no_unit };
    case Kind::Obj:
        return { L("An OBJ file holds shapes and no settings."),
                 L("It may hold colours, or a picture laid over the surface. If it does, you are asked after loading how to turn them into filament colours."),
                 no_unit };
    case Kind::Step: {
        std::vector<std::string> out = { L("A STEP file holds exact curved shapes. They are turned into flat triangles as they are brought in, so a curve becomes many small flat faces.") };
        if (step_precision_asked)
            out.emplace_back(L("The next window asks how finely the curves are divided."));
        out.emplace_back(L("Its parts and their names are kept. Colours in the file are not brought in, and it holds no settings."));
        return out;
    }
    case Kind::ThreeMfPrusa:
        return { L("The shapes are brought in. The print, filament and printer settings in the file are not."),
                 L("The settings chosen in this app are used instead.") };
    case Kind::ThreeMfBambu:
        return { L("The shapes are brought in. The file may also carry print settings."),
                 L("Those are read only if you open the file as a project, and then only where this app has the same setting. A setting this app does not know is left out, and no message says which.") };
    case Kind::ThreeMfOther:
        return { L("The shapes are brought in. The file has no print settings this app reads, so the settings chosen in this app are used.") };
    case Kind::None:
        break;
    }
    return {};
}

namespace {
std::vector<std::string> split_keys(const std::string& hidden)
{
    std::vector<std::string> keys;
    if (!hidden.empty())
        boost::split(keys, hidden, boost::is_any_of(","), boost::token_compress_on);
    keys.erase(std::remove(keys.begin(), keys.end(), std::string()), keys.end());
    return keys;
}
} // namespace

std::vector<Kind> kinds_to_show(const std::vector<boost::filesystem::path>& paths, const std::string& hidden)
{
    const std::vector<std::string> keys = split_keys(hidden);
    std::vector<Kind> out;
    for (const boost::filesystem::path& path : paths) {
        const Kind kind = kind_of(path);
        if (kind == Kind::None || std::find(out.begin(), out.end(), kind) != out.end())
            continue;
        if (std::find(keys.begin(), keys.end(), key(kind)) != keys.end())
            continue;
        out.push_back(kind);
    }
    return out;
}

std::string hide(const std::string& hidden, const std::vector<Kind>& kinds)
{
    std::vector<std::string> keys = split_keys(hidden);
    for (Kind kind : kinds) {
        const std::string k = key(kind);
        if (!k.empty() && std::find(keys.begin(), keys.end(), k) == keys.end())
            keys.push_back(k);
    }
    return boost::algorithm::join(keys, ",");
}

}} // namespace Slic3r::ImportLimits
