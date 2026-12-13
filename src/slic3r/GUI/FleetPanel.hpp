#ifndef slic3r_GUI_FleetPanel_hpp_
#define slic3r_GUI_FleetPanel_hpp_

#include "slic3r/Utils/FleetStatus.hpp"
#include "slic3r/Utils/MjpegStream.hpp"

#include <wx/image.h>
#include <wx/scrolwin.h>
#include <wx/timer.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class wxBoxSizer;
class wxStaticBitmap;
class wxStaticText;
class Label;
class Button;

namespace Slic3r::GUI {

/// The Printers side of the Printer tab: one card for every printer preset that has an address, sorted into
/// Needs attention, Printing, Ready and Offline by what each printer answers (Fleet::classify), with a filter
/// per group. While it shows, every printer is read every few seconds on a worker thread this panel owns:
/// one read request each, never a command. Where the printer lists a camera, its card plays the camera's
/// MJPEG stream, small; a camera without such a stream shows a still picture renewed with the status. Opening a card shows that printer on the Monitor side; it does
/// not change the printer selected for slicing. Each card's state is drawn (Phase 8A A2): a glow while a heater comes up
/// to temperature, a progress ring while printing, a check when the print is done, a mark when it needs a person.
class FleetPanel final : public wxScrolledWindow
{
public:
    /// Called with a card's address and name when it is opened.
    using OpenFn = std::function<void(const std::string &host, const std::string &name)>;

    FleetPanel(wxWindow *parent, OpenFn open);
    ~FleetPanel() override;

    /// Reads the printers while active (the side is visible).
    void set_active(bool active);
    /// The printer presets changed.
    void reload();
    void on_sys_color_changed();

    struct Printer
    {
        std::string name;             ///< the preset's name
        std::string host;             ///< empty when the preset has no usable LAN address
        bool        selected = false; ///< the preset selected for slicing
    };
    /// The printers to show: presets with an address, one per address, and the selected preset in any case. Main thread.
    static std::vector<Printer> printers();
    /// One read of the printer at *host*: the status query (Fleet::status_query with *heaters*), one read request, never
    /// a command. Blocks for at most a few seconds; for a worker thread. *stop* set cancels it. Also used by Tippy (A4).
    static Fleet::Reading read_status(const std::string &host, const std::shared_ptr<std::atomic<bool>> &stop,
                                      const std::vector<std::string> &heaters);

private:
    void rebuild(bool force);
    /// Reads every printer once on the worker thread; the cards are rebuilt on the main thread when it is done.
    void read_printers();

    OpenFn        m_open;
    wxBoxSizer   *m_filters{nullptr};
    wxBoxSizer   *m_rows{nullptr};
    ::Label      *m_empty{nullptr};
    wxTimer       m_timer;
    wxTimer       m_glow_timer; ///< breathes the glow of heating cards (Phase 8A A2); runs only while one shows
    /// Starts or stops the glow timer for the cards now shown.
    void update_glow();
    int           m_filter{-1}; ///< a Fleet::Band, or -1 for all
    std::string   m_shown;      ///< what the cards were built from, to skip rebuilding an unchanged list
    std::map<std::string, Fleet::Reading> m_readings; ///< by address; absent until the first read
    std::vector<::Button *>               m_filter_buttons;
    std::map<std::string, wxImage>          m_snapshots; ///< by address: the camera's last picture, scaled for the card
    std::map<std::string, wxStaticBitmap *> m_pictures;  ///< the cards' picture windows, owned by the cards
    struct Camera
    {
        std::string snapshot; ///< where the camera serves a still picture; empty when it lists none
        std::string stream;   ///< where it serves its stream; empty when it lists none
    };
    /// By address: each printer's first enabled camera. Filled and read only by the worker thread, one pass at a time.
    std::shared_ptr<std::map<std::string, Camera>> m_cameras;
    /// By address: the heaters the printer listed at its last read (Klipper's heaters.available_heaters), each asked for at
    /// the next. Filled and read only by the worker thread, one pass at a time.
    std::shared_ptr<std::map<std::string, std::vector<std::string>>> m_heater_lists;
    /// By address: the camera stream now being read for a card. Main thread only.
    std::map<std::string, std::unique_ptr<MjpegStream>> m_streams;
    MjpegRetirement                                     m_retired; ///< streams being stopped; waited for when this panel goes
    /// By address: a picture from the stream is on its way to the main thread; the next ones are dropped meanwhile.
    std::map<std::string, std::shared_ptr<std::atomic<bool>>> m_frame_pending;
    /// The cards' texts that change while a card stays: by address, the state and the detail line.
    struct Texts
    {
        wxStaticText *detail = nullptr;
        wxWindow     *badge  = nullptr; ///< the card's drawn state (a StatusBadge, in FleetPanel.cpp)
    };
    std::map<std::string, Texts> m_texts;
    std::string                  m_layout; ///< what decides which cards exist and in what order
    /// Shows *image* on the card of *host*, scaled; an invalid image takes the picture away.
    void show_picture(const std::string &host, const wxImage &image);
    void stop_streams();

    std::shared_ptr<std::atomic<bool>> m_alive;   ///< false once this panel is gone
    std::shared_ptr<std::atomic<bool>> m_reading; ///< a pass over the printers is under way
    std::shared_ptr<std::atomic<bool>> m_stop;    ///< the panel is going: the pass gives up
    std::thread                        m_reader;  ///< the one pass under way or last finished; joined before the panel goes
};

} // namespace Slic3r::GUI

#endif // slic3r_GUI_FleetPanel_hpp_
