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
#include "slic3r/GUI/OAuthDialog.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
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

// An empty picture frame: white, as the window is.
wxBitmap blank(int w, int h)
{
    wxImage image(w, h);
    image.Clear(255);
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
        return _L("STL files, each under its own licence; its creator is credited where the licence asks for it.");
    if (s.id() == "nasa")
        return _L("NASA's printable models, from its official GitHub copy. Generally not copyrighted in the US; NASA is credited, and no NASA endorsement is implied.");
    if (s.id() == "smithsonian")
        return _L("3D scans and models from the Smithsonian, CC0. Only the files marked watertight or print-ready are made for printing; many are in metres.");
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
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);
    for (auto &s : MS::make_sources())
        m_sources.push_back(std::shared_ptr<MS::Source>(std::move(s)));

    auto *sizer = new wxBoxSizer(wxVERTICAL);
    auto *intro = new Label(this, _L("A model's creator, page and licence stay with it in your project, and its licence stays as its creator set it. "
                                     "An imported model is checked like any other; nothing is sliced or sent."),
                            LB_AUTO_WRAP);
    intro->SetMinSize(wxSize(FromDIP(820), -1));
    sizer->Add(intro, 0, wxEXPAND | wxALL, FromDIP(12));

    auto *source_row = new wxBoxSizer(wxHORIZONTAL);
    m_source_choice  = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(240), -1), 0, nullptr, wxCB_READONLY);
    for (const auto &s : m_sources)
        m_source_choice->Append(from_u8(s->name()));
    m_rules = new Label(this, wxEmptyString, LB_AUTO_WRAP);
    m_rules->SetMinSize(wxSize(FromDIP(560), FromDIP(40)));
    m_rules->SetMaxSize(wxSize(FromDIP(560), -1));
    source_row->Add(m_source_choice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    source_row->Add(m_rules, 1, wxALIGN_CENTER_VERTICAL);
    sizer->Add(source_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    auto *search_row = new wxBoxSizer(wxHORIZONTAL);
    m_search         = new ::TextInput(this, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(360), -1), wxTE_PROCESS_ENTER);
    m_search->GetTextCtrl()->SetHint(_L("What are you looking for?"));
    m_go = new ::Button(this, _L("Search"));
    m_go->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_more = new ::Button(this, _L("More results"));
    m_more->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    m_status = new Label(this, wxEmptyString, LB_AUTO_WRAP);
    m_status->SetMinSize(wxSize(FromDIP(300), -1));
    m_status->SetMaxSize(wxSize(FromDIP(300), -1));
    search_row->Add(m_search, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    search_row->Add(m_go, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    search_row->Add(m_more, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    search_row->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    sizer->Add(search_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    auto *middle = new wxBoxSizer(wxHORIZONTAL);
    m_list       = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(470), FromDIP(330)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_list->AppendColumn(_L("Model"), wxLIST_FORMAT_LEFT, FromDIP(220));
    m_list->AppendColumn(_L("Creator"), wxLIST_FORMAT_LEFT, FromDIP(130));
    m_list->AppendColumn(_L("Licence"), wxLIST_FORMAT_LEFT, FromDIP(110));
    middle->Add(m_list, 1, wxEXPAND | wxRIGHT, FromDIP(10));
    auto *side = new wxBoxSizer(wxVERTICAL);
    m_picture  = new wxStaticBitmap(this, wxID_ANY, blank(FromDIP(180), FromDIP(180)));
    side->Add(m_picture, 0, wxBOTTOM, FromDIP(6));
    m_details = new Label(this, wxEmptyString, LB_AUTO_WRAP);
    m_details->SetMinSize(wxSize(FromDIP(320), FromDIP(105))); // room for five lines, so the buttons below never move
    side->Add(m_details, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    m_page_button = new ::Button(this, _L("Open its page"));
    m_page_button->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    side->Add(m_page_button, 0, wxBOTTOM, FromDIP(6));
    m_file_list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(320), FromDIP(110)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_file_list->AppendColumn(_L("File"), wxLIST_FORMAT_LEFT, FromDIP(150));
    m_file_list->AppendColumn(_L("Size"), wxLIST_FORMAT_LEFT, FromDIP(60));
    m_file_list->AppendColumn(_L("Kind"), wxLIST_FORMAT_LEFT, FromDIP(150));
    side->Add(m_file_list, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    auto *actions = new wxBoxSizer(wxHORIZONTAL);
    m_sign_in     = new ::Button(this, _L("Sign in to MyMiniFactory"));
    m_sign_in->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    m_import = new ::Button(this, _L("Import"));
    m_import->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    actions->Add(m_sign_in, 0, wxRIGHT, FromDIP(8));
    actions->Add(m_import, 0);
    side->Add(actions, 0);
    middle->Add(side, 0, wxEXPAND);
    sizer->Add(middle, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));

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
    choose_source(at);
    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

ModelDiscoveryDialog::~ModelDiscoveryDialog() { m_alive->store(false); }

void ModelDiscoveryDialog::status(const wxString &text)
{
    m_status->SetLabel(text);
    m_status->Wrap(FromDIP(300));
    Layout();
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
    m_rules->Wrap(FromDIP(560));
    m_sign_in->Show(m_source->sign_in_to_download());
    const std::string missing = m_source->missing();
    status(missing.empty() ? wxString() : missing_text(*m_source));
    BOOST_LOG_TRIVIAL(info) << "model sources: chose " << m_source->id() << (missing.empty() ? "" : ", " + missing);
    show_selected();
    Layout();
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
        Layout();
        return;
    }
    const MS::Item &it   = m_items[size_t(i)];
    wxString        text = format_wxstr(_L("%1%\nby %2%\nLicence: %3%"), from_u8(it.name), it.creator.empty() ? _L("not given") : from_u8(it.creator),
                                        it.licence.empty() ? _L("not given") : from_u8(it.licence));
    if (it.remix == 0)
        text += "\n" + _L("The creator does not allow remixes of this model.");
    if (!it.attribution_required)
        text += "\n" + _L("Its licence asks for no credit; it is kept with the model all the same.");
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
                Layout();
            });
        }).detach();
    load_files_of(it);
    BOOST_LOG_TRIVIAL(info) << "model sources: shown " << it.source << " " << it.id << " by " << it.creator << ", licence " << it.licence << ", remix " << it.remix;
    Layout();
    GetSizer()->SetSizeHints(this);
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
    // The download address comes from MyMiniFactory's own answer; the sign-in goes with it only over https.
    const std::string bearer = mmf && (file.url.rfind("https://", 0) == 0 || MS::may_send_secret(file.url, "myminifactory.com")) ?
                                   MMF::load_secret("access_token") :
                                   std::string();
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
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
