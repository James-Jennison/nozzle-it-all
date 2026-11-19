#include "ImportLimits.hpp"

#include <algorithm>
#include <cstddef>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/algorithm/string/split.hpp>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/join.hpp>

#include <miniz.h>

#include "libslic3r/miniz_extension.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Semver.hpp"
#include "slic3r/GUI/I18N.hpp"

namespace Slic3r { namespace ImportLimits {

namespace {

// The metadata of a 3MF stands at the head of its model part, before the meshes. This much of it is read.
constexpr size_t HEAD_BYTES = 256 * 1024;

// `whole` tells whether the part was read to its end.
std::string read_head(mz_zip_archive& archive, const char* name, bool& whole)
{
    whole = false;
    const int index = mz_zip_reader_locate_file(&archive, name, nullptr, 0);
    if (index < 0)
        return {};
    mz_zip_reader_extract_iter_state* iter = mz_zip_reader_extract_iter_new(&archive, mz_uint(index), 0);
    if (iter == nullptr)
        return {};
    std::string head(HEAD_BYTES, '\0');
    const size_t got = mz_zip_reader_extract_iter_read(iter, head.data(), head.size());
    mz_zip_reader_extract_iter_free(iter);
    head.resize(got);
    mz_zip_archive_file_stat stat;
    whole = mz_zip_reader_file_stat(&archive, mz_uint(index), &stat) && stat.m_uncomp_size <= got;
    return head;
}

// The text of <metadata name="NAME">text</metadata>, empty when there is none.
std::string metadata(const std::string& head, const std::string& name)
{
    const std::string open = "<metadata name=\"" + name + "\"";
    const size_t at = head.find(open);
    if (at == std::string::npos)
        return {};
    const size_t from = head.find('>', at);
    if (from == std::string::npos || (from > 0 && head[from - 1] == '/'))
        return {};
    const size_t to = head.find('<', from);
    if (to == std::string::npos)
        return {};
    return head.substr(from + 1, to - from - 1);
}

} // namespace

Kind kind_of_3mf(const boost::filesystem::path& path)
{
    mz_zip_archive archive;
    mz_zip_zero_struct(&archive);
    if (!open_zip_reader(&archive, path.string()))
        return Kind::None;

    bool              whole         = false;
    const std::string head          = read_head(archive, "3D/3dmodel.model", whole);
    const bool        has_sub_rels  = mz_zip_reader_locate_file(&archive, "3D/_rels/3dmodel.model.rels", nullptr, 0) >= 0;
    const bool        has_settings  = mz_zip_reader_locate_file(&archive, "Metadata/project_settings.config", nullptr, 0) >= 0;
    close_zip_reader(&archive);
    if (head.empty())
        return Kind::None;

    const std::string application = metadata(head, "Application");
    const std::string orca_mark   = metadata(head, "OrcaSlicer");
    // Nothing about the writer in the part read, and the part goes on beyond it: the writer may be named
    // further in, so nothing is said about the file rather than something that may be untrue.
    if (!whole && application.empty() && orca_mark.empty() && head.find(ORCA_PUBLISHED_CONFIG_TAG) == std::string::npos)
        return Kind::None;

    // The loader takes a file for PrusaSlicer's when it has no part relationships and names PrusaSlicer as its writer.
    if (!has_sub_rels && application.find("PrusaSlicer") != std::string::npos)
        return Kind::ThreeMfPrusa;
    // OrcaSlicer, and this app with it, marks its files with its own version, and the loader takes a file for
    // OrcaSlicer's own when that mark reads as a version. Up to 2.3.2 it wrote no mark and named BambuStudio
    // (earlier still, itself) as the writer, which the loader handles as it does Bambu Studio's files; the two
    // cannot be told apart and share a kind.
    if (Semver::parse(orca_mark))
        return Kind::None;
    // A file published without its writer's name still carries settings this app reads.
    if (head.find(ORCA_PUBLISHED_CONFIG_TAG) != std::string::npos)
        return Kind::None;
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
