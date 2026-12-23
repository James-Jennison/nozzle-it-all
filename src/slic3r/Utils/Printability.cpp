#include "Printability.hpp"

#include <array>
#include <map>
#include <unordered_map>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "libslic3r/AABBMesh.hpp"

namespace Slic3r { namespace Printability {

namespace {
// Edges used by one face (a hole in the surface) and by more than two (faces joined where they should not be), after
// vertices at the same place (within 0.1 micron) are taken as one.
void edge_counts(const indexed_triangle_set &its, size_t &open_edges, size_t &shared_edges)
{
    std::map<std::array<int64_t, 3>, size_t> ids;
    std::vector<size_t>                      id(its.vertices.size());
    for (size_t i = 0; i < its.vertices.size(); ++i) {
        const Vec3f &v = its.vertices[i];
        id[i] = ids.emplace(std::array<int64_t, 3>{int64_t(std::llround(v.x() * 1e4)), int64_t(std::llround(v.y() * 1e4)), int64_t(std::llround(v.z() * 1e4))},
                            ids.size()).first->second;
    }
    std::unordered_map<uint64_t, int> uses;
    uses.reserve(its.indices.size() * 2);
    for (const stl_triangle_vertex_indices &t : its.indices)
        for (int k = 0; k < 3; ++k) {
            const uint64_t a = id[size_t(t[k])], b = id[size_t(t[(k + 1) % 3])];
            if (a != b)
                ++uses[(std::min(a, b) << 32) | std::max(a, b)];
        }
    open_edges = shared_edges = 0;
    for (const auto &[edge, n] : uses) {
        open_edges += n == 1;
        shared_edges += n > 2;
    }
}
} // namespace

std::vector<Finding> check(const std::vector<Object> &objects, const Limits &limits)
{
    std::vector<Finding> out;
    std::vector<BoundingBoxf3> boxes;
    const double overhang_nz = -std::sin((90. - limits.overhang_deg) * M_PI / 180.); // below this, a face leans out too far
    const double flat_nz     = -0.985;                                               // within about 10 degrees of facing down
    const double thin        = 2. * limits.nozzle;
    for (size_t i = 0; i < objects.size(); ++i) {
        const indexed_triangle_set &its = objects[i].mesh;
        BoundingBoxf3               box;
        for (const Vec3f &v : its.vertices)
            box.merge(v.cast<double>());
        boxes.push_back(box);
        if (!box.defined)
            continue;
        size_t open_edges = 0, shared_edges = 0;
        edge_counts(its, open_edges, shared_edges);
        if (open_edges > 0 || shared_edges > 0)
            out.push_back({Kind::OpenEdges, i, double(open_edges), double(shared_edges)});
        const double z0 = 0.; // the bed: a part placed on it starts here; one held above it does not
        double overhang = 0., bridge = 0., contact = 0., near_bed = 0., thin_area = 0., thinnest = 1e9;
        std::unique_ptr<AABBMesh> tree;
        const size_t step = std::max<size_t>(1, its.indices.size() / 3000); // sample at most about 3000 faces for thickness
        for (size_t f = 0; f < its.indices.size(); ++f) {
            const Vec3d a = its.vertices[its.indices[f][0]].cast<double>(), b = its.vertices[its.indices[f][1]].cast<double>(),
                        c = its.vertices[its.indices[f][2]].cast<double>();
            Vec3d        n    = (b - a).cross(c - a);
            const double area = 0.5 * n.norm();
            if (area <= 0.)
                continue;
            n.normalize();
            const double zmin = std::min({a.z(), b.z(), c.z()}), zmax = std::max({a.z(), b.z(), c.z()});
            const bool   on_bed = zmax <= z0 + 0.05;
            if (zmax <= z0 + 1.5 && n.z() < -0.3)
                near_bed += area * -n.z(); // as seen from below: the part's footprint in its lowest 1.5 mm
            if (n.z() < flat_nz) {
                if (on_bed)
                    contact += area;
                else if (zmin > z0 + 0.05)
                    bridge += area;
            } else if (n.z() < overhang_nz && zmin > z0 + 0.05)
                overhang += area;
            if (f % step == 0) {
                if (!tree)
                    tree = std::make_unique<AABBMesh>(its);
                const Vec3d centre = (a + b + c) / 3.;
                const auto  hit    = tree->query_ray_hit(centre - n * 1e-4, -n);
                // A wall's thickness is where the ray leaves the solid: the face it meets must face the way the ray goes
                // (the far side of the wall). A face met at a crease, or one turned towards the ray, is not a wall.
                bool through = false;
                if (hit.is_hit() && hit.face() >= 0 && size_t(hit.face()) < its.indices.size() && size_t(hit.face()) != f && hit.distance() > 0.02) {
                    const auto &t  = its.indices[size_t(hit.face())];
                    Vec3d       hn = (its.vertices[t[1]] - its.vertices[t[0]]).cast<double>().cross((its.vertices[t[2]] - its.vertices[t[0]]).cast<double>());
                    through        = hn.norm() > 0. && hn.normalized().dot(-n) > 0.7;
                }
                if (through) {
                    thinnest = std::min(thinnest, hit.distance());
                    if (hit.distance() < thin)
                        thin_area += area * double(step);
                }
            }
        }
        if (overhang > 1.)
            out.push_back({Kind::Overhang, i, overhang, 0.});
        if (bridge > 1.)
            out.push_back({Kind::Bridge, i, bridge, 0.});
        if (thin_area > 1.)
            out.push_back({Kind::ThinWall, i, thin_area, thinnest});
        const double height = box.max.z() - box.min.z();
        // A part much taller than its contact with the bed is wide may tip or lift at the corners.
        if (height > 2. * std::sqrt(std::max(contact, 0.)) && height > 10.)
            out.push_back({Kind::Adhesion, i, contact, height});
        // A bottom that curves away from the bed (a dome, a rounded plinth) touches it on far less than its footprint.
        if (box.min.z() <= z0 + 0.05 && near_bed > 100. && contact < 0.8 * near_bed)
            out.push_back({Kind::UnevenBottom, i, contact, near_bed});
        if (limits.bed.defined && (box.min.x() < limits.bed.min.x() - 1e-3 || box.min.y() < limits.bed.min.y() - 1e-3 ||
                                   box.max.x() > limits.bed.max.x() + 1e-3 || box.max.y() > limits.bed.max.y() + 1e-3))
            out.push_back({Kind::OffBed, i, 0., 0.});
        if (limits.height > 0. && box.max.z() > limits.height + 1e-3)
            out.push_back({Kind::TooTall, i, box.max.z(), limits.height});
    }
    for (size_t i = 0; i < boxes.size(); ++i)
        for (size_t j = i + 1; j < boxes.size(); ++j) {
            if (!boxes[i].defined || !boxes[j].defined)
                continue;
            const double dx = std::max({0., boxes[j].min.x() - boxes[i].max.x(), boxes[i].min.x() - boxes[j].max.x()});
            const double dy = std::max({0., boxes[j].min.y() - boxes[i].max.y(), boxes[i].min.y() - boxes[j].max.y()});
            const double d  = std::sqrt(dx * dx + dy * dy);
            if (d < limits.gap)
                out.push_back({Kind::TooClose, i, d, double(j)});
        }
    return out;
}

std::vector<SupportNote> support_notes(const SupportFacts &facts)
{
    std::vector<SupportNote> out;
    if (facts.needs && !facts.on)
        out.push_back(SupportNote::Off);
    if (facts.on && facts.variable_layers && facts.style == "organic")
        out.push_back(SupportNote::OrganicWithVariableLayers);
    return out;
}

}} // namespace Slic3r::Printability
