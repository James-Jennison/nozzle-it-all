#include "AskTippyDialog.hpp"

#include <chrono>
#include <map>
#include <thread>
#include <utility>
#include <vector>

#include <boost/log/trivial.hpp>
#include <wx/panel.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/SpoolInventory.hpp"
#include "slic3r/GUI/CarePanel.hpp"
#include "slic3r/GUI/FleetPanel.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/NIANoticesGUI.hpp"
#include "slic3r/GUI/Preferences.hpp"
#include "slic3r/GUI/TippyOverlay.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/AskTippy.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

namespace Slic3r { namespace GUI {

namespace {
AskTippyDialog *s_dialog = nullptr; // the one window; cleared when it is destroyed

::Button *make_button(wxWindow *parent, const wxString &text, ButtonStyle style)
{
    auto *b = new ::Button(parent, text);
    b->SetStyle(style, ButtonType::Choice);
    return b;
}
} // namespace

void AskTippyDialog::open(wxWindow *parent)
{
    if (s_dialog == nullptr)
        s_dialog = new AskTippyDialog(parent);
    s_dialog->m_settings = semantic_paint_load_settings(*wxGetApp().app_config); // the settings may have changed
    s_dialog->update_ask();
    s_dialog->Show();
    s_dialog->Raise();
    if (s_dialog->m_book->GetSelection() == Ask)
        s_dialog->m_question->SetFocus();
}

AskTippyDialog::AskTippyDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Ask Tippy"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    SetFont(Label::Body_14);
    const int width = FromDIP(560);
    auto      text  = [this, width](wxWindow *parent, const wxString &s) {
        auto *l = new ::Label(parent, s, 0, wxSize(width, -1));
        l->Wrap(width);
        m_texts.push_back(l);
        return l;
    };

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_book      = new wxSimplebook(this);

    // --- Ask -----------------------------------------------------------------------------------------------------------
    auto *ask = new wxPanel(m_book);
    m_pages.push_back(ask);
    auto *a = new wxBoxSizer(wxVERTICAL);
    a->Add(text(ask, _L("Ask about your workshop: your printers, the prints sent from NIA, your spools and their care. Tippy answers from "
                        "NIA's own records, worded by the AI service you chose. It can only answer; it does nothing for you.")),
           0, wxBOTTOM, FromDIP(10));
    m_question = new wxTextCtrl(ask, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(width, FromDIP(90)), wxTE_MULTILINE);
    m_question->SetHint(_L("For example: what failed last week? How much of the red PLA is left?"));
    m_question->SetMaxLength(long(AskTippy::kMaxQuestion));
    a->Add(m_question, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    m_not_ready = text(ask, wxEmptyString);
    a->Add(m_not_ready, 0, wxBOTTOM, FromDIP(6));
    m_ask_goes_to = text(ask, wxEmptyString);
    a->Add(m_ask_goes_to, 0, wxBOTTOM, FromDIP(6));
    m_settings_button = make_button(ask, _L("AI settings"), ButtonStyle::Regular);
    a->Add(m_settings_button, 0, wxBOTTOM, FromDIP(4));
    ask->SetSizer(a);

    // --- Review --------------------------------------------------------------------------------------------------------
    auto *review = new wxPanel(m_book);
    m_pages.push_back(review);
    auto *r = new wxBoxSizer(wxVERTICAL);
    r->Add(text(review, _L("This text is what will be sent, and nothing else: how to answer, your records as NIA has them now, and your "
                           "question. Nothing is sent until you press Send.")),
           0, wxBOTTOM, FromDIP(8));
    m_review_goes_to = text(review, wxEmptyString);
    r->Add(m_review_goes_to, 0, wxBOTTOM, FromDIP(8));
    m_sent = new wxTextCtrl(review, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(width, FromDIP(260)), wxTE_MULTILINE | wxTE_READONLY);
    r->Add(m_sent, 1, wxEXPAND);
    review->SetSizer(r);

    // --- Wait ----------------------------------------------------------------------------------------------------------
    auto *wait = new wxPanel(m_book);
    m_pages.push_back(wait);
    auto *w = new wxBoxSizer(wxVERTICAL);
    m_wait_text = text(wait, wxEmptyString);
    w->Add(m_wait_text, 0, wxBOTTOM, FromDIP(8));
    wait->SetSizer(w);

    // --- Answer --------------------------------------------------------------------------------------------------------
    auto *answer = new wxPanel(m_book);
    m_pages.push_back(answer);
    auto *n = new wxBoxSizer(wxVERTICAL);
    m_answer = new wxTextCtrl(answer, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(width, FromDIP(200)), wxTE_MULTILINE | wxTE_READONLY);
    n->Add(m_answer, 1, wxEXPAND | wxBOTTOM, FromDIP(8));
    m_answer_note = text(answer, wxEmptyString);
    n->Add(m_answer_note, 0);
    answer->SetSizer(n);

    m_book->AddPage(ask, wxEmptyString);
    m_book->AddPage(review, wxEmptyString);
    m_book->AddPage(wait, wxEmptyString);
    m_book->AddPage(answer, wxEmptyString);
    sizer->Add(m_book, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

    // The buttons of every page in one row; show_page() shows those of the page.
    auto *buttons = new wxBoxSizer(wxHORIZONTAL);
    m_back          = make_button(this, _L("Back"), ButtonStyle::Regular);
    m_stop_button   = make_button(this, _L("Stop"), ButtonStyle::Regular);
    m_again         = make_button(this, _L("Ask another"), ButtonStyle::Regular);
    m_close         = make_button(this, _L("Close"), ButtonStyle::Regular);
    m_review_button = make_button(this, _L("Show what will be sent"), ButtonStyle::Confirm);
    m_send          = make_button(this, _L("Send"), ButtonStyle::Confirm);
    for (::Button *b : {m_back, m_stop_button, m_again})
        buttons->Add(b, 0, wxRIGHT, FromDIP(8));
    buttons->AddStretchSpacer();
    for (::Button *b : {m_close, m_review_button, m_send})
        buttons->Add(b, 0, wxLEFT, FromDIP(8));
    sizer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(16));

    m_question->Bind(wxEVT_TEXT, [this](wxCommandEvent &e) {
        update_ask();
        e.Skip();
    });
    m_settings_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        // Not on the stack of the click: Preferences is modal.
        CallAfter([this] {
            wxGetApp().open_preferences(PreferencesTab::AI, "ai_services_provider");
            m_settings = semantic_paint_load_settings(*wxGetApp().app_config);
            update_ask();
        });
    });
    m_review_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { prepare(); });
    m_back->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { show_page(Ask); });
    m_send->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { send(); });
    m_stop_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { stop(); });
    m_again->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        m_question->Clear();
        show_page(Ask);
    });
    m_close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Close(); });
    // Closing stops whatever is under way and only hides the window: the question and answer stay for next time.
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent &e) {
        if (m_book->GetSelection() == Wait)
            stop();
        if (e.CanVeto()) {
            e.Veto();
            Hide();
            return;
        }
        e.Skip();
    });

    m_settings = semantic_paint_load_settings(*wxGetApp().app_config);
    SetSizerAndFit(sizer);
    show_page(Ask);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    apply_theme();
}

void AskTippyDialog::apply_theme()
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
    // Read-only boxes keep the text's own colour: their words are the point (GTK would draw them pale).
    for (wxTextCtrl *box : {m_question, m_sent, m_answer}) {
        box->SetBackgroundColour(NIATheme::surface_raised(dark));
        box->SetForegroundColour(NIATheme::text(dark));
    }
    Refresh();
}

AskTippyDialog::~AskTippyDialog()
{
    m_alive->store(false);
    m_stop->store(true);
    TippyOverlay::set_thinking(false);
    if (s_dialog == this)
        s_dialog = nullptr;
}

void AskTippyDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_settings_button, m_review_button, m_back, m_send, m_stop_button, m_again, m_close})
        b->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

std::string ai_service_kind(const SemanticPaintSettings &s)
{
    return s.provider == "command" ? "a program on this computer" : s.provider == "openai" ? "a server" : "nothing";
}

wxString ai_service_goes_to(const SemanticPaintSettings &s)
{
    const wxString               recipient = from_u8(semantic_paint_recipient(s));
    if (s.provider == "command" && !recipient.empty())
        return s.model.empty() ?
                   format_wxstr(_L("Goes to: the program \"%1%\" on this computer. Where that program sends it, and which model answers, is "
                                   "decided by the program and how you have set it up."),
                                recipient) :
                   format_wxstr(_L("Goes to: the program \"%1%\" on this computer, asked for the model \"%2%\". Where that program sends it is "
                                   "decided by the program and how you have set it up."),
                                recipient, from_u8(s.model));
    if (s.provider == "openai" && !recipient.empty())
        return s.model.empty() ? format_wxstr(_L("Goes to: the server at %1%."), recipient) :
                                 format_wxstr(_L("Goes to: the server at %1%, model \"%2%\"."), recipient, from_u8(s.model));
    return _L("Goes to: nowhere yet.");
}

void AskTippyDialog::update_ask()
{
    const bool ready = semantic_paint_not_ready(m_settings).empty();
    m_not_ready->SetLabel(ready ? wxString() :
                                  _L("Asking needs an AI service, and none is set up yet. Choose one under AI settings. Tippy's moods and "
                                     "notices work without one."));
    m_not_ready->Wrap(FromDIP(560));
    m_not_ready->Show(!ready);
    m_ask_goes_to->SetLabel(ai_service_goes_to(m_settings));
    m_ask_goes_to->Wrap(FromDIP(560));
    const bool asked = !m_question->GetValue().Trim().Trim(false).IsEmpty();
    m_review_button->Enable(ready && asked);
    Layout();
}

void AskTippyDialog::show_page(Page page)
{
    m_book->SetSelection(page);
    m_back->Show(page == Review);
    m_send->Show(page == Review);
    m_review_button->Show(page == Ask);
    m_stop_button->Show(page == Wait);
    m_again->Show(page == Answer);
    m_close->Show(page != Wait);
    if (page == Ask)
        update_ask();
    Layout();
    GetSizer()->SetSizeHints(this);
}

void AskTippyDialog::prepare()
{
    if (!semantic_paint_not_ready(m_settings).empty())
        return;
    const unsigned asked = ++m_asked;
    m_stop->store(true);
    m_stop = std::make_shared<std::atomic<bool>>(false);
    m_prompt.clear(); // built afresh for this question
    m_wait_text->SetLabel(_L("Reading your printers and records…"));
    show_page(Wait);
    // On the main thread: the printers' names and addresses, and each printer's care line, as the send dialog says it.
    AskTippy::Records records;
    std::map<std::string, std::string> names;
    std::vector<FleetPanel::Printer>   printers;
    for (const FleetPanel::Printer &p : FleetPanel::printers())
        if (!p.host.empty()) {
            printers.push_back(p);
            names[U1Jobs::printer_key(p.host)] = p.name;
            const wxString care = care_reminder(p.host);
            if (!care.IsEmpty())
                records.care.push_back(p.name + ": " + into_u8(care));
        }
    const std::string question = into_u8(m_question->GetValue());
    // The rest off the main thread: each printer is read once (the Printers side's own read-only status query), and the
    // job journal and the spool list are read from disk.
    std::thread([this, asked, records = std::move(records), names, printers, question, alive = m_alive, stop = m_stop]() mutable {
        for (const FleetPanel::Printer &p : printers) {
            if (stop->load())
                return;
            AskTippy::Printer one;
            one.name = p.name;
            one.host = p.host;
            try {
                one.reading = FleetPanel::read_status(p.host, stop, {});
                one.read    = true;
            } catch (const std::exception &e) {
                BOOST_LOG_TRIVIAL(warning) << "Ask Tippy: reading " << p.host << " failed: " << e.what();
            }
            records.printers.push_back(std::move(one));
        }
        records.jobs   = U1Jobs::load_all();
        bool damaged   = false;
        records.spools = Spools::Inventory::load(Spools::inventory_path(), &damaged).spools();
        records.now_ms = U1Jobs::now_ms();
        const std::string text = AskTippy::records_text(records, [&names](const std::string &host) {
            const auto it = names.find(U1Jobs::printer_key(host));
            return it == names.end() ? std::string() : it->second;
        });
        std::string prompt = AskTippy::prompt(question, text);
        if (stop->load() || !alive->load())
            return;
        wxGetApp().CallAfter([this, asked, alive, prompt = std::move(prompt)]() {
            if (!alive->load() || wxGetApp().is_closing() || asked != m_asked)
                return;
            m_prompt = prompt;
            m_sent->SetValue(from_u8(m_prompt));
            m_review_goes_to->SetLabel(ai_service_goes_to(m_settings));
            m_review_goes_to->Wrap(FromDIP(560));
            show_page(Review);
        });
    }).detach();
}

void AskTippyDialog::send()
{
    if (m_prompt.empty() || !semantic_paint_not_ready(m_settings).empty())
        return;
    const unsigned asked = ++m_asked;
    m_stop->store(true);
    m_stop = std::make_shared<std::atomic<bool>>(false);
    m_wait_text->SetLabel(_L("Tippy is working on your question. Answers can take a minute."));
    show_page(Wait);
    TippyOverlay::set_thinking(true);
    BOOST_LOG_TRIVIAL(info) << "Ask Tippy: sent " << m_prompt.size() << " characters to " << ai_service_kind(m_settings);
    const std::string sent_to = semantic_paint_recipient(m_settings); // named in the answer, whatever changes meanwhile
    std::thread([this, asked, sent_to, settings = m_settings, prompt = m_prompt, alive = m_alive, stop = m_stop]() {
        SemanticPaintReply reply = semantic_paint_query(settings, prompt, {}, stop.get());
        if (!alive->load())
            return;
        wxGetApp().CallAfter([this, asked, alive, stop, sent_to, reply = std::move(reply)]() {
            if (!alive->load() || wxGetApp().is_closing() || asked != m_asked || stop->load())
                return;
            TippyOverlay::set_thinking(false);
            BOOST_LOG_TRIVIAL(info) << "Ask Tippy: " << (reply.ok ? "answered, " + std::to_string(reply.text.size()) + " characters" : "failed: " + reply.error);
            if (reply.ok && !reply.text.empty()) {
                m_answer->SetValue(from_u8(AskTippy::plain(reply.text)));
                m_answer_note->SetLabel(format_wxstr(_L("Worded by %1% from the records shown before sending. It can be wrong: check what matters "
                                                        "on the Printer tab or the spool list."),
                                                     from_u8(sent_to)));
            } else {
                m_answer->SetValue(reply.ok ? _L("The AI service answered with nothing.") :
                                              format_wxstr(_L("No answer: %1%"), from_u8(reply.error)));
                m_answer_note->SetLabel(_L("Nothing was changed. You can ask again, or check the AI settings."));
            }
            m_answer_note->Wrap(FromDIP(560));
            show_page(Answer);
        });
    }).detach();
}

void AskTippyDialog::stop()
{
    ++m_asked; // an answer still on its way is dropped
    m_stop->store(true);
    TippyOverlay::set_thinking(false);
    show_page(m_prompt.empty() ? Ask : Review);
}

}} // namespace Slic3r::GUI
