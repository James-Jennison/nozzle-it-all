#include "SettingsAdviceDialog.hpp"

#include <thread>
#include <utility>

#include <boost/log/trivial.hpp>
#include <wx/panel.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include "libslic3r/AppConfig.hpp"
#include "slic3r/GUI/AskTippyDialog.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/PrintGoalDialog.hpp"
#include "slic3r/GUI/Preferences.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/format.hpp"

namespace Slic3r { namespace GUI {

namespace {
::Button *make_button(wxWindow *parent, const wxString &text, ButtonStyle style)
{
    auto *b = new ::Button(parent, text);
    b->SetStyle(style, ButtonType::Choice);
    return b;
}
} // namespace

SettingsAdviceDialog::SettingsAdviceDialog(wxWindow *parent, SettingsAdvice::Plate plate)
    : DPIDialog(parent, wxID_ANY, _L("Settings advice"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_plate(std::move(plate))
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    SetFont(Label::Body_14);
    const int width = FromDIP(600);
    auto      text  = [this, width](wxWindow *parent, const wxString &s) {
        auto *l = new ::Label(parent, s, 0, wxSize(width, -1));
        l->Wrap(width);
        m_texts.push_back(l);
        return l;
    };
    m_prompt = SettingsAdvice::prompt(m_plate);

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_book      = new wxSimplebook(this);

    // --- Review --------------------------------------------------------------------------------------------------------
    auto *review = new wxPanel(m_book);
    m_pages.push_back(review);
    auto *r = new wxBoxSizer(wxVERTICAL);
    r->Add(text(review, _L("This text is what will be sent, and nothing else: how to answer; the names of the printer, process and "
                           "filament presets; each object's name and size, with its own values of the settings listed; the plate's "
                           "likely problems; and some of its settings. "
                           "No model file is sent. Nothing is sent until you press Send, and nothing changes until you "
                           "apply a change yourself.")),
           0, wxBOTTOM, FromDIP(8));
    m_not_ready = text(review, wxEmptyString);
    r->Add(m_not_ready, 0, wxBOTTOM, FromDIP(6));
    m_goes_to = text(review, wxEmptyString);
    r->Add(m_goes_to, 0, wxBOTTOM, FromDIP(8));
    m_sent = new wxTextCtrl(review, wxID_ANY, from_u8(m_prompt), wxDefaultPosition, wxSize(width, FromDIP(240)), wxTE_MULTILINE | wxTE_READONLY);
    r->Add(m_sent, 1, wxEXPAND);
    review->SetSizer(r);

    // --- Wait ----------------------------------------------------------------------------------------------------------
    auto *wait = new wxPanel(m_book);
    m_pages.push_back(wait);
    auto *w = new wxBoxSizer(wxVERTICAL);
    m_wait_text = text(wait, _L("Waiting for your AI service. Answers can take a minute."));
    w->Add(m_wait_text, 0, wxBOTTOM, FromDIP(8));
    wait->SetSizer(w);

    // --- Answer --------------------------------------------------------------------------------------------------------
    auto *answer = new wxPanel(m_book);
    m_pages.push_back(answer);
    auto *n = new wxBoxSizer(wxVERTICAL);
    m_answer = new wxTextCtrl(answer, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(width, FromDIP(220)), wxTE_MULTILINE | wxTE_READONLY);
    n->Add(m_answer, 1, wxEXPAND | wxBOTTOM, FromDIP(8));
    m_answer_note = text(answer, wxEmptyString);
    n->Add(m_answer_note, 0);
    answer->SetSizer(n);

    m_book->AddPage(review, wxEmptyString);
    m_book->AddPage(wait, wxEmptyString);
    m_book->AddPage(answer, wxEmptyString);
    sizer->Add(m_book, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

    auto *buttons     = new wxBoxSizer(wxHORIZONTAL);
    m_settings_button = make_button(this, _L("AI settings"), ButtonStyle::Regular);
    m_stop_button     = make_button(this, _L("Stop"), ButtonStyle::Regular);
    m_close           = make_button(this, _L("Close"), ButtonStyle::Regular);
    m_send            = make_button(this, _L("Send"), ButtonStyle::Confirm);
    m_use             = make_button(this, _L("Use these changes"), ButtonStyle::Confirm);
    for (::Button *b : {m_settings_button, m_stop_button})
        buttons->Add(b, 0, wxRIGHT, FromDIP(8));
    buttons->AddStretchSpacer();
    for (::Button *b : {m_close, m_send, m_use})
        buttons->Add(b, 0, wxLEFT, FromDIP(8));
    sizer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(16));

    m_settings_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        // Not on the stack of the click: Preferences is modal.
        CallAfter([this] {
            wxGetApp().open_preferences(PreferencesTab::AI, "ai_services_provider");
            update_review();
        });
    });
    m_send->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { send(); });
    m_stop_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { stop(); });
    m_use->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    m_close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    // ESC and the close box end the window too: whatever is under way is stopped and its answer dropped.
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent &e) {
        stop();
        e.Skip();
    });

    SetSizerAndFit(sizer);
    update_review();
    show_page(Review);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    apply_theme();
}

SettingsAdviceDialog::~SettingsAdviceDialog()
{
    m_alive->store(false);
    m_stop->store(true);
}

void SettingsAdviceDialog::apply_theme()
{
    const bool dark = wxGetApp().dark_mode();
    SetBackgroundColour(NIATheme::surface(dark));
    for (wxWindow *page : m_pages)
        page->SetBackgroundColour(NIATheme::surface(dark));
    for (::Label *l : m_texts) {
        l->SetBackgroundColour(NIATheme::surface(dark));
        l->SetForegroundColour(NIATheme::text(dark));
    }
    m_not_ready->SetForegroundColour(NIATheme::danger(dark));
    for (wxTextCtrl *box : {m_sent, m_answer}) {
        box->SetBackgroundColour(NIATheme::surface_raised(dark));
        box->SetForegroundColour(NIATheme::text(dark));
    }
    Refresh();
}

void SettingsAdviceDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_settings_button, m_send, m_stop_button, m_use, m_close})
        b->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

void SettingsAdviceDialog::update_review()
{
    m_settings       = semantic_paint_load_settings(*wxGetApp().app_config); // they may have just changed
    const bool ready = semantic_paint_not_ready(m_settings).empty();
    m_not_ready->SetLabel(ready ? wxString() : _L("Advice needs an AI service, and none is set up yet. Choose one under AI settings. The "
                                                  "likely problems and the print goals work without one."));
    m_not_ready->Wrap(FromDIP(600));
    m_not_ready->Show(!ready);
    m_goes_to->SetLabel(ai_service_goes_to(m_settings));
    m_goes_to->Wrap(FromDIP(600));
    m_send->Enable(ready);
    Layout();
}

void SettingsAdviceDialog::show_page(Page page)
{
    m_book->SetSelection(page);
    m_settings_button->Show(page == Review);
    m_send->Show(page == Review);
    m_stop_button->Show(page == Wait);
    m_use->Show(page == Answer && !m_advice.changes.empty());
    m_close->Show(page != Wait);
    Layout();
    GetSizer()->SetSizeHints(this);
}

void SettingsAdviceDialog::send()
{
    if (!semantic_paint_not_ready(m_settings).empty())
        return;
    const unsigned asked = ++m_asked;
    m_stop->store(true);
    m_stop = std::make_shared<std::atomic<bool>>(false);
    show_page(Wait);
    const std::string sent_to = semantic_paint_recipient(m_settings);
    BOOST_LOG_TRIVIAL(info) << "Settings advice: sent " << m_prompt.size() << " characters to " << ai_service_kind(m_settings);
    std::thread([this, asked, sent_to, settings = m_settings, prompt = m_prompt, alive = m_alive, stop = m_stop]() {
        SemanticPaintReply reply = semantic_paint_query(settings, prompt, {}, stop.get());
        if (!alive->load())
            return;
        wxGetApp().CallAfter([this, asked, alive, stop, sent_to, reply = std::move(reply)]() {
            if (!alive->load() || wxGetApp().is_closing() || asked != m_asked || stop->load())
                return;
            m_advice = reply.ok ? SettingsAdvice::parse(reply.text, m_plate) : SettingsAdvice::Advice();
            BOOST_LOG_TRIVIAL(info) << "Settings advice: " << (!reply.ok ? "failed: " + reply.error :
                                                               m_advice.ok ? std::to_string(m_advice.changes.size()) + " changes, " +
                                                                                 std::to_string(m_advice.dropped) + " dropped" :
                                                                             "an answer of another form, " + std::to_string(reply.text.size()) + " characters");
            wxString shown, note;
            if (!reply.ok) {
                shown = format_wxstr(_L("No answer: %1%"), from_u8(reply.error));
                note  = _L("Nothing was changed. You can send it again, or check the AI settings.");
            } else if (!m_advice.ok) {
                shown = _L("The answer was not of the form asked for, so no change can be taken from it. This is what came back:") + "\n\n" +
                        from_u8(SettingsAdvice::clipped(reply.text, 4000));
                note  = _L("Nothing was changed.");
            } else {
                shown = from_u8(m_advice.summary);
                for (const SettingsAdvice::Change &c : m_advice.changes)
                    // TRN A proposed setting change: %1% the setting's name, %2% its value now, %3% the proposed value, %4% the reason given.
                    shown += "\n\n" + format_wxstr(_L("%1%: %2% → %3%\n%4%"), _(c.label), shown_value(c.key, c.now), shown_value(c.key, c.proposed), from_u8(c.reason));
                if (m_advice.changes.empty())
                    shown += "\n\n" + _L("No change proposed.");
                if (m_advice.dropped > 0)
                    shown += "\n\n" + format_wxstr(_L_PLURAL("%1% proposed change was left out: it was not one of the listed settings, not a value "
                                                             "the setting can take, the same value, without a reason, a repeat, or more than five.",
                                                             "%1% proposed changes were left out: each was not one of the listed settings, not a "
                                                             "value the setting can take, the same value, without a reason, a repeat, or more than five.",
                                                             m_advice.dropped),
                                                   m_advice.dropped);
                note = m_advice.changes.empty() ?
                           format_wxstr(_L("Worded by %1% from the text shown before sending. It can be wrong. Nothing was changed."), from_u8(sent_to)) :
                           format_wxstr(_L("Worded by %1% from the text shown before sending. It can be wrong. \"Use these changes\" takes them to "
                                           "the print goals window, where you can preview the estimates and apply them; nothing changes before that."),
                                        from_u8(sent_to));
            }
            m_answer->SetValue(shown);
            m_answer_note->SetLabel(note);
            m_answer_note->Wrap(FromDIP(600));
            show_page(Answer);
        });
    }).detach();
}

void SettingsAdviceDialog::stop()
{
    ++m_asked; // an answer still on its way is dropped
    m_stop->store(true);
    if (m_book->GetSelection() == Wait)
        show_page(Review);
}

}} // namespace Slic3r::GUI
