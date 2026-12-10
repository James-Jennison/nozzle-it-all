#include "SemanticPaintDialog.hpp"

#include "GLCanvas3D.hpp"
#include "GUI_App.hpp"
#include "GUI_ObjectList.hpp"
#include "Gizmos/GLGizmoAiPaint.hpp"
#include "Gizmos/GLGizmosManager.hpp"
#include "libslic3r/Model.hpp"
#include "Plater.hpp"

namespace Slic3r {
namespace GUI {

bool can_run_semantic_paint()
{
    return wxGetApp().obj_list()->get_selected_obj_idx() >= 0;
}

void run_semantic_paint()
{
    GLCanvas3D      *canvas = wxGetApp().plater()->get_view3D_canvas3D();
    GLGizmosManager &gizmos = canvas->get_gizmos_manager();
    // Opening the tool that is open would close it.
    if (gizmos.get_current_type() != GLGizmosManager::EType::AiPaint)
        gizmos.open_gizmo(GLGizmosManager::EType::AiPaint);
    canvas->set_as_dirty();
}

bool run_semantic_paint_on(size_t object_idx, const std::string &hint)
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr || object_idx >= plater->model().objects.size())
        return false;
    wxGetApp().obj_list()->select_items({{plater->model().objects[object_idx], nullptr}});
    if (!can_run_semantic_paint())
        return false;
    run_semantic_paint();
    GLGizmosManager &gizmos = plater->get_view3D_canvas3D()->get_gizmos_manager();
    if (gizmos.get_current_type() != GLGizmosManager::EType::AiPaint)
        return false;
    if (auto *paint = dynamic_cast<GLGizmoAiPaint *>(gizmos.get_gizmo(GLGizmosManager::EType::AiPaint)))
        paint->set_hint(hint);
    return true;
}

} // namespace GUI
} // namespace Slic3r
