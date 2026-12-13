#include "PrintEvidenceDialog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <boost/log/trivial.hpp>
#include <wx/listctrl.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>

#include "libslic3r/AppConfig.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {
std::string factor_key(const std::string &printer) { return "nia_time_factor_" + U1Jobs::printer_key(printer); }
wxString percent(double ratio) { return wxString::Format("%d%%", int(std::lround(ratio * 100.))); }
wxString grams(double g) { return g < 0. ? wxString("-") : wxString::Format("%.1f g", g); }
} // namespace

double time_factor(const std::string &printer)
{
    const std::string v = wxGetApp().app_config->get(factor_key(printer));
    try {
        return v.empty() ? 0. : std::stod(v);
    } catch (...) {
        return 0.;
    }
}

wxString estimate_with_evidence(const wxString &estimate, const std::string &printer)
{
    const double    factor  = time_factor(printer);
    const long long seconds = PrintEvidence::parse_duration(into_u8(estimate));
    if (factor <= 0. || seconds <= 0)
        return estimate;
    // TRN %1% is a slicer's time estimate, %2% the same scaled by what earlier prints took, e.g. "about 2h 8m".
    return format_wxstr(_L("%1% (your prints on this printer: about %2%)"), estimate, from_u8(PrintEvidence::format_duration(std::llround(seconds * factor))));
}

PrintEvidenceDialog::PrintEvidenceDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Estimates and finished prints"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    using namespace NIALook;
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    SetFont(Label::Body_14);
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);
    b->Add(text(m_body, _L("Each finished print's estimate beside what the printer recorded."), Role::Body, 640), 0, wxBOTTOM, FromDIP(kSmall));
    b->Add(text(m_body, _L("\"Printer\" is the printer's own word on the job; \"You\" is your verdict on the print. Times come from the printer's "
                           "history, never this computer's clock."),
                Role::Note, 640),
           0, wxBOTTOM, FromDIP(kPad));

    m_jobs = U1Jobs::load_all();
    for (const U1Jobs::Job &job : m_jobs)
        if (job.state == U1Jobs::State::Completed &&
            std::none_of(m_printers.begin(), m_printers.end(), [&](const std::string &p) { return U1Jobs::same_printer(p, job.printer); }))
            m_printers.push_back(job.printer);

    wxBoxSizer *content = nullptr;
    StaticBox  *prints  = card(m_body, _L("Finished prints"), content);
    m_printer = new ::ComboBox(prints, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(300), -1), 0, nullptr, wxCB_READONLY);
    for (const std::string &p : m_printers)
        m_printer->Append(from_u8(p));
    m_printer->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
        show_printer();
        e.Skip();
    });
    content->Add(m_printer, 0, wxBOTTOM, FromDIP(kGap));

    m_list = new wxListCtrl(prints, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(640), FromDIP(220)), wxLC_REPORT);
    const std::pair<wxString, int> columns[] = {{_L("Print"), 170}, {_L("Estimated"), 90}, {_L("Took"), 90}, {_L("Filament estimated"), 120},
                                                {_L("Fed, by the printer"), 120}, {_L("Printer"), 100}, {_L("You"), 110}};
    for (const auto &[name, width] : columns)
        m_list->AppendColumn(name, wxLIST_FORMAT_LEFT, FromDIP(width));
    content->Add(m_list, 1, wxEXPAND);
    b->Add(prints, 1, wxEXPAND | wxBOTTOM, FromDIP(kGap));

    StaticBox *said = card(m_body, _L("What they say"), content);
    // Wraps again whenever its text changes.
    m_said = new ::Label(said, Label::Body_14, wxEmptyString, LB_AUTO_WRAP);
    {
        ::Label *tag = text(said, wxEmptyString, Role::Body); // only to take the role's tag, so retheme() recolours m_said
        m_said->SetName(tag->GetName());
        delete tag;
    }
    m_said->SetMinSize(wxSize(FromDIP(620), -1));
    content->Add(m_said, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    m_use = button(said, _L("Show scaled time estimates for this printer"), true);
    m_use->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        const int i = m_printer->GetSelection();
        if (i < 0 || size_t(i) >= m_printers.size())
            return;
        const std::string printer = m_printers[size_t(i)];
        const bool        on      = time_factor(printer) > 0.;
        char              text[32];
        std::snprintf(text, sizeof(text), "%.4f", m_summary.time_ratio);
        wxGetApp().app_config->set(factor_key(printer), on ? std::string() : std::string(text));
        BOOST_LOG_TRIVIAL(info) << "print evidence: " << printer << ": scaled estimates " << (on ? "off" : std::string("on, factor ") + text);
        show_printer();
    });
    content->Add(m_use, 0);
    b->Add(said, 0, wxEXPAND);

    auto *pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(b, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);
    auto *buttons = new DialogButtons(this, {"OK"});
    buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    sizer->Add(buttons, 0, wxEXPAND);

    if (!m_printers.empty())
        m_printer->SetSelection(0);
    SetSizerAndFit(sizer);
    show_printer();
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    retheme(this);
}

void PrintEvidenceDialog::show_printer()
{
    m_list->DeleteAllItems();
    const int i = m_printer->GetSelection();
    if (i < 0 || size_t(i) >= m_printers.size()) {
        m_said->SetLabel(_L("No finished prints are recorded yet."));
        m_use->Enable(false);
        NIALook::fit_window(this, m_body);
        return;
    }
    const std::string printer = m_printers[size_t(i)];
    const auto        rows    = PrintEvidence::rows(m_jobs, printer);
    for (size_t r = 0; r < rows.size(); ++r) {
        const auto &row = rows[r];
        const long  at  = m_list->InsertItem(long(r), from_u8(row.file));
        m_list->SetItem(at, 1, from_u8(PrintEvidence::format_duration(row.estimated_s)));
        m_list->SetItem(at, 2, row.actual_s > 0 ? from_u8(PrintEvidence::format_duration(row.actual_s)) : wxString("-"));
        m_list->SetItem(at, 3, grams(row.estimated_g));
        m_list->SetItem(at, 4, grams(row.fed_g));
        m_list->SetItem(at, 5, from_u8(row.machine));
        m_list->SetItem(at, 6, row.person.empty() ? _L("not judged") : from_u8(row.person));
    }
    m_summary = PrintEvidence::summarize(rows);
    wxString text;
    if (m_summary.time_ratio > 0.)
        // TRN %1% a number of prints, %2% a percentage of the estimated time.
        text = format_wxstr(_L("Over %1% finished prints the time taken was, in the middle, %2% of the estimate."), m_summary.prints, percent(m_summary.time_ratio));
    else
        text = format_wxstr(_L("%1% of %2% prints with both times known: too few to say how the estimates compare."), m_summary.prints, PrintEvidence::kEnough);
    if (m_summary.material_ratio > 0.) {
        text += " " + format_wxstr(_L("The printers fed, in the middle, %1% of the filament estimated."), percent(m_summary.material_ratio));
        if (std::abs(m_summary.material_ratio - 1.) > 0.05)
            text += " " + _L("A difference this size is worth checking against the filament's flow ratio and density in its preset; nothing is changed here.");
    }
    const double factor = time_factor(printer);
    if (factor > 0.)
        text += "\n" + format_wxstr(_L("Time estimates for this printer are shown scaled by %1% where you send a print."), percent(factor));
    m_said->SetLabel(text);
    m_use->SetLabel(factor > 0. ? _L("Stop scaling time estimates for this printer") : _L("Show scaled time estimates for this printer"));
    m_use->Enable(factor > 0. || m_summary.time_ratio > 0.);
    BOOST_LOG_TRIVIAL(info) << "print evidence: " << printer << ": " << rows.size() << " finished, " << m_summary.prints << " timed, ratio " << m_summary.time_ratio
                            << ", material ratio " << m_summary.material_ratio << ", scaling " << factor;
    NIALook::fit_window(this, m_body);
}

void PrintEvidenceDialog::on_dpi_changed(const wxRect &)
{
    m_use->Rescale();
    NIALook::fit_window(this, m_body);
    Refresh();
}

}} // namespace Slic3r::GUI
