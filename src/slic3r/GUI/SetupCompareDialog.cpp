#include "SetupCompareDialog.hpp"

#include <algorithm>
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
#include <wx/grid.h>
#include <wx/scrolwin.h>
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
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/PrintGoalDialog.hpp"
#include "slic3r/GUI/ProcessRunner.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/CheckBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"
#include "slic3r/Utils/SetupCompare.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {
enum GridRow { rProcess, rDiffers, rFilaments, rPrinter, rTime, rTotal, rEach, rChanges, rPurge, rWarnings, rResult, rCount };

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
} // namespace

SetupCompareDialog::SetupCompareDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Compare setups"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);
    auto *sizer = new wxBoxSizer(wxVERTICAL);

    auto *intro = new Label(this, _L("Slices a copy of this plate once for each setup you tick and shows the slicer's estimates side by side: "
                                     "other printers, each with the process and filaments kept for it, or other process presets on the printer "
                                     "selected now, with its filaments. Saved presets are used, and the settings now where you tick them; "
                                     "post-processing scripts are not. Nothing in this project changes."),
                            LB_AUTO_WRAP);
    intro->SetMinSize(wxSize(FromDIP(640), -1));
    sizer->Add(intro, 0, wxEXPAND | wxALL, FromDIP(12));

    m_list = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(150)), wxVSCROLL);
    m_list->SetBackgroundColour(*wxWHITE);
    m_list->SetScrollRate(0, FromDIP(10));
    auto              *list_sizer = new wxBoxSizer(wxVERTICAL);
    const PresetBundle &bundle    = *wxGetApp().preset_bundle;
    const std::string  selected   = bundle.printers.get_selected_preset_name();
    for (const Preset &preset : bundle.printers.get_presets()) {
        if (!preset.is_visible || preset.is_default || preset.printer_technology() != ptFFF)
            continue;
        auto *row   = new wxBoxSizer(wxHORIZONTAL);
        auto *check = new ::CheckBox(m_list);
        check->SetValue(preset.name == selected);
        row->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        row->Add(new Label(m_list, from_u8(preset.name)), 1, wxALIGN_CENTER_VERTICAL);
        list_sizer->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        m_rows.push_back({preset.name, check});
    }
    m_list->SetSizer(list_sizer);
    m_list->FitInside();
    sizer->Add(new Label(this, _L("Printers")), 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));
    sizer->Add(m_list, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

    // Process presets on the printer selected now (slice comparison): the same printer and filaments, other settings.
    m_processes = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(120)), wxVSCROLL);
    m_processes->SetBackgroundColour(*wxWHITE);
    m_processes->SetScrollRate(0, FromDIP(10));
    auto *process_sizer = new wxBoxSizer(wxVERTICAL);
    auto  add_process   = [this, process_sizer](const std::string &name, bool edited, const wxString &label) {
        auto *row   = new wxBoxSizer(wxHORIZONTAL);
        auto *check = new ::CheckBox(m_processes);
        check->SetValue(false);
        row->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        row->Add(new Label(m_processes, label), 1, wxALIGN_CENTER_VERTICAL);
        process_sizer->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        m_process_rows.push_back({name, edited, check});
    };
    const Preset &edited = bundle.prints.get_edited_preset();
    if (edited.is_dirty)
        // TRN %1% is a process preset's name.
        add_process(edited.name, true, format_wxstr(_L("%1%, with the changes not saved"), from_u8(edited.name)));
    for (const Preset &preset : bundle.prints.get_presets())
        if (preset.is_visible && preset.is_compatible && !preset.is_default)
            add_process(preset.name, false, from_u8(preset.name));
    m_processes->SetSizer(process_sizer);
    m_processes->FitInside();
    // TRN %1% is a printer preset's name.
    sizer->Add(new Label(this, format_wxstr(_L("Process presets on %1%"), from_u8(selected))), 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
    sizer->Add(m_processes, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

    auto *action = new wxBoxSizer(wxHORIZONTAL);
    m_compare    = new ::Button(this, _L("Compare"));
    m_compare->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_compare->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { start(); });
    action->Add(m_compare, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    m_status = new Label(this, wxEmptyString);
    action->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    sizer->Add(action, 0, wxEXPAND | wxALL, FromDIP(12));

    m_grid = new wxGrid(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(640), FromDIP(300)));
    m_grid->CreateGrid(rCount, 0);
    m_grid->EnableEditing(false);
    m_grid->EnableDragGridSize(false);
    m_grid->SetRowLabelSize(FromDIP(190));
    // A table to read: no current-cell box, and no highlighted labels (wx 3.3's overlay selection marks them).
    m_grid->DisableOverlaySelection();
    m_grid->SetCellHighlightPenWidth(0);
    m_grid->SetCellHighlightROPenWidth(0);
    const wxString labels[rCount] = {_L("Process"), _L("Differs from the first"), _L("Filaments"), _L("Printer"), _L("Print time"), _L("Material, total"), _L("Material per filament"),
                                     _L("Filament changes"), _L("Purged material"), _L("Warnings"), _L("Result")};
    for (int r = 0; r < rCount; ++r)
        m_grid->SetRowLabelValue(r, labels[r]);
    const bool dark = wxGetApp().dark_mode();
    m_grid->SetDefaultCellBackgroundColour(dark ? wxColour(45, 45, 49) : *wxWHITE);
    m_grid->SetDefaultCellTextColour(dark ? wxColour(239, 239, 240) : *wxBLACK);
    m_grid->SetLabelBackgroundColour(dark ? wxColour(54, 54, 60) : wxColour(238, 238, 238));
    m_grid->SetLabelTextColour(dark ? wxColour(239, 239, 240) : *wxBLACK);
    m_grid->SetGridLineColour(dark ? wxColour(80, 80, 85) : wxColour(220, 220, 220));
    sizer->Add(m_grid, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

    auto *buttons = new DialogButtons(this, {"OK"});
    buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    sizer->Add(buttons, 0, wxEXPAND);

    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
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
        return;
    }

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
    if (m_grid->GetNumberCols() > 0)
        m_grid->DeleteCols(0, m_grid->GetNumberCols());
    std::vector<DynamicPrintConfig> processes; // per column, for the settings that differ
    for (const Setup &setup : setups) {
        const std::string &name = setup.printer;
        CompareJob job;
        job.column = int(jobs.size());
        job.printer = name;
        m_grid->AppendCols(1);
        m_grid->SetColLabelValue(job.column, setup.process.empty() ? from_u8(name) :
                                             setup.edited          ? format_wxstr(_L("%1% (not saved)"), from_u8(setup.process)) :
                                                                     from_u8(setup.process));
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
            m_grid->SetCellValue(rPrinter, job.column, printer_text(printer->config));
        }
        const Preset *print = process.empty() ? nullptr : bundle.prints.find_preset(process, false, true);
        m_grid->SetCellValue(rProcess, job.column, from_u8(process));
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
        m_grid->SetCellValue(rFilaments, job.column, names);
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
            m_grid->SetCellValue(rResult, job.column, format_wxstr(_L("Not sliced: preset \"%1%\" was not found."), from_u8(job.missing)));
            BOOST_LOG_TRIVIAL(warning) << "setup compare: " << name << ": not sliced, preset not found: " << job.missing;
        } else
            m_grid->SetCellValue(rResult, job.column, _L("Waiting"));
        jobs.push_back(std::move(job));
    }
    // The process settings each column differs in from the first, with its own values.
    for (size_t c = 0; c < processes.size(); ++c) {
        if (c == 0) {
            m_grid->SetCellValue(rDiffers, 0, processes.size() > 1 ? _L("The others are compared with this one") : wxString());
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
            // TRN A setting and its value in this column, e.g. "Layer height: 0.28 mm".
            text += (text.empty() ? "" : "\n") + format_wxstr(_L("%1%: %2%"), _(def->full_label.empty() ? def->label : def->full_label),
                                                               processes[c].has(keys[i]) ? shown_value(keys[i], one_value(processes[c], keys[i])) : _L("not set"));
        }
        if (keys.size() > kDiffersShown)
            text += "\n" + format_wxstr(_L_PLURAL("and %1% more", "and %1% more", keys.size() - kDiffersShown), keys.size() - kDiffersShown);
        m_grid->SetCellValue(rDiffers, int(c), keys.empty() ? _L("No process setting differs") : text);
        BOOST_LOG_TRIVIAL(info) << "setup compare: column " << c << " differs from the first in " << keys.size() << " process settings";
    }
    fit_table();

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
                const int c = job.column;
                if (!result.ran)
                    return;
                const auto &e = result.estimate;
                const auto &o = result.outcome;
                if (e.ok) {
                    m_grid->SetCellValue(rTime, c, from_u8(e.time));
                    m_grid->SetCellValue(rTotal, c, format_wxstr("%1$.2f g", e.total_g));
                    wxString each;
                    for (size_t i = 0; i < e.filament_g.size(); ++i)
                        each += (each.empty() ? "" : "\n") + format_wxstr("%1%: %2$.2f g", i + 1, e.filament_g[i]);
                    m_grid->SetCellValue(rEach, c, each);
                    m_grid->SetCellValue(rChanges, c, e.filament_changes < 0 ? _L("Not reported") : wxString::Format("%d", e.filament_changes));
                    m_grid->SetCellValue(rPurge, c, e.flush_g < 0. ? _L("Not reported for this printer") : format_wxstr("%1$.2f g", e.flush_g));
                }
                wxString warnings;
                for (const std::string &w : o.warnings)
                    warnings += (warnings.empty() ? "" : "\n") + from_u8(w);
                if (warnings.empty())
                    warnings = o.result_file ? _L("None") : _L("None printed (this system keeps no slicing report)");
                m_grid->SetCellValue(rWarnings, c, warnings);
                const bool ok = e.ok && result.exit_code == 0;
                m_grid->SetCellValue(rResult, c,
                                     ok ? _L("Sliced") :
                                          format_wxstr(_L("Not sliced: %1%"), o.error.empty() ? format_wxstr(_L("the slicer ended with code %1%"), result.exit_code) :
                                                                                                 from_u8(o.error)));
                fit_table();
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

void SetupCompareDialog::fit_table()
{
    // The window grows with the table, to the size of the screen; past that the table scrolls.
    m_grid->AutoSize();
    // The table's own height: its column labels and rows (the grid's best size can include room it does not use).
    wxSize best = m_grid->GetBestSize();
    best.y      = m_grid->GetColLabelSize();
    for (int r = 0; r < m_grid->GetNumberRows(); ++r)
        best.y += m_grid->GetRowSize(r);
    const wxSize screen = wxGetDisplaySize();
    // The room the rest of the window leaves on the screen; the table scrolls past that.
    const int rest = GetSize().y - m_grid->GetSize().y;
    m_grid->SetMinSize(wxSize(std::min(best.x + FromDIP(24), screen.x * 9 / 10 - FromDIP(40)),
                              std::max(FromDIP(160), std::min(best.y + FromDIP(24), screen.y * 9 / 10 - rest))));
    GetSizer()->SetSizeHints(this);
    Fit();
    Layout();
}

void SetupCompareDialog::on_dpi_changed(const wxRect &)
{
    m_compare->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
