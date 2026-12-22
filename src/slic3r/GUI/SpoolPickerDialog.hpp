#pragma once

#include <string>
#include <vector>

#include "libslic3r/ColorPlan.hpp"
#include "libslic3r/SpoolPicker.hpp"
#include "slic3r/GUI/GUI_Utils.hpp"

class wxBoxSizer;
class wxScrolledWindow;

namespace Slic3r { namespace GUI {

// "Best four spools": which four of the person's own spools come nearest the colors the project's color plan wants, keeping
// the plan's color rules, and what must be swapped on the selected printer to load them. A list only: it never changes the
// project or the printer. Spool colors are the ones recorded in the spool list; nothing here says a spool prints that color.
class SpoolPickerDialog : public DPIDialog
{
public:
    explicit SpoolPickerDialog(wxWindow *parent);

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    void build();
    void rebuild_rows();
    void show_swaps(const SpoolPicker::Loadout &loadout);
    void fit_to_screen();

    ColorPlan::Plan                       m_plan;
    std::vector<SpoolPicker::Candidate>   m_candidates;
    std::string                           m_printer_name;
    bool                                  m_has_printer{false}; // the selected printer has an address, so what is loaded on it can be known
    int                                   m_pool{0};
    wxScrolledWindow                     *m_body{nullptr};
    wxBoxSizer                           *m_content{nullptr};
    wxBoxSizer                           *m_rows{nullptr};
    wxBoxSizer                           *m_buttons{nullptr};
};

}} // namespace Slic3r::GUI
