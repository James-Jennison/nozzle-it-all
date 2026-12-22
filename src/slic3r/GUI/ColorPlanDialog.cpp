#include "ColorPlanDialog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include <wx/bitmap.h>
#include <wx/filedlg.h>
#include <wx/image.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>

#include "libslic3r/ColorDecomposeRecipe.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PaintedPreview.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/SemanticPaint.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosManager.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {

constexpr int k_picture = 220; // DIP, the side of a picture

// A filament preset that came in a project is named "Name(project.3mf)": the spool's name is what comes before.
std::string spool_name(std::string name)
{
    const size_t open = name.rfind('(');
    if (open != std::string::npos && open > 0 && name.size() > 5 && name.compare(name.size() - 5, 5, ".3mf)") == 0)
        name.erase(open);
    return name;
}

wxColour colour_of(const std::string &hex)
{
    ColorDecomposeRgb rgb;
    if (!color_decompose_hex_to_rgb(hex, rgb))
        return wxColour(200, 200, 200);
    return wxColour(rgb.r, rgb.g, rgb.b);
}

SemanticPaint::FaceColor face_color(const std::string &hex)
{
    const wxColour c = colour_of(hex);
    return {static_cast<unsigned char>(c.Red()), static_cast<unsigned char>(c.Green()), static_cast<unsigned char>(c.Blue())};
}

// The painted model as it is predicted to print, seen from the front and the back.
std::vector<wxImage> predicted_views(const std::vector<std::string> &slot_colors, int size)
{
    std::vector<const ModelObject *> objects;
    for (const ModelObject *object : wxGetApp().plater()->model().objects)
        objects.push_back(object);
    indexed_triangle_set                  all;
    std::vector<SemanticPaint::FaceColor> colors;
    PaintedPreview::collect(objects, slot_colors, all, colors);
    std::vector<wxImage> out;
    if (all.indices.empty())
        return out;
    for (const SemanticPaint::View &view : SemanticPaint::draft_views()) {
        if (view.name != "front" && view.name != "back")
            continue;
        const SemanticPaint::Image image = SemanticPaint::render_draft(all, view, colors, size);
        if (image.width <= 0 || image.height <= 0)
            continue;
        wxImage wx(image.width, image.height, false);
        std::copy(image.rgb.begin(), image.rgb.end(), wx.GetData());
        out.push_back(wx);
    }
    return out;
}

wxBitmap fitted(const wxImage &image, int side)
{
    if (!image.IsOk())
        return wxBitmap();
    const double scale = double(side) / std::max(image.GetWidth(), image.GetHeight());
    return wxBitmap(image.Scale(std::max(1, int(image.GetWidth() * scale)), std::max(1, int(image.GetHeight() * scale)), wxIMAGE_QUALITY_HIGH));
}

} // namespace

// Asks for one rule: its kind, the parts or spool it is about. The answer is read with rule().
class ColorRuleDialog : public DPIDialog
{
public:
    ColorRuleDialog(wxWindow *parent, const std::vector<std::string> &parts, const std::vector<std::string> &spools)
        : DPIDialog(parent, wxID_ANY, _L("Add a color rule"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
        , m_parts(parts), m_spools(spools)
    {
        using namespace NIALook;
        SetFont(Label::Body_14);
        SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        const int width = FromDIP(320);
        const auto combo = [&](const wxString &label, ::ComboBox *&box) {
            sizer->Add(text(this, label, Role::FigureLabel), 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(kPad));
            box = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(width, -1), 0, nullptr, wxCB_READONLY);
            sizer->Add(box, 0, wxLEFT | wxRIGHT, FromDIP(kPad));
        };
        combo(_L("Rule"), m_kind);
        m_kind->Append(_L("A part is always on a spool"));
        m_kind->Append(_L("Two parts are different colors"));
        m_kind->Append(_L("The lowest part of the model is one color"));
        m_kind->Append(_L("A part is never a mix"));
        m_kind->SetSelection(0);
        combo(_L("Part"), m_part);
        combo(_L("Other part (for different colors)"), m_other);
        combo(_L("Spool (for a part on a spool)"), m_spool);
        for (const std::string &name : parts) {
            m_part->Append(from_u8(name));
            m_other->Append(from_u8(name));
        }
        for (const std::string &name : spools)
            m_spool->Append(from_u8(name));
        if (!parts.empty()) {
            m_part->SetSelection(0);
            m_other->SetSelection(std::min<int>(1, int(parts.size()) - 1));
        }
        if (!spools.empty())
            m_spool->SetSelection(0);
        sizer->Add(text(this, _L("Height in mm of the lowest part (for one color)"), Role::FigureLabel), 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(kPad));
        m_height = new ::TextInput(this, "8", wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(width, -1));
        sizer->Add(m_height, 0, wxLEFT | wxRIGHT, FromDIP(kPad));
        auto *buttons = new DialogButtons(this, {"OK", "Cancel"});
        buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        sizer->Add(buttons, 0, wxEXPAND | wxTOP, FromDIP(kPad));
        SetSizerAndFit(sizer);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
        NIALook::retheme(this);
    }

    ColorPlan::Rule rule() const
    {
        ColorPlan::Rule r;
        r.kind = ColorPlan::Rule::Kind(std::clamp(m_kind->GetSelection(), 0, 3));
        const auto at = [](const std::vector<std::string> &v, int i) { return i >= 0 && size_t(i) < v.size() ? v[size_t(i)] : std::string(); };
        r.part  = at(m_parts, m_part->GetSelection());
        r.other = at(m_parts, m_other->GetSelection());
        r.spool = at(m_spools, m_spool->GetSelection());
        double mm = 0.;
        m_height->GetTextCtrl()->GetValue().ToDouble(&mm);
        r.below_mm = std::clamp(mm, 0., 1000.);
        return r;
    }
    bool usable() const
    {
        const ColorPlan::Rule r = rule();
        switch (r.kind) {
        case ColorPlan::Rule::Kind::OnSpool:  return !r.part.empty() && !r.spool.empty();
        case ColorPlan::Rule::Kind::Distinct: return !r.part.empty() && !r.other.empty() && r.part != r.other;
        case ColorPlan::Rule::Kind::OneColor: return r.below_mm > 0.;
        case ColorPlan::Rule::Kind::NeverMix: return !r.part.empty();
        }
        return false;
    }

protected:
    void on_dpi_changed(const wxRect &) override { Fit(); Refresh(); }
    void on_sys_color_changed() override { NIALook::retheme(this); }

private:
    std::vector<std::string> m_parts, m_spools;
    ::ComboBox              *m_kind{nullptr}, *m_part{nullptr}, *m_other{nullptr}, *m_spool{nullptr};
    ::TextInput             *m_height{nullptr};
};

ColorPlanDialog::ColorPlanDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("How it will really look"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    Model &model = wxGetApp().plater()->model();
    if (model.model_info != nullptr)
        if (const auto found = model.model_info->metadata_items.find(ColorPlan::k_metadata_key); found != model.model_info->metadata_items.end())
            if (const auto plan = ColorPlan::from_json(found->second)) {
                m_plan     = *plan;
                m_has_plan = !m_plan.empty();
            }
    build();
}

void ColorPlanDialog::build()
{
    using namespace NIALook;
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    m_content   = new wxBoxSizer(wxVERTICAL);
    m_content->Add(text(m_body, _L("Predicted, not printed."), Role::Note), 0, wxBOTTOM, FromDIP(kGap));

    if (!m_has_plan) {
        m_content->Add(text(m_body, _L("This project has no color plan yet. AI auto-paint and the color matcher save one when they paint, so the colors wanted can be set against the colors predicted."),
                            Role::Body, 520),
                       0);
    } else {
        const std::vector<std::string> slots = wxGetApp().plater()->get_extruder_colors_from_plater_config();
        const double layer_height            = wxGetApp().preset_bundle->prints.get_edited_preset().config.opt_float("layer_height");
        const ColorPlan::Evaluation eval     = ColorPlan::evaluate(m_plan, slots, layer_height);

        // The reference picture beside the predicted model, front and back.
        auto *pictures = new wxBoxSizer(wxHORIZONTAL);
        wxImage reference;
        if (!m_plan.reference.empty())
            reference.LoadFile(from_u8(m_plan.reference));
        auto *reference_box = new wxBoxSizer(wxVERTICAL);
        reference_box->Add(text(m_body, _L("Reference"), Role::FigureLabel), 0, wxBOTTOM, FromDIP(kSmall));
        if (reference.IsOk())
            reference_box->Add(new wxStaticBitmap(m_body, wxID_ANY, fitted(reference, FromDIP(k_picture))), 0);
        else if (m_plan.reference.empty())
            reference_box->Add(text(m_body, _L("No reference picture chosen."), Role::Note, k_picture), 0);
        else
            // TRN %1% is the path of a picture file.
            reference_box->Add(text(m_body, format_wxstr(_L("The reference picture could not be read: %1%"), from_u8(m_plan.reference)), Role::Warn, k_picture), 0);
        ::Button *choose = button(m_body, reference.IsOk() ? _L("Change picture") : _L("Choose picture"));
        choose->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { choose_reference(); });
        reference_box->Add(choose, 0, wxTOP, FromDIP(kGap));
        pictures->Add(reference_box, 0, wxRIGHT, FromDIP(kPad));
        const std::vector<wxImage> views = predicted_views(slots, 512);
        for (size_t i = 0; i < views.size(); ++i) {
            auto *box = new wxBoxSizer(wxVERTICAL);
            box->Add(text(m_body, i == 0 ? _L("Predicted, front") : _L("Predicted, back"), Role::FigureLabel), 0, wxBOTTOM, FromDIP(kSmall));
            box->Add(new wxStaticBitmap(m_body, wxID_ANY, fitted(views[i], FromDIP(k_picture))), 0);
            pictures->Add(box, 0, wxRIGHT, FromDIP(kPad));
        }
        m_content->Add(pictures, 0, wxBOTTOM, FromDIP(kPad));

        // What to look at before printing.
        wxString warn;
        if (eval.misses > 0)
            // TRN %1% is a number of parts.
            warn += format_wxstr(_L_PLURAL("%1% part is a large miss from its target color.", "%1% parts are large misses from their target colors.", eval.misses), eval.misses);
        if (eval.striped > 0)
            // TRN %1% is a number of mixes.
            warn += (warn.IsEmpty() ? wxString() : wxString(" ")) +
                    format_wxstr(_L_PLURAL("%1% mix is printed in whole layers, in turns, and is likely to show stripes.",
                                           "%1% mixes are printed in whole layers, in turns, and are likely to show stripes.", eval.striped), eval.striped);
        if (!warn.IsEmpty())
            m_content->Add(text(m_body, warn, Role::Warn, 560), 0, wxBOTTOM, FromDIP(kPad));
        else
            m_content->Add(text(m_body, _L("Every part is within reach of its target color, and no mix is likely to stripe."), Role::Good, 560), 0, wxBOTTOM, FromDIP(kPad));

        // The parts.
        auto *grid = new wxFlexGridSizer(6, FromDIP(kGap), FromDIP(kPad));
        grid->AddGrowableCol(5, 1);
        for (const wxString &head : {_L("Part"), _L("Target"), _L("Predicted"), _L("Off by"), _L("Surface"), _L("Recipe")})
            grid->Add(text(m_body, head, Role::FigureLabel), 0);
        // A swatch is a small picture of one color: a window with a background color is repainted in the dialog's own by
        // the theme, a bitmap is not.
        const auto swatch = [&](const std::string &hex) {
            const int side = FromDIP(18);
            wxImage   image(side, side);
            const wxColour c = colour_of(hex);
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x) {
                    const bool edge = x == 0 || y == 0 || x == side - 1 || y == side - 1;
                    image.SetRGB(x, y, edge ? 110 : c.Red(), edge ? 110 : c.Green(), edge ? 110 : c.Blue());
                }
            return new wxStaticBitmap(m_body, wxID_ANY, wxBitmap(image));
        };
        for (const ColorPlan::Row &row : eval.rows) {
            grid->Add(text(m_body, from_u8(row.part.name), Role::Body, 160), 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(swatch(row.part.target_hex), 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(swatch(row.predicted_hex), 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(text(m_body, wxString::Format("%d", int(std::lround(row.off))), row.big_miss ? Role::Danger : Role::Body), 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(text(m_body, wxString::Format("%d%%", int(std::lround(row.part.share * 100.))), Role::Body), 0, wxALIGN_CENTER_VERTICAL);
            wxString recipe = from_u8(row.part.recipe);
            if (row.stripes)
                // TRN %1% is a distance in mm such as "0.5".
                recipe += (recipe.IsEmpty() ? wxString() : wxString(", ")) + format_wxstr(_L("stripes likely, the smaller part comes back about every %1% mm"), wxString::Format("%.1f", row.period));
            const wxString how = row.part.evidence == ColorPlan::Evidence::Printed ? _L("seen printed") :
                                 row.part.evidence == ColorPlan::Evidence::UnfittedKit ? _L("unfitted kit") : _L("predicted only");
            recipe += (recipe.IsEmpty() ? wxString() : wxString(", ")) + how;
            grid->Add(text(m_body, recipe, row.stripes ? Role::Warn : Role::Body, 300), 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        }
        m_content->Add(grid, 0, wxEXPAND);
        rules_card();
    }
    m_body->SetSizer(m_content);

    auto *buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer(1);
    ::Button *close = NIALook::button(this, _L("Close"));
    close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_next = Next::Close; EndModal(wxID_CANCEL); });
    buttons->Add(close, 0, wxRIGHT, FromDIP(kGap));
    if (m_has_plan) {
        ::Button *fix = NIALook::button(this, _L("Fix these parts"));
        fix->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_next = Next::FixParts; EndModal(wxID_OK); });
        buttons->Add(fix, 0, wxRIGHT, FromDIP(kGap));
        ::Button *go = NIALook::button(this, _L("Continue to print"), true);
        go->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_next = Next::Print; EndModal(wxID_OK); });
        buttons->Add(go, 0);
    }
    sizer->Add(m_body, 1, wxEXPAND);
    sizer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(NIALook::kPad));
    m_buttons = buttons;
    SetSizer(sizer);
    fit_to_screen();
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
}

void ColorPlanDialog::rules_card()
{
    using namespace NIALook;
    const std::vector<std::string> colors = wxGetApp().plater()->get_extruder_colors_from_plater_config();
    std::vector<std::string>       names;
    const std::vector<std::string> &presets = wxGetApp().preset_bundle->filament_presets;
    for (size_t i = 0; i < colors.size(); ++i)
        names.push_back(i < presets.size() ? spool_name(presets[i]) : "Mixed filament " + std::to_string(i + 1));
    std::vector<const ModelObject *> objects;
    for (const ModelObject *object : wxGetApp().plater()->model().objects)
        objects.push_back(object);
    const std::vector<ColorPlan::RuleResult> results = ColorPlan::check_rules(m_plan, names, colors, [&](double below_mm) { return PaintedPreview::slots_below(objects, colors, below_mm); });

    wxBoxSizer *content = nullptr;
    StaticBox  *card_box = card(m_body, _L("Color rules"), content);
    if (m_plan.rules.empty())
        content->Add(text(card_box, _L("No rules yet. A rule is kept with the project, for example that skin is always on one spool."), Role::Note, 520), 0, wxBOTTOM, FromDIP(kGap));
    for (size_t i = 0; i < m_plan.rules.size() && i < results.size(); ++i) {
        const ColorPlan::Rule      &rule   = m_plan.rules[i];
        const ColorPlan::RuleResult &result = results[i];
        const wxString part = from_u8(rule.part), other = from_u8(rule.other), spool = from_u8(rule.spool);
        wxString sentence;
        switch (rule.kind) {
        // TRN %1% is a part of the model, %2% the name of a spool.
        case ColorPlan::Rule::Kind::OnSpool:  sentence = format_wxstr(_L("%1% is always on %2%"), part, spool); break;
        // TRN %1% and %2% are parts of the model.
        case ColorPlan::Rule::Kind::Distinct: sentence = format_wxstr(_L("%1% and %2% are different colors"), part, other); break;
        // TRN %1% is a height in millimeters.
        case ColorPlan::Rule::Kind::OneColor: sentence = format_wxstr(_L("Everything below %1% mm is one color"), wxString::Format("%.1f", rule.below_mm)); break;
        // TRN %1% is a part of the model.
        case ColorPlan::Rule::Kind::NeverMix: sentence = format_wxstr(_L("%1% is never a mix"), part); break;
        }
        wxString state;
        Role     role = Role::Note;
        if (result.state == ColorPlan::RuleResult::State::Kept) {
            state = _L("kept");
            role  = Role::Good;
        } else if (result.state == ColorPlan::RuleResult::State::NotChecked) {
            state = _L("not checked: a part or the painting could not be read");
        } else {
            role = Role::Danger;
            switch (rule.kind) {
            // TRN %1% is the name of a filament.
            case ColorPlan::Rule::Kind::OnSpool:  state = format_wxstr(_L("broken: it is on %1%"), from_u8(result.found)); break;
            // TRN %1% and %2% are the names of filaments.
            case ColorPlan::Rule::Kind::Distinct: state = format_wxstr(_L("broken: %1% and %2% look alike or are one filament"), from_u8(result.found), from_u8(result.found2)); break;
            // TRN %1% and %2% are the names of filaments.
            case ColorPlan::Rule::Kind::OneColor: state = format_wxstr(_L("broken: it is %1% and %2%"), from_u8(result.found), from_u8(result.found2)); break;
            // TRN %1% describes a mix.
            case ColorPlan::Rule::Kind::NeverMix: state = format_wxstr(_L("broken: it is %1%"), from_u8(result.found)); break;
            }
        }
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        auto *words = new wxBoxSizer(wxVERTICAL);
        words->Add(text(card_box, sentence, Role::Body, 380), 0);
        words->Add(text(card_box, state, role, 380), 0);
        row->Add(words, 1, wxALIGN_CENTER_VERTICAL);
        ::Button *remove = button(card_box, _L("Remove"));
        remove->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent &) { remove_rule(i); });
        row->Add(remove, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(kGap));
        content->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    }
    ::Button *add = button(card_box, _L("Add rule"));
    add->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { add_rule(); });
    content->Add(add, 0, wxTOP, FromDIP(kSmall));
    m_content->Add(card_box, 0, wxEXPAND | wxTOP, FromDIP(kPad));
}

void ColorPlanDialog::add_rule()
{
    std::vector<std::string> parts;
    for (const ColorPlan::Part &p : m_plan.parts)
        parts.push_back(p.name);
    std::vector<std::string>       spools;
    const std::vector<std::string> &presets = wxGetApp().preset_bundle->filament_presets;
    for (const std::string &name : presets)
        spools.push_back(spool_name(name));
    ColorRuleDialog dialog(this, parts, spools);
    if (dialog.ShowModal() != wxID_OK || !dialog.usable())
        return;
    m_plan.rules.push_back(dialog.rule());
    save_plan();
    EndModal(wxID_REFRESH);
}

void ColorPlanDialog::remove_rule(size_t index)
{
    if (index >= m_plan.rules.size())
        return;
    m_plan.rules.erase(m_plan.rules.begin() + std::ptrdiff_t(index));
    save_plan();
    EndModal(wxID_REFRESH);
}

void ColorPlanDialog::choose_reference()
{
    wxFileDialog dialog(this, _L("Choose the reference picture"), wxEmptyString, wxEmptyString, "Pictures (*.png;*.jpg;*.jpeg;*.webp)|*.png;*.jpg;*.jpeg;*.webp", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() != wxID_OK)
        return;
    m_plan.reference = into_u8(dialog.GetPath());
    save_plan();
    // Shown again with the picture: the window is rebuilt.
    EndModal(wxID_REFRESH);
}

void ColorPlanDialog::save_plan()
{
    Model &model = wxGetApp().plater()->model();
    if (model.model_info == nullptr)
        model.model_info = std::make_shared<ModelInfo>();
    model.model_info->metadata_items[ColorPlan::k_metadata_key] = ColorPlan::to_json(m_plan);
    wxGetApp().plater()->set_plater_dirty(true);
}

// The window as large as its content, up to nine tenths of the screen; past that the body scrolls and the buttons stay in view.
// (NIALook::fit_window measures what the window needs besides its body from the window's size now, which is not yet a size at
// construction: here it is the buttons' row and the frame.)
void ColorPlanDialog::fit_to_screen()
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

void ColorPlanDialog::on_dpi_changed(const wxRect &)
{
    fit_to_screen();
    Refresh();
}

void ColorPlanDialog::on_sys_color_changed() { NIALook::retheme(this); }

}} // namespace Slic3r::GUI
