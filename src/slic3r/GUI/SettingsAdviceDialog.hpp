#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/SemanticPaintClient.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"

class Button;
class Label;
class wxSimplebook;
class wxTextCtrl;
class wxWindow;

namespace Slic3r { namespace GUI {

// Settings advice from the person's AI service (NIA Phase 9 item 1), opened from the print goals window: the text
// that will be sent is shown first, with where it goes; nothing is sent before Send. The answer's changes, checked by
// SettingsAdvice::parse, are handed back to the print goals window on "Use these changes", where they are previewed and
// applied like a goal's. This window changes nothing itself.
class SettingsAdviceDialog : public DPIDialog
{
public:
    SettingsAdviceDialog(wxWindow *parent, SettingsAdvice::Plate plate);
    ~SettingsAdviceDialog() override;

    /// After ShowModal() returned wxID_OK: the changes taken from the answer, and its summary.
    const std::vector<SettingsAdvice::Change> &changes() const { return m_advice.changes; }
    const std::string                         &summary() const { return m_advice.summary; }

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { apply_theme(); }

private:
    enum Page { Review, Wait, Answer };

    SettingsAdvice::Plate              m_plate;
    SettingsAdvice::Advice             m_advice;
    SemanticPaintSettings              m_settings;
    std::string                        m_prompt;
    unsigned                           m_asked{0};
    std::shared_ptr<std::atomic<bool>> m_alive;
    std::shared_ptr<std::atomic<bool>> m_stop;

    wxSimplebook          *m_book{nullptr};
    std::vector<wxWindow *> m_pages;
    std::vector<::Label *> m_texts;
    ::Label               *m_not_ready{nullptr};
    ::Label               *m_goes_to{nullptr};
    wxTextCtrl            *m_sent{nullptr};
    ::Label               *m_wait_text{nullptr};
    wxTextCtrl            *m_answer{nullptr};
    ::Label               *m_answer_note{nullptr};
    ::Button              *m_settings_button{nullptr};
    ::Button              *m_send{nullptr};
    ::Button              *m_stop_button{nullptr};
    ::Button              *m_use{nullptr};
    ::Button              *m_close{nullptr};

    void     update_review();
    void     show_page(Page page);
    void     send();
    void     stop();
    void     apply_theme();
};

}} // namespace Slic3r::GUI
