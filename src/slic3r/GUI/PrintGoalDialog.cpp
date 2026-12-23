#include "PrintGoalDialog.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/wrapsizer.h>

#include "libslic3r/Model.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/PrintTradeoffDialog.hpp"
#include "slic3r/GUI/SettingsAdviceDialog.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/ProcessRunner.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/SetupCompare.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {
// With a decimal point whatever the locale: the text is read by a program, and a German locale would write "0,2".
std::string number(double v) { return float_to_string_decimal_point(v); }

wxString label_of(const std::string &key)
{
    const ConfigOptionDef *def = print_config_def.get(key);
    if (def == nullptr)
        return from_u8(key);
    return _(def->full_label.empty() ? def->label : def->full_label);
}

wxString explain(const Printability::Finding &f, const std::string &name)
{
    using K = Printability::Kind;
    const wxString n = from_u8(name);
    switch (f.kind) {
    // TRN %1% is an object's name, %2% an area in mm².
    case K::Overhang: return format_wxstr(_L("%1%: about %2% mm² of surface leans out more than 45 degrees and may sag or curl without support."), n, int(f.amount + .5));
    case K::Bridge: return format_wxstr(_L("%1%: about %2% mm² faces straight down above the bed: it is bridged across or needs support, and its underside may droop."), n, int(f.amount + .5));
    case K::ThinWall: return format_wxstr(_L("%1%: about %2% mm² of wall is thinner than two lines (thinnest %3% mm) and may print with gaps or not at all."), n, int(f.amount + .5), number(std::round(f.other * 100.) / 100.));
    case K::Adhesion: return format_wxstr(_L("%1%: %2% mm tall on %3% mm² of contact with the bed: it may tip or its corners lift; a brim helps."), n, int(f.other + .5), int(f.amount + .5));
    case K::TooClose: return format_wxstr(_L("%1%: %2% mm from another object: the nozzle may knock one while printing the other, and brims may join."), n, number(std::round(f.amount * 10.) / 10.));
    case K::OffBed: return format_wxstr(_L("%1%: reaches past the edge of the printable area."), n);
    // TRN %1% is an object's name, %2% the area that touches the bed, %3% the area of its lowest 1.5 mm, both in mm².
    // TRN %1% is an object's name, %2% the edges with one face, %3% the edges shared by more than two faces.
    case K::OpenEdges: return format_wxstr(_L("%1%: the surface is not closed: %2% open edges (holes) and %3% edges shared by more than two faces. The slicer may fill or drop that part; repair the model first, and look at it from every side."), n, int(f.amount + .5), int(f.other + .5));
    case K::UnevenBottom: return format_wxstr(_L("%1%: the bottom is not flat: it touches the bed on %2% mm² of about %3% mm². Rest it on a flat base, or flatten the bottom, so it prints even."), n, int(f.amount + .5), int(f.other + .5));
    case K::TooTall: return format_wxstr(_L("%1%: %2% mm tall, more than the printer's %3% mm."), n, int(f.amount + .5), int(f.other + .5));
    }
    return n;
}

wxString explain(Printability::SupportNote note)
{
    switch (note) {
    case Printability::SupportNote::Off: return _L("Supports are off, and this plate has surface that leans out or faces down: it will print in the air where nothing is under it. The goal \"Figurine supports\" turns plate-only supports on.");
    case Printability::SupportNote::OrganicWithVariableLayers: return _L("Organic supports do not work with adaptive layer heights. The goal \"Figurine supports\" switches them to tree-slim.");
    }
    return {};
}

} // namespace

wxString shown_value(const std::string &key, const std::string &value)
{
    const ConfigOptionDef *def = print_config_def.get(key);
    if (def == nullptr)
        return from_u8(value);
    if (def->type == coBool)
        return value == "1" ? _L("on") : _L("off");
    if (def->type == coEnum) {
        for (size_t i = 0; i < def->enum_values.size() && i < def->enum_labels.size(); ++i)
            if (def->enum_values[i] == value)
                return _(def->enum_labels[i]);
        return from_u8(value);
    }
    if (def->type != coPercent && !def->sidetext.empty())
        return from_u8(value) + " " + _(def->sidetext);
    return from_u8(value);
}

wxString shown_now(const std::string &key, const std::string &now)
{
    return now.empty() ? _L("differs by object") : shown_value(key, now);
}

std::vector<PrintGoalDialog::Change> goal_changes(const std::string &goal, const DynamicPrintConfig &config, bool variable_layers)
{
    std::vector<PrintGoalDialog::Change> out;
    auto now = [&config](const std::string &key) { return config.has(key) ? config.opt_serialize(key) : std::string(); };
    auto propose = [&](const std::string &key, const std::string &value) {
        if (config.has(key) && now(key) != value)
            out.push_back({key, now(key), value});
    };
    const double walls   = config.has("wall_loops") ? config.opt_int("wall_loops") : 2;
    const auto  *density = config.option<ConfigOptionPercent>("sparse_infill_density");
    const double infill  = density ? density->value : 15.;
    const auto  *height  = config.option<ConfigOptionFloat>("layer_height");
    const auto  *nozzles = config.option<ConfigOptionFloats>("nozzle_diameter");
    const double nozzle  = nozzles && !nozzles->values.empty() ? nozzles->values.front() : 0.4;
    if (goal == "stronger") {
        propose("wall_loops", number(std::min(6., walls + 2.)));
        propose("sparse_infill_density", number(std::max(infill, 40.)) + "%");
        if (config.has("top_shell_layers"))
            propose("top_shell_layers", number(config.opt_int("top_shell_layers") + 1));
    } else if (goal == "faster") {
        if (height)
            propose("layer_height", number(std::max(height->value, std::round(nozzle * 0.7 * 100.) / 100.)));
        propose("sparse_infill_density", number(std::min(infill, 10.)) + "%");
    } else if (goal == "cleaner") {
        propose("ironing_type", "top");
        propose("seam_position", "back");
        if (height)
            propose("layer_height", number(std::min(height->value, std::round(nozzle * 0.3 * 100.) / 100.)));
    } else if (goal == "figure_supports") {
        propose("enable_support", "1");
        propose("support_on_build_plate_only", "1");
        if (variable_layers)
            propose("support_style", "tree_slim");
    } else if (goal == "less_waste") {
        propose("sparse_infill_density", number(std::min(infill, 8.)) + "%");
        propose("wall_loops", number(std::min(walls, 2.)));
    }
    return out;
}

PrintGoalDialog::PrintGoalDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Printability and print goals"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    SetFont(Label::Body_14);
    auto *sizer = new wxBoxSizer(wxVERTICAL);

    // The plate's objects as placed, and the printer's limits.
    Plater               *plater = wxGetApp().plater();
    const Model          &model  = plater->model();
    PartPlate            *plate  = plater->get_partplate_list().get_curr_plate();
    const DynamicPrintConfig config = wxGetApp().preset_bundle->full_config();
    std::vector<Printability::Object> objects;
    for (size_t o = 0; o < model.objects.size(); ++o) {
        const ModelObject *object = model.objects[o];
        for (size_t i = 0; i < object->instances.size(); ++i)
            if (plate != nullptr && plate->contain_instance(int(o), int(i))) {
                TriangleMesh mesh = object->raw_mesh();
                mesh.transform(object->instances[i]->get_matrix());
                objects.push_back({object->name, mesh.its});
                m_objects.push_back(int(o));
                const Vec3d size = object->instance_bounding_box(i).size();
                m_object_lines.push_back("Object " + std::to_string(objects.size()) + " (" + object->name + "): " + number(std::round(size.x())) +
                                         " x " + number(std::round(size.y())) + " x " + number(std::round(size.z())) + " mm");
                break; // one placement an object; its other instances are copies
            }
    }
    Printability::Limits limits;
    if (const auto *area = config.option<ConfigOptionPoints>("printable_area"))
        for (const Vec2d &p : area->values)
            limits.bed.merge(p);
    if (const auto *h = config.option<ConfigOptionFloat>("printable_height"))
        limits.height = h->value;
    if (const auto *n = config.option<ConfigOptionFloats>("nozzle_diameter"); n && !n->values.empty())
        limits.nozzle = n->values.front();
    const std::vector<Printability::Finding> findings = Printability::check(objects, limits);

    // What settings advice is asked about, in English for the AI service.
    PresetBundle &bundle = *wxGetApp().preset_bundle;
    m_plate.printer = bundle.printers.get_edited_preset().name;
    m_plate.nozzle  = limits.nozzle;
    // The range every extruder can print: the highest of their minimums and the lowest of their maximums.
    if (const auto *v = config.option<ConfigOptionFloats>("min_layer_height"); v && !v->values.empty())
        m_plate.min_layer = *std::max_element(v->values.begin(), v->values.end());
    if (const auto *v = config.option<ConfigOptionFloats>("max_layer_height"); v && !v->values.empty())
        m_plate.max_layer = *std::min_element(v->values.begin(), v->values.end());
    m_plate.process = bundle.prints.get_edited_preset().name;
    for (size_t i = 0; i < bundle.filament_presets.size(); ++i) {
        const Preset     *f    = bundle.filaments.find_preset(bundle.filament_presets[i], false, true);
        const std::string type = f != nullptr && f->config.has("filament_type") ? f->config.opt_string("filament_type", 0u) : std::string();
        m_plate.filaments.push_back("Filament " + std::to_string(i + 1) + ": " + bundle.filament_presets[i] + (type.empty() ? "" : " (" + type + ")"));
    }
    for (size_t o : m_objects)
        if (o < model.objects.size() && !model.objects[o]->layer_height_profile.empty())
            m_variable_layers = true;
    Printability::SupportFacts support_facts;
    for (const auto &f : findings)
        support_facts.needs |= f.kind == Printability::Kind::Overhang || f.kind == Printability::Kind::Bridge;
    support_facts.on              = config.has("enable_support") && config.opt_bool("enable_support");
    support_facts.variable_layers = m_variable_layers;
    support_facts.style           = config.has("support_style") ? config.opt_serialize("support_style") : std::string();
    const std::vector<Printability::SupportNote> support_notes = Printability::support_notes(support_facts);
    for (const auto &f : findings)
        m_plate.findings.push_back(SettingsAdvice::finding_text(f, "Object " + std::to_string(f.object + 1)));

    using namespace NIALook;
    m_body  = scroll_body(this);
    auto *v = new wxBoxSizer(wxVERTICAL);
    v->Add(text(m_body, _L("Likely problems with this plate, and goals that change its settings."), Role::Body, 640), 0, wxBOTTOM, FromDIP(kSmall));
    v->Add(text(m_body, _L("Read from the model's shape before slicing: estimates, not a prediction of how the print turns out."), Role::Note, 640),
           0, wxBOTTOM, FromDIP(kPad));

    // The likely problems, read from the shape.
    wxBoxSizer *content  = nullptr;
    StaticBox  *problems = card(m_body, _L("Likely problems"), content);
    // One wrapped line each, not a scrolling box: the window's own body scrolls when they do not fit.
    std::vector<wxString> lines;
    for (const auto &f : findings)
        lines.push_back(explain(f, f.object < objects.size() ? objects[f.object].name : std::string()));
    for (const auto note : support_notes)
        lines.push_back(explain(note));
    if (lines.empty())
        content->Add(text(problems, _L("Nothing found on this plate."), Role::Body), 0);
    for (const wxString &line : lines)
        content->Add(text(problems, line, Role::Body, 640), 0, wxBOTTOM, FromDIP(kSmall));
    v->Add(problems, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));
    BOOST_LOG_TRIVIAL(info) << "print goal: " << objects.size() << " objects checked, " << findings.size() << " findings";
    for (const auto &f : findings)
        BOOST_LOG_TRIVIAL(info) << "print goal: finding " << int(f.kind) << " object " << f.object << " amount " << f.amount << " other " << f.other;

    // Goals, or your AI service: the settings each would change, previewed, compared and applied.
    StaticBox *goal_card = card(m_body, _L("Print goals"), content);
    content->Add(text(goal_card, _L("Choose a goal to see the settings it changes for this plate's objects, or ask your AI service."), Role::Note, 640),
                 0, wxBOTTOM, FromDIP(kGap));
    auto *goals = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES) /* buttons keep their own width */;
    const std::pair<const char *, wxString> list[] = {{"stronger", _L("Stronger")}, {"faster", _L("Faster")}, {"cleaner", _L("Cleaner surface")}, {"less_waste", _L("Less waste")}, {"figure_supports", _L("Figurine supports")}};
    for (const auto &[id, name] : list) {
        auto *b = button(goal_card, name);
        const std::string goal = id;
        b->Bind(wxEVT_BUTTON, [this, goal](wxCommandEvent &) { choose(goal); });
        goals->Add(b, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
        m_goal_buttons.push_back(b);
    }
    // Advice from the person's AI service: the same kind of changes, each with a reason, previewed and applied below.
    m_ask = button(goal_card, _L("Ask your AI service") + dots);
    m_ask->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { ask(); });
    m_ask->Enable(!m_objects.empty());
    goals->Add(m_ask, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
    content->Add(goals, 0, wxEXPAND | wxBOTTOM, FromDIP(kSmall));
    m_change_text = new wxTextCtrl(goal_card, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(640), FromDIP(110)), wxTE_MULTILINE | wxTE_READONLY);
    text_box(m_change_text);
    content->Add(m_change_text, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    auto *actions = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES) /* buttons keep their own width */;
    m_apply       = button(goal_card, _L("Apply to this plate's objects"), true);
    m_apply->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { apply(); });
    m_preview = button(goal_card, _L("Preview estimates"));
    m_preview->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { preview(); });
    // Every goal side by side, with time and cost (print-time trade-offs).
    m_tradeoffs = button(goal_card, _L("Time and cost of each goal") + dots);
    m_tradeoffs->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CallAfter([this] { tradeoffs(); }); });
    m_tradeoffs->Enable(!m_objects.empty());
    actions->Add(m_apply, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
    actions->Add(m_preview, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
    actions->Add(m_tradeoffs, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
    content->Add(actions, 0, wxEXPAND);
    m_estimate = text(goal_card, wxEmptyString, Role::Note, 640);
    content->Add(m_estimate, 0, wxTOP, FromDIP(kSmall));
    v->Add(goal_card, 0, wxEXPAND);

    auto *pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(v, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);
    auto *buttons = new DialogButtons(this, {"OK"});
    buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    sizer->Add(buttons, 0, wxEXPAND);

    choose(std::string());
    SetSizerAndFit(sizer);
    fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    apply_theme();
}

void PrintGoalDialog::apply_theme() { NIALook::retheme(this); }

PrintGoalDialog::~PrintGoalDialog() { m_alive->store(false); }

void PrintGoalDialog::choose(const std::string &goal)
{
    m_goal    = goal;
    m_changes = goal.empty() ? std::vector<Change>() : goal_changes(goal, wxGetApp().preset_bundle->full_config(), m_variable_layers);
    m_reasons.clear();
    m_summary.clear();
    show_changes();
    if (!goal.empty())
        BOOST_LOG_TRIVIAL(info) << "print goal: " << goal << " proposes " << m_changes.size() << " changes";
}

void PrintGoalDialog::refresh_plate()
{
    // The values as they are now, read again on each ask: an Apply in this window gives objects their own values.
    m_plate.settings = SettingsAdvice::settings_of(wxGetApp().preset_bundle->full_config());
    m_plate.objects.clear();
    const Model &model = wxGetApp().plater()->model();
    std::vector<const ModelObject *> on_plate;
    for (size_t i = 0; i < m_objects.size() && i < m_object_lines.size(); ++i) {
        if (size_t(m_objects[i]) >= model.objects.size())
            continue;
        const ModelObject *object = model.objects[size_t(m_objects[i])];
        on_plate.push_back(object);
        // The object's own values of the listed settings, which it prints with instead of the process's.
        std::string own;
        for (const std::string &key : SettingsAdvice::keys())
            if (object->config.has(key))
                own += (own.empty() ? "" : ", ") + key + " " + object->config.opt_serialize(key);
        m_plate.objects.push_back(own.empty() ? m_object_lines[i] : m_object_lines[i] + "; its own settings: " + own);
    }
    // The value each object prints with: its own, or the process's. When all agree, that is the value now, and a change
    // to it would change nothing; when they differ, the setting is marked so, and a change to any value is kept.
    for (SettingsAdvice::Setting &setting : m_plate.settings) {
        std::set<std::string> printed;
        bool                  falls_back = false; // an object prints the process's value
        for (const ModelObject *object : on_plate) {
            falls_back |= !object->config.has(setting.key);
            printed.insert(object->config.has(setting.key) ? object->config.opt_serialize(setting.key) : setting.value);
        }
        setting.varies = printed.size() > 1;
        if (printed.size() == 1)
            setting.value = *printed.begin();
        else if (setting.varies && !falls_back)
            setting.value.clear();
    }
}

void PrintGoalDialog::ask()
{
    if (m_running)
        return;
    refresh_plate();
    SettingsAdviceDialog dlg(this, m_plate);
    if (dlg.ShowModal() != wxID_OK || dlg.changes().empty())
        return;
    take("advice", dlg.changes(), dlg.summary());
}

void PrintGoalDialog::take_advice(const std::vector<SettingsAdvice::Change> &changes, const std::string &summary)
{
    // Proposed for another print's settings: each is set against what this plate prints with now, and one that would
    // change nothing here is left out.
    refresh_plate();
    std::vector<SettingsAdvice::Change> kept;
    for (SettingsAdvice::Change c : changes) {
        const auto s = std::find_if(m_plate.settings.begin(), m_plate.settings.end(), [&c](const SettingsAdvice::Setting &s) { return s.key == c.key; });
        if (s == m_plate.settings.end() || (!s->varies && s->value == c.proposed))
            continue;
        c.now = s->varies ? std::string() : s->value;
        kept.push_back(std::move(c));
    }
    take("diagnosis", kept, summary);
}

void PrintGoalDialog::take(const std::string &goal, const std::vector<SettingsAdvice::Change> &changes, const std::string &summary)
{
    m_goal = goal;
    m_changes.clear();
    m_reasons.clear();
    for (const SettingsAdvice::Change &c : changes) {
        m_changes.push_back({c.key, c.now, c.proposed});
        m_reasons.push_back(c.reason);
    }
    m_summary = summary;
    show_changes();
    BOOST_LOG_TRIVIAL(info) << "print goal: " << (goal == "advice" ? "settings advice" : "failure diagnosis") << " proposes " << m_changes.size() << " changes";
}

void PrintGoalDialog::tradeoffs()
{
    if (m_running)
        return;
    const DynamicPrintConfig config = wxGetApp().preset_bundle->full_config();
    std::vector<PrintTradeoffDialog::Variant> variants{{std::string(), _L("As it is"), {}}};
    const std::pair<const char *, wxString> list[] = {{"stronger", _L("Stronger")}, {"faster", _L("Faster")}, {"cleaner", _L("Cleaner surface")}, {"less_waste", _L("Less waste")}, {"figure_supports", _L("Figurine supports")}};
    for (const auto &[id, name] : list)
        variants.push_back({id, name, goal_changes(id, config, m_variable_layers)});
    if ((m_goal == "advice" || m_goal == "diagnosis") && !m_changes.empty())
        variants.push_back({m_goal, m_goal == "advice" ? _L("Settings advice") : _L("Failure diagnosis"), m_changes});
    PrintTradeoffDialog dlg(this, std::move(variants));
    if (dlg.ShowModal() != wxID_OK || dlg.chosen() == m_goal)
        return;
    choose(dlg.chosen());
}

void PrintGoalDialog::show_changes()
{
    wxString text = m_summary.empty() ? wxString() : from_u8(m_summary) + "\n";
    for (size_t i = 0; i < m_changes.size(); ++i) {
        const Change &c = m_changes[i];
        text += (text.empty() ? "" : "\n") + format_wxstr(
                    // TRN A setting change: %1% the setting's name, %2% its value now, %3% the value it would take.
                    _L("%1%: %2% → %3%"), label_of(c.key), shown_now(c.key, c.now), shown_value(c.key, c.proposed));
        if (i < m_reasons.size() && !m_reasons[i].empty())
            text += "\n    " + from_u8(m_reasons[i]);
    }
    m_change_text->SetValue(m_goal.empty()                               ? _L("Choose a goal, or ask your AI service.") :
                            m_changes.empty() && m_goal == "diagnosis" ? text + (text.empty() ? "" : "\n") +
                                                                               _L("None of the proposed changes would change what this plate prints with.") :
                            m_changes.empty()                          ? _L("The settings already meet this goal.") :
                                                                         text);
    m_preview->Enable(!m_changes.empty() && !m_running);
    m_apply->Enable(!m_changes.empty() && !m_objects.empty());
    m_estimate->SetLabel(wxEmptyString);
}

bool slice_variants(const std::vector<std::vector<PrintGoalDialog::Change>> &variants, std::shared_ptr<std::atomic<bool>> alive,
                    std::function<void(size_t, const SetupCompare::Estimate &)> each, std::function<void()> done)
{
    // The app's own slicer on a copy of the project, with the printer and filaments as they are and one process file per
    // variant. Nothing in the project changes; the copy is removed at the end.
    Plater                   *plater = wxGetApp().plater();
    PresetBundle             &bundle = *wxGetApp().preset_bundle;
    const fs::path            work   = fs::temp_directory_path() / fs::unique_path("nia-goal-%%%%-%%%%-%%%%");
    boost::system::error_code ec;
    fs::create_directories(work / "data", ec);
    const fs::path project = work / "project.3mf";
    const Preset  &process = bundle.prints.get_edited_preset();
    bool ok = !ec && plater->export_3mf_copy(project) &&
              SetupCompare::write_config(bundle.printers.get_edited_preset().config, bundle.printers.get_edited_preset().name, "machine", (work / "machine.json").string());
    ConfigSubstitutionContext ctx{ForwardCompatibilitySubstitutionRule::Enable};
    for (size_t v = 0; ok && v < variants.size(); ++v) {
        DynamicPrintConfig config = process.config;
        for (const PrintGoalDialog::Change &c : variants[v])
            config.set_deserialize(c.key, c.proposed, ctx);
        fs::create_directories(work / ("v" + std::to_string(v)), ec);
        ok = !ec && SetupCompare::write_config(config, process.name, "process", (work / ("v" + std::to_string(v) + ".json")).string());
    }
    std::vector<std::string> filaments;
    for (size_t i = 0; ok && i < bundle.filament_presets.size(); ++i) {
        const Preset *f = bundle.filaments.find_preset(bundle.filament_presets[i], false, true);
        filaments.push_back((work / ("filament-" + std::to_string(i + 1) + ".json")).string());
        ok = f != nullptr && SetupCompare::write_config(f->config, f->name, "filament", filaments.back());
    }
    if (!ok) {
        fs::remove_all(work, ec);
        return false;
    }
    const int         plate = plater->get_partplate_list().get_curr_plate_index() + 1;
    const std::string exe   = SetupCompare::self_executable();
    const size_t      count = variants.size();
    std::thread([alive, work, project, plate, exe, filaments, count, each = std::move(each), done = std::move(done)]() {
        for (size_t v = 0; v < count && alive->load(); ++v) {
            const fs::path out  = work / ("v" + std::to_string(v));
            auto           args = SetupCompare::slicer_arguments(project.string(), out.string(), (work / "data").string(), (work / "machine.json").string(),
                                                                 (work / ("v" + std::to_string(v) + ".json")).string(), filaments);
            args[3] = std::to_string(plate); // --slice <plate>
            ProcessRunner::run_sync(exe, args, alive.get()); // stopped when the window closes
            SetupCompare::Estimate    e;
            boost::system::error_code ec;
            for (fs::directory_iterator it(out, ec), end; !ec && it != end; it.increment(ec))
                if (it->path().extension() == ".gcode") {
                    e = SetupCompare::read_gcode(it->path().string());
                    break;
                }
            wxGetApp().CallAfter([alive, v, e, each]() {
                if (alive->load())
                    each(v, e);
            });
        }
        boost::system::error_code ec;
        fs::remove_all(work, ec);
        wxGetApp().CallAfter([alive, done]() {
            if (alive->load())
                done();
        });
    }).detach();
    return true;
}

void PrintGoalDialog::preview()
{
    // Sliced twice, with the settings as they are and with the changes; the figures are the slicer's estimates.
    if (m_running || m_changes.empty())
        return;
    auto estimates = std::make_shared<std::vector<SetupCompare::Estimate>>(2);
    const std::string goal = m_goal;
    const bool started = slice_variants({{}, m_changes}, m_alive, [estimates](size_t v, const SetupCompare::Estimate &e) { (*estimates)[v] = e; },
                                        [this, estimates, goal]() {
        m_running = false;
        m_preview->Enable(!m_changes.empty());
        const SetupCompare::Estimate &now = (*estimates)[0], &with = (*estimates)[1];
        if (now.ok && with.ok)
            // TRN Estimates: %1% and %2% print times, %3% and %4% grams.
            m_estimate->SetLabel(format_wxstr(goal == "advice" || goal == "diagnosis" ? _L("Estimates: now %1%, %3% g; with the changes %2%, %4% g.") :
                                                                                        _L("Estimates: now %1%, %3% g; with the goal %2%, %4% g."),
                                              from_u8(now.time), from_u8(with.time), number(std::round(now.total_g * 100.) / 100.),
                                              number(std::round(with.total_g * 100.) / 100.)));
        else
            m_estimate->SetLabel(_L("The slicer gave no estimate for one of the two."));
        BOOST_LOG_TRIVIAL(info) << "print goal: preview " << goal << ": now " << now.time << " " << now.total_g << " g, with the goal " << with.time << " "
                                << with.total_g << " g";
        refit();
    });
    if (!started) {
        m_estimate->SetLabel(_L("The preview could not be prepared."));
        return;
    }
    m_running = true;
    m_preview->Enable(false);
    m_estimate->SetLabel(_L("Slicing a copy twice…"));
}

void PrintGoalDialog::apply()
{
    // One change for Undo: the goal's settings set on each object of the plate, as the object's own settings.
    if (m_changes.empty() || m_objects.empty())
        return;
    Plater *plater = wxGetApp().plater();
    {
        Plater::TakeSnapshot snapshot(plater, m_goal == "advice"    ? _u8L("Settings advice") :
                                              m_goal == "diagnosis" ? _u8L("Failure diagnosis") :
                                                                      "Print goal: " + m_goal);
        ConfigSubstitutionContext ctx{ForwardCompatibilitySubstitutionRule::Enable};
        for (const int o : m_objects) {
            if (size_t(o) >= plater->model().objects.size())
                continue;
            ModelObject *object = plater->model().objects[size_t(o)];
            for (const Change &c : m_changes)
                object->config.set_deserialize(c.key, c.proposed, ctx);
            plater->changed_object(o);
        }
    }
    wxGetApp().obj_list()->reload_all_plates();
    BOOST_LOG_TRIVIAL(info) << "print goal: applied " << m_goal << ": " << m_changes.size() << " settings to " << m_objects.size() << " objects";
    m_estimate->SetLabel(format_wxstr(_L_PLURAL("Applied to %1% object as its own settings. Edit > Undo takes it back.",
                                                "Applied to %1% objects as their own settings. Edit > Undo takes it back.", m_objects.size()),
                                      m_objects.size()));
    m_apply->Enable(false);
    refit();
}

void PrintGoalDialog::refit()
{
    // A longer line under the buttons wraps and the window grows with it, held to the screen, so OK stays in view.
    m_estimate->Wrap(FromDIP(640));
    NIALook::fit_window(this, m_body);
}

void PrintGoalDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : m_goal_buttons)
        b->Rescale();
    m_preview->Rescale();
    m_tradeoffs->Rescale();
    m_apply->Rescale();
    m_ask->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
