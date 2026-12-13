#include "PrintTradeoffDialog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <boost/log/trivial.hpp>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/SpinInput.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {
constexpr int kCardWidth = 220; // DIP, one card per goal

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
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    m_printer         = wxGetApp().preset_bundle->printers.get_edited_preset().name;
    AppConfig &config = *wxGetApp().app_config;
    auto      *sizer  = new wxBoxSizer(wxVERTICAL);
    m_body            = scroll_body(this);
    auto *b           = new wxBoxSizer(wxVERTICAL);

    b->Add(text(m_body, _L("What each goal costs in time, material and money, side by side."), Role::Body, 640), 0, wxBOTTOM, FromDIP(kSmall));
    b->Add(text(m_body, _L("A copy of this plate is sliced as it is and with each goal's changes. Filament is priced from its presets; nothing "
                           "in this project changes."),
                Role::Note, 640),
           0, wxBOTTOM, FromDIP(kPad));

    // Electricity: the printer's average draw while printing, kept per printer, and the price, kept for the app.
    wxBoxSizer *content = nullptr;
    StaticBox  *power   = card(m_body, _L("Electricity"), content);
    auto       *fields  = new wxFlexGridSizer(2, FromDIP(kGap), FromDIP(kPad));
    // TRN %1% is a printer preset's name.
    fields->Add(text(power, format_wxstr(_L("%1% draws on average (W)"), from_u8(m_printer)), Role::Body), 0, wxALIGN_CENTER_VERTICAL);
    const int watts = std::atoi(config.get(power_section, m_printer).c_str());
    m_watts = new ::SpinInput(power, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(110), -1), 0, 0, 5000, std::clamp(watts, 0, 5000), 10);
    fields->Add(m_watts, 0, wxALIGN_CENTER_VERTICAL);
    fields->Add(text(power, _L("Price per kWh"), Role::Body), 0, wxALIGN_CENTER_VERTICAL);
    m_price = new ::TextInput(power, from_u8(config.get(price_key)), wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(110), -1));
    fields->Add(m_price, 0, wxALIGN_CENTER_VERTICAL);
    content->Add(fields, 0, wxBOTTOM, FromDIP(kGap));
    content->Add(text(power, _L("A printer's draw while printing is on its maker's page or a plug meter; the heated bed makes most of it. With 0 or "
                                "no price, electricity is not counted."),
                      Role::Note, 560),
                 0);
    b->Add(power, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));
    m_watts->Bind(wxEVT_SPINCTRL, [this](wxCommandEvent &) { keep_power(); show_costs(); });
    m_price->GetTextCtrl()->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent &e) { keep_power(); show_costs(); e.Skip(); });
    m_price->GetTextCtrl()->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent &e) { keep_power(); show_costs(); e.Skip(); });

    auto *action = new wxBoxSizer(wxHORIZONTAL);
    m_compare    = new ::Button(m_body, _L("Compare"));
    m_compare->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_compare->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { start(); });
    action->Add(m_compare, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kPad));
    m_status = text(m_body, _L("Compare slices the copies; it takes a minute or two."), Role::Note);
    action->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    b->Add(action, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    // One card per goal: its changes, its figures and a button to take it.
    m_row = new CardRow(m_body);
    for (size_t v = 0; v < m_variants.size(); ++v) {
        const Variant &variant = m_variants[v];
        wxBoxSizer    *c       = nullptr;
        StaticBox     *box     = m_row->add(kCardWidth, c);
        Card           cardv;
        auto          *chips = new wxBoxSizer(wxHORIZONTAL);
        cardv.chip_fast      = chip(box, _L("Fastest"));
        cardv.chip_cheap     = chip(box, _L("Cheapest"));
        cardv.chip_light     = chip(box, _L("Least material"));
        for (StaticBox *x : {cardv.chip_fast, cardv.chip_cheap, cardv.chip_light})
            chips->Add(x, 0, wxRIGHT, FromDIP(kSmall));
        // The chips take their row on every card, shown or not, so the figures line up.
        chips->Add(0, NIALook::chip_height(box)); // a row whose chips are all hidden counts as hidden; this keeps it
        c->Add(chips, 0, wxBOTTOM, FromDIP(kSmall));
        c->Add(text(box, variant.name, Role::Heading), 0);
        // The figures first, so they line up across the cards; then what the goal changes.
        cardv.time     = figure(box, c, _L("Print time"));
        cardv.material = figure(box, c, _L("Material"));
        cardv.cost     = figure(box, c, _L("Cost"));
        wxString changes;
        for (const PrintGoalDialog::Change &ch : variant.changes)
            // TRN A setting change: %1% the setting's name, %2% the value it would take.
            changes += (changes.empty() ? "" : "\n") + format_wxstr(_L("%1%: %2%"), _(print_config_def.get(ch.key) ? print_config_def.get(ch.key)->label : ch.key),
                                                                    shown_value(ch.key, ch.proposed));
        c->Add(text(box, _L("Changes"), Role::FigureLabel), 0, wxTOP, FromDIP(kPad));
        c->Add(text(box, variant.id.empty() ? _L("None: the settings as they are.") : changes.empty() ? _L("None: already met.") : changes, Role::Body,
                    kCardWidth - 2 * kPad),
               0);
        if (!variant.id.empty()) {
            cardv.use = button(box, _L("Use this goal"));
            const std::string id = variant.id;
            cardv.use->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent &) {
                m_chosen = id;
                EndModal(wxID_OK);
            });
            c->AddStretchSpacer();
            c->Add(cardv.use, 0, wxTOP, FromDIP(kPad));
        }
        m_cards.push_back(cardv);
    }
    b->Add(m_row, 0, wxEXPAND);

    auto *pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(b, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);
    auto *buttons = new DialogButtons(this, {"Cancel"});
    buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(buttons, 0, wxEXPAND);

    show_costs();
    m_row->refit();
    SetSizerAndFit(sizer);
    fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    retheme(this);
}

PrintTradeoffDialog::~PrintTradeoffDialog() { m_alive->store(false); }

double PrintTradeoffDialog::price() const
{
    std::string text = into_u8(m_price->GetTextCtrl()->GetValue());
    std::replace(text.begin(), text.end(), ',', '.'); // "0,15" where a comma is the decimal mark
    try {
        size_t       used = 0;
        const double v    = string_to_double_decimal_point(text, &used);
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
    show_costs();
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
            m_status->SetLabel(_L("Done. Times and weights are the slicer's own estimates."));
        });
    if (!started) {
        m_status->SetLabel(_L("Could not write a copy of the project to compare."));
        NIALook::set_role(m_status, NIALook::Role::Danger);
        return;
    }
    m_running = true;
    m_compare->Enable(false);
    NIALook::set_role(m_status, NIALook::Role::Note);
    m_status->SetLabel(format_wxstr(_L_PLURAL("Slicing a copy %1% time…", "Slicing a copy %1% times…", variants.size()), variants.size()));
    BOOST_LOG_TRIVIAL(info) << "trade-offs: started, " << variants.size() << " slices";
}

void PrintTradeoffDialog::show_costs()
{
    using NIALook::Role;
    const DynamicPrintConfig config = wxGetApp().preset_bundle->full_config();
    std::vector<double>      per_kg;
    if (const auto *c = config.option<ConfigOptionFloats>("filament_cost"))
        per_kg = c->values;
    const bool   priced   = std::any_of(per_kg.begin(), per_kg.end(), [](double x) { return x > 0.; });
    const double per_hour = config.has("time_cost") ? config.opt_float("time_cost") : 0.;
    const double watts    = m_watts->GetValue();
    const double kwh      = price();
    const double now_s    = m_done.empty() || !m_done[0] || !m_estimates[0].ok ? -1. : SetupCompare::seconds_of(m_estimates[0].time);
    const int    wrap     = FromDIP(kCardWidth - 2 * NIALook::kPad);
    // The best of those sliced, for the chips.
    size_t fast = 0, cheap = 0, light = 0, sliced = 0;
    double best_t = -1., best_c = -1., best_g = -1.;
    for (size_t v = 0; v < m_variants.size(); ++v) {
        Card                         &card = m_cards[v];
        const SetupCompare::Estimate &e    = m_estimates[v];
        if (!m_done[v]) {
            card.time.value->SetLabel(m_running ? _L("Waiting") : wxString::FromUTF8("—"));
            for (NIALook::Figure *f : {&card.time, &card.material, &card.cost})
                f->line->SetLabel(wxEmptyString);
            card.material.value->SetLabel(wxString::FromUTF8("—"));
            card.cost.value->SetLabel(wxString::FromUTF8("—"));
            continue;
        }
        if (!e.ok) {
            card.time.value->SetLabel(_L("No estimate"));
            for (NIALook::Figure *f : {&card.time, &card.material, &card.cost})
                f->line->SetLabel(wxEmptyString);
            card.material.value->SetLabel(wxString::FromUTF8("—"));
            card.cost.value->SetLabel(wxString::FromUTF8("—"));
            continue;
        }
        const SetupCompare::Cost cost = SetupCompare::cost_of(e, per_kg, watts, kwh, per_hour);
        const double             secs = SetupCompare::seconds_of(e.time);
        card.time.value->SetLabel(from_u8(e.time));
        if (v > 0 && now_s >= 0. && secs >= 0.) {
            const bool same = std::abs(secs - now_s) < 60.;
            // TRN %1% is a length of time, compared with the plate as it is.
            card.time.line->SetLabel(same ? _L("About the same") : secs < now_s ? format_wxstr(_L("%1% shorter"), duration(now_s - secs)) :
                                                                                  format_wxstr(_L("%1% longer"), duration(secs - now_s)));
            NIALook::set_role(card.time.line, same ? Role::Note : secs < now_s ? Role::Good : Role::Warn);
        }
        card.material.value->SetLabel(format_wxstr("%1$.1f g", e.total_g));
        card.cost.value->SetLabel(priced || (watts > 0. && kwh > 0.) || per_hour > 0. ? money(cost.total()) : wxString::FromUTF8("—"));
        // What the cost is made of, and what it leaves out.
        wxString parts = priced ? format_wxstr(_L("Filament %1%"), money(cost.filament)) : _L("No filament price set");
        // The time-based parts need the print time; when the slicer's time could not be read they are not counted.
        parts += "\n" + (secs < 0. && ((watts > 0. && kwh > 0.) || per_hour > 0.) ? _L("Electricity and printer time not counted: the print time could not be read") :
                         watts > 0. && kwh > 0.                                ? format_wxstr(_L("Electricity %1%"), money(cost.electricity)) :
                                                                                   _L("Electricity not counted"));
        if (per_hour > 0. && secs >= 0.)
            parts += "\n" + format_wxstr(_L("Printer time %1%"), money(cost.machine));
        card.cost.line->SetLabel(parts);
        card.cost.line->Wrap(wrap);
        ++sliced;
        if (secs >= 0. && (best_t < 0. || secs < best_t))
            best_t = secs, fast = v;
        if (best_c < 0. || cost.total() < best_c)
            best_c = cost.total(), cheap = v;
        if (best_g < 0. || e.total_g < best_g)
            best_g = e.total_g, light = v;
    }
    for (size_t v = 0; v < m_cards.size(); ++v) {
        m_cards[v].chip_fast->Show(sliced > 1 && v == fast && best_t >= 0.);
        m_cards[v].chip_cheap->Show(sliced > 1 && v == cheap && best_c > 0.);
        m_cards[v].chip_light->Show(sliced > 1 && v == light);
    }
    if (m_row != nullptr && GetSizer() != nullptr) {
        m_row->refit();
        NIALook::fit_window(this, m_body);
    }
}

void PrintTradeoffDialog::on_dpi_changed(const wxRect &)
{
    m_compare->Rescale();
    for (Card &c : m_cards)
        if (c.use)
            c.use->Rescale();
    m_watts->Rescale();
    m_price->Rescale();
    NIALook::fit_window(this, m_body);
    Refresh();
}

}} // namespace Slic3r::GUI
