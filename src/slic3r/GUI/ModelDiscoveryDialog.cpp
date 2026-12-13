#include "ModelDiscoveryDialog.hpp"

#include <algorithm>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <wx/bitmap.h>
#include <wx/image.h>
#include <wx/listctrl.h>
#include <wx/mstream.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/utils.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/OAuthDialog.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/MyMiniFactory.hpp"

namespace fs  = boost::filesystem;
namespace MMF = Slic3r::MyMiniFactory;
namespace MS  = Slic3r::ModelSources;

namespace Slic3r { namespace GUI {

namespace {
constexpr unsigned short kCallbackPort = 21329;

std::string auth_base()
{
    const std::string set = wxGetApp().app_config->get("myminifactory_auth_base");
    return set.empty() ? std::string("https://auth.myminifactory.com") : set;
}

std::string random_state()
{
    std::random_device rd;
    std::string        out;
    for (int i = 0; i < 32; ++i)
        out += "0123456789abcdef"[rd() % 16];
    return out;
}

// An empty picture frame: in the colour of the card it sits on.
wxBitmap blank(int w, int h)
{
    const wxColour c = NIATheme::surface_raised(wxGetApp().dark_mode());
    wxImage        image(w, h);
    image.SetRGB(wxRect(0, 0, w, h), c.Red(), c.Green(), c.Blue());
    return wxBitmap(image);
}

wxString size_text(long long bytes)
{
    if (bytes < 0)
        return "-";
    return bytes >= 1048576 ? wxString::Format("%.1f MB", bytes / 1048576.) : wxString::Format("%lld KB", (bytes + 1023) / 1024);
}

// The rules of each source, in this app's words; the source's own untranslated text is the fallback.
wxString rules_of(const MS::Source &s)
{
    if (s.id() == "myminifactory")
        return _L("Searching needs your MyMiniFactory API key; downloading needs you signed in to your MyMiniFactory account.");
    if (s.id() == "commons")
        return _L("STL files, each under its own license; its creator is credited where the license asks for it.");
    if (s.id() == "nasa")
        return _L("NASA's printable models, from its official GitHub copy. Generally not copyrighted in the US; NASA is credited, and no NASA endorsement is implied.");
    if (s.id() == "smithsonian")
        return _L("3D scans and models from the Smithsonian, CC0. Only the files marked watertight or print-ready are made for printing; many are in meters.");
    return from_u8(s.rules());
}

wxString missing_text(const MS::Source &s)
{
    if (s.id() == "myminifactory")
        return _L("No MyMiniFactory API key is saved yet: enter it under Preferences, Model sources.");
    if (s.id() == "smithsonian")
        return _L("No api.data.gov key for the Smithsonian is saved yet: enter it under Preferences, Model sources.");
    return from_u8(s.missing());
}
} // namespace

ModelDiscoveryDialog::ModelDiscoveryDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Find models"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    for (auto &s : MS::make_sources())
        m_sources.push_back(std::shared_ptr<MS::Source>(std::move(s)));

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);
    b->Add(text(m_body, _L("Search the model sources and bring a model into your project."), Role::Body, 700), 0, wxBOTTOM, FromDIP(kSmall));
    b->Add(text(m_body,
                _L("A model's creator, page and license stay with it in your project, and its license stays as its creator set it. "
                   "An imported model is checked like any other; nothing is sliced or sent."),
                Role::Note, 700),
           0, wxBOTTOM, FromDIP(kPad));

    // The source and the search.
    wxBoxSizer *sc    = nullptr;
    StaticBox  *scard = card(m_body, _L("Search"), sc);
    auto       *source_row = new wxBoxSizer(wxHORIZONTAL);
    m_source_choice = new ::ComboBox(scard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(240), -1), 0, nullptr, wxCB_READONLY);
    for (const auto &s : m_sources)
        m_source_choice->Append(from_u8(s->name()));
    m_rules = text(scard, wxEmptyString, Role::Note, 440);
    source_row->Add(m_source_choice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kPad));
    source_row->Add(m_rules, 1, wxALIGN_CENTER_VERTICAL);
    sc->Add(source_row, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));

    auto *search_row = new wxBoxSizer(wxHORIZONTAL);
    m_search         = new ::TextInput(scard, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(320), -1), wxTE_PROCESS_ENTER);
    m_search->GetTextCtrl()->SetHint(_L("What are you looking for?"));
    m_go   = button(scard, _L("Search"), true);
    m_more = button(scard, _L("More results"));
    search_row->Add(m_search, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
    search_row->Add(m_go, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
    search_row->Add(m_more, 0, wxALIGN_CENTER_VERTICAL);
    sc->Add(search_row, 0, wxEXPAND);
    // Said under the search, and only when there is something to say.
    m_status = text(scard, wxEmptyString, Role::Note, 640);
    sc->Add(m_status, 0, wxTOP, FromDIP(kGap));
    b->Add(scard, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));

    // What was found, and the model chosen from it.
    auto       *middle = new wxBoxSizer(wxHORIZONTAL);
    wxBoxSizer *rc     = nullptr;
    StaticBox  *rcard  = card(m_body, _L("Results"), rc);
    m_list = new wxListCtrl(rcard, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(380), FromDIP(300)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_list->AppendColumn(_L("Model"), wxLIST_FORMAT_LEFT, FromDIP(180));
    m_list->AppendColumn(_L("Creator"), wxLIST_FORMAT_LEFT, FromDIP(110));
    m_list->AppendColumn(_L("License"), wxLIST_FORMAT_LEFT, FromDIP(90));
    rc->Add(m_list, 1, wxEXPAND);
    middle->Add(rcard, 1, wxEXPAND | wxRIGHT, FromDIP(kGap));

    wxBoxSizer *side  = nullptr;
    StaticBox  *dcard = card(m_body, _L("Chosen model"), side);
    m_picture = new wxStaticBitmap(dcard, wxID_ANY, blank(FromDIP(180), FromDIP(180)));
    side->Add(m_picture, 0, wxBOTTOM, FromDIP(kGap));
    m_details = text(dcard, wxEmptyString, Role::Body, 300);
    m_details->SetMinSize(wxSize(FromDIP(300), FromDIP(105))); // room for five lines, so the buttons below never move
    side->Add(m_details, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    m_page_button = button(dcard, _L("Open its page"));
    side->Add(m_page_button, 0, wxBOTTOM, FromDIP(kGap));
    m_file_list = new wxListCtrl(dcard, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(300), FromDIP(110)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_file_list->AppendColumn(_L("File"), wxLIST_FORMAT_LEFT, FromDIP(130));
    m_file_list->AppendColumn(_L("Size"), wxLIST_FORMAT_LEFT, FromDIP(60));
    m_file_list->AppendColumn(_L("Kind"), wxLIST_FORMAT_LEFT, FromDIP(110));
    side->Add(m_file_list, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    auto *actions = new wxBoxSizer(wxHORIZONTAL);
    m_sign_in     = button(dcard, _L("Sign in to MyMiniFactory"));
    m_import      = button(dcard, _L("Import"), true);
    actions->Add(m_sign_in, 0, wxRIGHT, FromDIP(kGap));
    actions->Add(m_import, 0);
    side->Add(actions, 0);
    middle->Add(dcard, 0, wxEXPAND);
    b->Add(middle, 1, wxEXPAND);

    auto *pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(b, 1, wxEXPAND | wxALL, FromDIP(kPad));
    m_body->SetSizer(pad);
    sizer->Add(m_body, 1, wxEXPAND);

    auto *buttons = new DialogButtons(this, {"OK"});
    buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    sizer->Add(buttons, 0, wxEXPAND);

    m_source_choice->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
        choose_source(m_source_choice->GetSelection());
        e.Skip();
    });
    m_go->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { run_search(1); });
    m_search->GetTextCtrl()->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent &) { run_search(1); });
    m_more->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { run_search(m_page + 1); });
    m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent &e) {
        show_selected();
        e.Skip();
    });
    m_page_button->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        const int i = selected_item();
        if (i >= 0)
            wxLaunchDefaultBrowser(from_u8(m_items[size_t(i)].url));
    });
    m_sign_in->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        sign_in();
        show_selected();
    });
    m_import->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { import_selected(); });
    m_file_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent &e) {
        m_import->Enable(!m_downloading);
        e.Skip();
    });

    // The source chosen last time, MyMiniFactory the first time.
    const std::string last = wxGetApp().app_config->get("model_sources_last");
    int               at   = 0;
    for (size_t i = 0; i < m_sources.size(); ++i)
        if (m_sources[i]->id() == last)
            at = int(i);
    m_source_choice->SetSelection(at);
    SetSizerAndFit(sizer);
    choose_source(at);
    fit_window(this, m_body);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
    on_sys_color_changed(); // retheme(this), last
}

ModelDiscoveryDialog::~ModelDiscoveryDialog() { m_alive->store(false); }

void ModelDiscoveryDialog::status(const wxString &text)
{
    m_status->SetLabel(text);
    m_status->Wrap(FromDIP(640));
    m_status->Show(!text.IsEmpty());
    m_body->Layout();
    m_body->FitInside();
}

void ModelDiscoveryDialog::choose_source(int index)
{
    if (index < 0 || size_t(index) >= m_sources.size())
        return;
    m_source = m_sources[size_t(index)];
    wxGetApp().app_config->set("model_sources_last", m_source->id());
    m_items.clear();
    m_files.clear();
    m_list->DeleteAllItems();
    m_file_list->DeleteAllItems();
    m_more->Enable(false);
    m_rules->SetLabel(rules_of(*m_source));
    m_rules->Wrap(FromDIP(440));
    m_sign_in->Show(m_source->sign_in_to_download());
    const std::string missing = m_source->missing();
    status(missing.empty() ? wxString() : missing_text(*m_source));
    BOOST_LOG_TRIVIAL(info) << "model sources: chose " << m_source->id() << (missing.empty() ? "" : ", " + missing);
    show_selected();
    m_body->Layout();
}

int ModelDiscoveryDialog::selected_item() const
{
    const long i = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    return i >= 0 && size_t(i) < m_items.size() ? int(i) : -1;
}

void ModelDiscoveryDialog::run_search(int page)
{
    const std::string query = into_u8(m_search->GetTextCtrl()->GetValue().Strip(wxString::both));
    if (!m_source || (query.empty() && m_source->id() != "nasa"))
        return;
    if (!m_source->missing().empty()) {
        status(missing_text(*m_source));
        return;
    }
    if (page == 1)
        m_query = query;
    m_go->Enable(false);
    m_more->Enable(false);
    status(_L("Searching…"));
    auto              alive  = m_alive;
    auto              source = m_source;
    const std::string q      = m_query;
    const MS::Access  access = source->access(); // settings and keys read here, on the main thread
    std::thread([this, alive, source, q, page, access]() {
        const MS::Page result = source->search(q, page, access);
        BOOST_LOG_TRIVIAL(info) << "model sources: " << source->id() << " search page " << page << ": " << result.items.size() << " of " << result.total
                                << (result.error.empty() ? "" : ", " + result.error);
        wxGetApp().CallAfter([this, alive, source, result, page]() {
            if (!alive->load() || source != m_source)
                return;
            m_go->Enable(true);
            if (!result.error.empty()) {
                status(format_wxstr(_L("%1% did not answer the search: %2%"), from_u8(source->name()), from_u8(result.error)));
                return;
            }
            if (page == 1) {
                m_items.clear();
                m_list->DeleteAllItems();
            }
            m_page = page;
            for (const MS::Item &it : result.items) {
                const long row = m_list->InsertItem(m_list->GetItemCount(), from_u8(it.name));
                m_list->SetItem(row, 1, from_u8(it.creator));
                m_list->SetItem(row, 2, from_u8(it.licence));
                m_items.push_back(it);
            }
            m_more->Enable(result.more);
            status(result.total >= 0 ? format_wxstr(_L("%1% of %2% shown."), m_items.size(), result.total) :
                                                   format_wxstr(_L("%1% shown."), m_items.size()));
        });
    }).detach();
}

void ModelDiscoveryDialog::show_selected()
{
    const int  i         = selected_item();
    const bool mmf       = m_source && m_source->sign_in_to_download();
    const bool signed_in = mmf && !MMF::load_secret("access_token").empty();
    m_sign_in->SetLabel(signed_in ? _L("Signed in") : _L("Sign in to MyMiniFactory"));
    m_page_button->Enable(i >= 0);
    m_import->Enable(false);
    if (i < 0) {
        m_details->SetLabel(_L("Search, then choose a model to see it here."));
        m_picture->SetBitmap(blank(FromDIP(180), FromDIP(180)));
        m_body->Layout();
        return;
    }
    const MS::Item &it   = m_items[size_t(i)];
    wxString        text = format_wxstr(_L("%1%\nby %2%\nLicense: %3%"), from_u8(it.name), it.creator.empty() ? _L("not given") : from_u8(it.creator),
                                        it.licence.empty() ? _L("not given") : from_u8(it.licence));
    if (it.remix == 0)
        text += "\n" + _L("The creator does not allow remixes of this model.");
    if (!it.attribution_required)
        text += "\n" + _L("Its license asks for no credit; it is kept with the model all the same.");
    m_details->SetLabel(text);
    m_picture->SetBitmap(blank(FromDIP(180), FromDIP(180)));
    auto              alive = m_alive;
    const std::string thumb = it.thumbnail, id = it.id;
    if (!thumb.empty())
        std::thread([this, alive, thumb, id]() {
            std::string       error;
            const std::string bytes = MS::get(thumb, &error);
            wxGetApp().CallAfter([this, alive, bytes, id]() {
                if (!alive->load() || selected_item() < 0 || m_items[size_t(selected_item())].id != id)
                    return;
                wxImage image;
                if (!bytes.empty()) {
                    wxMemoryInputStream stream(bytes.data(), bytes.size());
                    image.LoadFile(stream, wxBITMAP_TYPE_ANY);
                }
                if (image.IsOk())
                    m_picture->SetBitmap(wxBitmap(image.Rescale(FromDIP(180), FromDIP(180), wxIMAGE_QUALITY_HIGH)));
                m_body->Layout();
            });
        }).detach();
    load_files_of(it);
    BOOST_LOG_TRIVIAL(info) << "model sources: shown " << it.source << " " << it.id << " by " << it.creator << ", licence " << it.licence << ", remix " << it.remix;
    m_body->Layout();
    m_body->FitInside();
}

void ModelDiscoveryDialog::load_files_of(const MS::Item &item)
{
    m_files.clear();
    m_file_list->DeleteAllItems();
    m_files_of = item.source + ":" + item.id;
    auto              alive  = m_alive;
    auto              source = m_source;
    const MS::Item    it     = item;
    const std::string key    = m_files_of;
    const MS::Access  access = source->access(); // read here, on the main thread
    std::thread([this, alive, source, it, key, access]() {
        std::string                  error;
        const std::vector<MS::File> files = source->files(it, &error, access);
        BOOST_LOG_TRIVIAL(info) << "model sources: " << key << ": " << files.size() << " files";
        wxGetApp().CallAfter([this, alive, files, error, key]() {
            if (!alive->load() || m_files_of != key)
                return;
            m_files = files;
            for (const MS::File &f : files) {
                const long row = m_file_list->InsertItem(m_file_list->GetItemCount(), from_u8(f.name));
                m_file_list->SetItem(row, 1, size_text(f.size));
                m_file_list->SetItem(row, 2, f.printable ? from_u8(f.note) : from_u8(f.note) + " - " + _L("not made for printing"));
            }
            if (!error.empty())
                status(format_wxstr(_L("The model's files could not be listed: %1%"), from_u8(error)));
        });
    }).detach();
}

bool ModelDiscoveryDialog::sign_in()
{
    const std::string client_id = MMF::load_secret("client_id"), secret = MMF::load_secret("client_secret");
    if (client_id.empty() || secret.empty()) {
        MessageDialog(this, _L("Signing in needs the client ID and secret of your MyMiniFactory API client. Enter them under Preferences, Model sources."),
                      _L("Find models"), wxOK | wxICON_INFORMATION)
            .ShowModal();
        return false;
    }
    if (!MS::may_send_secret(auth_base(), "myminifactory.com")) {
        show_error(this, _L("The MyMiniFactory sign-in address in the configuration is not MyMiniFactory's own, so the client secret is not sent to it."), false);
        BOOST_LOG_TRIVIAL(warning) << "myminifactory: sign-in refused; the configured sign-in address is not MyMiniFactory's";
        return false;
    }
    OAuthParams p;
    p.client_id     = client_id;
    p.client_secret = secret;
    p.callback_port = kCallbackPort;
    p.callback_url  = "http://localhost:" + std::to_string(kCallbackPort) + "/callback";
    p.response_type = "code";
    p.state         = random_state();
    p.token_url     = auth_base() + "/v1/oauth/tokens";
    p.login_url     = auth_base() + "/web/authorize?client_id=" + Http::url_encode(client_id) + "&redirect_uri=" + Http::url_encode(p.callback_url) +
                  "&response_type=code&state=" + p.state;
    p.auth_success_redirect_url = "https://www.myminifactory.com/";
    p.auth_fail_redirect_url    = "https://www.myminifactory.com/";
    // The port is fixed because the address MyMiniFactory sends the browser back to must match the one registered for
    // the API client. The state value is not logged.
    BOOST_LOG_TRIVIAL(info) << "myminifactory: sign-in waiting on port " << kCallbackPort;
    OAuthDialog dlg(this, p);
    dlg.ShowModal();
    const OAuthResult r = dlg.get_result();
    BOOST_LOG_TRIVIAL(info) << "myminifactory: sign-in " << (r.success ? "done" : "not done: " + r.error_message);
    if (!r.success) {
        if (!r.error_message.empty())
            show_error(this, format_wxstr(_L("Signing in to MyMiniFactory did not finish: %1%"), from_u8(r.error_message)), false);
        return false;
    }
    MMF::save_secret("access_token", r.access_token);
    MMF::save_secret("refresh_token", r.refresh_token);
    return true;
}

void ModelDiscoveryDialog::import_selected()
{
    const int  item = selected_item();
    const long f    = m_file_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (!m_source || m_downloading || item < 0 || f < 0 || size_t(f) >= m_files.size())
        return;
    const bool mmf = m_source->sign_in_to_download();
    if (mmf && MMF::load_secret("access_token").empty() && !sign_in())
        return;
    const MS::Item it   = m_items[size_t(item)];
    const MS::File file = m_files[size_t(f)];
    if (mmf && file.url.empty()) {
        // Listed before signing in: asked again now that there is a sign-in, in the background.
        m_downloading = true;
        m_import->Enable(false);
        status(_L("Asking for the download…"));
        auto             alive  = m_alive;
        auto             source = m_source;
        const MS::Access access = source->access(); // read here, on the main thread
        std::thread([this, alive, source, it, file, access]() {
            std::string error;
            MS::File    found = file;
            for (const MS::File &again : source->files(it, &error, access))
                if (again.id == file.id)
                    found = again;
            wxGetApp().CallAfter([this, alive, source, it, found]() {
                if (!alive->load())
                    return;
                m_downloading = false;
                m_import->Enable(true);
                status(wxEmptyString);
                if (source == m_source)
                    start_download(it, found);
            });
        }).detach();
        return;
    }
    start_download(it, file);
}

void ModelDiscoveryDialog::start_download(const MS::Item &it, const MS::File &file)
{
    const bool mmf = m_source->sign_in_to_download();
    if (file.url.empty()) {
        show_error(this, _L("The source gave no download for this file. Sign in again, or open its page to download it there."), false);
        BOOST_LOG_TRIVIAL(warning) << "model sources: no download link for " << it.source << " " << file.id;
        return;
    }
    if (!file.printable &&
        MessageDialog(this, _L("The source says this file is not made for printing: it may be an open scan or a viewing model. Import it all the same?"),
                      _L("Find models"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING)
                .ShowModal() != wxID_YES)
        return;
    const fs::path dir = fs::path(data_dir()) / "nia" / "downloads" / it.source / MMF::safe_filename(it.id);
    boost::system::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path    path        = dir / MMF::safe_filename(file.name);
    // The sign-in goes only to MyMiniFactory's own https addresses (or a stand-in service on this computer), as every
    // other key and token does; a download address elsewhere gets none.
    const std::string bearer = mmf && MS::may_send_secret(file.url, "myminifactory.com") ? MMF::load_secret("access_token") : std::string();
    const std::string source_name = m_source->name();
    m_downloading                 = true;
    m_import->Enable(false);
    status(format_wxstr(_L("Downloading %1%…"), from_u8(file.name)));
    auto alive = m_alive;
    std::thread([this, alive, it, file, path, bearer, source_name]() {
        std::string error;
        const bool  ok = MS::download(file.url, path.string(), &error, bearer);
        BOOST_LOG_TRIVIAL(info) << "model sources: download of " << it.source << " " << file.id << (ok ? " done: " + path.string() : " failed: " + error);
        wxGetApp().CallAfter([this, alive, it, path, ok, error, source_name]() {
            if (alive->load()) {
                m_downloading = false;
                if (!ok) {
                    status(format_wxstr(_L("The file could not be downloaded: %1%"), from_u8(error)));
                    return;
                }
                EndModal(wxID_OK);
            } else if (!ok)
                return;
            // The normal import, with what it says before a file of this kind; then where the model came from is kept
            // in the project, and nothing else happens.
            wxGetApp().CallAfter([it, path, source_name]() {
                Plater *plater = wxGetApp().plater();
                if (plater == nullptr || wxGetApp().is_closing())
                    return;
                wxArrayString files;
                files.Add(from_path(path));
                if (!plater->load_files(files))
                    return;
                const std::string attribution = MS::attribution(it, source_name);
                Model            &model       = plater->model();
                if (model.model_info == nullptr)
                    model.model_info = std::make_shared<ModelInfo>();
                model.model_info->metadata_items["NozzleItAll:Source:" + it.source + ":" + it.id] = attribution;
                if (model.model_info->origin.empty())
                    model.model_info->origin = it.url;
                if (model.model_info->license.empty())
                    model.model_info->license = it.licence;
                if (model.model_info->copyright.empty())
                    model.model_info->copyright = it.creator;
                plater->set_plater_dirty(true);
                BOOST_LOG_TRIVIAL(info) << "model sources: imported, attribution kept: " << attribution;
                if (it.source == "myminifactory")
                    BOOST_LOG_TRIVIAL(info) << "myminifactory: imported, attribution kept: " << attribution;
            });
        });
    }).detach();
}

void ModelDiscoveryDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_go, m_more, m_page_button, m_sign_in, m_import})
        b->Rescale();
    NIALook::fit_window(this, m_body);
    Refresh();
}

void ModelDiscoveryDialog::on_sys_color_changed()
{
    NIALook::retheme(this);
    // The corners of the inputs on the cards are the card's colour.
    const wxColour raised = NIATheme::surface_raised(wxGetApp().dark_mode());
    m_source_choice->SetBackgroundColour(raised);
    m_search->SetBackgroundColour(raised);
    // The empty picture frame is in the card's colour; a picture that is shown stays.
    if (selected_item() < 0)
        m_picture->SetBitmap(blank(FromDIP(180), FromDIP(180)));
}

}} // namespace Slic3r::GUI
