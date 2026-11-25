#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"

class Button;
class CheckBox;
class Label;
class wxGrid;
class wxScrolledWindow;
class wxWindow;

namespace Slic3r { namespace GUI {

// Slices a copy of the open plate once for each printer a person ticks, each with the process and filaments the app
// keeps for that printer, and shows the figures side by side. The app's own command-line slicer does the slicing in
// the background; nothing in the open project changes.
class SetupCompareDialog : public DPIDialog
{
public:
    explicit SetupCompareDialog(wxWindow *parent);
    ~SetupCompareDialog() override;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    struct Row
    {
        std::string printer;
        ::CheckBox *check{nullptr};
    };
    std::vector<Row>                   m_rows;
    wxScrolledWindow                  *m_list{nullptr};
    ::Button                          *m_compare{nullptr};
    ::Label                           *m_status{nullptr};
    wxGrid                            *m_grid{nullptr};
    std::shared_ptr<std::atomic<bool>> m_alive;
    bool                               m_running{false};

    void start();
    void fit_table();
};

}} // namespace Slic3r::GUI
