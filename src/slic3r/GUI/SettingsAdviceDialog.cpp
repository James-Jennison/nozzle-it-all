#include "SettingsAdviceDialog.hpp"

#include <cstdint>
#include <algorithm>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <wx/bitmap.h>
#include <wx/filedlg.h>
#include <wx/gdicmn.h>
#include <wx/image.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/settings.h>
#include <wx/textctrl.h>

#include "libslic3r/AppConfig.hpp"
#include "slic3r/GUI/AskTippyDialog.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/PrintGoalDialog.hpp"
#include "slic3r/GUI/Preferences.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/FailureDiagnosis.hpp"

namespace Slic3r { namespace GUI {

namespace {
// The photo sent is written inside its own folder, made readable by this user only before the picture is written.
void remove_photo_file(const std::string &path)
{
    if (path.empty())
        return;
    boost::system::error_code ec;
    boost::filesystem::remove(path, ec);
    const boost::filesystem::path folder = boost::filesystem::path(path).parent_path();
    if (folder.filename().string().rfind("nia-diagnosis-", 0) == 0)
        boost::filesystem::remove(folder, ec); // only when empty
}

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
    build();
}

SettingsAdviceDialog::SettingsAdviceDialog(wxWindow *parent, SettingsAdvice::Plate plate, Diagnosis diagnosis)
    : DPIDialog(parent, wxID_ANY, diagnosis.title.empty() ? _L("Failure diagnosis") : diagnosis.title, wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_plate(std::move(plate))
    , m_diagnosis(std::move(diagnosis))
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    build();
    if (m_diagnosis && !m_diagnosis->photo_file.empty())
        use_photo(from_u8(m_diagnosis->photo_file), from_u8(boost::filesystem::path(m_diagnosis->photo_file).filename().string()), GetParent());
}

void SettingsAdviceDialog::build()
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    const int width = 600; // DIP
    m_prompt        = m_diagnosis ? m_diagnosis->prompt(std::string(), false) : SettingsAdvice::prompt(m_plate);

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_book      = new wxSimplebook(this);

    // --- Review: what goes with it, where it goes, and the whole text ---------------------------------------------------
    // Scrolls when the screen is too short for it (960x640 at 150 % text): see show_page.
    auto *review = new wxScrolledWindow(m_book, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    review->SetScrollRate(0, FromDIP(10));
    m_pages.push_back(review);
    auto *r = new wxBoxSizer(wxVERTICAL);
    if (!m_diagnosis) {
        r->Add(text(review, _L("Check what will be sent to your AI service, then press Send."), Role::Body, width), 0, wxBOTTOM, FromDIP(kSmall));
        r->Add(text(review, _L("It is this text and nothing else: the printer, process and filament preset names, each object's name, size and own "
                               "settings, the plate's likely problems and some of its settings. No model file is sent. Nothing changes until you "
                               "apply a change yourself."),
                    Role::Note, width),
               0, wxBOTTOM, FromDIP(kPad));
    } else {
        const bool first_layer = !m_diagnosis->photo_file.empty();
        r->Add(text(review, first_layer ? _L("Check what will be sent: the first-layer photo and the text below. Add your own words if you like, then press Send.") :
                                          _L("Say what you saw, add a photo if you have one, check what will be sent, then press Send."),
                    Role::Body, width),
               0, wxBOTTOM, FromDIP(kSmall));
        r->Add(text(review, first_layer ? _L("Sent: the text below and the photo shown, nothing else. The text holds the print's name, the preset "
                                             "names and the settings its file was sliced with. No model or print file is sent. The answer is kept "
                                             "with the print as an observation; nothing changes until you apply a change yourself.") :
                                          _L("Sent: the text below and the photo shown, nothing else. The text holds what the printer reported, your result "
                                             "and words, the preset names and the settings the print's file was sliced with. No model or print file is sent. "
                                             "Nothing changes until you apply a change yourself."),
                    Role::Note, width),
               0, wxBOTTOM, FromDIP(kPad));
        wxBoxSizer *c    = nullptr;
        StaticBox  *what = card(review, first_layer ? _L("The first layer") : _L("What you saw"), c);
        c->Add(text(what, first_layer ? _L("In your words, if you like: anything you noticed yourself.") : _L("In your words, if you like: what went wrong, and where."),
                    Role::Note),
               0, wxBOTTOM, FromDIP(kSmall));
        m_words = new wxTextCtrl(what, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(width - 2 * kPad), FromDIP(54)), wxTE_MULTILINE);
        text_box(m_words);
        m_words->Bind(wxEVT_TEXT, [this](wxCommandEvent &e) {
            update_prompt();
            e.Skip();
        });
        c->Add(m_words, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));
        auto *photo  = new wxBoxSizer(wxHORIZONTAL);
        m_photo_view = new wxStaticBitmap(what, wxID_ANY, wxNullBitmap);
        m_photo_view->Hide();
        photo->Add(m_photo_view, 0, wxRIGHT, FromDIP(kPad));
        auto *photo_side = new wxBoxSizer(wxVERTICAL);
        m_photo_text     = text(what, _L("No photo added."), Role::Note, 360);
        photo_side->Add(m_photo_text, 0, wxBOTTOM, FromDIP(kGap));
        auto *photo_buttons = new wxBoxSizer(wxHORIZONTAL);
        m_photo_button      = button(what, _L("Add a photo") + dots);
        m_photo_remove      = button(what, _L("Remove photo"));
        m_photo_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CallAfter([this] { choose_photo(); }); });
        m_photo_remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { remove_photo(); });
        m_photo_remove->Hide();
        photo_buttons->Add(m_photo_button, 0, wxRIGHT, FromDIP(kGap));
        photo_buttons->Add(m_photo_remove, 0);
        photo_side->Add(photo_buttons);
        photo->Add(photo_side, 1);
        c->Add(photo, 0, wxEXPAND);
        r->Add(what, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));
    }
    m_not_ready = text(review, wxEmptyString, Role::Danger, width);
    r->Add(m_not_ready, 0, wxBOTTOM, FromDIP(kGap));
    m_goes_to = text(review, wxEmptyString, Role::Note, width);
    r->Add(m_goes_to, 0, wxBOTTOM, FromDIP(kGap));
    r->Add(text(review, _L("The text that will be sent"), Role::FigureLabel), 0, wxBOTTOM, FromDIP(kSmall));
    m_sent = new wxTextCtrl(review, wxID_ANY, from_u8(m_prompt), wxDefaultPosition, wxSize(FromDIP(width), FromDIP(m_diagnosis ? 150 : 220)),
                            wxTE_MULTILINE | wxTE_READONLY);
    text_box(m_sent);
    r->Add(m_sent, 1, wxEXPAND);
    review->SetSizer(r);

    // --- Wait ----------------------------------------------------------------------------------------------------------
    auto *wait = new wxPanel(m_book);
    m_pages.push_back(wait);
    auto *w     = new wxBoxSizer(wxVERTICAL);
    m_wait_text = text(wait, _L("Waiting for your AI service. Answers can take a minute."), Role::Body, width);
    w->Add(m_wait_text, 0, wxBOTTOM, FromDIP(kGap));
    wait->SetSizer(w);

    // --- Answer: the summary, then each change on its own card ---------------------------------------------------------
    auto *answer = new wxPanel(m_book);
    m_pages.push_back(answer);
    auto *n        = new wxBoxSizer(wxVERTICAL);
    m_answer_cards = new wxScrolledWindow(answer, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(width), FromDIP(300)), wxVSCROLL);
    m_answer_cards->SetScrollRate(0, FromDIP(12));
    m_answer_cards->SetSizer(new wxBoxSizer(wxVERTICAL));
    n->Add(m_answer_cards, 1, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    m_answer = new wxTextCtrl(answer, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(width), FromDIP(220)), wxTE_MULTILINE | wxTE_READONLY);
    text_box(m_answer);
    n->Add(m_answer, 1, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    m_answer_note = text(answer, wxEmptyString, Role::Note, width);
    n->Add(m_answer_note, 0);
    answer->SetSizer(n);

    m_book->AddPage(review, wxEmptyString);
    m_book->AddPage(wait, wxEmptyString);
    m_book->AddPage(answer, wxEmptyString);
    sizer->Add(m_book, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(NIALook::kPad));

    auto *buttons     = new wxBoxSizer(wxHORIZONTAL);
    m_settings_button = make_button(this, _L("AI settings"), ButtonStyle::Regular);
    m_stop_button     = make_button(this, _L("Stop"), ButtonStyle::Regular);
    m_close           = make_button(this, _L("Close"), ButtonStyle::Regular);
    m_send            = make_button(this, _L("Send"), ButtonStyle::Confirm);
    m_use             = make_button(this, m_diagnosis ? _L("Try these on the open plate") : _L("Use these changes"), ButtonStyle::Confirm);
    for (::Button *b : {m_settings_button, m_stop_button})
        buttons->Add(b, 0, wxRIGHT, FromDIP(8));
    buttons->AddStretchSpacer();
    for (::Button *b : {m_close, m_send, m_use})
        buttons->Add(b, 0, wxLEFT, FromDIP(8));
    sizer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(NIALook::kPad));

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
    remove_photo_file(m_photo_png);
}

void SettingsAdviceDialog::update_prompt()
{
    if (!m_diagnosis)
        return;
    const std::string words = m_words ? SettingsAdvice::clipped(into_u8(m_words->GetValue()), 1000) : std::string();
    m_prompt                = m_diagnosis->prompt(words, !m_photo_png.empty());
    m_sent->ChangeValue(from_u8(m_prompt));
}

void SettingsAdviceDialog::choose_photo()
{
    wxFileDialog dlg(this, _L("Choose a photo of the print"), wxEmptyString, wxEmptyString,
                     _L("Images") + " (*.png;*.jpg;*.jpeg;*.webp;*.bmp)|*.png;*.PNG;*.jpg;*.JPG;*.jpeg;*.JPEG;*.webp;*.WEBP;*.bmp;*.BMP",
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
        return;
    use_photo(dlg.GetPath(), dlg.GetFilename());
}

bool SettingsAdviceDialog::use_photo(const wxString &path, const wxString &shown_name, wxWindow *errors)
{
    wxWindow *const shown_on = errors != nullptr ? errors : this;
    // A photo from a phone or camera is a few megabytes; a file far larger is not decoded on the UI thread.
    boost::system::error_code ec;
    const auto bytes = boost::filesystem::file_size(into_path(path), ec);
    if (ec) {
        show_error(shown_on, _L("This picture could not be found or read."));
        return false;
    }
    if (bytes > 64u * 1024u * 1024u) {
        show_error(shown_on, _L("This picture is too large to send. Choose one under 64 MB."));
        return false;
    }
    // Its pixel size from the file's header first: a picture that would take gigabytes once decoded is refused before.
    int w = 0, h = 0;
    if (!FailureDiagnosis::picture_size_of_file(into_u8(path), w, h)) {
        show_error(shown_on, _L("This file could not be read as a picture."));
        return false;
    }
    if (int64_t(w) * h > 100 * 1000 * 1000) {
        show_error(shown_on, _L("This picture has too many pixels to send. Choose one under 100 megapixels."));
        return false;
    }
    wxImage image;
    if (!NIALook::load_photo_upright(image, path)) {
        show_error(shown_on, _L("This file could not be read as a picture."));
        return false;
    }
    // What is sent: the picture at most 1568 pixels a side, as PNG; what is shown is the same picture, smaller.
    const int longest = std::max(image.GetWidth(), image.GetHeight());
    if (longest > 1568)
        image.Rescale(std::max(1, int(int64_t(image.GetWidth()) * 1568 / longest)), std::max(1, int(int64_t(image.GetHeight()) * 1568 / longest)),
                      wxIMAGE_QUALITY_HIGH);
    // Only this user may read the copy that is sent (the temporary folder is shared on some systems): its folder is
    // made owner-only before the picture goes in.
    const boost::filesystem::path folder = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("nia-diagnosis-%%%%-%%%%-%%%%-%%%%");
    const std::string             png    = (folder / "photo.png").string();
    bool                          ready  = boost::filesystem::create_directory(folder, ec) && !ec;
    if (ready) {
        boost::filesystem::permissions(folder, boost::filesystem::owner_all, ec);
        ready = !ec;
    }
    if (!ready || !image.SaveFile(from_u8(png), wxBITMAP_TYPE_PNG)) {
        remove_photo_file(png);
        boost::filesystem::remove(folder, ec);
        show_error(shown_on, _L("The photo could not be prepared for sending."));
        return false;
    }
    remove_photo_file(m_photo_png);
    m_photo_png = png;
    const int view  = FromDIP(140);
    const int large = std::max(image.GetWidth(), image.GetHeight());
    wxImage   thumb = image.Scale(std::max(1, int(int64_t(image.GetWidth()) * view / large)), std::max(1, int(int64_t(image.GetHeight()) * view / large)),
                                  wxIMAGE_QUALITY_HIGH);
    m_photo_view->SetBitmap(wxBitmap(thumb));
    m_photo_view->Show();
    // TRN %1% is a file name, %2% and %3% the width and height in pixels of the picture that will be sent.
    m_photo_text->SetLabel(format_wxstr(_L("Photo: %1%, sent as %2% × %3% pixels."), shown_name, image.GetWidth(), image.GetHeight()));
    m_photo_text->Wrap(FromDIP(340)); // beside the photo, in the card
    m_photo_remove->Show();
    m_photo_button->SetLabel(_L("Another photo") + dots);
    BOOST_LOG_TRIVIAL(info) << "Failure diagnosis: photo added, " << image.GetWidth() << " x " << image.GetHeight();
    update_prompt();
    show_page(Review); // the page grew or shrank: the window is measured again
    return true;
}

void SettingsAdviceDialog::remove_photo()
{
    if (m_photo_png.empty())
        return;
    remove_photo_file(m_photo_png);
    m_photo_png.clear();
    m_photo_view->Hide();
    m_photo_text->SetLabel(_L("No photo added."));
    m_photo_remove->Hide();
    m_photo_button->SetLabel(_L("Add a photo") + dots);
    update_prompt();
    show_page(Review); // the page grew or shrank: the window is measured again
}

void SettingsAdviceDialog::apply_theme() { NIALook::retheme(this); }

void SettingsAdviceDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_settings_button, m_send, m_stop_button, m_use, m_close, m_photo_button, m_photo_remove})
        if (b != nullptr)
            b->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

void SettingsAdviceDialog::update_review()
{
    m_settings       = semantic_paint_load_settings(*wxGetApp().app_config); // they may have just changed
    const bool ready = semantic_paint_not_ready(m_settings).empty();
    m_not_ready->SetLabel(ready         ? wxString() :
                          m_diagnosis && !m_diagnosis->photo_file.empty() ?
                                        _L("The review needs an AI service, and none is set up yet. Choose one under AI settings. The photo is "
                                           "kept with the print without one.") :
                          m_diagnosis ? _L("Diagnosis needs an AI service, and none is set up yet. Choose one under AI settings. Your "
                                           "result and the print's record work without one.") :
                                        _L("Advice needs an AI service, and none is set up yet. Choose one under AI settings. The "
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
    // The window fits the page shown, not the tallest of the three.
    m_pages[page]->Layout();
    wxSize need = m_pages[page]->GetSizer()->GetMinSize();
    if (auto *scrolled = dynamic_cast<wxScrolledWindow *>(m_pages[page]); scrolled != nullptr) {
        // At most what the screen leaves beside the rest of the window; the page scrolls for the remainder.
        scrolled->FitInside();
        m_book->SetMinSize(wxSize(need.x, 0));
        const int others = GetSizer() != nullptr ? GetSizer()->CalcMin().y : 0;
        const int frame  = IsShown() ? GetSize().y - GetClientSize().y : FromDIP(40);
        const int room   = std::max(FromDIP(200), wxGetDisplaySize().y * 9 / 10 - others - frame);
        if (need.y > room) {
            need.y = room;
            need.x += wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, this);
        }
    }
    m_book->SetMinSize(need);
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
    const char *const name = m_diagnosis ? "Failure diagnosis" : "Settings advice";
    BOOST_LOG_TRIVIAL(info) << name << ": sent " << m_prompt.size() << " characters" << (m_photo_png.empty() ? "" : " and a photo") << " to "
                            << ai_service_kind(m_settings);
    std::vector<std::string> pictures;
    if (!m_photo_png.empty())
        pictures.push_back(m_photo_png);
    std::thread([this, asked, sent_to, name, pictures, settings = m_settings, prompt = m_prompt, alive = m_alive, stop = m_stop]() {
        SemanticPaintReply reply = semantic_paint_query(settings, prompt, pictures, stop.get());
        if (!alive->load())
            return;
        wxGetApp().CallAfter([this, asked, alive, stop, sent_to, name, reply = std::move(reply)]() {
            if (!alive->load() || wxGetApp().is_closing() || asked != m_asked || stop->load())
                return;
            m_advice = reply.ok ? SettingsAdvice::parse(reply.text, m_plate) : SettingsAdvice::Advice();
            BOOST_LOG_TRIVIAL(info) << name << ": " << (!reply.ok ? "failed: " + reply.error :
                                                               m_advice.ok ? std::to_string(m_advice.changes.size()) + " changes, " +
                                                                                 std::to_string(m_advice.dropped) + " dropped" :
                                                                             "an answer of another form, " + std::to_string(reply.text.size()) + " characters");
            using namespace NIALook;
            // A failure or an answer of another form is shown as text; an answer of the form asked for as cards.
            wxString shown, note;
            m_answer_cards->GetSizer()->Clear(true);
            if (!reply.ok) {
                shown = format_wxstr(_L("No answer: %1%"), from_u8(reply.error));
                note  = _L("Nothing was changed. You can send it again, or check the AI settings.");
            } else if (!m_advice.ok) {
                shown = _L("The answer was not of the form asked for, so no change can be taken from it. This is what came back:") + "\n\n" +
                        from_u8(SettingsAdvice::clipped(reply.text, 4000));
                note  = _L("Nothing was changed.");
            } else {
                const int   inner = 600 - 2 * kPad - 20;
                wxBoxSizer *list  = static_cast<wxBoxSizer *>(m_answer_cards->GetSizer());
                wxBoxSizer *c     = nullptr;
                StaticBox  *sum   = card(m_answer_cards, m_diagnosis ? (m_diagnosis->summary_heading.empty() ? _L("Likely causes") : m_diagnosis->summary_heading) :
                                                                       _L("What matters most"), c);
                if (m_diagnosis && m_diagnosis->on_summary && !m_advice.summary.empty())
                    m_diagnosis->on_summary(m_advice.summary);
                c->Add(text(sum, from_u8(m_advice.summary), Role::Body, inner), 0);
                list->Add(sum, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
                for (const SettingsAdvice::Change &ch : m_advice.changes) {
                    StaticBox *one = card(m_answer_cards);
                    wxBoxSizer *oc = body(one);
                    // TRN A proposed setting change: %1% the setting's name, %2% its value now, %3% the proposed value.
                    oc->Add(text(one, format_wxstr(_L("%1%: %2% → %3%"), _(ch.label), shown_now(ch.key, ch.now), shown_value(ch.key, ch.proposed)),
                                 Role::Heading, inner),
                            0, wxBOTTOM, FromDIP(kSmall));
                    oc->Add(text(one, from_u8(ch.reason), Role::Note, inner), 0);
                    list->Add(one, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
                }
                if (m_advice.changes.empty())
                    list->Add(text(m_answer_cards, _L("No change proposed."), Role::Body), 0, wxBOTTOM, FromDIP(kGap));
                if (m_advice.dropped > 0)
                    list->Add(text(m_answer_cards,
                                   format_wxstr(_L_PLURAL("%1% proposed change was left out: it was not one of the listed settings, not a value "
                                                          "the setting can take, the same value, without a reason, a repeat, or more than five.",
                                                          "%1% proposed changes were left out: each was not one of the listed settings, not a "
                                                          "value the setting can take, the same value, without a reason, a repeat, or more than five.",
                                                          m_advice.dropped),
                                                m_advice.dropped),
                                   Role::Note, inner),
                              0, wxBOTTOM, FromDIP(kGap));
                note = m_advice.changes.empty() ?
                           format_wxstr(_L("Worded by %1% from the text shown before sending. It can be wrong. Nothing was changed."), from_u8(sent_to)) :
                       m_diagnosis ?
                           format_wxstr(_L("Worded by %1% from what was shown before sending. It can be wrong. \"Try these on the open plate\" "
                                           "takes the changes to the print goals window for the plate open now, where you can preview the "
                                           "estimates and apply them; nothing changes before that."),
                                        from_u8(sent_to)) :
                           format_wxstr(_L("Worded by %1% from the text shown before sending. It can be wrong. \"Use these changes\" takes them to "
                                           "the print goals window, where you can preview the estimates and apply them; nothing changes before that."),
                                        from_u8(sent_to));
            }
            const bool as_cards = reply.ok && m_advice.ok;
            m_answer->SetValue(shown);
            m_answer->Show(!as_cards);
            m_answer_cards->Show(as_cards);
            // The answer as tall as its cards, to a limit past which it scrolls.
            const wxSize cards = m_answer_cards->GetSizer()->GetMinSize();
            m_answer_cards->SetMinSize(wxSize(FromDIP(600), std::min(cards.y + FromDIP(4), FromDIP(420))));
            m_answer_cards->FitInside();
            m_answer_note->SetLabel(note);
            m_answer_note->Wrap(FromDIP(600));
            retheme(this);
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
