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
    /// For each object with a colour of its own (object index first): the filament number it used to be given
    /// with nobody asked, by the order of the file's colour groups. For a caller that has nobody to ask.
    std::vector<std::pair<int, int>> filaments_by_order;

    bool empty() const { return parts.empty() || colours.empty(); }
    /// The index of *colour* among colours, added when it is new. -1 when the text is not a colour.
    int index_of(const std::string &colour);
    /// For each colour, where the file uses it.
    std::vector<Use> uses() const;
    /// To be called with the model as read, right before Model::convert_multipart_object() makes its objects one
    /// object: every part then follows that object's parts, once for each place its object was put.
    void objects_become_one(const Model &as_read);
};

/// "#RRGGBB" in upper case from "#rrggbb" or "#rrggbbaa"; empty when the text is neither.
std::string normalized_colour(const std::string &colour);

/// The filament whose colour is nearest to *colour*: an index into *filament_colours*, -1 when there is none to
/// compare with. Colours that are not colours are passed over.
int nearest_filament(const std::string &colour, const std::vector<std::string> &filament_colours);

/// Gives each part the filament of its colour, and paints the triangles that have a colour of their own.
/// *filament_of_colour* holds for each colour a filament number counted from 1, or 0 to leave that colour alone.
/// A part whose triangles are coloured gets the filament most of them have, and paint on the others. A part whose
/// mesh no longer has the triangles the colours were read for is left as it is. Returns the parts changed.
int apply_imported_colours(Model &model, const ImportedColours &colours, const std::vector<int> &filament_of_colour);

/// Gives each object the filament number of its colour group's place in the file, as the reader did before colours
/// were handed over. Triangle colours are left alone. For the command line, where nobody can be shown the colours.
/// Returns the objects changed.
int apply_imported_colours_by_order(Model &model, const ImportedColours &colours);

} // namespace Slic3r
