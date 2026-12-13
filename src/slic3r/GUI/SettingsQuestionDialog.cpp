#include "SettingsQuestionDialog.hpp"

#include <algorithm>
#include <thread>
#include <unordered_set>
#include <utility>

#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>
#include <wx/scrolwin.h>
#include <wx/panel.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/ActionRegistry.hpp"
#include "slic3r/GUI/AskTippyDialog.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Preferences.hpp"
#include "slic3r/GUI/SettingsIndex.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/SettingsAdvice.hpp"
#include "slic3r/Utils/SettingsWithoutPage.hpp"

namespace Slic3r { namespace GUI {

namespace SettingsQuestion {

std::vector<SettingsSearch::Setting> catalog(std::vector<std::string> *ids, std::vector<std::string> *titles)
{
    std::vector<SettingsSearch::Setting> out;
    if (ids)
        ids->clear();
    if (titles)
        titles->clear();
    if (wxGetApp().plater() == nullptr)
        return out;
    const ActionRegistry           &registry = wxGetApp().action_registry();
    std::unordered_set<std::string> seen;
    for (const Search::Option &opt : wxGetApp().sidebar().settings_index().all_options()) {
        const std::string opt_key = opt.opt_key();
        const std::string key     = opt_key.substr(0, opt_key.find('#'));
        const char        kind    = opt.type == Preset::TYPE_FILAMENT ? 'f' : opt.type == Preset::TYPE_PRINTER ? 'm' : opt.type == Preset::TYPE_PRINT ? 'p' : 0;
        const std::string id      = ActionRegistry::setting_action_id(opt_key, int(opt.type));
        if (kind == 0 || !registry.has_action(id) || !seen.insert(std::string(1, kind) + key).second)
            continue;
        const ConfigOptionDef *def = print_config_def.get(key);
        if (def == nullptr || def->label.empty())
            continue;
        // The name, with its group where the name does not already hold it ("First layer (Initial layer speed)").
        const std::string name  = def->full_label.empty() ? def->label : def->full_label;
        const std::string group = into_u8(wxString(opt.group));
        const bool        alone = group.empty() || wxString(from_u8(name)).Lower().Contains(wxString(from_u8(group)).Lower());
        out.push_back({key, kind, alone ? name : name + " (" + group + ")", def->tooltip});
        if (ids)
            ids->push_back(id);
        if (titles) {
            const std::string local_name  = I18N::translate_utf8(name.c_str());
            const std::string local_group = into_u8(wxString(opt.group_local));
            titles->push_back(alone || local_group.empty() ? local_name : local_name + " (" + local_group + ")");
        }
    }
    return out;
}

std::string shown(const DynamicPrintConfig &config, const std::string &key)
{
    bool        held  = false;
    std::string value = SettingsWithoutPage::shown_value(config, key, 40, &held);
    if (!held)
        return {};
    // A list whose values are all the same (one per toolhead): that one value.
    if (const auto *list = dynamic_cast<const ConfigOptionVectorBase *>(config.option(key)); list != nullptr && list->size() > 1) {
        const std::vector<std::string> values = list->vserialize();
        if (std::all_of(values.begin(), values.end(), [&values](const std::string &v) { return v == values.front(); }))
            value = values.front();
    }
    // An on/off setting: On or Off, as its checkbox says.
    if (const ConfigOptionDef *def = print_config_def.get(key); def != nullptr && (def->type == coBool || def->type == coBools) && (value == "1" || value == "0"))
        return value == "1" ? _u8L("On") : _u8L("Off");
    // A choice: its name as the field lists it.
    if (const ConfigOptionDef *def = print_config_def.get(key); def != nullptr && !def->enum_values.empty()) {
        const std::vector<std::string> &values = def->enum_values;
        const std::vector<std::string> &labels = def->enum_labels;
        const auto                      it     = std::find(values.begin(), values.end(), value);
        if (it != values.end() && size_t(it - values.begin()) < labels.size())
            value = I18N::translate_utf8(labels[size_t(it - values.begin())].c_str());
    }
    return value;
}

std::vector<Row> rows(const std::vector<SettingsSearch::Hit> &hits, const std::vector<SettingsSearch::Setting> &list,
                      const std::vector<std::string> &ids, const std::vector<std::string> &titles)
{
    std::vector<Row>         out;
    const DynamicPrintConfig config = wxGetApp().preset_bundle->full_config();
    for (const SettingsSearch::Hit &h : hits) {
        const auto it = std::find_if(list.begin(), list.end(), [&h](const SettingsSearch::Setting &s) { return s.key == h.key && s.kind == h.kind; });
        if (it == list.end())
            continue;
        const size_t i = size_t(it - list.begin());
        // A reason from the problem list is translated; one from a tooltip or the AI service is shown as it is.
        out.push_back({ids[i], i < titles.size() ? titles[i] : it->label, shown(config, h.key),
                       h.from_problem ? I18N::translate_utf8(h.reason.c_str()) : h.reason});
    }
    return out;
}

nlohmann::json local_answers(const std::string &question)
{
    std::vector<std::string>                   ids, titles;
    const std::vector<SettingsSearch::Setting> list = catalog(&ids, &titles);
    const std::vector<SettingsSearch::Hit>     hits = SettingsSearch::answer(question, list);
    nlohmann::json                             answers = nlohmann::json::array();
    for (const Row &r : rows(hits, list, ids, titles))
        answers.push_back({{"id", r.id}, {"title", r.title}, {"value", r.value}, {"reason", r.reason}});
    const bool two_words = SettingsSearch::words_of(question).size() >= 2;
    return {{"answers", std::move(answers)}, {"ask_ai", two_words && !SettingsSearch::confident(hits)}};
}

} // namespace SettingsQuestion

namespace {
constexpr int kWidth = 600; // DIP, the window's text width
}

SettingsQuestionDialog::SettingsQuestionDialog(wxWindow *parent, const std::string &question)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Ask your AI service about settings"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_question(SettingsAdvice::clipped(question, 400))
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    m_list   = SettingsQuestion::catalog(&m_ids, &m_titles);
    m_prompt = SettingsSearch::ai_prompt(m_question, m_list);

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);
    m_book      = new wxSimplebook(m_body);
    for (int i = 0; i < 3; ++i) {
        auto *page = new wxPanel(m_book);
        page->SetSizer(new wxBoxSizer(wxVERTICAL));
        m_book->AddPage(page, wxEmptyString);
        m_pages.push_back(page);
    }

    // Review: what is sent and where.
    {
        wxWindow   *page = m_pages[Review];
        wxBoxSizer *r    = static_cast<wxBoxSizer *>(page->GetSizer());
        r->Add(text(page, format_wxstr(_L("Which settings answer \"%1%\"? The AI service you chose can say, from the list of settings."), from_u8(m_question)),
                    Role::Body, kWidth), 0, wxBOTTOM, FromDIP(kSmall));
        r->Add(text(page, _L("Sent: the question and the names of the settings below, nothing else; no model and no values. Nothing is changed: "
                             "the answer only lists settings to open."),
                    Role::Note, kWidth), 0, wxBOTTOM, FromDIP(kGap));
        wxBoxSizer *c    = nullptr;
        StaticBox  *what = card(page, _L("What will be sent"), c);
        auto       *sent = new wxTextCtrl(what, wxID_ANY, from_u8(m_prompt), wxDefaultPosition, FromDIP(wxSize(kWidth - 2 * kPad, 220)),
                                          wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2);
        text_box(sent);
        c->Add(sent, 1, wxEXPAND);
        r->Add(what, 1, wxEXPAND | wxBOTTOM, FromDIP(kGap));
        m_goes_to = text(page, wxEmptyString, Role::Note, kWidth);
        r->Add(m_goes_to, 0, wxBOTTOM, FromDIP(kSmall));
        m_not_ready = text(page, wxEmptyString, Role::Warn, kWidth);
        r->Add(m_not_ready, 0);
    }
    // Wait.
    {
        wxWindow *page = m_pages[Wait];
        static_cast<wxBoxSizer *>(page->GetSizer())->Add(text(page, _L("Asking the AI service…"), Role::Body, kWidth), 0);
    }
    // Answer.
    {
        wxWindow   *page = m_pages[Answer];
        wxBoxSizer *a    = static_cast<wxBoxSizer *>(page->GetSizer());
        m_answer_note    = text(page, wxEmptyString, Role::Note, kWidth);
        a->Add(m_answer_note, 0, wxBOTTOM, FromDIP(kGap));
        m_answer_cards = new wxScrolledWindow(page, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
        m_answer_cards->SetSizer(new wxBoxSizer(wxVERTICAL));
        a->Add(m_answer_cards, 1, wxEXPAND);
    }
    b->Add(m_book, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(b);
    sizer->Add(m_body, 1, wxEXPAND);

    auto *buttons     = new wxBoxSizer(wxHORIZONTAL);
    m_settings_button = button(this, _L("AI settings"));
    m_stop_button     = button(this, _L("Stop"));
    m_close           = button(this, _L("Close"));
    m_send            = button(this, _L("Send"), true);
    buttons->Add(m_settings_button, 0);
    buttons->AddStretchSpacer();
    buttons->Add(m_stop_button, 0, wxLEFT, FromDIP(kGap));
    buttons->Add(m_close, 0, wxLEFT, FromDIP(kGap));
    buttons->Add(m_send, 0, wxLEFT, FromDIP(kGap));
    sizer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(kPad));

    m_settings_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        // Not on the stack of the click: Preferences is modal.
        CallAfter([this] {
            wxGetApp().open_preferences(PreferencesTab::AI, "ai_services_provider");
            update_review();
        });
    });
    m_send->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { send(); });
    m_stop_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        m_stop->store(true);
        ++m_asked; // a late answer to the stopped question is not shown
        show_page(Review);
    });
    m_close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });

    SetSizerAndFit(sizer);
    update_review();
    show_page(Review);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    NIALook::retheme(this);
}

SettingsQuestionDialog::~SettingsQuestionDialog()
{
    m_alive->store(false);
    m_stop->store(true);
}

void SettingsQuestionDialog::update_review()
{
    m_settings       = semantic_paint_load_settings(*wxGetApp().app_config); // they may have just changed
    const bool ready = semantic_paint_not_ready(m_settings).empty();
    m_not_ready->SetLabel(ready ? wxString() : _L("No AI service is set up yet. Choose one under AI settings. The plain-words search works without one."));
    m_not_ready->Wrap(FromDIP(kWidth));
    m_not_ready->Show(!ready);
    m_goes_to->SetLabel(ai_service_goes_to(m_settings));
    m_goes_to->Wrap(FromDIP(kWidth));
    m_send->Enable(ready);
    Layout();
}

void SettingsQuestionDialog::show_page(Page page)
{
    m_book->SetSelection(page);
    m_pages[page]->Layout();
    m_book->SetMinSize(m_pages[page]->GetSizer()->GetMinSize());
    m_settings_button->Show(page == Review);
    m_send->Show(page == Review);
    m_stop_button->Show(page == Wait);
    m_close->Show(page != Wait);
    NIALook::fit_window(this, m_body);
}

void SettingsQuestionDialog::send()
{
    if (!semantic_paint_not_ready(m_settings).empty())
        return;
    const unsigned asked = ++m_asked;
    m_stop->store(true);
    m_stop = std::make_shared<std::atomic<bool>>(false);
    show_page(Wait);
    BOOST_LOG_TRIVIAL(info) << "Settings question: sent " << m_prompt.size() << " characters, " << m_list.size() << " setting names, to "
                            << ai_service_kind(m_settings);
    std::thread([this, asked, settings = m_settings, prompt = m_prompt, alive = m_alive, stop = m_stop]() {
        SemanticPaintReply reply = semantic_paint_query(settings, prompt, {}, stop.get());
        if (!alive->load())
            return;
        wxGetApp().CallAfter([this, asked, alive, stop, reply = std::move(reply)]() {
            if (!alive->load() || wxGetApp().is_closing() || asked != m_asked || stop->load())
                return;
            show_answer(reply);
        });
    }).detach();
}

void SettingsQuestionDialog::show_answer(const SemanticPaintReply &reply)
{
    using namespace NIALook;
    size_t                                 dropped = 0;
    const std::vector<SettingsSearch::Hit> hits    = reply.ok ? SettingsSearch::parse_ai(reply.text, m_list, &dropped) : std::vector<SettingsSearch::Hit>();
    BOOST_LOG_TRIVIAL(info) << "Settings question: " << (!reply.ok ? "failed: " + reply.error : std::to_string(hits.size()) + " settings, " + std::to_string(dropped) + " dropped");
    m_answer_cards->GetSizer()->Clear(true);
    if (!reply.ok)
        m_answer_note->SetLabel(format_wxstr(_L("No answer: %1%"), from_u8(reply.error)));
    else if (hits.empty())
        m_answer_note->SetLabel(_L("The answer named no setting from the list, so there is nothing to open."));
    else if (dropped > 0)
        // TRN %1% is a number of settings the AI service named that are not settings of this app, or were repeated.
        m_answer_note->SetLabel(format_wxstr(_L_PLURAL("Settings the AI service named, with its reasons. %1% other was left out: not a setting on "
                                                       "the list, or without a reason.",
                                                       "Settings the AI service named, with its reasons. %1% others were left out: not settings on "
                                                       "the list, or without a reason.",
                                                       dropped),
                                             dropped));
    else
        m_answer_note->SetLabel(_L("Settings the AI service named, with its reasons. Open one to see and change it there."));
    m_answer_note->Wrap(FromDIP(kWidth));

    const int inner = kWidth - 2 * kPad - 20;
    for (const SettingsQuestion::Row &row : SettingsQuestion::rows(hits, m_list, m_ids, m_titles)) {
        wxBoxSizer *c    = nullptr;
        StaticBox  *item = card(m_answer_cards, from_u8(row.title), c);
        if (!row.value.empty())
            // TRN The current value of a setting, as its field shows it.
            c->Add(text(item, format_wxstr(_L("Now: %1%"), from_u8(row.value)), Role::Note, inner), 0, wxBOTTOM, FromDIP(kSmall));
        c->Add(text(item, from_u8(row.reason), Role::Body, inner), 0, wxBOTTOM, FromDIP(kGap));
        ::Button         *open = button(item, _L("Open"));
        const std::string id   = row.id;
        open->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent &) {
            m_chosen = id;
            EndModal(wxID_OK);
        });
        c->Add(open, 0);
        m_answer_cards->GetSizer()->Add(item, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    }
    m_answer_cards->SetScrollRate(0, FromDIP(12));
    m_answer_cards->FitInside();
    m_answer_cards->SetMinSize(wxSize(FromDIP(kWidth), std::min(m_answer_cards->GetSizer()->GetMinSize().y, FromDIP(420))));
    NIALook::retheme(this);
    show_page(Answer);
}

void SettingsQuestionDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_settings_button, m_send, m_stop_button, m_close})
        b->Rescale();
    NIALook::fit_window(this, m_body);
    Refresh();
}

}} // namespace Slic3r::GUI
