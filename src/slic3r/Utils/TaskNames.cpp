#include "TaskNames.hpp"

#include <vector>

// Marked for translation here, translated where shown.
#ifndef L
#define L(s) s
#endif

namespace Slic3r { namespace TaskNames {

const std::vector<Task> &tasks()
{
    // TRN Everyday names of tasks in the Speed Dial; the technical setting names are shown beside them.
    static const std::vector<Task> list = {
        {"corners_lifting", L("Stop corners lifting"), L("A brim around the first layer holds the corners of a part down on the bed."),
         {{"brim_type", 'p'}, {"brim_width", 'p'}}, nullptr},
        {"add_hole", L("Add a hole"), L("Adds a cylinder to the selected object that is cut out of it; move and size it where the hole goes."), {},
         "negative_cylinder"},
        {"hide_seam", L("Hide the seam"), L("Where each layer starts and ends: aligned, at the back, at the nearest point or scattered."),
         {{"seam_position", 'p'}}, nullptr},
        {"stronger", L("Make it stronger"), L("More walls and denser infill make a part stronger and heavier."),
         {{"wall_loops", 'p'}, {"sparse_infill_density", 'p'}}, nullptr},
        {"less_inside", L("Use less filament inside"), L("Less infill inside saves filament and time; the outside stays the same."),
         {{"sparse_infill_density", 'p'}}, nullptr},
        {"stringing", L("Stop stringing"), L("Pulling the filament back before travel moves stops thin strings between parts."),
         {{"retraction_length", 'm'}}, nullptr},
        {"overhangs", L("Hold up overhangs"), L("Supports hold up parts of the model that would otherwise print in the air."),
         {{"enable_support", 'p'}, {"support_type", 'p'}}, nullptr},
        {"smooth_top", L("Smooth the top surface"), L("Ironing passes the hot nozzle over the top surface again to smooth it."),
         {{"ironing_type", 'p'}}, nullptr},
        {"one_at_a_time", L("Print objects one at a time"), L("Each object is printed to the top before the next starts, where the printer has room."),
         {{"print_sequence", 'p'}}, nullptr},
        {"finer_detail", L("Print finer detail"), L("Thinner layers show finer detail and take longer."), {{"layer_height", 'p'}}, nullptr},
        {"elephant_foot", L("Stop the first layer spreading out"), L("Shrinks the first layer a little so the bottom edge is not wider than the rest."),
         {{"elefant_foot_compensation", 'p'}}, nullptr},
        {"clean_colour_change", L("Clean colour changes"), L("A prime tower takes the purged filament at each colour change, away from the model."),
         {{"enable_prime_tower", 'p'}}, nullptr},
    };
    return list;
}

}} // namespace Slic3r::TaskNames
