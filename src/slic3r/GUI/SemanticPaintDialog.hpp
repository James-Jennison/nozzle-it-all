#pragma once

#include <cstddef>
#include <string>

namespace Slic3r {
namespace GUI {

// True when exactly one object is selected.
bool can_run_semantic_paint();

// "AI auto-paint": opens the tool's panel beside the plate (GLGizmoAiPaint), which holds every step: the hint, the
// exact pictures and text before anything is sent, and the answer as a draft on the object.
void run_semantic_paint();

// AI auto-paint on one object, chosen here, with its description box filled in (a model just made from that
// description). Nothing is sent: the tool opens at its first step. False when the tool could not be opened on it.
bool run_semantic_paint_on(size_t object_idx, const std::string &hint);

} // namespace GUI
} // namespace Slic3r
