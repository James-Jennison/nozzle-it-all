#include "U1JobBar.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "NIALook.hpp"
#include "NIATheme.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"
#include "format.hpp"

#include <boost/filesystem/path.hpp>

#include <wx/sizer.h>

#include <utility>

namespace Slic3r::GUI {

U1JobBar::U1JobBar(wxWindow *parent, std::function<void()> open_printer_tab) : wxPanel(parent)
{
    auto *line = new wxBoxSizer(wxHORIZONTAL);
    // The label is made as NIALook::text makes one (role Body) but keeps the ellipsis that holds a long file name to one line.
    auto *text = new ::Label(this, ::Label::Body_14, wxEmptyString, wxST_ELLIPSIZE_MIDDLE);
    NIALook::set_role(text, NIALook::Role::Body);
    m_text = text;
    m_open = NIALook::button(this, _L("Open Printer tab"));
    m_open->Bind(wxEVT_BUTTON, [open = std::move(open_printer_tab)](wxCommandEvent &) {
        if (open)
            open();
    });
    line->Add(m_text, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(NIALook::kGap + NIALook::kSmall));
    line->Add(m_open, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(NIALook::kSmall));
    SetSizer(line);
    on_sys_color_changed();
    Hide();
}

void U1JobBar::on_sys_color_changed()
{
    // The strip keeps the accent tone behind its text and button, so it stands out from the page under it.
    NIALook::retheme(this);
    const wxColour soft = NIATheme::accent_soft(wxGetApp().dark_mode());
    SetBackgroundColour(soft);
    m_text->SetBackgroundColour(soft);
    m_open->SetBackgroundColour(soft);
    Refresh();
}

void U1JobBar::set_active(const std::vector<U1JobWatcher::Active> &active)
{
    const bool was_shown = IsShown();
    if (active.empty()) {
        if (was_shown) {
            Hide();
            GetParent()->Layout();
        }
        return;
    }
    const U1JobWatcher::Active &first = active.front();
    const wxString name = from_u8(first.job.origin.file_name.empty() ? boost::filesystem::path(first.job.remote_path).filename().string() :
                                                                        first.job.origin.file_name);
    wxString text;
    if (!first.reachable)
        // TRN %1% is a file name, %2% a printer address.
        text = format_wxstr(_L("%1% on %2%: the printer is not answering; last known as printing"), name, first.job.printer);
    else if (first.progress < 0.)
        text = format_wxstr(first.paused ? _L("%1% on %2%: paused") : _L("%1% on %2%: printing"), name, first.job.printer);
    else
        // TRN %1% is a file name, %2% a printer address, %3% a whole number of percent.
        text = format_wxstr(first.paused ? _L("%1% on %2%: paused at %3%%%") : _L("%1% on %2%: printing, %3%%%"), name, first.job.printer,
                            int(first.progress * 100. + 0.5));
    if (active.size() > 1)
        // TRN %1% is how many other jobs are printing.
        text += "  " + format_wxstr(_L_PLURAL("(and %1% more job)", "(and %1% more jobs)", active.size() - 1), active.size() - 1);
    // A job whose printer does not answer is shown in the caution colour; the role is kept by NIALook::retheme().
    NIALook::set_role(static_cast<::Label *>(m_text), first.reachable ? NIALook::Role::Body : NIALook::Role::Warn);
    m_text->SetLabel(text);
    if (!was_shown) {
        Show();
        GetParent()->Layout();
    } else
        Layout();
}

} // namespace Slic3r::GUI
