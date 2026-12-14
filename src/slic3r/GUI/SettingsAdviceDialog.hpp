#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/SemanticPaintClient.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"

class Button;
class Label;
class wxScrolledWindow;
class wxSimplebook;
class wxStaticBitmap;
class wxTextCtrl;
class wxWindow;

namespace Slic3r { namespace GUI {

// Settings advice from the person's AI service (NIA Phase 9 item 1), opened from the print goals window: the text
// that will be sent is shown first, with where it goes; nothing is sent before Send. The answer's changes, checked by
// SettingsAdvice::parse, are handed back to the print goals window on "Use these changes", where they are previewed and
// applied like a goal's. This window changes nothing itself.
//
// Failure diagnosis (NIA Phase 9 item 2) uses the same window with a Diagnosis request: the person may add their own
// words and a photo of the print, both shown with the text before anything is sent; the photo is sent as a PNG of at
// most 1568 pixels a side, made from the chosen file. The answer's changes are handed back the same way.
class SettingsAdviceDialog : public DPIDialog
{
public:
    struct Diagnosis
    {
        /// The prompt for the person's words and whether a photo goes with it.
        std::function<std::string(const std::string &words, bool photo)> prompt;
        /// First-layer photo review (item 8): the window's title, the heading of the answer, a photo given at the start
        /// (its path; shown and sent as a chosen one is) and what to do with the answer's summary once it came.
        wxString                                       title;
        wxString                                       summary_heading;
        std::string                                    photo_file;
        std::function<void(const std::string &summary)> on_summary;
    };
    SettingsAdviceDialog(wxWindow *parent, SettingsAdvice::Plate plate);
    SettingsAdviceDialog(wxWindow *parent, SettingsAdvice::Plate plate, Diagnosis diagnosis);
    ~SettingsAdviceDialog() override;

    /// After ShowModal() returned wxID_OK: the changes taken from the answer, and its summary.
    const std::vector<SettingsAdvice::Change> &changes() const { return m_advice.changes; }
    const std::string                         &summary() const { return m_advice.summary; }
    /// True when a photo is attached (for a Diagnosis with photo_file: the preloaded photo could be read).
    bool                                       has_photo() const { return !m_photo_png.empty(); }

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { apply_theme(); }

private:
    enum Page { Review, Wait, Answer };

    SettingsAdvice::Plate              m_plate;
    std::optional<Diagnosis>           m_diagnosis;
    std::string                        m_photo_png;  ///< the PNG made from the chosen photo; empty when none
    wxTextCtrl                        *m_words{nullptr};
    ::Label                           *m_photo_text{nullptr};
    wxStaticBitmap                    *m_photo_view{nullptr};
    ::Button                          *m_photo_button{nullptr};
    ::Button                          *m_photo_remove{nullptr};
    SettingsAdvice::Advice             m_advice;
    SemanticPaintSettings              m_settings;
    std::string                        m_prompt;
    unsigned                           m_asked{0};
    std::shared_ptr<std::atomic<bool>> m_alive;
    std::shared_ptr<std::atomic<bool>> m_stop;

    wxSimplebook          *m_book{nullptr};
    std::vector<wxWindow *> m_pages;
    ::Label               *m_not_ready{nullptr};
    ::Label               *m_goes_to{nullptr};
    wxTextCtrl            *m_sent{nullptr};
    ::Label               *m_wait_text{nullptr};
    wxTextCtrl            *m_answer{nullptr};       ///< a failure, or an answer not of the form asked for
    wxScrolledWindow      *m_answer_cards{nullptr}; ///< an answer of the form asked for: summary and changes as cards
    ::Label               *m_answer_note{nullptr};
    ::Button              *m_settings_button{nullptr};
    ::Button              *m_send{nullptr};
    ::Button              *m_stop_button{nullptr};
    ::Button              *m_use{nullptr};
    ::Button              *m_close{nullptr};

    void     build();
    void     update_prompt();
    void     choose_photo();
    /// Errors are shown on *errors*, this window when null (the constructor passes its parent: this window may never be shown).
    bool     use_photo(const wxString &path, const wxString &shown_name, wxWindow *errors = nullptr);
    void     remove_photo();
    void     update_review();
    void     show_page(Page page);
    void     send();
    void     stop();
    void     apply_theme();
};

}} // namespace Slic3r::GUI
