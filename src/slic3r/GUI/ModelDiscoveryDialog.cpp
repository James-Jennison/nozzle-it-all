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
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/Http.hpp"

namespace fs = boost::filesystem;
namespace MMF = Slic3r::MyMiniFactory;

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
} // namespace

ModelDiscoveryDialog::ModelDiscoveryDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Find models on MyMiniFactory"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    auto *intro = new Label(this, _L("Browsing needs your MyMiniFactory API key; downloading a file needs you signed in to your MyMiniFactory account. "
                                     "A model's designer and page stay with it in your project, and its licence stays as the designer set it. "
                                     "An imported model is checked like any other; nothing is sliced or sent."),
                            LB_AUTO_WRAP);
    intro->SetMinSize(wxSize(FromDIP(820), -1));
    sizer->Add(intro, 0, wxEXPAND | wxALL, FromDIP(12));

    auto *search_row = new wxBoxSizer(wxHORIZONTAL);
    m_search         = new ::TextInput(this, wxEmptyString, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(360), -1), wxTE_PROCESS_ENTER);
    m_search->GetTextCtrl()->SetHint(_L("What are you looking for?"));
    m_go = new ::Button(this, _L("Search"));
    m_go->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
    m_more = new ::Button(this, _L("More results"));
    m_more->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
    m_status = new Label(this, wxEmptyString);
    search_row->Add(m_search, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    search_row->Add(m_go, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    search_row->Add(m_more, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    search_row->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    sizer->Add(search_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    auto *middle = new wxBoxSizer(wxHORIZONTAL);
    m_list       = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(470), FromDIP(330)), wxLC_REPORT | wxLC_SINGLE_SEL);
    m_list->AppendColumn(_L("Model"), wxLIST_FORMAT_LEFT, FromDIP(220));
    m_list->AppendColumn(_L("Designer"), wxLIST_FORMAT_LEFT, FromDIP(130));
    m_list->AppendColumn(_L("Remixing"), wxLIST_FORMAT_LEFT, FromDIP(100));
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
    m_file_list->AppendColumn(_L("File"), wxLIST_FORMAT_LEFT, FromDIP(220));
    m_file_list->AppendColumn(_L("Size"), wxLIST_FORMAT_LEFT, FromDIP(80));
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
        m_import->Enable(true);
        e.Skip();
    });

    m_more->Enable(false);
    show_selected();
    if (MMF::load_secret("api_key").empty())
        m_status->SetLabel(_L("No API key is saved yet: enter it under Preferences, MyMiniFactory."));
    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

ModelDiscoveryDialog::~ModelDiscoveryDialog() { m_alive->store(false); }

int ModelDiscoveryDialog::selected_item() const
{
    const long i = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    return i >= 0 && size_t(i) < m_items.size() ? int(i) : -1;
}

void ModelDiscoveryDialog::run_search(int page)
{
    const std::string query = into_u8(m_search->GetTextCtrl()->GetValue().Strip(wxString::both));
    if (query.empty())
        return;
    if (page == 1)
        m_query = query;
    m_go->Enable(false);
    m_more->Enable(false);
    m_status->SetLabel(_L("Searching…"));
    auto alive = m_alive;
    const std::string q = m_query;
    std::thread([this, alive, q, page]() {
        const MMF::Page result = MMF::search(q, page);
        wxGetApp().CallAfter([this, alive, result, page]() {
            if (!alive->load())
                return;
            m_go->Enable(true);
            if (!result.error.empty()) {
                m_status->SetLabel(format_wxstr(_L("MyMiniFactory did not answer the search: %1%"), from_u8(result.error)));
                return;
            }
            if (page == 1) {
                m_items.clear();
                m_list->DeleteAllItems();
            }
            m_page = page;
            for (const MMF::Item &it : result.items) {
                const long row = m_list->InsertItem(m_list->GetItemCount(), from_u8(it.name));
                m_list->SetItem(row, 1, from_u8(it.designer_name.empty() ? it.designer : it.designer_name));
                m_list->SetItem(row, 2, it.remix() == 1 ? _L("allowed") : it.remix() == 0 ? _L("not allowed") : _L("not said"));
                m_items.push_back(it);
            }
            m_more->Enable(long(m_items.size()) < result.total);
            m_status->SetLabel(format_wxstr(_L("%1% of %2% shown."), m_items.size(), result.total));
        });
    }).detach();
}

void ModelDiscoveryDialog::show_selected()
{
    const int  i         = selected_item();
    const bool signed_in = !MMF::load_secret("access_token").empty();
    m_sign_in->SetLabel(signed_in ? _L("Signed in") : _L("Sign in to MyMiniFactory"));
    m_page_button->Enable(i >= 0);
    m_import->Enable(false);
    if (i < 0) {
        m_details->SetLabel(_L("Search, then choose a model to see it here."));
        Layout();
        return;
    }
    const MMF::Item &it = m_items[size_t(i)];
    wxString text = format_wxstr(_L("%1%\nby %2%\nLicence: %3%"), from_u8(it.name), from_u8(it.designer_name.empty() ? it.designer : it.designer_name),
                                 it.license.empty() ? _L("not given") : from_u8(it.license));
    if (it.remix() == 0)
        text += "\n" + _L("The designer does not allow remixes of this model.");
    m_details->SetLabel(text);
    m_picture->SetBitmap(blank(FromDIP(180), FromDIP(180)));
    auto              alive = m_alive;
    const std::string thumb = it.thumbnail;
    const long long   id    = it.id;
    if (!thumb.empty())
        std::thread([this, alive, thumb, id]() {
            std::string       error;
            const std::string bytes = MMF::fetch(thumb, &error);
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
    BOOST_LOG_TRIVIAL(info) << "myminifactory: shown object " << it.id << " by " << it.designer << ", remix " << it.remix();
    Layout();
    GetSizer()->SetSizeHints(this);
}

void ModelDiscoveryDialog::load_files_of(const MMF::Item &item)
{
    m_files.clear();
    m_file_list->DeleteAllItems();
    m_files_of = item.id;
    auto            alive = m_alive;
    const long long id    = item.id;
    std::thread([this, alive, id]() {
        std::string                   error;
        const std::vector<MMF::File> files = MMF::files(id, &error);
        wxGetApp().CallAfter([this, alive, files, error, id]() {
            if (!alive->load() || m_files_of != id)
                return;
            m_files = files;
            for (const MMF::File &f : files) {
                const long row = m_file_list->InsertItem(m_file_list->GetItemCount(), from_u8(f.filename));
                m_file_list->SetItem(row, 1, size_text(f.size));
            }
            if (!error.empty())
                m_status->SetLabel(format_wxstr(_L("The model's files could not be listed: %1%"), from_u8(error)));
        });
    }).detach();
}

bool ModelDiscoveryDialog::sign_in()
{
    const std::string client_id = MMF::load_secret("client_id"), secret = MMF::load_secret("client_secret");
    if (client_id.empty() || secret.empty()) {
        MessageDialog(this, _L("Signing in needs the client ID and secret of your MyMiniFactory API client. Enter them under Preferences, MyMiniFactory."),
                      _L("Find models on MyMiniFactory"), wxOK | wxICON_INFORMATION)
            .ShowModal();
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
    BOOST_LOG_TRIVIAL(info) << "myminifactory: sign-in waiting on port " << kCallbackPort << ", state " << p.state;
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
    if (item < 0 || f < 0 || size_t(f) >= m_files.size())
        return;
    if (MMF::load_secret("access_token").empty() && !sign_in())
        return;
    const MMF::Item it   = m_items[size_t(item)];
    MMF::File       file = m_files[size_t(f)];
    if (file.download_url.empty()) {
        // Listed before signing in: asked again now that there is a sign-in.
        std::string error;
        for (const MMF::File &again : MMF::files(it.id, &error))
            if (again.id == file.id)
                file = again;
    }
    if (file.download_url.empty()) {
        show_error(this, _L("MyMiniFactory gave no download for this file. Sign in again, or open its page to download it there."), false);
        BOOST_LOG_TRIVIAL(warning) << "myminifactory: no download link for file " << file.id;
        return;
    }
    const fs::path dir = fs::path(data_dir()) / "nia" / "downloads" / "myminifactory" / std::to_string(it.id);
    boost::system::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path path = dir / MMF::safe_filename(file.filename);
    std::string    error;
    wxBusyCursor   busy;
    if (!MMF::download(file.download_url, path.string(), &error)) {
        show_error(this, format_wxstr(_L("The file could not be downloaded: %1%"), from_u8(error)), false);
        BOOST_LOG_TRIVIAL(warning) << "myminifactory: download of file " << file.id << " failed: " << error;
        return;
    }
    BOOST_LOG_TRIVIAL(info) << "myminifactory: downloaded file " << file.id << " to " << path.string();
    EndModal(wxID_OK);
    // The normal import, with what it says before a file of this kind; then where the model came from is kept in the
    // project, and nothing else happens.
    const std::string attribution = MMF::attribution(it), url = it.url, designer = it.designer_name.empty() ? it.designer : it.designer_name,
                      license = it.license;
    const long long id = it.id;
    wxGetApp().CallAfter([path, attribution, url, designer, license, id]() {
        Plater *plater = wxGetApp().plater();
        if (plater == nullptr || wxGetApp().is_closing())
            return;
        wxArrayString files;
        files.Add(from_path(path));
        if (!plater->load_files(files))
            return;
        Model &model = plater->model();
        if (model.model_info == nullptr)
            model.model_info = std::make_shared<ModelInfo>();
        model.model_info->metadata_items["NozzleItAll:Source:MyMiniFactory:" + std::to_string(id)] = attribution;
        if (model.model_info->origin.empty())
            model.model_info->origin = url;
        if (model.model_info->license.empty())
            model.model_info->license = license;
        if (model.model_info->copyright.empty())
            model.model_info->copyright = designer;
        plater->set_plater_dirty(true);
        BOOST_LOG_TRIVIAL(info) << "myminifactory: imported, attribution kept: " << attribution;
    });
}

void ModelDiscoveryDialog::on_dpi_changed(const wxRect &)
{
    for (::Button *b : {m_go, m_more, m_page_button, m_sign_in, m_import})
        b->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
