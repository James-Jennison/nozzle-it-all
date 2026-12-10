#ifndef slic3r_GUI_CarePanel_hpp_
#define slic3r_GUI_CarePanel_hpp_

#include <atomic>
#include <memory>
#include <string>
#include <thread>

#include <wx/scrolwin.h>
#include <wx/string.h>

class wxBoxSizer;
class wxStaticText;

namespace Slic3r::GUI {

/// Care side of the Printer tab: the shown printer's maintenance, as its maker publishes it (each item with its
/// source) and as the user schedules it, each marked done on a date; the printer's own print time, read from its
/// history; and the latest calibrations made with its preset. The maker's guidance, the user's schedules and figures
/// worked out from the printer's history are labelled apart. Nothing here blocks printing.
class CarePanel final : public wxScrolledWindow
{
public:
    explicit CarePanel(wxWindow *parent);
    ~CarePanel() override;
    /// Rebuilds for the shown printer. Call when shown and when the printer changes.
    void reload();
    void set_active(bool active);
    void on_sys_color_changed();

private:
    void rebuild();
    /// Asks the printer for its job history totals on a worker thread this panel owns. One read request; no command.
    void read_totals();
    void mark_done(const std::string &item_id, const wxString &name);
    void add_schedule();
    void remove_schedule(const std::string &id, const wxString &name);

    wxBoxSizer   *m_rows{nullptr};
    std::string   m_host;
    std::string   m_model;
    std::string   m_preset;
    long long     m_total_s{-1}; ///< the printer's total print time, seconds; -1 while not known
    int           m_total_jobs{-1};
    std::shared_ptr<std::atomic<bool>> m_alive;
    std::shared_ptr<std::atomic<bool>> m_reading;
    std::shared_ptr<std::atomic<bool>> m_stop;
    std::thread                        m_reader;
};

/// The maker's and the user's care items for the printer at *host*, and whether one recorded as done is overdue or
/// due soon: one line for the send window, empty when nothing is due. Reads only this app's own record.
wxString care_reminder(const std::string &host);

} // namespace Slic3r::GUI

#endif // slic3r_GUI_CarePanel_hpp_
