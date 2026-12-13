#include "SetupCompareDialog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <wx/gdicmn.h>
#include <wx/scrolwin.h>
#include <wx/arrstr.h>
#include <wx/sizer.h>
#include <wx/stdpaths.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/PrintGoalDialog.hpp"
#include "slic3r/GUI/ProcessRunner.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/CheckBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"
#include "slic3r/Utils/SetupCompare.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {
constexpr size_t kDiffersShown = 8; // settings listed per column; the rest are counted

// One column: what is sliced, prepared on the GUI thread, then run on a worker.
struct CompareJob
{
    int                      column = 0;
    std::string              printer;
    std::string              missing; // a preset that could not be found: nothing is sliced
    std::string              printer_file, process_file;
    std::vector<std::string> filament_files;
};

struct Result
{
    bool                       ran = false;
    int                        exit_code = 0;
    SetupCompare::Estimate     estimate;
    SetupCompare::Outcome      outcome;
};

std::string strip_ini(std::string name)
{
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".ini") == 0)
        name.resize(name.size() - 4);
    return name;
}

wxString printer_text(const DynamicPrintConfig &config)
{
    BoundingBoxf bed;
    if (const auto *area = config.option<ConfigOptionPoints>("printable_area"))
        for (const Vec2d &p : area->values)
            bed.merge(p);
    const auto *height  = config.option<ConfigOptionFloat>("printable_height");
    const auto *nozzles = config.option<ConfigOptionFloats>("nozzle_diameter");
    const size_t heads  = nozzles ? nozzles->values.size() : 0;
    // TRN: a printer's build volume, toolheads and nozzle, e.g. "270 × 270 × 270 mm, 4 toolheads, 0.4 mm nozzle".
    return format_wxstr(_L_PLURAL("%1% × %2% × %3% mm, %4% toolhead, %5% mm nozzle", "%1% × %2% × %3% mm, %4% toolheads, %5% mm nozzle", heads),
                        bed.defined ? int(bed.size().x() + 0.5) : 0, bed.defined ? int(bed.size().y() + 0.5) : 0, height ? int(height->value + 0.5) : 0,
                        heads, nozzles && heads > 0 ? nozzles->values.front() : 0.);
}
// A setting's value as written, a list of equal values (one per extruder) as that one value.
std::string one_value(const DynamicPrintConfig &config, const std::string &key)
{
    if (const auto *list = dynamic_cast<const ConfigOptionVectorBase *>(config.option(key)); list != nullptr && list->size() > 1) {
        const std::vector<std::string> values = list->vserialize();
        if (std::all_of(values.begin(), values.end(), [&values](const std::string &v) { return v == values.front(); }))
            return values.front();
    }
    return config.opt_serialize(key);
}

constexpr int kCardWidth = 270; // DIP, one card per setup

// A time difference in words, "12 min shorter", with its role; empty when not comparable.
wxString versus(double secs, double first, NIALook::Role &role)
{
    if (secs < 0. || first < 0.)
        return {};
    const long long d = std::llround(std::abs(secs - first));
    if (d < 60) {
        role = NIALook::Role::Note;
        return _L("About the same as the first");
    }
    const wxString amount = d >= 3600 ? format_wxstr(_L("%1% h %2% min"), d / 3600, (d % 3600) / 60) : format_wxstr(_L("%1% min"), d / 60);
    role                  = secs < first ? NIALook::Role::Good : NIALook::Role::Warn;
    // TRN %1% is a length of time; compared with the first setup.
    return format_wxstr(secs < first ? _L("%1% shorter than the first") : _L("%1% longer than the first"), amount);
}
} // namespace

SetupCompareDialog::SetupCompareDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Compare setups"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);

    b->Add(text(m_body, _L("Slice this plate with other printers or process presets and see them side by side."), Role::Body, 640), 0, wxBOTTOM,
           FromDIP(kSmall));
    b->Add(text(m_body, _L("Saved presets are used, or the settings now where you tick them; post-processing scripts are not run. Nothing in "
                           "this project changes."),
                Role::Note, 640),
           0, wxBOTTOM, FromDIP(kPad));

    // What to compare: other printers, and other process presets on the printer selected now.
    const PresetBundle &bundle   = *wxGetApp().preset_bundle;
    const std::string   selected = bundle.printers.get_selected_preset_name();
    std::vector<std::pair<wxString, bool>> printers, processes;
    std::vector<std::string>               printer_names;
    for (const Preset &preset : bundle.printers.get_presets())
        if (preset.is_visible && !preset.is_default && preset.printer_technology() == ptFFF) {
            printers.emplace_back(from_u8(preset.name), preset.name == selected);
            printer_names.push_back(preset.name);
        }
    const Preset &edited = bundle.prints.get_edited_preset();
    std::vector<std::pair<std::string, bool>> process_names; // name, the settings now
    if (edited.is_dirty) {
        // TRN %1% is a process preset's name.
        processes.emplace_back(format_wxstr(_L("%1%, with the changes not saved"), from_u8(edited.name)), false);
        process_names.emplace_back(edited.name, true);
    }
    for (const Preset &preset : bundle.prints.get_presets())
        if (preset.is_visible && preset.is_compatible && !preset.is_default) {
            processes.emplace_back(from_u8(preset.name), false);
            process_names.emplace_back(preset.name, false);
        }
    // Side by side where the screen is wide enough, else one under the other.
    const bool  wide    = wxGetDisplaySize().x >= FromDIP(1200);
    auto       *choose  = new wxBoxSizer(wide ? wxHORIZONTAL : wxVERTICAL);
    wxBoxSizer *content = nullptr;
    StaticBox  *pcard   = card(m_body, _L("Printers"), content);
    content->Add(text(pcard, _L("Each with the process and filaments kept for it."), Role::Note), 0, wxBOTTOM, FromDIP(kGap));
    std::vector<::CheckBox *> checks;
    content->Add(check_list(pcard, printers, checks), 1, wxEXPAND);
    for (size_t i = 0; i < checks.size(); ++i)
        m_rows.push_back({printer_names[i], checks[i]});
    // TRN %1% is a printer preset's name.
    StaticBox *qcard = card(m_body, format_wxstr(_L("Process presets on %1%"), from_u8(selected)), content);
    content->Add(text(qcard, _L("With this printer and the project's filaments."), Role::Note), 0, wxBOTTOM, FromDIP(kGap));
    checks.clear();
    content->Add(check_list(qcard, processes, checks), 1, wxEXPAND);
    for (size_t i = 0; i < checks.size(); ++i)
        m_process_rows.push_back({process_names[i].first, process_names[i].second, checks[i]});
    // Side by side they share the width; one under the other each is as tall as its own list.
    choose->Add(pcard, wide ? 1 : 0, wxEXPAND | (wide ? wxRIGHT : wxBOTTOM), FromDIP(kGap));
    choose->Add(qcard, wide ? 1 : 0, wxEXPAND);
    b->Add(choose, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    auto *action = new wxBoxSizer(wxHORIZONTAL);
    m_compare    = new ::Button(m_body, _L("Compare"));
    m_compare->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_compare->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { start(); });
    action->Add(m_compare, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kPad));
    m_status = text(m_body, _L("Tick what to compare, then Compare."), Role::Note);
    action->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    b->Add(action, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    m_cards = new CardRow(m_body);
    b->Add(m_cards, 0, wxEXPAND);

    auto *pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(b, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);
    auto *buttons = new DialogButtons(this, {"OK"});
    buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    sizer->Add(buttons, 0, wxEXPAND);

    SetSizerAndFit(sizer);
    fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    retheme(this);
}

SetupCompareDialog::~SetupCompareDialog() { m_alive->store(false); }

void SetupCompareDialog::start()
{
    if (m_running)
        return;
    struct Setup
    {
        std::string printer;
        std::string process; ///< empty: the one the app keeps for the printer
        bool        edited = false;
    };
    std::vector<Setup> setups;
    for (const Row &row : m_rows)
        if (row.check->GetValue())
            setups.push_back({row.printer, std::string(), false});
    for (const ProcessRow &row : m_process_rows)
        if (row.check->GetValue())
            setups.push_back({wxGetApp().preset_bundle->printers.get_selected_preset_name(), row.process, row.edited});
    if (setups.empty()) {
        m_status->SetLabel(_L("Tick at least one printer or process preset."));
        NIALook::set_role(m_status, NIALook::Role::Warn);
        return;
    }
    NIALook::set_role(m_status, NIALook::Role::Note);

    Plater            *plater = wxGetApp().plater();
    PresetBundle      &bundle = *wxGetApp().preset_bundle;
    AppConfig         &config = *wxGetApp().app_config;
    const fs::path     work   = fs::temp_directory_path() / fs::unique_path("nia-compare-%%%%-%%%%-%%%%");
    boost::system::error_code ec;
    fs::create_directories(work / "data", ec);
    const fs::path project = work / "project.3mf";
    if (ec || !plater->export_3mf_copy(project)) {
        m_status->SetLabel(_L("Could not write a copy of the project to compare."));
        BOOST_LOG_TRIVIAL(error) << "setup compare: could not write the project copy to " << project.string();
        fs::remove_all(work, ec);
        return;
    }

    const size_t      filaments     = std::max<size_t>(1, bundle.filament_presets.size());
    const std::string selected      = bundle.printers.get_selected_preset_name();
    const int         plate         = plater->get_partplate_list().get_curr_plate_index() + 1;
    std::vector<CompareJob>  jobs;
    m_columns.clear();
    std::vector<DynamicPrintConfig> processes; // per column, for the settings that differ
    for (const Setup &setup : setups) {
        const std::string &name = setup.printer;
        CompareJob job;
        job.column = int(jobs.size());
        job.printer = name;
        Column column;
        column.title = setup.process.empty() ? from_u8(name) :
                       setup.edited          ? format_wxstr(_L("%1% (not saved)"), from_u8(setup.process)) :
                                               from_u8(setup.process);
        const fs::path dir = work / ("setup-" + std::to_string(job.column));
        fs::create_directories(dir, ec);

        // What the app selects on switching to this printer: the current choice for the selected one, else what it
        // remembers for it, else the printer's own defaults. Filaments in the project's slots, the last repeated.
        std::string              process;
        std::vector<std::string> kept;
        if (!setup.process.empty()) {
            process = setup.process;
            kept    = bundle.filament_presets;
        } else if (name == selected) {
            process = bundle.prints.get_selected_preset_name();
            kept    = bundle.filament_presets;
        } else {
            process = strip_ini(config.get_printer_setting(name, PRESET_PRINT_NAME));
            if (const std::string first = config.get_printer_setting(name, PRESET_FILAMENT_NAME); !first.empty()) {
                kept.push_back(strip_ini(first));
                for (unsigned i = 1; i < 1000; ++i) {
                    char key[32];
                    std::snprintf(key, sizeof(key), "filament_%02u", i);
                    const std::string f = config.get_printer_setting(name, key);
                    if (f.empty())
                        break;
                    kept.push_back(strip_ini(f));
                }
            }
        }
        const Preset *printer = bundle.printers.find_preset(name, false, true);
        if (printer != nullptr) {
            if (process.empty())
                if (const auto *d = printer->config.option<ConfigOptionString>("default_print_profile"))
                    process = d->value;
            if (kept.empty())
                if (const auto *d = printer->config.option<ConfigOptionStrings>("default_filament_profile"))
                    kept = d->values;
            column.printer_text = printer_text(printer->config);
        }
        const Preset *print = process.empty() ? nullptr : bundle.prints.find_preset(process, false, true);
        // TRN %1% is a printer preset's name.
        column.subtitle = setup.process.empty() ? from_u8(process) : format_wxstr(_L("on %1%"), from_u8(name));
        // The settings now, changes not saved included, where that is what was ticked.
        const DynamicPrintConfig *print_config = setup.edited ? &bundle.prints.get_edited_preset().config : print ? &print->config : nullptr;
        processes.push_back(print_config ? *print_config : DynamicPrintConfig());

        std::vector<const Preset *> used;
        wxString                    names;
        for (size_t i = 0; i < filaments && !kept.empty(); ++i) {
            const std::string &f = kept[std::min(i, kept.size() - 1)];
            used.push_back(bundle.filaments.find_preset(f, false, true));
            names += (names.empty() ? "" : "\n") + format_wxstr("%1%: %2%", i + 1, from_u8(f));
            if (used.back() == nullptr && job.missing.empty())
                job.missing = f;
        }
        column.filaments = names;
        if (printer == nullptr)
            job.missing = name;
        else if (print == nullptr)
            job.missing = process;
        else if (used.empty())
            job.missing = "filament";

        if (job.missing.empty()) {
            job.printer_file = (dir / "machine.json").string();
            job.process_file = (dir / "process.json").string();
            bool written     = SetupCompare::write_config(printer->config, printer->name, "machine", job.printer_file) &&
                           SetupCompare::write_config(*print_config, print->name, "process", job.process_file);
            for (size_t i = 0; i < used.size() && written; ++i) {
                job.filament_files.push_back((dir / ("filament-" + std::to_string(i + 1) + ".json")).string());
                written = SetupCompare::write_config(used[i]->config, used[i]->name, "filament", job.filament_files.back());
            }
            if (!written)
                job.missing = name;
        }
        if (!job.missing.empty()) {
            column.waiting = false;
            column.failure = format_wxstr(_L("Not sliced: preset \"%1%\" was not found."), from_u8(job.missing));
            BOOST_LOG_TRIVIAL(warning) << "setup compare: " << name << ": not sliced, preset not found: " << job.missing;
        }
        m_columns.push_back(std::move(column));
        jobs.push_back(std::move(job));
    }
    // The process settings each column differs in from the first, with its own values.
    for (size_t c = 0; c < processes.size(); ++c) {
        if (c == 0) {
            m_columns[0].differs = processes.size() > 1 ? _L("The others are compared with this one.") : wxString();
            continue;
        }
        std::vector<std::string> keys = SetupCompare::differing_settings(processes[0], processes[c]);
        // The settings people change most (those settings advice works with) first, the rest by name.
        const auto rank = [](const std::string &key) {
            const auto &main = SettingsAdvice::keys();
            return size_t(std::find(main.begin(), main.end(), key) - main.begin());
        };
        std::stable_sort(keys.begin(), keys.end(), [&rank](const std::string &a, const std::string &b) { return rank(a) < rank(b); });
        wxString                       text;
        for (size_t i = 0; i < keys.size() && i < kDiffersShown; ++i) {
            const ConfigOptionDef *def = print_config_def.get(keys[i]);
            if (def == nullptr)
                continue;
            // TRN A setting and its value in this column, e.g. "Layer height: 0.28 mm".
            text += (text.empty() ? "" : "\n") + format_wxstr(_L("%1%: %2%"), _(def->full_label.empty() ? def->label : def->full_label),
                                                               processes[c].has(keys[i]) ? shown_value(keys[i], one_value(processes[c], keys[i])) : _L("not set"));
        }
        if (keys.size() > kDiffersShown)
            text += "\n" + format_wxstr(_L_PLURAL("and %1% more", "and %1% more", keys.size() - kDiffersShown), keys.size() - kDiffersShown);
        m_columns[c].differs = keys.empty() ? _L("No process setting differs.") : text;
        BOOST_LOG_TRIVIAL(info) << "setup compare: column " << c << " differs from the first in " << keys.size() << " process settings";
    }
    build_cards();

    m_running = true;
    m_compare->Enable(false);
    m_status->SetLabel(format_wxstr(_L_PLURAL("Slicing %1% setup…", "Slicing %1% setups…", jobs.size()), jobs.size()));
    BOOST_LOG_TRIVIAL(info) << "setup compare: started, " << jobs.size() << " setups, plate " << plate;

    std::shared_ptr<std::atomic<bool>> alive = m_alive;
    const std::string                  exe   = SetupCompare::self_executable();
    std::thread([this, alive, jobs, exe, work, project, plate]() {
        for (const CompareJob &job : jobs) {
            if (!alive->load())
                break;
            Result result;
            if (job.missing.empty()) {
                const fs::path dir  = fs::path(job.printer_file).parent_path();
                auto           args = SetupCompare::slicer_arguments(project.string(), dir.string(), (work / "data").string(), job.printer_file,
                                                                     job.process_file, job.filament_files);
                args[3]             = std::to_string(plate); // --slice <plate>
                const auto run      = ProcessRunner::run_sync(exe, args, alive.get()); // stopped when the window closes
                result.ran          = true;
                result.exit_code    = run.exit_code;
                std::string json;
                {
                    boost::nowide::ifstream in((dir / "result.json").string(), std::ios::binary);
                    if (in)
                        json.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                }
                result.outcome = SetupCompare::read_outcome(json, run.stderr_output + run.stdout_output);
                boost::system::error_code ec;
                for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                    if (it->path().extension() == ".gcode") {
                        result.estimate = SetupCompare::read_gcode(it->path().string());
                        break;
                    }
            }
            wxGetApp().CallAfter([this, alive, job, result]() {
                if (!alive->load())
                    return;
                const size_t c = size_t(job.column);
                if (!result.ran || c >= m_columns.size())
                    return;
                const auto &e = result.estimate;
                const auto &o = result.outcome;
                Column     &col = m_columns[c];
                const bool  ok  = e.ok && result.exit_code == 0;
                col.waiting  = false;
                col.sliced   = ok;
                col.estimate = e;
                col.outcome  = o;
                if (!ok)
                    col.failure = format_wxstr(_L("Not sliced: %1%"), o.error.empty() ? format_wxstr(_L("the slicer ended with code %1%"), result.exit_code) :
                                                                                         from_u8(o.error));
                for (size_t k = 0; k < m_columns.size(); ++k)
                    show(k); // a time against the first changes when the first arrives
                show_best();
                m_cards->refit();
                NIALook::fit_window(this, m_body);
                if (ok)
                    BOOST_LOG_TRIVIAL(info) << "setup compare: " << job.printer << ": time " << e.time << ", total " << e.total_g << " g, changes "
                                            << e.filament_changes << ", purge " << (e.flush_g < 0. ? std::string("not reported") : std::to_string(e.flush_g))
                                            << ", warnings " << o.warnings.size();
                else
                    BOOST_LOG_TRIVIAL(warning) << "setup compare: " << job.printer << ": not sliced, code " << result.exit_code << ": " << o.error;
            });
        }
        boost::system::error_code ec;
        fs::remove_all(work, ec);
        wxGetApp().CallAfter([this, alive]() {
            if (!alive->load())
                return;
            m_running = false;
            m_compare->Enable(true);
            m_status->SetLabel(_L("Done. The figures are the slicer's own estimates."));
            BOOST_LOG_TRIVIAL(info) << "setup compare: done";
        });
    }).detach();
}

void SetupCompareDialog::build_cards()
{
    // One card per setup: what it is, its figures large, the facts the slicer reported, and how it differs.
    using namespace NIALook;
    m_cards->clear();
    for (Column &col : m_columns) {
        wxBoxSizer *content = nullptr;
        StaticBox  *box     = m_cards->add(kCardWidth, content);
        auto       *chips   = new wxBoxSizer(wxHORIZONTAL);
        col.chip_fast       = chip(box, _L("Fastest"));
        col.chip_light      = chip(box, _L("Least material"));
        chips->Add(col.chip_fast, 0, wxRIGHT, FromDIP(kSmall));
        chips->Add(col.chip_light, 0);
        // The chips take their row on every card, shown or not, so the figures line up.
        chips->Add(0, NIALook::chip_height(box)); // a row whose chips are all hidden counts as hidden; this keeps it
        content->Add(chips, 0, wxBOTTOM, FromDIP(kSmall));
        // The name in a fixed height (two lines of heading, two of note), so the figures line up across the cards.
        auto *names = new wxBoxSizer(wxVERTICAL);
        names->Add(text(box, col.title, Role::Heading, kCardWidth - 2 * kPad), 0);
        names->Add(text(box, col.subtitle, Role::Note, kCardWidth - 2 * kPad), 0);
        int w = 0, head = 0, note = 0;
        box->GetTextExtent("Ag", &w, &head, nullptr, nullptr, &Label::Head_14);
        box->GetTextExtent("Ag", &w, &note, nullptr, nullptr, &Label::Body_13);
        names->SetMinSize(wxSize(-1, 2 * head + 2 * note + FromDIP(kSmall)));
        content->Add(names, 0);
        col.time     = figure(box, content, _L("Print time"));
        col.material = figure(box, content, _L("Material"));
        col.facts    = text(box, wxEmptyString, Role::Note, kCardWidth - 2 * kPad);
        content->Add(col.facts, 0, wxTOP, FromDIP(kGap));
        if (!col.differs.IsEmpty()) {
            content->Add(text(box, _L("Differs from the first"), Role::FigureLabel), 0, wxTOP, FromDIP(kPad));
            content->Add(text(box, col.differs, Role::Body, kCardWidth - 2 * kPad), 0);
        }
        col.warnings = text(box, wxEmptyString, Role::Warn, kCardWidth - 2 * kPad);
        content->Add(col.warnings, 0, wxTOP, FromDIP(kGap));
        col.state = text(box, wxEmptyString, Role::Note, kCardWidth - 2 * kPad);
        content->Add(col.state, 0, wxTOP, FromDIP(kGap));
    }
    for (size_t c = 0; c < m_columns.size(); ++c)
        show(c);
    m_cards->refit();
    NIALook::fit_window(this, m_body);
    NIALook::retheme(this);
}

void SetupCompareDialog::show(size_t c)
{
    using NIALook::Role;
    Column                       &col   = m_columns[c];
    const SetupCompare::Estimate &e     = col.estimate;
    const int                     wrap  = FromDIP(kCardWidth - 2 * NIALook::kPad);
    const double                  first = m_columns[0].sliced ? SetupCompare::seconds_of(m_columns[0].estimate.time) : -1.;
    if (col.sliced) {
        col.time.value->SetLabel(from_u8(e.time));
        Role           role = Role::Note;
        const wxString vs   = c == 0 ? wxString() : versus(SetupCompare::seconds_of(e.time), first, role);
        col.time.line->SetLabel(vs);
        NIALook::set_role(col.time.line, role);
        col.material.value->SetLabel(format_wxstr("%1$.1f g", e.total_g));
        if (c > 0 && m_columns[0].sliced) {
            const double d = e.total_g - m_columns[0].estimate.total_g;
            // TRN %1% is a weight in grams; compared with the first setup.
            col.material.line->SetLabel(std::abs(d) < 0.5 ? _L("About the same as the first") :
                                        d < 0.        ? format_wxstr(_L("%1$.1f g less than the first"), -d) :
                                                        format_wxstr(_L("%1$.1f g more than the first"), d));
            NIALook::set_role(col.material.line, std::abs(d) < 0.5 ? Role::Note : d < 0. ? Role::Good : Role::Warn);
        }
    }
    // Facts the slicer reported for this setup; nothing is listed that it did not report.
    // The printer's build volume and nozzle where it differs from the first setup's (or on the first).
    wxString facts = c == 0 || col.printer_text != m_columns[0].printer_text ? col.printer_text : wxString();
    // The filaments the print uses, each with its weight; one not used is not listed.
    const wxArrayString names = wxSplit(col.filaments, '\n');
    if (col.sliced)
        for (size_t i = 0; i < e.filament_g.size(); ++i)
            if (e.filament_g[i] > 0.05)
                // TRN %1% is a filament's slot and preset name, e.g. "1: Generic PLA", %2% its weight in grams.
                facts += (facts.empty() ? "" : "\n") + format_wxstr(_L("%1%, %2$.1f g"), i < names.size() ? names[i] : wxString::Format("%zu", i + 1), e.filament_g[i]);
    if (col.sliced && e.filament_changes >= 0)
        facts += (facts.empty() ? "" : "\n") + format_wxstr(_L_PLURAL("%1% filament change", "%1% filament changes", e.filament_changes), e.filament_changes);
    if (col.sliced && e.flush_g >= 0.)
        facts += (facts.empty() ? "" : "\n") + format_wxstr(_L("%1$.1f g purged"), e.flush_g);
    if (!col.sliced)
        facts += (facts.empty() ? "" : "\n") + col.filaments;
    col.facts->SetLabel(facts);
    col.facts->Wrap(wrap);
    wxString warnings;
    for (const std::string &w : col.outcome.warnings)
        warnings += (warnings.empty() ? "" : "\n") + from_u8(w);
    col.warnings->SetLabel(warnings);
    col.warnings->Wrap(wrap);
    col.warnings->Show(!warnings.empty());
    col.state->SetLabel(col.waiting ? _L("Waiting to be sliced…") : col.failure);
    NIALook::set_role(col.state, col.failure.IsEmpty() ? Role::Note : Role::Danger);
    col.state->Wrap(wrap);
    col.state->Show(col.waiting || !col.failure.IsEmpty());
}

void SetupCompareDialog::show_best()
{
    // With two or more sliced, the fastest and the lightest carry a chip.
    size_t sliced = 0, fast = 0, light = 0;
    double best_t = -1., best_g = -1.;
    for (size_t c = 0; c < m_columns.size(); ++c) {
        const Column &col = m_columns[c];
        if (!col.sliced)
            continue;
        ++sliced;
        const double t = SetupCompare::seconds_of(col.estimate.time);
        if (t >= 0. && (best_t < 0. || t < best_t))
            best_t = t, fast = c;
        if (best_g < 0. || col.estimate.total_g < best_g)
            best_g = col.estimate.total_g, light = c;
    }
    for (size_t c = 0; c < m_columns.size(); ++c) {
        m_columns[c].chip_fast->Show(sliced > 1 && c == fast && best_t >= 0.);
        m_columns[c].chip_light->Show(sliced > 1 && c == light);
    }
}

void SetupCompareDialog::on_dpi_changed(const wxRect &)
{
    m_compare->Rescale();
    for (const Row &row : m_rows)
        row.check->Rescale();
    for (const ProcessRow &row : m_process_rows)
        row.check->Rescale();
    NIALook::fit_window(this, m_body);
    Refresh();
}

}} // namespace Slic3r::GUI
