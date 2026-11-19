#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/CutUtils.hpp"
#include "libslic3r/Geometry.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

// Mesh vertices are floats, so measurements through a rotated cut frame carry rounding.
constexpr double EPS = 1e-4;

// The extent of a cut part along the cut normal, measured from the cut face.
struct PartExtent
{
    double solid_face   = std::numeric_limits<double>::quiet_NaN(); // the solid's face on the cut plane
    double hole_depth   = 0.; // how far the connector hole reaches into the solid
    double hole_overlap = 0.; // how far the hole pokes out of the cut face
    double peg_height   = 0.; // how far a solid connector sticks out of the cut face
    double hole_width   = 0.; // across the hole, along the cut frame's X
    double peg_width    = 0.; // across the solid connector, along the cut frame's X
};

// Measures a part in the cut plane's frame, where the cut face is at Z = 0
// and `upper` tells which side of it the solid lies on.
PartExtent measure_part(const ModelObject* part, const Transform3d& to_cut_frame, bool upper)
{
    const double sign = upper ? 1. : -1.;
    PartExtent   ext;
    for (const ModelVolume* vol : part->volumes) {
        const BoundingBoxf3 bb       = vol->mesh().transformed_bounding_box(to_cut_frame * vol->get_matrix());
        const double        near_end = sign * (upper ? bb.min.z() : bb.max.z()); // the end nearest the cut plane
        const double        far_end  = sign * (upper ? bb.max.z() : bb.min.z()); // the end farthest from it
        if (!vol->cut_info.is_connector) {
            ext.solid_face = near_end;
        } else if (vol->is_negative_volume()) {
            ext.hole_depth   = far_end;
            ext.hole_overlap = -near_end;
            ext.hole_width   = bb.size().x();
        } else {
            ext.peg_height = -near_end; // a peg sticks out of the face, away from the solid
            ext.peg_width  = bb.size().x();
        }
    }
    return ext;
}

// A 25 mm cube centred on the origin, so a plane through the origin cuts it in half.
ModelObject* add_centred_cube(Model& model)
{
    ModelObject* object = model.add_object();
    TriangleMesh cube = make_cube(25., 25., 25.);
    cube.translate(-12.5f, -12.5f, -12.5f);
    object->add_volume(std::move(cube));
    object->add_instance();
    return object;
}

struct CutResult
{
    PartExtent upper;
    PartExtent lower;
    double     dowel_length = 0.;
    double     dowel_width  = 0.;
};

// Cuts the cube with one connector placed the way the cut gizmo places it on the given plane:
// a plug sits on the upper side of the plane, a dowel is doubled and centred on it.
CutResult cut_cube_with_connector(const Transform3d& cut_matrix, CutConnectorType type, float depth, float depth_tolerance, float radius_tolerance = 0.f,
                                  const indexed_triangle_set& unit_shape = its_make_cylinder(1., 1.))
{
    Model        model;
    ModelObject* object = add_centred_cube(model);

    const Geometry::Transformation cut_trafo(cut_matrix);
    const Transform3d              rotation = cut_trafo.get_rotation_matrix();
    const Vec3d                    normal   = rotation * Vec3d::UnitZ();

    const bool  is_dowel = type == CutConnectorType::Dowel;
    const float height   = is_dowel ? 2.f * depth : depth;
    const Vec3d pos      = cut_trafo.get_offset() + (is_dowel ? Vec3d::Zero() : Vec3d(0.5 * static_cast<double>(height) * normal));

    ModelVolume* connector = object->add_volume(TriangleMesh(unit_shape), ModelVolumeType::NEGATIVE_VOLUME);
    connector->set_transformation(Geometry::translation_transform(pos) * rotation * Geometry::scale_transform(Vec3d(2., 2., static_cast<double>(height))));
    connector->cut_info = { type, radius_tolerance, depth_tolerance };

    const ModelObjectCutAttributes keep_both  = ModelObjectCutAttribute::KeepUpper | ModelObjectCutAttribute::KeepLower;
    const ModelObjectCutAttributes attributes = is_dowel ? keep_both | ModelObjectCutAttribute::CreateDowels : keep_both;

    Cut                    cut(object, 0, cut_matrix, attributes);
    const ModelObjectPtrs& parts = cut.perform_with_plane();
    REQUIRE(parts.size() == (is_dowel ? 3 : 2));

    const Transform3d to_cut_frame = cut_matrix.inverse();
    CutResult         result;
    result.upper = measure_part(parts[0], to_cut_frame, true);
    result.lower = measure_part(parts[1], to_cut_frame, false);
    if (is_dowel) {
        const ModelVolume* pin = parts[2]->volumes.front();
        const BoundingBoxf3 pin_bb = pin->mesh().transformed_bounding_box(pin->get_matrix());
        result.dowel_length    = pin_bb.size().z();
        result.dowel_width     = pin_bb.size().x();
    }
    return result;
}

// A plane through the cube's centre and a tilted, shifted one that still cuts it with room for the connector.
Transform3d generate_cut_matrix()
{
    return GENERATE(Transform3d(Transform3d::Identity()),
                    Transform3d(Geometry::translation_transform(Vec3d(1., 2., 3.)) * Geometry::rotation_transform(Vec3d(0.4, 0.3, 0.))));
}

} // namespace

TEST_CASE("A plug hole is depth plus tolerance deep and the peg is depth high", "[CutConnectors]")
{
    const Transform3d cut_matrix = generate_cut_matrix();
    const float       depth      = 3.f;
    const float       tolerance  = GENERATE(0.f, 0.1f, 1.f);
    const auto        type       = GENERATE(CutConnectorType::Plug, CutConnectorType::Snap);

    const CutResult result = cut_cube_with_connector(cut_matrix, type, depth, tolerance);

    CHECK_THAT(result.upper.solid_face, WithinAbs(0., EPS));
    CHECK_THAT(result.upper.hole_depth, WithinAbs(static_cast<double>(depth + tolerance), EPS));
    // The hole must break through the cut face, or the boolean leaves a skin over it.
    CHECK_THAT(result.upper.hole_overlap, WithinAbs(CONNECTOR_HOLE_OVERLAP, EPS));
    CHECK_THAT(result.lower.solid_face, WithinAbs(0., EPS));
    CHECK_THAT(result.lower.peg_height, WithinAbs(static_cast<double>(depth), EPS));
}

TEST_CASE("Dowel holes each get half the tolerance and together fit the pin", "[CutConnectors]")
{
    const Transform3d cut_matrix = generate_cut_matrix();
    const float       depth      = 3.f;
    const float       tolerance  = GENERATE(0.f, 0.1f, 1.f);

    const CutResult result = cut_cube_with_connector(cut_matrix, CutConnectorType::Dowel, depth, tolerance);

    const double expected_hole = static_cast<double>(depth) + 0.5 * static_cast<double>(tolerance);
    CHECK_THAT(result.upper.solid_face, WithinAbs(0., EPS));
    CHECK_THAT(result.upper.hole_depth, WithinAbs(expected_hole, EPS));
    CHECK_THAT(result.upper.hole_overlap, WithinAbs(CONNECTOR_HOLE_OVERLAP, EPS));
    CHECK_THAT(result.lower.solid_face, WithinAbs(0., EPS));
    CHECK_THAT(result.lower.hole_depth, WithinAbs(expected_hole, EPS));
    CHECK_THAT(result.lower.hole_overlap, WithinAbs(CONNECTOR_HOLE_OVERLAP, EPS));
    CHECK_THAT(result.dowel_length, WithinAbs(2. * static_cast<double>(depth), EPS));
}

TEST_CASE("A cut with no connectors leaves a solid on each side of the plane", "[CutConnectors]")
{
    Model        model;
    ModelObject* object = add_centred_cube(model);

    Cut                    cut(object, 0, Transform3d::Identity(), ModelObjectCutAttribute::KeepUpper | ModelObjectCutAttribute::KeepLower);
    const ModelObjectPtrs& parts = cut.perform_with_plane();
    REQUIRE(parts.size() == 2);

    const Transform3d identity = Transform3d::Identity();
    CHECK_THAT(measure_part(parts[0], identity, true).solid_face, WithinAbs(0., EPS));
    CHECK_THAT(measure_part(parts[1], identity, false).solid_face, WithinAbs(0., EPS));
}

// The cut tool's fit figures are worked out apart from the cut itself, so they are held against what the cut makes.
TEST_CASE("The fit figures of a plug match the plug and hole the cut makes", "[CutConnectors][Fit]")
{
    const Transform3d cut_matrix       = Transform3d::Identity();
    const float       depth            = 3.f;
    const float       depth_tolerance  = GENERATE(0.f, 0.1f, 0.4f);
    const float       radius_tolerance = GENERATE(0.f, 0.1f, 0.25f);
    const auto        type             = GENERATE(CutConnectorType::Plug, CutConnectorType::Snap);

    const CutResult result = cut_cube_with_connector(cut_matrix, type, depth, depth_tolerance, radius_tolerance);

    CutConnector connector;
    connector.attribs          = CutConnectorAttributes(type, CutConnectorStyle::Prism, CutConnectorShape::Circle);
    connector.radius           = 2.f;
    connector.height           = depth;
    connector.radius_tolerance = radius_tolerance;
    connector.height_tolerance = depth_tolerance;
    const ConnectorFit fit = connector_fit(connector, 0.15f);

    // A circle is made of flat sides, so a width read off its bounding box may fall a little short.
    constexpr double WIDTH_EPS = 2e-3;
    CHECK(fit.holes == 1);
    CHECK_THAT(fit.piece_length, WithinAbs(result.lower.peg_height, EPS));
    CHECK_THAT(fit.hole_depth, WithinAbs(result.upper.hole_depth, EPS));
    CHECK_THAT(fit.gap_end, WithinAbs(result.upper.hole_depth - result.lower.peg_height, EPS));
    CHECK_THAT(fit.piece_width, WithinAbs(result.lower.peg_width, WIDTH_EPS));
    CHECK_THAT(fit.hole_width, WithinAbs(result.upper.hole_width, WIDTH_EPS));
    CHECK_THAT(fit.gap_side, WithinAbs(0.5 * (result.upper.hole_width - result.lower.peg_width), WIDTH_EPS));
    if (type == CutConnectorType::Snap)
        CHECK_THAT(fit.bulge_width, WithinAbs(4. * 1.3 / 1.15, 1e-6)); // held against the mesh in the snap's own case below
    else
        CHECK(fit.bulge_width == 0.);
}

TEST_CASE("The fit figures of a dowel match the pin and the two holes the cut makes", "[CutConnectors][Fit]")
{
    const Transform3d cut_matrix       = Transform3d::Identity();
    const float       depth            = 3.f;
    const float       depth_tolerance  = GENERATE(0.f, 0.1f, 0.4f);
    const float       radius_tolerance = GENERATE(0.f, 0.1f);

    const CutResult result = cut_cube_with_connector(cut_matrix, CutConnectorType::Dowel, depth, depth_tolerance, radius_tolerance);

    CutConnector connector;
    connector.attribs          = CutConnectorAttributes(CutConnectorType::Dowel, CutConnectorStyle::Prism, CutConnectorShape::Circle);
    connector.radius           = 2.f;
    connector.height           = depth; // as edited: the tool doubles it at the cut
    connector.radius_tolerance = radius_tolerance;
    connector.height_tolerance = depth_tolerance;
    const ConnectorFit fit = connector_fit(connector);

    constexpr double WIDTH_EPS = 2e-3;
    CHECK(fit.holes == 2);
    CHECK_THAT(fit.piece_length, WithinAbs(result.dowel_length, EPS));
    CHECK_THAT(fit.hole_depth, WithinAbs(result.upper.hole_depth, EPS));
    CHECK_THAT(fit.hole_depth, WithinAbs(result.lower.hole_depth, EPS));
    CHECK_THAT(2. * fit.gap_end, WithinAbs(result.upper.hole_depth + result.lower.hole_depth - result.dowel_length, EPS));
    CHECK_THAT(fit.piece_width, WithinAbs(result.dowel_width, WIDTH_EPS));
    CHECK_THAT(fit.hole_width, WithinAbs(result.upper.hole_width, WIDTH_EPS));
}

TEST_CASE("A tapered plug is said to be tapered and a negative tolerance counts as none", "[CutConnectors][Fit]")
{
    CutConnector connector;
    connector.attribs          = CutConnectorAttributes(CutConnectorType::Plug, CutConnectorStyle::Frustum, CutConnectorShape::Circle);
    connector.radius           = 2.5f;
    connector.height           = 4.f;
    connector.radius_tolerance = -0.1f; // the tool's mark for "several values selected"
    connector.height_tolerance = -0.1f;
    const ConnectorFit fit = connector_fit(connector);
    CHECK(fit.tapered);
    CHECK_THAT(fit.gap_side, WithinAbs(0., 1e-9));
    CHECK_THAT(fit.gap_end, WithinAbs(0., 1e-9));
    CHECK_THAT(fit.hole_width, WithinAbs(5., 1e-6));
    CHECK_THAT(fit.hole_depth, WithinAbs(4., 1e-6));
}

namespace {
// The largest distance from the axis among a unit shape's corners at a height, i.e. half its width there.
double half_width_at(const indexed_triangle_set& its, double z)
{
    double r = 0.;
    for (const stl_vertex& v : its.vertices)
        if (std::abs(double(v.z()) - z) < 1e-4)
            r = std::max(r, std::hypot(double(v.x()), double(v.y())));
    return r;
}
} // namespace

// The tool makes a plug of four shapes (the corners of each on a circle of the set size) and of two styles. The
// figures do not name the shape, so they must hold for each: the hole is the plug's shape made larger.
TEST_CASE("The fit figures hold for every shape and style of plug the tool makes", "[CutConnectors][Fit]")
{
    const int   sides            = GENERATE(3, 4, 6, 360);
    const auto  style            = GENERATE(CutConnectorStyle::Prism, CutConnectorStyle::Frustum);
    const float depth            = 3.f;
    const float depth_tolerance  = 0.2f;
    const float radius_tolerance = GENERATE(0.f, 0.15f);

    // As GLGizmoCut3D::get_connector_mesh makes them.
    const indexed_triangle_set shape = style == CutConnectorStyle::Prism ? its_make_cylinder(1., 1., 2. * PI / sides) : its_make_frustum(1., 1., 2. * PI / sides);
    const CutResult result = cut_cube_with_connector(Transform3d::Identity(), CutConnectorType::Plug, depth, depth_tolerance, radius_tolerance, shape);

    CutConnector connector;
    connector.attribs          = CutConnectorAttributes(CutConnectorType::Plug, style, CutConnectorShape::Circle);
    connector.radius           = 2.f;
    connector.height           = depth;
    connector.radius_tolerance = radius_tolerance;
    connector.height_tolerance = depth_tolerance;
    const ConnectorFit fit = connector_fit(connector);

    CHECK_THAT(fit.piece_length, WithinAbs(result.lower.peg_height, EPS));
    CHECK_THAT(fit.hole_depth, WithinAbs(result.upper.hole_depth, EPS));
    CHECK_THAT(fit.gap_end, WithinAbs(result.upper.hole_depth - result.lower.peg_height, EPS));
    // Along one axis a polygon is narrower than across its corners, by the same factor for plug and hole.
    REQUIRE(result.lower.peg_width > 0.);
    CHECK_THAT(result.upper.hole_width / result.lower.peg_width, WithinAbs(fit.hole_width / fit.piece_width, 1e-4));
    // Across the corners: the size the tool is given, and the size plus the tolerance on each side.
    CHECK_THAT(fit.piece_width, WithinAbs(2. * 2. * half_width_at(shape, 0.), 1e-4));
    CHECK_THAT(fit.gap_side, WithinAbs(0.5 * (fit.hole_width - fit.piece_width), 1e-9));
    // The far end: a tapered plug is half as wide there, a prism as wide as at its base.
    CHECK(fit.tapered == (style == CutConnectorStyle::Frustum));
    CHECK_THAT(fit.tip_width, WithinAbs(2. * 2. * half_width_at(shape, 1.), 1e-4));
}

// The Fit panel draws a snap from three widths: at its base, at its bulge half way up and at its tip.
TEST_CASE("The fit figures of a snap match the outline of the snap the tool makes", "[CutConnectors][Fit]")
{
    const float bulge = GENERATE(0.05f, 0.15f, 0.5f);
    const float space = 0.3f;
    const indexed_triangle_set snap = its_make_snap(1., 1., space, bulge); // as GLGizmoCut3D::get_connector_mesh makes it

    CutConnector connector;
    connector.attribs = CutConnectorAttributes(CutConnectorType::Snap, CutConnectorStyle::Prism, CutConnectorShape::Circle);
    connector.radius  = 2.f;
    connector.height  = 5.f;
    const ConnectorFit fit = connector_fit(connector, bulge);

    CHECK_FALSE(fit.tapered);
    CHECK_THAT(fit.piece_width, WithinAbs(2. * 2. * half_width_at(snap, 0.), 1e-4));
    CHECK_THAT(fit.bulge_width, WithinAbs(2. * 2. * half_width_at(snap, 0.5), 1e-4));
    CHECK_THAT(fit.tip_width, WithinAbs(2. * 2. * half_width_at(snap, 1.), 1e-4));
    CHECK_THAT(fit.piece_length, WithinAbs(5., 1e-9));
}

TEST_CASE("A dowel is said as the tool makes it: a prism, doubled, with a hole in each part", "[CutConnectors][Fit]")
{
    CutConnector connector;
    connector.attribs          = CutConnectorAttributes(CutConnectorType::Dowel, CutConnectorStyle::Prism, CutConnectorShape::Hexagon);
    connector.radius           = 1.5f;
    connector.height           = 4.f;
    connector.radius_tolerance = 0.1f;
    connector.height_tolerance = 0.3f;
    const ConnectorFit fit = connector_fit(connector);
    CHECK(fit.holes == 2);
    CHECK_FALSE(fit.tapered);
    CHECK_THAT(fit.piece_length, WithinAbs(8., 1e-6));
    CHECK_THAT(fit.hole_depth, WithinAbs(4.15, 1e-6));
    CHECK_THAT(fit.gap_end, WithinAbs(0.15, 1e-6));
    CHECK_THAT(fit.tip_width, WithinAbs(fit.piece_width, 1e-9));
    CHECK_THAT(fit.hole_width, WithinAbs(3.2, 1e-6));
}

TEST_CASE("The fit figures of a dowel hold for every shape the tool makes", "[CutConnectors][Fit]")
{
    const int   sides            = GENERATE(3, 4, 6, 360);
    const float depth            = 3.f;
    const float depth_tolerance  = 0.2f;
    const float radius_tolerance = GENERATE(0.f, 0.15f);

    const indexed_triangle_set shape = its_make_cylinder(1., 1., 2. * PI / sides);
    const CutResult result = cut_cube_with_connector(Transform3d::Identity(), CutConnectorType::Dowel, depth, depth_tolerance, radius_tolerance, shape);

    CutConnector connector;
    connector.attribs          = CutConnectorAttributes(CutConnectorType::Dowel, CutConnectorStyle::Prism, CutConnectorShape::Circle);
    connector.radius           = 2.f;
    connector.height           = depth; // as edited: the tool doubles it at the cut
    connector.radius_tolerance = radius_tolerance;
    connector.height_tolerance = depth_tolerance;
    const ConnectorFit fit = connector_fit(connector);

    CHECK_THAT(fit.piece_length, WithinAbs(result.dowel_length, EPS));
    CHECK_THAT(fit.hole_depth, WithinAbs(result.upper.hole_depth, EPS));
    CHECK_THAT(fit.hole_depth, WithinAbs(result.lower.hole_depth, EPS));
    CHECK_THAT(2. * fit.gap_end, WithinAbs(result.upper.hole_depth + result.lower.hole_depth - result.dowel_length, EPS));
    REQUIRE(result.dowel_width > 0.);
    CHECK_THAT(result.upper.hole_width / result.dowel_width, WithinAbs(fit.hole_width / fit.piece_width, 1e-4));
    CHECK_THAT(result.lower.hole_width / result.dowel_width, WithinAbs(fit.hole_width / fit.piece_width, 1e-4));
    CHECK_THAT(fit.piece_width, WithinAbs(2. * 2. * half_width_at(shape, 0.), 1e-4));
}

// A snap taken through the cut itself: the piece left on the one part and the hole made in the other.
TEST_CASE("A cut with a snap makes the piece and the hole the fit figures give", "[CutConnectors][Fit]")
{
    const float bulge            = GENERATE(0.15f, 0.4f);
    const float depth            = 4.f;
    const float depth_tolerance  = 0.1f;
    const float radius_tolerance = GENERATE(0.f, 0.1f);

    const indexed_triangle_set snap = its_make_snap(1., 1., 0.3f, bulge);
    const CutResult result = cut_cube_with_connector(Transform3d::Identity(), CutConnectorType::Snap, depth, depth_tolerance, radius_tolerance, snap);

    CutConnector connector;
    connector.attribs          = CutConnectorAttributes(CutConnectorType::Snap, CutConnectorStyle::Prism, CutConnectorShape::Circle);
    connector.radius           = 2.f;
    connector.height           = depth;
    connector.radius_tolerance = radius_tolerance;
    connector.height_tolerance = depth_tolerance;
    const ConnectorFit fit = connector_fit(connector, bulge);

    // The piece is the snap as made, widest at its bulge; its hole is a plain round one.
    CHECK_THAT(fit.piece_length, WithinAbs(result.lower.peg_height, EPS));
    CHECK_THAT(fit.bulge_width, WithinAbs(result.lower.peg_width, 1e-3));
    CHECK_THAT(fit.hole_width, WithinAbs(result.upper.hole_width, 2e-3));
    CHECK_THAT(fit.hole_depth, WithinAbs(result.upper.hole_depth, EPS));
    CHECK_THAT(fit.gap_end, WithinAbs(result.upper.hole_depth - result.lower.peg_height, EPS));
}
