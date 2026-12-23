#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/Printability.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"
#include "slic3r/Utils/SetupCompare.hpp"

class Button;
class Label;
class wxString;
class wxScrolledWindow;
class wxTextCtrl;
class wxWindow;

namespace Slic3r {
class ConfigOption;
class DynamicPrintConfig;
namespace GUI {

// Before slicing: the plate's likely problems read from the model's shape, each explained, and print goals
// (stronger, faster, cleaner surface, less waste) as setting changes that can be previewed as estimates and then
// applied to the plate's objects as one change Undo takes back. The same changes can come from the person's AI service
// instead of a goal (settings advice, SettingsAdviceDialog), each with its reason.
class PrintGoalDialog : public DPIDialog
{
public:
    explicit PrintGoalDialog(wxWindow *parent);
    ~PrintGoalDialog() override;

    struct Change
    {
        std::string key;
        std::string now;
        std::string proposed;
    };

    /// Changes proposed by failure diagnosis for an earlier print, shown here against the open plate's own values; a
    /// change that would change nothing on this plate is left out. Nothing is applied before "Apply".
    void take_advice(const std::vector<SettingsAdvice::Change> &changes, const std::string &summary);

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { apply_theme(); }

private:
    std::vector<int>                   m_objects; // indices of the objects on the plate
    std::vector<std::string>           m_object_lines; // per object in m_objects: its number, name and size, for advice
    std::string                        m_goal;    // "stronger", "faster", "cleaner", "less_waste", "advice", "diagnosis", or empty
    std::vector<Change>                m_changes;
    std::vector<std::string>           m_reasons; // advice: one per change
    std::string                        m_summary; // advice: the AI service's summary
    SettingsAdvice::Plate              m_plate;   // what advice is asked about: the plate, its printer and likely problems
    std::vector<::Button *>            m_goal_buttons;
    wxScrolledWindow                  *m_body{nullptr};
    wxTextCtrl                        *m_findings{nullptr}; // null when nothing was found
    wxTextCtrl                        *m_change_text{nullptr};
    ::Label                           *m_estimate{nullptr};
    ::Button                          *m_preview{nullptr};
    ::Button                          *m_tradeoffs{nullptr};
    ::Button                          *m_apply{nullptr};
    ::Button                          *m_ask{nullptr};
    std::shared_ptr<std::atomic<bool>> m_alive;
    bool                               m_running{false};
    bool                               m_variable_layers{false}; // an object on the plate has a layer height profile

    void choose(const std::string &goal);
    void ask();
    void refresh_plate();
    void take(const std::string &goal, const std::vector<SettingsAdvice::Change> &changes, const std::string &summary);
    void show_changes();
    void apply_theme();
    void preview();
    void tradeoffs();
    void apply();
    void refit();
};

/// The open plate sliced on a copy of the project by the app's own slicer, once per entry of *variants*: the process as
/// edited now with that entry's changes set on it (an empty entry: as it is). *each* is called on the GUI thread as each
/// finishes, with ok == false where the slicer gave no estimate, and *done* at the end; neither once *alive* is false.
/// False, with nothing started, when the copy or the settings files could not be written.
bool slice_variants(const std::vector<std::vector<PrintGoalDialog::Change>> &variants, std::shared_ptr<std::atomic<bool>> alive,
                    std::function<void(size_t, const SetupCompare::Estimate &)> each, std::function<void()> done);

// A setting's value as its field shows it: a choice by its name, on or off, a number with its unit.
wxString shown_value(const std::string &key, const std::string &value);
/// A setting's value now as shown_value gives it, or "differs by object" when *now* is empty (settings advice).
wxString shown_now(const std::string &key, const std::string &now);

// The setting changes a goal proposes from the current values: only those that differ.
// The goal "figure_supports" turns plate-only supports on, and takes tree-slim when *variable_layers* (organic supports do
// not work with adaptive layer heights).
std::vector<PrintGoalDialog::Change> goal_changes(const std::string &goal, const DynamicPrintConfig &config, bool variable_layers = false);

}} // namespace Slic3r::GUI
