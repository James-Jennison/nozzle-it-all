#include "PrintNotebookDialog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <set>
#include <thread>
#include <utility>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <wx/bitmap.h>
#include <wx/datetime.h>
#include <wx/filedlg.h>
#include <wx/mstream.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/textctrl.h>
#include <wx/wrapsizer.h>

#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/FleetPanel.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "libslic3r/ImageOrientation.hpp"
#include "slic3r/GUI/NIALook.hpp"
#include "slic3r/GUI/NIATheme.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/PrintGoalDialog.hpp"
#include "slic3r/GUI/SettingsAdviceDialog.hpp"
#include "slic3r/GUI/U1JobHistoryPanel.hpp"
#include "slic3r/GUI/Widgets/Button.hpp"
#include "slic3r/GUI/Widgets/CheckBox.hpp"
#include "slic3r/GUI/Widgets/ComboBox.hpp"
#include "slic3r/GUI/Widgets/DialogButtons.hpp"
#include "slic3r/GUI/Widgets/Label.hpp"
#include "slic3r/GUI/Widgets/StaticBox.hpp"
#include "slic3r/GUI/Widgets/TextInput.hpp"
#include "slic3r/GUI/format.hpp"
#include "slic3r/Utils/FailureDiagnosis.hpp"
#include "slic3r/Utils/FleetStatus.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/ProjectVersions.hpp"

namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {
using NIALook::Role;
constexpr int kWidth     = 560; // DIP
constexpr int kThumb     = 96;  // DIP, a photo's side in the notes window
constexpr int kRowThumb  = 64;  // DIP, in the notebook
constexpr int kMaxRows   = 200; // newest first; the search reaches the rest

// The common tags, stored in English as written here and shown translated.
struct CommonTag
{
    const char *key;
    wxString    label;
};
std::vector<CommonTag> common_tags()
{
    return {{"perfect", _L("Perfect")},       {"first layer", _L("First layer")}, {"stringing", _L("Stringing")},
            {"warping", _L("Warping")},       {"layer shift", _L("Layer shift")}, {"under-extrusion", _L("Under-extrusion")},
            {"supports", _L("Supports")},     {"colour", _L("Colour")}};
}
wxString tag_label(const std::string &tag)
{
    for (const CommonTag &t : common_tags())
        if (tag == t.key)
            return t.label;
    return from_u8(tag);
}

wxString verdict_label(const std::string &v)
{
    return v == "success" ? _L("Success") : v == "partial" ? _L("Partial") : v == "failed" ? _L("Failed") : _L("Not judged");
}

wxString when(long long ms)
{
    if (ms <= 0)
        return wxString();
    return wxDateTime(wxLongLong(ms)).Format("%d %b %Y, %H:%M");
}

// The printer's name from the printer presets (the Printers side's list), its address when none has it.
wxString printer_name(const std::string &host)
{
    for (const FleetPanel::Printer &p : FleetPanel::printers())
        if (!p.host.empty() && U1Jobs::same_printer(p.host, host))
            return from_u8(p.name);
    return from_u8(host);
}

wxString job_name(const U1Jobs::Job &job)
{
    const std::string name = !job.origin.file_name.empty() ? job.origin.file_name : fs::path(job.remote_path).filename().string();
    return from_u8(name);
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// A picture scaled to fit a square of *side* pixels.
wxBitmap thumbnail(const wxImage &image, int side)
{
    if (!image.IsOk() || side <= 0)
        return wxNullBitmap;
    const int longest = std::max(image.GetWidth(), image.GetHeight());
    const int w = std::max(1, int(int64_t(image.GetWidth()) * side / longest)), h = std::max(1, int(int64_t(image.GetHeight()) * side / longest));
    return wxBitmap(image.Scale(w, h, wxIMAGE_QUALITY_HIGH));
}

// A kept photo, refusing files that are too large to be one.
wxImage load_photo(const std::string &id, const std::string &name)
{
    const fs::path            path = U1Jobs::photos_dir(id) / name;
    boost::system::error_code ec;
    if (!U1Jobs::is_photo_name(name) || !fs::is_regular_file(path, ec) || fs::file_size(path, ec) > 64u * 1024u * 1024u || ec)
        return wxImage();
    int w = 0, h = 0;
    if (!FailureDiagnosis::picture_size_of_file(path.string(), w, h) || int64_t(w) * h > 100 * 1000 * 1000)
        return wxImage();
    wxImage image;
    return NIALook::load_photo_upright(image, from_path(path)) ? image : wxImage();
}

// The printer's camera's still picture, or none. One request for the list, one for the picture; on the worker thread.
std::string camera_still_impl(const std::string &host, const std::shared_ptr<std::atomic<bool>> &alive)
{
    std::string snapshot;
    Http::get("http://" + host + "/server/webcams/list")
        .timeout_connect(3)
        .timeout_max(5)
        .on_progress([alive](Http::Progress, bool &cancel) { cancel = !alive->load(); })
        .on_complete([&snapshot, &host](std::string body, unsigned) { snapshot = Fleet::camera_addresses(body, host).snapshot; })
        .on_error([](std::string, std::string, unsigned) {})
        .perform_sync();
    if (snapshot.empty() || !alive->load())
        return std::string();
    std::string bytes;
    Http::get(snapshot)
        .timeout_connect(3)
        .timeout_max(10)
        .size_limit(16 * 1024 * 1024)
        .on_progress([alive](Http::Progress, bool &cancel) { cancel = !alive->load(); })
        .on_complete([&bytes](std::string body, unsigned status) {
            if (status == 200)
                bytes = std::move(body);
        })
        .on_error([](std::string, std::string, unsigned) {})
        .perform_sync();
    return bytes;
}
} // namespace

std::string printer_camera_still(const std::string &host, const std::shared_ptr<std::atomic<bool>> &alive) { return camera_still_impl(host, alive); }

bool keep_first_layer_photo(const U1Jobs::Job &job, const std::shared_ptr<std::atomic<bool>> &alive)
{
    const std::string bytes = printer_camera_still(job.printer, alive);
    if (!alive->load())
        return false;
    // Kept as the camera sent it when it is a JPEG (starts FF D8 FF): no decoding on this thread.
    if (bytes.size() < 4 || static_cast<unsigned char>(bytes[0]) != 0xFF || static_cast<unsigned char>(bytes[1]) != 0xD8 ||
        static_cast<unsigned char>(bytes[2]) != 0xFF) {
        BOOST_LOG_TRIVIAL(info) << "first layer: job " << job.id << ": the printer's camera gave no JPEG picture";
        return false;
    }
    const fs::path            dir = U1Jobs::photos_dir(job.id);
    boost::system::error_code ec;
    if (fs::symlink_status(dir, ec).type() == fs::file_not_found) {
        ec.clear();
        fs::create_directories(dir, ec);
        if (!ec)
            fs::permissions(dir.parent_path(), fs::owner_all, ec);
        if (!ec)
            fs::permissions(dir, fs::owner_all, ec);
    }
    const std::string name = std::string(U1Jobs::kFirstLayerPrefix) + std::to_string(U1Jobs::now_ms()) + ".jpg";
    boost::system::error_code status_ec;
    // The job's folder must be a real folder (not a link to elsewhere), and the name free.
    if (ec || fs::symlink_status(dir, status_ec).type() != fs::directory_file ||
        fs::symlink_status(dir / name, status_ec).type() != fs::file_not_found ||
        fs::symlink_status(dir / (name + ".part"), status_ec).type() != fs::file_not_found) {
        BOOST_LOG_TRIVIAL(error) << "first layer: job " << job.id << ": no place for the photo (" << ec.message() << ")";
        return false;
    }
    // Written whole under a temporary name, then renamed: a file under the photo's name is always complete.
    const fs::path part = dir / (name + ".part");
    {
        boost::nowide::ofstream out(part.string(), std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.close();
        if (!out || !alive->load()) {
            fs::remove(part, ec);
            BOOST_LOG_TRIVIAL(error) << "first layer: job " << job.id << ": the photo could not be written";
            return false;
        }
    }
    fs::rename(part, dir / name, ec);
    if (ec) {
        fs::remove(part, status_ec);
        BOOST_LOG_TRIVIAL(error) << "first layer: job " << job.id << ": the photo could not be put in place (" << ec.message() << ")";
        return false;
    }
    if (!U1Jobs::add_photo(job.id, name)) {
        fs::remove(dir / name, ec);
        if (ec)
            BOOST_LOG_TRIVIAL(error) << "first layer: job " << job.id << ": " << name << " not named in the record and not removed (" << ec.message() << ")";
        BOOST_LOG_TRIVIAL(info) << "first layer: job " << job.id << ": not added to the record (it could not be read or written, or it keeps " << U1Jobs::kMaxPhotos << " photos already)";
        return false;
    }
    BOOST_LOG_TRIVIAL(info) << "first layer: job " << job.id << ": photo kept, " << bytes.size() << " bytes";
    return true;
}

// ---- One job's notes -----------------------------------------------------------------------------------------------

PrintNotesDialog::PrintNotesDialog(wxWindow *parent, const U1Jobs::Job &job)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Notes"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    , m_job(job)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);

    b->Add(text(m_body, job_name(job), Role::Title, kWidth), 0, wxBOTTOM, FromDIP(kSmall));
    wxString about = printer_name(job.printer);
    if (const long long at = job.started_ms > 0 ? job.started_ms : job.created_ms; at > 0)
        about += wxString::FromUTF8(" · ") + when(at);
    about += wxString::FromUTF8(" · ") + format_wxstr(_L("Your result: %1%"), verdict_label(job.assessment));
    wxString filaments;
    for (const auto &f : job.origin.filaments)
        if (f.used && !f.name.empty())
            filaments += (filaments.empty() ? wxString() : ", ") + from_u8(f.name);
    if (!filaments.empty())
        about += wxString::FromUTF8(" · ") + filaments;
    b->Add(text(m_body, about, Role::Note, kWidth), 0, wxBOTTOM, FromDIP(kPad));

    // Tags: the common ones as ticks, any others typed.
    b->Add(text(m_body, _L("Tags"), Role::Heading), 0, wxBOTTOM, FromDIP(kSmall));
    auto *ticks = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    const std::vector<CommonTag> common = common_tags(); // one list: begin() and end() must be of the same one
    std::vector<std::string>     others;
    for (const std::string &t : job.tags)
        if (std::none_of(common.begin(), common.end(), [&t](const CommonTag &c) { return t == c.key; }))
            others.push_back(t);
    for (const CommonTag &t : common) {
        auto *pair  = new wxBoxSizer(wxHORIZONTAL);
        auto *check = new ::CheckBox(m_body);
        check->SetValue(std::find(job.tags.begin(), job.tags.end(), std::string(t.key)) != job.tags.end());
        pair->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kSmall));
        pair->Add(text(m_body, t.label, Role::Body), 0, wxALIGN_CENTER_VERTICAL);
        ticks->Add(pair, 0, wxRIGHT | wxBOTTOM, FromDIP(kPad));
        m_tag_checks.emplace_back(t.key, check);
    }
    b->Add(ticks, 0, wxEXPAND);
    wxString other_text;
    for (const std::string &t : others)
        other_text += (other_text.empty() ? wxString() : ", ") + from_u8(t);
    auto *other_row = new wxBoxSizer(wxHORIZONTAL);
    other_row->Add(text(m_body, _L("Other tags"), Role::Body), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(kGap));
    m_other_tags = new ::TextInput(m_body, other_text, "", "", wxDefaultPosition, FromDIP(wxSize(360, -1)));
    m_other_tags->SetToolTip(_L("Separate tags with commas."));
    other_row->Add(m_other_tags, 1, wxALIGN_CENTER_VERTICAL);
    b->Add(other_row, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    b->Add(text(m_body, _L("Notes"), Role::Heading), 0, wxBOTTOM, FromDIP(kSmall));
    m_notes = new wxTextCtrl(m_body, wxID_ANY, from_u8(job.notes), wxDefaultPosition, wxSize(FromDIP(kWidth), FromDIP(90)), wxTE_MULTILINE);
    m_notes->SetMaxLength(long(U1Jobs::kMaxNoteChars / 2)); // characters; the record's limit is in bytes of UTF-8
    text_box(m_notes);
    b->Add(m_notes, 0, wxEXPAND | wxBOTTOM, FromDIP(kPad));

    b->Add(text(m_body, _L("Photos"), Role::Heading), 0, wxBOTTOM, FromDIP(kSmall));
    b->Add(text(m_body, _L("Kept on this computer with the print; the companion app shows that they exist."), Role::Note, kWidth), 0,
           wxBOTTOM, FromDIP(kGap));
    m_photo_parent = m_body;
    m_photo_row    = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    b->Add(m_photo_row, 0, wxEXPAND);
    auto *photo_buttons = new wxBoxSizer(wxHORIZONTAL);
    ::Button *camera = button(m_body, _L("From printer camera"));
    ::Button *file   = button(m_body, _L("From file") + dots);
    camera->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { add_from_camera(); });
    file->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { CallAfter([this] { add_from_file(); }); });
    photo_buttons->Add(camera, 0, wxRIGHT, FromDIP(kGap));
    photo_buttons->Add(file, 0);
    b->Add(photo_buttons, 0, wxTOP | wxBOTTOM, FromDIP(kGap));
    m_photo_status = text(m_body, wxEmptyString, Role::Note, kWidth);
    b->Add(m_photo_status, 0, wxEXPAND);

    // First-layer photo review (item 8): only on request, and the review window shows what is sent before Send.
    std::string first_layer;
    for (const std::string &p : job.photos)
        if (p.rfind(U1Jobs::kFirstLayerPrefix, 0) == 0)
            first_layer = p;
    if (!first_layer.empty() || !job.observation.empty()) {
        b->Add(text(m_body, _L("First layer"), Role::Heading), 0, wxTOP | wxBOTTOM, FromDIP(kSmall));
        m_observation = text(m_body, job.observation.empty() ? _L("Photographed by the printer's camera as the second layer began. Nothing has been sent.") :
                                                               format_wxstr(_L("Your AI service's observation: %1%"), from_u8(job.observation)),
                             Role::Note, kWidth);
        b->Add(m_observation, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
        if (!first_layer.empty()) {
            ::Button *ask = button(m_body, _L("Ask your AI service about the first layer") + dots);
            ask->SetToolTip(_L("Shows exactly what would be sent, the text and this photo, before anything is sent."));
            ask->Bind(wxEVT_BUTTON, [this, first_layer](wxCommandEvent &) { CallAfter([this, first_layer] { review_first_layer(first_layer); }); });
            b->Add(ask, 0, wxBOTTOM, FromDIP(kGap));
        }
    }

    for (const std::string &name : job.photos)
        m_photos.push_back({name, load_photo(job.id, name)});

    m_body->SetSizer(b);
    sizer->Add(m_body, 1, wxEXPAND | wxALL, FromDIP(kPad));
    auto *buttons = new DialogButtons(this, {"OK", "Cancel"});
    buttons->GetOK()->SetLabel(_L("Save"));
    buttons->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        if (save())
            EndModal(wxID_OK);
    });
    buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(buttons, 0, wxEXPAND);
    SetSizerAndFit(sizer);
    show_photos();
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

PrintNotesDialog::~PrintNotesDialog() { m_alive->store(false); }

void PrintNotesDialog::show_photos()
{
    m_photo_row->Clear(true);
    for (size_t i = 0; i < m_photos.size(); ++i) {
        auto *cell = new wxBoxSizer(wxVERTICAL);
        auto *pic  = new wxStaticBitmap(m_photo_parent, wxID_ANY, thumbnail(m_photos[i].image, FromDIP(kThumb)));
        if (!m_photos[i].image.IsOk())
            pic->SetToolTip(_L("This photo could not be read."));
        cell->Add(pic, 0, wxBOTTOM, FromDIP(NIALook::kSmall));
        ::Button *remove = NIALook::button(m_photo_parent, _L("Remove"));
        remove->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent &) {
            // Not on the stack of the click: the button is destroyed with the row.
            CallAfter([this, i] {
                if (i < m_photos.size()) {
                    m_photos.erase(m_photos.begin() + long(i));
                    show_photos();
                }
            });
        });
        cell->Add(remove, 0);
        m_photo_row->Add(cell, 0, wxRIGHT | wxBOTTOM, FromDIP(NIALook::kGap));
    }
    m_photo_status->SetLabel(m_photos.size() >= U1Jobs::kMaxPhotos ? format_wxstr(_L("A print keeps at most %1% photos."), U1Jobs::kMaxPhotos) :
                                                                     wxString());
    NIALook::fit_window(this, m_body);
    Refresh();
}

void PrintNotesDialog::add_image(wxImage image)
{
    if (!image.IsOk())
        return;
    if (m_photos.size() >= U1Jobs::kMaxPhotos) {
        m_photo_status->SetLabel(format_wxstr(_L("A print keeps at most %1% photos."), U1Jobs::kMaxPhotos));
        return;
    }
    // Kept at most 1600 pixels a side: enough to see a defect, small enough to keep many prints' photos.
    const int longest = std::max(image.GetWidth(), image.GetHeight());
    if (longest > 1600)
        image.Rescale(std::max(1, int(int64_t(image.GetWidth()) * 1600 / longest)), std::max(1, int(int64_t(image.GetHeight()) * 1600 / longest)),
                      wxIMAGE_QUALITY_HIGH);
    m_photos.push_back({std::string(), image});
    show_photos();
}

void PrintNotesDialog::add_from_file()
{
    wxFileDialog dlg(this, _L("Choose a photo of the print"), wxEmptyString, wxEmptyString,
                     _L("Images") + " (*.png;*.jpg;*.jpeg)|*.png;*.PNG;*.jpg;*.JPG;*.jpeg;*.JPEG", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
        return;
    boost::system::error_code ec;
    const auto                bytes = fs::file_size(into_path(dlg.GetPath()), ec);
    int                       w = 0, h = 0;
    if (ec || bytes > 64u * 1024u * 1024u || !FailureDiagnosis::picture_size_of_file(into_u8(dlg.GetPath()), w, h) || int64_t(w) * h > 100 * 1000 * 1000) {
        show_error(this, _L("This file could not be read as a picture, or it is too large (64 MB or 100 megapixels at most)."));
        return;
    }
    wxImage image;
    if (!NIALook::load_photo_upright(image, dlg.GetPath())) {
        show_error(this, _L("This file could not be read as a picture."));
        return;
    }
    add_image(image);
}

void PrintNotesDialog::add_from_camera()
{
    if (m_fetching)
        return;
    m_fetching = true;
    m_photo_status->SetLabel(_L("Taking a picture from the printer's camera…"));
    std::thread([this, alive = m_alive, host = m_job.printer]() {
        const std::string bytes = printer_camera_still(host, alive);
        wxGetApp().CallAfter([this, alive, bytes]() {
            if (!alive->load())
                return;
            m_fetching = false;
            wxImage image;
            if (!bytes.empty()) {
                wxMemoryInputStream in(bytes.data(), bytes.size());
                if (image.LoadFile(in, wxBITMAP_TYPE_ANY))
                    NIALook::make_upright(image, jpeg_exif_orientation(reinterpret_cast<const unsigned char *>(bytes.data()), bytes.size()));
            }
            if (!image.IsOk()) {
                m_photo_status->SetLabel(_L("The printer's camera gave no picture. Check that the printer is on and has a camera."));
                NIALook::fit_window(this, m_body);
                return;
            }
            add_image(image);
        });
    }).detach();
}

bool PrintNotesDialog::save()
{
    std::vector<std::string> tags;
    for (const auto &[key, check] : m_tag_checks)
        if (check->GetValue())
            tags.push_back(key);
    wxArrayString typed = wxSplit(m_other_tags->GetTextCtrl()->GetValue(), ',');
    for (wxString t : typed) {
        t.Trim().Trim(false);
        if (!t.IsEmpty())
            tags.push_back(into_u8(t));
    }
    if (tags.size() > U1Jobs::kMaxTags) {
        show_error(this, format_wxstr(_L("A print keeps at most %1% tags."), U1Jobs::kMaxTags));
        return false;
    }
    const std::string notes = into_u8(m_notes->GetValue());
    if (notes.size() > U1Jobs::kMaxNoteChars) {
        show_error(this, _L("The notes are too long to keep. Shorten them and save again."));
        return false;
    }
    for (const std::string &t : tags)
        if (t.size() > U1Jobs::kMaxTagChars) {
            show_error(this, format_wxstr(_L("The tag \"%1%\" is too long: a tag is at most %2% characters."), from_u8(t), U1Jobs::kMaxTagChars));
            return false;
        }

    // New photos are written first, in an owner-only folder; the record then names them. A photo removed here is
    // removed from the folder once the record no longer names it.
    const fs::path            dir = U1Jobs::photos_dir(m_job.id);
    boost::system::error_code ec;
    std::vector<std::string>  names, written;
    for (Photo &p : m_photos) {
        if (!p.name.empty()) {
            names.push_back(p.name);
            continue;
        }
        if (!fs::exists(dir, ec)) {
            fs::create_directories(dir, ec);
            if (!ec)
                fs::permissions(dir.parent_path(), fs::owner_all, ec); // photos/: every job's photos, this user's only
            if (!ec)
                fs::permissions(dir, fs::owner_all, ec);
        }
        if (ec)
            BOOST_LOG_TRIVIAL(error) << "print notebook: photo folder " << dir.string() << ": " << ec.message();
        std::string     name;
        const long long stamp = U1Jobs::now_ms();
        for (int k = 0; k < 1000 && name.empty(); ++k) {
            const std::string candidate = "photo-" + std::to_string(stamp) + "-" + std::to_string(k) + ".jpg";
            // Free when nothing is there: "not found" is the answer, whatever the error code says about it (this boost sets
            // one for a missing file, measured on the rig).
            boost::system::error_code status_ec;
            if (fs::symlink_status(dir / candidate, status_ec).type() == fs::file_not_found)
                name = candidate;
        }
        const bool written_ok = !ec && !name.empty() && p.image.SaveFile(from_path(dir / name), wxBITMAP_TYPE_JPEG);
        if (!written_ok)
            BOOST_LOG_TRIVIAL(error) << "print notebook: photo " << (dir / name).string() << " not written (" << p.image.GetWidth() << "x"
                                     << p.image.GetHeight() << ", alpha " << p.image.HasAlpha() << ", folder error '" << ec.message() << "')";
        if (!written_ok) {
            for (const std::string &w : written)
                fs::remove(dir / w, ec);
            show_error(this, _L("A photo could not be kept on this computer, so nothing was saved."));
            return false;
        }
        p.name = name;
        names.push_back(name);
        written.push_back(name);
    }
    // Changed, not replaced: a photo another window added meanwhile is kept.
    std::vector<std::string> removed;
    for (const std::string &old : m_job.photos)
        if (std::find(names.begin(), names.end(), old) == names.end())
            removed.push_back(old);
    const std::optional<U1Jobs::Job> after = U1Jobs::update_notebook(m_job.id, notes, tags, removed, written);
    if (!after) {
        for (const std::string &w : written)
            fs::remove(dir / w, ec);
        show_error(this, _L("The notes could not be saved."));
        return false;
    }
    // A removed photo's file goes once the record no longer names it.
    for (const std::string &old : removed)
        if (U1Jobs::is_photo_name(old) && std::find(after->photos.begin(), after->photos.end(), old) == after->photos.end())
            fs::remove(dir / old, ec);
    BOOST_LOG_TRIVIAL(info) << "print notebook: job " << m_job.id << " saved, " << tags.size() << " tags, " << names.size() << " photos, "
                            << notes.size() << " bytes of notes";
    m_job   = *after;
    m_saved = true;
    return true;
}

void PrintNotesDialog::review_first_layer(const std::string &photo)
{
    const std::optional<U1Jobs::Job> now = U1Jobs::get(m_job.id);
    if (!now)
        return;
    FailureDiagnosis::Case c = diagnosis_case(*now);
    c.first_layer            = true;
    SettingsAdviceDialog::Diagnosis review;
    review.prompt = [c](const std::string &words, bool with_photo) {
        FailureDiagnosis::Case k = c;
        k.words                  = words;
        k.photo                  = with_photo;
        return FailureDiagnosis::prompt(k);
    };
    review.title           = _L("First layer review");
    review.summary_heading = _L("What the photo shows");
    review.photo_file      = (U1Jobs::photos_dir(m_job.id) / photo).string();
    const std::string id   = m_job.id;
    review.on_summary      = [id](const std::string &summary) {
        if (!U1Jobs::set_observation(id, summary))
            BOOST_LOG_TRIVIAL(error) << "first layer: job " << id << ": the observation could not be kept";
    };
    SettingsAdviceDialog dlg(this, c.plate, review);
    // A photo that cannot be read (removed, damaged) opens nothing: the error is shown on this window instead.
    if (!dlg.has_photo())
        return;
    const int result = dlg.ShowModal();
    if (const std::optional<U1Jobs::Job> after = U1Jobs::get(m_job.id); after && m_observation != nullptr && !after->observation.empty()) {
        m_job.observation = after->observation;
        m_observation->SetLabel(format_wxstr(_L("Your AI service's observation: %1%"), from_u8(after->observation)));
        m_observation->Wrap(FromDIP(kWidth));
        NIALook::fit_window(this, m_body);
    }
    if (result == wxID_OK && !dlg.changes().empty()) {
        PrintGoalDialog goals(wxGetApp().mainframe);
        goals.take_advice(dlg.changes(), dlg.summary());
        goals.ShowModal();
    }
}

void PrintNotesDialog::on_dpi_changed(const wxRect &)
{
    show_photos();
    Refresh();
}

// ---- The notebook --------------------------------------------------------------------------------------------------

PrintNotebookDialog::PrintNotebookDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Print notebook"), wxDefaultPosition,
                wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    using namespace NIALook;
    SetFont(Label::Body_14);
    SetBackgroundColour(NIATheme::surface(wxGetApp().dark_mode()));
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_body      = scroll_body(this);
    auto *b     = new wxBoxSizer(wxVERTICAL);
    b->Add(text(m_body, _L("What you learned from each print: its result, notes, tags and photos, newest first."), Role::Note, kWidth), 0,
           wxBOTTOM, FromDIP(kGap));

    auto *filters = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    m_search      = new ::TextInput(m_body, wxEmptyString, "", "", wxDefaultPosition, FromDIP(wxSize(240, -1)));
    m_search->GetTextCtrl()->SetHint(_L("Search notes, names and tags"));
    filters->Add(m_search, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
    const auto combo = [this, filters](::ComboBox *&box) {
        box = new ::ComboBox(m_body, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(170, -1)), 0, nullptr, wxCB_READONLY);
        filters->Add(box, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
        box->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
            e.Skip();
            show_rows();
        });
    };
    combo(m_printer);
    combo(m_filament);
    combo(m_tag);
    m_search->GetTextCtrl()->Bind(wxEVT_TEXT, [this](wxCommandEvent &e) {
        e.Skip();
        show_rows();
    });
    b->Add(filters, 0, wxEXPAND);
    m_count = text(m_body, wxEmptyString, Role::Note, kWidth);
    b->Add(m_count, 0, wxBOTTOM, FromDIP(kGap));
    m_rows = new wxBoxSizer(wxVERTICAL);
    b->Add(m_rows, 0, wxEXPAND);

    m_body->SetSizer(b);
    sizer->Add(m_body, 1, wxEXPAND | wxALL, FromDIP(kPad));
    auto *buttons = new DialogButtons(this, {"Cancel"});
    buttons->GetCANCEL()->SetLabel(_L("Close"));
    buttons->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(buttons, 0, wxEXPAND);
    SetSizerAndFit(sizer);
    reload();
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

void PrintNotebookDialog::reload()
{
    m_jobs = U1Jobs::load_all();
    m_jobs.erase(std::remove_if(m_jobs.begin(), m_jobs.end(),
                                [](const U1Jobs::Job &j) { return j.state == U1Jobs::State::Uploading || j.state == U1Jobs::State::Verifying; }),
                 m_jobs.end());
    std::stable_sort(m_jobs.begin(), m_jobs.end(), [](const U1Jobs::Job &a, const U1Jobs::Job &b) {
        return (a.started_ms > 0 ? a.started_ms : a.created_ms) > (b.started_ms > 0 ? b.started_ms : b.created_ms);
    });
    // Read once here, not at every keystroke: each job's first photo (made small) and the copy of the version it was
    // sent from, the versions' folders scanned once.
    m_thumbs.clear();
    m_versions.clear();
    std::map<std::string, std::pair<std::string, std::string>> by_id;
    boost::system::error_code ec;
    for (fs::directory_iterator it(fs::path(data_dir()) / "nia" / "versions", ec), end; !ec && it != end; it.increment(ec))
        if (fs::is_directory(it->status()))
            for (const ProjectVersions::Version &v : ProjectVersions::load(it->path().string())) {
                const fs::path copy = it->path() / v.file;
                boost::system::error_code file_ec;
                if (!v.id.empty() && !v.file.empty() && v.file.find_first_of("/\\") == std::string::npos &&
                    fs::symlink_status(copy, file_ec).type() == fs::regular_file)
                    by_id[v.id] = {copy.string(), into_u8(when(v.created_ms))};
            }
    for (const U1Jobs::Job &job : m_jobs) {
        if (const auto v = by_id.find(job.origin.version); !job.origin.version.empty() && v != by_id.end())
            m_versions[job.id] = v->second;
        for (const std::string &name : job.photos)
            if (wxImage photo = load_photo(job.id, name); photo.IsOk()) {
                const int longest = std::max(photo.GetWidth(), photo.GetHeight());
                const int side    = FromDIP(kRowThumb) * 2;
                if (longest > side)
                    photo.Rescale(std::max(1, int(int64_t(photo.GetWidth()) * side / longest)), std::max(1, int(int64_t(photo.GetHeight()) * side / longest)));
                m_thumbs[job.id] = photo;
                break;
            }
    }
    fill_filters();
    show_rows();
}

void PrintNotebookDialog::fill_filters()
{
    std::set<std::string> printers, filaments, tags;
    for (const U1Jobs::Job &j : m_jobs) {
        printers.insert(j.printer);
        for (const auto &f : j.origin.filaments)
            if (f.used && !f.name.empty())
                filaments.insert(f.name);
        tags.insert(j.tags.begin(), j.tags.end());
    }
    const auto fill = [](::ComboBox *box, std::vector<std::string> &values, const std::set<std::string> &from, const wxString &all,
                         const std::function<wxString(const std::string &)> &label) {
        const int  kept     = box->GetSelection();
        const std::string chosen = kept > 0 && size_t(kept - 1) < values.size() ? values[size_t(kept - 1)] : std::string();
        values.assign(from.begin(), from.end());
        box->Clear();
        box->Append(all);
        int select = 0;
        for (size_t i = 0; i < values.size(); ++i) {
            box->Append(label(values[i]));
            if (values[i] == chosen)
                select = int(i + 1);
        }
        box->SetSelection(select);
    };
    fill(m_printer, m_printers, printers, _L("All printers"), [](const std::string &s) { return printer_name(s); });
    fill(m_filament, m_filaments, filaments, _L("All filaments"), [](const std::string &s) { return from_u8(s); });
    fill(m_tag, m_tags, tags, _L("All tags"), [](const std::string &s) { return tag_label(s); });
}

void PrintNotebookDialog::show_rows()
{
    using namespace NIALook;
    const auto chosen = [](::ComboBox *box, const std::vector<std::string> &values) {
        const int i = box->GetSelection();
        return i > 0 && size_t(i - 1) < values.size() ? values[size_t(i - 1)] : std::string();
    };
    const std::string printer = chosen(m_printer, m_printers), filament = chosen(m_filament, m_filaments), tag = chosen(m_tag, m_tags);
    const std::string words   = lower(into_u8(m_search->GetTextCtrl()->GetValue()));

    m_rows->Clear(true);
    int shown = 0, matched = 0;
    for (const U1Jobs::Job &job : m_jobs) {
        if (!printer.empty() && job.printer != printer)
            continue;
        if (!filament.empty() && std::none_of(job.origin.filaments.begin(), job.origin.filaments.end(),
                                              [&filament](const auto &f) { return f.used && f.name == filament; }))
            continue;
        if (!tag.empty() && std::find(job.tags.begin(), job.tags.end(), tag) == job.tags.end())
            continue;
        if (!words.empty()) {
            std::string hay = lower(into_u8(job_name(job)) + " " + job.notes + " " + job.printer + " " + into_u8(printer_name(job.printer)));
            for (const std::string &t : job.tags)
                hay += " " + lower(t) + " " + lower(into_u8(tag_label(t)));
            if (hay.find(words) == std::string::npos)
                continue;
        }
        ++matched;
        if (shown >= kMaxRows)
            continue;
        ++shown;

        StaticBox *row  = card(m_body);
        wxBoxSizer *in  = body(row);
        auto       *top = new wxBoxSizer(wxHORIZONTAL);
        if (const auto thumb = m_thumbs.find(job.id); thumb != m_thumbs.end() && thumb->second.IsOk())
            top->Add(new wxStaticBitmap(row, wxID_ANY, thumbnail(thumb->second, FromDIP(kRowThumb))), 0, wxRIGHT, FromDIP(kGap));
        auto *texts = new wxBoxSizer(wxVERTICAL);
        wxString title = job_name(job);
        for (const std::string &t : job.tags)
            title += wxString::FromUTF8("  ·  ") + tag_label(t);
        texts->Add(text(row, title, Role::Heading, kWidth - kRowThumb - 2 * kPad), 0, wxBOTTOM, FromDIP(kSmall));
        wxString line = printer_name(job.printer) + wxString::FromUTF8(" · ") + when(job.started_ms > 0 ? job.started_ms : job.created_ms) +
                        wxString::FromUTF8(" · ") + verdict_label(job.assessment);
        if (!job.notes.empty()) {
            wxString note = from_u8(job.notes);
            note.Replace("\n", " ");
            if (note.length() > 120)
                note = note.Left(120) + wxString::FromUTF8("…");
            line += wxString::FromUTF8(" · “") + note + wxString::FromUTF8("”");
        }
        texts->Add(text(row, line, Role::Note, kWidth - kRowThumb - 2 * kPad), 0);
        top->Add(texts, 1);
        in->Add(top, 0, wxEXPAND);

        auto       *actions = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        const std::string id = job.id;
        ::Button   *notes   = button(row, _L("Notes") + dots);
        notes->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent &) {
            CallAfter([this, id] {
                const std::optional<U1Jobs::Job> j = U1Jobs::get(id);
                if (!j)
                    return;
                PrintNotesDialog dlg(this, *j);
                dlg.ShowModal();
                if (dlg.saved())
                    reload();
            });
        });
        actions->Add(notes, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
        if (const auto version = m_versions.find(job.id); version != m_versions.end()) {
            ::Button *open = button(row, _L("Open version"));
            open->SetToolTip(_L("Opens the project as it was when this print was sent, as a copy."));
            const wxString path = from_u8(version->second.first);
            const wxString name = format_wxstr(_L("%1% (version sent %2%)"), job_name(job), from_u8(version->second.second));
            open->Bind(wxEVT_BUTTON, [this, path, name](wxCommandEvent &) {
                EndModal(wxID_OK);
                wxGetApp().CallAfter([path, name] {
                    if (!wxGetApp().is_closing() && wxGetApp().plater() != nullptr)
                        wxGetApp().plater()->open_project_as_copy(path, name);
                });
            });
            actions->Add(open, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
        }
        boost::system::error_code ec;
        if (!job.unresolved() && fs::exists(U1Jobs::kept_file(job), ec)) {
            ::Button *again = button(row, _L("Print again"));
            again->Bind(wxEVT_BUTTON, [this, id](wxCommandEvent &) {
                EndModal(wxID_OK);
                wxGetApp().CallAfter([id] {
                    if (!wxGetApp().is_closing() && wxGetApp().plater() != nullptr)
                        wxGetApp().plater()->reprint_u1_job(id);
                });
            });
            actions->Add(again, 0, wxRIGHT | wxBOTTOM, FromDIP(kGap));
        }
        in->Add(actions, 0, wxEXPAND | wxTOP, FromDIP(kGap));
        m_rows->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(kGap));
    }
    m_count->SetLabel(m_jobs.empty()       ? _L("No prints yet: prints sent from this app appear here.") :
                      matched == 0         ? _L("No print matches.") :
                      matched > kMaxRows   ? format_wxstr(_L("%1% prints match; the newest %2% are shown."), matched, kMaxRows) :
                                             format_wxstr(_L_PLURAL("%1% print", "%1% prints", matched), matched));
    if (wxGetApp().dark_mode())
        wxGetApp().UpdateDlgDarkUI(this);
    NIALook::fit_window(this, m_body);
    Refresh();
}

void PrintNotebookDialog::on_dpi_changed(const wxRect &)
{
    show_rows();
    Refresh();
}

}} // namespace Slic3r::GUI
