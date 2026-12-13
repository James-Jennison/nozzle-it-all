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

// Slices a copy of the open plate once for each setup a person ticks and shows the figures side by side: a printer,
// with the process and filaments the app keeps for it, or a process preset on the printer selected now (or the
// settings now, with changes not saved), with its filaments; the process settings each differs in are listed. The app's own command-line slicer does the slicing in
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
    struct ProcessRow
    {
        std::string process;
        bool        edited{false}; ///< the settings now, with changes not saved
        ::CheckBox *check{nullptr};
    };
    std::vector<Row>                   m_rows;
    std::vector<ProcessRow>            m_process_rows;
    wxScrolledWindow                  *m_list{nullptr};
    wxScrolledWindow                  *m_processes{nullptr};
    ::Button                          *m_compare{nullptr};
    ::Label                           *m_status{nullptr};
    wxGrid                            *m_grid{nullptr};
    std::shared_ptr<std::atomic<bool>> m_alive;
    bool                               m_running{false};

    void start();
    void fit_table();
};

}} // namespace Slic3r::GUI
