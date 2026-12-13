#pragma once

#include <string>
#include <vector>

#include <wx/string.h>

#include "libslic3r/ImportedColours.hpp"
#include "slic3r/GUI/GUI_Utils.hpp"

class ComboBox;
class Label;
class wxScrolledWindow;
class wxWindow;

namespace Slic3r { namespace GUI {

// Shown when a file written by another program gives its models colours, before any of them is turned into a
// filament or into paint: each colour of the file with the filament it would print from, which can be changed.
// wxID_OK assigns as shown; wxID_NO brings the models in with no colour made of them; Cancel, ESC and the close
// box give the import up.
class ImportedColoursDialog : public DPIDialog
{
public:
    // *filament_names* and *filament_colours* are the project's filaments, in order.
    ImportedColoursDialog(wxWindow* parent, const ImportedColours& colours, const std::vector<wxString>& filament_names, const std::vector<std::string>& filament_colours);

    // For each colour of the file the filament chosen for it, counted from 1.
    std::vector<int> filament_of_colour() const;

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;
    void on_sys_color_changed() override;

private:
    std::vector<::ComboBox*> m_choices;
    std::vector<Label*>      m_wrapped;
    wxScrolledWindow*        m_body{ nullptr };
    wxScrolledWindow*        m_list{ nullptr };
    // The headings stand above the list and stay there when it scrolls; each column of the list is as wide as its
    // heading. m_headings[0] is the gap above the swatches.
    std::vector<wxWindow*>              m_headings;
    std::vector<std::vector<wxWindow*>> m_rows;
    void size_columns();
    void wrap_and_size_list();
};

}} // namespace Slic3r::GUI
