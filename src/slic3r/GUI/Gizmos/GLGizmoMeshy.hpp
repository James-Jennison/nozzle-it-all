#pragma once

// Include GLGizmoBase.hpp before I18N.hpp as it includes some libigl code, which overrides our localization "L" macro.
#include "GLGizmoBase.hpp"

#include <string>

namespace Slic3r { namespace GUI {

// NIA: "Generate a model with Meshy" in the tool group, beside AI auto-paint. It is a button, not a tool that stays
// open: switching it on opens the Meshy dialog once the click has been handled, and it switches itself off again.
// Nothing needs to be selected, as it makes a new object.
class GLGizmoMeshy : public GLGizmoBase
{
public:
    GLGizmoMeshy(GLCanvas3D &parent, const std::string &icon_filename, unsigned int sprite_id);

protected:
    bool        on_init() override { return true; }
    std::string on_get_name() const override;
    bool        on_is_activable() const override;
    bool        on_is_selectable() const override { return true; }
    void        on_set_state() override;
    void        on_render() override {}
};

}} // namespace Slic3r::GUI
