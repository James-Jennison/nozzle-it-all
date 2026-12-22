#pragma once

#include <memory>
#include <string>
#include <vector>

#include <wx/string.h>

#include "libslic3r/ColorPlan.hpp"
#include "slic3r/GUI/GUI_Utils.hpp"

class wxScrolledWindow;
class wxStaticBitmap;
class wxWindow;

namespace Slic3r { namespace GUI {

// "How it will really look": the colors the project's paint was meant to give, next to the colors the loaded filaments are
// predicted to print, before a print is sent. The reference picture is beside the predicted model (front and back); a
// table gives each part's target, predicted color, how far off it is, its share of the surface and its recipe; a warning
// says when a large area or a skin or hair part is far off, or a mix is likely to stripe. It is a prediction and says so.
// The plan comes from the project (ColorPlan, written by what painted it). Nothing in the project changes except the
// reference picture a person chooses here.
class ColorPlanDialog : public DPIDialog
{
public:
    // What the person chose to do next, for the caller.
    enum class Next { Close, FixParts, Print };

    explicit ColorPlanDialog(wxWindow *parent);
    Next next() const { return m_next; }

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    void build();
    void rules_card();
    void add_rule();
    void remove_rule(size_t index);
    void choose_reference();
    void save_plan();
    void fit_to_screen();

    ColorPlan::Plan  m_plan;
    bool             m_has_plan{false};
    Next             m_next{Next::Close};
    wxScrolledWindow *m_body{nullptr};
    wxBoxSizer       *m_content{nullptr};
    wxBoxSizer       *m_buttons{nullptr};
};

}} // namespace Slic3r::GUI
