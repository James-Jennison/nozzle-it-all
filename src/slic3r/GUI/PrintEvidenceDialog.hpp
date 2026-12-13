#pragma once

#include <string>
#include <wx/scrolwin.h>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/Utils/PrintEvidence.hpp"

class Button;
class ComboBox;
class Label;
class wxListCtrl;
class wxWindow;

namespace Slic3r { namespace GUI {

// Finished prints against their estimates, per printer: the slicer's time and filament beside the printer's own
// record, the printer's word and the person's verdict apart. From three prints on, it proposes showing time estimates
// for that printer scaled by what the prints took; nothing changes until the person turns that on.
class PrintEvidenceDialog : public DPIDialog
{
public:
    explicit PrintEvidenceDialog(wxWindow *parent);

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    std::vector<U1Jobs::Job>  m_jobs;
    std::vector<std::string>  m_printers;
    PrintEvidence::Summary    m_summary;
    ::ComboBox               *m_printer{nullptr};
    wxListCtrl               *m_list{nullptr};
    ::Label                  *m_said{nullptr};
    ::Button                 *m_use{nullptr};

    wxScrolledWindow         *m_body{nullptr};

    void show_printer();
    void on_sys_color_changed() override { NIALook::retheme(this); }
};

// The factor time estimates are shown scaled by for *printer*, as the person turned it on; 0 when off.
double time_factor(const std::string &printer);
// "1h 55m 56s" with what the person's prints on *printer* say, when turned on: "1h 55m 56s (your prints: about 2h 8m)".
wxString estimate_with_evidence(const wxString &estimate, const std::string &printer);

}} // namespace Slic3r::GUI
