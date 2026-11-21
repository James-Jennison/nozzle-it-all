#include "ImportedColours.hpp"

#include "Model.hpp"
#include "TriangleSelector.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <map>
#include <set>

namespace Slic3r {

std::string normalized_colour(const std::string &colour)
{
    if ((colour.size() != 7 && colour.size() != 9) || colour[0] != '#')
        return {};
    std::string out = "#";
    for (size_t i = 1; i < 7; ++i) {
        const unsigned char c = static_cast<unsigned char>(colour[i]);
        if (std::isxdigit(c) == 0)
            return {};
        out += static_cast<char>(std::toupper(c));
    }
    for (size_t i = 7; i < colour.size(); ++i)
        if (std::isxdigit(static_cast<unsigned char>(colour[i])) == 0)
            return {};
    return out;
}

int ImportedColours::index_of(const std::string &colour)
{
    const std::string normal = normalized_colour(colour);
    if (normal.empty())
        return -1;
    const auto it = std::find(colours.begin(), colours.end(), normal);
    if (it != colours.end())
        return int(it - colours.begin());
    colours.push_back(normal);
    return int(colours.size()) - 1;
}

std::vector<ImportedColours::Use> ImportedColours::uses() const
{
    std::vector<Use> out(colours.size());
    for (const Part &part : parts) {
        if (part.colour >= 0 && part.colour < int(out.size()))
            ++out[part.colour].parts;
        for (const int face : part.face_colours)
            if (face >= 0 && face < int(out.size()))
                ++out[face].faces;
    }
    return out;
}

namespace {
std::array<int, 3> rgb_of(const std::string &normal)
{
    std::array<int, 3> rgb{};
    for (int i = 0; i < 3; ++i)
        rgb[i] = std::stoi(normal.substr(1 + 2 * i, 2), nullptr, 16);
    return rgb;
}
} // namespace

int nearest_filament(const std::string &colour, const std::vector<std::string> &filament_colours)
{
    const std::string wanted = normalized_colour(colour);
    if (wanted.empty())
        return -1;
    const std::array<int, 3> a    = rgb_of(wanted);
    int                      best = -1;
    long                     best_distance = std::numeric_limits<long>::max();
    for (size_t i = 0; i < filament_colours.size(); ++i) {
        const std::string have = normalized_colour(filament_colours[i]);
        if (have.empty())
            continue;
        const std::array<int, 3> b = rgb_of(have);
        // The eye tells greens apart best and blues least; the weights are the usual ones for that.
        const long distance = 3L * (a[0] - b[0]) * (a[0] - b[0]) + 4L * (a[1] - b[1]) * (a[1] - b[1]) + 2L * (a[2] - b[2]) * (a[2] - b[2]);
        if (distance < best_distance) {
            best_distance = distance;
            best          = int(i);
        }
    }
    return best;
}

bool ImportedColours::fits(const Model &model) const
{
    if (parts_of_object.size() != model.objects.size())
        return false;
    for (size_t i = 0; i < parts_of_object.size(); ++i)
        if (parts_of_object[i] != int(model.objects[i]->volumes.size()))
            return false;
    return true;
}

void ImportedColours::objects_were_removed(const std::vector<const ModelObject *> &before, const Model &now)
{
    // Where each object of before is now; -1 for one that is gone. The pointers are only compared.
    std::vector<int> now_at(before.size(), -1);
    for (size_t i = 0; i < before.size(); ++i)
        for (size_t j = 0; j < now.objects.size(); ++j)
            if (now.objects[j] == before[i])
                now_at[i] = int(j);
    const auto moved = [&](int object_idx) { return object_idx >= 0 && object_idx < int(now_at.size()) ? now_at[object_idx] : -1; };
    std::vector<Part> kept;
    for (Part &part : parts)
        if (const int at = moved(part.object_idx); at >= 0) {
            part.object_idx = at;
            kept.push_back(std::move(part));
        }
    parts = std::move(kept);
    std::vector<std::pair<int, int>> numbers;
    for (const auto &[object_idx, filament] : filaments_by_order)
        if (const int at = moved(object_idx); at >= 0)
            numbers.emplace_back(at, filament);
    filaments_by_order = std::move(numbers);
    std::vector<int> shape(now.objects.size(), -1);
    for (size_t i = 0; i < before.size() && i < parts_of_object.size(); ++i)
        if (now_at[i] >= 0)
            shape[now_at[i]] = parts_of_object[i];
    parts_of_object = std::move(shape);
    // A colour only the removed objects had is not listed any more.
    std::vector<int> used(colours.size(), -1);
    const auto       keep = [&](int &colour) {
        if (colour < 0 || colour >= int(used.size()))
            return;
        if (used[colour] < 0)
            used[colour] = 0;
    };
    for (Part &part : parts) {
        keep(part.colour);
        for (int &colour : part.face_colours)
            keep(colour);
    }
    std::vector<std::string> listed;
    for (size_t i = 0; i < used.size(); ++i)
        if (used[i] == 0) {
            used[i] = int(listed.size());
            listed.push_back(colours[i]);
        }
    const auto renumber = [&](int &colour) {
        if (colour >= 0 && colour < int(used.size()))
            colour = used[colour];
    };
    for (Part &part : parts) {
        renumber(part.colour);
        for (int &colour : part.face_colours)
            renumber(colour);
    }
    colours = std::move(listed);
}

void ImportedColours::objects_become_one(const Model &as_read)
{
    // Model::convert_multipart_object() adds, object by object and part by part, one part for each instance.
    std::vector<int> first_part, copies;
    int              count = 0;
    for (const ModelObject *object : as_read.objects) {
        first_part.push_back(count);
        copies.push_back(std::max<int>(1, int(object->instances.size())));
        count += int(object->volumes.size()) * copies.back();
    }
    std::vector<Part> placed;
    for (const Part &part : parts)
        if (part.object_idx >= 0 && part.object_idx < int(first_part.size()) && part.volume_idx >= 0)
            for (int copy = 0; copy < copies[part.object_idx]; ++copy) {
                placed.push_back(part);
                placed.back().object_idx = 0;
                placed.back().volume_idx = first_part[part.object_idx] + part.volume_idx * copies[part.object_idx] + copy;
            }
    parts = std::move(placed);
    filaments_by_order.clear();
    parts_of_object.assign(1, count);
}

int take_back_filaments_by_order(Model &model, ImportedColours &colours)
{
    int changed = 0;
    for (const auto &[object_idx, filament] : colours.filaments_by_order)
        if (object_idx >= 0 && object_idx < int(model.objects.size())) {
            ModelObject &object = *model.objects[object_idx];
            if (filament > 1 && object.config.has("extruder") && object.config.extruder() == filament) {
                object.config.set("extruder", 1);
                ++changed;
            }
        }
    colours.filaments_by_order.clear();
    return changed;
}

int apply_imported_colours(Model &model, const ImportedColours &colours, const std::vector<int> &filament_of_colour, int filament_count)
{
    const int  highest  = std::min(filament_count, int(EnforcerBlockerType::ExtruderMax));
    const auto filament = [&](int colour) {
        return colour >= 0 && colour < int(filament_of_colour.size()) && filament_of_colour[colour] > 0 && filament_of_colour[colour] <= highest ?
                   filament_of_colour[colour] :
                   0;
    };
    int           changed = 0;
    std::set<int> objects_changed;
    for (const ImportedColours::Part &part : colours.parts) {
        if (part.object_idx < 0 || part.object_idx >= int(model.objects.size()))
            continue;
        ModelObject &object = *model.objects[part.object_idx];
        if (part.volume_idx < 0 || part.volume_idx >= int(object.volumes.size()))
            continue;
        ModelVolume &volume = *object.volumes[part.volume_idx];
        const int    whole  = filament(part.colour);
        if (part.face_colours.empty()) {
            if (whole == 0)
                continue;
            volume.config.set("extruder", whole);
            ++changed;
            objects_changed.insert(part.object_idx);
            continue;
        }
        if (part.face_colours.size() != volume.mesh().its.indices.size())
            continue;
        // The filament of each triangle: its own colour's, else the part's.
        std::vector<int>   of_face(part.face_colours.size(), whole);
        std::map<int, int> count;
        for (size_t i = 0; i < of_face.size(); ++i) {
            if (const int own = filament(part.face_colours[i]); own > 0)
                of_face[i] = own;
            if (of_face[i] > 0)
                ++count[of_face[i]];
        }
        if (count.empty())
            continue;
        // The part prints from the filament most of its triangles have (the lowest number among equals); the
        // others are paint on it.
        int base = 0;
        for (const auto &[number, faces] : count)
            if (base == 0 || faces > count[base])
                base = number;
        volume.config.set("extruder", base);
        TriangleSelector selector(volume.mesh());
        bool             painted = false;
        for (size_t i = 0; i < of_face.size(); ++i)
            if (of_face[i] > 0 && of_face[i] != base) {
                selector.set_facet(int(i), EnforcerBlockerType(of_face[i]));
                painted = true;
            }
        if (painted)
            volume.mmu_segmentation_facets.set(selector);
        ++changed;
        objects_changed.insert(part.object_idx);
    }
    // An object whose parts all print from one filament says so itself, as it does when set by hand. Only the
    // objects a part of which was changed here.
    for (const int object_idx : objects_changed) {
        ModelObject *object = model.objects[object_idx];
        int  common = 0;
        bool same   = true;
        for (const ModelVolume *volume : object->volumes) {
            if (!volume->is_model_part())
                continue;
            const int own = volume->config.has("extruder") ? volume->config.extruder() : 0;
            if (own == 0 || (common != 0 && own != common))
                same = false;
            common = own;
        }
        if (same && common > 0)
            object->config.set("extruder", common);
    }
    return changed;
}

} // namespace Slic3r
