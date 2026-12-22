#include "MeshyDialog.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <wx/datetime.h>
#include <wx/dcclient.h>
#include <wx/display.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/image.h>
#include <wx/mstream.h>
#include <wx/statbmp.h>
#include <wx/scrolwin.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/NotificationManager.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Preferences.hpp"
#include "slic3r/GUI/SemanticPaintDialog.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/ProgressBar.hpp"
#include "slic3r/GUI/Widgets/RadioGroup.hpp"
#include "slic3r/GUI/Widgets/SpinInput.hpp"
#include "slic3r/GUI/Widgets/StateColor.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {
constexpr const char *kSection = "meshy";

// A button of the shared look: Confirm is the primary one, any other style a regular one that shows on a card.
::Button *make_button(wxWindow *parent, const wxString &text, ButtonStyle style)
{
    return NIALook::button(parent, text, style == ButtonStyle::Confirm);
}

// Orca's RadioGroup paints its text in a fixed dark colour on the colour its parent had when it was made; here it is
// given the card's colours, for either theme.
void colour_radio(wxWindow *group, bool dark)
{
    const wxColour behind = NIATheme::surface_raised(dark);
    group->SetBackgroundColour(behind);
    for (wxWindow *w : group->GetChildren()) {
        w->SetBackgroundColour(behind);
        if (auto *b = dynamic_cast<::Button *>(w)) {
            b->SetBackgroundColor(StateColor(behind));
            b->SetBorderColor(StateColor(std::make_pair(NIATheme::focus(dark), (int) StateColor::Focused),
                                         std::make_pair(behind, (int) StateColor::NotFocused)));
            b->SetTextColor(StateColor(std::make_pair(NIATheme::text_muted(dark), (int) StateColor::Disabled),
                                       std::make_pair(NIATheme::text(dark), (int) StateColor::Enabled)));
        }
        w->Refresh();
    }
}

// Sleeps in short steps so a stop is seen at once. False when stopped.
bool wait_seconds(int seconds, const std::shared_ptr<std::atomic<bool>> &stop)
{
    for (int i = 0; i < seconds * 10; ++i) {
        if (stop->load())
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return !stop->load();
}
} // namespace

MeshyDialog::MeshyDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Generate a model with Meshy"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
{
    using NIALook::Role;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    // Text of a role. Its width is kept in its minimum size, and say() wraps again at it: the cards' text is narrower than
    // the page's.
    // Measured: with Orca's auto-wrap a label re-wrapped at a near-zero width while the dialog was built (the intro asked
    // for 560x2298); a plain wxStaticText::Wrap kept a line GTK then drew wider than 560 (the key note was cut).
    const int width = FromDIP(560);
    m_text_width    = width;
    const int inner = 528; // DIP: the width of a page less a card's padding
    auto      text  = [this](wxWindow *parent, const wxString &s, Role role = Role::Body, int wrap = 560) {
        auto *l = NIALook::text(parent, s, role, wrap);
        fit_lines(l);
        return l;
    };

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_book      = new wxSimplebook(this);
    m_book->SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));

    // --- Describe ---------------------------------------------------------------------------------------------------
    // Each page scrolls when it does not fit (rule 12: a 960x640 screen at 150%); the buttons stay below, outside the pages.
    auto page = [](wxWindow *book) { return NIALook::scroll_body(book); };
    auto *describe = page(m_book);
    auto *d = new wxBoxSizer(wxVERTICAL);
    d->Add(text(describe, _L("Make a 3D model from a description or from pictures, with Meshy.")), 0, wxBOTTOM, FromDIP(NIALook::kSmall));
    d->Add(text(describe, _L("It is a generated shape: its sizes and fit are not measured, so check it before you print anything that must "
                             "fit.")),
           0, wxBOTTOM, FromDIP(NIALook::kPad));

    // A model asked for earlier and not fetched yet; shown only then.
    wxBoxSizer *pc    = nullptr;
    auto       *pcard = NIALook::card(describe, _L("Asked for earlier"), pc);
    m_pending_card    = pcard;
    m_pending         = text(pcard, wxEmptyString, Role::Body, inner);
    m_fetch           = make_button(pcard, _L("Fetch it"), ButtonStyle::Confirm);
    m_forget          = make_button(pcard, _L("Forget it"), ButtonStyle::Regular);
    auto *pending_row = new wxBoxSizer(wxHORIZONTAL);
    pending_row->Add(m_fetch, 0, wxRIGHT, FromDIP(NIALook::kGap));
    pending_row->Add(m_forget, 0);
    pc->Add(m_pending, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    pc->Add(pending_row, 0);
    d->Add(pcard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    m_history_button = make_button(describe, _L("Earlier models"), ButtonStyle::Regular);
    d->Add(m_history_button, 0, wxBOTTOM, FromDIP(NIALook::kGap));

    // Where the model comes from. Pictures: chosen files, listed with their size; nothing is read beyond the chosen
    // files, nothing sent before Generate.
    wxBoxSizer *sc    = nullptr;
    auto       *scard = NIALook::card(describe, _L("Make it from"), sc);
    m_source = new RadioGroup(scard, std::vector<wxString>{_L("A description"), _L("Pictures of the object (1 to 4)")}, wxVERTICAL);
    sc->Add(m_source, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    m_pictures_panel = new wxPanel(scard);
    m_pictures_panel->SetBackgroundColour(NIATheme::surface_raised(wxGetApp().dark_mode()));
    auto *pp = new wxBoxSizer(wxVERTICAL);
    pp->Add(text(m_pictures_panel, _L("Pictures of one object, the front view first. Meshy works best with a plain background and the whole object in view."),
                 Role::Note, inner),
            0, wxBOTTOM, FromDIP(NIALook::kGap));
    auto *pic_buttons = new wxBoxSizer(wxHORIZONTAL);
    m_add_pictures    = make_button(m_pictures_panel, _L("Add pictures"), ButtonStyle::Regular);
    m_clear_pictures  = make_button(m_pictures_panel, _L("Clear"), ButtonStyle::Regular);
    pic_buttons->Add(m_add_pictures, 0, wxRIGHT, FromDIP(NIALook::kGap));
    pic_buttons->Add(m_clear_pictures, 0);
    pp->Add(pic_buttons, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    m_pictures_list = text(m_pictures_panel, wxEmptyString, Role::Body, inner);
    pp->Add(m_pictures_list, 0);
    m_pictures_panel->SetSizer(pp);
    sc->Add(m_pictures_panel, 0, wxEXPAND);
    d->Add(scard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));

    // The description; shown for a description, not for pictures.
    auto *dcard    = NIALook::card(describe);
    auto *dc       = NIALook::body(dcard);
    m_prompt_card  = dcard;
    m_prompt_title = text(dcard, _L("Describe the model"), Role::Heading, inner);
    dc->Add(m_prompt_title, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    m_prompt = new wxTextCtrl(dcard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(inner), FromDIP(72)), wxTE_MULTILINE);
    NIALook::text_box(m_prompt);
    m_prompt->SetHint(_L("For example: a small owl figurine sitting on a book, simple shapes, flat base"));
    dc->Add(m_prompt, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kSmall));
    m_count = NIALook::text(dcard, wxEmptyString, Role::Note);
    dc->Add(m_count, 0, wxALIGN_RIGHT);
    d->Add(dcard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));

    // What it is made like: detail, colors and size.
    wxBoxSizer *oc    = nullptr;
    auto       *ocard = NIALook::card(describe, _L("Detail"), oc);
    // TRN Two choices of how much detail Meshy keeps; the number is a count of triangles.
    m_detail = new RadioGroup(ocard, std::vector<wxString>{_L("Full: the mesh as Meshy makes it"),
                                         format_wxstr(_L("Reduced: about %1% triangles, a smaller file"), "300,000")},
                              wxVERTICAL);
    oc->Add(m_detail, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    oc->Add(text(ocard, _L("Colors"), Role::Heading, inner), 0, wxTOP | wxBOTTOM, FromDIP(NIALook::kGap));
    // TRN Two choices: the shape alone, or the shape with Meshy's colours, which NIA paints with the loaded filaments.
    m_colours = new RadioGroup(ocard, std::vector<wxString>{_L("Shape only"),
                                          _L("With the model's colors (10 credits more): painted with your loaded filaments when it is imported")},
                               wxVERTICAL);
    oc->Add(m_colours, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    auto *size_row = new wxBoxSizer(wxHORIZONTAL);
    size_row->Add(text(ocard, _L("Longest side on the plate (mm)"), Role::Body, 360), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(NIALook::kGap));
    m_size = new SpinInput(ocard, "80", "", wxDefaultPosition, wxSize(FromDIP(90), -1), 0, 1, 500, 80);
    size_row->Add(m_size, 0, wxALIGN_CENTER_VERTICAL);
    oc->Add(size_row, 0);
    d->Add(ocard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));

    // The key, and what is wrong with the request.
    wxBoxSizer *kc    = nullptr;
    auto       *kcard = NIALook::card(describe, _L("Your Meshy key"), kc);
    m_key_note = text(kcard, _L("Looking for a Meshy key…"), Role::Body, inner);
    m_setup    = make_button(kcard, _L("Set up Meshy"), ButtonStyle::Regular);
    kc->Add(m_key_note, 0, wxBOTTOM, FromDIP(NIALook::kSmall));
    kc->Add(m_setup, 0);
    d->Add(kcard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    m_describe_error = text(describe, wxEmptyString, Role::Danger);
    d->Add(m_describe_error, 0, wxBOTTOM, FromDIP(NIALook::kSmall));
    describe->SetSizer(d);

    // --- Review -----------------------------------------------------------------------------------------------------
    auto *review = page(m_book);
    auto *r = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *rc    = nullptr;
    auto       *rcard = NIALook::card(review, _L("Before anything is sent"), rc);
    m_review_card     = rcard;
    m_summary = text(rcard, wxEmptyString, Role::Body, inner);
    rc->Add(m_summary, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    m_balance = text(rcard, wxEmptyString, Role::Body, inner);
    rc->Add(m_balance, 0);
    m_thumbs = new wxBoxSizer(wxHORIZONTAL);
    rc->Add(m_thumbs, 0, wxTOP, FromDIP(NIALook::kGap));
    r->Add(rcard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    wxBoxSizer *ec    = nullptr;
    auto       *ecard = NIALook::card(review, _L("Exactly what is sent, with your key:"), ec);
    m_body = new wxTextCtrl(ecard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(inner), FromDIP(120)), wxTE_MULTILINE | wxTE_READONLY);
    NIALook::text_box(m_body);
    ec->Add(m_body, 0, wxEXPAND);
    r->Add(ecard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    r->Add(text(review, _L("Nothing has been sent yet. Meshy keeps the task and its file for 3 days; NIA downloads the file as soon as it is ready."),
                Role::Note),
           0, wxBOTTOM, FromDIP(NIALook::kSmall));
    review->SetSizer(r);

    // --- Wait -------------------------------------------------------------------------------------------------------
    auto *wait = page(m_book);
    auto *w = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *wc    = nullptr;
    auto       *wcard = NIALook::card(wait, _L("Progress"), wc);
    m_phase = text(wcard, wxEmptyString, Role::Body, inner);
    wc->Add(m_phase, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    m_bar = new ProgressBar(wcard, wxID_ANY, 100, wxDefaultPosition, wxSize(FromDIP(inner), FromDIP(8)), true);
    wc->Add(m_bar, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    m_wait_note = text(wcard, wxEmptyString, Role::Note, inner);
    wc->Add(m_wait_note, 0);
    w->Add(wcard, 0, wxEXPAND);
    wait->SetSizer(w);

    // --- History ----------------------------------------------------------------------------------------------------
    auto *hist = page(m_book);
    auto *h    = new wxBoxSizer(wxVERTICAL);
    m_history_note = text(hist, _L("Models Meshy made for you, kept on this computer. Loading one again reads its file here: nothing is sent "
                                   "to Meshy and nothing is paid."),
                          Role::Note);
    h->Add(m_history_note, 0, wxBOTTOM, FromDIP(NIALook::kPad));
    m_history_rows = new wxPanel(hist);
    m_history_rows->SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    m_history_rows->SetSizer(new wxBoxSizer(wxVERTICAL));
    h->Add(m_history_rows, 0, wxEXPAND);
    hist->SetSizer(h);

    m_book->AddPage(describe, wxEmptyString);
    m_book->AddPage(review, wxEmptyString);
    m_book->AddPage(wait, wxEmptyString);
    m_book->AddPage(hist, wxEmptyString);

    // --- Imported -------------------------------------------------------------------------------------------------
    auto *imported = page(m_book);
    auto *im       = new wxBoxSizer(wxVERTICAL);
    m_imported_note = text(imported, wxEmptyString);
    im->Add(m_imported_note, 0, wxBOTTOM, FromDIP(NIALook::kSmall));
    imported->SetSizer(im);
    m_book->AddPage(imported, wxEmptyString);
    sizer->Add(m_book, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

    // The buttons of every page, in one row that is always on screen; show_page() shows those of the page.
    auto *buttons = new wxBoxSizer(wxHORIZONTAL);
    m_back        = make_button(this, _L("Back"), ButtonStyle::Regular);
    m_again       = make_button(this, _L("Back"), ButtonStyle::Regular);
    m_stop_button = make_button(this, _L("Stop"), ButtonStyle::Regular);
    m_close       = make_button(this, _L("Close"), ButtonStyle::Regular);
    m_review      = make_button(this, _L("Review"), ButtonStyle::Confirm);
    m_generate    = make_button(this, _L("Generate"), ButtonStyle::Confirm);
    m_autopaint   = make_button(this, _L("Auto-paint it"), ButtonStyle::Confirm);
    for (::Button *b : {m_back, m_again, m_stop_button})
        buttons->Add(b, 0, wxRIGHT, FromDIP(8));
    buttons->AddStretchSpacer();
    buttons->Add(m_close, 0, wxLEFT, FromDIP(8));
    buttons->Add(m_review, 0, wxLEFT, FromDIP(8));
    buttons->Add(m_generate, 0, wxLEFT, FromDIP(8));
    buttons->Add(m_autopaint, 0, wxLEFT, FromDIP(8));
    sizer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(16));

    // --- Behaviour --------------------------------------------------------------------------------------------------
    m_prompt->Bind(wxEVT_TEXT, [this](wxCommandEvent &e) {
        update_count();
        e.Skip();
    });
    m_review->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { show_review(); });
    m_source->Bind(wxEVT_COMMAND_RADIOBOX_SELECTED, [this](wxCommandEvent &e) {
        show_source();
        e.Skip();
    });
    m_add_pictures->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { add_pictures(); });
    m_clear_pictures->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        m_pictures.clear();
        show_source();
    });
    m_back->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { show_describe(); });
    m_again->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { show_describe(); });
    m_history_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { show_history(); });
    m_generate->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { generate(); });
    m_stop_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_stop(); });
    m_close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { Close(); });
    m_autopaint->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        const size_t      id   = m_imported_id;
        const std::string hint = m_imported_hint;
        EndModal(wxID_OK);
        // After the window is gone: the tool opens beside the plate on the new object, at its first step. The object is
        // found by its id (the project may have changed); if the tool cannot open on it, the user is told how to.
        wxGetApp().CallAfter([id, hint]() {
            Plater *plater = wxGetApp().plater();
            if (plater == nullptr || wxGetApp().is_closing())
                return;
            const auto &objects = plater->model().objects;
            const auto  it      = std::find_if(objects.begin(), objects.end(), [id](const ModelObject *o) { return o->id().id == id; });
            if (it == objects.end() || !run_semantic_paint_on(size_t(it - objects.begin()), hint))
                show_info(wxGetApp().mainframe, _L("AI auto-paint could not be opened on the new model. Select it and choose AI auto-paint "
                                                  "with the painting tools."),
                          _L("Auto-paint it"));
        });
    });
    m_setup->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        wxGetApp().open_preferences(PreferencesTab::AI, "meshy_key");
        update_key_note();
    });
    m_fetch->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        // A remembered task belongs to the Meshy address it was asked of.
        const std::string base = wxGetApp().app_config->get(kSection, "pending_base");
        if (!base.empty() && base != Meshy::api_base()) {
            say(m_describe_error, format_wxstr(_L("This model was asked of another Meshy address (%1%). Set that address back, or forget it here."),
                                                    from_u8(base)));
            relayout();
            return;
        }
        const std::string id = pending_id();
        if (id.empty()) {
            look_for_task();
            return;
        }
        m_size_mm = pending_size();
        m_task    = Meshy::Task{};
        m_task.id = id;
        show_page(Wait);
        follow(id);
    });
    m_forget->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        forget();
        show_describe();
    });
    // Closing the window while Meshy works stops the waiting here, not the task: it stays remembered, to be fetched later.
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent &e) {
        m_stop->store(true);
        e.Skip();
    });

    Meshy::refresh_api_base(); // the address is read here, on the main thread, never by the workers
    update_count();
    show_source();
    show_describe();
    size_book();
    SetSizerAndFit(sizer);
    fit_to_screen();
    CenterOnParent();
    keep_on_screen();
    // GTK3 replays the sizer fit when the window is first shown, which undoes a cap set before; so it is set again then.
    Bind(wxEVT_SHOW, [this](wxShowEvent &e) {
        if (e.IsShown() && !m_fitted) {
            m_fitted = true;
            CallAfter([this]() {
                fit_to_screen();
                keep_on_screen();
            });
        }
        e.Skip();
    });
    wxGetApp().UpdateDlgDarkUI(this);
    apply_theme();
}

void MeshyDialog::apply_theme()
{
    const bool dark = wxGetApp().dark_mode();
    // The book is not one of the look's containers: its colour is set here, for the pages to take.
    m_book->SetBackgroundColour(NIATheme::surface(dark));
    NIALook::retheme(this);
    const wxColour raised = NIATheme::surface_raised(dark);
    for (RadioGroup *group : {m_source, m_detail, m_colours})
        colour_radio(group, dark);
    m_size->SetBackgroundColour(raised);
    m_bar->SetProgressBackgroundColour(NIATheme::surface_sunken(dark));
    m_bar->SetProgressForedColour(NIATheme::accent(dark));
    m_bar->Refresh();
}

void MeshyDialog::size_book()
{
    // A scrolled page asks for almost no room by itself, so the book is given the size its largest page's content needs;
    // fit_to_screen() then keeps the dialog within the screen, and a page that does not fit scrolls.
    // Width: the widest page. Height: the describe page, which holds the most; a page that needs more scrolls.
    wxSize most(0, 0);
    for (size_t i = 0; i < m_book->GetPageCount(); ++i)
        if (wxSizer *s = m_book->GetPage(i)->GetSizer())
            most.x = std::max(most.x, s->GetMinSize().x);
    if (wxSizer *s = m_book->GetPage(Describe)->GetSizer())
        most.y = s->GetMinSize().y;
    m_book->SetMinSize(most);
}

void MeshyDialog::fit_to_screen()
{
    // No taller than the screen's work area, title bar included: the pages scroll instead, and the button row stays visible.
    const int    display = wxDisplay::GetFromWindow(this);
    const wxRect area    = wxDisplay(display == wxNOT_FOUND ? 0u : unsigned(display)).GetClientArea();
    const int    most    = area.GetHeight() - FromDIP(64);
    const int    asked   = GetSize().GetHeight();
    if (most > FromDIP(200) && asked > most) {
        // The page area gives up the excess (its pages scroll).
        const int over = asked - most;
        m_book->SetMinSize(wxSize(m_book->GetMinSize().GetWidth(), std::max(FromDIP(120), m_book->GetMinSize().GetHeight() - over)));
        GetSizer()->SetSizeHints(this);
        if (GetSize().GetHeight() > most) {
            SetMinSize(wxSize(GetMinSize().GetWidth(), most));
            SetSize(GetSize().GetWidth(), most);
        }
        Layout();
    }
    BOOST_LOG_TRIVIAL(info) << "meshy dialog: work area " << area.GetWidth() << "x" << area.GetHeight() << ", asked " << asked
                            << ", now " << GetSize().GetHeight();
}

void MeshyDialog::keep_on_screen()
{
    const int    display = wxDisplay::GetFromWindow(this);
    const wxRect area    = wxDisplay(display == wxNOT_FOUND ? 0u : unsigned(display)).GetClientArea();
    const wxRect r       = GetScreenRect();
    if (r.GetBottom() > area.GetBottom() || r.GetTop() < area.GetTop())
        Move(r.GetX(), std::max(area.GetTop(), area.GetBottom() - r.GetHeight() - FromDIP(32)));
}

void MeshyDialog::show_page(Page p)
{
    m_book->SetSelection(p);
    m_review->Show(p == Describe);
    m_back->Show(p == Review);
    m_generate->Show(p == Review);
    m_close->Show(p == Wait || p == Imported);
    m_autopaint->Show(p == Imported);
    if (p != Wait) {
        m_stop_button->Show(false);
        m_again->Show(p == History);
    }
    relayout();
}

MeshyDialog::~MeshyDialog()
{
    m_stop->store(true);
    m_alive->store(false);
}

std::string MeshyDialog::pending_id() { return wxGetApp().app_config->get(kSection, "pending_task"); }

bool MeshyDialog::pending() { return !pending_id().empty() || !wxGetApp().app_config->get(kSection, "pending_sent").empty(); }

void MeshyDialog::remember_sent(const std::string &prompt, int size_mm, Meshy::Kind kind, bool colours)
{
    // Written before the request goes out: if NIA stops between Meshy taking the task and its number arriving, the task can
    // still be found in the user's Meshy account by its description and time, so it is never paid for twice.
    AppConfig *c = wxGetApp().app_config;
    const long long now = (long long) std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    c->set(kSection, "pending_task", std::string());
    c->set(kSection, "pending_sent", std::to_string(now));
    c->set(kSection, "pending_prompt", prompt);
    c->set(kSection, "pending_size", std::to_string(size_mm));
    c->set(kSection, "pending_base", Meshy::api_base());
    c->set(kSection, "pending_kind", Meshy::task_type(kind));
    c->set(kSection, "pending_colours", colours ? "1" : "");
    c->save();
}

void MeshyDialog::remember_id(const std::string &id)
{
    AppConfig *c = wxGetApp().app_config;
    c->set(kSection, "pending_task", id);
    c->save();
}

void MeshyDialog::forget()
{
    AppConfig *c = wxGetApp().app_config;
    for (const char *k : {"pending_task", "pending_sent", "pending_prompt", "pending_size", "pending_base", "pending_kind", "pending_colours"})
        c->erase(kSection, k);
    c->save();
}

int MeshyDialog::pending_size()
{
    const int mm = atoi(wxGetApp().app_config->get(kSection, "pending_size").c_str());
    return mm >= 1 && mm <= 500 ? mm : 80;
}

void MeshyDialog::look_for_task()
{
    // The request went out but Meshy's task number never arrived: the task in the user's account with the same description
    // and model, made from 2 minutes before to 10 minutes after the request was sent, the nearest to that time
    // (Meshy::match_sent_task). Meshy returns a task's input as it was sent, and its time in Unix milliseconds.
    const std::string prompt = wxGetApp().app_config->get(kSection, "pending_prompt");
    const long long   sent   = atoll(wxGetApp().app_config->get(kSection, "pending_sent").c_str());
    if (prompt.empty() || sent <= 0) {
        say(m_describe_error, _L("NIA's record of this request is incomplete, so it cannot be looked for. Forget it here, or check your account on meshy.ai."));
        relayout();
        return;
    }
    say(m_describe_error, _L("Looking in your Meshy account…"));
    relayout();
    auto              alive = m_alive;
    const std::string own   = Meshy::own_key();
    const std::string type  = wxGetApp().app_config->get(kSection, "pending_kind");
    const Meshy::Kind kind  = type == Meshy::task_type(Meshy::Kind::Image)      ? Meshy::Kind::Image :
                              type == Meshy::task_type(Meshy::Kind::MultiImage) ? Meshy::Kind::MultiImage : Meshy::Kind::Text;
    std::thread([this, alive, prompt, sent, own, kind]() {
        std::vector<Meshy::Recent> tasks;
        std::string                error;
        const bool                 ok      = Meshy::recent(Meshy::key_for(own), sent - 120000, tasks, error, kind);
        int                        matches = 0;
        const bool                 text    = kind == Meshy::Kind::Text;
        const std::string          found   = ok ? Meshy::match_sent_task(tasks, prompt, sent, &matches, text) : std::string();
        if (matches > 1)
            BOOST_LOG_TRIVIAL(info) << "meshy: " << matches << " tasks match the request" << (text ? "; the nearest to its time is taken" : "; none is taken");
        // A picture request is matched by model and time only (Meshy gives back a link to its own copy of a picture), so
        // with more than one candidate NIA cannot tell which is the user's and takes none.
        const bool unsure = !text && matches > 1;
        wxGetApp().CallAfter([this, alive, ok, error, found, unsure, text, matches]() {
            if (unsure) {
                if (!alive->load())
                    return;
                say(m_describe_error, format_wxstr(_L_PLURAL("%1% model from pictures was made in your Meshy account around that time, so NIA "
                                                             "cannot tell which one is this. Fetch it from meshy.ai, then forget it here.",
                                                             "%1% models from pictures were made in your Meshy account around that time, so NIA "
                                                             "cannot tell which one is this. Fetch it from meshy.ai, then forget it here.",
                                                             matches), matches));
                relayout();
                return;
            }
            if (!found.empty())
                remember_id(found);
            if (!alive->load())
                return;
            if (!ok) {
                say(m_describe_error, from_u8(error));
                relayout();
                return;
            }
            if (found.empty()) {
                say(m_describe_error, text ? _L("No task with this description, made since it was sent, is in your Meshy account. Forget it here, "
                                                "or check your account on meshy.ai.") :
                                             _L("No model from pictures, made since they were sent, is in your Meshy account. Forget it here, "
                                                "or check your account on meshy.ai."));
                relayout();
                return;
            }
            m_size_mm = pending_size();
            m_task    = Meshy::Task{};
            m_task.id = found;
            show_page(Wait);
            follow(found);
        });
    }).detach();
}

void MeshyDialog::fit_lines(::Label *label)
{
    // The height of the wrapped lines, measured with the label's font: after a re-wrap GTK's best size still gave the
    // earlier line count (the cost line's wrap was cut off on the review page). Measuring only, nothing is drawn.
    wxClientDC dc(label);
    dc.SetFont(label->GetFont());
    const wxSize text = dc.GetMultiLineTextExtent(label->GetLabel());
    // At the width it was made for: the text on a card is narrower than the page.
    const int width = label->GetMinSize().GetWidth() > 0 ? label->GetMinSize().GetWidth() : FromDIP(560);
    label->SetMinSize(wxSize(width, text.GetHeight() + FromDIP(2)));
}

void MeshyDialog::say(::Label *label, const wxString &text)
{
    label->SetLabel(text);
    label->Wrap(label->GetMinSize().GetWidth() > 0 ? label->GetMinSize().GetWidth() : FromDIP(560));
    fit_lines(label);
}

void MeshyDialog::relayout()
{
    wxWindow *page = m_book->GetCurrentPage();
    page->Layout();
    if (auto *scrolled = dynamic_cast<wxScrolledWindow *>(page))
        scrolled->FitInside();
    Layout();
    Refresh();
}

void MeshyDialog::update_count()
{
    const std::string p     = into_u8(m_prompt->GetValue());
    const size_t      chars = size_t(std::count_if(p.begin(), p.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; }));
    // TRN %1% characters typed of the %2% that Meshy takes.
    m_count->SetLabel(format_wxstr(_L("%1% of %2% characters"), chars, Meshy::kPromptMax));
    NIALook::set_role(m_count, chars > size_t(Meshy::kPromptMax) ? NIALook::Role::Danger : NIALook::Role::Note);
    m_count->GetParent()->Layout();
}

void MeshyDialog::update_key_note()
{
    say(m_key_note, _L("Looking for a Meshy key…"));
    auto       alive = m_alive;
    const bool own   = !Meshy::own_key().empty(); // the keychain is read on the main thread; only secret-tool runs below
    std::thread([this, alive, own]() {
        const bool earlier = !own && !Meshy::earlier_app_key().empty();
        wxGetApp().CallAfter([this, alive, own, earlier]() {
            if (!alive->load())
                return;
            say(m_key_note, own     ? _L("A Meshy key is set up.") :
                                 earlier ? _L("Using the Meshy key that the earlier Nozzle It All app saved in the system keychain.") :
                                           _L("No Meshy key is saved yet. Meshy's API needs a paid Meshy plan; enter your key under Preferences, AI services."));
            m_setup->Show(!own && !earlier);
            m_review->Enable(own || earlier);
            relayout();
        });
    }).detach();
}

void MeshyDialog::show_describe()
{
    const std::string id     = pending_id();
    const bool        any    = pending();
    const std::string prompt = wxGetApp().app_config->get(kSection, "pending_prompt");
    if (!id.empty())
        // TRN %1% is the description sent to Meshy; %2% the number Meshy gave the task.
        say(m_pending, format_wxstr(_L("A model asked for earlier has not been fetched yet: \"%1%\" (Meshy task %2%). It is paid for. "
                                            "Fetch it, or forget it here (it stays in your Meshy account for 3 days)."),
                                         from_u8(prompt), from_u8(id)));
    else if (any)
        // TRN %1% is the description sent to Meshy.
        say(m_pending, format_wxstr(_L("A model was asked for earlier (\"%1%\"), but Meshy's answer with its task number did not arrive, so it may be "
                                            "paid for. Look for it in your Meshy account, or forget it here."),
                                         from_u8(prompt)));
    if (any) {
        m_fetch->SetLabel(id.empty() ? _L("Look for it") : _L("Fetch it"));
    }
    m_pending_card->Show(any);
    m_pending->Show(any);
    m_fetch->Show(any);
    m_forget->Show(any);
    const size_t earlier = Meshy::history(history_dir()).size();
    // TRN The button that lists the models Meshy made earlier; %1% is how many there are.
    m_history_button->SetLabel(format_wxstr(_L("Earlier models (%1%)"), earlier));
    m_history_button->Show(earlier > 0);
    say(m_describe_error, wxEmptyString);
    show_page(Describe);
    update_key_note();
    relayout();
}

void MeshyDialog::show_review()
{
    const bool pictures = m_source->GetSelection() == 1;
    m_request.prompt    = pictures ? std::string() : into_u8(m_prompt->GetValue());
    m_request.pictures  = pictures ? m_pictures : std::vector<Meshy::Picture>();
    m_request.detail    = m_detail->GetSelection() == 1 ? Meshy::Detail::Reduced : Meshy::Detail::Full;
    m_request.colours   = m_colours->GetSelection() == 1;
    m_size_mm           = std::clamp(m_size->GetValue(), 1, 500);
    if (pictures && m_pictures.empty()) {
        say(m_describe_error, _L("Add one to four pictures first."));
        relayout();
        return;
    }
    if (const std::string problem = pictures ? std::string() : Meshy::prompt_problem(m_request.prompt); !problem.empty()) {
        say(m_describe_error, from_u8(problem));
        relayout();
        return;
    }
    if (pending()) {
        say(m_describe_error, _L("Fetch or forget the model asked for earlier first."));
        relayout();
        return;
    }
    // TRN %1% is a host name, %2% a model name, %3% a number of credits, %4% a date.
    if (m_request.colours)
        // TRN %1% is a host name, %2% a model name, %3% a number of credits, %4% a date.
        say(m_summary, format_wxstr(_L("Goes to: Meshy (%1%)\nModel: %2%, with its colors (Meshy 7 texture), as a GLB file. When it is "
                                       "imported you choose how many colors and which loaded filament prints each.\n"
                                       "Cost: %3% Meshy credits, from Meshy's price list as read on %4%. A failed task is refunded."),
                                    from_u8(Meshy::api_base()), Meshy::kModelName, Meshy::estimated_credits(m_request), Meshy::kPriceRead));
    else
        say(m_summary, format_wxstr(_L("Goes to: Meshy (%1%)\nModel: %2%, shape only (no texture), as an STL file\n"
                                       "Cost: %3% Meshy credits, from Meshy's price list as read on %4%. A failed task is refunded."),
                                    from_u8(Meshy::api_base()), Meshy::kModelName, Meshy::estimated_credits(m_request), Meshy::kPriceRead));
    m_body->ChangeValue(from_u8(Meshy::request_body(m_request, true)));
    show_thumbnails();
    say(m_balance, _L("Your balance: asking Meshy…"));
    m_generate->Enable(true);
    show_page(Review);
    relayout();
    // The balance call is free and sends only the key.
    auto              alive = m_alive;
    const std::string own   = Meshy::own_key();
    std::thread([this, alive, own]() {
        int         credits = 0;
        unsigned    status  = 0;
        std::string error;
        const bool  ok = Meshy::balance(Meshy::key_for(own), credits, error, &status);
        wxGetApp().CallAfter([this, alive, ok, credits, error, status]() {
            if (!alive->load() || m_book->GetSelection() != Review)
                return;
            // A key Meshy refuses cannot make a model: Generate stays off until the key is changed.
            if (status == 401)
                m_generate->Enable(false);
            say(m_balance, ok ? format_wxstr(_L("Your balance: %1% credits."), credits) :
                                     format_wxstr(_L("Your balance could not be read: %1%"), from_u8(error)));
            relayout();
        });
    }).detach();
}

void MeshyDialog::generate()
{
    m_generate->Enable(false);
    // A flag of its own for this run: a thread of an earlier run keeps the stop it was given.
    m_stop = std::make_shared<std::atomic<bool>>(false);
    m_task = Meshy::Task{};
    show_page(Wait);
    say(m_phase, _L("Sending the description to Meshy…"));
    say(m_wait_note, wxEmptyString);
    m_bar->SetProgress(0);
    m_bar->Show(true);
    m_stop_button->Show(true);
    m_again->Show(false);
    m_running = true;
    relayout();
    const Meshy::Request request = m_request;
    remember_sent(request.kind() == Meshy::Kind::Text ? request.prompt : pictures_label(request.pictures), m_size_mm, request.kind(),
                  request.colours);
    auto              alive = m_alive, stop = m_stop;
    const std::string own   = Meshy::own_key();
    std::thread([this, alive, stop, request, own]() {
        Meshy::Task task;
        int         wait   = 5;
        unsigned    status = 0;
        std::string error;
        const bool  ok = Meshy::create(request, Meshy::key_for(own), task, wait, error, stop.get(), &status);
        if (ok)
            BOOST_LOG_TRIVIAL(info) << "meshy: task " << task.id << " created";
        wxGetApp().CallAfter([this, alive, ok, task, error, status]() {
            // Paid for: its number is kept even if this window is gone. A refusal by Meshy made no task; with no answer
            // at all Meshy may have taken it, so the record of the request stays, to be looked for.
            // Only a refusal (a 4xx answer other than a timeout) says no task was made. A gateway error (5xx), an answer that
            // could not be read, or no answer at all may be after Meshy took the paid request: the record of it stays.
            const bool refused = status >= 400 && status < 500 && status != 408;
            if (ok)
                remember_id(task.id);
            else if (refused)
                forget();
            if (!alive->load())
                return;
            if (!ok) {
                on_failed(refused ? from_u8(error) :
                                    from_u8(error) + " " + _L("Meshy may have taken the request: open this window again to look for it."));
                return;
            }
            m_task = task;
            follow(task.id);
        });
    }).detach();
}

void MeshyDialog::follow(const std::string &id)
{
    m_running = true;
    // A flag of its own for this run (an earlier one may still be ending after a stop, or after the 409 path below
    // follows again): a thread keeps the stop it was given.
    m_stop = std::make_shared<std::atomic<bool>>(false);
    m_stop_button->Show(true);
    m_again->Show(false);
    say(m_phase, _L("Asking Meshy how far it is…"));
    m_bar->Show(true);
    relayout();
    auto              alive = m_alive, stop = m_stop;
    const std::string own   = Meshy::own_key();
    // The file asked for: a GLB with the model's colours, else an STL. Kept with the pending task, so a task fetched
    // after NIA was closed is read the same way.
    const bool coloured = wxGetApp().app_config->get(kSection, "pending_colours") == "1";
    const std::string history_dir_path = history_dir(); // data_dir() read here, on the main thread
    std::thread([this, alive, stop, id, own, coloured, history_dir_path]() {
        const std::string key  = Meshy::key_for(own);
        int               wait = 1;
        // A look that failed (a dropped connection, a busy answer) is tried again a few times before the wait is given up:
        // the task is paid for and goes on at Meshy whatever happens here.
        int failed_looks = 0;
        constexpr int MAX_FAILED_LOOKS = 4;
        for (;;) {
            if (!wait_seconds(wait, stop))
                return;
            Meshy::Task task;
            std::string error;
            if (!Meshy::read(id, key, task, wait, error, stop.get())) {
                if (stop->load())
                    return;
                if (++failed_looks <= MAX_FAILED_LOOKS) {
                    wait = 5 * (1 << (failed_looks - 1)); // 5, 10, 20, 40 seconds
                    continue;
                }
                wxGetApp().CallAfter([this, alive, error]() {
                    if (alive->load())
                        on_failed(from_u8(error));
                });
                return;
            }
            failed_looks = 0;
            // A look already under way when the user stopped waiting must not put "making the model" back on the page.
            wxGetApp().CallAfter([this, alive, stop, task]() {
                if (alive->load() && !stop->load())
                    on_task(task);
            });
            if (task.status == Meshy::Status::Pending || task.status == Meshy::Status::InProgress)
                continue;
            if (task.status != Meshy::Status::Succeeded)
                return; // on_task says why
            if ((coloured ? task.glb_url : task.stl_url).empty()) {
                wxGetApp().CallAfter([this, alive]() {
                    if (alive->load())
                        on_failed(_L("Meshy finished but gave no model file."));
                });
                return;
            }
            const fs::path dir = fs::path(history_dir_path);
            boost::system::error_code ec;
            fs::create_directories(dir, ec);
            const std::string path = (dir / (id + (coloured ? ".glb" : ".stl"))).string();
            std::string       derr;
            const bool        ok = Meshy::download(coloured ? task.glb_url : task.stl_url, path, derr, stop.get());
            if (stop->load())
                return;
            wxGetApp().CallAfter([this, alive, ok, path, derr]() {
                if (!alive->load())
                    return;
                if (ok)
                    finish(path);
                else
                    on_failed(from_u8(derr));
            });
            return;
        }
    }).detach();
}

void MeshyDialog::on_task(const Meshy::Task &task)
{
    m_task = task;
    switch (task.status) {
    case Meshy::Status::Pending:
        say(m_phase, task.queue > 0 ? format_wxstr(_L("Waiting in Meshy's queue: %1% ahead."), task.queue - 1) : _L("Waiting in Meshy's queue."));
        say(m_wait_note, _L("Stop now and Meshy deletes the task and refunds it."));
        break;
    case Meshy::Status::InProgress:
        say(m_phase, _L("Meshy is making the model."));
        say(m_wait_note, _L("Meshy cannot stop a model it has started. It usually takes one to three minutes."));
        break;
    case Meshy::Status::Succeeded:
        say(m_phase, _L("Meshy has made the model. Downloading it…"));
        say(m_wait_note, task.credits >= 0 ? format_wxstr(_L("Meshy charged %1% credits."), task.credits) : wxString());
        break;
    case Meshy::Status::Failed: {
        // What to change depends on what the model was asked from: words, or pictures.
        const std::string kind     = wxGetApp().app_config->get(kSection, "pending_kind");
        const bool        pictures = kind == Meshy::task_type(Meshy::Kind::Image) || kind == Meshy::task_type(Meshy::Kind::MultiImage);
        forget();
        on_failed(pictures ? _L("Meshy could not make this model. It refunds a failed task. Try other pictures.") :
                             _L("Meshy could not make this model. It refunds a failed task. Try other words."));
        return;
    }
    default:
        forget();
        on_failed(_L("Meshy ended the task without a model."));
        return;
    }
    m_bar->SetProgress(task.status == Meshy::Status::Pending ? 0 : task.progress);
    relayout();
}

void MeshyDialog::on_failed(const wxString &why)
{
    if (m_asking) {
        m_held_failure = why;
        return;
    }
    m_running = false;
    if (m_book->GetSelection() != Wait)
        show_page(Wait);
    say(m_phase, _L("No model was made."));
    m_bar->Show(false);
    say(m_wait_note, why);
    m_stop_button->Show(false);
    m_again->Show(true);
    relayout();
}

void MeshyDialog::on_stop()
{
    if (!m_running)
        return;
    const std::string id = m_task.id;
    if (m_task.status == Meshy::Status::InProgress || m_task.status == Meshy::Status::Succeeded) {
        // While the question is open the task may finish or fail; that waits for the answer (finish() and on_failed()
        // hold it). A finished model is imported whatever the answer: it is paid for and already here.
        m_asking       = true;
        const bool yes = MessageDialog(this,
                                       _L("Meshy cannot stop a model it has started, so its credits are used. Stop waiting here? "
                                          "NIA remembers the task: open this window again within 3 days to fetch the model."),
                                       _L("Generate a model with Meshy"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION)
                             .ShowModal() == wxID_YES;
        m_asking = false;
        if (!m_held_path.empty()) {
            const std::string path = m_held_path;
            m_held_path.clear();
            finish(path);
            return;
        }
        if (!m_held_failure.empty()) {
            const wxString why = m_held_failure;
            m_held_failure.clear();
            on_failed(why);
            return;
        }
        if (!yes || !m_running)
            return;
        m_stop->store(true);
        m_running = false;
        say(m_phase, _L("Stopped waiting. The model is remembered and can be fetched later."));
        say(m_wait_note, wxEmptyString);
        m_stop_button->Show(false);
        relayout();
        return;
    }
    // Still queued, or not yet taken: Meshy deletes a queued task and refunds it.
    m_stop->store(true);
    m_running = false;
    m_stop_button->Show(false);
    say(m_phase, _L("Stopping…"));
    relayout();
    if (id.empty()) {
        on_failed(_L("Stopped before Meshy took the task."));
        return;
    }
    auto              alive = m_alive;
    const std::string own   = Meshy::own_key();
    std::thread([this, alive, id, own]() {
        std::string error;
        unsigned    status = 0;
        const bool  ok = Meshy::remove(id, Meshy::key_for(own), error, &status);
        wxGetApp().CallAfter([this, alive, ok, error, status, id]() {
            if (ok)
                forget();
            if (!alive->load())
                return;
            if (status == 409) {
                // Meshy started the task between the last look and the stop: it cannot be stopped now, so it is followed.
                say(m_wait_note, _L("Meshy had already started this model, so it cannot be stopped. NIA keeps waiting for it."));
                follow(id);
                return;
            }
            on_failed(ok ? _L("Stopped. Meshy deleted the task and refunds it.") :
                           format_wxstr(_L("Meshy did not delete the task: %1% It is remembered, so it can be fetched later."), from_u8(error)));
        });
    }).detach();
}

void MeshyDialog::finish(const std::string &path)
{
    if (m_asking) {
        m_held_path = path;
        return;
    }
    m_running = false;
    const std::string prompt  = m_request.prompt.empty() ? wxGetApp().app_config->get(kSection, "pending_prompt") : m_request.prompt;
    const std::string id      = m_task.id;
    const int         credits = m_task.credits;
    const int         size    = m_size_mm;
    // The history: what was asked, when and what it cost, beside the file, so it can be loaded again without a request.
    {
        AppConfig        *c = wxGetApp().app_config;
        Meshy::HistoryEntry e;
        e.task     = id;
        e.kind     = c->get(kSection, "pending_kind");
        e.asked    = prompt;
        e.model    = Meshy::kModel;
        e.file     = fs::path(path).filename().string();
        e.size_mm  = size;
        e.colours  = c->get(kSection, "pending_colours") == "1";
        e.credits  = credits;
        e.sent     = atoll(c->get(kSection, "pending_sent").c_str()) / 1000; // kept in milliseconds while pending
        e.fetched  = (long long) std::time(nullptr);
        std::string error;
        if (!Meshy::save_history(history_dir(), e, error))
            BOOST_LOG_TRIVIAL(warning) << "meshy: task " << id << " not added to the history: " << error;
    }
    const bool        coloured = wxGetApp().app_config->get(kSection, "pending_colours") == "1";
    const bool        words    = wxGetApp().app_config->get(kSection, "pending_kind") == Meshy::task_type(Meshy::Kind::Text);
    const int         idx      = import_model(path, prompt, id, Meshy::kModel, credits, size, true);
    show_imported(idx, coloured, words ? prompt : std::string());
}

void MeshyDialog::show_imported(int object_idx, bool coloured, const std::string &hint)
{
    if (object_idx < 0) {
        on_failed(_L("The model could not be imported. It is kept on this computer: load it from Earlier models."));
        return;
    }
    if (coloured) { // painted with the loaded filaments on import
        EndModal(wxID_OK);
        return;
    }
    Plater *plater  = wxGetApp().plater();
    m_imported_id   = plater != nullptr && size_t(object_idx) < plater->model().objects.size() ? plater->model().objects[object_idx]->id().id : 0;
    m_imported_hint = hint;
    const std::string name = plater != nullptr && size_t(object_idx) < plater->model().objects.size() ? plater->model().objects[object_idx]->name : std::string();
    // TRN %1% is the new object's name.
    say(m_imported_note, format_wxstr(_L("The model is on the plate as \"%1%\". AI auto-paint can color it with your loaded filaments: it "
                                         "opens with the description filled in, and you choose what is sent before anything goes to "
                                         "your AI service. No Meshy credits are used."),
                                      from_u8(name)));
    show_page(Imported);
}

std::string MeshyDialog::history_dir() { return (fs::path(data_dir()) / "nia" / "meshy").string(); }

int MeshyDialog::import_model(const std::string &path, const std::string &asked, const std::string &id, const std::string &model_name,
                               int credits, int size, bool forget_task)
{
    // The normal import, then the shape scaled to the size asked for and named for what was asked.
    {
        Plater *plater = wxGetApp().plater();
        if (plater == nullptr || wxGetApp().is_closing())
            return -1;
        // The units are known (the object is scaled to the size asked for below): no question about meters or inches. A
        // file with the model's colours goes through the texture import, where its colours are matched to the filaments.
        const std::vector<size_t> added = plater->load_files({fs::path(path)}, LoadStrategy::LoadModel | LoadStrategy::KnownUnits | LoadStrategy::LoadedFilamentsOnly);
        if (added.empty())
            return -1; // the task stays remembered, so the paid model can be fetched again
        if (forget_task && pending_id() == id)
            forget();
        Model &model = plater->model();
        {
            Plater::TakeSnapshot snapshot(plater, "Scale generated model");
            for (size_t idx : added) {
                if (idx >= model.objects.size())
                    continue;
                ModelObject *mo = model.objects[idx];
                if (size > 0) {
                    const double side = mo->instance_bounding_box(0).size().maxCoeff();
                    if (side > 1e-6)
                        for (ModelInstance *inst : mo->instances)
                            inst->set_scaling_factor(inst->get_scaling_factor() * (double(size) / side));
                }
                std::string name = asked.empty() ? "task " + id : asked.substr(0, 40);
                if (asked.size() > 40)
                    name += "...";
                mo->name = "Meshy: " + name;
                mo->ensure_on_bed();
                plater->changed_object(int(idx));
            }
        }
        if (model.model_info == nullptr)
            model.model_info = std::make_shared<ModelInfo>();
        model.model_info->metadata_items["NozzleItAll:Meshy:" + id] =
            "Generated by Meshy (" + (model_name.empty() ? std::string("model not recorded") : model_name) + ")" +
            (asked.empty() ? std::string() : " from: " + asked) + (credits >= 0 ? "; " + std::to_string(credits) + " credits" : "");
        plater->set_plater_dirty(true);
        if (NotificationManager *n = plater->get_notification_manager())
            n->push_notification(NotificationType::CustomNotification, NotificationManager::NotificationLevel::WarningNotificationLevel,
                                 _u8L("Generated by Meshy. Its dimensions are not verified: measure it before printing anything that must fit."));
        BOOST_LOG_TRIVIAL(info) << "meshy: model of task " << id << (forget_task ? " imported" : " loaded again from the history");
        return added.empty() ? -1 : int(added.front());
    }
}

void MeshyDialog::show_history()
{
    const std::vector<Meshy::HistoryEntry> entries = Meshy::history(history_dir());
    m_history_rows->DestroyChildren();
    wxSizer *rows = m_history_rows->GetSizer();
    rows->Clear(false);
    // The width of the words of a model: the page's, less the card's padding and the two buttons.
    const int wrap_dip = 560 - 222;
    for (const Meshy::HistoryEntry &e : entries) {
        wxString what;
        if (!e.recorded)
            // TRN %1% is the number Meshy gave the task.
            what = format_wxstr(_L("Made before NIA kept a history of Meshy models (task %1%)."), from_u8(e.task));
        else if (e.kind == Meshy::task_type(Meshy::Kind::Text))
            what = "\"" + from_u8(e.asked) + "\"";
        else
            // TRN %1% names the pictures that were sent, for example "front (3 pictures)".
            what = format_wxstr(_L("From pictures: %1%"), from_u8(e.asked));
        wxString about;
        if (e.fetched > 0)
            // TRN %1% is a date and time. "File saved" for a model without a record: the file's own time, not the fetch.
            about += format_wxstr(e.recorded ? _L("Fetched %1%.") : _L("File saved %1%."), wxDateTime(time_t(e.fetched)).Format("%Y-%m-%d %H:%M")) + " ";
        about += e.colours ? _L("With the model's colors.") : _L("Shape only.");
        if (e.credits >= 0)
            about += " " + format_wxstr(_L_PLURAL("Meshy charged %1% credit.", "Meshy charged %1% credits.", e.credits), e.credits);
        if (e.size_mm > 0)
            // TRN %1% is the size asked for, in millimetres.
            about += " " + format_wxstr(_L("Asked for %1% mm."), e.size_mm);
        // A card for each model: what it was asked for, what is known of it, and what can be done with it.
        auto *mcard = NIALook::card(m_history_rows);
        auto *mc    = NIALook::body(mcard);
        auto *label = NIALook::text(mcard, what, NIALook::Role::Body, wrap_dip);
        fit_lines(label);
        auto *detail = NIALook::text(mcard, about, NIALook::Role::Note, wrap_dip);
        fit_lines(detail);
        auto *load = make_button(mcard, _L("Load"), ButtonStyle::Regular);
        auto *del  = make_button(mcard, _L("Delete"), ButtonStyle::Regular);
        load->Bind(wxEVT_BUTTON, [this, e](wxCommandEvent &) { load_entry(e); });
        del->Bind(wxEVT_BUTTON, [this, e](wxCommandEvent &) { delete_entry(e); });
        auto *words = new wxBoxSizer(wxVERTICAL);
        words->Add(label, 0, wxBOTTOM, FromDIP(NIALook::kSmall));
        words->Add(detail, 0);
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(words, 1, wxRIGHT, FromDIP(NIALook::kGap));
        row->Add(load, 0, wxRIGHT | wxALIGN_TOP, FromDIP(NIALook::kGap));
        row->Add(del, 0, wxALIGN_TOP);
        mc->Add(row, 0, wxEXPAND);
        rows->Add(mcard, 0, wxEXPAND | wxBOTTOM, FromDIP(NIALook::kGap));
    }
    if (entries.empty()) {
        auto *none = NIALook::text(m_history_rows, _L("No models are kept here yet."), NIALook::Role::Note, wrap_dip);
        rows->Add(none, 0, wxBOTTOM, FromDIP(NIALook::kGap));
    }
    wxGetApp().UpdateDlgDarkUI(this);
    apply_theme();
    m_history_rows->Layout();
    show_page(History);
}

void MeshyDialog::load_entry(const Meshy::HistoryEntry &entry)
{
    const std::string path = (fs::path(history_dir()) / entry.file).string();
    boost::system::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(path, ec))) { // a link is never followed
        show_info(this, _L("This model's file is no longer on this computer."), _L("Earlier models"));
        CallAfter([this]() { show_history(); }); // the list is rebuilt after this button's own click
        return;
    }
    const int idx = import_model(path, entry.asked, entry.task, entry.model, entry.credits, entry.size_mm, false);
    show_imported(idx, entry.colours, entry.kind == Meshy::task_type(Meshy::Kind::Text) ? entry.asked : std::string());
}

void MeshyDialog::delete_entry(const Meshy::HistoryEntry &entry)
{
    MessageDialog ask(this,
                      _L("Delete this model from this computer? Meshy keeps a task for 3 days only, so after that it cannot be fetched "
                         "again; only a new request, which is paid, makes it again."),
                      _L("Delete a Meshy model"), wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
    ask.SetButtonLabel(wxID_YES, _L("Delete"));
    // Enter keeps the model: MsgDialog puts the focus on Yes whatever the default style says (measured: Enter deleted).
    ask.SetButtonLabel(wxID_NO, _L("Keep it"), true);
    if (ask.ShowModal() != wxID_YES)
        return;
    std::string error;
    if (!Meshy::remove_history(history_dir(), entry.task, error))
        show_error(this, from_u8(error));
    CallAfter([this]() { show_history(); }); // the list is rebuilt after this button's own click
}

std::string MeshyDialog::pictures_label(const std::vector<Meshy::Picture> &pictures)
{
    // The front picture's name without its extension, and how many pictures were sent: the new object's name.
    const std::string front = pictures.empty() ? std::string() : boost::filesystem::path(pictures.front().name).stem().string();
    // TRN Names a model made from pictures: %1% is the front picture's file name, %2% the number of pictures.
    return into_u8(format_wxstr(_L_PLURAL("%1% (%2% picture)", "%1% (%2% pictures)", pictures.size()), from_u8(front), pictures.size()));
}

void MeshyDialog::show_source()
{
    const bool pictures = m_source->GetSelection() == 1;
    m_pictures_panel->Show(pictures);
    m_prompt_card->Show(!pictures);
    m_prompt_title->Show(!pictures);
    m_prompt->Show(!pictures);
    m_count->Show(!pictures);
    wxString list;
    for (size_t i = 0; i < m_pictures.size(); ++i) {
        const Meshy::Picture &p = m_pictures[i];
        // TRN One line per chosen picture: its file name, size in MB, width and height in pixels; the first is the front view.
        const double kb   = double(p.bytes.size()) / 1024.0;
        const wxString size = kb < 1024.0 ? wxString::Format("%.0f kB", std::max(1.0, kb)) : wxString::Format("%.1f MB", kb / 1024.0);
        list += format_wxstr(i == 0 ? _L("Front: %1% (%2%, %3% x %4% pixels)") : _L("%1% (%2%, %3% x %4% pixels)"), from_u8(p.name), size, p.width,
                             p.height) + "\n";
    }
    say(m_pictures_list, m_pictures.empty() ? _L("No pictures chosen yet.") : list.Trim());
    m_add_pictures->Enable(int(m_pictures.size()) < Meshy::kPicturesMax);
    m_clear_pictures->Enable(!m_pictures.empty());
    say(m_describe_error, wxEmptyString);
    m_pictures_panel->Layout();
    relayout();
}

void MeshyDialog::add_pictures()
{
    wxFileDialog dlg(this, _L("Choose pictures of the object"), wxEmptyString, wxEmptyString,
                     _L("Pictures") + " (*.jpg;*.jpeg;*.png;*.webp)|*.jpg;*.jpeg;*.png;*.webp;*.JPG;*.JPEG;*.PNG;*.WEBP",
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
    if (dlg.ShowModal() != wxID_OK)
        return;
    wxArrayString paths;
    dlg.GetPaths(paths);
    wxString refused;
    for (const wxString &path : paths) {
        if (int(m_pictures.size()) >= Meshy::kPicturesMax) {
            refused += format_wxstr(_L("%1%: Meshy takes at most four pictures."), wxFileName(path).GetFullName()) + "\n";
            continue;
        }
        Meshy::Picture p;
        p.name = into_u8(wxFileName(path).GetFullName());
        // The size first, so a file too big for Meshy is never read into memory.
        boost::system::error_code ec;
        const uintmax_t           size = fs::file_size(fs::path(into_u8(path)), ec);
        if (!ec && size > Meshy::kPictureBytesMax) {
            refused += from_u8(p.name) + ": " + _L("Meshy takes pictures of at most 20 MB.") + "\n";
            continue;
        }
        {
            boost::nowide::ifstream in(into_u8(path), std::ios::binary);
            std::ostringstream      buf;
            if (in)
                buf << in.rdbuf();
            if (ec || !in || buf.str().empty()) {
                refused += from_u8(p.name) + ": " + _L("This file could not be read.") + "\n";
                continue;
            }
            p.bytes = buf.str();
        }
        p.mime = Meshy::picture_mime(p.bytes);
        wxMemoryInputStream stream(p.bytes.data(), p.bytes.size());
        wxImage             image;
        if (!p.mime.empty() && image.LoadFile(stream, wxBITMAP_TYPE_ANY) && image.IsOk()) {
            p.width  = image.GetWidth();
            p.height = image.GetHeight();
        } else if (!p.mime.empty()) {
            // A picture by its first bytes that does not decode: said as such, not as one too small.
            refused += from_u8(p.name) + ": " + _L("This picture could not be read.") + "\n";
            continue;
        }
        if (const std::string problem = Meshy::picture_problem(p); !problem.empty()) {
            refused += from_u8(p.name) + ": " + from_u8(problem) + "\n";
            continue;
        }
        m_pictures.push_back(std::move(p));
    }
    show_source();
    if (!refused.empty())
        say(m_describe_error, refused.Trim());
    relayout();
}

void MeshyDialog::show_thumbnails()
{
    // The very pictures that will be sent, shown before anything is sent.
    m_thumbs->Clear(true);
    const int side = FromDIP(96);
    for (const Meshy::Picture &p : m_request.pictures) {
        wxMemoryInputStream stream(p.bytes.data(), p.bytes.size());
        wxImage             image;
        if (!image.LoadFile(stream, wxBITMAP_TYPE_ANY) || !image.IsOk())
            continue;
        const double scale = double(side) / double(std::max(image.GetWidth(), image.GetHeight()));
        image.Rescale(std::max(1, int(image.GetWidth() * scale)), std::max(1, int(image.GetHeight() * scale)), wxIMAGE_QUALITY_HIGH);
        m_thumbs->Add(new wxStaticBitmap(m_review_card, wxID_ANY, wxBitmap(image)), 0, wxRIGHT, FromDIP(8));
    }
}

void MeshyDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_fetch, m_forget, m_setup, m_review, m_back, m_generate, m_stop_button, m_again, m_close})
        b->Rescale();
    m_size->Rescale();
    m_bar->Rescale();
    size_book();
    GetSizer()->SetSizeHints(this);
    fit_to_screen();
    Refresh();
}

}} // namespace Slic3r::GUI
