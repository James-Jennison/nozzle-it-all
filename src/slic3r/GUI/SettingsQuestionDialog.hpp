#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/Utils/SemanticPaintClient.hpp"
#include "slic3r/Utils/SettingsSearch.hpp"

class Button;
class Label;
class wxScrolledWindow;
class wxSimplebook;
class wxTextCtrl;

namespace Slic3r { namespace GUI {

// Settings search in plain words (NIA Phase 9 item 3), the app's side: the settings the Speed Dial can open, and the
// answers to a question with each setting's current value. Nothing here changes a setting.
namespace SettingsQuestion {

/// The settings that can be answered with: those the Speed Dial lists (each has a setting action), once each, with
/// their English names and tooltips. *ids* gets each one's Speed Dial action id, in the same order.
std::vector<SettingsSearch::Setting> catalog(std::vector<std::string> *ids = nullptr);

/// A found setting as the Speed Dial shows it: its action id, name, current value and reason, all as shown.
struct Row
{
    std::string id, title, value, reason;
};
/// The rows for *hits*, those still in *list* (with *ids* from catalog()).
std::vector<Row> rows(const std::vector<SettingsSearch::Hit> &hits, const std::vector<SettingsSearch::Setting> &list,
                      const std::vector<std::string> &ids);

/// The Speed Dial's answer to *question*: {"answers": [{id, title, value, reason}], "ask_ai": bool}. ask_ai when the
/// question has two words or more and nothing from the problem list matched it.
nlohmann::json local_answers(const std::string &question);

} // namespace SettingsQuestion

// Asks the AI service the user chose which settings answer a question, after showing exactly what is sent (the
// question and the list of setting names) and where. The answer is shown as the settings it names, only those on the
// list, each with "Open"; nothing is changed.
class SettingsQuestionDialog : public DPIDialog
{
public:
    SettingsQuestionDialog(wxWindow *parent, const std::string &question);
    ~SettingsQuestionDialog() override;

    /// After ShowModal() returned wxID_OK: the Speed Dial action id of the setting to open.
    const std::string &chosen() const { return m_chosen; }

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;
    void on_sys_color_changed() override { NIALook::retheme(this); }

private:
    enum Page { Review, Wait, Answer };

    std::string                          m_question;
    std::vector<SettingsSearch::Setting> m_list;
    std::vector<std::string>             m_ids;
    std::string                          m_prompt;
    std::string                          m_chosen;
    SemanticPaintSettings                m_settings;
    wxScrolledWindow                    *m_body{nullptr};
    wxSimplebook                        *m_book{nullptr};
    std::vector<wxWindow *>              m_pages;
    ::Label                             *m_goes_to{nullptr};
    ::Label                             *m_not_ready{nullptr};
    ::Label                             *m_answer_note{nullptr};
    wxScrolledWindow                    *m_answer_cards{nullptr};
    ::Button                            *m_settings_button{nullptr}, *m_send{nullptr}, *m_stop_button{nullptr}, *m_close{nullptr};
    std::shared_ptr<std::atomic<bool>>   m_alive;
    std::shared_ptr<std::atomic<bool>>   m_stop;
    unsigned                             m_asked{0};

    void update_review();
    void show_page(Page page);
    void send();
    void show_answer(const SemanticPaintReply &reply);
};

}} // namespace Slic3r::GUI
