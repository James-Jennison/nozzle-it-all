#include "SpoolPickerDialog.hpp"

#include <algorithm>

#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>

#include "libslic3r/ColorDecomposeRecipe.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/SpoolInventory.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

namespace Slic3r { namespace GUI {

namespace {

wxBitmap swatch_bitmap(const std::string &hex, int side)
{
    ColorDecomposeRgb rgb;
    if (!color_decompose_hex_to_rgb(hex, rgb)) { rgb.r = rgb.g = rgb.b = 200; }
    wxImage image(side, side);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const bool edge = x == 0 || y == 0 || x == side - 1 || y == side - 1;
            image.SetRGB(x, y, edge ? 110 : rgb.r, edge ? 110 : rgb.g, edge ? 110 : rgb.b);
        }
    return wxBitmap(image);
}

} // namespace

SpoolPickerDialog::SpoolPickerDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Best four spools"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    Model &model = wxGetApp().plater()->model();
    if (model.model_info != nullptr)
        if (const auto found = model.model_info->metadata_items.find(ColorPlan::k_metadata_key); found != model.model_info->metadata_items.end())
            if (const auto plan = ColorPlan::from_json(found->second))
                m_plan = *plan;

    // The spools, and which toolhead of the selected printer each is on.
    std::string host;
    if (const PresetBundle *bundle = wxGetApp().preset_bundle) {
        const Preset &printer = bundle->printers.get_edited_preset();
        if (printer.config.has("print_host"))
            host = U1Jobs::printer_key(printer.config.opt_string("print_host"));
        m_printer_name = printer.name;
        m_has_printer  = !host.empty();
    }
    bool                     damaged = false;
    const Spools::Inventory inventory = Spools::Inventory::load(Spools::inventory_path(), &damaged);
    for (const Spools::Spool &spool : inventory.spools()) {
        if (spool.archived || spool.color.empty())
            continue;
        SpoolPicker::Candidate c;
        c.number = spool.number;
        c.name   = spool.name;
        c.color  = spool.color;
        if (spool.location.kind == Spools::Location::Kind::Printer && !host.empty() && U1Jobs::same_printer(U1Jobs::printer_key(spool.location.place), host))
            c.loaded_slot = spool.location.slot;
        m_candidates.push_back(std::move(c));
    }
    build();
}

void SpoolPickerDialog::build()
{
    using namespace NIALook;
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    m_content   = new wxBoxSizer(wxVERTICAL);
    m_content->Add(text(m_body, _L("A list only: nothing in the project or on the printer changes."), Role::Note), 0, wxBOTTOM, FromDIP(kGap));

    if (!m_has_printer)
        m_content->Add(text(m_body, _L("The selected printer has no address, so what is loaded on it is not known: the swaps are not worked out."), Role::Note, 520), 0, wxBOTTOM, FromDIP(kGap));
    if (m_plan.empty())
        m_content->Add(text(m_body, _L("This project has no color plan yet. AI auto-paint and the color matcher save one when they paint, so the spools can be ranked against the colors wanted."), Role::Body, 520), 0);
    else if (m_candidates.empty())
        m_content->Add(text(m_body, _L("The spool list has no spools with a color. Add your spools in the Spools window first."), Role::Body, 520), 0);
    else {
        m_content->Add(text(m_body, _L("Choose from"), Role::FigureLabel), 0, wxBOTTOM, FromDIP(kSmall));
        auto *pool = new ::ComboBox(m_body, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(320), -1), 0, nullptr, wxCB_READONLY);
        pool->Append(_L("All my spools"));
        pool->Append(_L("Only what is loaded now"));
        pool->Append(_L("What is loaded now, with up to two swaps"));
        pool->SetSelection(m_pool);
        pool->Bind(wxEVT_COMBOBOX, [this, pool](wxCommandEvent &e) {
            m_pool = pool->GetSelection();
            rebuild_rows();
            e.Skip();
        });
        m_content->Add(pool, 0, wxBOTTOM, FromDIP(kPad));
        m_rows = new wxBoxSizer(wxVERTICAL);
        m_content->Add(m_rows, 1, wxEXPAND);
        rebuild_rows();
    }
    m_body->SetSizer(m_content);

    auto *buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer(1);
    ::Button *close = NIALook::button(this, _L("Close"));
    close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    buttons->Add(close, 0);
    sizer->Add(m_body, 1, wxEXPAND);
    sizer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(NIALook::kPad));
    m_buttons = buttons;
    SetSizer(sizer);
    fit_to_screen();
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
}

void SpoolPickerDialog::rebuild_rows()
{
    using namespace NIALook;
    if (m_rows == nullptr)
        return;
    m_rows->Clear(true);
    SpoolPicker::Options options;
    options.pool  = m_pool == 1 ? SpoolPicker::Pool::LoadedOnly : m_pool == 2 ? SpoolPicker::Pool::LoadedPlusSwaps : SpoolPicker::Pool::All;
    options.swaps = 2;
    const std::vector<SpoolPicker::Loadout> loadouts = SpoolPicker::pick(m_plan, m_candidates, options);
    if (loadouts.empty())
        m_rows->Add(text(m_body, _L("No four spools to rank. Load spools on the printer, or choose from all of them."), Role::Note, 520), 0);
    int shown = 0;
    for (const SpoolPicker::Loadout &loadout : loadouts) {
        wxBoxSizer *content = nullptr;
        StaticBox  *box     = card(m_body, loadout.loaded_now ? _L("Loaded now") : format_wxstr(_L("Choice %1%"), ++shown), content);
        auto       *spools  = new wxBoxSizer(wxHORIZONTAL);
        for (const int c : loadout.spools) {
            const SpoolPicker::Candidate &cand = m_candidates[size_t(c)];
            auto *one = new wxBoxSizer(wxVERTICAL);
            one->Add(new wxStaticBitmap(box, wxID_ANY, swatch_bitmap(cand.color, FromDIP(28))), 0, wxALIGN_CENTER_HORIZONTAL);
            one->Add(text(box, from_u8(cand.name), Role::Note, 110), 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, FromDIP(kSmall));
            spools->Add(one, 0, wxRIGHT, FromDIP(kPad));
        }
        content->Add(spools, 0, wxBOTTOM, FromDIP(kGap));
        // TRN %1% is a number: how far the colors are from the colors wanted (CIE76), lower is closer.
        content->Add(text(box, format_wxstr(_L("Off by %1% on average (lower is closer)"), wxString::Format("%.1f", loadout.error)), Role::Body, 460), 0);
        if (loadout.rules_kept)
            content->Add(text(box, m_plan.rules.empty() ? _L("No color rules to keep") : _L("Keeps every color rule"), Role::Good, 460), 0);
        else
            for (const size_t r : loadout.broken_rules) {
                const ColorPlan::Rule &rule = m_plan.rules[r];
                wxString                why;
                switch (rule.kind) {
                // TRN %1% is a part of the model, %2% the name of a spool.
                case ColorPlan::Rule::Kind::OnSpool:  why = format_wxstr(_L("breaks the rule: %1% is always on %2%, which is not in this set"), from_u8(rule.part), from_u8(rule.spool)); break;
                // TRN %1% and %2% are parts of the model.
                case ColorPlan::Rule::Kind::Distinct: why = format_wxstr(_L("breaks the rule: %1% and %2% would look alike"), from_u8(rule.part), from_u8(rule.other)); break;
                default: why = _L("breaks a color rule"); break;
                }
                content->Add(text(box, why, Role::Danger, 460), 0);
            }
        wxString swaps;
        if (!m_has_printer)
            swaps = wxString();
        else if (loadout.swaps.empty())
            swaps = _L("No swaps: the printer already has these loaded");
        else
            // TRN %1% is a number of spools to change on the printer.
            swaps = format_wxstr(_L_PLURAL("%1% spool to swap on the printer", "%1% spools to swap on the printer", loadout.swaps.size()), loadout.swaps.size());
        if (!swaps.IsEmpty())
            content->Add(text(box, swaps, Role::Note, 460), 0, wxBOTTOM, FromDIP(kGap));
        if (m_has_printer && !loadout.swaps.empty()) {
            ::Button *show = NIALook::button(box, _L("Show the swaps"));
            show->Bind(wxEVT_BUTTON, [this, loadout](wxCommandEvent &) { show_swaps(loadout); });
            content->Add(show, 0);
        }
        m_rows->Add(box, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));
    }
    m_body->Layout();
    m_body->FitInside();
    NIALook::retheme(m_body);
}

// Lists what to change; touches nothing.
void SpoolPickerDialog::show_swaps(const SpoolPicker::Loadout &loadout)
{
    wxString lines;
    for (size_t t = 0; t < loadout.spools.size(); ++t) {
        const SpoolPicker::Candidate &cand = m_candidates[size_t(loadout.spools[t])];
        if (std::find(loadout.swaps.begin(), loadout.swaps.end(), int(t)) == loadout.swaps.end())
            continue;
        // TRN %1% is a toolhead number, %2% the name of a spool.
        lines += format_wxstr(_L("Toolhead %1%: put in %2%"), int(t) + 1, from_u8(cand.name)) + "\n";
    }
    show_info(this, lines, _L("Swaps"));
}

void SpoolPickerDialog::fit_to_screen()
{
    m_body->Layout();
    m_body->FitInside();
    const wxSize content = m_content->GetMinSize();
    const wxSize screen  = wxGetDisplaySize();
    const int    rest_y  = m_buttons->GetMinSize().y + FromDIP(2 * NIALook::kPad) + FromDIP(64);
    const int    width   = std::min(content.x + FromDIP(24), screen.x * 9 / 10);
    const int    height  = std::min(content.y, screen.y * 9 / 10 - rest_y);
    m_body->SetMinSize(wxSize(width, std::max(FromDIP(120), height)));
    GetSizer()->SetSizeHints(this);
    Fit();
    Layout();
}

void SpoolPickerDialog::on_dpi_changed(const wxRect &)
{
    fit_to_screen();
    Refresh();
}

void SpoolPickerDialog::on_sys_color_changed() { NIALook::retheme(this); }

}} // namespace Slic3r::GUI
