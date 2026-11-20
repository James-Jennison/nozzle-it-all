#ifndef slic3r_GLGizmoMeshBoolean_hpp_
#define slic3r_GLGizmoMeshBoolean_hpp_

#include "GLGizmoBase.hpp"
#include "GLGizmosCommon.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/ObjectID.hpp"
#include "libslic3r/Point.hpp"
#include <memory>
#include <optional>
#include <string>
#include <wx/event.h>
#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/GUI/GLModel.hpp"
#include <vector>

namespace Slic3r {

namespace GUI {

enum class MeshBooleanSelectingState {
    Undef,
    SelectSource,
    SelectTool,

};
enum class MeshBooleanOperation{
    Undef,
    Union,
    Difference,
    Intersection,
};
struct VolumeInfo {
    ModelVolume* mv{ nullptr };
    int volume_idx{-1};
    Transform3d trafo;
    void reset() {
        mv = nullptr;
        volume_idx = -1;
        trafo = Transform3d::Identity();
    };
    template<class Archive>
    void serialize(Archive& ar) {
        ar(volume_idx, trafo);
    }

    std::optional<TriangleSelector::SavedPainting> save_painting() const;
};
class GLGizmoMeshBoolean : public GLGizmoBase
{
public:
    GLGizmoMeshBoolean(GLCanvas3D& parent, const std::string& icon_filename, unsigned int sprite_id);
    ~GLGizmoMeshBoolean();

    void set_enable(bool enable) { m_enable = enable; }
    bool get_enable() { return m_enable; }
    MeshBooleanSelectingState get_selecting_state() { return m_selecting_state; }
    void set_src_volume(ModelVolume* mv) { 
        m_src.mv = mv;
        if (m_src.mv == m_tool.mv)
            m_tool.reset();
    }
    void set_tool_volume(ModelVolume* mv) { 
        m_tool.mv = mv;
        if (m_tool.mv == m_src.mv)
            m_src.reset();
    }

    bool gizmo_event(SLAGizmoEventType action, const Vec2d &mouse_position, bool shift_down, bool alt_down, bool control_down);

    /// <summary>
    /// Implement when want to process mouse events in gizmo
    /// Click, Right click, move, drag, ...
    /// </summary>
    /// <param name="mouse_event">Keep information about mouse click</param>
    /// <returns>Return True when use the information and don't want to
    /// propagate it otherwise False.</returns>
    bool on_mouse(const wxMouseEvent &mouse_event) override;

protected:
    virtual bool on_init() override;
    virtual std::string on_get_name() const override;
    virtual bool on_is_activable() const override;
    virtual void on_render() override;
    virtual void on_set_state() override;
    virtual CommonGizmosDataID on_get_requirements() const override;
    virtual void on_render_input_window(float x, float y, float bottom_limit) override;

    void on_load(cereal::BinaryInputArchive &ar) override;
    void on_save(cereal::BinaryOutputArchive &ar) const override;

private:
    bool m_enable{ false };
    MeshBooleanOperation m_operation_mode;
    MeshBooleanSelectingState m_selecting_state;
    bool m_diff_delete_input = false;
    bool m_inter_delete_input = false;
    VolumeInfo m_src;
    VolumeInfo m_tool;

    void generate_new_volume(bool delete_input, TriangleMesh& mesh_result, const std::vector<std::optional<TriangleSelector::SavedPainting>>& saved_paintings);

    // The result of an operation, worked out and shown in place of its two parts before it is kept. Nothing in
    // the model is changed while it is shown; Keep makes the change, Discard and every change of the choice of
    // parts or of operation drop it.
    struct Preview
    {
        TriangleMesh         mesh;      // in the object's own coordinates, as it would be added to the object
        MeshBooleanOperation operation{ MeshBooleanOperation::Undef };
        // What it was worked out from, by identity and by value, so that it can be held against the model as
        // the model is now: the object and the two parts by their ids, the parts' places in the object and
        // their matrices, and the two meshes themselves (shared with the parts: ModelVolume holds its mesh as a
        // shared pointer to a const TriangleMesh and every set_mesh() makes a new one, so a part whose mesh is
        // changed has another, and one held here cannot be freed and its address used again). No pointer into
        // the model is kept.
        ObjectID             object_id, src_id, tool_id;
        int                  src_idx{ -1 }, tool_idx{ -1 };
        Transform3d          src_matrix{ Transform3d::Identity() }, tool_matrix{ Transform3d::Identity() };
        std::shared_ptr<const TriangleMesh> src_mesh, tool_mesh;
        // The instance of that object whose two parts were hidden for it; the object is found again by its id.
        int                  instance{ -1 };
        size_t               triangles{ 0 }, src_triangles{ 0 }, tool_triangles{ 0 };
        double               volume{ 0. }, src_volume{ 0. }, tool_volume{ 0. };
    };
    std::optional<Preview> m_preview;
    GLModel                m_preview_model;

    // Whether the preview shown still belongs to the model as it is now and to what is chosen in the tool.
    bool preview_is_current() const;
    void make_preview();
    void keep_preview();
    void discard_preview();
    void render_preview();
};

} // namespace GUI
} // namespace Slic3r

#endif // slic3r_GLGizmoMeshBoolean_hpp_