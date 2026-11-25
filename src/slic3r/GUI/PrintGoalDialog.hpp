#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/Printability.hpp"

class Button;
class Label;
class wxTextCtrl;
class wxWindow;

namespace Slic3r {
class ConfigOption;
class DynamicPrintConfig;
namespace GUI {

// Before slicing: the plate's likely problems read from the model's shape, each explained, and print goals
// (stronger, faster, cleaner surface, less waste) as setting changes that can be previewed as estimates and then
// applied to the plate's objects as one change Undo takes back.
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

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    std::vector<int>                   m_objects; // indices of the objects on the plate
    std::string                        m_goal;    // "stronger", "faster", "cleaner", "less_waste", or empty
    std::vector<Change>                m_changes;
    std::vector<::Button *>            m_goal_buttons;
    wxTextCtrl                        *m_findings{nullptr};
    wxTextCtrl                        *m_change_text{nullptr};
    ::Label                           *m_estimate{nullptr};
    ::Button                          *m_preview{nullptr};
    ::Button                          *m_apply{nullptr};
    std::shared_ptr<std::atomic<bool>> m_alive;
    bool                               m_running{false};

    void choose(const std::string &goal);
    void preview();
    void apply();
    void refit();
};

// The setting changes a goal proposes from the current values: only those that differ.
std::vector<PrintGoalDialog::Change> goal_changes(const std::string &goal, const DynamicPrintConfig &config);

}} // namespace Slic3r::GUI
