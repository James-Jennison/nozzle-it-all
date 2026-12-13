#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/Utils/SemanticPaintClient.hpp"

class wxSimplebook;
class wxTextCtrl;
class wxWindow;
class Button;
class Label;

namespace Slic3r { namespace GUI {

/// Where text sent with these AI service settings goes, as one "Goes to: ..." line shown before anything is sent
/// (Ask Tippy, settings advice).
wxString ai_service_goes_to(const SemanticPaintSettings &settings);

/// The kind of AI service, for the log: never the program's path or the server's address, which may name a person,
/// a folder or a key.
std::string ai_service_kind(const SemanticPaintSettings &settings);

/// Ask Tippy (NIA Phase 8A A6): a typed question about the workshop. Four steps, as Auto-paint and Meshy do it: ask;
/// see exactly what will be sent and where to (the records as text, read just now; nothing is sent before Send); wait,
/// with a stop, while Tippy shows it is working; the answer, worded by the AI service chosen in Preferences > AI
/// services. Read-only: nothing here changes a record, a printer or a project. Without an AI service it says asking
/// needs one and offers the setting. One window for the app; opened from Tippy's box, the menu or the shortcut.
class AskTippyDialog : public DPIDialog
{
public:
    /// Shows the window (made on first use), in front.
    static void open(wxWindow *parent);
    ~AskTippyDialog() override;

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { apply_theme(); }

private:
    explicit AskTippyDialog(wxWindow *parent);
    enum Page { Ask = 0, Review = 1, Wait = 2, Answer = 3 };
    void show_page(Page page);
    void update_ask();
    void prepare();
    void send();
    void stop();
    void done_waiting();
    /// NIA's light or dark colours, as the app is: the window, its pages, its text and the text boxes.
    void apply_theme();

    std::shared_ptr<std::atomic<bool>> m_alive;
    std::shared_ptr<std::atomic<bool>> m_stop;
    unsigned                           m_asked = 0; ///< a newer step drops an older answer
    SemanticPaintSettings              m_settings;
    std::string                        m_prompt;
    std::vector<wxWindow *>            m_pages;
    std::vector<::Label *>             m_texts;

    wxSimplebook *m_book{nullptr};
    wxTextCtrl   *m_question{nullptr};
    ::Label      *m_not_ready{nullptr};
    ::Label      *m_ask_goes_to{nullptr};
    ::Label      *m_review_goes_to{nullptr};
    wxTextCtrl   *m_sent{nullptr};
    ::Label      *m_wait_text{nullptr};
    wxTextCtrl   *m_answer{nullptr};
    ::Label      *m_answer_note{nullptr};
    ::Button     *m_settings_button{nullptr};
    ::Button     *m_review_button{nullptr};
    ::Button     *m_back{nullptr};
    ::Button     *m_send{nullptr};
    ::Button     *m_stop_button{nullptr};
    ::Button     *m_again{nullptr};
    ::Button     *m_close{nullptr};
};

}} // namespace Slic3r::GUI
