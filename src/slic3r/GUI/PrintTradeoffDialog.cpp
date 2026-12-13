#include "PrintTradeoffDialog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <boost/log/trivial.hpp>
#include <wx/gdicmn.h>
#include <wx/grid.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/SpinInput.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {
enum GridRow { rChanges, rTime, rVersusNow, rMaterial, rFilamentCost, rElectricity, rMachine, rTotal, rCount };

wxString money(double v) { return wxString::Format("%.2f", v); }

wxString duration(double seconds)
{
    const long long s = std::llround(std::abs(seconds));
    const long long h = s / 3600, m = (s % 3600) / 60;
    // TRN A length of time: %1% hours, %2% minutes.
    return h > 0 ? format_wxstr(_L("%1% h %2% min"), h, m) : format_wxstr(_L("%1% min"), m);
}
} // namespace

PrintTradeoffDialog::PrintTradeoffDialog(wxWindow *parent, std::vector<Variant> variants)
    : DPIDialog(parent, wxID_ANY, _L("Time and cost of each goal"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_variants(std::move(variants))
    , m_estimates(m_variants.size())
    , m_done(m_variants.size(), false)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);
    m_printer = wxGetApp().preset_bundle->printers.get_edited_preset().name;
    AppConfig &config = *wxGetApp().app_config;
    auto *sizer = new wxBoxSizer(wxVERTICAL);

    auto *intro = new Label(this, _L("Slices a copy of this plate as it is and with each goal's changes, and shows the slicer's estimates with "
                                     "what each print costs: filament by its price per kilogram, the printer's own time cost, and electricity. "
                                     "Nothing in this project changes."),
                            LB_AUTO_WRAP);
    intro->SetMinSize(wxSize(FromDIP(600), -1));
    sizer->Add(intro, 0, wxEXPAND | wxALL, FromDIP(12));

    // Electricity: the printer's average draw while printing, kept per printer, and the price, kept for the app.
    auto *power = new wxFlexGridSizer(2, FromDIP(6), FromDIP(10));
    // TRN %1% is a printer preset's name.
    power->Add(new Label(this, format_wxstr(_L("%1% draws on average (W)"), from_u8(m_printer))), 0, wxALIGN_CENTER_VERTICAL);
    const int watts = std::atoi(config.get(power_section, m_printer).c_str());
    m_watts = new ::SpinInput(this, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(110), -1), 0, 0, 5000, std::clamp(watts, 0, 5000), 10);
    power->Add(m_watts, 0, wxALIGN_CENTER_VERTICAL);
    power->Add(new Label(this, _L("Electricity price per kWh")), 0, wxALIGN_CENTER_VERTICAL);
    m_price = new ::TextInput(this, from_u8(config.get(price_key)), wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(110), -1));
    power->Add(m_price, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(power, 0, wxLEFT | wxRIGHT, FromDIP(12));
    auto *power_note = new Label(this, _L("A printer's draw while printing is on its maker's page or a plug meter; heated beds make most of it. With 0 "
                                          "or no price, electricity is not counted."),
                                 LB_AUTO_WRAP);
    power_note->SetMinSize(wxSize(FromDIP(600), -1));
    sizer->Add(power_note, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));
    m_watts->Bind(wxEVT_SPINCTRL, [this](wxCommandEvent &) { keep_power(); show_costs(); });
    m_price->GetTextCtrl()->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent &e) { keep_power(); show_costs(); e.Skip(); });
    m_price->GetTextCtrl()->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent &e) { keep_power(); show_costs(); e.Skip(); });

    auto *action = new wxBoxSizer(wxHORIZONTAL);
    m_compare    = new ::Button(this, _L("Compare"));
    m_compare->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_compare->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { start(); });
    action->Add(m_compare, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    m_status = new Label(this, wxEmptyString);
    action->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    sizer->Add(action, 0, wxEXPAND | wxALL, FromDIP(12));

    m_grid = new wxGrid(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(600), FromDIP(240)));
    m_grid->CreateGrid(rCount, int(m_variants.size()));
    m_grid->EnableEditing(false);
    m_grid->EnableDragGridSize(false);
    m_grid->SetRowLabelSize(FromDIP(170));
    // A table to read: no current-cell box, and no highlighted labels (wx 3.3's overlay selection marks them).
    m_grid->DisableOverlaySelection();
    m_grid->SetCellHighlightPenWidth(0);
    m_grid->SetCellHighlightROPenWidth(0);
    const wxString labels[rCount] = {_L("Changes"), _L("Print time"), _L("Against as it is"), _L("Material"), _L("Filament cost"),
                                     _L("Electricity"), _L("Printer time cost"), _L("Total cost")};
    for (int r = 0; r < rCount; ++r)
        m_grid->SetRowLabelValue(r, labels[r]);
    for (size_t v = 0; v < m_variants.size(); ++v) {
        m_grid->SetColLabelValue(int(v), m_variants[v].name);
        wxString changes;
        for (const PrintGoalDialog::Change &c : m_variants[v].changes)
            // TRN A setting change: %1% the setting's name, %2% the value it would take.
            changes += (changes.empty() ? "" : "\n") + format_wxstr(_L("%1%: %2%"), _(print_config_def.get(c.key) ? print_config_def.get(c.key)->label : c.key),
                                                                    shown_value(c.key, c.proposed));
        m_grid->SetCellValue(rChanges, int(v), m_variants[v].id.empty() ? _L("None") : changes.empty() ? _L("Already met") : changes);
    }
    const bool dark = wxGetApp().dark_mode();
    m_grid->SetDefaultCellBackgroundColour(dark ? wxColour(45, 45, 49) : *wxWHITE);
    m_grid->SetDefaultCellTextColour(dark ? wxColour(239, 239, 240) : *wxBLACK);
    m_grid->SetLabelBackgroundColour(dark ? wxColour(54, 54, 60) : wxColour(238, 238, 238));
    m_grid->SetLabelTextColour(dark ? wxColour(239, 239, 240) : *wxBLACK);
    m_grid->SetGridLineColour(dark ? wxColour(80, 80, 85) : wxColour(220, 220, 220));
    sizer->Add(m_grid, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

    // A goal chosen here is shown in the print goals window, where it is previewed and applied as before.
    auto *choose = new wxBoxSizer(wxHORIZONTAL);
    m_pick       = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(200), -1), 0, nullptr, wxCB_READONLY);
    for (const Variant &v : m_variants)
        if (!v.id.empty())
            m_pick->Append(v.name);
    if (m_pick->GetCount() > 0)
        m_pick->SetSelection(0);
    m_use = new ::Button(this, _L("Use this goal"));
    m_use->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    m_use->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        int n = m_pick->GetSelection();
        for (const Variant &v : m_variants)
            if (!v.id.empty() && n-- == 0) {
                m_chosen = v.id;
                EndModal(wxID_OK);
                return;
            }
    });
    choose->Add(m_pick, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    choose->Add(m_use, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(choose, 0, wxALL, FromDIP(12));

    auto *buttons = new DialogButtons(this, {"Cancel"});
    buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(buttons, 0, wxEXPAND);

    show_costs();
    fit_table();
    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

PrintTradeoffDialog::~PrintTradeoffDialog() { m_alive->store(false); }

double PrintTradeoffDialog::price() const
{
    std::string text = into_u8(m_price->GetTextCtrl()->GetValue());
    std::replace(text.begin(), text.end(), ',', '.'); // "0,15" where a comma is the decimal mark
    try {
        size_t      used = 0;
        const double v   = string_to_double_decimal_point(text, &used);
        return used > 0 && v > 0. && v < 1000. ? v : 0.;
    } catch (...) {
        return 0.;
    }
}

void PrintTradeoffDialog::keep_power()
{
    AppConfig &config = *wxGetApp().app_config;
    config.set(power_section, m_printer, std::to_string(m_watts->GetValue()));
    const double p = price();
    config.set(price_key, p > 0. ? float_to_string_decimal_point(p) : std::string());
}

void PrintTradeoffDialog::start()
{
    if (m_running)
        return;
    keep_power();
    std::vector<std::vector<PrintGoalDialog::Change>> variants;
    for (const Variant &v : m_variants)
        variants.push_back(v.changes);
    std::fill(m_done.begin(), m_done.end(), false);
    std::fill(m_estimates.begin(), m_estimates.end(), SetupCompare::Estimate());
    for (size_t v = 0; v < m_variants.size(); ++v)
        for (int r = rTime; r < rCount; ++r)
            m_grid->SetCellValue(r, int(v), r == rTime ? _L("Waiting") : wxString());
    const bool started = slice_variants(
        variants, m_alive,
        [this](size_t v, const SetupCompare::Estimate &e) {
            m_estimates[v] = e;
            m_done[v]      = true;
            BOOST_LOG_TRIVIAL(info) << "trade-offs: " << (m_variants[v].id.empty() ? std::string("as it is") : m_variants[v].id) << ": "
                                    << (e.ok ? e.time + ", " + std::to_string(e.total_g) + " g" : std::string("no estimate"));
            show_costs();
        },
        [this]() {
            m_running = false;
            m_compare->Enable(true);
            m_status->SetLabel(_L("Done. The times and weights are the slicer's own estimates."));
        });
    if (!started) {
        m_status->SetLabel(_L("Could not write a copy of the project to compare."));
        return;
    }
    m_running = true;
    m_compare->Enable(false);
    m_status->SetLabel(format_wxstr(_L_PLURAL("Slicing a copy %1% time…", "Slicing a copy %1% times…", variants.size()), variants.size()));
    BOOST_LOG_TRIVIAL(info) << "trade-offs: started, " << variants.size() << " slices";
}

void PrintTradeoffDialog::show_costs()
{
    const DynamicPrintConfig config   = wxGetApp().preset_bundle->full_config();
    std::vector<double>      per_kg;
    if (const auto *c = config.option<ConfigOptionFloats>("filament_cost"))
        per_kg = c->values;
    const double per_hour = config.has("time_cost") ? config.opt_float("time_cost") : 0.;
    const double watts    = m_watts->GetValue();
    const double kwh      = price();
    const double now_s    = m_done.empty() || !m_estimates[0].ok ? -1. : SetupCompare::seconds_of(m_estimates[0].time);
    for (size_t v = 0; v < m_variants.size(); ++v) {
        if (!m_done[v])
            continue;
        const int                     c = int(v);
        const SetupCompare::Estimate &e = m_estimates[v];
        if (!e.ok) {
            m_grid->SetCellValue(rTime, c, _L("No estimate"));
            continue;
        }
        const SetupCompare::Cost cost = SetupCompare::cost_of(e, per_kg, watts, kwh, per_hour);
        const double             secs = SetupCompare::seconds_of(e.time);
        m_grid->SetCellValue(rTime, c, from_u8(e.time));
        m_grid->SetCellValue(rVersusNow, c, v == 0 || now_s < 0. || secs < 0. ? wxString() :
                                            std::abs(secs - now_s) < 60. ? _L("About the same") :
                                            // TRN %1% is a length of time.
                                            secs < now_s ? format_wxstr(_L("%1% shorter"), duration(now_s - secs)) :
                                                           format_wxstr(_L("%1% longer"), duration(secs - now_s)));
        m_grid->SetCellValue(rMaterial, c, format_wxstr("%1$.2f g", e.total_g));
        m_grid->SetCellValue(rFilamentCost, c, per_kg.empty() || std::all_of(per_kg.begin(), per_kg.end(), [](double x) { return x <= 0.; }) ?
                                                   _L("No filament price set") : money(cost.filament));
        m_grid->SetCellValue(rElectricity, c, watts <= 0. || kwh <= 0. ? _L("Not counted") : money(cost.electricity));
        m_grid->SetCellValue(rMachine, c, per_hour <= 0. ? _L("Not set for this printer") : money(cost.machine));
        m_grid->SetCellValue(rTotal, c, money(cost.total()));
    }
    fit_table();
}

void PrintTradeoffDialog::fit_table()
{
    m_grid->AutoSize();
    // The table's own height: its column labels and rows (the grid's best size can include room it does not use).
    wxSize best = m_grid->GetBestSize();
    best.y      = m_grid->GetColLabelSize();
    for (int r = 0; r < m_grid->GetNumberRows(); ++r)
        best.y += m_grid->GetRowSize(r);
    const wxSize screen = wxGetDisplaySize();
    if (GetSizer() == nullptr) { // first fit, before the window has a size
        m_grid->SetMinSize(wxSize(std::min(best.x + FromDIP(24), screen.x * 9 / 10 - FromDIP(40)), best.y + FromDIP(8)));
        return;
    }
    // The room the rest of the window leaves on the screen; the table scrolls past that.
    const int rest = GetSize().y - m_grid->GetSize().y;
    m_grid->SetMinSize(wxSize(std::min(best.x + FromDIP(24), screen.x * 9 / 10 - FromDIP(40)),
                              std::max(FromDIP(160), std::min(best.y + FromDIP(8), screen.y * 9 / 10 - rest))));
    GetSizer()->SetSizeHints(this);
    Fit();
    Layout();
}

void PrintTradeoffDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_compare, m_use})
        b->Rescale();
    m_watts->Rescale();
    m_price->Rescale();
    m_pick->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
