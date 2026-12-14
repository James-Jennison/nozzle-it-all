#include "OrientCompareDialog.hpp"

#include <algorithm>
#include <cmath>
#include <thread>
#include <utility>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <wx/dcgraph.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/wrapsizer.h>

#include "libslic3r/Model.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/ProcessRunner.hpp"
#include "slic3r/GUI/Selection.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/format.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {
constexpr size_t kCandidates = 4;
constexpr int    kCardWidth  = 230; // DIP
constexpr int    kPicture    = 180; // DIP

// The mesh of *object* as its first instance lies now, without its place on the bed.
TriangleMesh mesh_as_it_lies(const ModelObject &object)
{
    TriangleMesh mesh = object.mesh();
    if (!object.instances.empty())
        mesh.transform(object.instances.front()->get_matrix_no_offset());
    return mesh;
}

wxString duration(double secs)
{
    const long long s = std::llround(secs);
    return s >= 3600 ? format_wxstr(_L("%1% h %2% min"), s / 3600, (s % 3600) / 60) : format_wxstr(_L("%1% min"), s / 60);
}
} // namespace

wxBitmap orientation_picture(const TriangleMesh &mesh, const Matrix3d &rotation, int size, bool dark)
{
    wxBitmap   bmp(size, size);
    wxMemoryDC dc(bmp);
    dc.SetBackground(wxBrush(NIATheme::surface_sunken(dark)));
    dc.Clear();
    const indexed_triangle_set &its = mesh.its;
    if (its.indices.empty()) {
        dc.SelectObject(wxNullBitmap);
        return bmp;
    }
    // Turned as asked, then seen from the front-left and a little above.
    const double   yaw = -0.6, tilt = 0.45;
    const Matrix3d view = (Eigen::AngleAxisd(tilt, Vec3d::UnitX()) * Eigen::AngleAxisd(yaw, Vec3d::UnitZ())).toRotationMatrix();
    std::vector<Vec3d> p(its.vertices.size());
    double             zmin = 1e30;
    for (size_t i = 0; i < its.vertices.size(); ++i) {
        const Vec3d turned = rotation * its.vertices[i].cast<double>();
        zmin               = std::min(zmin, turned.z());
        p[i]               = turned;
    }
    BoundingBoxf3 box;
    for (Vec3d &v : p) {
        v.z() -= zmin; // on the bed
        v = view * v;
        box.merge(v);
    }
    // Screen: x across, z up (y is depth, into the screen).
    const double w = std::max(box.size().x(), 1e-6), h = std::max(box.size().z(), 1e-6);
    const double k = (size * 0.84) / std::max(w, h);
    const double ox = size * 0.5 - (box.min.x() + w * 0.5) * k, oy = size * 0.5 + (box.min.z() + h * 0.5) * k;
    // Every triangle drawn (past 400,000 every other one), far ones first.
    const size_t       step = std::max<size_t>(1, its.indices.size() / 400000);
    std::vector<std::pair<double, size_t>> order;
    order.reserve(its.indices.size() / step + 1);
    for (size_t f = 0; f < its.indices.size(); f += step) {
        const auto &t = its.indices[f];
        order.emplace_back(p[t[0]].y() + p[t[1]].y() + p[t[2]].y(), f);
    }
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    const Vec3d    light = Vec3d(-0.4, -0.7, 0.6).normalized();
    const wxColour base  = NIATheme::accent(dark);
    dc.SetPen(*wxTRANSPARENT_PEN);
    for (const auto &[depth, f] : order) {
        const auto &t = its.indices[f];
        const Vec3d a = p[t[0]], b = p[t[1]], c = p[t[2]];
        Vec3d       n = (b - a).cross(c - a);
        if (n.squaredNorm() < 1e-18)
            continue;
        n.normalize();
        if (n.y() > 0.) // faces away from the viewer
            continue;
        const double  shade = 0.35 + 0.65 * std::max(0., n.dot(light));
        const wxColour col(static_cast<unsigned char>(base.Red() * shade), static_cast<unsigned char>(base.Green() * shade),
                           static_cast<unsigned char>(base.Blue() * shade));
        dc.SetBrush(wxBrush(col));
        wxPoint pts[3] = {{int(ox + a.x() * k), int(oy - a.z() * k)}, {int(ox + b.x() * k), int(oy - b.z() * k)}, {int(ox + c.x() * k), int(oy - c.z() * k)}};
        dc.DrawPolygon(3, pts);
    }
    // The bed, under the lowest point.
    dc.SetPen(wxPen(NIATheme::text_muted(dark), 2));
    const int bed = int(oy - box.min.z() * k) + 2;
    dc.DrawLine(int(size * 0.08), bed, int(size * 0.92), bed);
    dc.SelectObject(wxNullBitmap);
    return bmp;
}

OrientCompareDialog::OrientCompareDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Compare orientations"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    Plater *plater = wxGetApp().plater();

    // The object compared: the one selected, or the only one.
    if (plater != nullptr) {
        const int selected = plater->get_selection().get_object_idx();
        if (selected >= 0 && size_t(selected) < plater->model().objects.size())
            m_object = selected;
        else if (plater->model().objects.size() == 1)
            m_object = 0;
    }

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);
    const int kWidth = 640;
    if (m_object < 0) {
        b->Add(text(m_body, _L("Select one object to compare its orientations."), Role::Body, kWidth), 0, wxALL, FromDIP(kPad));
    } else {
        const ModelObject &object = *plater->model().objects[size_t(m_object)];
        const int          plate  = plater->get_partplate_list().find_instance(m_object, 0);
        m_plate                   = (plate >= 0 ? plate : plater->get_partplate_list().get_curr_plate_index()) + 1;
        b->Add(text(m_body, format_wxstr(_L("How \"%1%\" could lie on the bed: as it lies now, and the orientations auto-orient rates best. Each is "
                                            "sliced on a copy with the supports chosen below; nothing changes until you choose one."),
                                         from_u8(object.name)),
                    Role::Body, kWidth),
               0, wxBOTTOM, FromDIP(kSmall));
        b->Add(text(m_body, _L("Times and weights are the slicer's own estimates for the whole plate, with only this object turned. Turning "
                               "an object can move it past the edge of the plate or onto another; such a copy is not sliced, and says so."),
                    Role::Note, kWidth),
               0, wxBOTTOM, FromDIP(kGap));

        // The choice of supports, for every orientation.
        auto *choice = new wxBoxSizer(wxHORIZONTAL);
        choice->Add(text(m_body, _L("Supports"), Role::Body), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
        m_supports = new ::ComboBox(m_body, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(220, -1)), 0, nullptr, wxCB_READONLY);
        m_supports->Append(_L("As set now"));
        m_supports->Append(_L("None"));
        m_supports->Append(_L("Normal, where needed"));
        m_supports->Append(_L("Tree, where needed"));
        m_supports->SetSelection(0);
        // Estimates belong to the supports they were sliced with: another choice clears them, so Use this never applies
        // supports other than the ones the cards show.
        m_supports->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &evt) {
            evt.Skip();
            clear_results();
        });
        choice->Add(m_supports, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kPad));
        m_compare = button(m_body, _L("Compare"), true);
        choice->Add(m_compare, 0, wxALIGN_CENTER_VERTICAL);
        b->Add(choice, 0, wxBOTTOM, FromDIP(kGap));
        m_status = text(m_body, wxEmptyString, Role::Note, kWidth);
        b->Add(m_status, 0, wxBOTTOM, FromDIP(kGap));

        // A card per orientation.
        const TriangleMesh now = mesh_as_it_lies(object);
        for (const orientation::OrientCandidate &c : orientation::orient_candidates(now, kCandidates)) {
            Card card;
            card.candidate = c;
            card.rotation  = orientation::orient_rotation(c.orientation);
            TriangleMesh turned = now;
            Transform3d turn = Transform3d::Identity();
            turn.linear()    = card.rotation;
            turned.transform(turn);
            card.height = turned.bounding_box().size().z();
            m_cards.push_back(card);
        }
        m_row = new CardRow(m_body);
        for (size_t i = 0; i < m_cards.size(); ++i) {
            Card       &card    = m_cards[i];
            wxBoxSizer *content = nullptr;
            StaticBox  *box     = m_row->add(kCardWidth, content);
            card.picture        = new wxStaticBitmap(box, wxID_ANY, wxNullBitmap);
            content->Add(card.picture, 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, FromDIP(kGap));
            // Both chips can fall on one card; with large text they then take two lines rather than being cut.
            auto *chips     = new wxWrapSizer(wxHORIZONTAL);
            card.chip_fast  = chip(box, _L("Fastest"));
            card.chip_light = chip(box, _L("Least material"));
            for (StaticBox *c : {card.chip_fast, card.chip_light})
                chips->Add(c, 0, wxRIGHT | wxBOTTOM, FromDIP(kSmall));
            chips->Add(0, chip_height(box)); // a row whose chips are all hidden counts as hidden; this keeps it
            content->Add(chips, 0, wxEXPAND | wxBOTTOM, FromDIP(kSmall));
            card.time          = figure(box, content, _L("Print time"));
            card.material      = figure(box, content, _L("Material"));
            card.height_figure = figure(box, content, _L("Height"));
            card.height_figure.value->SetLabel(format_wxstr("%1$.1f mm", card.height));
            card.state = text(box, wxEmptyString, Role::Note, kCardWidth - 2 * kPad);
            content->Add(card.state, 0, wxTOP | wxBOTTOM, FromDIP(kSmall));
            card.use = button(box, i == 0 ? _L("Keep as it lies") : _L("Use this"), i != 0);
            card.use->Enable(i != 0);
            card.use->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent &) { apply(i); });
            content->Add(card.use, 0);
        }
        b->Add(m_row, 0, wxEXPAND);
        m_compare->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { start(); });
        draw_pictures();
    }
    m_body->SetSizer(b);
    sizer->Add(m_body, 1, wxEXPAND | wxALL, FromDIP(kPad));
    auto *buttons = new DialogButtons(this, {"Cancel"});
    buttons->GetCANCEL()->SetLabel(_L("Close"));
    buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(buttons, 0, wxEXPAND);
    SetSizerAndFit(sizer);
    for (size_t i = 0; i < m_cards.size(); ++i)
        show(i);
    if (m_row != nullptr)
        m_row->refit();
    NIALook::fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
}

OrientCompareDialog::~OrientCompareDialog() { m_alive->store(false); }

void OrientCompareDialog::draw_pictures()
{
    Plater *plater = wxGetApp().plater();
    if (m_object < 0 || plater == nullptr || size_t(m_object) >= plater->model().objects.size())
        return;
    const TriangleMesh now  = mesh_as_it_lies(*plater->model().objects[size_t(m_object)]);
    const bool         dark = wxGetApp().dark_mode();
    for (Card &card : m_cards)
        card.picture->SetBitmap(orientation_picture(now, card.rotation, FromDIP(kPicture), dark));
}

std::vector<std::pair<std::string, std::string>> OrientCompareDialog::support_changes() const
{
    switch (m_supports ? m_supports->GetSelection() : 0) {
    case 1: return {{"enable_support", "0"}};
    case 2: return {{"enable_support", "1"}, {"support_type", "normal(auto)"}};
    case 3: return {{"enable_support", "1"}, {"support_type", "tree(auto)"}};
    default: return {};
    }
}

void OrientCompareDialog::start()
{
    Plater *plater = wxGetApp().plater();
    if (m_running || m_object < 0 || plater == nullptr || size_t(m_object) >= plater->model().objects.size())
        return;
    ModelObject  &object  = *plater->model().objects[size_t(m_object)];
    PresetBundle &bundle  = *wxGetApp().preset_bundle;
    const auto    changes = support_changes();
    const fs::path work   = fs::temp_directory_path() / fs::unique_path("nia-orient-%%%%-%%%%-%%%%");
    boost::system::error_code ec;
    // The copies hold the whole project: the folder is this user's only before anything is put in it.
    fs::create_directories(work, ec);
    if (!ec)
        fs::permissions(work, fs::owner_all, ec);
    if (!ec)
        fs::create_directories(work / "data", ec);
    bool ok = !ec && SetupCompare::write_config(bundle.printers.get_edited_preset().config, bundle.printers.get_edited_preset().name, "machine",
                                                (work / "machine.json").string()) &&
              SetupCompare::write_config(bundle.prints.get_edited_preset().config, bundle.prints.get_edited_preset().name, "process",
                                         (work / "process.json").string());
    std::vector<std::string> filaments;
    for (size_t i = 0; ok && i < bundle.filament_presets.size(); ++i) {
        const Preset *f = bundle.filaments.find_preset(bundle.filament_presets[i], false, true);
        filaments.push_back((work / ("filament-" + std::to_string(i + 1) + ".json")).string());
        ok = f != nullptr && SetupCompare::write_config(f->config, f->name, "filament", filaments.back());
    }
    // A copy of the project per orientation: the object turned (and its supports set) only while the copy is written,
    // then put back exactly as it was, before anything is drawn again. Put back also when writing throws.
    struct PutBack
    {
        ModelObject                          &object;
        std::vector<Geometry::Transformation> kept;
        DynamicPrintConfig                    config;
        bool                                  config_touched = false;
        ~PutBack()
        {
            for (size_t k = 0; k < object.instances.size() && k < kept.size(); ++k)
                object.instances[k]->set_transformation(kept[k]);
            try {
                if (config_touched)
                    object.config.assign_config(config);
            } catch (...) {
                BOOST_LOG_TRIVIAL(error) << "orientations: the object's settings could not be put back";
            }
            object.invalidate_bounding_box();
        }
    };
    for (size_t i = 0; ok && i < m_cards.size(); ++i) {
        PutBack back{object, {}, object.config.get(), !changes.empty()};
        for (const ModelInstance *inst : object.instances)
            back.kept.push_back(inst->get_transformation());
        try {
            ConfigSubstitutionContext ctx{ForwardCompatibilitySubstitutionRule::Enable};
            for (ModelInstance *inst : object.instances)
                inst->rotate(m_cards[i].rotation);
            object.invalidate_bounding_box();
            object.ensure_on_bed();
            for (const auto &[key, value] : changes)
                object.config.set_deserialize(key, value, ctx);
            fs::create_directories(work / ("v" + std::to_string(i)), ec);
            ok = !ec && plater->export_3mf_copy(work / ("v" + std::to_string(i) + ".3mf"));
        } catch (const std::exception &e) {
            BOOST_LOG_TRIVIAL(error) << "orientations: copy " << i << " not written: " << e.what();
            ok = false;
        }
    }
    if (!ok) {
        fs::remove_all(work, ec);
        m_status->SetLabel(_L("Could not write a copy of the project to compare."));
        NIALook::set_role(m_status, NIALook::Role::Danger);
        return;
    }
    for (Card &card : m_cards) {
        card.done = card.ran = false;
        card.estimate        = SetupCompare::Estimate();
    }
    for (size_t i = 0; i < m_cards.size(); ++i)
        show(i);
    m_running = true;
    m_compare->Enable(false);
    m_supports->Enable(false);
    NIALook::set_role(m_status, NIALook::Role::Note);
    m_status->SetLabel(format_wxstr(_L_PLURAL("Slicing %1% copy…", "Slicing %1% copies…", m_cards.size()), m_cards.size()));
    BOOST_LOG_TRIVIAL(info) << "orientations: started, " << m_cards.size() << " copies, supports choice " << (m_supports ? m_supports->GetSelection() : 0);

    const std::string exe   = SetupCompare::self_executable();
    const size_t      count = m_cards.size();
    const int         plate = m_plate;
    std::thread([this, alive = m_alive, work, exe, filaments, count, plate]() {
        // Whatever happens to one slice, the copies are removed and the window is told the run ended.
        try {
            for (size_t v = 0; v < count && alive->load(); ++v) {
                const fs::path out  = work / ("v" + std::to_string(v));
                auto           args = SetupCompare::slicer_arguments((work / ("v" + std::to_string(v) + ".3mf")).string(), out.string(),
                                                                     (work / "data").string(), (work / "machine.json").string(),
                                                                     (work / "process.json").string(), filaments);
                const auto slice    = std::find(args.begin(), args.end(), std::string("--slice"));
                if (slice != args.end() && slice + 1 != args.end())
                    *(slice + 1) = std::to_string(plate);
                const auto run      = ProcessRunner::run_sync(exe, args, alive.get()); // stopped when the window closes
                SetupCompare::Estimate    e;
                boost::system::error_code ec;
                for (fs::directory_iterator it(out, ec), end; !ec && it != end; it.increment(ec))
                    if (it->path().extension() == ".gcode") {
                        e = SetupCompare::read_gcode(it->path().string());
                        break;
                    }
                const int code = run.exit_code;
                wxGetApp().CallAfter([this, alive, v, e, code]() {
                    if (!alive->load() || v >= m_cards.size())
                        return;
                    m_cards[v].estimate  = e;
                    m_cards[v].done      = true;
                    m_cards[v].ran       = true;
                    m_cards[v].exit_code = code;
                    BOOST_LOG_TRIVIAL(info) << "orientations: " << v << ": " << (e.ok ? e.time + ", " + std::to_string(e.total_g) + " g" : "no estimate, exit " + std::to_string(code));
                    show(v);
                    show_best();
                });
            }
        } catch (const std::exception &e) {
            BOOST_LOG_TRIVIAL(error) << "orientations: slicing stopped: " << e.what();
        } catch (...) {
            BOOST_LOG_TRIVIAL(error) << "orientations: slicing stopped";
        }
        boost::system::error_code ec;
        fs::remove_all(work, ec);
        wxGetApp().CallAfter([this, alive]() {
            if (!alive->load())
                return;
            m_running = false;
            m_compare->Enable(true);
            m_supports->Enable(true);
            for (size_t i = 0; i < m_cards.size(); ++i)
                show(i); // the buttons again
            m_status->SetLabel(_L("Done. Choose one to turn the object; Edit > Undo takes it back."));
            NIALook::fit_window(this, m_body);
        });
    }).detach();
}

void OrientCompareDialog::show(size_t i)
{
    if (i >= m_cards.size())
        return;
    Card &card = m_cards[i];
    if (!card.done) {
        card.time.value->SetLabel(m_running ? _L("Waiting") : wxString::FromUTF8("—"));
        card.material.value->SetLabel(wxString::FromUTF8("—"));
        card.state->SetLabel(m_running ? wxString() : _L("Not sliced yet: press Compare."));
    } else if (!card.estimate.ok) {
        card.time.value->SetLabel(_L("No estimate"));
        card.material.value->SetLabel(wxString::FromUTF8("—"));
        // The command line's exit codes are negative (Utils.hpp); a process reports them modulo 256.
        const auto is = [&card](int cli_code) { return card.exit_code == cli_code || card.exit_code == (cli_code & 0xFF); };
        if (is(CLI_OBJECTS_PARTLY_INSIDE))
            card.state->SetLabel(format_wxstr(_L("Not sliced: turned this way the object goes past the edge of the plate (slicer code %1%)."),
                                              card.exit_code));
        else if (is(CLI_OBJECT_COLLISION_IN_LAYER_PRINT) || is(CLI_OBJECT_COLLISION_IN_SEQ_PRINT))
            card.state->SetLabel(format_wxstr(_L("Not sliced: turned this way the object runs into another object (slicer code %1%)."),
                                              card.exit_code));
        else
            card.state->SetLabel(format_wxstr(_L("Not sliced: the slicer ended with code %1%."), card.exit_code));
        NIALook::set_role(card.state, NIALook::Role::Warn);
    } else {
        card.time.value->SetLabel(from_u8(card.estimate.time));
        card.material.value->SetLabel(format_wxstr("%1$.1f g", card.estimate.total_g));
        card.state->SetLabel(wxEmptyString);
        NIALook::set_role(card.state, NIALook::Role::Note);
        // Against the first (as it lies), when both are sliced.
        const Card &first = m_cards.front();
        const double secs = SetupCompare::seconds_of(card.estimate.time), first_s = first.estimate.ok ? SetupCompare::seconds_of(first.estimate.time) : -1.;
        if (i > 0 && secs >= 0. && first_s >= 0.) {
            const bool same = std::abs(secs - first_s) < 60.;
            // TRN %1% is a length of time, compared with the object as it lies now.
            card.time.line->SetLabel(same ? _L("About the same") : secs < first_s ? format_wxstr(_L("%1% shorter"), duration(first_s - secs)) :
                                                                                  format_wxstr(_L("%1% longer"), duration(secs - first_s)));
            NIALook::set_role(card.time.line, same ? NIALook::Role::Note : secs < first_s ? NIALook::Role::Good : NIALook::Role::Warn);
        } else
            card.time.line->SetLabel(wxEmptyString);
    }
    card.state->Wrap(FromDIP(kCardWidth - 2 * NIALook::kPad));
    if (i > 0)
        card.use->Enable(!m_running);
}

void OrientCompareDialog::clear_results()
{
    if (m_running)
        return;
    for (Card &card : m_cards) {
        card.done = card.ran = false;
        card.estimate        = SetupCompare::Estimate();
        card.exit_code       = 0;
        card.time.line->SetLabel(wxEmptyString);
        NIALook::set_role(card.state, NIALook::Role::Note);
    }
    for (size_t i = 0; i < m_cards.size(); ++i)
        show(i);
    if (m_status != nullptr)
        m_status->SetLabel(wxEmptyString);
    if (m_row != nullptr)
        show_best();
}

void OrientCompareDialog::show_best()
{
    size_t fast = 0, light = 0, sliced = 0;
    double best_t = -1., best_g = -1.;
    for (size_t i = 0; i < m_cards.size(); ++i) {
        const Card &c = m_cards[i];
        if (!c.done || !c.estimate.ok)
            continue;
        ++sliced;
        const double s = SetupCompare::seconds_of(c.estimate.time);
        if (s >= 0. && (best_t < 0. || s < best_t))
            best_t = s, fast = i;
        if (best_g < 0. || c.estimate.total_g < best_g)
            best_g = c.estimate.total_g, light = i;
    }
    for (size_t i = 0; i < m_cards.size(); ++i) {
        m_cards[i].chip_fast->Show(sliced > 1 && i == fast && best_t >= 0.);
        m_cards[i].chip_light->Show(sliced > 1 && i == light);
    }
    m_row->refit();
    NIALook::fit_window(this, m_body);
}

void OrientCompareDialog::apply(size_t i)
{
    Plater *plater = wxGetApp().plater();
    if (i == 0 || i >= m_cards.size() || m_object < 0 || plater == nullptr || size_t(m_object) >= plater->model().objects.size())
        return;
    {
        // One change for Undo: every instance of the object turned, and its supports set when a choice other than
        // "as set now" was made.
        Plater::TakeSnapshot      snapshot(plater, _u8L("Orientation"));
        ModelObject              &object = *plater->model().objects[size_t(m_object)];
        ConfigSubstitutionContext ctx{ForwardCompatibilitySubstitutionRule::Enable};
        for (ModelInstance *inst : object.instances)
            inst->rotate(m_cards[i].rotation);
        object.invalidate_bounding_box();
        object.ensure_on_bed();
        for (const auto &[key, value] : support_changes())
            object.config.set_deserialize(key, value, ctx);
        plater->changed_object(m_object);
    }
    plater->update();
    wxGetApp().obj_list()->reload_all_plates();
    BOOST_LOG_TRIVIAL(info) << "orientations: applied " << i << " to object " << m_object << ", supports choice " << m_supports->GetSelection();
    EndModal(wxID_OK);
}

void OrientCompareDialog::on_sys_color_changed()
{
    NIALook::retheme(this);
    draw_pictures();
}

void OrientCompareDialog::on_dpi_changed(const wxRect &)
{
    if (m_compare)
        m_compare->Rescale();
    draw_pictures();
    NIALook::fit_window(this, m_body);
    Refresh();
}

}} // namespace Slic3r::GUI
