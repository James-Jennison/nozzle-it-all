#include "SwatchCardDialog.hpp"

#include <algorithm>
#include <string>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <vector>

#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/utils.h>

#include "libslic3r/Config.hpp"
#include "libslic3r/FilamentKit.hpp"
#include "libslic3r/FilamentMixer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/BuildVolume.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/CheckBox.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {
// A standing card: tiles kStandingTile mm square, kStandingColumns to a row. Short and wide, as its height sets the
// layers and so the tool changes and the prime tower (a 77 mm card of 14 mm tiles in rows of six sliced to 10 h 55 min,
// 73 g of it prime tower, on the Owner's U1).
constexpr int kStandingColumns = 9;
constexpr int kStandingTile    = 10;
constexpr int    kWidth       = 600;  ///< DIP, the text width
constexpr size_t kSlotLimit   = 32;   ///< filaments a project can hold
constexpr int    kPhotoWidth  = 560;
constexpr int    kPhotoHeight = 220;
constexpr double kMinSampleRadius  = 3.;   ///< px; smaller circles mean the clicks are not a row's two ends
constexpr double kMaxSavedFitError = 10.;  ///< mean dE76 past which a fit is shown but not saved

std::string now_id()
{
    const std::time_t t = std::time(nullptr);
    std::tm           local{};
#ifdef _WIN32
    const bool ok = localtime_s(&local, &t) == 0;
#else
    const bool ok = localtime_r(&t, &local) != nullptr;
#endif
    char buf[32];
    if (!ok || std::strftime(buf, sizeof(buf), "card-%Y%m%d-%H%M%S", &local) == 0)
        std::snprintf(buf, sizeof(buf), "card-%lld", static_cast<long long>(t));
    return buf;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------- card

SwatchCardDialog::SwatchCardDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Make a colour kit swatch card"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));

    PresetBundle &bundle = *wxGetApp().preset_bundle;
    if (Plater *plater = wxGetApp().plater()) {
        std::vector<std::string> colours, names, types;
        std::vector<size_t>      indices;
        plater->sidebar().collect_physical_filament_info(colours, names, types, &indices);
        for (size_t i = 0; i < colours.size() && i < indices.size(); ++i)
            m_physical.push_back({indices[i], i < names.size() ? names[i] : std::string(), colours[i]});
    }
    m_sublayer = bundle.prints.get_edited_preset().config.opt_bool("enable_mixed_color_sublayer");

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);
    b->Add(text(m_body, _L("A standing card of tiles: each filament alone and mixed with the others, every tile on its own mixed filament. A "
                           "mix alternates layers, so it shows on the card's face. Print it, photograph the face straight on in even light and "
                           "measure the photo (Measure a swatch card photo); NIA then predicts this kit's mixes from what your printer made."),
                Role::Body, kWidth),
           0, wxBOTTOM, FromDIP(kGap));
    if (m_physical.size() < 2) {
        b->Add(text(m_body, _L("Load at least two filaments in this project to make a card."), Role::Warn, kWidth), 0, wxBOTTOM, FromDIP(kGap));
    } else {
        b->Add(text(m_body, _L("Filaments in the kit (two to four)"), Role::Heading), 0, wxBOTTOM, FromDIP(kSmall));
        std::vector<std::pair<wxString, bool>> items;
        for (size_t i = 0; i < m_physical.size(); ++i)
            items.emplace_back(format_wxstr("%1%  %2%  %3%", m_physical[i].config_index + 1, from_u8(m_physical[i].name), from_u8(m_physical[i].hex)), i < 4);
        std::vector<wxColour> colours;
        for (const Physical &p : m_physical)
            colours.emplace_back(from_u8(p.hex));
        b->Add(check_list(m_body, items, m_checks, 5, colours), 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
        for (::CheckBox *c : m_checks)
            c->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent &e) { e.Skip(); CallAfter([this] { update_summary(); }); });

        auto *row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(text(m_body, _L("Kit name"), Role::Body), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
        const std::string printer = bundle.printers.get_edited_preset().name;
        m_name = new ::TextInput(m_body, from_u8(printer) + " " + _L("kit"), "", "", wxDefaultPosition, FromDIP(wxSize(320, -1)));
        row->Add(m_name, 1, wxALIGN_CENTER_VERTICAL);
        b->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
        m_summary = text(m_body, wxEmptyString, Role::Note, kWidth);
        b->Add(m_summary, 0, wxBOTTOM, FromDIP(kGap));
        b->Add(text(m_body, m_sublayer ? _L("Mixed color sublayer is on in this process, so the card also holds 10 % shares. Print the card with the "
                                            "same setting you print your models with.")
                                       : _L("Mixed color sublayer is off in this process, so no share is under 20 % (whole layers alternate). Turn it "
                                            "on before making the card if you print models with it."),
                    Role::Note, kWidth),
               0, wxBOTTOM, FromDIP(kGap));
        m_outcome = text(m_body, wxEmptyString, Role::Good, kWidth);
        b->Add(m_outcome, 0, wxBOTTOM, FromDIP(kGap));
    }
    m_body->SetSizer(b);
    sizer->Add(m_body, 1, wxEXPAND | wxALL, FromDIP(kPad));
    // The action in the bottom row, so it stays in view however small the screen.
    auto *buttons = new DialogButtons(this, {"Confirm", "Cancel"}, "Confirm");
    m_add         = buttons->GetCONFIRM();
    m_add->SetLabel(_L("Add the card to the plate"));
    m_add->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { add_card(); });
    m_add->Enable(m_physical.size() >= 2);
    buttons->GetCANCEL()->SetLabel(_L("Close"));
    buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(buttons, 0, wxEXPAND);
    SetSizerAndFit(sizer);
    update_summary();
    NIALook::fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
}

std::vector<size_t> SwatchCardDialog::chosen() const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < m_checks.size(); ++i)
        if (m_checks[i]->GetValue())
            out.push_back(i);
    return out;
}

SwatchCardDialog::Plan SwatchCardDialog::plan(const std::vector<size_t> &pick) const
{
    // Which tiles fit, decided before the project is touched: a tile whose mix is in the project already needs no new
    // filament; the others are taken, most useful first, while the project has room for them.
    Plan out;
    const DynamicPrintConfig &project = wxGetApp().preset_bundle->project_config;
    const size_t used = wxGetApp().preset_bundle->filament_presets.size();
    size_t       room = used < kSlotLimit ? kSlotLimit - used : 0;
    std::vector<std::pair<std::vector<unsigned int>, std::vector<int>>> planned; // new mixes already counted
    for (const SwatchTile &t : swatch_card_tiles(pick.size(), m_sublayer, kMaxSwatchTiles)) {
        if (t.filaments.size() > 1) {
            std::vector<unsigned int> components;
            for (size_t f : t.filaments)
                components.push_back(unsigned(m_physical[pick[f]].config_index + 1));
            const bool there = find_fixed_mixed_filament(project, components, t.ratios) >= 0 ||
                               std::find(planned.begin(), planned.end(), std::make_pair(components, t.ratios)) != planned.end();
            if (!there) {
                if (room == 0) {
                    out.cut = true;
                    break;
                }
                --room;
                ++out.new_mixes;
                planned.emplace_back(components, t.ratios);
            }
        }
        out.tiles.push_back(t);
    }
    return out;
}

void SwatchCardDialog::update_summary()
{
    if (m_summary == nullptr || m_add == nullptr)
        return;
    const std::vector<size_t> pick = chosen();
    if (pick.size() < 2 || pick.size() > 4) {
        m_summary->SetLabel(_L("Choose two, three or four filaments."));
        NIALook::set_role(m_summary, NIALook::Role::Warn);
        m_add->Enable(false);
    } else {
        const Plan   p     = plan(pick);
        const size_t tiles = p.tiles.size();
        const int    cols  = int(std::max<size_t>(1, std::min<size_t>(kStandingColumns, tiles)));
        const int    rows  = int((tiles + cols - 1) / cols);
        // A standing card (add_card): tiles touching, on a 2 mm foot, with a 5 mm block on top.
        // TRN %1% tiles, %2% the card's width and %3% its height in mm, %4% mixed filaments added
        wxString s = format_wxstr(_L("%1% tiles on a standing card about %2% mm wide and %3% mm tall; %4% mixed filaments are added to the project."),
                                  tiles, cols * kStandingTile, rows * kStandingTile + 2 + 5, p.new_mixes);
        // A kit tells its filaments apart by colour: two chosen with the same colour cannot be fitted.
        bool same_colour = false;
        for (size_t i = 0; i < pick.size(); ++i)
            for (size_t j = 0; j < i; ++j)
                same_colour = same_colour || wxColour(from_u8(m_physical[pick[i]].hex)) == wxColour(from_u8(m_physical[pick[j]].hex));
        const bool enough = tiles >= pick.size() + 3 && !same_colour;
        if (same_colour)
            s = _L("Two of the chosen filaments have the same colour. A kit tells its filaments apart by colour, so choose filaments of "
                   "different colours, or set each filament's colour first.");
        else if (!enough)
            s = _L("The project has no room for enough mixed filaments to make a card. Remove some mixed filaments and try again.");
        else if (p.cut)
            s += " " + _L("The project has room for only that many more filaments, so the least useful tiles are left out.");
        m_summary->SetLabel(s);
        NIALook::set_role(m_summary, enough ? NIALook::Role::Note : NIALook::Role::Warn);
        m_add->Enable(enough);
    }
    m_summary->Wrap(-1);
    m_summary->Wrap(FromDIP(kWidth));
    m_body->Layout();
    m_body->FitInside();
}

void SwatchCardDialog::add_card()
{
    Plater *plater = wxGetApp().plater();
    const std::vector<size_t> pick = chosen();
    if (plater == nullptr || pick.size() < 2 || pick.size() > 4)
        return;
    SwatchCard card;
    card.id       = now_id();
    card.kit_name = into_u8(m_name->GetTextCtrl()->GetValue()).empty() ? std::string("My kit") : into_u8(m_name->GetTextCtrl()->GetValue());
    card.sublayer = m_sublayer;
    for (size_t i : pick) {
        KitFilament f;
        f.name = m_physical[i].name;
        f.hex  = m_physical[i].hex;
        card.filaments.push_back(f);
        card.slots.push_back(int(m_physical[i].config_index) + 1);
    }
    // The tiles that fit, planned before anything changes; the card's layout is kept first, so a card is only put on the
    // plate when a photo of it can be measured.
    const Plan p = plan(pick);
    if (p.tiles.size() < card.filaments.size() + 3) {
        show_outcome(_L("The project has no room for enough mixed filaments to make a card. Remove some mixed filaments and try again."), false);
        return;
    }
    // The card must fit this printer: its width and foot on the bed, kept 10 mm from the edges as the prime tower is,
    // and its height under the printable height. Checked before anything changes.
    {
        const int    cols   = int(std::min<size_t>(kStandingColumns, p.tiles.size()));
        const int    rows   = int((p.tiles.size() + size_t(cols) - 1) / size_t(cols));
        const double width  = double(cols * kStandingTile);
        const double depth  = 24.;                                 // the foot, front to back
        const double height = double(rows * kStandingTile) + 2. + 5.; // foot, tiles, the mark on top
        const BoundingBoxf bed = plater->build_volume().bounding_volume2d();
        const DynamicPrintConfig &full = wxGetApp().preset_bundle->full_config();
        const double              top  = full.has("printable_height") ? full.opt_float("printable_height") : 0.;
        if (width > bed.size().x() - 20. || depth > bed.size().y() - 20. || (top > 0. && height > top)) {
            show_outcome(format_wxstr(_L("This card (%1% x %2% x %3% mm) does not fit this printer (bed %4% x %5% mm, %6% mm high). "
                                         "Nothing was added."),
                                      width, depth, height, bed.size().x(), bed.size().y(), top),
                         false);
            return;
        }
    }
    card.tiles    = p.tiles;
    card.columns  = int(std::min<size_t>(kStandingColumns, card.tiles.size()));
    card.tile     = kStandingTile;
    // Standing: a mix alternates layers, so it shows on a printed wall; a top surface is only the last layer's filament.
    card.standing = true;
    card.pitch    = card.tile; // the tiles touch, one wall
    card.height   = 4.;        // the wall's thickness
    if (!save_swatch_card(card, swatch_cards_dir())) {
        show_outcome(_L("The card's layout could not be saved, so nothing was added: a photo of it could not be measured."), false);
        return;
    }
    // Each tile's filament: a plain one, or a mixed one made (or found) for it. The plan left room for every one; should
    // one still fail, the mixed filaments this attempt made are removed again, so a refused card changes nothing.
    const size_t     slots_before = wxGetApp().preset_bundle->filament_presets.size();
    std::vector<int> extruders;
    for (const SwatchTile &t : card.tiles) {
        if (t.filaments.size() == 1) {
            extruders.push_back(card.slots[t.filaments[0]]);
            continue;
        }
        std::vector<unsigned int> components;
        for (size_t f : t.filaments)
            components.push_back(unsigned(card.slots[f]));
        const int idx = plater->sidebar().ensure_mixed_filament(components, t.ratios);
        extruders.push_back(idx >= 0 ? idx + 1 : 0);
    }
    if (std::find(extruders.begin(), extruders.end(), 0) != extruders.end()) {
        // Not expected after the plan; the card is not added rather than printed with tiles on the wrong filament.
        std::vector<int> made;
        for (int e : extruders)
            if (e > int(slots_before))
                made.push_back(e - 1);
        std::sort(made.begin(), made.end());
        made.erase(std::unique(made.begin(), made.end()), made.end());
        for (auto it = made.rbegin(); it != made.rend(); ++it) // newest first, so the others keep their numbers
            plater->sidebar().delete_filament(size_t(*it), -1);
        remove_swatch_card(card.id, swatch_cards_dir()); // no card on the plate, so no layout to measure
        show_outcome(_L("A mixed filament for the card could not be made, so nothing was added and the mixed filaments made for it were "
                        "removed again."),
                     false);
        return;
    }

    // One wall of touching tiles seen from the front (-Y): tile 1 at the top left, rows going down, on a foot so it stands;
    // a small block on top of the wall above tile 1 (on its filament) shows which tile it is.
    std::vector<TriangleMesh> meshes;
    std::vector<wxString>     names;
    std::vector<int>          part_extruders;
    const int    rows  = int((card.tiles.size() + size_t(card.columns) - 1) / size_t(card.columns));
    const double foot  = 2.;  // mm, the foot's height
    const double depth = 24.; // mm, the foot's depth, front to back
    const double width = card.columns * card.tile;
    for (size_t i = 0; i < card.tiles.size(); ++i) {
        TriangleMesh m(its_make_cube(card.tile, card.height, card.tile));
        const int    col = int(i) % card.columns, row = int(i) / card.columns;
        m.translate(float(col * card.tile), 0.f, float(foot + (rows - 1 - row) * card.tile));
        meshes.push_back(std::move(m));
        names.push_back(format_wxstr(_L("Tile %1%"), i + 1));
        part_extruders.push_back(extruders[i]);
    }
    {
        TriangleMesh m(its_make_cube(width, depth, foot));
        m.translate(0.f, float(card.height / 2. - depth / 2.), 0.f);
        meshes.push_back(std::move(m));
        names.push_back(_L("Foot"));
        part_extruders.push_back(card.slots.back()); // the kit's last filament: it shows in no tile's face
    }
    if (const int last_row = int(card.tiles.size()) % card.columns; last_row != 0) {
        // The bottom row is short: a plain block fills the rest of it, so the full rows above stand on something and do
        // not hang out over nothing (Orca's "floating cantilever"). It is not a tile; the photo is read at tile centres.
        TriangleMesh m(its_make_cube((card.columns - last_row) * card.tile, card.height, card.tile));
        m.translate(float(last_row * card.tile), 0.f, float(foot));
        meshes.push_back(std::move(m));
        names.push_back(_L("Filler"));
        part_extruders.push_back(card.slots.back());
    }
    {
        const double mark = 5.;
        TriangleMesh m(its_make_cube(mark, card.height, mark));
        m.translate(float(card.tile / 2. - mark / 2.), 0.f, float(foot + rows * card.tile));
        meshes.push_back(std::move(m));
        names.push_back(_L("Tile 1 mark"));
        part_extruders.push_back(extruders[0]);
    }
    std::vector<std::pair<const TriangleMesh *, wxString>> parts;
    for (size_t i = 0; i < meshes.size(); ++i)
        parts.emplace_back(&meshes[i], names[i]);
    if (ObjectList *list = wxGetApp().obj_list()) {
        Plater::TakeSnapshot snapshot(plater, _u8L("Add swatch card")); // one Undo step for the card on the plate
        // The prime tower to the plate's front right corner, before the card is placed so the card keeps clear of it.
        // A card changes filament many times a layer, and with "Mixed color sublayer" its tower came out about twice
        // as deep as Orca's estimate (53 mm against 27 mm at 0.1 mm layers on the Owner's U1), so a tower placed by
        // the estimate near the back edge ran off the plate and the slice failed. From the front it grows into the
        // plate.
        // Kept to put back if the card does not load: the tower is moved for the card only.
        DynamicConfig &proj = wxGetApp().preset_bundle->project_config;
        const auto     was_x = proj.has("wipe_tower_x") ? proj.option<ConfigOptionFloats>("wipe_tower_x")->values : std::vector<double>();
        const auto     was_y = proj.has("wipe_tower_y") ? proj.option<ConfigOptionFloats>("wipe_tower_y")->values : std::vector<double>();
        if (PartPlate *plate = plater->get_partplate_list().get_curr_plate()) {
            const DynamicPrintConfig &full  = wxGetApp().preset_bundle->full_config();
            const BoundingBoxf        bed   = plater->build_volume().bounding_volume2d();
            const double              width = full.has("prime_tower_width") ? full.opt_float("prime_tower_width") : 35.;
            const double              brim  = std::max(0., plate->estimate_wipe_tower_footprint(full, 0, false).brim_width);
            const double              edge  = 10.;
            const int                 index = plater->get_partplate_list().get_curr_plate_index();
            ConfigOptionFloat         x(bed.max.x() - edge - brim - width), y(bed.min.y() + edge + brim);
            proj.option<ConfigOptionFloats>("wipe_tower_x", true)->set_at(&x, index, 0);
            proj.option<ConfigOptionFloats>("wipe_tower_y", true)->set_at(&y, index, 0);
            BOOST_LOG_TRIVIAL(info) << "swatch card: prime tower placed at " << x.value << ", " << y.value;
        }
        const size_t         before = plater->model().objects.size();
        list->load_mesh_object(parts, format_wxstr(_L("Swatch card %1%"), from_u8(card.kit_name)), true, part_extruders);
        // load_mesh_object puts it in the gap nearest the plate's centre, which a card this size can overlap; Orca's own
        // placement for new objects moves it to free space, every other object and the prime tower staying where they are.
        if (plater->model().objects.size() != before + 1) {
            if (proj.has("wipe_tower_x"))
                proj.option<ConfigOptionFloats>("wipe_tower_x")->values = was_x;
            if (proj.has("wipe_tower_y"))
                proj.option<ConfigOptionFloats>("wipe_tower_y")->values = was_y;
            show_outcome(_L("The card could not be put on the plate. Nothing was changed."), false);
            return;
        }
        const bool placed = plater->find_new_position(plater->model().objects.back()->instances);
        plater->changed_object(int(before));
        if (!placed) {
            show_outcome(format_wxstr(_L("The card (%1% tiles) is on the plate, but no free space was found for it beside the other objects: it "
                                         "may overlap them. Use Arrange, or make room, before slicing. The prime tower was moved to the "
                                         "plate's front right corner."),
                                      card.tiles.size()),
                         false);
            m_add->Enable(false);
            return;
        }
    }
    show_outcome(format_wxstr(_L("The card (%1% tiles) is on the plate, and the prime tower at the plate's front right corner. Print it, then "
                                 "photograph its face straight on in even light, tile 1 at the top left (the small block on top marks it), "
                                 "and open the photo in Measure a swatch card photo."),
                              card.tiles.size()),
                 true);
    m_add->Enable(false);
}

void SwatchCardDialog::show_outcome(const wxString &s, bool good)
{
    if (m_outcome == nullptr)
        return;
    m_outcome->SetLabel(s);
    NIALook::set_role(m_outcome, good ? NIALook::Role::Good : NIALook::Role::Warn);
    m_outcome->Wrap(-1);
    m_outcome->Wrap(FromDIP(kWidth));
    m_body->Layout();
    m_body->FitInside();
    m_body->Scroll(0, m_body->GetVirtualSize().y);
}

void SwatchCardDialog::on_dpi_changed(const wxRect &)
{
    if (m_add)
        m_add->Rescale();
    GetSizer()->SetSizeHints(this);
    NIALook::fit_window(this, m_body);
    Refresh();
}

void SwatchCardDialog::on_sys_color_changed()
{
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
}

// --------------------------------------------------------------------------------------------------------------- photo

SwatchPhotoPanel::SwatchPhotoPanel(wxWindow *parent, const wxSize &size) : wxPanel(parent, wxID_ANY, wxDefaultPosition, size)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(size);
    Bind(wxEVT_PAINT, &SwatchPhotoPanel::on_paint, this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) { rescale(); Refresh(); e.Skip(); });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent &e) {
        e.Skip();
        if (!m_image.IsOk() || m_scale <= 0. || !on_click)
            return;
        const double x = (e.GetX() - m_origin.x) / m_scale, y = (e.GetY() - m_origin.y) / m_scale;
        if (x < 0 || y < 0 || x >= m_image.GetWidth() || y >= m_image.GetHeight())
            return;
        // After the mouse handler returns: the click may relayout the window.
        CallAfter([this, x, y] { if (on_click) on_click(x, y); });
    });
}

void SwatchPhotoPanel::set_image(const wxImage &image)
{
    m_image = image;
    m_centres.clear();
    m_clicks.clear();
    rescale();
    Refresh();
}

void SwatchPhotoPanel::set_marks(const std::vector<std::array<double, 2>> &centres, double radius, const std::vector<std::array<double, 2>> &clicks)
{
    m_centres = centres;
    m_radius  = radius;
    m_clicks  = clicks;
    Refresh();
}

void SwatchPhotoPanel::rescale()
{
    const wxSize size = GetClientSize();
    if (!m_image.IsOk() || size.x < 8 || size.y < 8) {
        m_scaled = wxBitmap();
        return;
    }
    m_scale        = std::min(double(size.x) / m_image.GetWidth(), double(size.y) / m_image.GetHeight());
    const int w    = std::max(1, int(m_image.GetWidth() * m_scale)), h = std::max(1, int(m_image.GetHeight() * m_scale));
    m_scaled       = wxBitmap(m_image.Scale(w, h, wxIMAGE_QUALITY_HIGH));
    m_origin       = wxPoint((size.x - w) / 2, (size.y - h) / 2);
}

void SwatchPhotoPanel::on_paint(wxPaintEvent &)
{
    wxAutoBufferedPaintDC dc(this);
    const bool dark = wxGetApp().dark_mode();
    dc.SetBackground(wxBrush(NIATheme::surface_sunken(dark)));
    dc.Clear();
    if (!m_scaled.IsOk()) {
        dc.SetTextForeground(NIATheme::text(dark));
        const wxString s = _L("No photo yet");
        const wxSize   t = dc.GetTextExtent(s);
        dc.DrawText(s, (GetClientSize().x - t.x) / 2, (GetClientSize().y - t.y) / 2);
        return;
    }
    dc.DrawBitmap(m_scaled, m_origin);
    auto at = [this](const std::array<double, 2> &p) { return wxPoint(m_origin.x + int(p[0] * m_scale), m_origin.y + int(p[1] * m_scale)); };
    dc.SetBrush(*wxTRANSPARENT_BRUSH);
    dc.SetFont(Label::Body_12);
    const int r = std::max(3, int(m_radius * m_scale));
    for (size_t i = 0; i < m_centres.size(); ++i) {
        const wxPoint c = at(m_centres[i]);
        // A dark and a light ring, so a circle shows on any tile.
        dc.SetPen(wxPen(*wxBLACK, 3));
        dc.DrawCircle(c, r);
        dc.SetPen(wxPen(*wxWHITE, 1));
        dc.DrawCircle(c, r);
        const wxString n = wxString::Format("%zu", i + 1);
        dc.SetTextForeground(*wxBLACK);
        dc.DrawText(n, c.x - r + 1, c.y - r - dc.GetTextExtent(n).y + 1);
        dc.SetTextForeground(*wxWHITE);
        dc.DrawText(n, c.x - r, c.y - r - dc.GetTextExtent(n).y);
    }
    for (size_t i = 0; i < m_clicks.size(); ++i) {
        const wxPoint c = at(m_clicks[i]);
        dc.SetPen(wxPen(i == 2 ? wxColour(0, 160, 255) : wxColour(255, 80, 0), 2));
        dc.DrawLine(c.x - 6, c.y, c.x + 7, c.y);
        dc.DrawLine(c.x, c.y - 6, c.x, c.y + 7);
    }
}

SwatchPhotoDialog::SwatchPhotoDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Measure a swatch card photo"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    m_cards = load_swatch_cards(swatch_cards_dir());
    // Newest first: a card's id is made from the time it was made ("card-YYYYMMDD-HHMMSS"), so it sorts by time.
    std::sort(m_cards.begin(), m_cards.end(), [](const SwatchCard &a, const SwatchCard &b) { return a.id > b.id; });

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);
    if (m_cards.empty()) {
        b->Add(text(m_body, _L("No swatch card has been made yet. Make one first (Make a colour kit swatch card), print it and photograph it."),
                    Role::Body, kWidth),
               0, wxBOTTOM, FromDIP(kGap));
    } else {
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(text(m_body, _L("Card"), Role::Body), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
        m_card_choice = new ::ComboBox(m_body, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(360, -1)), 0, nullptr, wxCB_READONLY);
        for (const SwatchCard &c : m_cards) {
            // When it was made comes first, so cards of one kit can be told apart in a narrow list.
            std::string made = c.id;
            if (c.id.size() == 20 && c.id.rfind("card-", 0) == 0 && c.id[13] == '-')
                made = c.id.substr(5, 4) + "-" + c.id.substr(9, 2) + "-" + c.id.substr(11, 2) + " " + c.id.substr(14, 2) + ":" +
                       c.id.substr(16, 2) + ":" + c.id.substr(18, 2);
            // TRN %1% when the card was made (date and time), %2% number of tiles, %3% kit name
            m_card_choice->Append(format_wxstr(_L("%1% · %2% tiles · %3%"), from_u8(made), c.tiles.size(), from_u8(c.kit_name)));
        }
        m_card_choice->SetSelection(0);
        row->Add(m_card_choice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
        m_open = button(m_body, _L("Open photo..."), true);
        row->Add(m_open, 0, wxALIGN_CENTER_VERTICAL);
        b->Add(row, 0, wxBOTTOM, FromDIP(kGap));

        m_photo = new SwatchPhotoPanel(m_body, FromDIP(wxSize(kPhotoWidth, kPhotoHeight)));
        b->Add(m_photo, 1, wxEXPAND | wxBOTTOM, FromDIP(kGap));
        m_step = text(m_body, wxEmptyString, Role::Body, kWidth);
        b->Add(m_step, 0, wxBOTTOM, FromDIP(kSmall));

        m_restart = button(m_body, _L("Start the clicks again"));
        b->Add(m_restart, 0, wxBOTTOM, FromDIP(kGap));

        m_result = text(m_body, wxEmptyString, Role::Note, kWidth);
        b->Add(m_result, 0, wxBOTTOM, FromDIP(kSmall));
        auto *save_row = new wxBoxSizer(wxHORIZONTAL);
        save_row->Add(text(m_body, _L("Kit name"), Role::Body), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
        m_name = new ::TextInput(m_body, from_u8(m_cards.front().kit_name), "", "", wxDefaultPosition, FromDIP(wxSize(260, -1)));
        save_row->Add(m_name, 1, wxALIGN_CENTER_VERTICAL);
        b->Add(save_row, 0, wxEXPAND);

        m_card_choice->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &) {
            m_clicks.clear();
            if (const SwatchCard *c = card())
                m_name->GetTextCtrl()->SetValue(from_u8(c->kit_name));
            update_step();
        });
        m_open->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { open_photo(); });
        m_restart->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { m_clicks.clear(); update_step(); });
        m_photo->on_click = [this](double x, double y) { clicked(x, y); };
    }
    m_body->SetSizer(b);
    sizer->Add(m_body, 1, wxEXPAND | wxALL, FromDIP(kPad));
    // Fit and Save in the bottom row, so they stay in view however small the screen.
    // (Apply and Confirm are one button in DialogButtons; Yes is another and, like Apply, does not close the window.)
    auto *buttons = new DialogButtons(this, {"Apply", "Yes", "Cancel"}, "Yes");
    m_fit_button  = buttons->GetAPPLY();
    m_save        = buttons->GetYES();
    m_fit_button->SetLabel(_L("Fit the kit"));
    m_save->SetLabel(_L("Save the kit"));
    m_fit_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { fit(); });
    m_save->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { save(); });
    m_fit_button->Enable(false);
    m_save->Enable(false);
    buttons->GetCANCEL()->SetLabel(_L("Close"));
    buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(buttons, 0, wxEXPAND);
    SetSizerAndFit(sizer);
    update_step();
    NIALook::fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
}

const SwatchCard *SwatchPhotoDialog::card() const
{
    if (m_card_choice == nullptr)
        return nullptr;
    const int i = m_card_choice->GetSelection();
    return i >= 0 && size_t(i) < m_cards.size() ? &m_cards[size_t(i)] : nullptr;
}

void SwatchPhotoDialog::open_photo()
{
    wxFileDialog dlg(this, _L("Open a photo of the swatch card"), wxEmptyString, wxEmptyString,
                     _L("Images") + " (*.jpg;*.jpeg;*.png)|*.jpg;*.jpeg;*.JPG;*.JPEG;*.png;*.PNG", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
        return;
    wxImage image;
    if (!NIALook::load_photo_upright(image, dlg.GetPath())) {
        MessageDialog(this, _L("The photo could not be read."), _L("Swatch card"), wxOK | wxICON_WARNING).ShowModal();
        return;
    }
    if (image.HasAlpha())
        image.ClearAlpha();
    m_image = image;
    m_clicks.clear();
    m_photo->set_image(m_image);
    update_step();
}

void SwatchPhotoDialog::clicked(double x, double y)
{
    if (!m_image.IsOk() || card() == nullptr || m_clicks.size() >= 3)
        return;
    m_clicks.push_back({x, y});
    update_step();
}

void SwatchPhotoDialog::update_step()
{
    if (m_step == nullptr || m_fit_button == nullptr)
        return;
    const SwatchCard *c = card();
    m_measured.clear();
    m_fit = SwatchFit{};
    m_result->SetLabel(wxEmptyString);
    std::vector<std::array<double, 2>> centres;
    double radius = 0.;
    wxString step;
    if (!m_image.IsOk() || c == nullptr) {
        step = c != nullptr && c->standing
                   ? _L("Open a photo of the printed card's face, taken straight on in even light with tile 1 (under the small block) at the top left.")
                   : _L("Open a photo of the printed card, taken from above in even light with tile 1 (beside the small square) at the top left.");
    } else if (m_clicks.empty()) {
        step = c != nullptr && c->standing ? _L("Click the middle of tile 1, under the small block.")
                                           : _L("Click the middle of tile 1, beside the small square.");
    } else if (m_clicks.size() == 1) {
        step = format_wxstr(_L("Click the middle of tile %1%, the last tile in tile 1's row."), std::min<size_t>(c->columns, c->tiles.size()));
    } else {
        centres = swatch_tile_centres(*c, m_clicks[0], m_clicks[1]);
        radius  = swatch_sample_radius(*c, m_clicks[0], m_clicks[1]);
        // Clicks this close cannot be the two ends of a row: the circles would be a few pixels wide.
        if (radius < kMinSampleRadius)
            centres.clear();
        const wxImage &img = m_image;
        std::string white;
        if (m_clicks.size() == 3)
            white = sample_photo_color(img.GetData(), img.GetWidth(), img.GetHeight(), m_clicks[2], std::max(3., radius));
        size_t read = 0;
        for (const auto &p : centres) {
            std::string hex = sample_photo_color(img.GetData(), img.GetWidth(), img.GetHeight(), p, radius);
            if (!hex.empty()) {
                hex = white_balanced(hex, white);
                ++read;
            }
            m_measured.push_back(hex);
        }
        if (centres.empty())
            step = _L("The two clicks are too close together to place the tiles. Start the clicks again: tile 1, then the last tile in its row.");
        else if (read < centres.size())
            step = format_wxstr(_L("Only %1% of %2% tiles could be read: some circles fall outside the photo. Every tile must be read to fit the "
                                   "kit; start the clicks again, or take a photo that shows the whole card."),
                                read, centres.size());
        else
        step = m_clicks.size() == 2
                   ? format_wxstr(_L("Each circle should sit inside its tile; if not, start the clicks again. %1% of %2% tiles read. You may click a white "
                                     "paper in the photo to balance its colours, then fit the kit."),
                                  read, centres.size())
                   : format_wxstr(_L("%1% of %2% tiles read, colours balanced on the white paper. Fit the kit."), read, centres.size());
    }
    m_step->SetLabel(step);
    m_step->Wrap(-1);
    m_step->Wrap(FromDIP(kWidth));
    m_photo->set_marks(centres, radius, m_clicks);
    // Fit only from a whole card: every tile read.
    m_fit_button->Enable(!m_measured.empty() && std::none_of(m_measured.begin(), m_measured.end(), [](const std::string &h) { return h.empty(); }));
    m_save->Enable(false);
    m_body->Layout();
    m_body->FitInside();
}

void SwatchPhotoDialog::fit()
{
    const SwatchCard *c = card();
    if (c == nullptr || m_measured.empty())
        return;
    wxBusyCursor busy;
    SwatchCard named = *c;
    named.kit_name   = into_u8(m_name->GetTextCtrl()->GetValue()).empty() ? c->kit_name : into_u8(m_name->GetTextCtrl()->GetValue());
    m_fit            = fit_swatch_card(named, m_measured);
    if (!m_fit.ok) {
        m_result->SetLabel(_L("Too few tiles were read to fit the kit: every filament must show in a tile read, and at least three more tiles than "
                              "filaments. Check the circles and the photo."));
        NIALook::set_role(m_result, NIALook::Role::Warn);
        m_save->Enable(false);
    } else {
        size_t worst = 0;
        for (size_t i = 0; i < m_fit.tile_error.size(); ++i)
            if (m_fit.tile_error[i] > m_fit.tile_error[worst])
                worst = i;
        // TRN colour differences (delta E): under 2 is hard to see, over 10 is a clearly different colour
        m_result->SetLabel(format_wxstr(_L("Fitted. The kit predicts the tiles within %1$.1f on average (colour difference; under 2 is hard to see), "
                                           "worst %2$.1f on tile %3%. A large worst often means a circle off its tile, glare or a shadow."),
                                        m_fit.mean_error, m_fit.max_error, worst + 1));
        NIALook::set_role(m_result, m_fit.mean_error < 6. ? NIALook::Role::Good : NIALook::Role::Warn);
        // A fit this far from its own tiles is not a measurement of the kit (circles off their tiles, glare, the wrong
        // card): it is shown but cannot be saved.
        const bool trusted = m_fit.mean_error <= kMaxSavedFitError;
        if (!trusted) {
            m_result->SetLabel(m_result->GetLabel() + " " +
                               format_wxstr(_L("That is too far from the tiles to save (more than %1$.0f on average): check the circles, the light and "
                                               "that the card chosen is the one photographed."),
                                            kMaxSavedFitError));
            NIALook::set_role(m_result, NIALook::Role::Warn);
        }
        m_save->Enable(trusted);
    }
    m_result->Wrap(-1);
    m_result->Wrap(FromDIP(kWidth));
    m_body->Layout();
    m_body->FitInside();
    m_body->Scroll(0, m_body->GetVirtualSize().y); // the result in view
}

void SwatchPhotoDialog::save()
{
    if (!m_fit.ok)
        return;
    FilamentKit kit = m_fit.kit;
    const std::string name = into_u8(m_name->GetTextCtrl()->GetValue());
    if (!name.empty()) {
        kit.name = name;
        kit.id   = filament_kit_id(name);
    }
    const std::string dir = user_filament_kits_dir();
    const bool saved = save_filament_kit(kit, dir);
    if (saved)
        reload_filament_kits();
    m_result->SetLabel(saved ? format_wxstr(_L("Saved as \"%1%\". Colour matching, imports and new mixed filaments of these filaments now use what your "
                                              "printer made. Mixed filaments already in a project keep the colour they were given."),
                                           from_u8(kit.name))
                             : _L("The kit could not be saved."));
    NIALook::set_role(m_result, saved ? NIALook::Role::Good : NIALook::Role::Warn);
    m_result->Wrap(-1);
    m_result->Wrap(FromDIP(kWidth));
    m_body->Layout();
    m_body->FitInside();
    m_body->Scroll(0, m_body->GetVirtualSize().y); // the result in view
    m_save->Enable(!saved);
}

void SwatchPhotoDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_open, m_restart, m_fit_button, m_save})
        if (b)
            b->Rescale();
    GetSizer()->SetSizeHints(this);
    NIALook::fit_window(this, m_body);
    Refresh();
}

void SwatchPhotoDialog::on_sys_color_changed()
{
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
    if (m_photo)
        m_photo->Refresh();
}

}} // namespace Slic3r::GUI
