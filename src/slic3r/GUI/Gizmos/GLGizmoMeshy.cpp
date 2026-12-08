#include "GLGizmoMeshy.hpp"

#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MeshyDialog.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosManager.hpp"

namespace Slic3r { namespace GUI {

GLGizmoMeshy::GLGizmoMeshy(GLCanvas3D &parent, const std::string &icon_filename, unsigned int sprite_id)
    : GLGizmoBase(parent, icon_filename, sprite_id)
{}

std::string GLGizmoMeshy::on_get_name() const { return _u8L("Generate a model with Meshy"); }

bool GLGizmoMeshy::on_is_activable() const { return wxGetApp().plater() != nullptr && wxGetApp().plater()->can_add_model(); }

void GLGizmoMeshy::on_set_state()
{
    if (m_state != On)
        return;
    // The dialog is opened after the toolbar has handled the click, never on the stack of its mouse handler; this tool
    // is switched off first, so the toolbar shows nothing open while the dialog is up.
    GLCanvas3D *canvas = &m_parent;
    wxGetApp().CallAfter([canvas]() {
        if (wxGetApp().is_closing() || wxGetApp().plater() == nullptr)
            return;
        GLGizmosManager &gizmos = canvas->get_gizmos_manager();
        if (gizmos.get_current_type() == GLGizmosManager::Meshy)
            gizmos.reset_all_states();
        canvas->set_as_dirty();
        MeshyDialog dlg(wxGetApp().mainframe);
        dlg.ShowModal();
    });
}

}} // namespace Slic3r::GUI
