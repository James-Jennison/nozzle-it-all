#include "GLGizmoMeshBoolean.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GLShader.hpp"
#include "slic3r/GUI/GLModel.hpp"
#include "slic3r/GUI/format.hpp"
#include "libslic3r/format.hpp"
#include <glad/gl.h>
#include <boost/log/trivial.hpp>
#include "slic3r/GUI/Shortcuts.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "libslic3r/MeshBoolean.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Camera.hpp"
#include "slic3r/GUI/NotificationManager.hpp"
#include <string>
#include "slic3r/GUI/Gizmos/GLGizmoBase.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosCommon.hpp"
#include "libslic3r/Point.hpp"
#include <vector>
#include "slic3r/GUI/GUI_App.hpp"
#include <cstddef>
#include <limits>
#include "libslic3r/BoundingBox.hpp"
#include "slic3r/GUI/3DScene.hpp"
#include "libslic3r/Color.hpp"
#include <optional>
#include "libslic3r/TriangleSelector.hpp"
#include <algorithm>
#include <imgui.h>
#include <cereal/archives/binary.hpp>
#include <utility>
#include "slic3r/GUI/ObjectDataViewModel.hpp"
#include <wx/dataview.h>
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include <imgui/imgui_internal.h>
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Geometry.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MeshUtils.hpp"
#include "slic3r/GUI/Selection.hpp"
namespace Slic3r {
namespace GUI {

static const std::string warning_text = _u8L("Unable to perform boolean operation on selected parts");

GLGizmoMeshBoolean::GLGizmoMeshBoolean(GLCanvas3D& parent, const std::string& icon_filename, unsigned int sprite_id)
    : GLGizmoBase(parent, icon_filename, sprite_id)
{
}

GLGizmoMeshBoolean::~GLGizmoMeshBoolean() 
{
}

bool GLGizmoMeshBoolean::gizmo_event(SLAGizmoEventType action, const Vec2d& mouse_position, bool shift_down, bool alt_down, bool control_down) 
{
    if (action == SLAGizmoEventType::LeftDown) {
        const ModelObject* mo = m_c->selection_info()->model_object();
        if (mo == nullptr)
            return true;
        const ModelInstance* mi = mo->instances[m_parent.get_selection().get_instance_idx()];
        std::vector<Transform3d> trafo_matrices;
        for (const ModelVolume* mv : mo->volumes) {
            trafo_matrices.emplace_back(mi->get_transformation().get_matrix() * mv->get_matrix());
        }

        const Camera& camera = wxGetApp().plater()->get_camera();
        Vec3f  normal = Vec3f::Zero();
        Vec3f  hit = Vec3f::Zero();
        size_t facet = 0;
        Vec3f  closest_hit = Vec3f::Zero();
        Vec3f  closest_normal = Vec3f::Zero();
        double closest_hit_squared_distance = std::numeric_limits<double>::max();
        int    closest_hit_mesh_id = -1;

        // Cast a ray on all meshes, pick the closest hit and save it for the respective mesh
        for (int mesh_id = 0; mesh_id < int(trafo_matrices.size()); ++mesh_id) {
            if (m_c->raycaster()->raycasters()[mesh_id] ->unproject_on_mesh(mouse_position, trafo_matrices[mesh_id], camera, hit, normal,
                m_c->object_clipper()->get_clipping_plane(), &facet)) {
                // Is this hit the closest to the camera so far?
                double hit_squared_distance = (camera.get_position() - trafo_matrices[mesh_id] * hit.cast<double>()).squaredNorm();
                if (hit_squared_distance < closest_hit_squared_distance) {
                    closest_hit_squared_distance = hit_squared_distance;
                    closest_hit_mesh_id = mesh_id;
                    closest_hit = hit;
                    closest_normal = normal;
                }
            }
        }

        if (closest_hit == Vec3f::Zero() && closest_normal == Vec3f::Zero())
            return true;

        if (get_selecting_state() == MeshBooleanSelectingState::SelectTool) {
            m_tool.trafo = mo->volumes[closest_hit_mesh_id]->get_matrix();
            m_tool.volume_idx = closest_hit_mesh_id;
            set_tool_volume(mo->volumes[closest_hit_mesh_id]);
            return true;
        }
        if (get_selecting_state() == MeshBooleanSelectingState::SelectSource) {
            m_src.trafo = mo->volumes[closest_hit_mesh_id]->get_matrix();
            m_src.volume_idx = closest_hit_mesh_id;
            set_src_volume(mo->volumes[closest_hit_mesh_id]);
            m_selecting_state = MeshBooleanSelectingState::SelectTool;
            return true;
        }
    }
    return true;
}

bool GLGizmoMeshBoolean::on_mouse(const wxMouseEvent &mouse_event)
{
    // wxCoord == int --> wx/types.h
    Vec2i32 mouse_coord(mouse_event.GetX(), mouse_event.GetY());
    Vec2d mouse_pos = mouse_coord.cast<double>();

    // when control is down we allow scene pan and rotation even when clicking
    // over some object
    bool control_down           = mouse_event.CmdDown();
    bool grabber_contains_mouse = (get_hover_id() != -1);
    if (mouse_event.LeftDown()) {
        if ((!control_down || grabber_contains_mouse) &&            
            gizmo_event(SLAGizmoEventType::LeftDown, mouse_pos, mouse_event.ShiftDown(), mouse_event.AltDown(), false))
            // the gizmo got the event and took some action, there is no need
            // to do anything more
            return true;
    }

    return false;
}

bool GLGizmoMeshBoolean::on_init()
{
    m_shortcut = Shortcut::GizmoMeshBoolean;
    return true;
}

std::string GLGizmoMeshBoolean::on_get_name() const
{
    return _u8L("Mesh Boolean");
}

bool GLGizmoMeshBoolean::on_is_activable() const
{
    return m_parent.get_selection().is_single_full_instance() && m_parent.get_selection().get_volume_idxs().size() > 1;
}

void GLGizmoMeshBoolean::on_render()
{
    if (m_parent.get_selection().get_object_idx() < 0)
        return;
    static ModelObject* last_mo = nullptr;
    ModelObject* curr_mo = m_parent.get_selection().get_model()->objects[m_parent.get_selection().get_object_idx()];
    if (last_mo != curr_mo) {
        last_mo = curr_mo;
        discard_preview();
        m_src.reset();
        m_tool.reset();
        m_operation_mode = MeshBooleanOperation::Union;
        m_selecting_state = MeshBooleanSelectingState::SelectSource;
        return;
    }

    BoundingBoxf3 src_bb;
    BoundingBoxf3 tool_bb;
    const ModelObject* mo = m_c->selection_info()->model_object();
    const ModelInstance* mi = mo->instances[m_parent.get_selection().get_instance_idx()];
    const Selection& selection = m_parent.get_selection();
    const Selection::IndicesList& idxs = selection.get_volume_idxs();
    for (unsigned int i : idxs) {
        const GLVolume* volume = selection.get_volume(i);
        if(volume->volume_idx() == m_src.volume_idx) {
            src_bb = volume->transformed_convex_hull_bounding_box();
        }
        if (volume->volume_idx() == m_tool.volume_idx) {
            tool_bb = volume->transformed_convex_hull_bounding_box();
        }
    }

    ColorRGB src_color = { 1.0f, 1.0f, 1.0f };
    ColorRGB tool_color = {0.0f, 150.0f / 255.0f, 136.0f / 255.0f};
    m_parent.get_selection().render_bounding_box(src_bb, src_color, m_parent.get_scale());
    m_parent.get_selection().render_bounding_box(tool_bb, tool_color, m_parent.get_scale());
    if (m_preview && !preview_is_current())
        discard_preview();
    render_preview();
}

void GLGizmoMeshBoolean::on_set_state()
{
    if (m_state == EState::On) {
        discard_preview();
        m_src.reset();
        m_tool.reset();
        bool m_diff_delete_input = false;
        bool m_inter_delete_input = false;
        m_operation_mode = MeshBooleanOperation::Union;
        m_selecting_state = MeshBooleanSelectingState::SelectSource;
    }
    else if (m_state == EState::Off) {
        discard_preview();
        m_src.reset();
        m_tool.reset();
        bool m_diff_delete_input = false;
        bool m_inter_delete_input = false;
        m_operation_mode = MeshBooleanOperation::Undef;
        m_selecting_state = MeshBooleanSelectingState::Undef;
        wxGetApp().notification_manager()->close_plater_warning_notification(warning_text);
    }
}

CommonGizmosDataID GLGizmoMeshBoolean::on_get_requirements() const
{
    if (m_c && m_c->raycaster_ptr()) {
        m_c->raycaster_ptr()->set_only_support_model_part_flag(false);
    }
    return CommonGizmosDataID(
        int(CommonGizmosDataID::SelectionInfo)
        | int(CommonGizmosDataID::InstancesHider)
        | int(CommonGizmosDataID::Raycaster)
        | int(CommonGizmosDataID::ObjectClipper));
}

std::optional<TriangleSelector::SavedPainting> VolumeInfo::save_painting() const
{
    if (wxGetApp().app_config->get_bool("keep_painting")) {
        std::optional<TriangleSelector::SavedPainting> saved_painting = mv->save_painting();
        if (saved_painting) {
            saved_painting->mesh.transform(trafo);
        }
        return saved_painting;
    }

    return {};
}

void GLGizmoMeshBoolean::on_render_input_window(float x, float y, float bottom_limit)
{
    y = std::min(y, bottom_limit - ImGui::GetWindowHeight());

    static float last_y = 0.0f;
    static float last_w = 0.0f;

    const float currt_scale = m_parent.get_scale();
    ImGuiWrapper::push_toolbar_style(currt_scale);
    GizmoImguiSetNextWIndowPos(x, y, ImGuiCond_Always, 0.0f, 0.0f);
    GizmoImguiBegin("MeshBoolean", ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

    const int max_tab_length = 2 * ImGui::GetStyle().FramePadding.x + std::max(ImGui::CalcTextSize(_u8L("Union").c_str()).x,
        std::max(ImGui::CalcTextSize(_u8L("Difference").c_str()).x, ImGui::CalcTextSize(_u8L("Intersection").c_str()).x));
    const int max_cap_length = ImGui::GetStyle().WindowPadding.x + ImGui::GetStyle().ItemSpacing.x +
                               std::max({ImGui::CalcTextSize(_u8L("Source Volume").c_str()).x,
                                         ImGui::CalcTextSize(_u8L("Tool Volume").c_str()).x,
                                         ImGui::CalcTextSize(_u8L("Subtract from").c_str()).x,
                                         ImGui::CalcTextSize(_u8L("Subtract with").c_str()).x});

    const int select_btn_length = 2 * ImGui::GetStyle().FramePadding.x + std::max(ImGui::CalcTextSize(_u8L("1 selected").c_str()).x, ImGui::CalcTextSize(_u8L("Select").c_str()).x);

    auto selectable = [](const std::string& label, bool selected, const ImVec2& size_arg) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0,0 });

        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImVec2 label_size = ImGui::CalcTextSize(label.c_str(), NULL, true);
        ImVec2 pos = window->DC.CursorPos;
        ImVec2 size = ImGui::CalcItemSize(size_arg, label_size.x + ImGui::GetStyle().FramePadding.x * 2.0f, label_size.y + ImGui::GetStyle().FramePadding.y * 2.0f);
        bool hovered = ImGui::IsMouseHoveringRect(pos, pos + size);

        if (selected || hovered) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, { 0, 150.0f / 255.0f, 136.0f / 255.0f, 1.0f });
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, { 0, 150.0f / 255.0f, 136.0f / 255.0f, 1.0f });
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, { 0, 150.0f / 255.0f, 136.0f / 255.0f, 1.0f });
        }
        else {
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, { 0, 150.0f / 255.0f, 136.0f / 255.0f, 1.0f });
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, { 0, 150.0f / 255.0f, 136.0f / 255.0f, 1.0f });
        }

        bool res = ImGui::Button(label.c_str(), size_arg);

        if (selected || hovered) {
            ImGui::PopStyleColor(4);
        }
        else {
            ImGui::PopStyleColor(2);
        }

        ImGui::PopStyleVar(1);
        return res;
    };

    auto operate_button = [this](const wxString &label, bool enable) {
        if (!enable) {
            ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
            if (m_is_dark_mode) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(39.0f / 255.0f, 39.0f / 255.0f, 39.0f / 255.0f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(108.0f / 255.0f, 108.0f / 255.0f, 108.0f / 255.0f, 1.0f));
            }
            else {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(230.0f / 255.0f, 230.0f / 255.0f, 230.0f / 255.0f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(163.0f / 255.0f, 163.0f / 255.0f, 163.0f / 255.0f, 1.0f));
            }
        }

        bool res = m_imgui->button(label.c_str());

        if (!enable) {
            ImGui::PopItemFlag();
            ImGui::PopStyleColor(2);
        }
        return res;
    };

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
    if (selectable(_u8L("Union"), m_operation_mode == MeshBooleanOperation::Union, ImVec2(max_tab_length, 0.0f))) {
        m_operation_mode = MeshBooleanOperation::Union;
    }
    ImGui::SameLine(0, 0);
    if (selectable(_u8L("Difference"), m_operation_mode == MeshBooleanOperation::Difference, ImVec2(max_tab_length, 0.0f))) {
        m_operation_mode = MeshBooleanOperation::Difference;
    }
    ImGui::SameLine(0, 0);
    if (selectable(_u8L("Intersection"), m_operation_mode == MeshBooleanOperation::Intersection, ImVec2(max_tab_length, 0.0f))) {
        m_operation_mode = MeshBooleanOperation::Intersection;
    }
    ImGui::PopStyleVar();

    ImGui::AlignTextToFramePadding();
    std::string cap_str1 = m_operation_mode != MeshBooleanOperation::Difference ? _u8L("Part 1") : _u8L("Subtract from");
    m_imgui->text(cap_str1);
    ImGui::SameLine(max_cap_length);
    // TRN Mesh Boolean button label once one volume is picked.
    std::string select_src_str = m_src.mv ? _u8L("1 selected") : _u8L("Select");
    select_src_str += "##select_source_volume";
    ImGui::PushItemWidth(select_btn_length);
    if (selectable(select_src_str, m_selecting_state == MeshBooleanSelectingState::SelectSource, ImVec2(select_btn_length, 0)))
        m_selecting_state = MeshBooleanSelectingState::SelectSource;
    ImGui::PopItemWidth();
    if (m_src.mv) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_src.mv->name);

        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 });
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushStyleColor(ImGuiCol_Border, { 0, 0, 0, 0 });
        if (ImGui::Button((into_u8(ImGui::TextSearchCloseIcon) + "##src").c_str(), {18, 18}))
        {
            m_src.reset();
        }
        ImGui::PopStyleColor(5);
    }

    ImGui::AlignTextToFramePadding();
    std::string cap_str2 = m_operation_mode != MeshBooleanOperation::Difference ? _u8L("Part 2") : _u8L("Subtract with");
    m_imgui->text(cap_str2);
    ImGui::SameLine(max_cap_length);
    std::string select_tool_str = m_tool.mv ? _u8L("1 selected") : _u8L("Select");
    select_tool_str += "##select_tool_volume";
    ImGui::PushItemWidth(select_btn_length);
    if (selectable(select_tool_str, m_selecting_state == MeshBooleanSelectingState::SelectTool, ImVec2(select_btn_length, 0)))
        m_selecting_state = MeshBooleanSelectingState::SelectTool;
    ImGui::PopItemWidth();
    if (m_tool.mv) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        m_imgui->text(m_tool.mv->name);

        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, { 0, 0, 0, 0 });
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushStyleColor(ImGuiCol_Border, { 0, 0, 0, 0 });
        if (ImGui::Button((into_u8(ImGui::TextSearchCloseIcon) + "tool").c_str(), {18, 18}))
        {
            m_tool.reset();
        }
        ImGui::PopStyleColor(5);
    }

    bool enable_button = m_src.mv && m_tool.mv;
    // A preview belongs to the parts, as they are and where they are, and to the operation it was worked out for.
    if (m_preview && !preview_is_current())
        discard_preview();

    if (m_operation_mode == MeshBooleanOperation::Difference)
        m_imgui->bbl_checkbox(_L("Delete input"), m_diff_delete_input);
    else if (m_operation_mode == MeshBooleanOperation::Intersection)
        m_imgui->bbl_checkbox(_L("Delete input"), m_inter_delete_input);

    if (!m_preview) {
        // The operation is worked out and shown first; the model is changed only by Keep.
        if (operate_button(_L("Preview") + "##btn", enable_button))
            make_preview();
    } else {
        ImGui::Separator();
        const float wrap_at = ImGui::GetCursorPosX() + std::max(float(max_cap_length + select_btn_length) * 2.f, 320.f * currt_scale);
        ImGui::PushTextWrapPos(wrap_at);
        const auto number = [](double v) { return Slic3r::format("%1$.2f", v); };
        m_imgui->text_colored(ImGuiWrapper::COL_ORANGE_LIGHT, _L("Preview"));
        ImGui::TextUnformatted(_u8L("The result is shown in place of the two parts. Nothing is changed until you keep it.").c_str());
        ImGui::TextUnformatted(GUI::format(_u8L("Result: %1% triangles, %2% mm³"), m_preview->triangles, number(m_preview->volume)).c_str());
        ImGui::TextUnformatted(GUI::format(_u8L("Part 1: %1% triangles, %2% mm³"), m_preview->src_triangles, number(m_preview->src_volume)).c_str());
        ImGui::TextUnformatted(GUI::format(_u8L("Part 2: %1% triangles, %2% mm³"), m_preview->tool_triangles, number(m_preview->tool_volume)).c_str());
        const bool tool_goes = m_preview->operation == MeshBooleanOperation::Union ||
                               (m_preview->operation == MeshBooleanOperation::Difference ? m_diff_delete_input : m_inter_delete_input);
        ImGui::TextUnformatted((tool_goes ? _u8L("Kept, the result takes the place of both parts.")
                                          : _u8L("Kept, the result takes the place of part 1; part 2 stays as it is.")).c_str());
        ImGui::PopTextWrapPos();
        if (m_imgui->button((_L("Keep") + "##keep_preview").c_str()))
            keep_preview();
        ImGui::SameLine();
        if (m_preview && m_imgui->button((_L("Discard") + "##discard_preview").c_str())) {
            BOOST_LOG_TRIVIAL(info) << "boolean preview: discarded";
            discard_preview();
        }
    }

    float win_w = ImGui::GetWindowWidth();
    if (last_w != win_w || last_y != y) {
        // ask canvas for another frame to render the window in the correct position
        m_imgui->set_requires_extra_frame();
        m_parent.set_as_dirty();
        m_parent.request_extra_frame();
        if (last_w != win_w)
            last_w = win_w;
        if (last_y != y)
            last_y = y;
    }

    GizmoImguiEnd();
    ImGuiWrapper::pop_toolbar_style();
}

void GLGizmoMeshBoolean::on_load(cereal::BinaryInputArchive &ar)
{
    discard_preview(); // Undo or Redo with the tool open: the parts it was worked out from may be others now
    ar(m_enable, m_operation_mode, m_selecting_state, m_diff_delete_input, m_inter_delete_input, m_src, m_tool);
    ModelObject *curr_model_object = m_c->selection_info() ? m_c->selection_info()->model_object() : nullptr;
    m_src.mv = curr_model_object == nullptr ? nullptr : m_src.volume_idx < 0 ? nullptr : curr_model_object->volumes[m_src.volume_idx];
    m_tool.mv = curr_model_object == nullptr ? nullptr : m_tool.volume_idx < 0 ? nullptr : curr_model_object->volumes[m_tool.volume_idx];
}

void GLGizmoMeshBoolean::on_save(cereal::BinaryOutputArchive &ar) const
{
    ar(m_enable, m_operation_mode, m_selecting_state, m_diff_delete_input, m_inter_delete_input, m_src, m_tool);
}

bool GLGizmoMeshBoolean::preview_is_current() const
{
    if (!m_preview || m_preview->operation != m_operation_mode || m_c == nullptr || m_c->selection_info() == nullptr)
        return false;
    const ModelObject* mo = m_c->selection_info()->model_object();
    if (mo == nullptr || mo->id() != m_preview->object_id || m_c->selection_info()->get_active_instance() != m_preview->instance)
        return false;
    // Each part is looked up in the object as it is now; what the tool remembers of it is only compared.
    const auto same_part = [mo](const VolumeInfo& chosen, int idx, const ObjectID& id, const Transform3d& matrix, const std::shared_ptr<const TriangleMesh>& mesh) {
        if (chosen.volume_idx != idx || idx < 0 || idx >= int(mo->volumes.size()))
            return false;
        const ModelVolume* mv = mo->volumes[idx];
        return mv == chosen.mv && mv->id() == id && mv->get_matrix().isApprox(matrix) && chosen.trafo.isApprox(matrix) && mv->mesh_ptr() == mesh;
    };
    return same_part(m_src, m_preview->src_idx, m_preview->src_id, m_preview->src_matrix, m_preview->src_mesh) &&
           same_part(m_tool, m_preview->tool_idx, m_preview->tool_id, m_preview->tool_matrix, m_preview->tool_mesh);
}

void GLGizmoMeshBoolean::make_preview()
{
    discard_preview();
    if (m_src.mv == nullptr || m_tool.mv == nullptr || m_c == nullptr || m_c->selection_info() == nullptr)
        return;
    const char* operation = m_operation_mode == MeshBooleanOperation::Union ? "UNION" :
                            m_operation_mode == MeshBooleanOperation::Difference ? "A_NOT_B" :
                            m_operation_mode == MeshBooleanOperation::Intersection ? "INTERSECTION" : nullptr;
    if (operation == nullptr)
        return;

    // The two parts as the object has them now. A part that is no longer where the tool remembers it (deleted,
    // or the parts put in another order) is not followed: the choice is dropped and has to be made again.
    ModelObject* mo = m_c->selection_info()->model_object();
    const auto live = [mo](const VolumeInfo& chosen) {
        return mo != nullptr && chosen.volume_idx >= 0 && chosen.volume_idx < int(mo->volumes.size()) && mo->volumes[chosen.volume_idx] == chosen.mv;
    };
    if (!live(m_src) || !live(m_tool) || m_src.volume_idx == m_tool.volume_idx) {
        m_src.reset();
        m_tool.reset();
        m_selecting_state = MeshBooleanSelectingState::SelectSource;
        return;
    }
    // Where the parts are now, which may be elsewhere than when they were picked.
    m_src.trafo  = m_src.mv->get_matrix();
    m_tool.trafo = m_tool.mv->get_matrix();

    TriangleMesh src_mesh = m_src.mv->mesh();
    src_mesh.transform(m_src.trafo);
    TriangleMesh tool_mesh = m_tool.mv->mesh();
    tool_mesh.transform(m_tool.trafo);
    std::vector<TriangleMesh> results;
    Slic3r::MeshBoolean::mcut::make_boolean(src_mesh, tool_mesh, results, operation);
    if (results.empty() || results.front().empty()) {
        wxGetApp().notification_manager()->push_plater_warning_notification(warning_text);
        return;
    }
    wxGetApp().notification_manager()->close_plater_warning_notification(warning_text);

    Preview preview;
    preview.operation      = m_operation_mode;
    preview.object_id      = mo->id();
    preview.src_id         = m_src.mv->id();
    preview.tool_id        = m_tool.mv->id();
    preview.src_idx        = m_src.volume_idx;
    preview.tool_idx       = m_tool.volume_idx;
    preview.src_matrix     = m_src.trafo;
    preview.tool_matrix    = m_tool.trafo;
    preview.src_mesh       = m_src.mv->mesh_ptr();
    preview.tool_mesh      = m_tool.mv->mesh_ptr();
    preview.instance       = m_c->selection_info()->get_active_instance();
    preview.src_triangles  = src_mesh.its.indices.size();
    preview.tool_triangles = tool_mesh.its.indices.size();
    preview.src_volume     = src_mesh.volume();
    preview.tool_volume    = tool_mesh.volume();
    preview.mesh           = std::move(results.front());
    preview.triangles      = preview.mesh.its.indices.size();
    preview.volume         = preview.mesh.volume();
    m_preview              = std::move(preview);

    m_preview_model.reset();
    m_preview_model.init_from(m_preview->mesh.its);
    // In the colour of the part it will take the place of.
    const Selection& selection = m_parent.get_selection();
    for (unsigned int i : selection.get_volume_idxs())
        if (const GLVolume* volume = selection.get_volume(i); volume->volume_idx() == m_src.volume_idx)
            m_preview_model.set_color(volume->color);

    // The two parts step aside for it.
    m_parent.toggle_model_objects_visibility(false, mo, m_preview->instance, m_src.mv);
    m_parent.toggle_model_objects_visibility(false, mo, m_preview->instance, m_tool.mv);

    // The figures shown, once for each preview, in a fixed form that is not translated.
    const std::string figures = Slic3r::format("boolean preview: %1% result %2% triangles %3$.3f mm3; part 1 %4% triangles %5$.3f mm3; part 2 %6% triangles %7$.3f mm3",
        operation, m_preview->triangles, m_preview->volume, m_preview->src_triangles, m_preview->src_volume, m_preview->tool_triangles, m_preview->tool_volume);
    BOOST_LOG_TRIVIAL(info) << figures;
    m_parent.set_as_dirty();
}

void GLGizmoMeshBoolean::discard_preview()
{
    if (!m_preview)
        return;
    // Its two parts are shown again only where the tool still shows that instance: when the object it was made
    // in is still the selected one and that instance of it the active one. The tool keeps every part of the
    // active instance shown and all else hidden (InstancesHider::on_update); when the selection has gone
    // elsewhere that has been done already, and showing the old instance here would undo it. The object is
    // taken from the model as it is now, by the selection's index, and held against the id noted.
    const ObjectID object_id = m_preview->object_id;
    const int      instance  = m_preview->instance;
    m_preview.reset();
    m_preview_model.reset();
    const Selection& selection = m_parent.get_selection();
    if (const Model* model = selection.get_model(); model != nullptr) {
        const int object_idx = selection.get_object_idx();
        if (object_idx >= 0 && object_idx < int(model->objects.size()) && model->objects[object_idx]->id() == object_id && selection.get_instance_idx() == instance)
            m_parent.toggle_model_objects_visibility(true, model->objects[object_idx], instance);
    }
    m_parent.set_as_dirty();
}

void GLGizmoMeshBoolean::keep_preview()
{
    // Kept only if it is still the preview of these parts, as they are and where they are, in this object.
    if (!preview_is_current()) {
        if (m_preview)
            BOOST_LOG_TRIVIAL(info) << "boolean preview: not kept, the model has changed since it was worked out";
        discard_preview();
        return;
    }
    TriangleMesh mesh = std::move(m_preview->mesh);
    const MeshBooleanOperation operation = m_preview->operation;
    discard_preview(); // the parts are shown again before the model is changed

    // Paint is kept from both parts for a union and an intersection, from part 1 for a difference.
    std::vector<std::optional<TriangleSelector::SavedPainting>> saved_paintings{m_src.save_painting()};
    if (operation != MeshBooleanOperation::Difference)
        saved_paintings.push_back(m_tool.save_painting());
    const bool delete_input = operation == MeshBooleanOperation::Union ||
                              (operation == MeshBooleanOperation::Difference ? m_diff_delete_input : m_inter_delete_input);
    BOOST_LOG_TRIVIAL(info) << "boolean preview: kept";
    generate_new_volume(delete_input, mesh, saved_paintings);
}

void GLGizmoMeshBoolean::render_preview()
{
    if (!m_preview || !m_preview_model.is_initialized())
        return;
    // The result is in the object's coordinates: placed as the instance it was worked out in is placed now.
    const Selection& selection = m_parent.get_selection();
    const GLVolume*  placed    = nullptr;
    for (unsigned int i : selection.get_volume_idxs())
        if (const GLVolume* volume = selection.get_volume(i); volume != nullptr && volume->instance_idx() == m_preview->instance) {
            placed = volume;
            break;
        }
    if (placed == nullptr)
        return;
    const Transform3d trafo_matrix = placed->get_instance_transformation().get_matrix();
    auto* shader = wxGetApp().get_shader("gouraud_light");
    if (shader == nullptr)
        return;
    glsafe(::glEnable(GL_DEPTH_TEST));
    shader->start_using();
    const Camera&      camera            = wxGetApp().plater()->get_camera();
    const Transform3d& view_matrix       = camera.get_view_matrix();
    const Transform3d  view_model_matrix = view_matrix * trafo_matrix;
    shader->set_uniform("view_model_matrix", view_model_matrix);
    shader->set_uniform("projection_matrix", camera.get_projection_matrix());
    const Matrix3d view_normal_matrix = view_matrix.matrix().block(0, 0, 3, 3) * trafo_matrix.matrix().block(0, 0, 3, 3).inverse().transpose();
    shader->set_uniform("view_normal_matrix", view_normal_matrix);
    m_preview_model.render();
    shader->stop_using();
}

void GLGizmoMeshBoolean::generate_new_volume(const bool delete_input, TriangleMesh& mesh_result, const std::vector<std::optional<TriangleSelector::SavedPainting>>& saved_paintings) {

    wxGetApp().plater()->take_snapshot("Mesh Boolean");

    ModelObject* curr_model_object = m_c->selection_info()->model_object();

    // generate new volume
    ModelVolume* new_volume = curr_model_object->add_volume(std::move(mesh_result));

    // Remap paintings
    for (const auto& saved_painting : saved_paintings) {
        new_volume->restore_painting(saved_painting, true);
    }

    // assign to new_volume from old_volume
    ModelVolume* old_volume = m_src.mv;
    std::string suffix;
    switch (m_operation_mode)
    {
    case MeshBooleanOperation::Union:
        suffix = "union";
        break;
    case MeshBooleanOperation::Difference:
        suffix = "difference";
        break;
    case MeshBooleanOperation::Intersection:
        suffix = "intersection";
        break;
    }
    new_volume->name = old_volume->name + " - " + suffix;
    new_volume->set_new_unique_id();
    new_volume->config.apply(old_volume->config);
    new_volume->set_type(old_volume->type());
    new_volume->set_material_id(old_volume->material_id());
    new_volume->set_offset(old_volume->get_transformation().get_offset());
    //Vec3d translate_z = { 0,0, (new_volume->source.mesh_offset - old_volume->source.mesh_offset).z() };
    //new_volume->translate(new_volume->get_transformation().get_matrix_no_offset() * translate_z);
    //new_volume->supported_facets.assign(old_volume->supported_facets);
    //new_volume->seam_facets.assign(old_volume->seam_facets);
    //new_volume->mmu_segmentation_facets.assign(old_volume->mmu_segmentation_facets);

    // delete old_volume
    std::swap(curr_model_object->volumes[m_src.volume_idx], curr_model_object->volumes.back());
    curr_model_object->delete_volume(curr_model_object->volumes.size() - 1);

    if (delete_input) {
        std::vector<ItemForDelete> items;
        auto obj_idx = m_parent.get_selection().get_object_idx();
        items.emplace_back(ItemType::itVolume, obj_idx, m_tool.volume_idx);
        wxGetApp().obj_list()->delete_from_model_and_list(items);
    }

    //bool sinking = curr_model_object->bounding_box().min.z() < SINKING_Z_THRESHOLD;
    //if (!sinking)
    //    curr_model_object->ensure_on_bed();
    //curr_model_object->sort_volumes(true);

    wxGetApp().plater()->update();
    wxGetApp().obj_list()->select_item([this, new_volume]() {
        wxDataViewItem sel_item;

        wxDataViewItemArray items = wxGetApp().obj_list()->reorder_volumes_and_get_selection(m_parent.get_selection().get_object_idx(), [new_volume](const ModelVolume* volume) { return volume == new_volume; });
        if (!items.IsEmpty())
            sel_item = items.front();

        return sel_item;
        });

    m_src.reset();
    m_tool.reset();
    m_selecting_state = MeshBooleanSelectingState::SelectSource;
}


}}
