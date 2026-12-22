#ifndef slic3r_PaintedPreview_hpp_
#define slic3r_PaintedPreview_hpp_

#include <string>
#include <vector>

#include "GCode/ThumbnailData.hpp"
#include "SemanticPaint.hpp"
#include "TriangleMesh.hpp"

namespace Slic3r {

class ModelObject;

// The painted model as it is predicted to print, drawn by the CPU: no graphics context is needed, so it works where the
// slicer runs without a screen (the command line, a build server) and a G-code file can still carry a picture for the
// printer's display. Flat-shaded and orthographic, so it is a picture of the colors and the shape, not the slicer's own
// render of the plate.
namespace PaintedPreview {

// The objects as one mesh in the plate's coordinates, each face in the color of the slot it is painted with (a face
// left alone in the color of its volume's own filament). *slot_colors* holds the project's filament colors, slot 1 first.
void collect(const std::vector<const ModelObject *> &objects, const std::vector<std::string> &slot_colors, indexed_triangle_set &its,
             std::vector<SemanticPaint::FaceColor> &colors);

// One picture of the objects (the isometric view) for each size asked, in the order a G-code thumbnail wants it: RGBA, the
// first row at the bottom, the background transparent when asked. An empty list when there is nothing to draw.
ThumbnailsList thumbnails(const std::vector<const ModelObject *> &objects, const std::vector<std::string> &slot_colors, const ThumbnailsParams &params);

} // namespace PaintedPreview
} // namespace Slic3r

#endif
