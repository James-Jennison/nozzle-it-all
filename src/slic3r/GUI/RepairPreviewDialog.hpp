#pragma once

#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/MeshRepairSummary.hpp"

class wxScrolledWindow;
class wxWindow;

namespace Slic3r { namespace GUI {

// Shown after a repair has been worked out and put on the plate, before it counts as kept: what it changed, in
// figures, for each repaired model. OK keeps the repair; Cancel, ESC and the close box mean it is not kept, and
// the caller takes it back.
class RepairPreviewDialog : public DPIDialog
{
public:
    RepairPreviewDialog(wxWindow* parent, const std::vector<MeshRepairSummary>& repaired);

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;
    void on_sys_color_changed() override;

private:
    // The window's content, which scrolls when there are many models, so that the two buttons stay in view.
    wxScrolledWindow* m_body{ nullptr };
};

}} // namespace Slic3r::GUI
