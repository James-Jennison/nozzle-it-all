#include "PaintedPreview.hpp"

#include <algorithm>
#include <map>

#include "ColorDecomposeRecipe.hpp"
#include "Model.hpp"
#include "TriangleSelector.hpp"

namespace Slic3r {
namespace PaintedPreview {

namespace {
SemanticPaint::FaceColor face_color(const std::string &hex)
{
    ColorDecomposeRgb rgb;
    if (!color_decompose_hex_to_rgb(hex, rgb))
        return {176, 176, 176};
    return {rgb.r, rgb.g, rgb.b};
}
} // namespace

void collect(const std::vector<const ModelObject *> &objects, const std::vector<std::string> &slot_colors, indexed_triangle_set &all,
             std::vector<SemanticPaint::FaceColor> &colors, std::vector<int> *slots_out)
{
    const int slots = int(slot_colors.size());
    for (const ModelObject *object : objects) {
        if (object == nullptr || object->instances.empty())
            continue;
        const Transform3d instance_matrix = object->instances.front()->get_transformation().get_matrix();
        for (const ModelVolume *volume : object->volumes) {
            if (!volume->is_model_part())
                continue;
            const Transform3d matrix = instance_matrix * volume->get_matrix();
            TriangleSelector  selector(volume->mesh());
            if (!volume->mmu_segmentation_facets.empty())
                selector.deserialize(volume->mmu_segmentation_facets.get_data(), false, EnforcerBlockerType(std::max(slots, 1)));
            const int own = std::clamp(volume->extruder_id(), 1, std::max(slots, 1));
            for (int state = 0; state <= slots; ++state) {
                const indexed_triangle_set part = selector.get_facets_strict(EnforcerBlockerType(state));
                if (part.indices.empty())
                    continue;
                const std::string grey = "#B0B0B0";
                const std::string &hex = state == 0 ? (size_t(own - 1) < slot_colors.size() ? slot_colors[size_t(own - 1)] : grey) :
                                                       slot_colors[size_t(state - 1)];
                const SemanticPaint::FaceColor c = face_color(hex);
                const int base = int(all.vertices.size());
                for (const Vec3f &v : part.vertices)
                    all.vertices.push_back((matrix * v.cast<double>()).cast<float>());
                for (const stl_triangle_vertex_indices &t : part.indices) {
                    all.indices.emplace_back(t[0] + base, t[1] + base, t[2] + base);
                    colors.push_back(c);
                    if (slots_out != nullptr)
                        slots_out->push_back(state == 0 ? own : state);
                }
            }
        }
    }
}

std::vector<int> slots_below(const std::vector<const ModelObject *> &objects, const std::vector<std::string> &slot_colors, double below_mm)
{
    indexed_triangle_set                  its;
    std::vector<SemanticPaint::FaceColor> colors;
    std::vector<int>                      slots;
    collect(objects, slot_colors, its, colors, &slots);
    if (its.indices.empty() || slots.size() != its.indices.size())
        return {};
    float lowest = its.vertices.front().z();
    for (const Vec3f &v : its.vertices)
        lowest = std::min(lowest, v.z());
    std::map<int, double> area;
    double                total = 0.;
    for (size_t i = 0; i < its.indices.size(); ++i) {
        const Vec3f &a = its.vertices[its.indices[i][0]], &b = its.vertices[its.indices[i][1]], &c = its.vertices[its.indices[i][2]];
        if ((a.z() + b.z() + c.z()) / 3.f - lowest >= float(below_mm))
            continue;
        const double tri = 0.5 * (b - a).cross(c - a).norm();
        area[slots[i]] += tri;
        total += tri;
    }
    std::vector<int> out;
    for (const auto &[slot, a] : area)
        if (total > 0. && a >= 0.001 * total)
            out.push_back(slot);
    return out;
}

ThumbnailsList thumbnails(const std::vector<const ModelObject *> &objects, const std::vector<std::string> &slot_colors, const ThumbnailsParams &params)
{
    ThumbnailsList out;
    indexed_triangle_set                  its;
    std::vector<SemanticPaint::FaceColor> colors;
    collect(objects, slot_colors, its, colors);
    if (its.indices.empty())
        return out;
    SemanticPaint::View view;
    for (const SemanticPaint::View &v : SemanticPaint::draft_views())
        if (v.name == "isometric")
            view = v;
    if (view.name.empty())
        return out;
    for (const Vec2d &size : params.sizes) {
        const unsigned int w = unsigned(std::max(1., size.x())), h = unsigned(std::max(1., size.y()));
        const int          side = int(std::max(w, h));
        const SemanticPaint::Image image = SemanticPaint::render_draft(its, view, colors, side);
        if (image.width != side || image.height != side || image.rgb.size() != size_t(side) * side * 3)
            continue;
        ThumbnailData data;
        data.set(w, h);
        if (data.pixels.size() != size_t(w) * h * 4)
            continue;
        // The picture is square: it is centered in the size asked for. Its background is a flat light grey (235), made
        // transparent when the printer's display is to show the model alone. Rows are stored from the bottom.
        const int off_x = (int(w) - side) / 2, off_y = (int(h) - side) / 2;
        for (unsigned int y = 0; y < h; ++y)
            for (unsigned int x = 0; x < w; ++x) {
                unsigned char *dst = &data.pixels[(size_t(h - 1 - y) * w + x) * 4];
                const int      sx = int(x) - off_x, sy = int(y) - off_y;
                if (sx < 0 || sy < 0 || sx >= side || sy >= side) {
                    dst[0] = dst[1] = dst[2] = 235, dst[3] = params.transparent_background ? 0 : 255;
                    continue;
                }
                const unsigned char *src = &image.rgb[(size_t(sy) * side + sx) * 3];
                const bool           background = src[0] == 235 && src[1] == 235 && src[2] == 235;
                dst[0] = src[0], dst[1] = src[1], dst[2] = src[2];
                dst[3] = background && params.transparent_background ? 0 : 255;
            }
        out.push_back(std::move(data));
    }
    return out;
}

} // namespace PaintedPreview
} // namespace Slic3r
