#ifndef slic3r_GUI_SpoolsPanel_hpp_
#define slic3r_GUI_SpoolsPanel_hpp_

#include <wx/scrolwin.h>

#include <string>

class wxBoxSizer;
class wxStaticText;
class Label;

namespace Slic3r::GUI {

/// The Spools side of the Printer tab: the person's spools, how much is left on each (an estimate from the
/// jobs sent from this app, or a weighing), where each is, and its drying sessions. Every entry is made or
/// confirmed by the person. Nothing here is sent to a printer, and nothing here stops a print.
class SpoolsPanel final : public wxScrolledWindow
{
public:
    explicit SpoolsPanel(wxWindow *parent);

    /// Shown or hidden: the list is read again when it comes to show.
    void set_active(bool active);
    void reload() { rebuild(); }
    void on_sys_color_changed();

private:
    void rebuild();
    /// The width in DIP the spool cards' text wraps at: the room the panel has beside the colour and the amount.
    int  text_room() const;
    void add_by_hand();
    /// Reads the printer now shown on the Printer tab (read requests only) and, once the person agrees, adds a
    /// spool for each loaded slot that has none recorded.
    void add_from_printer();
    void weigh(int number);
    void move(int number);
    void dry(int number);
    void archive(int number);

    wxBoxSizer   *m_rows{nullptr};
    ::Label      *m_empty{nullptr};
    int           m_built_room{0}; ///< text_room() when the list was last built
    bool          m_rebuild_queued{false};
};

} // namespace Slic3r::GUI

#endif // slic3r_GUI_SpoolsPanel_hpp_
