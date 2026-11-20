#pragma once

#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/MeshRepairSummary.hpp"

class Label;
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

private:
    // The texts that are wrapped at a width, and the list of models, to be sized again when the DPI changes.
    std::vector<Label*> m_wrapped;
    wxScrolledWindow*   m_list{ nullptr };
    void wrap_and_size_list();
};

}} // namespace Slic3r::GUI
