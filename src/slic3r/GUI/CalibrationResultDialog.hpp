#pragma once

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/CalibrationJournal.hpp"

class ComboBox;
class Label;
class TextInput;
class wxScrolledWindow;
class wxWindow;

namespace Slic3r { namespace GUI {

// Records what a person read from a printed calibration test and, for a test whose result is a filament setting,
// saves it to the filament preset the test was made with after showing the change. Every outcome is kept in the
// calibration journal with the test it belongs to.
class CalibrationResultDialog : public DPIDialog
{
public:
    explicit CalibrationResultDialog(wxWindow *parent);

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    CalibrationJournal::Journal m_journal;
    bool                        m_journal_damaged = false; // the record could not be read: kept aside before the first save
    std::vector<size_t>         m_order; // indices into m_journal.tests, newest first
    wxScrolledWindow           *m_body{nullptr};
    ::ComboBox                 *m_tests{nullptr};
    ::Label                    *m_change{nullptr};
    ::TextInput                *m_value{nullptr};
    ::TextInput                *m_name{nullptr};
    ::TextInput                *m_note{nullptr};
    wxWindow                   *m_name_row{nullptr};

    const CalibrationJournal::Test *selected() const;
    void                            show_selected();
    bool                            finish(bool save);
};

}} // namespace Slic3r::GUI
