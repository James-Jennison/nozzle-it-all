#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

#include "libslic3r/Model.hpp"
#include "libslic3r/Orient.hpp"
#include "libslic3r/TriangleMesh.hpp"

using namespace Slic3r;

TEST_CASE("Orientation candidates list the current one first and a flat one for a slab on its edge", "[Orient]")
{
    // A slab 2 mm thick standing 30 mm tall: lying it on a broad face is what auto-orient prefers.
    const TriangleMesh slab = make_cube(2., 20., 30.);
    const auto         candidates = orientation::orient_candidates(slab, 4);
    REQUIRE(candidates.size() >= 2);
    REQUIRE(candidates.size() <= 4);
    CHECK(candidates.front().orientation.z() > 0.999);
    // Some candidate turns the thin X axis up: the slab lying flat.
    const bool flat = std::any_of(candidates.begin(), candidates.end(), [](const orientation::OrientCandidate &c) { return std::abs(c.orientation.x()) > 0.999; });
    CHECK(flat);
    // No two candidates within a few degrees of each other.
    for (size_t i = 0; i < candidates.size(); ++i)
        for (size_t j = i + 1; j < candidates.size(); ++j)
            CHECK(candidates[i].orientation.dot(candidates[j].orientation) < 0.9986);
    // The rotation for a candidate turns it to point up.
    for (const auto &c : candidates)
        CHECK((orientation::orient_rotation(c.orientation) * c.orientation).z() > 0.999);
    CHECK(orientation::orient_candidates(slab, 0).empty());
}

TEST_CASE("Auto-orient still chooses what the comparison ranks best: a slab on its edge is laid flat", "[Orient]")
{
    // process() now takes its choice from rank(); auto-orient's own result must stay the flat slab it always was, and
    // the comparison's best orientation after "as it lies" must be that same one.
    Model        model;
    ModelObject *object = model.add_object();
    object->add_volume(make_cube(2., 20., 30.));
    object->add_instance();
    const auto candidates = orientation::orient_candidates(object->mesh(), 4);
    REQUIRE(candidates.size() >= 2);
    CHECK(std::abs(candidates[1].orientation.x()) > 0.999);
    orientation::orient(object);
    CHECK(std::abs(object->instance_bounding_box(0).size().z() - 2.) < 1e-3);
    // One asked for: only the orientation it lies in now.
    const auto one = orientation::orient_candidates(make_cube(2., 20., 30.), 1);
    REQUIRE(one.size() == 1);
    CHECK(one.front().orientation.z() > 0.999);
}

TEST_CASE("A candidate turns an instance that is already turned the way its picture shows", "[Orient]")
{
    // The comparison weighs the mesh as the instance lies and turns the instance by the candidate's rotation in the
    // world's frame (ModelInstance::rotate puts it before the instance's own rotation). A slab turned a quarter about Z
    // has its thin side along world Y; the flat candidate must lay it down, not stand its 20 mm side up.
    Model          model;
    ModelObject   *object   = model.add_object();
    object->add_volume(make_cube(2., 20., 30.));
    ModelInstance *instance = object->add_instance();
    instance->set_rotation(Vec3d(0., 0., 0.5 * PI));
    // A second instance placed elsewhere must not change what is weighed.
    object->add_instance()->set_offset(Vec3d(100., 0., 0.));
    const TriangleMesh as_it_lies = orientation::mesh_as_it_lies(*object);
    const auto candidates = orientation::orient_candidates(as_it_lies, 4);
    REQUIRE(candidates.size() >= 2);
    const BoundingBoxf3 lies_box = as_it_lies.bounding_box();
    CAPTURE(lies_box.size().x(), lies_box.size().y(), lies_box.size().z());
    CHECK(std::abs(lies_box.size().y() - 2.) < 1e-3); // the quarter turn is in the mesh weighed, once
    for (const auto &c : candidates)
        UNSCOPED_INFO("candidate " << c.orientation.x() << " " << c.orientation.y() << " " << c.orientation.z() << " cost " << c.unprintability);
    CHECK(std::abs(candidates[1].orientation.y()) > 0.999);
    instance->rotate(orientation::orient_rotation(candidates[1].orientation));
    object->invalidate_bounding_box();
    const Vec3d turned = object->instance_bounding_box(0).size();
    CAPTURE(turned.x(), turned.y(), turned.z());
    CHECK(std::abs(turned.z() - 2.) < 1e-3);
}

TEST_CASE("Turning an object lays every instance as its first one is compared", "[Orient]")
{
    // Two instances of a slab on its edge, the second a quarter turn about Z from the first: the orientation weighed is
    // the first instance's, and turning the object must lay both flat (2 mm high), not just the first.
    Model        model;
    ModelObject *object = model.add_object();
    object->add_volume(make_cube(2., 20., 30.));
    object->add_instance();
    ModelInstance *second = object->add_instance();
    second->set_rotation(Vec3d(0., 0., 0.5 * PI));
    second->set_mirror(Vec3d(-1., 1., 1.)); // a mirrored instance: its rotation is still taken without the mirror
    second->set_offset(Vec3d(100., 0., 0.));
    const auto candidates = orientation::orient_candidates(orientation::mesh_as_it_lies(*object), 4);
    REQUIRE(candidates.size() >= 2);
    orientation::turn_instances(*object, orientation::orient_rotation(candidates[1].orientation));
    object->invalidate_bounding_box();
    CHECK(std::abs(object->instance_bounding_box(0).size().z() - 2.) < 1e-3);
    CHECK(std::abs(object->instance_bounding_box(1).size().z() - 2.) < 1e-3);
    CHECK((second->get_offset() - Vec3d(100., 0., 0.)).norm() < 1e-9); // its place kept
    // Not only as high: turned exactly as the first, and still mirrored.
    const Matrix3d first_rotation  = object->instances.front()->get_transformation().get_rotation_matrix().linear();
    const Matrix3d second_rotation = second->get_transformation().get_rotation_matrix().linear();
    CHECK((first_rotation - second_rotation).norm() < 1e-6);
    CHECK(second->is_left_handed());
}
