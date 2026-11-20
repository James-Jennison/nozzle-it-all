#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "libslic3r/TriangleMesh.hpp"

// What a repair did to a mesh, as figures before and after, for the window that asks whether to keep it.
namespace Slic3r {

struct MeshRepairRow
{
    std::string what;            // untranslated, marked for translation: "Triangles", "Open edges", ...
    std::string before, after;   // the figure with its unit, formatted
    bool        changed = false; // the two differ
};

struct MeshRepairSummary
{
    std::string                name;
    std::vector<MeshRepairRow> rows;
    bool                       changed = false;          // any row differs
    bool                       painting_removed = false; // set by the caller
    size_t                     parts = 1;                // how many parts of the model the figures count together; set by the caller
};

// Triangles, separate shells, open edges, volume and size, from the statistics a mesh carries. A volume that is
// not known (negative) is shown as a dash.
MeshRepairSummary summarize_mesh_repair(const std::string& name, const TriangleMeshStats& before, const TriangleMeshStats& after);

// The size of a mesh of that many triangles saved as a binary STL file (an 84 byte head and 50 bytes for each
// triangle), in megabytes of a million bytes. The size a mesh takes in a project file differs with its packing.
double binary_stl_megabytes(size_t triangles);

} // namespace Slic3r
