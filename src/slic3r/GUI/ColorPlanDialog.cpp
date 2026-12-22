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
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {

constexpr int k_picture = 220; // DIP, the side of a picture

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

// The painted model as it is predicted to print: every object, each face in the color of the slot it is painted with (a
// face left alone in the color of its object's own filament), seen from the front and the back.
std::vector<wxImage> predicted_views(const std::vector<std::string> &slot_colors, int size)
{
    Model &model = wxGetApp().plater()->model();
    indexed_triangle_set                    all;
    std::vector<SemanticPaint::FaceColor>   colors;
    const std::string                       grey = "#B0B0B0";
    for (const ModelObject *object : model.objects) {
        if (object->instances.empty())
            continue;
        const Transform3d instance_matrix = object->instances.front()->get_transformation().get_matrix();
        for (const ModelVolume *volume : object->volumes) {
            if (!volume->is_model_part())
                continue;
            const Transform3d matrix = instance_matrix * volume->get_matrix();
            TriangleSelector  selector(volume->mesh());
            const int         max_state = int(slot_colors.size());
            if (!volume->mmu_segmentation_facets.empty())
                selector.deserialize(volume->mmu_segmentation_facets.get_data(), false, EnforcerBlockerType(std::max(max_state, 1)));
            const int own = std::clamp(volume->extruder_id(), 1, std::max(max_state, 1));
            for (int state = 0; state <= max_state; ++state) {
                const indexed_triangle_set part = selector.get_facets_strict(EnforcerBlockerType(state));
                if (part.indices.empty())
                    continue;
                const std::string &hex = state == 0 ? (size_t(own - 1) < slot_colors.size() ? slot_colors[size_t(own - 1)] : grey) :
                                                       slot_colors[size_t(state - 1)];
                const SemanticPaint::FaceColor c = face_color(hex);
                const int base = int(all.vertices.size());
                for (const Vec3f &v : part.vertices)
                    all.vertices.push_back((matrix * v.cast<double>()).cast<float>());
                for (const stl_triangle_vertex_indices &t : part.indices) {
                    all.indices.emplace_back(t[0] + base, t[1] + base, t[2] + base);
                    colors.push_back(c);
                }
            }
        }
    }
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
    SetSizer(sizer);
    NIALook::fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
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

void ColorPlanDialog::on_dpi_changed(const wxRect &)
{
    NIALook::fit_window(this, m_body);
    Refresh();
}

void ColorPlanDialog::on_sys_color_changed() { NIALook::retheme(this); }

}} // namespace Slic3r::GUI
