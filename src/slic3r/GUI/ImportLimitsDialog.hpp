#pragma once

#include <set>
#include <string>
#include <vector>

#include <boost/filesystem/path.hpp>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/ImportLimits.hpp"

class wxWindow;
class CheckBox;
class wxScrolledWindow;

namespace Slic3r { namespace GUI {

// Says, before model files are loaded, what their kind of file cannot carry or what is not taken from it.
// OK goes on with the import; Cancel, ESC and the close box give it up.
class ImportLimitsDialog : public DPIDialog
{
public:
    ImportLimitsDialog(wxWindow* parent, const std::vector<ImportLimits::Kind>& kinds, const std::vector<boost::filesystem::path>& paths, bool step_precision_asked);

    bool hide_from_now_on() const;

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;
    void on_sys_color_changed() override;

private:
    ::CheckBox*       m_hide{ nullptr };
    wxScrolledWindow* m_body{ nullptr };
};

// Shows the dialog for those of `paths` whose kind has something to say and has not been switched off,
// and remembers a ticked "do not show again". False when the person gave the import up.
// `said_prusa`, when given, receives the PrusaSlicer 3MFs among `paths` that the dialog was shown for and that
// were answered with Import: for those files, and no others, the loader leaves out its own message that only
// the geometry is loaded, which the dialog has just said. It is emptied first.
bool confirm_import_limits(wxWindow* parent, const std::vector<boost::filesystem::path>& paths, std::set<std::string>* said_prusa = nullptr);

}} // namespace Slic3r::GUI
