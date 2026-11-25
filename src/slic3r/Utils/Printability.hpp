#pragma once

#include <string>
#include <vector>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/TriangleMesh.hpp"

// Likely printing problems read from the model's shape before it is sliced: overhangs, bridges, walls thinner than
// two lines, a small contact with the bed for the part's height, and parts too close, off the bed or too tall. These
// are estimates from the shape alone, not a prediction of how the print will turn out.
namespace Slic3r { namespace Printability {

enum class Kind { Overhang, Bridge, ThinWall, Adhesion, TooClose, OffBed, TooTall };

struct Finding
{
    Kind        kind;
    size_t      object = 0;  // index into the objects given
    double      amount = 0.; // mm² of surface for Overhang, Bridge and ThinWall; mm² of contact for Adhesion; mm otherwise
    double      other  = 0.; // ThinWall: the thinnest wall found, mm; Adhesion: the part's height, mm; TooClose: the other object
};

struct Object
{
    std::string           name;
    indexed_triangle_set  mesh; // as placed on the plate, in mm
};

struct Limits
{
    BoundingBoxf bed;            // the printable area
    double       height = 0.;    // the printable height
    double       nozzle = 0.4;
    double       overhang_deg = 45.; // from vertical: a surface leaning further out than this needs support
    double       gap = 2.;       // objects closer than this, mm
};

std::vector<Finding> check(const std::vector<Object> &objects, const Limits &limits);

}} // namespace Slic3r::Printability
