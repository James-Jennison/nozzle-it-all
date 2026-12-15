#ifndef slic3r_U1SendDialog_hpp_
#define slic3r_U1SendDialog_hpp_

#include "GUI_Utils.hpp"
#include "libslic3r/U1PrintTask.hpp"

#include <boost/filesystem/path.hpp>
#include <wx/bitmap.h>
#include <wx/scrolwin.h>
#include <wx/string.h>

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

class CheckBox;
class Button;
class Label;
class TextInput;

class wxWrapSizer;

namespace Slic3r {
namespace GUI {

class U1FilamentCard;

/// Native replacement for the Flutter pre-print dialog on the Snapmaker U1:
/// what is being printed and the printer side by side, then the filament ->
/// toolhead mapping and the printer's print options, each in its own outlined
/// section. The sections scroll when the screen is too small for them, so the
/// buttons are always reachable.
class U1SendDialog : public DPIDialog
{
public:
    /// Why the file cannot be sent (second argument false) or started (true)
    /// with a filament -> toolhead map; empty when nothing stands in the way.
    using Readiness = std::function<wxString(const std::vector<int> &, bool)>;
    struct ReadinessRead
    {
        Readiness check;
        bool      answered = false; ///< the printer returned its state for this read
        /// The pauses and custom G-code set on layers of the file, one line each: what it runs and whether the
        /// printer lists it. second: 0 the printer lists it, 1 not known, 2 it will not happen as set.
        std::vector<std::pair<wxString, int>> events;
    };

    /// *plate_filaments* is indexed by slicer filament; entries the plate does
    /// not use have present == false and get no card. *filament_grams* is
    /// indexed the same way; a missing or zero weight is simply not shown.
    /// *read_readiness* reads the printer and returns its Readiness. The dialog
    /// *slot_printer*, when not empty, names a single-nozzle printer whose filament comes from the slots of a
    /// filament changer (a Centauri Carbon on COSMOS with a CANVAS): *printer*'s toolheads are then its slots
    /// by tool number, the wording says "slot", and the Snapmaker firmware's print options are not offered.
    /// The dialog
    /// *offer_queue* adds "Add to queue": the file is kept on this computer for this printer and nothing is
    /// sent; the printer's state does not stand in its way, because the file is checked when it is released.
    /// *other_printers* names more printers of the same model: each one ticked gets a job of its own (see also()).
    /// The dialog
    /// calls *read_readiness* once it is on screen, when the user asks, and again when Start
    /// Print or Upload is pressed; it shows the reason, disables the button it applies
    /// to, and does not close on a refusal. It only informs: the send itself
    /// reads the printer again and decides.
    U1SendDialog(wxWindow                               *parent,
                 const boost::filesystem::path          &default_name,
                 const std::vector<U1PrintTask::Filament> &plate_filaments,
                 const U1PrintTask::PrinterState          &printer,
                 const wxString                           &project_name,
                 int                                       plate_number,
                 const wxString                           &estimated_time,
                 const wxBitmap                           &thumbnail,
                 const std::vector<double>                &filament_grams,
                 const wxString                           &printer_address,
                 std::function<ReadinessRead()>            read_readiness = {},
                 const wxString                           &slot_printer = {},
                 bool                                      offer_queue = false,
                 const std::vector<wxString>              &other_printers = {});

    /// The base of the name the file gets on the printer: the export's name, or
    /// what the user typed over it, with characters a printer cannot take
    /// replaced, ending in .gcode. The send adds the job's identifier to it.
    boost::filesystem::path filename() const;
    bool                    start_print() const { return m_start_print; }
    /// A note from the person's spool list for a filament -> toolhead map (a spool recorded as holding less than
    /// the print takes from it). It is shown with the mapping's other notes and never disables a button. Set
    /// before the dialog is shown. *short_spool* says the text warns of a spool short for the print (NIA's notice):
    /// the dialog then offers "Don't tell me this again", which calls *mute* and asks for the note again.
    struct SpoolNote { wxString text; bool short_spool = false; };
    void set_spool_note(std::function<SpoolNote(const std::vector<int> &)> note, std::function<void()> mute = {})
    {
        m_spool_note = std::move(note);
        m_spool_mute = std::move(mute);
    }
    /// What the plate's mixed filaments ask of the toolheads under a filament -> toolhead map. *said* is which
    /// toolheads each mixed color is printed from, shown as plain text under the filaments; *wrong* is a
    /// combination the printer cannot mix, shown with the mapping's other notes. Neither disables a button.
    /// Set before the dialog is shown.
    /// What the dialog says about the plate's mixed filaments: *said* in a line or two (a summary, and any mix that needs
    /// attention), *wrong* with the mapping problems, *each* one line per mix, behind "Show each mixed filament".
    /// *each*: one short line per mixed filament ("5: 1 50% + 2 50%"), shown in columns under *said*.
    struct MixNote { wxString said, wrong, each; };
    void set_mix_note(std::function<MixNote(const std::vector<int> &)> note) { m_mix_note = std::move(note); }
    /// The Care side's reminder for this printer (care overdue or due soon), shown under the printer's status. It
    /// only informs: it never disables a button. Empty hides it.
    void set_care_note(const wxString &note);
    /// "Add to queue" was pressed: nothing is to be sent.
    bool                    queue_only() const { return m_queue_only; }
    /// The other printers ticked, as indices into the list the dialog was given.
    std::vector<size_t>     also() const;
    U1PrintTask::Options    options() const;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override;

private:
    void on_confirm(bool start_print);
    /// Shows what the current mapping means: mappings onto an empty toolhead or a different material under
    /// the cards, the printer's readiness in its section, and Start Print / Upload enabled to match.
    void update_state();
    /// Reads the printer again (blocks briefly, on the GUI thread) and notes the time.
    void refresh_readiness();
    /// Sizes the dialog to its content, limited to the screen it is on.
    void fit_to_screen();
    /// The file name is changed where it is shown: a click turns it into a text field.
    void begin_name_edit();
    void end_name_edit(bool keep);
    std::vector<int> mapping() const;

    struct Row
    {
        size_t           filament;
        U1FilamentCard *card;
    };

    std::vector<U1PrintTask::Filament> m_plate_filaments;
    std::vector<U1PrintTask::Filament> m_toolheads;
    std::vector<Row>                   m_rows;
    std::function<ReadinessRead()>     m_read_readiness;
    bool                               m_checking          = false; ///< the first read has not happened yet
    wxString                           m_name;                      ///< file name as shown and sent, already made safe
    ::Label                           *m_name_label        = nullptr;
    ::TextInput                       *m_name_edit         = nullptr;
    bool                               m_ending_name_edit  = false;
    Readiness                          m_readiness;
    wxString                           m_checked_at;
    ::Label                           *m_mapping_note      = nullptr;
    ::Label                           *m_mix_said          = nullptr;
    wxWrapSizer                       *m_mix_each          = nullptr; ///< each mixed filament and its shares, in columns, always shown
    wxWindow                          *m_mix_each_parent   = nullptr;
    wxString                           m_mix_each_text;              ///< what m_mix_each shows, one mixed filament a line
    ::Label                           *m_status            = nullptr;
    ::Label                           *m_care_note         = nullptr;
    std::vector<std::pair<wxString, int>> m_events;                 ///< as last read
    std::vector<std::pair<wxString, int>> m_events_shown;           ///< as the section shows them
    wxWindow                          *m_events_section    = nullptr;
    wxSizer                           *m_events_sizer      = nullptr;
    ::Button                          *m_upload            = nullptr;
    ::Button                          *m_print             = nullptr;
    wxScrolledWindow                  *m_scroll            = nullptr;
    bool                               m_laid_out          = false;
    ::CheckBox                        *m_bed_level         = nullptr;
    ::CheckBox                        *m_flow_calibrate    = nullptr;
    ::CheckBox                        *m_time_lapse        = nullptr;
    ::CheckBox                        *m_shaper_calibrate  = nullptr;
    bool                               m_start_print       = true;
    bool                               m_queue_only        = false;
    std::function<SpoolNote(const std::vector<int> &)> m_spool_note;
    std::function<void()>                              m_spool_mute;
    ::Label                                           *m_spool_mute_link = nullptr; ///< "Don't tell me this again"
    bool                                               m_spool_short     = false;   ///< the note shown warns of a short spool
    std::function<MixNote(const std::vector<int> &)> m_mix_note;
    wxString                                          m_mix_logged;
    std::vector<::CheckBox *>          m_also;
    bool                               m_slots             = false; ///< sources are a filament changer's slots (see the constructor)
    wxString                           m_message_title;
};

} // namespace GUI
} // namespace Slic3r

#endif // slic3r_U1SendDialog_hpp_
