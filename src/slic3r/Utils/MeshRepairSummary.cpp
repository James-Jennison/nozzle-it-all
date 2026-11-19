#include "MeshRepairSummary.hpp"

#include <cmath>
#include <cstdio>

#include "slic3r/GUI/I18N.hpp"

namespace Slic3r {

namespace {

std::string count(long long n) { return std::to_string(n); }

std::string fixed(double v, int decimals)
{
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, v);
    return buffer;
}

std::string volume(float v) { return v < 0.f ? std::string("-") : fixed(double(v), 2) + " mm³"; }

std::string size(const stl_vertex& s) { return fixed(double(s.x()), 2) + " x " + fixed(double(s.y()), 2) + " x " + fixed(double(s.z()), 2) + " mm"; }

MeshRepairRow row(const char* what, std::string before, std::string after)
{
    MeshRepairRow r;
    r.what    = what;
    r.changed = before != after;
    r.before  = std::move(before);
    r.after   = std::move(after);
    return r;
}

} // namespace

MeshRepairSummary summarize_mesh_repair(const std::string& name, const TriangleMeshStats& before, const TriangleMeshStats& after)
{
    MeshRepairSummary summary;
    summary.name = name;
    summary.rows = {
        row(L("Triangles"), count(before.number_of_facets), count(after.number_of_facets)),
        row(L("Separate shells"), count(before.number_of_parts), count(after.number_of_parts)),
        row(L("Open edges"), count(before.open_edges), count(after.open_edges)),
        row(L("Volume"), volume(before.volume), volume(after.volume)),
        row(L("Size"), size(before.size), size(after.size)),
    };
    for (const MeshRepairRow& r : summary.rows)
        summary.changed = summary.changed || r.changed;
    return summary;
}

double binary_stl_megabytes(size_t triangles) { return (84. + 50. * double(triangles)) / 1e6; }

} // namespace Slic3r
