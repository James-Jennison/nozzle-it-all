#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <wx/string.h>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/Utils/SetupCompare.hpp"

class Button;
class CheckBox;
class Label;
class StaticBox;
class wxScrolledWindow;
class wxWindow;

namespace Slic3r { namespace GUI {

// Slices a copy of the open plate once for each setup a person ticks and shows them side by side, a card each: a
// printer, with the process and filaments the app keeps for it, or a process preset on the printer selected now (or the
// settings now, with changes not saved), with its filaments; the process settings each differs in from the first are
// listed. The app's own command-line slicer does the slicing in the background; nothing in the open project changes.
class SetupCompareDialog : public DPIDialog
{
public:
    explicit SetupCompareDialog(wxWindow *parent);
    ~SetupCompareDialog() override;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { NIALook::retheme(this); }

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
    // One setup compared: what it is, what the slicer said, and the pieces of its card that change.
    struct Column
    {
        wxString               title, subtitle, printer_text, filaments, differs;
        bool                   waiting = true;
        bool                   sliced  = false;
        wxString               failure; ///< why it was not sliced; empty while waiting or when sliced
        SetupCompare::Estimate estimate;
        SetupCompare::Outcome  outcome;

        StaticBox      *chip_fast{nullptr};
        StaticBox      *chip_light{nullptr};
        NIALook::Figure time, material;
        ::Label        *facts{nullptr};
        ::Label        *warnings{nullptr};
        ::Label        *state{nullptr};
    };

    std::vector<Row>                   m_rows;
    std::vector<ProcessRow>            m_process_rows;
    std::vector<Column>                m_columns;
    wxScrolledWindow                  *m_body{nullptr};
    ::Button                          *m_compare{nullptr};
    ::Label                           *m_status{nullptr};
    NIALook::CardRow                  *m_cards{nullptr};
    std::shared_ptr<std::atomic<bool>> m_alive;
    bool                               m_running{false};

    void start();
    void build_cards();
    void show(size_t column);
    void show_best();
};

}} // namespace Slic3r::GUI
