#include "SemanticPaint.hpp"
#include "AABBTreeIndirect.hpp"
#include "QuadricEdgeCollapse.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <numeric>
#include <optional>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <utility>
#include <unordered_map>
#include <tuple>
#include <queue>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>
#include <openssl/evp.h>
#include <miniz.h>
#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#include <nlohmann/json.hpp>

namespace Slic3r { namespace SemanticPaint {

namespace {

struct FaceGeom
{
    Vec3d  normal{0., 0., 1.};
    double area{0.};
    Vec3d  centroid{0., 0., 0.};
};

std::vector<FaceGeom> face_geometry(const indexed_triangle_set &its)
{
    std::vector<FaceGeom> out(its.indices.size());
    for (size_t i = 0; i < its.indices.size(); ++i) {
        const Vec3d a = its.vertices[its.indices[i](0)].cast<double>();
        const Vec3d b = its.vertices[its.indices[i](1)].cast<double>();
        const Vec3d c = its.vertices[its.indices[i](2)].cast<double>();
        const Vec3d n = (b - a).cross(c - a);
        const double len = n.norm();
        out[i].area     = 0.5 * len;
        out[i].normal   = len > 1e-12 ? Vec3d(n / len) : Vec3d(0., 0., 1.);
        out[i].centroid = (a + b + c) / 3.;
    }
    return out;
}

// Region growing that crosses smooth and gently rounded surface whichever way it faces, and stops at an inward fold
// sharper than params.fold_deg or an outward one sharper than params.edge_deg. Returns a label per face; `count`
// receives the number of labels.
std::vector<int> grow_between_folds(const indexed_triangle_set &its, const std::vector<FaceGeom> &geom, const std::vector<Vec3i32> &neighbors,
                                    const SegmentParams &params, int &count)
{
    const size_t     nf       = its.indices.size();
    const double     cos_fold = std::cos(params.fold_deg * M_PI / 180.);
    const double     cos_edge = std::cos(params.edge_deg * M_PI / 180.);
    std::vector<int> label(nf, -1);
    count = 0;
    for (size_t seed = 0; seed < nf; ++seed) {
        if (label[seed] >= 0)
            continue;
        const int        id = count++;
        std::vector<int> stack{int(seed)};
        label[seed] = id;
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            for (int k = 0; k < 3; ++k) {
                const int g = neighbors[f](k);
                if (g < 0 || label[g] >= 0)
                    continue;
                const double dot = geom[f].normal.dot(geom[g].normal);
                if (dot < cos_fold) {
                    // Inward when the neighbour's middle lies on the side the face looks to.
                    const bool inward = (geom[g].centroid - geom[f].centroid).dot(geom[f].normal) > 0.;
                    if (inward || dot < cos_edge)
                        continue;
                }
                label[g] = id;
                stack.push_back(g);
            }
        }
    }
    return label;
}

} // namespace

Segmentation segment_mesh(const indexed_triangle_set &its, const SegmentParams &params)
{
    Segmentation result;
    const size_t nf = its.indices.size();
    result.face_segment.assign(nf, -1);
    if (nf == 0)
        return result;

    const std::vector<FaceGeom> geom      = face_geometry(its);
    const std::vector<Vec3i32>  neighbors = its_face_neighbors(its);

    // 1. Region growing over the face adjacency graph, stopping at folds; on a dense mesh, over a simplified copy.
    std::vector<int> label;
    int              next_label = 0;
    if (params.judge_faces > 0 && nf > params.judge_faces * 3 / 2) {
        indexed_triangle_set coarse = its;
        its_quadric_edge_collapse(coarse, uint32_t(params.judge_faces));
        std::vector<int> coarse_label = grow_between_folds(coarse, face_geometry(coarse), its_face_neighbors(coarse), params, next_label);
        // Each face takes the part of the coarse face nearest its middle: the surface nearest it, not the coarse face
        // whose own middle is nearest, which near a sharp edge can be a large face on the other side of it.
        const auto tree = AABBTreeIndirect::build_aabb_tree_over_indexed_triangle_set(coarse.vertices, coarse.indices);
        label.assign(nf, 0);
        tbb::parallel_for(tbb::blocked_range<size_t>(0, nf), [&](const tbb::blocked_range<size_t> &range) {
            for (size_t f = range.begin(); f < range.end(); ++f) {
                size_t      nearest = 0;
                Vec3f       hit;
                const Vec3f middle  = geom[f].centroid.cast<float>();
                AABBTreeIndirect::squared_distance_to_indexed_triangle_set(coarse.vertices, coarse.indices, tree, middle, nearest, hit);
                label[f] = nearest < coarse_label.size() ? coarse_label[nearest] : 0;
            }
        });
        // Faces carried to a part that does not hang together with the rest of it (a thin strap whose coarse copy
        // was a smear) are given parts of their own here, and the merging below puts them where they border most.
        std::vector<int> split(nf, -1);
        int              parts = 0;
        for (size_t seed = 0; seed < nf; ++seed) {
            if (split[seed] >= 0)
                continue;
            const int        id = parts++;
            std::vector<int> stack{int(seed)};
            split[seed] = id;
            while (!stack.empty()) {
                const int f = stack.back();
                stack.pop_back();
                for (int k = 0; k < 3; ++k) {
                    const int g = neighbors[f](k);
                    if (g >= 0 && split[g] < 0 && label[g] == label[f]) {
                        split[g] = id;
                        stack.push_back(g);
                    }
                }
            }
        }
        label      = std::move(split);
        next_label = parts;
    } else
        label = grow_between_folds(its, geom, neighbors, params, next_label);

    // 2. Areas and shared border lengths between segments.
    const size_t         nseg = size_t(next_label);
    std::vector<double>  area(nseg, 0.);
    for (size_t f = 0; f < nf; ++f)
        area[label[f]] += geom[f].area;
    const double total_area = std::accumulate(area.begin(), area.end(), 0.);

    std::vector<std::map<int, double>> border(nseg);
    for (size_t f = 0; f < nf; ++f)
        for (int k = 0; k < 3; ++k) {
            const int g = neighbors[f](k);
            if (g < 0 || label[g] == label[f] || size_t(g) < f)
                continue;
            const Vec3d a = its.vertices[its.indices[f](k)].cast<double>();
            const Vec3d b = its.vertices[its.indices[f]((k + 1) % 3)].cast<double>();
            const double len = (b - a).norm();
            border[label[f]][label[g]] += len;
            border[label[g]][label[f]] += len;
        }

    // 3. Merge the smallest segments into their longest-bordering neighbour.
    std::vector<int>             parent(nseg);
    std::iota(parent.begin(), parent.end(), 0);
    std::set<std::pair<double, int>> by_area;
    for (size_t s = 0; s < nseg; ++s)
        by_area.insert({area[s], int(s)});
    size_t alive = nseg;
    std::set<int> unmergeable;
    while (!by_area.empty()) {
        const auto smallest = std::find_if(by_area.begin(), by_area.end(), [&](const auto &e) { return !unmergeable.count(e.second); });
        if (smallest == by_area.end())
            break;
        const int    s    = smallest->second;
        const double frac = total_area > 0. ? area[s] / total_area : 0.;
        // A floating shell cannot be merged by border, so it does not count against the part budget here.
        if (frac >= params.min_area_fraction && alive - unmergeable.size() <= params.max_segments)
            break;
        int    best = -1;
        double best_len = 0.;
        for (const auto &[u, len] : border[s])
            if (len > best_len) {
                best_len = len;
                best     = u;
            }
        if (best < 0) {
            unmergeable.insert(s); // a floating shell: nothing to merge into
            continue;
        }
        by_area.erase({area[s], s});
        by_area.erase({area[best], best});
        area[best] += area[s];
        by_area.insert({area[best], best});
        for (const auto &[u, len] : border[s]) {
            if (u == best)
                continue;
            border[best][u] += len;
            border[u][best] += len;
            border[u].erase(s);
        }
        border[best].erase(s);
        border[s].clear();
        parent[s] = best;
        --alive;
    }
    auto root = [&](int s) {
        while (parent[s] != s)
            s = parent[s];
        return s;
    };

    // 3b. Small floating shells (a cactus's spines, beads) beyond the part budget take the part of the surface nearest
    // them; the largest keep parts of their own while the budget lasts, so a separate eyeball stays paintable.
    if (!unmergeable.empty()) {
        std::vector<int> floating(unmergeable.begin(), unmergeable.end());
        std::sort(floating.begin(), floating.end(), [&](int l, int r) { return area[l] > area[r]; });
        const size_t     joined = alive - floating.size();
        const size_t     budget = params.max_segments > joined ? params.max_segments - joined : 0;
        std::set<int>    attach;
        for (size_t i = budget; i < floating.size(); ++i)
            if (total_area <= 0. || area[floating[i]] / total_area < params.min_area_fraction)
                attach.insert(floating[i]);
        if (!attach.empty()) {
            indexed_triangle_set targets;
            targets.vertices = its.vertices;
            std::vector<size_t>        target_face;
            std::map<int, Vec3d>       middle;
            for (size_t f = 0; f < nf; ++f) {
                const int r = root(label[f]);
                if (attach.count(r))
                    middle[r] += geom[f].centroid * geom[f].area;
                else {
                    targets.indices.push_back(its.indices[f]);
                    target_face.push_back(f);
                }
            }
            if (!targets.indices.empty()) {
                const auto tree = AABBTreeIndirect::build_aabb_tree_over_indexed_triangle_set(targets.vertices, targets.indices);
                for (const int s : attach) {
                    const Vec3f at = (area[s] > 0. ? Vec3d(middle[s] / area[s]) : middle[s]).cast<float>();
                    size_t      nearest = 0;
                    Vec3f       hit;
                    AABBTreeIndirect::squared_distance_to_indexed_triangle_set(targets.vertices, targets.indices, tree, at, nearest, hit);
                    if (nearest < target_face.size())
                        parent[s] = root(label[target_face[nearest]]);
                }
            }
        }
    }

    // 4. Final ids ordered by area, largest first.
    std::map<int, double> root_area;
    for (size_t f = 0; f < nf; ++f)
        root_area[root(label[f])] += geom[f].area;
    std::vector<std::pair<double, int>> order;
    for (const auto &[r, a] : root_area)
        order.push_back({-a, r});
    std::sort(order.begin(), order.end());
    std::map<int, int> final_id;
    for (size_t i = 0; i < order.size(); ++i)
        final_id[order[i].second] = int(i);
    for (size_t f = 0; f < nf; ++f)
        result.face_segment[f] = final_id[root(label[f])];

    // 5. Statistics.
    result.bbox = BoundingBoxf3();
    for (const Vec3f &v : its.vertices)
        result.bbox.merge(v.cast<double>());
    const Vec3d bmin = result.bbox.min;
    Vec3d       size = result.bbox.size();
    for (int i = 0; i < 3; ++i)
        size(i) = std::max(size(i), 1e-9);

    result.segments.assign(order.size(), Segment());
    std::vector<Vec3d> centroid_sum(order.size(), Vec3d::Zero()), normal_sum(order.size(), Vec3d::Zero());
    for (size_t i = 0; i < order.size(); ++i) {
        result.segments[i].id       = int(i);
        result.segments[i].bbox_min = Vec3d::Constant(std::numeric_limits<double>::max());
        result.segments[i].bbox_max = Vec3d::Constant(std::numeric_limits<double>::lowest());
    }
    for (size_t f = 0; f < nf; ++f) {
        Segment &s = result.segments[result.face_segment[f]];
        ++s.faces;
        s.area += geom[f].area;
        centroid_sum[s.id] += geom[f].centroid * geom[f].area;
        normal_sum[s.id] += geom[f].normal * geom[f].area;
        for (int k = 0; k < 3; ++k) {
            const Vec3d p = ((its.vertices[its.indices[f](k)].cast<double>() - bmin).array() / size.array()).matrix();
            s.bbox_min    = s.bbox_min.cwiseMin(p);
            s.bbox_max    = s.bbox_max.cwiseMax(p);
        }
    }
    for (Segment &s : result.segments) {
        s.area_fraction = total_area > 0. ? s.area / total_area : 0.;
        if (s.area > 0.)
            s.centroid = ((centroid_sum[s.id] / s.area - bmin).array() / size.array()).matrix();
        s.normal = normal_sum[s.id].norm() > 1e-12 ? Vec3d(normal_sum[s.id].normalized()) : Vec3d(0., 0., 1.);
    }
    return result;
}

std::vector<View> default_views()
{
    return {
        {"front", Vec3d(0, 1, 0), Vec3d(0, 0, 1)},
        {"back", Vec3d(0, -1, 0), Vec3d(0, 0, 1)},
        {"left", Vec3d(1, 0, 0), Vec3d(0, 0, 1)},
        {"right", Vec3d(-1, 0, 0), Vec3d(0, 0, 1)},
        {"top", Vec3d(0, 0, -1), Vec3d(0, 1, 0)},
        {"isometric", Vec3d(1, 1, -1).normalized(), Vec3d(0, 0, 1)},
        {"underneath", Vec3d(0, 0, 1), Vec3d(0, 1, 0)},
    };
}

namespace {

// 3x5 digit font, one row per 3 bits, top row first.
const uint8_t k_font[10][5] = {{7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
                               {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7}};

void segment_color(int id, unsigned char out[3])
{
    const double h = std::fmod(id * 0.61803398875, 1.0), s = 0.65, v = 0.95;
    const double c = v * s, x = c * (1. - std::fabs(std::fmod(h * 6., 2.) - 1.)), m = v - c;
    double       r = 0, g = 0, b = 0;
    switch (int(h * 6.) % 6) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    out[0] = (unsigned char) std::lround((r + m) * 255.);
    out[1] = (unsigned char) std::lround((g + m) * 255.);
    out[2] = (unsigned char) std::lround((b + m) * 255.);
}

void put_pixel(Image &img, int x, int y, unsigned char r, unsigned char g, unsigned char b)
{
    if (x < 0 || y < 0 || x >= img.width || y >= img.height)
        return;
    unsigned char *p = &img.rgb[(size_t(y) * img.width + x) * 3];
    p[0] = r; p[1] = g; p[2] = b;
}

// The box a number's badge takes, centred on (cx, cy): the digits, a white margin and a black frame.
struct Badge
{
    int x0, y0, x1, y1; // inclusive
    bool overlaps(const Badge &o, int gap) const { return x0 - gap <= o.x1 && o.x0 - gap <= x1 && y0 - gap <= o.y1 && o.y0 - gap <= y1; }
};

Badge badge_box(int number, int cx, int cy, int scale)
{
    const int digits = int(std::to_string(number).size());
    const int w = digits * 4 * scale - scale, h = 5 * scale, pad = scale + 1;
    const int x0 = cx - w / 2 - pad, y0 = cy - h / 2 - pad;
    return {x0, y0, x0 + w + 2 * pad - 1, y0 + h + 2 * pad - 1};
}

// Black digits on a white box with a black frame: readable on any tint and at a reduced size.
void draw_number(Image &img, int number, int cx, int cy, int scale)
{
    const std::string digits = std::to_string(number);
    const Badge       box    = badge_box(number, cx, cy, scale);
    for (int y = box.y0; y <= box.y1; ++y)
        for (int x = box.x0; x <= box.x1; ++x) {
            const bool frame = x == box.x0 || x == box.x1 || y == box.y0 || y == box.y1;
            put_pixel(img, x, y, frame ? 0 : 255, frame ? 0 : 255, frame ? 0 : 255);
        }
    const int x0 = box.x0 + scale + 1, y0 = box.y0 + scale + 1;
    for (size_t d = 0; d < digits.size(); ++d)
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 3; ++col)
                if (k_font[digits[d] - '0'][row] & (4 >> col)) {
                    const int px = x0 + int(d) * 4 * scale + col * scale, py = y0 + row * scale;
                    for (int dy = 0; dy < scale; ++dy)
                        for (int dx = 0; dx < scale; ++dx)
                            put_pixel(img, px + dx, py + dy, 0, 0, 0);
                }
}

} // namespace

namespace {
// The part of a view that a close-up shows: a square around a point of the model, `half` to each side. Without one, a view shows the whole model.
struct Window
{
    Vec3d  center{Vec3d::Zero()};
    double half{1.};
};
// `plain_segment`: a segment drawn in a neutral colour and given no number (what lies around the numbered pieces of a close-up).
Image render(const indexed_triangle_set &its, const Segmentation &seg, const View &view, int size, const std::vector<FaceColor> *face_colors,
             std::vector<int> *labelled = nullptr, const Window *window = nullptr, int plain_segment = -1);
}

std::vector<View> draft_views()
{
    return default_views();
}

std::vector<FaceColor> draft_face_colors(const std::vector<int> &face_filament, const std::vector<FilamentInfo> &filaments)
{
    const FaceColor kept{200, 200, 200};
    std::vector<FaceColor> by_slot(1, kept);
    for (const FilamentInfo &f : filaments) {
        if (f.index < 1)
            continue;
        if (by_slot.size() <= size_t(f.index))
            by_slot.resize(size_t(f.index) + 1, kept);
        const std::string &hex = f.color_hex;
        if (hex.size() >= 7 && hex[0] == '#' && hex.find_first_not_of("0123456789abcdefABCDEF", 1) >= 7) {
            const unsigned long rgb = std::strtoul(hex.substr(1, 6).c_str(), nullptr, 16);
            by_slot[size_t(f.index)] = FaceColor{(unsigned char) (rgb >> 16), (unsigned char) (rgb >> 8), (unsigned char) rgb};
        }
    }
    std::vector<FaceColor> out(face_filament.size(), kept);
    for (size_t i = 0; i < face_filament.size(); ++i)
        if (face_filament[i] > 0 && size_t(face_filament[i]) < by_slot.size())
            out[i] = by_slot[size_t(face_filament[i])];
    return out;
}

namespace {
// A view of the mesh as the pictures show it: every vertex on the screen (x, y in pixels, z its depth), and for
// every pixel the nearest face and its depth. Shared by the pictures and by the search for the faces under a spot,
// so that a position in a picture means the same place for both.
struct Raster
{
    Vec3d              f, right, up;
    std::vector<Vec3d> screen;
    std::vector<float> zbuf;
    std::vector<int>   idbuf;
    double             scale{1.}, cx{0.}, cy{0.};
    int                size{0};

    // The point of the model that a pixel shows, from the pixel's place and the depth kept for it.
    Vec3d point(int px, int py) const
    {
        return right * ((px + 0.5 - size * 0.5) / scale + cx) + up * ((size * 0.5 - (py + 0.5)) / scale + cy) +
               f * double(zbuf[size_t(py) * size + px]);
    }
};

Raster rasterize(const indexed_triangle_set &its, const View &view, int size, const Window *window = nullptr)
{
    Raster out;
    out.f     = view.view_dir.normalized();
    out.right = out.f.cross(view.up).normalized();
    out.up    = out.right.cross(out.f);

    std::vector<Vec3d> &proj = out.screen;
    proj.resize(its.vertices.size());
    double minx = 1e300, maxx = -1e300, miny = 1e300, maxy = -1e300;
    for (size_t i = 0; i < its.vertices.size(); ++i) {
        const Vec3d p = its.vertices[i].cast<double>();
        proj[i]       = Vec3d(p.dot(out.right), p.dot(out.up), p.dot(out.f));
        minx = std::min(minx, proj[i].x()); maxx = std::max(maxx, proj[i].x());
        miny = std::min(miny, proj[i].y()); maxy = std::max(maxy, proj[i].y());
    }
    const double margin = size * 0.06;
    const double range  = std::max({maxx - minx, maxy - miny, 1e-9});
    double       scale  = (size - 2 * margin) / range;
    double       cx = 0.5 * (minx + maxx), cy = 0.5 * (miny + maxy);
    // A close-up shows a square around its point, and nothing that stands between the viewer and that point's surroundings.
    double nearest = -std::numeric_limits<double>::max();
    if (window != nullptr && window->half > 0.) {
        scale   = size / (2. * window->half);
        cx      = window->center.dot(out.right);
        cy      = window->center.dot(out.up);
        nearest = window->center.dot(out.f) - 2.5 * window->half;
    }
    out.scale = scale;
    out.cx    = cx;
    out.cy    = cy;
    out.size  = size;
    for (Vec3d &p : proj)
        p = Vec3d((p.x() - cx) * scale + size * 0.5, size * 0.5 - (p.y() - cy) * scale, p.z());

    out.zbuf.assign(size_t(size) * size, std::numeric_limits<float>::max());
    out.idbuf.assign(size_t(size) * size, -1);
    for (size_t t = 0; t < its.indices.size(); ++t) {
        const Vec3d &a = proj[its.indices[t](0)], &b = proj[its.indices[t](1)], &c = proj[its.indices[t](2)];
        const double ax = a.x(), ay = a.y(), bx = b.x(), by = b.y(), cxs = c.x(), cys = c.y();
        const double det = (bx - ax) * (cys - ay) - (cxs - ax) * (by - ay);
        if (std::fabs(det) < 1e-9 || std::max({a.z(), b.z(), c.z()}) < nearest)
            continue;
        const int x0 = std::max(0, int(std::floor(std::min({ax, bx, cxs})))), x1 = std::min(size - 1, int(std::ceil(std::max({ax, bx, cxs}))));
        const int y0 = std::max(0, int(std::floor(std::min({ay, by, cys})))), y1 = std::min(size - 1, int(std::ceil(std::max({ay, by, cys}))));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                const double w1 = ((px - ax) * (cys - ay) - (cxs - ax) * (py - ay)) / det;
                const double w2 = ((bx - ax) * (py - ay) - (px - ax) * (by - ay)) / det;
                const double w0 = 1. - w1 - w2;
                if (w0 < -1e-6 || w1 < -1e-6 || w2 < -1e-6)
                    continue;
                const float z = float(w0 * a.z() + w1 * b.z() + w2 * c.z());
                const size_t idx = size_t(y) * size + x;
                if (z < out.zbuf[idx]) {
                    out.zbuf[idx]  = z;
                    out.idbuf[idx] = int(t);
                }
            }
    }
    return out;
}
} // namespace

namespace {
// Where a mark lands on the surface, and how large it is there.
struct Hit
{
    bool   ok{false};
    Vec3d  point{Vec3d::Zero()};
    double radius{0.};
};

// One per spot of the suggestion, in its order; not ok for a mark that names no view, has no size or lies on no surface.
// Where marks land on the model. A mark with nothing to paint (no filament and no colour) lands nowhere unless
// `any_mark` (a face's circle, which only says where to look).
std::vector<Hit> mark_hits(const indexed_triangle_set &its, const std::vector<Spot> &marks, const std::vector<View> &views, int size, bool any_mark)
{
    std::vector<Hit>      hits(marks.size());
    std::map<int, Raster> rasters;
    for (size_t i = 0; i < marks.size(); ++i) {
        const Spot &spot = marks[i];
        if (spot.placed) {
            if ((any_mark || spot.filament > 0 || !spot.color.empty()) && spot.at_radius > 0.)
                hits[i] = {true, spot.at, spot.at_radius};
            continue;
        }
        if (spot.view < 0 || size_t(spot.view) >= views.size() || (!any_mark && spot.filament <= 0 && spot.color.empty()) || !(spot.r > 0.))
            continue;
        auto found = rasters.find(spot.view);
        if (found == rasters.end())
            found = rasters.emplace(spot.view, rasterize(its, views[size_t(spot.view)], size)).first;
        const Raster &raster = found->second;
        // The pixel under the mark's middle, or the nearest one inside the mark that shows the model.
        int    hit_x = -1, hit_y = -1;
        double best  = spot.r * spot.r;
        const int reach = int(std::ceil(spot.r));
        for (int dy = -reach; dy <= reach; ++dy)
            for (int dx = -reach; dx <= reach; ++dx) {
                const int px = int(std::floor(spot.x)) + dx, py = int(std::floor(spot.y)) + dy;
                if (px < 0 || py < 0 || px >= size || py >= size || raster.idbuf[size_t(py) * size + px] < 0)
                    continue;
                const double d = double(dx) * dx + double(dy) * dy;
                if (d <= best && (hit_x < 0 || d < best)) {
                    best  = d;
                    hit_x = px;
                    hit_y = py;
                }
            }
        if (hit_x < 0)
            continue;
        hits[i] = {true, raster.point(hit_x, hit_y), spot.r / raster.scale};
    }
    return hits;
}

std::vector<Hit> spot_hits(const indexed_triangle_set &its, const Suggestion &suggestion, const std::vector<View> &views, int size)
{
    return mark_hits(its, suggestion.spots, views, size, false);
}

// What the fill needs to know of a mesh: every face's middle, area and normal, and the face across each of its edges.
struct Topology
{
    std::vector<Vec3d>              middle, normal;
    std::vector<double>             area;
    std::vector<std::array<int, 3>> across; // -1 where there is no face or more than one
    double                          total{0.};

    size_t nearest_face(const Vec3d &point) const
    {
        size_t at   = 0;
        double best = std::numeric_limits<double>::max();
        for (size_t t = 0; t < middle.size(); ++t) {
            const double d = (middle[t] - point).squaredNorm();
            if (d < best) {
                best = d;
                at   = t;
            }
        }
        return at;
    }
};

Topology topology(const indexed_triangle_set &its)
{
    const size_t faces = its.indices.size();
    Topology     out;
    out.middle.resize(faces);
    out.normal.assign(faces, Vec3d::Zero());
    out.area.assign(faces, 0.);
    out.across.assign(faces, std::array<int, 3>{-1, -1, -1});
    // Every use of an edge by a face, sorted so that the uses of one edge lie together, lowest face first. Sorting a
    // flat list is several times faster on a mesh of millions of faces than a map of edges.
    struct EdgeUse
    {
        int u, v, face, edge;
    };
    std::vector<EdgeUse> uses;
    uses.reserve(faces * 3);
    for (size_t t = 0; t < faces; ++t) {
        const Vec3d a = its.vertices[its.indices[t](0)].cast<double>(), b = its.vertices[its.indices[t](1)].cast<double>(),
                    c = its.vertices[its.indices[t](2)].cast<double>();
        out.middle[t] = (a + b + c) / 3.;
        const Vec3d n = (b - a).cross(c - a);
        out.area[t]   = 0.5 * n.norm();
        out.normal[t] = out.area[t] > 0. ? Vec3d(n / (2. * out.area[t])) : Vec3d::Zero();
        out.total += out.area[t];
        for (int k = 0; k < 3; ++k) {
            const int u = its.indices[t](k), v = its.indices[t]((k + 1) % 3);
            uses.push_back({std::min(u, v), std::max(u, v), int(t), k});
        }
    }
    std::sort(uses.begin(), uses.end(), [](const EdgeUse &l, const EdgeUse &r) {
        return l.u != r.u ? l.u < r.u : l.v != r.v ? l.v < r.v : l.face != r.face ? l.face < r.face : l.edge < r.edge;
    });
    for (size_t i = 0; i < uses.size();) {
        size_t j = i + 1;
        while (j < uses.size() && uses[j].u == uses[i].u && uses[j].v == uses[i].v)
            ++j;
        // The first two faces on an edge are joined across it; a third and further are joined to neither.
        if (j - i >= 2) {
            out.across[size_t(uses[i].face)][size_t(uses[i].edge)]         = uses[i + 1].face;
            out.across[size_t(uses[i + 1].face)][size_t(uses[i + 1].edge)] = uses[i].face;
        }
        i = j;
    }
    return out;
}

const double k_bend_limit = std::cos(k_spot_fill_angle * M_PI / 180.) - 1e-9;

// The relief of the surface around a place, split along its grooves. A generated model's eyes, lids, lips and brows
// meet the face at shallow grooves, not at edges: from one triangle of a dense mesh to the next the surface bends by
// a fraction of a degree. How far each point stands out of a smoothed copy of the surface (along its normal) shows
// them: raised areas, and sunk lines between them. The areas are grown from the raised ones, highest first, so that
// they meet in the grooves even where a groove is broken; two areas whose meeting line is not sunk are one.
// `faces` are the faces to split, `margin` more faces around them that are smoothed with them so the smoothing does not
// shrink their edge. Returns an area number per face of `faces`.
std::vector<int> relief_areas(const indexed_triangle_set &its, const Topology &topo, const std::vector<int> &faces, const std::vector<int> &margin,
                              double model_size, double sunk)
{
    std::vector<int> area_of(faces.size(), 0);
    if (faces.empty())
        return area_of;
    // Vertices of the faces and the margin, numbered locally, with their neighbours along edges.
    std::unordered_map<int, int> local_face;
    for (size_t i = 0; i < faces.size(); ++i)
        local_face.emplace(faces[i], int(i));
    std::unordered_map<int, int> local_vertex;
    std::vector<int>             vertex;
    std::vector<std::pair<int, int>> edges;
    double                       edge_sum = 0.;
    size_t                       edge_count = 0;
    auto take = [&](int t) {
        int idx[3];
        for (int k = 0; k < 3; ++k) {
            const int v = its.indices[size_t(t)](k);
            auto      it = local_vertex.emplace(v, int(vertex.size()));
            if (it.second)
                vertex.push_back(v);
            idx[k] = it.first->second;
        }
        for (int k = 0; k < 3; ++k) {
            edges.emplace_back(idx[k], idx[(k + 1) % 3]);
            edges.emplace_back(idx[(k + 1) % 3], idx[k]);
            edge_sum += (its.vertices[size_t(vertex[size_t(idx[k])])] - its.vertices[size_t(vertex[size_t(idx[(k + 1) % 3])])]).cast<double>().norm();
            ++edge_count;
        }
    };
    for (const int t : faces)
        take(t);
    for (const int t : margin)
        take(t);
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    const size_t        nv = vertex.size();
    std::vector<size_t> first(nv + 1, 0);
    for (const auto &e : edges)
        ++first[size_t(e.first) + 1];
    for (size_t i = 0; i < nv; ++i)
        first[i + 1] += first[i];

    std::vector<Vec3d> pos(nv), normal(nv, Vec3d::Zero());
    for (size_t i = 0; i < nv; ++i)
        pos[i] = its.vertices[size_t(vertex[i])].cast<double>();
    auto add_normal = [&](int t) {
        for (int k = 0; k < 3; ++k)
            normal[size_t(local_vertex[its.indices[size_t(t)](k)])] += topo.normal[size_t(t)] * topo.area[size_t(t)];
    };
    for (const int t : faces)
        add_normal(t);
    for (const int t : margin)
        add_normal(t);
    for (Vec3d &n : normal)
        if (n.norm() > 0.)
            n.normalize();

    // Smoothed over a reach of about half a percent of the model's size, whatever the mesh's density: about twenty
    // steps where an edge is a thousandth of the model, as measured on generated figures.
    const double mean_edge = edge_count > 0 ? edge_sum / double(edge_count) : 0.;
    if (mean_edge <= 0. || model_size <= 0.)
        return area_of;
    const double ratio = 1.1e-3 * model_size / mean_edge;
    const int    steps = int(std::clamp(std::lround(20. * ratio * ratio), 2l, 400l));
    std::vector<Vec3d> smooth = pos, next(nv);
    for (int step = 0; step < steps; ++step) {
        for (size_t i = 0; i < nv; ++i) {
            Vec3d sum = Vec3d::Zero();
            for (size_t e = first[i]; e < first[i + 1]; ++e)
                sum += smooth[size_t(edges[e].second)];
            const size_t degree = first[i + 1] - first[i];
            next[i]             = degree > 0 ? Vec3d(0.5 * smooth[i] + 0.5 * sum / double(degree)) : smooth[i];
        }
        smooth.swap(next);
    }
    std::vector<double> height(faces.size(), 0.), magnitude(faces.size(), 0.);
    for (size_t i = 0; i < faces.size(); ++i) {
        double h = 0.;
        for (int k = 0; k < 3; ++k) {
            const size_t v = size_t(local_vertex[its.indices[size_t(faces[i])](k)]);
            h += (pos[v] - smooth[v]).dot(normal[v]);
        }
        height[i]    = h / 3.;
        magnitude[i] = std::fabs(height[i]);
    }
    std::nth_element(magnitude.begin(), magnitude.begin() + ptrdiff_t(magnitude.size() * 95 / 100), magnitude.end());
    const double scale = magnitude[magnitude.size() * 95 / 100];
    if (scale <= 1e-9 * model_size)
        return area_of; // flat: one area
    for (double &h : height)
        h /= scale;

    // Neighbours within `faces`.
    std::vector<std::array<int, 3>> neighbours(faces.size(), {-1, -1, -1});
    for (size_t i = 0; i < faces.size(); ++i)
        for (int k = 0; k < 3; ++k) {
            const int other = topo.across[size_t(faces[i])][size_t(k)];
            if (other >= 0) {
                auto it = local_face.find(other);
                if (it != local_face.end())
                    neighbours[i][size_t(k)] = it->second;
            }
        }
    // Raised areas are the seeds; the rest is reached from them, highest first.
    constexpr double raised = 0.3;
    std::vector<int> label(faces.size(), -1);
    int              count = 0;
    for (size_t s = 0; s < faces.size(); ++s) {
        if (height[s] <= raised || label[s] >= 0)
            continue;
        const int        id = count++;
        std::vector<int> stack{int(s)};
        label[s] = id;
        while (!stack.empty()) {
            const int t = stack.back();
            stack.pop_back();
            for (const int o : neighbours[size_t(t)])
                if (o >= 0 && label[size_t(o)] < 0 && height[size_t(o)] > raised) {
                    label[size_t(o)] = id;
                    stack.push_back(o);
                }
        }
    }
    using Item = std::tuple<double, int, int>; // -height, face, area
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
    auto reach_from = [&](int t) {
        for (const int o : neighbours[size_t(t)])
            if (o >= 0 && label[size_t(o)] < 0)
                queue.emplace(-height[size_t(o)], o, label[size_t(t)]);
    };
    for (size_t t = 0; t < faces.size(); ++t)
        if (label[t] >= 0)
            reach_from(int(t));
    for (size_t start = 0;; ) {
        while (!queue.empty()) {
            const auto [h, t, id] = queue.top();
            queue.pop();
            if (label[size_t(t)] >= 0)
                continue;
            label[size_t(t)] = id;
            reach_from(t);
        }
        // What no raised area reaches (a sunk patch on its own) is an area of its own.
        while (start < faces.size() && label[start] >= 0)
            ++start;
        if (start == faces.size())
            break;
        label[start] = count++;
        reach_from(int(start));
    }
    // Areas whose meeting line is not mostly sunk are joined, the shallowest line first. A line is judged by its
    // median and not its mean: a glasses rim that lies on the brow for a short way, and in a groove elsewhere, stays
    // apart from the brow (measured: by the mean it was joined to the forehead).
    std::map<std::pair<int, int>, std::vector<float>> line; // the lower side's height along each edge of the line
    for (size_t t = 0; t < faces.size(); ++t)
        for (const int o : neighbours[t])
            if (o > int(t) && label[size_t(o)] != label[t])
                line[{std::min(label[t], label[size_t(o)]), std::max(label[t], label[size_t(o)])}].push_back(
                    float(std::min(height[t], height[size_t(o)])));
    std::vector<int> parent(static_cast<size_t>(count));
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&parent](int a) {
        while (parent[size_t(a)] != a)
            a = parent[size_t(a)] = parent[size_t(parent[size_t(a)])];
        return a;
    };
    for (;;) {
        // Re-gathered after each join; there are few areas in a close-up's reach.
        std::map<std::pair<int, int>, std::vector<float>> joined;
        for (const auto &[key, values] : line) {
            const int a = root(key.first), b = root(key.second);
            if (a == b)
                continue;
            auto &j = joined[{std::min(a, b), std::max(a, b)}];
            j.insert(j.end(), values.begin(), values.end());
        }
        const std::pair<int, int> *best = nullptr;
        double                     best_median = -sunk;
        for (auto &[key, values] : joined) {
            std::nth_element(values.begin(), values.begin() + ptrdiff_t(values.size() / 2), values.end());
            const double median = values[values.size() / 2];
            if (median >= best_median) {
                best_median = median;
                best        = &key;
            }
        }
        if (best == nullptr)
            break;
        parent[size_t(best->second)] = best->first;
    }
    for (size_t t = 0; t < faces.size(); ++t)
        area_of[t] = root(label[t]);
    // A deep sunk line is a feature of its own (a smile drawn as a groove, the line between the lips): the areas
    // either side of it meet in it, and it would otherwise go half to each. It is found where it is deepest and
    // followed for as long as it is sunk by half as much, so that it comes out whole and not in crumbs.
    constexpr double deep_line = 1.0, line_follow = 0.5;
    int              next_id = count;
    std::vector<char> seen(faces.size(), 0);
    for (size_t s = 0; s < faces.size(); ++s) {
        if (height[s] >= -deep_line || seen[s])
            continue;
        const int        id = next_id++;
        std::vector<int> stack{int(s)};
        seen[s]    = 1;
        area_of[s] = id;
        while (!stack.empty()) {
            const int t = stack.back();
            stack.pop_back();
            for (const int o : neighbours[size_t(t)])
                if (o >= 0 && !seen[size_t(o)] && height[size_t(o)] < -line_follow) {
                    seen[size_t(o)]    = 1;
                    area_of[size_t(o)] = id;
                    stack.push_back(o);
                }
        }
    }
    return area_of;
}
} // namespace

std::vector<SpotPatch> apply_spots(const indexed_triangle_set &its, Segmentation &seg, Suggestion &suggestion, const std::vector<View> &views, int size,
                                   const std::vector<char> *skip, int *not_placed)
{
    std::vector<SpotPatch> patches;
    if (not_placed != nullptr)
        *not_placed = 0;
    if (seg.face_segment.size() != its.indices.size() || suggestion.spots.empty() || size <= 0)
        return patches;

    struct Place
    {
        std::string name;
        Vec3d              point{Vec3d::Zero()}; // the mean of where its marks landed
        double             radius{0.};           // the mean size of its marks
        int                filament{0};
        std::vector<Vec3d> hits;                 // where each mark landed
        std::string        color;                // with filament 0: the colour asked for
    };
    std::vector<Place>     places; // one per patch, in the order first marked
    const std::vector<Hit> hits = spot_hits(its, suggestion, views, size);
    for (size_t i = 0; i < hits.size(); ++i) {
        if (skip != nullptr && i < skip->size() && (*skip)[i])
            continue;
        if (!hits[i].ok) {
            // The mark lies on nothing: outside the picture, in a view that is not there, or beside the model.
            if (not_placed != nullptr)
                ++*not_placed;
            continue;
        }
        const Spot  &spot   = suggestion.spots[i];
        const Vec3d  point  = hits[i].point;
        const double radius = hits[i].radius;
        // The same feature seen in another view lands near by, a little round the corner: one place. It is known by
        // its filament and not by its name, which the model does not keep the same from view to view ("left eye pupil"
        // in one, "eye pupil" in the next). Two features of one kind (two eyes) lie several of their own sizes apart.
        Place *same = nullptr;
        for (Place &place : places)
            if (place.filament == spot.filament && place.color == spot.color && (place.point - point).norm() < 3. * std::max(place.radius, radius)) {
                same = &place;
                break;
            }
        if (same != nullptr) {
            const double n = double(same->hits.size());
            same->point    = (same->point * n + point) / (n + 1.);
            same->radius   = (same->radius * n + radius) / (n + 1.);
            same->hits.push_back(point);
        } else
            places.push_back({spot.name, point, radius, spot.filament, {point}, spot.color});
    }
    if (places.empty())
        return patches;

    const size_t                           faces = its.indices.size();
    const Topology                         topo  = topology(its);
    const std::vector<Vec3d>              &middle = topo.middle, &normal = topo.normal;
    const std::vector<double>             &area   = topo.area;
    const std::vector<std::array<int, 3>> &across = topo.across;
    const double                           total  = topo.total;
    // The faces reached from a seed without leaving a ball around it, and, with `bend` under 1, without crossing an
    // edge where the surface bends by more than that (as a cosine): the fill tool's rule.
    std::vector<char> seen(faces, 0);
    const auto reach = [&](size_t seed, const Vec3d &center, double radius, double bend) {
        std::vector<int> out{int(seed)}, queue{int(seed)};
        std::fill(seen.begin(), seen.end(), 0);
        seen[seed] = 1;
        while (!queue.empty()) {
            const int t = queue.back();
            queue.pop_back();
            for (const int other : across[size_t(t)])
                if (other >= 0 && !seen[size_t(other)] && (middle[size_t(other)] - center).norm() <= radius &&
                    (bend >= 1. || normal[size_t(t)].dot(normal[size_t(other)]) >= bend)) {
                    seen[size_t(other)] = 1;
                    queue.push_back(other);
                    out.push_back(other);
                }
        }
        return out;
    };
    const auto area_of = [&](const std::vector<int> &list, const Vec3d &center, double within) {
        double sum = 0.;
        for (const int t : list)
            if ((middle[size_t(t)] - center).norm() <= within)
                sum += area[size_t(t)];
        return sum;
    };
    const double bend_limit = k_bend_limit;
    int next_id = 0;
    for (const Segment &s : seg.segments)
        next_id = std::max(next_id, s.id + 1);
    suggestion.filament.resize(seg.segments.size(), 0);
    suggestion.name.resize(seg.segments.size());
    suggestion.unsure.resize(seg.segments.size(), 0);
    suggestion.color.resize(seg.segments.size());

    std::map<std::string, int> part_of; // the part made for a name
    for (const Place &place : places) {
        // The face the painting starts from: the one nearest to where the first mark landed.
        const size_t seed = topo.nearest_face(place.hits.front());
        // One mark: a ball of its size on the surface. Marks from several views: a ball around their mean that holds
        // them all. That mean lies inside the model (the marks are round the corner from each other), so the ball takes
        // the whole end of what they are on: a nose is the tip of the snout, not a disc on one side of it.
        Vec3d  center = middle[seed];
        double radius = place.radius;
        if (place.hits.size() > 1) {
            center        = place.point;
            double spread = 0.;
            for (const Vec3d &hit : place.hits)
                spread = std::max(spread, (hit - center).norm());
            radius = spread + 0.5 * place.radius;
        }
        radius = std::max(radius, (middle[seed] - center).norm() * 1.05);
        auto known = part_of.find(place.name);
        if (known == part_of.end()) {
            Segment s;
            s.id  = next_id++;
            known = part_of.emplace(place.name, int(seg.segments.size())).first;
            seg.segments.push_back(s);
            suggestion.filament.push_back(place.filament);
            suggestion.name.push_back(place.name);
            suggestion.unsure.push_back(0);
            suggestion.color.push_back(place.filament == 0 ? place.color : std::string());
        }
        SpotPatch patch;
        patch.segment   = known->second;
        patch.center    = center.cast<float>();
        patch.radius    = float(radius);
        patch.seed_face = int(seed);
        // Filled like the fill tool, in a ball somewhat larger than the mark. When the model's edges hold the fill
        // back there (it takes well under what the ball holds beyond the mark's own size), the feature has an outline
        // of its own and is what was filled. Otherwise it has none, and the feature is the ball of the mark's size.
        const double           wide   = 1.6 * radius;
        std::vector<int>       ball   = reach(seed, center, radius, 1.);
        const std::vector<int> around = reach(seed, center, wide, 1.);
        std::vector<int>       filled = reach(seed, center, wide, bend_limit);
        const double ball_area = area_of(ball, center, radius), filled_inside = area_of(filled, center, radius);
        const double ring = area_of(around, center, wide) - area_of(around, center, radius), filled_ring = area_of(filled, center, wide) - filled_inside;
        // The fill must also have been stopped by the model's edges all the way round. Where it was stopped only by how
        // far it may go (it would have gone on over smooth surface), its end there is a ragged line of whole faces,
        // not an outline: such a feature is painted as the ball, whose edge the round brush makes smooth.
        std::fill(seen.begin(), seen.end(), 0);
        for (const int t : filled)
            seen[size_t(t)] = 1;
        bool ran_out = false;
        for (size_t f = 0; f < filled.size() && !ran_out; ++f)
            for (const int other : across[size_t(filled[f])])
                if (other >= 0 && !seen[size_t(other)] && normal[size_t(filled[f])].dot(normal[size_t(other)]) >= bend_limit) {
                    ran_out = true;
                    break;
                }
        if (!ran_out && ring > 0. && filled_ring < 0.6 * ring && filled_inside >= 0.3 * ball_area) {
            for (const int t : around)
                if (!seen[size_t(t)])
                    patch.excluded.push_back(t);
            patch.radius   = float(wide);
            patch.faces    = std::move(filled);
            patch.by_faces = true;
        } else
            patch.faces = std::move(ball);
        for (const int t : patch.faces)
            seg.face_segment[size_t(t)] = patch.segment;
        patches.push_back(std::move(patch));
    }
    // What the list shows of a marked feature is its share of the surface.
    for (const auto &[name, at] : part_of) {
        Segment &s = seg.segments[size_t(at)];
        s.faces = 0;
        s.area  = 0.;
        for (size_t t = 0; t < faces; ++t)
            if (seg.face_segment[t] == at) {
                ++s.faces;
                s.area += area[t];
            }
        s.area_fraction = total > 0. ? s.area / total : 0.;
    }
    return patches;
}

std::vector<CloseUp> find_closeups(const indexed_triangle_set &its, const Suggestion &suggestion, const std::vector<View> &views, int size,
                                   const Segmentation *seg)
{
    const bool parts = seg != nullptr && seg->face_segment.size() == its.indices.size();
    std::vector<CloseUp> out;
    if (its.indices.empty() || (suggestion.spots.empty() && suggestion.faces.empty()) || size <= 0)
        return out;
    // The marks that land near each other are one place, whatever filament each was given: the white of an eye and its pupil are one eye.
    struct Group
    {
        std::vector<int>         spots;
        std::vector<std::string> names;
        Vec3d                    point{Vec3d::Zero()};
        double                   radius{0.};
        bool                     face{false};
        int                      marks{0};
    };
    std::vector<Group> groups;
    // A face marked as a whole is one close-up of its own, as wide as the face: seen at that size its features are
    // pieces the service can tell apart, where in the whole-model pictures a face may be a few dozen pixels wide and a
    // mark meant for the mouth lands on the chin. The same face marked in several views is one.
    const std::vector<Hit> face_hits = mark_hits(its, suggestion.faces, views, size, true);
    {
        // Seen from the side, a face's middle lands on a cheek, about its size from the front's, and the two sides'
        // cheeks are twice that apart: circles are one face when each is linked to another of it by a chain of
        // circles closer than one and a half of the larger one's size (measured on the girl, the manta and the old man).
        // A face is listed once in each view that shows it, so two circles of one view are two faces: a link that
        // would put them together is not made. Links are made nearest first.
        // mark_hits() gives one hit per face circle, in their order.
        std::vector<size_t>        of(face_hits.size());
        std::vector<std::set<int>> seen_in(face_hits.size()); // per group: the views its circles come from
        std::iota(of.begin(), of.end(), size_t(0));
        for (size_t i = 0; i < face_hits.size() && i < suggestion.faces.size(); ++i)
            seen_in[i].insert(suggestion.faces[i].view);
        auto root = [&](size_t i) {
            while (of[i] != i)
                i = of[i] = of[of[i]];
            return i;
        };
        std::vector<std::tuple<double, size_t, size_t>> links;
        for (size_t i = 0; i < face_hits.size(); ++i)
            for (size_t k = 0; k < i; ++k)
                if (face_hits[i].ok && face_hits[k].ok) {
                    const double away = (face_hits[i].point - face_hits[k].point).norm();
                    if (away < 1.5 * std::max(face_hits[i].radius, face_hits[k].radius))
                        links.emplace_back(away, k, i);
                }
        std::sort(links.begin(), links.end());
        for (const auto &[away, k, i] : links) {
            const size_t a = root(k), b = root(i);
            if (a != b && std::none_of(seen_in[b].begin(), seen_in[b].end(), [&](int v) { return seen_in[a].count(v) != 0; })) {
                of[b] = a;
                seen_in[a].insert(seen_in[b].begin(), seen_in[b].end());
            }
        }
        std::map<size_t, size_t> group_of;
        for (size_t i = 0; i < face_hits.size(); ++i) {
            if (!face_hits[i].ok)
                continue;
            const auto [it, added] = group_of.emplace(root(i), groups.size());
            if (added) {
                groups.emplace_back();
                groups.back().face  = true;
                groups.back().names = {"face"};
            }
            Group       &same = groups[it->second];
            const double n    = double(same.marks++);
            same.point        = (same.point * n + face_hits[i].point) / (n + 1.);
            same.radius       = std::max(same.radius, face_hits[i].radius);
        }
    }
    const std::vector<Hit> hits = spot_hits(its, suggestion, views, size);
    for (size_t i = 0; i < hits.size(); ++i) {
        if (!hits[i].ok)
            continue;
        // A mark on a marked face goes with the face's close-up: one inside what the close-up shows (its reach, below),
        // so that a mark it takes is one the second question can see and colour.
        Group *same = nullptr;
        for (Group &group : groups)
            if (group.face && (group.point - hits[i].point).norm() <= 1.1 * group.radius) {
                same = &group;
                break;
            }
        if (same != nullptr) {
            same->spots.push_back(int(i));
            continue;
        }
        for (Group &group : groups)
            if (!group.face && (group.point - hits[i].point).norm() < 3. * std::max(group.radius, hits[i].radius)) {
                same = &group;
                break;
            }
        if (same == nullptr) {
            groups.emplace_back();
            same = &groups.back();
        }
        const double n = double(same->spots.size());
        same->point    = (same->point * n + hits[i].point) / (n + 1.);
        same->radius   = std::max(same->radius, hits[i].radius);
        same->spots.push_back(int(i));
        if (std::find(same->names.begin(), same->names.end(), suggestion.spots[i].name) == same->names.end() && same->names.size() < 3)
            same->names.push_back(suggestion.spots[i].name);
    }
    if (groups.empty())
        return out;

    const Topology    topo  = topology(its);
    const size_t      faces = its.indices.size();
    std::vector<int>  piece(faces, -1);
    std::vector<char> inside(faces, 0);
    std::vector<int>  relief(faces, -1);
    BoundingBoxf3     box;
    for (const Vec3f &v : its.vertices)
        box.merge(v.cast<double>());
    const double model_size = box.size().norm();
    for (const Group &group : groups) {
        if (out.size() >= 6)
            break;
        // What hangs together with the place within three of its marks' size; for a face, the face.
        const double     reach = group.face ? 1.1 * group.radius : 3. * group.radius;
        const size_t     seed  = topo.nearest_face(group.point);
        std::vector<int> ball{int(seed)}, queue{int(seed)};
        inside[seed] = 1;
        while (!queue.empty()) {
            const int t = queue.back();
            queue.pop_back();
            for (const int other : topo.across[size_t(t)])
                if (other >= 0 && !inside[size_t(other)] && (topo.middle[size_t(other)] - group.point).norm() <= reach) {
                    inside[size_t(other)] = 1;
                    queue.push_back(other);
                    ball.push_back(other);
                }
        }
        // And the relief of the place, split along its grooves, smoothed together with a ring of faces around it.
        std::vector<int> margin;
        {
            std::vector<int> queue2(ball);
            std::unordered_map<int, char> taken;
            while (!queue2.empty()) {
                const int t = queue2.back();
                queue2.pop_back();
                for (const int other : topo.across[size_t(t)])
                    if (other >= 0 && !inside[size_t(other)] && taken.emplace(other, 1).second &&
                        (topo.middle[size_t(other)] - group.point).norm() <= 1.5 * reach) {
                        margin.push_back(other);
                        queue2.push_back(other);
                    }
            }
        }
        // A whole face holds more relief than one eye, which sets the scale: its grooves are taken a little shallower.
        const std::vector<int> areas_of = relief_areas(its, topo, ball, margin, model_size, group.face ? 0.25 : 0.35);
        for (size_t i = 0; i < ball.size(); ++i)
            relief[size_t(ball[i])] = areas_of[i];
        // Split as the fill tool would fill it: a piece is what can be reached without crossing an edge of the model,
        // nor a groove of its relief.
        std::vector<std::vector<int>> found;
        double                        ball_area = 0.;
        for (const int start : ball) {
            ball_area += topo.area[size_t(start)];
            if (piece[size_t(start)] >= 0)
                continue;
            const int at = int(found.size());
            found.emplace_back(1, start);
            piece[size_t(start)] = at;
            queue.assign(1, start);
            while (!queue.empty()) {
                const int t = queue.back();
                queue.pop_back();
                for (const int other : topo.across[size_t(t)])
                    if (other >= 0 && inside[size_t(other)] && piece[size_t(other)] < 0 && relief[size_t(other)] == relief[size_t(t)] &&
                        (!parts || seg->face_segment[size_t(other)] == seg->face_segment[size_t(t)]) &&
                        topo.normal[size_t(t)].dot(topo.normal[size_t(other)]) >= k_bend_limit) {
                        piece[size_t(other)] = at;
                        queue.push_back(other);
                        found[size_t(at)].push_back(other);
                    }
            }
        }
        // The pieces large enough to be shown and named, largest first, at most nine. A smaller one (the thin rim of
        // a raised disc) goes with the kept piece it shares the most edges with.
        std::vector<double> areas(found.size(), 0.);
        for (size_t k = 0; k < found.size(); ++k)
            for (const int t : found[k])
                areas[k] += topo.area[size_t(t)];
        std::vector<int> order;
        for (size_t k = 0; k < found.size(); ++k)
            if (areas[k] >= 0.002 * ball_area)
                order.push_back(int(k));
        // In a face, the pieces within its middle come first, largest first, and those at its edge (curls of hair round
        // it) only after them: the features are what the close-up is for.
        // How far out a piece is, is measured across the picture (along the surface, not into it): the face's middle
        // is the mean of where its marks from several views landed, which can lie inside the head.
        std::vector<char> edge(found.size(), 0);
        if (group.face) {
            Vec3d across = Vec3d::Zero();
            for (const int t : ball)
                across += topo.normal[size_t(t)] * topo.area[size_t(t)];
            across = across.norm() > 1e-12 ? Vec3d(across.normalized()) : Vec3d::UnitZ();
            for (size_t k = 0; k < found.size(); ++k) {
                Vec3d middle = Vec3d::Zero();
                for (const int t : found[k])
                    middle += topo.middle[size_t(t)] * topo.area[size_t(t)];
                if (areas[k] <= 0.)
                    continue;
                const Vec3d d = middle / areas[k] - group.point;
                edge[k]       = (d - d.dot(across) * across).norm() > 0.75 * reach;
            }
        }
        std::sort(order.begin(), order.end(), [&areas, &edge](int a, int b) {
            return edge[size_t(a)] != edge[size_t(b)] ? edge[size_t(a)] < edge[size_t(b)] :
                   areas[size_t(a)] != areas[size_t(b)] ? areas[size_t(a)] > areas[size_t(b)] : a < b;
        });
        const size_t most = group.face ? 16 : 9; // a face has more features than one eye
        if (order.size() > most)
            order.resize(most);
        std::vector<int> kept_as(found.size(), -1);
        for (size_t k = 0; k < order.size(); ++k)
            kept_as[size_t(order[k])] = int(k);
        for (int pass = 0; pass < 4; ++pass)
            for (size_t k = 0; k < found.size(); ++k) {
                if (kept_as[k] >= 0)
                    continue;
                std::map<int, int> shared;
                for (const int t : found[k])
                    for (const int other : topo.across[size_t(t)])
                        if (other >= 0 && inside[size_t(other)] && kept_as[size_t(piece[size_t(other)])] >= 0 &&
                            (!parts || seg->face_segment[size_t(other)] == seg->face_segment[size_t(t)]))
                            ++shared[kept_as[size_t(piece[size_t(other)])]];
                int best = -1, most = 0;
                for (const auto &[to, count] : shared)
                    if (count > most) {
                        most = count;
                        best = to;
                    }
                kept_as[k] = best;
            }
        if (order.size() >= 3) {
            CloseUp closeup;
            closeup.spots  = group.spots;
            closeup.face   = group.face;
            closeup.center = group.point;
            closeup.half   = 1.05 * reach;
            for (size_t n = 0; n < group.names.size(); ++n)
                closeup.name += (n ? ", " : "") + group.names[n];
            closeup.pieces.resize(order.size());
            for (size_t k = 0; k < found.size(); ++k)
                if (kept_as[k] >= 0)
                    closeup.pieces[size_t(kept_as[k])].insert(closeup.pieces[size_t(kept_as[k])].end(), found[k].begin(), found[k].end());
            // How much of what each mark covers lies in each piece.
            for (const int spot : group.spots) {
                std::vector<float> share(closeup.pieces.size(), 0.f);
                std::vector<char>  close_by(closeup.pieces.size(), 0);
                double             all = 0.;
                for (const int t : ball) {
                    const double away = (topo.middle[size_t(t)] - hits[size_t(spot)].point).norm();
                    const int    k    = piece[size_t(t)] >= 0 ? kept_as[size_t(piece[size_t(t)])] : -1;
                    if (k >= 0 && away <= 2. * hits[size_t(spot)].radius)
                        close_by[size_t(k)] = 1;
                    if (away <= hits[size_t(spot)].radius) {
                        all += topo.area[size_t(t)];
                        if (k >= 0)
                            share[size_t(k)] += float(topo.area[size_t(t)]);
                    }
                }
                closeup.nearby.push_back(std::move(close_by));
                // A mark smaller than the faces under it covers none of them by their middles: nothing is known of it.
                if (all > 0.)
                    for (float &s : share)
                        s = float(s / all);
                else
                    share.clear();
                closeup.cover.push_back(std::move(share));
            }
            // Looked at straight on: against the way the surface faces there, taken over all of it, so that pieces round
            // a corner from each other are all in view.
            Vec3d facing = Vec3d::Zero();
            for (const int t : ball)
                facing += topo.normal[size_t(t)] * topo.area[size_t(t)];
            if (facing.norm() < 1e-9)
                facing = topo.normal[seed];
            facing.normalize();
            closeup.view = View{"close-up", Vec3d(-facing), std::fabs(facing.z()) < 0.9 ? Vec3d(0, 0, 1) : Vec3d(0, 1, 0)};
            // When one piece is most of what was looked at, it is the surface around the feature: the close-up then
            // shows the other pieces, with some of it around them, and not mostly it.
            if (!group.face && areas[size_t(order.front())] > 0.5 * ball_area) {
                // It is that surface for the answer too when it goes on past what was looked at.
                for (const int t : closeup.pieces.front())
                    for (const int other : topo.across[size_t(t)])
                        if (other >= 0 && !inside[size_t(other)])
                            closeup.around = 0;
                Vec3d  middle = Vec3d::Zero();
                double weight = 0.;
                for (size_t k = 1; k < closeup.pieces.size(); ++k)
                    for (const int t : closeup.pieces[k]) {
                        middle += topo.middle[size_t(t)] * topo.area[size_t(t)];
                        weight += topo.area[size_t(t)];
                    }
                if (weight > 0.) {
                    middle /= weight;
                    double extent = 0.;
                    for (size_t k = 1; k < closeup.pieces.size(); ++k)
                        for (const int t : closeup.pieces[k])
                            extent = std::max(extent, (topo.middle[size_t(t)] - middle).norm());
                    closeup.center = middle;
                    closeup.half   = std::min(closeup.half, std::max(1.6 * extent, 0.35 * reach));
                }
            }
            out.push_back(std::move(closeup));
        }
        for (const int t : ball) {
            inside[size_t(t)] = 0;
            piece[size_t(t)]  = -1;
            relief[size_t(t)] = -1;
        }
    }
    return out;
}

std::pair<Image, Image> render_closeup(const indexed_triangle_set &its, const CloseUp &closeup, int size, std::vector<int> *labelled,
                                       std::vector<std::string> *looks)
{
    const Window window{closeup.center, closeup.half};
    // Segment 0 is everything that is no piece; piece n is segment n, so the number drawn is the piece's.
    Segmentation numbered;
    numbered.face_segment.assign(its.indices.size(), 0);
    numbered.segments.resize(closeup.pieces.size() + 1);
    for (size_t k = 0; k < closeup.pieces.size(); ++k)
        for (const int t : closeup.pieces[k])
            if (t >= 0 && size_t(t) < its.indices.size())
                numbered.face_segment[size_t(t)] = int(k) + 1;
    Segmentation bare;
    bare.face_segment.assign(its.indices.size(), 0);
    bare.segments.resize(1);
    const std::vector<FaceColor> plain(its.indices.size(), FaceColor{214, 204, 184});
    if (looks != nullptr && size > 0) {
        // From the same picture the service reads: the pixels each piece shows, their middle, and whether that middle
        // is on the piece (a ring round a lens is not).
        const Raster          raster = rasterize(its, closeup.view, size, &window);
        const size_t          count  = closeup.pieces.size();
        std::vector<double>   n(count, 0.), sx(count, 0.), sy(count, 0.);
        double                all = 0.;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const int t = raster.idbuf[size_t(y) * size + x];
                const int k = t >= 0 ? numbered.face_segment[size_t(t)] - 1 : -1;
                if (k < 0)
                    continue;
                n[size_t(k)] += 1.;
                sx[size_t(k)] += x;
                sy[size_t(k)] += y;
                all += 1.;
            }
        looks->assign(count, std::string());
        for (size_t k = 0; k < count; ++k) {
            if (n[k] <= 0.)
                continue;
            const int mx = int(sx[k] / n[k]), my = int(sy[k] / n[k]);
            bool on = false;
            for (int y = std::max(0, my - 2); y <= std::min(size - 1, my + 2) && !on; ++y)
                for (int x = std::max(0, mx - 2); x <= std::min(size - 1, mx + 2) && !on; ++x) {
                    const int t = raster.idbuf[size_t(y) * size + x];
                    on          = t >= 0 && numbered.face_segment[size_t(t)] == int(k) + 1;
                }
            const char *row = my < size / 3 ? "upper" : (my < 2 * size / 3 ? "middle" : "lower");
            const char *col = mx < size / 3 ? "left" : (mx < 2 * size / 3 ? "middle" : "right");
            char        share[32];
            std::snprintf(share, sizeof(share), "%.0f%%", 100. * n[k] / std::max(all, 1.));
            (*looks)[k] = std::string(row) + " " + col + ", " + share + (on ? "" : ", a ring or arc (its middle is not on it)");
        }
    }
    return {render(its, bare, closeup.view, size, &plain, nullptr, &window), render(its, numbered, closeup.view, size, nullptr, labelled, &window, 0)};
}

namespace {
// "#RRGGBB" as red, green and blue, 0-255; nothing for any other text (nothing from the answer is trusted to be one).
std::optional<std::array<int, 3>> strict_rgb(const std::string &hex)
{
    if (hex.size() != 7 || hex[0] != '#' || !std::all_of(hex.begin() + 1, hex.end(), [](unsigned char c) { return std::isxdigit(c) != 0; }))
        return std::nullopt;
    auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10; };
    return std::array<int, 3>{digit(hex[1]) * 16 + digit(hex[2]), digit(hex[3]) * 16 + digit(hex[4]), digit(hex[5]) * 16 + digit(hex[6])};
}

// The colour a piece or a mark was given: its filament's, or the one asked for; nothing when it is not known.
std::optional<std::array<int, 3>> given_rgb(int filament, const std::string &hex, const std::vector<FilamentInfo> *filaments)
{
    if (filament <= 0)
        return strict_rgb(hex);
    if (filaments != nullptr)
        for (const FilamentInfo &f : *filaments)
            if (f.index == filament)
                return strict_rgb(f.color_hex);
    return std::nullopt;
}

// Whether a close-up piece was given the colour of a mark: the same filament, or colours (a filament's own, or one
// asked for) less than a quarter of the way across the colour cube apart.
bool same_colour(const PieceChoice &piece, const Spot &spot, const std::vector<FilamentInfo> *filaments)
{
    if (piece.filament > 0 && piece.filament == spot.filament)
        return true;
    const auto a = given_rgb(piece.filament, piece.color, filaments), b = given_rgb(spot.filament, spot.color, filaments);
    if (!a || !b)
        return false;
    int d2 = 0;
    for (int c = 0; c < 3; ++c)
        d2 += ((*a)[c] - (*b)[c]) * ((*a)[c] - (*b)[c]);
    return d2 <= 64 * 64;
}
} // namespace

std::vector<char> spots_replaced(size_t spot_count, const std::vector<CloseUp> &closeups, const CloseUpAnswer &answer,
                                 const std::vector<Spot> *spots, const std::vector<FilamentInfo> *filaments)
{
    std::vector<char> out(spot_count, 0);
    for (size_t c = 0; c < closeups.size() && c < answer.pieces.size(); ++c) {
        const CloseUp &closeup = closeups[c];
        // Marks the answer dropped by name give way, whether or not it coloured any piece.
        if (spots != nullptr && c < answer.dropped.size() && !answer.dropped[c].empty())
            for (const int spot : closeup.spots)
                if (spot >= 0 && size_t(spot) < spot_count && size_t(spot) < spots->size() && answer.dropped[c].count((*spots)[size_t(spot)].name))
                    out[size_t(spot)] = 1;
        if (!std::any_of(answer.pieces[c].begin(), answer.pieces[c].end(), [](const PieceChoice &p) { return p.given(); }))
            continue;
        for (size_t i = 0; i < closeup.spots.size(); ++i) {
            const int spot = closeup.spots[i];
            if (spot < 0 || size_t(spot) >= spot_count || out[size_t(spot)])
                continue;
            if (i >= closeup.cover.size() || closeup.cover[i].empty()) {
                out[size_t(spot)] = 1;
                continue;
            }
            float painted = 0.f;
            for (size_t k = 0; k < closeup.cover[i].size() && k < answer.pieces[c].size(); ++k)
                if (answer.pieces[c][k].given())
                    painted += closeup.cover[i][k];
            if (painted >= 0.3f)
                out[size_t(spot)] = 1;
            // A face's marks were placed on a face seen small and may sit beside the feature: one also gives way where
            // the close-up painted a piece near it in its colour, the feature drawn where it really is. A mark no piece
            // took up (a cheek's blush on the skin, a nose beside eyes of a near colour) stays.
            else if (closeup.face && spots != nullptr && size_t(spot) < spots->size() && i < closeup.nearby.size())
                for (size_t k = 0; k < answer.pieces[c].size() && k < closeup.nearby[i].size(); ++k)
                    if (closeup.nearby[i][k] && answer.pieces[c][k].given() && same_colour(answer.pieces[c][k], (*spots)[size_t(spot)], filaments))
                        out[size_t(spot)] = 1;
        }
    }
    return out;
}

std::vector<SpotPatch> apply_closeup_answer(const indexed_triangle_set &its, Segmentation &seg, Suggestion &suggestion, const std::vector<CloseUp> &closeups,
                                            const CloseUpAnswer &answer, const std::vector<View> &views, int size,
                                            const std::vector<FilamentInfo> *filaments, int *not_placed)
{
    std::vector<char> skip  = spots_replaced(suggestion.spots.size(), closeups, answer, &suggestion.spots, filaments);
    const size_t      first = suggestion.spots.size();
    const int         lost  = place_closeup_marks(its, suggestion, closeups, answer, size);
    skip.resize(suggestion.spots.size(), 1); // the close-up's own marks come last
    int                    missed  = 0;
    std::vector<SpotPatch> patches = apply_spots(its, seg, suggestion, views, size, &skip, &missed);
    std::vector<SpotPatch> pieces  = apply_closeups(its, seg, suggestion, closeups, answer);
    patches.insert(patches.end(), std::make_move_iterator(pieces.begin()), std::make_move_iterator(pieces.end()));
    if (suggestion.spots.size() > first) {
        std::vector<char> only(suggestion.spots.size(), 1);
        std::fill(only.begin() + std::ptrdiff_t(first), only.end(), 0);
        int                    missed_top = 0;
        std::vector<SpotPatch> top        = apply_spots(its, seg, suggestion, views, size, &only, &missed_top);
        patches.insert(patches.end(), std::make_move_iterator(top.begin()), std::make_move_iterator(top.end()));
        missed += missed_top;
    }
    if (not_placed != nullptr)
        *not_placed = missed + lost;
    return patches;
}

int place_closeup_marks(const indexed_triangle_set &its, Suggestion &suggestion, const std::vector<CloseUp> &closeups, const CloseUpAnswer &answer, int size)
{
    int not_placed = 0;
    if (size <= 0)
        return not_placed;
    for (size_t c = 0; c < closeups.size() && c < answer.added.size(); ++c) {
        if (answer.added[c].empty())
            continue;
        // The close-up's numbered picture as render_closeup draws it, so a pixel means the same place for both.
        const Window window{closeups[c].center, closeups[c].half};
        const Raster raster = rasterize(its, closeups[c].view, size, &window);
        for (Spot mark : answer.added[c]) {
            // The pixel under the mark's middle, or the nearest one inside the mark that shows the model.
            int    hit_x = -1, hit_y = -1;
            double best  = mark.r * mark.r;
            const int reach = int(std::ceil(mark.r));
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx) {
                    const int px = int(std::floor(mark.x)) + dx, py = int(std::floor(mark.y)) + dy;
                    if (px < 0 || py < 0 || px >= size || py >= size || raster.idbuf[size_t(py) * size + px] < 0)
                        continue;
                    const double d = double(dx) * dx + double(dy) * dy;
                    if (d <= best && (hit_x < 0 || d < best)) {
                        best  = d;
                        hit_x = px;
                        hit_y = py;
                    }
                }
            if (hit_x < 0) {
                ++not_placed;
                continue;
            }
            mark.placed    = true;
            mark.at        = raster.point(hit_x, hit_y);
            mark.at_radius = mark.r / raster.scale;
            mark.view      = -1;
            suggestion.spots.push_back(mark);
        }
    }
    return not_placed;
}

std::vector<SpotPatch> apply_closeups(const indexed_triangle_set &its, Segmentation &seg, Suggestion &suggestion, const std::vector<CloseUp> &closeups,
                                      const CloseUpAnswer &answer)
{
    std::vector<SpotPatch> patches;
    if (seg.face_segment.size() != its.indices.size())
        return patches;
    double              total = 0.;
    std::vector<double> area(its.indices.size(), 0.);
    for (size_t t = 0; t < its.indices.size(); ++t) {
        area[t] = 0.5 * ((its.vertices[its.indices[t](1)] - its.vertices[its.indices[t](0)]).cast<double>())
                            .cross((its.vertices[its.indices[t](2)] - its.vertices[its.indices[t](0)]).cast<double>()).norm();
        total += area[t];
    }
    int next_id = 0;
    for (const Segment &s : seg.segments)
        next_id = std::max(next_id, s.id + 1);
    suggestion.filament.resize(seg.segments.size(), 0);
    suggestion.name.resize(seg.segments.size());
    suggestion.unsure.resize(seg.segments.size(), 0);
    suggestion.color.resize(seg.segments.size());
    for (size_t c = 0; c < closeups.size() && c < answer.pieces.size(); ++c)
        for (size_t k = 0; k < closeups[c].pieces.size() && k < answer.pieces[c].size(); ++k) {
            const PieceChoice &choice = answer.pieces[c][k];
            if (!choice.given() || closeups[c].pieces[k].empty())
                continue;
            Segment s;
            s.id = next_id++;
            SpotPatch patch;
            patch.segment  = int(seg.segments.size());
            patch.by_faces = true;
            for (const int t : closeups[c].pieces[k])
                if (t >= 0 && size_t(t) < its.indices.size()) {
                    patch.faces.push_back(t);
                    seg.face_segment[size_t(t)] = patch.segment;
                    ++s.faces;
                    s.area += area[size_t(t)];
                }
            if (patch.faces.empty())
                continue;
            s.area_fraction = total > 0. ? s.area / total : 0.;
            patch.seed_face = patch.faces.front();
            patch.center    = closeups[c].center.cast<float>();
            seg.segments.push_back(s);
            suggestion.filament.push_back(choice.filament);
            suggestion.name.push_back(choice.name.empty() ? closeups[c].name : choice.name);
            suggestion.unsure.push_back(0);
            suggestion.color.push_back(choice.filament > 0 ? std::string() : choice.color);
            patches.push_back(std::move(patch));
        }
    return patches;
}

Image render_view(const indexed_triangle_set &its, const Segmentation &seg, const View &view, int size, std::vector<int> *labelled)
{
    return render(its, seg, view, size, nullptr, labelled);
}

Image render_draft(const indexed_triangle_set &its, const View &view, const std::vector<FaceColor> &face_colors, int size)
{
    Segmentation one; // the renderer wants a segment for every face; the draft has no numbers to draw
    one.face_segment.assign(its.indices.size(), 0);
    one.segments.resize(1);
    return face_colors.size() == its.indices.size() ? render(its, one, view, size, &face_colors) : render(its, one, view, size, nullptr);
}

namespace {
Image render(const indexed_triangle_set &its, const Segmentation &seg, const View &view, int size, const std::vector<FaceColor> *face_colors,
             std::vector<int> *labelled, const Window *window, int plain_segment)
{
    if (labelled != nullptr)
        labelled->clear();
    Image img;
    img.width = img.height = size;
    img.rgb.assign(size_t(size) * size * 3, 235); // light background
    if (its.indices.empty() || seg.face_segment.size() != its.indices.size())
        return img;

    const Raster             raster = rasterize(its, view, size, window);
    const Vec3d             &f = raster.f, &right = raster.right, &up = raster.up;
    const std::vector<int>  &idbuf = raster.idbuf;
    const Vec3d              light = (-f + 0.4 * up + 0.3 * right).normalized();

    // Shade and collect label anchors.
    const size_t nseg = seg.segments.size();
    std::vector<double> sumx(nseg, 0.), sumy(nseg, 0.);
    std::vector<size_t> cnt(nseg, 0);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const int t = idbuf[size_t(y) * size + x];
            if (t < 0)
                continue;
            const int s = seg.face_segment[t];
            const Vec3d n = ((its.vertices[its.indices[t](1)] - its.vertices[its.indices[t](0)]).cast<double>())
                                .cross((its.vertices[its.indices[t](2)] - its.vertices[its.indices[t](0)]).cast<double>());
            const double shade = 0.55 + 0.45 * std::fabs(n.norm() > 1e-12 ? n.normalized().dot(light) : 0.);
            unsigned char col[3];
            if (face_colors != nullptr)
                std::copy((*face_colors)[t].begin(), (*face_colors)[t].end(), col);
            else if (s == plain_segment)
                col[0] = 214, col[1] = 204, col[2] = 184;
            else
                segment_color(s, col);
            put_pixel(img, x, y, (unsigned char) (col[0] * shade), (unsigned char) (col[1] * shade), (unsigned char) (col[2] * shade));
            sumx[s] += x; sumy[s] += y; ++cnt[s];
        }
    if (face_colors != nullptr)
        return img; // a painted draft carries no segment numbers
    // A dark line where two segments meet, so that a segment's extent does not rest on telling two tints apart.
    for (int y = 0; y + 1 < size; ++y)
        for (int x = 0; x + 1 < size; ++x) {
            const int t = idbuf[size_t(y) * size + x], r = idbuf[size_t(y) * size + x + 1], d = idbuf[size_t(y + 1) * size + x];
            if (t < 0)
                continue;
            const int s = seg.face_segment[t];
            if ((r >= 0 && seg.face_segment[r] != s) || (d >= 0 && seg.face_segment[d] != s))
                put_pixel(img, x, y, 30, 30, 30);
        }

    // Badges, largest showing segment first. A segment showing too little here gets none in this view, and neither
    // does one whose badge would cover another: fewer, clear numbers are read better than many crowded ones.
    const int    label_scale = std::max(3, size / 128);
    const size_t too_little  = size_t(size) * size / 2500;
    std::vector<size_t> order;
    for (size_t s = 0; s < nseg; ++s)
        if (cnt[s] >= too_little && cnt[s] > 0 && int(s) != plain_segment)
            order.push_back(s);
    std::sort(order.begin(), order.end(), [&cnt](size_t a, size_t b) { return cnt[a] != cnt[b] ? cnt[a] > cnt[b] : a < b; });
    // Candidate places for each segment: its own pixels on a coarse grid, the one nearest its centre first.
    const int step = std::max(2, label_scale);
    std::vector<std::vector<std::pair<int, int>>> places(nseg);
    for (int y = 0; y < size; y += step)
        for (int x = 0; x < size; x += step) {
            const int t = idbuf[size_t(y) * size + x];
            if (t >= 0)
                places[seg.face_segment[t]].emplace_back(x, y);
        }
    std::vector<Badge> drawn;
    std::vector<int>   numbers;
    // How far each pixel lies from another segment or the background, in pixels (a breadth-first count from the
    // pixels at a segment's edge). A badge goes where its segment is widest around it: a badge near a big segment's
    // middle can sit beside a small one (the middle of a cheek that wraps round an eye is at the eye) and be read as
    // its number (measured: a cheek given the eyelashes' colour, a forehead the glasses').
    std::vector<int> depth(size_t(size) * size, -1);
    {
        std::vector<int> queue;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const int t = idbuf[size_t(y) * size + x];
                if (t < 0)
                    continue;
                const int s0   = seg.face_segment[t];
                bool      edge = x == 0 || y == 0 || x == size - 1 || y == size - 1;
                for (int k = 0; k < 4 && !edge; ++k) {
                    const int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3);
                    const int o  = idbuf[size_t(ny) * size + nx];
                    edge         = o < 0 || seg.face_segment[o] != s0;
                }
                if (edge) {
                    depth[size_t(y) * size + x] = 0;
                    queue.push_back(y * size + x);
                }
            }
        for (size_t head = 0; head < queue.size(); ++head) {
            const int p = queue[head], x = p % size, y = p / size;
            const int s0 = seg.face_segment[idbuf[size_t(p)]];
            for (int k = 0; k < 4; ++k) {
                const int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3);
                if (nx < 0 || ny < 0 || nx >= size || ny >= size)
                    continue;
                const size_t q = size_t(ny) * size + nx;
                if (depth[q] >= 0 || idbuf[q] < 0 || seg.face_segment[idbuf[q]] != s0)
                    continue;
                depth[q] = depth[size_t(p)] + 1;
                queue.push_back(int(q));
            }
        }
    }
    for (size_t s : order) {
        const double mx = sumx[s] / cnt[s], my = sumy[s] / cnt[s];
        // Deepest first, counted in steps of the badge's half height so that, among places about as deep, the one
        // nearest the segment's middle is taken.
        const int band = std::max(1, 3 * label_scale);
        std::sort(places[s].begin(), places[s].end(), [&](const std::pair<int, int> &a, const std::pair<int, int> &b) {
            const int da = depth[size_t(a.second) * size + a.first] / band, db = depth[size_t(b.second) * size + b.first] / band;
            if (da != db)
                return da > db;
            return std::pow(a.first - mx, 2) + std::pow(a.second - my, 2) < std::pow(b.first - mx, 2) + std::pow(b.second - my, 2);
        });
        for (const std::pair<int, int> &p : places[s]) {
            const Badge box = badge_box(int(s), p.first, p.second, label_scale);
            if (box.x0 < 0 || box.y0 < 0 || box.x1 >= size || box.y1 >= size)
                continue;
            if (std::any_of(drawn.begin(), drawn.end(), [&box, label_scale](const Badge &o) { return box.overlaps(o, label_scale); }))
                continue;
            draw_number(img, int(s), p.first, p.second, label_scale);
            drawn.push_back(box);
            numbers.push_back(int(s));
            break;
        }
    }
    std::sort(numbers.begin(), numbers.end());
    if (labelled != nullptr)
        *labelled = numbers;
    return img;
}
} // namespace

std::string encode_png(const Image &image)
{
    if (image.width <= 0 || image.height <= 0 || image.rgb.size() != size_t(image.width) * image.height * 3)
        return {};
    size_t len = 0;
    void  *buf = tdefl_write_image_to_png_file_in_memory_ex(image.rgb.data(), image.width, image.height, 3, &len, 6, MZ_FALSE);
    if (buf == nullptr)
        return {};
    std::string out(static_cast<const char *>(buf), len);
    mz_free(buf);
    return out;
}

std::string base64_encode(const std::string &bytes)
{
    static const char *tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string        out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3) {
        const uint32_t v = (uint8_t(bytes[i]) << 16) | (uint8_t(bytes[i + 1]) << 8) | uint8_t(bytes[i + 2]);
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += tbl[v & 63];
    }
    if (i + 1 == bytes.size()) {
        const uint32_t v = uint8_t(bytes[i]) << 16;
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += "==";
    } else if (i + 2 == bytes.size()) {
        const uint32_t v = (uint8_t(bytes[i]) << 16) | (uint8_t(bytes[i + 1]) << 8);
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63]; out += tbl[(v >> 6) & 63]; out += '=';
    }
    return out;
}

std::string color_name(const std::string &hex)
{
    if (hex.size() < 7 || hex[0] != '#')
        return "unknown";
    auto comp = [&](int i) { return std::strtol(hex.substr(1 + 2 * i, 2).c_str(), nullptr, 16) / 255.0; };
    const double r = comp(0), g = comp(1), b = comp(2);
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    const double v = mx, s = mx > 0 ? d / mx : 0;
    if (v < 0.18)
        return "black";
    if (s < 0.15)
        return v > 0.88 ? "white" : (v > 0.6 ? "light gray" : (v > 0.35 ? "gray" : "dark gray"));
    double h = 0;
    if (d > 0) {
        if (mx == r) h = std::fmod((g - b) / d, 6.);
        else if (mx == g) h = (b - r) / d + 2.;
        else h = (r - g) / d + 4.;
        h *= 60.;
        if (h < 0) h += 360.;
    }
    // Browns and tans are dull reds, oranges and yellows: named as such, a brown filament is not called "dark red"
    // nor a tan one "light yellow".
    if ((h < 50 || h >= 345) && v < 0.68 && (s < 0.72 || (h >= 15 && h < 50)))
        return "brown";
    if (h >= 20 && h < 65 && s < 0.5)
        return v > 0.8 && s < 0.3 ? "beige" : "tan";
    std::string name;
    if (h < 15 || h >= 345) name = "red";
    else if (h < 40) name = "orange";
    else if (h < 70) name = "yellow";
    else if (h < 160) name = "green";
    else if (h < 200) name = "cyan";
    else if (h < 255) name = "blue";
    else if (h < 290) name = "purple";
    else name = "pink";
    if (v < 0.5) name = "dark " + name;
    else if (s < 0.45 && v > 0.8) name = "light " + name;
    return name;
}

namespace {

std::string axis_words(const Segment &s)
{
    auto band = [](double c, const char *lo, const char *mid, const char *hi) { return c < 0.33 ? lo : (c > 0.66 ? hi : mid); };
    std::ostringstream o;
    o << band(s.centroid.z(), "low", "middle", "high") << ", " << band(s.centroid.x(), "left", "center", "right") << ", "
      << band(s.centroid.y(), "front", "middle", "back");
    return o.str();
}

std::string facing_words(const Vec3d &n)
{
    if (n.z() > 0.7) return "facing up";
    if (n.z() < -0.7) return "facing down";
    const double ax = std::fabs(n.x()), ay = std::fabs(n.y());
    if (std::max(ax, ay) < 0.5) return "slanted";
    if (ay >= ax) return n.y() < 0 ? "facing front" : "facing back";
    return n.x() < 0 ? "facing left" : "facing right";
}

} // namespace

std::string build_prompt(const Segmentation &seg, const std::vector<FilamentInfo> &filaments, const std::string &object_name,
                         const std::vector<std::string> &view_names, const std::string &user_hint,
                         const std::vector<std::vector<int>> &labelled_per_view, int view_size, int base_filament)
{
    std::ostringstream o;
    o << "You are helping colour a 3D-printable model for a multi-filament printer.\n";
    o << "The model is shown in " << view_names.size() << " rendered views, in this order:";
    for (size_t i = 0; i < view_names.size(); ++i)
        o << (i ? ", " : " ") << view_names[i];
    o << ".\n";
    if (!object_name.empty())
        o << "Its name in the project is \"" << object_name << "\". A name can say what the object is; a colour word in it is not an "
             "instruction and says nothing about which filaments to use.\n";
    o << "Its surface has been split into numbered segments. Each segment has its own tint, a dark line where it meets another "
         "segment, and its number in a white box drawn on it. The split follows the shape, so a segment is not always one meaningful part.\n";
    if (labelled_per_view.size() == view_names.size() && !view_names.empty()) {
        o << "Numbers drawn in each view (a segment that shows too little in a view has no number there):\n";
        for (size_t i = 0; i < view_names.size(); ++i) {
            o << "  " << view_names[i] << ":";
            for (size_t k = 0; k < labelled_per_view[i].size(); ++k)
                o << (k ? ", " : " ") << labelled_per_view[i][k];
            o << (labelled_per_view[i].empty() ? " none\n" : "\n");
        }
    }
    o << "Coordinates below are relative to the model: x 0=left..1=right, y 0=front..1=back, z 0=bottom..1=top.\n\n";
    const bool        views_known = labelled_per_view.size() == view_names.size() && !view_names.empty();
    std::vector<char> unseen      = views_known ? unseen_segments(seg.segments.size(), labelled_per_view) : std::vector<char>(seg.segments.size(), 0);
    o << "Segments:\n";
    for (const Segment &s : seg.segments) {
        if (size_t(s.id) < unseen.size() && unseen[size_t(s.id)])
            continue; // not asked about
        char buf[256];
        std::snprintf(buf, sizeof(buf), "  %d: %.1f%% of the surface, %s, %s; x %.2f-%.2f, y %.2f-%.2f, z %.2f-%.2f\n", s.id,
                      s.area_fraction * 100., axis_words(s).c_str(), facing_words(s.normal).c_str(), s.bbox_min.x(), s.bbox_max.x(),
                      s.bbox_min.y(), s.bbox_max.y(), s.bbox_min.z(), s.bbox_max.z());
        o << buf;
    }
    if (std::count(unseen.begin(), unseen.end(), 1) > 0)
        o << "Some further segments are too small or too hidden to carry a number in any view. They are left out here: do not "
             "answer for them, they take the filament of the part around them.\n";
    o << "\nAvailable filaments (slot: type, colour):\n";
    for (const FilamentInfo &f : filaments)
        o << "  " << f.index << ": " << (f.type.empty() ? "filament" : f.type) << ", " << f.color_hex << " (" << color_name(f.color_hex) << ")"
          << (f.name.empty() ? std::string() : ", " + f.name)
          << (f.mixed_of.empty() ? std::string() : ", a mix of slots " + f.mixed_of + " printed in thin alternating layers") << "\n";
    for (const FilamentInfo &f : filaments)
        if (base_filament > 0 && f.index == base_filament)
            o << "The object is printed in slot " << f.index << " (" << color_name(f.color_hex) << ") wherever it is not painted: a segment given 0 "
                 "stays that colour, and so does everything around a spot. Do not take the base to be any other colour.\n";
    o << "\nTask, in this order: decide what the object is. Then, for every segment, find its number in the views and name the part "
         "of the object it covers (for example \"left ear\", \"body\", \"base\"). Only then give it the filament slot that makes a "
         "sensible, attractive coloured print. Use only the slots listed above. Use 0 for a segment that should stay the base colour. "
         "Keep related parts (for example both eyes, or all petals) the same colour. Set \"sure\" to false for a segment whose number "
         "you could not find or read, or whose part you are guessing.\n";
    o << "If no listed slot is close to the colour a part should have (for example a pastel, a skin tone or a brown none of the "
         "filaments has), give it filament 0 and the colour it should have as \"color\": \"#RRGGBB\". The user is then offered a "
         "mix of the loaded filaments for that colour, printed in thin alternating layers: close, not exact. Use this only for a "
         "part whose colour clearly matters; parts that should look the same get the same colour.\n";
    o << "The user may ask for a feature that is no segment of its own (an eye, a nose, a paw at the end of a leg). Do not give its "
         "colour to a whole segment. List it under \"spots\" instead, once for every view that shows it: the view's name, the pixel "
         "position of its centre in that view (x from the left edge, y from the top edge; every view is " << view_size << " by " << view_size
      << " pixels), the radius in pixels of a circle that just covers it, its name (the same in every view) and its filament slot "
         "(or 0 and \"color\", as for a part). A spot listed later is painted over an earlier one, so a pupil comes after the white of "
         "its eye.\n"
         "A face's features are always painted, asked for or not. When the object has a face (a person, an animal, a character), its "
         "eyes (their whites and irises or pupils), eyebrows, nose, mouth or lips and the frame of any glasses each get the colour they "
         "naturally have. List every face under \"faces\", however small it looks, once for every view that shows it: the view's name, "
         "the pixel position of the face's centre and the radius of a circle that covers the face from brow to chin. Each face is then "
         "shown close up, split "
         "along the model's own shape, and its features are coloured in a second question. The close-up can colour only what the shape "
         "splits apart, so a feature of a face that the user asked for, or one that is painted on rather than shaped (a blush on the "
         "cheeks, a muzzle of another colour), is also listed under \"spots\"; a spot stays unless the close-up colours that feature "
         "itself. A segment that holds a face together with hair, a hood or a helmet gets the colour of the hair, hood or "
         "helmet: the face's skin is coloured in its close-up. Skin of that segment outside the face (a neck, an ear) is listed under "
         "\"spots\" in the skin colour.\n"
         "Other spots only for what the user asked for, and none for a feature the views do not show. Go through the user's request "
         "feature by feature: each one it "
         "names is either a segment's colour, or a spot, or said in \"notes\" to be not done, with the reason (for example a colour that "
         "no filament has). None is passed over in silence.\n";
    if (!user_hint.empty())
        o << "Extra instruction from the user: " << user_hint << "\n";
    o << "\nAnswer with JSON only, exactly in this shape: "
         "{\"object\":\"short description\",\"parts\":[{\"segment\":0,\"name\":\"part name\",\"filament\":1,\"sure\":true},"
         "{\"segment\":1,\"name\":\"part name\",\"filament\":0,\"color\":\"#E8B4C8\",\"sure\":true}],"
         "\"spots\":[{\"view\":\"front\",\"name\":\"feature name\",\"x\":0,\"y\":0,\"r\":0,\"filament\":1}],"
         "\"faces\":[{\"view\":\"front\",\"x\":0,\"y\":0,\"r\":0}],"
         "\"notes\":\"one or two sentences\"}\n";
    return o.str();
}

std::string command_prompt(const std::string &prompt, const std::vector<std::string> &image_paths)
{
    // A question without pictures (Ask Tippy) goes as it is.
    if (image_paths.empty())
        return prompt;
    std::ostringstream o;
    // Neutral about what the pictures are: each prompt says that itself (Auto-paint's rendered views, a diagnosis photo).
    o << "Open each of these image files, in order, and look at them before answering:\n";
    for (const std::string &p : image_paths)
        o << "  " << p << "\n";
    o << "\n" << prompt;
    return o.str();
}

std::string command_reply_text(const std::string &stdout_text)
{
    const nlohmann::json j = nlohmann::json::parse(stdout_text, nullptr, false);
    if (!j.is_discarded() && j.is_object() && j.contains("result")) {
        if (j.value("is_error", false) || !j["result"].is_string())
            return {};
        return j["result"].get<std::string>();
    }
    return stdout_text;
}

std::string openai_request_json(const std::string &model, const std::string &prompt, const std::vector<std::string> &png_b64)
{
    // Text alone goes as a plain string, which every OpenAI-compatible server takes; parts only with pictures.
    nlohmann::json content = prompt;
    if (!png_b64.empty()) {
        content = nlohmann::json::array();
        content.push_back({{"type", "text"}, {"text", prompt}});
        for (const std::string &b : png_b64)
            content.push_back({{"type", "image_url"}, {"image_url", {{"url", "data:image/png;base64," + b}}}});
    }
    nlohmann::json body = {{"model", model}, {"messages", nlohmann::json::array({{{"role", "user"}, {"content", content}}})}};
    return body.dump();
}

std::string openai_reply_text(const std::string &body)
{
    const nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("choices") || !j["choices"].is_array() || j["choices"].empty())
        return {};
    const auto &c = j["choices"][0];
    if (!c.is_object() || !c.contains("message") || !c["message"].is_object() || !c["message"].contains("content") ||
        !c["message"]["content"].is_string())
        return {};
    return c["message"]["content"].get<std::string>();
}

namespace {

std::optional<int> as_int(const nlohmann::json &v)
{
    if (v.is_number_integer())
        return v.get<int>();
    if (v.is_number_float())
        return int(std::lround(v.get<double>()));
    if (v.is_string()) {
        const std::string s = v.get<std::string>();
        size_t            i = 0;
        while (i < s.size() && !std::isdigit(static_cast<unsigned char>(s[i])))
            ++i;
        if (i < s.size())
            return std::atoi(s.c_str() + i);
    }
    return std::nullopt;
}

} // namespace

namespace {
// A name from the answer as it may be shown: printable, single-line, and no longer than `limit` bytes.
std::string shown_name(const std::string &raw, size_t limit = 40)
{
    std::string out;
    for (const char c : raw) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f)
            continue;
        // A new character is begun only while there is room for all of it, so the cut never falls inside one.
        if ((u & 0xC0) != 0x80 && out.size() + 3 >= limit)
            break;
        out += c;
    }
    return out;
}
} // namespace

namespace {
std::optional<double> as_number(const nlohmann::json &v)
{
    if (v.is_number())
        return v.get<double>();
    return std::nullopt;
}

// Which view an answer means: its name, its file name ("view2.png") or its number from 1. -1 when none.
int view_index(const nlohmann::json &v, const std::vector<std::string> &view_names)
{
    const auto in_range = [&](long n) { return n >= 1 && size_t(n) <= view_names.size() ? int(n - 1) : -1; };
    if (v.is_number_integer())
        return in_range(v.get<long>());
    if (!v.is_string())
        return -1;
    std::string word = v.get<std::string>();
    std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (size_t i = 0; i < view_names.size(); ++i)
        if (word == view_names[i])
            return int(i);
    if (word.rfind("view", 0) == 0)
        return in_range(std::strtol(word.c_str() + 4, nullptr, 10));
    return -1;
}
} // namespace

namespace {
// A colour as "#RRGGBB" (upper case) from a JSON value given as "#RRGGBB" or "RRGGBB"; empty for anything else.
std::string read_hex_color(const nlohmann::json &value)
{
    if (!value.is_string())
        return {};
    std::string c = value.get<std::string>();
    if (c.size() == 6)
        c = "#" + c;
    if (c.size() != 7 || c[0] != '#' || !std::all_of(c.begin() + 1, c.end(), [](unsigned char ch) { return std::isxdigit(ch) != 0; }))
        return {};
    std::transform(c.begin(), c.end(), c.begin(), [](unsigned char ch) { return char(std::toupper(ch)); });
    return c;
}
} // namespace

namespace {
// The notes of an answer given as two blocks, the answer and then {"notes": ...}: those of the first later block that is
// the notes alone.
std::string later_notes(const std::string &text, size_t from)
{
    for (size_t pos = text.find('{', from); pos != std::string::npos; pos = text.find('{', pos + 1)) {
        int    depth  = 0;
        bool   in_str = false, esc = false;
        size_t end    = std::string::npos;
        for (size_t i = pos; i < text.size() && end == std::string::npos; ++i) {
            const char c = text[i];
            if (in_str) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') in_str = false;
            } else if (c == '"') in_str = true;
            else if (c == '{') ++depth;
            else if (c == '}' && --depth == 0) end = i;
        }
        if (end == std::string::npos)
            continue;
        const nlohmann::json j = nlohmann::json::parse(text.substr(pos, end - pos + 1), nullptr, false);
        // Only a block of the notes alone: an example or a second answer that has notes of its own is not these.
        if (!j.is_discarded() && j.is_object() && j.size() == 1 && j.contains("notes") && j["notes"].is_string())
            return shown_name(j["notes"].get<std::string>(), 400);
    }
    return {};
}
} // namespace

std::optional<Suggestion> parse_suggestion(const std::string &text, size_t segment_count, size_t filament_count,
                                           const std::vector<std::string> &view_names)
{
    for (size_t pos = text.find('{'); pos != std::string::npos; pos = text.find('{', pos + 1)) {
        // Find the matching close brace, ignoring braces inside strings.
        int  depth = 0;
        bool in_str = false, esc = false;
        size_t end = std::string::npos;
        for (size_t i = pos; i < text.size(); ++i) {
            const char c = text[i];
            if (in_str) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') in_str = false;
            } else if (c == '"') in_str = true;
            else if (c == '{') ++depth;
            else if (c == '}' && --depth == 0) { end = i; break; }
        }
        if (end == std::string::npos)
            continue;
        const nlohmann::json j = nlohmann::json::parse(text.substr(pos, end - pos + 1), nullptr, false);
        if (j.is_discarded() || !j.is_object())
            continue;
        const char *list = j.contains("parts") && j["parts"].is_array() ? "parts" :
                           j.contains("assignments") && j["assignments"].is_array() ? "assignments" : nullptr;
        if (list == nullptr)
            continue;
        Suggestion out;
        out.filament.assign(segment_count, 0);
        out.name.assign(segment_count, std::string());
        out.unsure.assign(segment_count, 0);
        out.color.assign(segment_count, std::string());
        if (j.contains("object") && j["object"].is_string())
            out.object = shown_name(j["object"].get<std::string>(), 160);
        for (const auto &a : j[list]) {
            if (!a.is_object() || !a.contains("segment"))
                continue;
            const auto s = as_int(a["segment"]);
            if (!s || *s < 0 || size_t(*s) >= segment_count)
                continue;
            if (a.contains("name") && a["name"].is_string())
                out.name[*s] = shown_name(a["name"].get<std::string>());
            if (a.contains("sure") && a["sure"].is_boolean())
                out.unsure[*s] = a["sure"].get<bool>() ? 0 : 1;
            const auto f = a.contains("filament") ? as_int(a["filament"]) : std::nullopt;
            if (f && *f >= 1 && size_t(*f) <= filament_count)
                out.filament[*s] = *f;
            // A wanted colour counts only where no filament was given, and only as "#RRGGBB".
            if (out.filament[*s] == 0 && a.contains("color"))
                out.color[*s] = read_hex_color(a["color"]);
        }
        if (j.contains("notes") && j["notes"].is_string())
            out.notes = shown_name(j["notes"].get<std::string>(), 400);
        else
            out.notes = later_notes(text, end + 1);
        // Spots: at most a few dozen, each a circle that lies in its view and a filament that exists.
        if (!view_names.empty() && j.contains("spots") && j["spots"].is_array())
            for (const auto &a : j["spots"]) {
                if (out.spots.size() >= 48 || !a.is_object() || !a.contains("view") || !a.contains("x") || !a.contains("y") || !a.contains("r"))
                    continue;
                Spot spot;
                spot.view = view_index(a["view"], view_names);
                const auto x = as_number(a["x"]), y = as_number(a["y"]), r = as_number(a["r"]);
                const auto f = a.contains("filament") ? as_int(a["filament"]) : std::nullopt;
                // Filament 0 with a colour no filament has ("color") is a feature to be given a mix.
                const std::string color = f && *f == 0 && a.contains("color") ? read_hex_color(a["color"]) : std::string();
                if (spot.view < 0 || !x || !y || !r || !(*r >= 1.) || *r > 400. || *x < 0. || *y < 0. || *x > 4096. || *y > 4096. || !f ||
                    (*f < 1 && color.empty()) || *f < 0 || size_t(*f) > filament_count)
                    continue;
                spot.x = *x; spot.y = *y; spot.r = *r; spot.filament = *f; spot.color = color;
                spot.name = a.contains("name") && a["name"].is_string() ? shown_name(a["name"].get<std::string>()) : std::string();
                if (spot.name.empty())
                    spot.name = "spot";
                out.spots.push_back(std::move(spot));
            }
        // Faces: a circle round each face, in each view that shows it, to be looked at close up.
        if (!view_names.empty() && j.contains("faces") && j["faces"].is_array())
            for (const auto &a : j["faces"]) {
                if (out.faces.size() >= 24 || !a.is_object() || !a.contains("view") || !a.contains("x") || !a.contains("y") || !a.contains("r"))
                    continue;
                Spot face;
                face.view    = view_index(a["view"], view_names);
                const auto x = as_number(a["x"]), y = as_number(a["y"]), r = as_number(a["r"]);
                if (face.view < 0 || !x || !y || !r || !(*r >= 2.) || *r > 400. || *x < 0. || *y < 0. || *x > 4096. || *y > 4096.)
                    continue;
                face.x = *x; face.y = *y; face.r = *r;
                face.name = "face";
                out.faces.push_back(std::move(face));
            }
        return out;
    }
    return std::nullopt;
}

std::optional<std::vector<int>> parse_assignments(const std::string &text, size_t segment_count, size_t filament_count)
{
    if (auto parsed = parse_suggestion(text, segment_count, filament_count))
        return std::move(parsed->filament);
    return std::nullopt;
}

std::vector<char> unseen_segments(size_t segment_count, const std::vector<std::vector<int>> &labelled_per_view)
{
    std::vector<char> unseen(segment_count, 1);
    for (const std::vector<int> &view : labelled_per_view)
        for (const int number : view)
            if (number >= 0 && size_t(number) < segment_count)
                unseen[size_t(number)] = 0;
    return unseen;
}

std::vector<int> follow_neighbours(const indexed_triangle_set &its, const Segmentation &seg, std::vector<int> filament, const std::vector<char> &follows,
                                   std::vector<std::string> *color)
{
    const size_t count = seg.segments.size();
    if (filament.size() != count || follows.size() != count || seg.face_segment.size() != its.indices.size())
        return filament;
    if (color != nullptr && color->size() != count)
        color = nullptr;
    // Length of the border between each pair of segments, from the edges two faces of different segments share.
    std::map<std::pair<int, int>, int>    edge_face; // undirected edge by vertex index -> the first face on it
    std::map<std::pair<int, int>, double> border;    // (follower, neighbour) -> shared length
    for (size_t t = 0; t < its.indices.size(); ++t)
        for (int k = 0; k < 3; ++k) {
            const int a = its.indices[t](k), b = its.indices[t]((k + 1) % 3);
            const auto [it, first] = edge_face.emplace(std::minmax(a, b), int(t));
            if (first)
                continue;
            const int s1 = seg.face_segment[size_t(it->second)], s2 = seg.face_segment[t];
            if (s1 == s2)
                continue;
            const double length = (its.vertices[a] - its.vertices[b]).cast<double>().norm();
            border[{s1, s2}] += length;
            border[{s2, s1}] += length;
        }
    std::vector<char> open(follows);
    for (bool settled_one = true; settled_one;) {
        settled_one = false;
        std::vector<std::pair<int, int>> now; // (segment, filament) settled in this round, applied together
        for (size_t s = 0; s < count; ++s) {
            if (!open[s])
                continue;
            double best = 0.;
            int    take = -1;
            for (auto it = border.lower_bound({int(s), 0}); it != border.end() && it->first.first == int(s); ++it)
                if (!open[size_t(it->first.second)] && it->second > best) {
                    best = it->second;
                    take = it->first.second;
                }
            if (take >= 0)
                now.emplace_back(int(s), take);
        }
        for (const auto &[s, from] : now) {
            filament[size_t(s)] = filament[size_t(from)];
            if (color != nullptr)
                (*color)[size_t(s)] = (*color)[size_t(from)];
            open[size_t(s)] = 0;
            settled_one     = true;
        }
    }
    // Followers left touch no settled segment: each takes after the settled surface nearest its middle.
    if (std::find(open.begin(), open.end(), char(1)) != open.end()) {
        indexed_triangle_set settled;
        settled.vertices = its.vertices;
        std::vector<int>   settled_segment;
        std::vector<Vec3d> middle(count, Vec3d::Zero());
        std::vector<double> weight(count, 0.);
        for (size_t t = 0; t < its.indices.size(); ++t) {
            const int s = seg.face_segment[t];
            if (s < 0 || size_t(s) >= count)
                continue;
            if (open[size_t(s)]) {
                const Vec3d a = its.vertices[its.indices[t](0)].cast<double>(), b = its.vertices[its.indices[t](1)].cast<double>(),
                            c = its.vertices[its.indices[t](2)].cast<double>();
                const double area = 0.5 * (b - a).cross(c - a).norm();
                middle[size_t(s)] += area * (a + b + c) / 3.;
                weight[size_t(s)] += area;
            } else {
                settled.indices.push_back(its.indices[t]);
                settled_segment.push_back(s);
            }
        }
        if (!settled.indices.empty()) {
            const auto tree = AABBTreeIndirect::build_aabb_tree_over_indexed_triangle_set(settled.vertices, settled.indices);
            for (size_t s = 0; s < count; ++s) {
                if (!open[s] || weight[s] <= 0.)
                    continue;
                size_t      nearest = 0;
                Vec3f       hit;
                const Vec3f at      = (middle[s] / weight[s]).cast<float>();
                AABBTreeIndirect::squared_distance_to_indexed_triangle_set(settled.vertices, settled.indices, tree, at, nearest, hit);
                if (nearest >= settled_segment.size())
                    continue;
                const size_t from = size_t(settled_segment[nearest]);
                filament[s]       = filament[from];
                if (color != nullptr)
                    (*color)[s] = (*color)[from];
            }
        }
    }
    return filament;
}

std::vector<int> face_filaments(const Segmentation &seg, const std::vector<int> &seg_to_filament)
{
    std::vector<int> out(seg.face_segment.size(), 0);
    for (size_t f = 0; f < out.size(); ++f) {
        const int s = seg.face_segment[f];
        if (s >= 0 && size_t(s) < seg_to_filament.size())
            out[f] = seg_to_filament[s];
    }
    return out;
}

std::vector<int> clean_paint_boundaries(const indexed_triangle_set &its, const std::vector<int> &face_filament)
{
    const size_t n = its.indices.size();
    std::vector<int> out = face_filament;
    if (face_filament.size() != n)
        return out;

    // Vertices at the same position count as one, so that a mesh stored as loose triangles has the same neighbours.
    std::map<std::array<float, 3>, int> by_position;
    std::vector<int> same(its.vertices.size());
    for (size_t i = 0; i < its.vertices.size(); ++i) {
        const stl_vertex &v = its.vertices[i];
        same[i] = by_position.emplace(std::array<float, 3>{v.x(), v.y(), v.z()}, int(i)).first->second;
    }

    struct Side { int face; int edge; };
    std::map<std::pair<int, int>, std::vector<Side>> edge_faces;
    std::vector<std::array<double, 3>> lengths(n);
    std::vector<Vec3d> normals(n, Vec3d::Zero());
    for (size_t f = 0; f < n; ++f) {
        const stl_triangle_vertex_indices &t = its.indices[f];
        const Vec3d a = its.vertices[t(0)].cast<double>(), b = its.vertices[t(1)].cast<double>(), c = its.vertices[t(2)].cast<double>();
        const Vec3d normal = (b - a).cross(c - a);
        if (normal.norm() > 0.)
            normals[f] = normal.normalized();
        for (int e = 0; e < 3; ++e) {
            const int p = t(e), q = t((e + 1) % 3);
            lengths[f][e] = (its.vertices[p].cast<double>() - its.vertices[q].cast<double>()).norm();
            edge_faces[std::minmax(same[p], same[q])].push_back({int(f), e});
        }
    }
    std::vector<std::array<int, 3>> neighbors(n, std::array<int, 3>{-1, -1, -1});
    for (const auto &entry : edge_faces) {
        const std::vector<Side> &sides = entry.second;
        if (sides.size() == 2 && sides[0].face != sides[1].face) {
            neighbors[sides[0].face][sides[0].edge] = sides[1].face;
            neighbors[sides[1].face][sides[1].edge] = sides[0].face;
        }
    }

    // Connected patches of one filament, to leave small ones alone.
    std::vector<int>    patch(n, -1);
    std::vector<size_t> patch_size;
    std::vector<int>    queue;
    for (size_t seed = 0; seed < n; ++seed) {
        if (patch[seed] >= 0)
            continue;
        const int id = int(patch_size.size());
        queue.assign(1, int(seed));
        patch[seed] = id;
        size_t count = 0;
        while (!queue.empty()) {
            const int f = queue.back();
            queue.pop_back();
            ++count;
            for (int g : neighbors[f])
                if (g >= 0 && patch[g] < 0 && face_filament[g] == face_filament[f]) {
                    patch[g] = id;
                    queue.push_back(g);
                }
        }
        patch_size.push_back(count);
    }

    constexpr size_t k_detail_faces = 8;    // a patch this small is kept as it is
    constexpr double k_smooth_cos   = 0.94; // neighbours further apart than this are across a crease
    constexpr double k_shorter_by   = 1.1;  // the boundary must get this much shorter
    for (size_t f = 0; f < n; ++f) {
        const std::array<int, 3> &nb = neighbors[f];
        if (face_filament[f] <= 0 || patch_size[patch[f]] <= k_detail_faces || nb[0] < 0 || nb[1] < 0 || nb[2] < 0)
            continue;
        bool smooth = true;
        for (int g : nb)
            smooth = smooth && normals[f].dot(normals[g]) >= k_smooth_cos;
        if (!smooth)
            continue;
        int candidate = 0;
        for (int i = 0; i < 3 && candidate == 0; ++i)
            for (int j = i + 1; j < 3; ++j)
                if (face_filament[nb[i]] > 0 && face_filament[nb[i]] != face_filament[f] && face_filament[nb[i]] == face_filament[nb[j]])
                    candidate = face_filament[nb[i]];
        if (candidate == 0)
            continue;
        double removed = 0., total = 0.;
        for (int e = 0; e < 3; ++e) {
            total += lengths[f][e];
            if (face_filament[nb[e]] == candidate)
                removed += lengths[f][e];
        }
        if (removed > (total - removed) * k_shorter_by)
            out[f] = candidate;
    }
    return out;
}

std::string build_closeup_prompt(const std::vector<CloseUp> &closeups, const std::vector<std::vector<int>> &labelled_per_closeup,
                                 const std::vector<FilamentInfo> &filaments, const std::string &object, const std::string &user_hint,
                                 const Suggestion *first, int closeup_picture_size)
{
    std::ostringstream o;
    o << "You are helping colour a 3D-printable model for a multi-filament printer";
    if (!object.empty())
        o << ": " << object;
    o << ".\nIn an earlier answer, features of it were marked that are no segment of their own. These are close-ups of them, two pictures "
         "each, in this order:\n";
    for (size_t c = 0; c < closeups.size(); ++c)
        o << "  close-up " << c + 1
          << (closeups[c].face ? std::string(" (a whole face: give each of its features a colour of its own: the whites of the eyes, the irises or "
                                             "pupils, the eyebrows, the lips, any glasses; and give the skin pieces the skin colour, which may "
                                             "differ from what the part holding the face was given, when that part is also hair or a helmet)")
                               : " (marked as: " + closeups[c].name + ")")
          << ": pictures " << 2 * c + 1 << " and " << 2 * c + 2 << "\n";
    o << "The first picture of a pair shows the bare shape. The second is the same view with the pieces that have an edge of their own in "
         "the model tinted and numbered, and a dark line where two pieces meet. A tint is a label, not a colour to use.\n";
    for (size_t c = 0; c < closeups.size(); ++c) {
        o << "Numbers in close-up " << c + 1 << ":";
        if (c < labelled_per_closeup.size())
            for (size_t n = 0; n < labelled_per_closeup[c].size(); ++n)
                o << (n ? ", " : " ") << labelled_per_closeup[c][n];
        if (closeups[c].around >= 0)
            o << ". Number " << closeups[c].around + 1 << " is the surface around the feature, cut off where the close-up ends: it is not painted "
                                                         "from this answer, so give it 0";
        o << "\n";
    }
    o << "Where no number is named as that surface, one of the pieces may still be it (the head around an eye): give it 0.\n";
    // Where each piece is and how it is shaped: a number drawn on a thin ring is otherwise easily read as the piece beside it.
    for (size_t c = 0; c < closeups.size(); ++c) {
        if (closeups[c].looks.empty() || c >= labelled_per_closeup.size())
            continue;
        o << "Pieces of close-up " << c + 1 << " as its second picture shows them (where, share of the numbered surface):";
        for (const int number : labelled_per_closeup[c])
            if (number >= 1 && size_t(number) <= closeups[c].looks.size() && !closeups[c].looks[size_t(number - 1)].empty())
                o << (number == labelled_per_closeup[c].front() ? " " : "; ") << number << ": " << closeups[c].looks[size_t(number - 1)];
        o << ".\n";
    }
    // The first answer's marks on each close-up, by name: seen this close, the service says which are painted.
    bool any_marks = false;
    if (first != nullptr)
        for (size_t c = 0; c < closeups.size(); ++c) {
            std::vector<std::string> names;
            for (const int spot : closeups[c].spots) {
                if (spot < 0 || size_t(spot) >= first->spots.size())
                    continue;
                const Spot &m = first->spots[size_t(spot)];
                std::string named = "\"" + m.name + "\" (";
                if (m.filament >= 1 && size_t(m.filament) <= filaments.size())
                    named += "slot " + std::to_string(m.filament) + ", " + color_name(filaments[size_t(m.filament - 1)].color_hex);
                else
                    named += m.color + ", " + color_name(m.color);
                named += ")";
                if (std::find(names.begin(), names.end(), named) == names.end())
                    names.push_back(named);
            }
            if (names.empty())
                continue;
            any_marks = true;
            o << "Marks the first answer put on close-up " << c + 1 << ", each painted as a round patch over the pieces unless dropped:";
            for (size_t i = 0; i < names.size(); ++i)
                o << (i ? ", " : " ") << names[i];
            o << ".\n";
        }
    o << "\nAvailable filaments (slot: type, colour):\n";
    for (const FilamentInfo &f : filaments)
        o << "  " << f.index << ": " << (f.type.empty() ? "filament" : f.type) << ", " << f.color_hex << " (" << color_name(f.color_hex) << ")"
          << (f.name.empty() ? std::string() : ", " + f.name)
          << (f.mixed_of.empty() ? std::string() : ", a mix of slots " + f.mixed_of + " printed in thin alternating layers") << "\n";
    o << "\nTask: for every numbered piece of every close-up, say what it is (for example \"pupil\", \"white of the eye\", \"glint\", "
         "\"surface around the eye\") and give it the filament slot that fits the user's request and makes a sensible, attractive print. "
         "Use only the slots listed above. Use 0 for a piece that should stay as the surface around it is. Colour the same feature the "
         "same way in every close-up (both eyes alike). A piece that sits on another piece (a pupil, a glint or a spot on an eyeball) "
         "is a detail the designer sculpted: it must stay visible, so never give it the filament of the piece it sits on.\n"
         "If no listed slot is close to the colour a piece should have (a lip, skin or eye colour), give it filament 0 and the colour "
         "it should have as \"color\": \"#RRGGBB\"; the user is offered a mix of the loaded filaments for it.\n"
         "Give a feature's colour only to a piece that is that feature: a piece that also takes in much of the surface around it (a lip "
         "together with the skin above it) gets the colour of that surface instead, or 0, since painted it would show the wrong shape. "
         "A piece of something already coloured in the first answer (a strand of hair, the edge of a hat) gets the colour it was given there.\n";
    if (any_marks)
        o << "For every mark, say whether it is painted: drop it (\"keep\": false) when the feature is one of the pieces here (colour that "
             "piece instead), when you mark it again under \"add\", or when it should not be painted at all; keep it (\"keep\": true) "
             "only when its round patch fits the feature as it is. A mark not answered is kept.\n";
    o << "A feature the user asked for, or one a face needs (the eyes, the lips), that no piece here is: mark it under \"add\" in that "
         "close-up, on its second picture: the pixel position of its middle (x from the left edge, y from the top; the picture is "
      << closeup_picture_size << " by " << closeup_picture_size
      << " pixels), the radius of a circle that just covers it, its name, and its filament slot or \"color\". It is painted as a patch "
         "of that size on the surface there, so place it on the feature itself (the lips, not the mouth's surroundings). Each eye and each "
         "lip is a mark of its own. A feature the user asked for that cannot be seen at all (eyes sculpted shut) is listed under "
         "\"not_done\" with the reason, never left out silently.\n";
    if (first != nullptr) {
        o << "The first answer coloured the model's parts like this:\n";
        for (size_t s = 0; s < first->name.size() && s < first->filament.size(); ++s) {
            if (first->name[s].empty())
                continue;
            o << "  " << first->name[s] << ": ";
            const int f = first->filament[s];
            if (f >= 1 && size_t(f) <= filaments.size())
                o << "slot " << f << " (" << color_name(filaments[size_t(f - 1)].color_hex) << ")";
            else if (s < first->color.size() && !first->color[s].empty())
                o << first->color[s] << " (" << color_name(first->color[s]) << ")";
            else
                o << "left as the base";
            o << "\n";
        }
    }
    if (!user_hint.empty())
        o << "Extra instruction from the user: " << user_hint << "\n";
    o << "\nAnswer with JSON only, exactly in this shape: "
         "{\"closeups\":[{\"closeup\":1,\"pieces\":[{\"piece\":1,\"name\":\"what it is\",\"filament\":1},"
         "{\"piece\":2,\"name\":\"what it is\",\"filament\":0,\"color\":\"#B5605A\"}]"
      << (any_marks ? ",\"marks\":[{\"mark\":\"lips\",\"keep\":false}]" : "")
      << ",\"add\":[{\"name\":\"lips\",\"x\":0,\"y\":0,\"r\":0,\"filament\":0,\"color\":\"#D98A80\"}]}],"
         "\"not_done\":[\"feature: why\"],\"notes\":\"one sentence\"}\n";
    return o.str();
}

std::optional<CloseUpAnswer> parse_closeups(const std::string &text, const std::vector<CloseUp> &closeups, size_t filament_count)
{
    for (size_t pos = text.find('{'); pos != std::string::npos; pos = text.find('{', pos + 1)) {
        // Find the matching close brace, ignoring braces inside strings.
        int  depth = 0;
        bool in_str = false, esc = false;
        size_t end = std::string::npos;
        for (size_t i = pos; i < text.size(); ++i) {
            const char c = text[i];
            if (in_str) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') in_str = false;
            } else if (c == '"') in_str = true;
            else if (c == '{') ++depth;
            else if (c == '}' && --depth == 0) { end = i; break; }
        }
        if (end == std::string::npos)
            continue;
        const nlohmann::json j = nlohmann::json::parse(text.substr(pos, end - pos + 1), nullptr, false);
        if (j.is_discarded() || !j.is_object() || !j.contains("closeups") || !j["closeups"].is_array())
            continue;
        CloseUpAnswer out;
        out.pieces.resize(closeups.size());
        out.dropped.resize(closeups.size());
        out.added.resize(closeups.size());
        if (j.contains("not_done") && j["not_done"].is_array())
            for (const auto &n : j["not_done"])
                if (n.is_string() && out.not_done.size() < 12)
                    out.not_done.push_back(shown_name(n.get<std::string>(), 160));
        for (size_t c = 0; c < closeups.size(); ++c)
            out.pieces[c].resize(closeups[c].pieces.size());
        if (j.contains("notes") && j["notes"].is_string())
            out.notes = shown_name(j["notes"].get<std::string>(), 400);
        else
            out.notes = later_notes(text, end + 1);
        for (const auto &a : j["closeups"]) {
            if (!a.is_object() || !a.contains("closeup") || !a.contains("pieces") || !a["pieces"].is_array())
                continue;
            const auto c = as_int(a["closeup"]);
            if (!c || *c < 1 || size_t(*c) > closeups.size())
                continue;
            if (a.contains("add") && a["add"].is_array())
                for (const auto &m : a["add"]) {
                    if (!m.is_object() || out.added[size_t(*c - 1)].size() >= 16)
                        continue;
                    const auto x = m.contains("x") ? as_number(m["x"]) : std::nullopt, y = m.contains("y") ? as_number(m["y"]) : std::nullopt,
                               r = m.contains("r") ? as_number(m["r"]) : std::nullopt;
                    const auto f = m.contains("filament") ? as_int(m["filament"]) : std::nullopt;
                    Spot spot;
                    spot.name = m.contains("name") && m["name"].is_string() ? shown_name(m["name"].get<std::string>()) : std::string("feature");
                    if (f && *f >= 1 && size_t(*f) <= filament_count)
                        spot.filament = *f;
                    else if (m.contains("color"))
                        spot.color = read_hex_color(m["color"]);
                    if (!x || !y || !r || !(*r > 0.) || (spot.filament == 0 && spot.color.empty()))
                        continue;
                    spot.x = *x;
                    spot.y = *y;
                    spot.r = *r;
                    out.added[size_t(*c - 1)].push_back(spot);
                }
            if (a.contains("marks") && a["marks"].is_array())
                for (const auto &m : a["marks"])
                    if (m.is_object() && m.contains("mark") && m["mark"].is_string() && m.contains("keep") && m["keep"].is_boolean() &&
                        !m["keep"].get<bool>())
                        out.dropped[size_t(*c - 1)].insert(shown_name(m["mark"].get<std::string>()));
            for (const auto &b : a["pieces"]) {
                if (!b.is_object() || !b.contains("piece"))
                    continue;
                const auto k = as_int(b["piece"]);
                if (!k || *k < 1 || size_t(*k) > out.pieces[size_t(*c - 1)].size())
                    continue;
                PieceChoice &choice = out.pieces[size_t(*c - 1)][size_t(*k - 1)];
                if (b.contains("name") && b["name"].is_string())
                    choice.name = shown_name(b["name"].get<std::string>());
                const auto        f     = b.contains("filament") ? as_int(b["filament"]) : std::nullopt;
                const std::string color = f && *f == 0 && b.contains("color") ? read_hex_color(b["color"]) : std::string();
                if ((f && *f >= 1 && size_t(*f) <= filament_count) || !color.empty()) {
                    if (*k - 1 != closeups[size_t(*c - 1)].around) {
                        choice.filament = !color.empty() ? 0 : *f;
                        choice.color    = color;
                    } else
                        ++out.left_out;
                }
            }
        }
        return out;
    }
    return std::nullopt;
}


std::string question_key(const std::string &who, const std::string &prompt, const std::vector<std::string> &images)
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (ctx == nullptr)
        return {};
    // Each piece with its length first, so that no two different questions hash the same bytes.
    auto piece = [&](const std::string &bytes) {
        const uint64_t size = bytes.size();
        unsigned char  len[8];
        for (int i = 0; i < 8; ++i)
            len[i] = (unsigned char)(size >> (8 * i));
        return EVP_DigestUpdate(ctx, len, sizeof(len)) == 1 && EVP_DigestUpdate(ctx, bytes.data(), bytes.size()) == 1;
    };
    bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 && piece("nia-autopaint-question-1") && piece(who) && piece(prompt) &&
              piece(std::to_string(images.size()));
    for (const std::string &image : images)
        ok = ok && piece(image);
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int  length = 0;
    ok                   = ok && EVP_DigestFinal_ex(ctx, digest, &length) == 1 && length == 32;
    EVP_MD_CTX_free(ctx);
    if (!ok)
        return {};
    static const char *hex = "0123456789abcdef";
    std::string        out;
    for (unsigned int i = 0; i < length; ++i) {
        out += hex[digest[i] >> 4];
        out += hex[digest[i] & 15];
    }
    return out;
}

namespace {
// A key is the 64 lowercase hex digits question_key() gives, nothing else: it names a file.
bool is_question_key(const std::string &key)
{
    return key.size() == 64 && std::all_of(key.begin(), key.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
} // namespace

std::optional<std::string> stored_answer(const std::string &dir, const std::string &key)
{
    if (dir.empty() || !is_question_key(key))
        return std::nullopt;
    boost::nowide::ifstream in((boost::filesystem::path(dir) / (key + ".txt")).string(), std::ios::binary);
    if (!in)
        return std::nullopt;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad() || text.empty())
        return std::nullopt;
    return text;
}

bool store_answer(const std::string &dir, const std::string &key, const std::string &answer)
{
    if (dir.empty() || !is_question_key(key) || answer.empty())
        return false;
    boost::system::error_code ec;
    const boost::filesystem::path folder(dir);
    boost::filesystem::create_directories(folder, ec);
    if (ec)
        return false;
    const boost::filesystem::path file = folder / (key + ".txt"), part = folder / (key + ".part");
    {
        boost::nowide::ofstream out(part.string(), std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out.write(answer.data(), std::streamsize(answer.size()));
        out.close();
        if (!out) {
            boost::filesystem::remove(part, ec);
            return false;
        }
    }
    boost::filesystem::rename(part, file, ec);
    if (ec) {
        boost::filesystem::remove(part, ec);
        return false;
    }
    return true;
}

}} // namespace Slic3r::SemanticPaint
