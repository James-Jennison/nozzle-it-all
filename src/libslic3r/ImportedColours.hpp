#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

class Model;

/// The colours a file from another program carried for its objects and triangles (a 3MF's colour groups and base
/// materials). The loader keeps them here and turns none of them into a filament or into paint: that is done by
/// apply_imported_colours(), after a person has seen which filament each colour would get.
struct ImportedColours
{
    struct Part
    {
        int object_idx = -1;
        int volume_idx = -1;
        /// The colour of the whole part, an index into colours; -1 when the file gives it none.
        int colour = -1;
        /// One entry per triangle of the part's mesh, an index into colours or -1 for "as the part". Empty when
        /// no triangle has a colour of its own.
        std::vector<int> face_colours;
    };

    struct Use
    {
        int    parts = 0; ///< parts that have this colour as a whole
        size_t faces = 0; ///< triangles that have it on their own
    };

    std::vector<std::string> colours; ///< "#RRGGBB", upper case, each once, in the order met
    std::vector<Part>        parts;
    /// For each object with a colour of its own (object index first): the filament number the reader gave it, with
    /// nobody asked, by the order of the file's colour groups. The objects arrive with that number set, as they
    /// always did; a caller that shows the colours first takes it back with take_back_filaments_by_order().
    std::vector<std::pair<int, int>> filaments_by_order;

    bool empty() const { return parts.empty() || colours.empty(); }
    /// The index of *colour* among colours, added when it is new. -1 when the text is not a colour.
    int index_of(const std::string &colour);
    /// For each colour, where the file uses it.
    std::vector<Use> uses() const;
    /// To be called with the model as read, right before Model::convert_multipart_object() makes its objects one
    /// object: every part then follows that object's parts, once for each place its object was put. Returns the
    /// number of parts the one object must then have; if it has another number, the colours no longer fit it.
    int objects_become_one(const Model &as_read);
};

/// "#RRGGBB" in upper case from "#rrggbb" or "#rrggbbaa"; empty when the text is neither.
std::string normalized_colour(const std::string &colour);

/// The filament whose colour is nearest to *colour*: an index into *filament_colours*, -1 when there is none to
/// compare with. Colours that are not colours are passed over.
int nearest_filament(const std::string &colour, const std::vector<std::string> &filament_colours);

/// Gives each part the filament of its colour, and paints the triangles that have a colour of their own.
/// *filament_of_colour* holds for each colour a filament number counted from 1, or 0 to leave that colour alone; a
/// number above *filament_count*, the project's number of filaments, leaves it alone too.
/// A part whose triangles are coloured gets the filament most of them have, and paint on the others. A part whose
/// mesh no longer has the triangles the colours were read for is left as it is. An object all of whose parts were
/// changed to one filament gets that filament itself. Returns the parts changed.
int apply_imported_colours(Model &model, const ImportedColours &colours, const std::vector<int> &filament_of_colour, int filament_count);

/// Takes back the filament numbers the reader gave objects by the order of the file's colour groups: every such
/// object that still has its number prints from filament 1 again, as an object without a number does. To be called
/// before the colours are shown, so that nothing is made of them unseen. Returns the objects changed.
int take_back_filaments_by_order(Model &model, ImportedColours &colours);

} // namespace Slic3r
