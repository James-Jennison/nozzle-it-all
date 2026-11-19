#ifndef slic3r_CutUtils_hpp_
#define slic3r_CutUtils_hpp_

#include "enum_bitmask.hpp"
#include "Point.hpp"
#include "Model.hpp"

#include <optional>
#include <vector>

namespace Slic3r {

using ModelObjectPtrs = std::vector<ModelObject*>;

// A connector hole reaches this far out of the cut face, so the face is open instead of covered by a coplanar skin.
inline constexpr double CONNECTOR_HOLE_OVERLAP = 0.05;

// What a connector's settings come to once the cut is made: the solid piece, the hole it goes into and the
// space left between the two. Lengths are in mm, measured the way the cut makes them (see apply_tolerance).
struct ConnectorFit
{
    double piece_width  = 0.; // across the plug or dowel where it is widest at rest (its base)
    double piece_length = 0.; // a plug's height above its cut face, or a dowel's whole length
    double hole_width   = 0.; // across the hole at the cut face
    double hole_depth   = 0.; // into the part from its cut face; a dowel has one such hole in each part
    double gap_side     = 0.; // between piece and hole wall, on each side
    double gap_end      = 0.; // between the piece's end and the bottom of a hole
    double bulge_width  = 0.; // snap only: across the bulge where it is widest, at half the snap's length; wider than the hole when it holds
    double tip_width    = 0.; // across the piece at its far end: half its width for a tapered plug and for a snap
    int    holes        = 1;  // 2 for a dowel
    bool   tapered      = false; // a plug that narrows to half its width at the tip; its hole narrows with it
};

// `connector` is one as the cut tool keeps it while it is being edited, before the cut doubles a dowel's
// length and moves a plug off the plane. `snap_bulge_proportion` is the tool's bulge setting, used for a snap.
// The shape (circle, triangle, square, hexagon) does not enter: Size is the width across the shape's corners for
// all of them, and the hole is the same shape made larger by the tolerance. The tool offers a dowel as a prism only.
ConnectorFit connector_fit(const CutConnector& connector, float snap_bulge_proportion = 0.f);

enum class ModelObjectCutAttribute : int { KeepUpper, KeepLower, KeepAsParts, FlipUpper, FlipLower, PlaceOnCutUpper, PlaceOnCutLower, CreateDowels, InvalidateCutInfo, KeepPaint };
using ModelObjectCutAttributes = enum_bitmask<ModelObjectCutAttribute>;
ENABLE_ENUM_BITMASK_OPERATORS(ModelObjectCutAttribute);


class Cut {

    Model                       m_model;
    int                         m_instance;
    const Transform3d           m_cut_matrix;
    ModelObjectCutAttributes    m_attributes;

    void post_process(ModelObject* object, ModelObjectPtrs& objects, bool keep, bool place_on_cut, bool flip);
    void post_process(ModelObject* upper_object, ModelObject* lower_object, ModelObjectPtrs& objects);
    void finalize(const ModelObjectPtrs& objects, const std::vector<std::optional<TriangleSelector::SavedPainting>>& saved_paintings);

public:

    Cut(const ModelObject* object, int instance, const Transform3d& cut_matrix, 
        ModelObjectCutAttributes attributes = ModelObjectCutAttribute::KeepUpper |
                                              ModelObjectCutAttribute::KeepLower |
                                              ModelObjectCutAttribute::KeepAsParts );
    ~Cut() { m_model.clear_objects(); }

    struct Groove
    {
        float depth{ 0.f };
        float width{ 0.f };
        float flaps_angle{ 0.f };
        float angle{ 0.f };
        float depth_init{ 0.f };
        float width_init{ 0.f };
        float flaps_angle_init{ 0.f };
        float angle_init{ 0.f };
        float depth_tolerance{ 0.1f };
        float width_tolerance{ 0.1f };
    };

    struct Part
    {
        bool selected;
        bool is_modifier;
    };

    const ModelObjectPtrs& perform_with_plane();
    const ModelObjectPtrs& perform_by_contour(const ModelObject* src_object, std::vector<Part> parts, int dowels_count);
    const ModelObjectPtrs& perform_with_groove(const Groove&      groove,
                                               const Transform3d& rotation_m,
                                               const int          groove_count,
                                               const float        groove_gap,
                                               const float        m_radius,
                                               bool               keep_as_parts = false);

    static float calculate_groove_width(const Cut::Groove& groove, const float m_radius);
    }; // namespace Cut

} // namespace Slic3r

#endif /* slic3r_CutUtils_hpp_ */
