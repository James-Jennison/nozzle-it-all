#include <catch2/catch_all.hpp>

#include "test_utils.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PaintedPreview.hpp"
#include "libslic3r/TriangleSelector.hpp"

#include <string>
#include <vector>

using namespace Slic3r;

namespace {
// The red, green and blue of the opaque pixels, summed.
struct Sum { size_t opaque = 0, r = 0, g = 0, b = 0; };
Sum sum_of(const ThumbnailData &data)
{
    Sum s;
    for (size_t i = 0; i + 3 < data.pixels.size(); i += 4)
        if (data.pixels[i + 3] > 0) {
            ++s.opaque;
            s.r += data.pixels[i], s.g += data.pixels[i + 1], s.b += data.pixels[i + 2];
        }
    return s;
}
} // namespace

TEST_CASE("A painted model is drawn without a graphics context, in the sizes asked and the colors of its slots", "[PaintedPreview]")
{
    Model model;
    auto *object = model.add_object();
    object->name = "cube";
    ModelVolume *volume = object->add_volume(make_cube(20, 20, 20));
    object->add_instance();
    const std::vector<std::string> colors = {"#FF0000", "#0000FF"};
    const std::vector<const ModelObject *> objects = {object};

    const ThumbnailsParams params{{Vec2d(96, 96), Vec2d(48, 48), Vec2d(300, 200)}, true, true, true, true, 0};

    SECTION("an unpainted model is drawn in the color of its own filament")
    {
        const ThumbnailsList list = PaintedPreview::thumbnails(objects, colors, params);
        REQUIRE(list.size() == 3);
        CHECK(list[0].width == 96);
        CHECK(list[0].height == 96);
        CHECK(list[2].width == 300);
        CHECK(list[2].height == 200);
        for (const ThumbnailData &data : list) {
            CHECK(data.is_valid());
            const Sum s = sum_of(data);
            REQUIRE(s.opaque > 0);
            // Red: more red than green or blue.
            CHECK(s.r > 2 * s.g);
            CHECK(s.r > 2 * s.b);
        }
        // The corners are background, and transparent as asked.
        CHECK(list[0].pixels[3] == 0);
    }

    SECTION("a painted model is drawn in the color of the slot it is painted with")
    {
        TriangleSelector selector(volume->mesh());
        for (int facet = 0; facet < int(volume->mesh().its.indices.size()); ++facet)
            selector.set_facet(facet, EnforcerBlockerType::Extruder2);
        volume->mmu_segmentation_facets.set(selector);
        const ThumbnailsList list = PaintedPreview::thumbnails(objects, colors, params);
        REQUIRE(list.size() == 3);
        const Sum s = sum_of(list[0]);
        REQUIRE(s.opaque > 0);
        CHECK(s.b > 2 * s.r);
        CHECK(s.b > 2 * s.g);
    }

    SECTION("nothing to draw gives no pictures")
    {
        CHECK(PaintedPreview::thumbnails({}, colors, params).empty());
    }
}

TEST_CASE("The slots painted on the lowest layers of a model are read from its paint", "[PaintedPreview]")
{
    Model model;
    auto *object = model.add_object();
    object->name = "cube";
    ModelVolume *volume = object->add_volume(make_cube(20, 20, 20));
    object->add_instance();
    const std::vector<std::string> colors = {"#FF0000", "#0000FF", "#00FF00"};
    const std::vector<const ModelObject *> objects = {object};

    // Unpainted: the volume's own filament (slot 1) on every face.
    CHECK(PaintedPreview::slots_below(objects, colors, 5.) == std::vector<int>{1});

    // The faces on the lowest 5 mm painted with slot 2.
    TriangleSelector selector(volume->mesh());
    const indexed_triangle_set &its = volume->mesh().its;
    float lowest = its.vertices.front().z();
    for (const Vec3f &v : its.vertices) lowest = std::min(lowest, v.z());
    for (int facet = 0; facet < int(its.indices.size()); ++facet) {
        const auto &t = its.indices[facet];
        const float z = (its.vertices[t[0]].z() + its.vertices[t[1]].z() + its.vertices[t[2]].z()) / 3.f;
        if (z - lowest < 5.f)
            selector.set_facet(facet, EnforcerBlockerType::Extruder2);
    }
    volume->mmu_segmentation_facets.set(selector);
    CHECK(PaintedPreview::slots_below(objects, colors, 5.) == std::vector<int>{2});
    // Taller than the painted band, both colors are there.
    CHECK(PaintedPreview::slots_below(objects, colors, 15.).size() == 2);
    CHECK(PaintedPreview::slots_below({}, colors, 5.).empty());
}
