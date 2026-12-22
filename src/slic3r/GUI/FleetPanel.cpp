#include "slic3r/Utils/U1ApiKeys.hpp"
#include "FleetPanel.hpp"

#include "AddPrinterDialog.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "NIALook.hpp"
#include "NIAMotionGUI.hpp"
#include "NIATheme.hpp"
#include "NIANoticesGUI.hpp"
#include "NativePrinterPanel.hpp"
#include "PrintEvidenceDialog.hpp"
#include "slic3r/Utils/NIATextSize.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StaticBox.hpp"
#include "format.hpp"
#include "libslic3r/DeviceWorkspaceState.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "slic3r/Utils/Http.hpp"
#include "slic3r/Utils/NIANotices.hpp"
#include "slic3r/Utils/PrintEvidence.hpp"
#include "slic3r/Utils/U1JobJournal.hpp"

#include <optional>
#include <future>
#include <nlohmann/json.hpp>

#include <boost/log/trivial.hpp>

#include <wx/bitmap.h>
#include <wx/dcbuffer.h>
#include <wx/dcgraph.h>
#include <wx/graphics.h>
#include <wx/log.h>
#include <wx/mstream.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>


#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <system_error>
#include <utility>

namespace Slic3r::GUI {

namespace {

constexpr int REFRESH_MS = 5000;
// The picture on a card, in device-independent pixels.
constexpr int PICTURE_W = 160, PICTURE_H = 90;
// A still picture larger than this is not taken.
constexpr size_t PICTURE_MAX_BYTES = 4 * 1024 * 1024;

/// The host part of a preset's print_host when it is a LAN address, as resolve_printer_lan_host() gives it.
std::string lan_host_of(const std::string &address)
{
    std::string host = address;
    if (const auto scheme = host.find("://"); scheme != std::string::npos)
        host = host.substr(scheme + 3);
    if (const auto slash = host.find('/'); slash != std::string::npos)
        host = host.substr(0, slash);
    return DeviceWorkspaceState::lan_host_from_address(host).empty() ? std::string() : host;
}

wxString band_name(Fleet::Band band)
{
    switch (band) {
    case Fleet::Band::NeedsAttention: return _L("Needs attention");
    case Fleet::Band::Printing: return _L("Printing");
    case Fleet::Band::Ready: return _L("Ready");
    case Fleet::Band::Offline: return _L("Offline");
    case Fleet::Band::NotMonitored: break;
    }
    return _L("Not monitored");
}

/// The heaters' temperatures and targets, whole degrees, for the cards' change check.
std::string heaters_key(const Fleet::Reading &reading)
{
    std::string key;
    for (const Fleet::Reading::Heater &h : reading.heaters)
        key += h.name + "=" + std::to_string(int(h.temperature)) + "/" + std::to_string(int(h.target)) + ";";
    return key;
}

wxString percent(double fraction) { return wxString::Format("%d%%", int(std::lround(fraction * 100.))); }

constexpr double kPi = 3.14159265358979323846;

/// What a card's state reads, under its badge.
wxString look_name(Fleet::Look look)
{
    switch (look) {
    case Fleet::Look::NeedsYou: return _L("Needs you");
    case Fleet::Look::Printing: return _L("Printing");
    case Fleet::Look::Heating: return _L("Heating");
    case Fleet::Look::Done: return _L("Done");
    case Fleet::Look::Ready: return _L("Ready");
    case Fleet::Look::Offline: break;
    }
    return _L("Offline");
}

wxColour look_colour(Fleet::Look look, bool dark)
{
    switch (look) {
    case Fleet::Look::NeedsYou: return NIATheme::danger(dark);
    case Fleet::Look::Printing: return NIATheme::accent(dark);
    case Fleet::Look::Heating: return NIATheme::heat(dark);
    case Fleet::Look::Done:
    case Fleet::Look::Ready: return NIATheme::ready(dark);
    case Fleet::Look::Offline: break;
    }
    return NIATheme::text_muted(dark);
}

/// A card's state at a glance, drawn: a progress ring while printing, a glow while heating, a check when done,
/// an exclamation mark when it needs a person, a plain ring when ready, a dim one when offline.
class StatusBadge final : public wxWindow
{
public:
    static constexpr int SIZE = 56; // DIP

    StatusBadge(wxWindow *parent, bool dark) : wxWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE), m_dark(dark)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetBackgroundColour(parent->GetBackgroundColour());
        // With the text size (Preferences), so the badge keeps its place beside the label under it.
        const int side = int(std::lround(SIZE * NIATextSize::scale()));
        SetInitialSize(FromDIP(wxSize(side, side)));
        Bind(wxEVT_PAINT, &StatusBadge::on_paint, this);
    }
    void set(Fleet::Look look, double progress)
    {
        if (look == m_look && std::lround(progress * 100.) == std::lround(m_progress * 100.))
            return;
        m_look     = look;
        m_progress = progress;
        SetToolTip(look == Fleet::Look::Printing ? percent(progress) : look_name(look));
        Refresh();
    }
    Fleet::Look look() const { return m_look; }
    /// The glow's brightness, 0..1; set by the panel's timer while heating.
    void set_glow(double glow)
    {
        m_glow = glow;
        if (m_look == Fleet::Look::Heating)
            Refresh();
    }

private:
    void on_paint(wxPaintEvent &)
    {
        wxAutoBufferedPaintDC dc(this);
        dc.SetBackground(wxBrush(GetBackgroundColour()));
        dc.Clear();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
            return;
        const wxSize   size   = GetClientSize();
        const double   r      = std::min(size.x, size.y) / 2. - FromDIP(4);
        const double   cx     = size.x / 2., cy = size.y / 2.;
        const double   stroke = FromDIP(5);
        const wxColour colour = look_colour(m_look, m_dark);
        const auto     ring   = [&](const wxColour &c, double width, double from, double to) {
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(c, width).Cap(wxCAP_ROUND)));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            wxGraphicsPath path = gc->CreatePath();
            path.AddArc(cx, cy, r, from, to, true);
            gc->StrokePath(path);
        };
        const auto text = [&](const wxString &label, bool bold) {
            wxFont font = GetFont();
            if (bold)
                font = font.Bold();
            gc->SetFont(font, colour);
            double w = 0, h = 0;
            gc->GetTextExtent(label, &w, &h);
            gc->DrawText(label, cx - w / 2., cy - h / 2.);
        };
        constexpr double top = -kPi / 2.;
        switch (m_look) {
        case Fleet::Look::Printing:
            ring(NIATheme::line(m_dark), stroke, 0., 2. * kPi);
            if (m_progress > 0.)
                ring(colour, stroke, top, top + 2. * kPi * std::clamp(m_progress, 0., 1.));
            text(percent(m_progress), true);
            break;
        case Fleet::Look::Heating: {
            // A soft halo that breathes, inside a ring of the heat colour.
            const double glow = 0.25 + 0.55 * m_glow;
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(gc->CreateRadialGradientBrush(cx, cy, cx, cy, r,
                                                        wxColour(colour.Red(), colour.Green(), colour.Blue(), int(255 * glow)),
                                                        wxColour(colour.Red(), colour.Green(), colour.Blue(), 0)));
            gc->DrawEllipse(cx - r, cy - r, 2 * r, 2 * r);
            ring(colour, stroke * 0.6, 0., 2. * kPi);
            break;
        }
        case Fleet::Look::Done: {
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(colour));
            gc->DrawEllipse(cx - r, cy - r, 2 * r, 2 * r);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(NIATheme::surface(m_dark), stroke).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
            wxGraphicsPath check = gc->CreatePath();
            check.MoveToPoint(cx - r * 0.45, cy + r * 0.02);
            check.AddLineToPoint(cx - r * 0.1, cy + r * 0.35);
            check.AddLineToPoint(cx + r * 0.5, cy - r * 0.35);
            gc->StrokePath(check);
            break;
        }
        case Fleet::Look::NeedsYou: {
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(colour));
            gc->DrawEllipse(cx - r, cy - r, 2 * r, 2 * r);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(NIATheme::surface(m_dark), stroke).Cap(wxCAP_ROUND)));
            gc->StrokeLine(cx, cy - r * 0.45, cx, cy + r * 0.12);
            gc->SetBrush(wxBrush(NIATheme::surface(m_dark)));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawEllipse(cx - stroke * 0.6, cy + r * 0.38 - stroke * 0.6, stroke * 1.2, stroke * 1.2);
            break;
        }
        case Fleet::Look::Ready: ring(colour, stroke * 0.6, 0., 2. * kPi); break;
        case Fleet::Look::Offline: ring(NIATheme::line_strong(m_dark), stroke * 0.4, 0., 2. * kPi); break;
        }
    }

    bool        m_dark;
    Fleet::Look m_look     = Fleet::Look::Offline;
    double      m_progress = 0.;
    double      m_glow     = 0.;
};

wxString detail(const Fleet::Reading &reading, const Fleet::Verdict &verdict, const std::string &host)
{
    switch (verdict.reason) {
    case Fleet::Reason::NoAddress: return _L("No address. Enter it in this printer's Connection settings.");
    // TRN %1% is a network address.
    case Fleet::Reason::NoAnswer: return format_wxstr(_L("No answer at %1%."), host);
    case Fleet::Reason::NotMoonraker:
        return _L("Something answers at this address, but not as a Klipper (Moonraker) printer. Its state is not read here.");
    case Fleet::Reason::FirmwareNotReady:
        return reading.firmware_message.empty() ? _L("The printer's firmware is not ready.") : from_u8(reading.firmware_message);
    case Fleet::Reason::PrintError: return _L("The last print ended with an error.");
    // TRN %1% is a file name, %2% how far the print is, such as "25%".
    case Fleet::Reason::Paused: return format_wxstr(_L("Paused: %1% at %2%"), from_u8(reading.filename), percent(reading.progress));
    case Fleet::Reason::StartOpen: return _L("A Start sent from this app has no settled outcome.");
    case Fleet::Reason::None: break;
    }
    // While a heater comes up to temperature: every heater with a target and a known temperature, by its card name
    // (T1..Tn for the nozzles, bed, or the printer's own name), "Heating: T1 28 / 210 °C, T3 30 / 220 °C".
    // Two heaters to a line, so a printer with many keeps the card within a 960 px window at 150% text.
    wxString warming;
    if (Fleet::heating(reading)) {
        wxString list;
        int      listed = 0;
        for (const Fleet::Reading::Heater &heater : reading.heaters)
            if (heater.temperature >= 0. && heater.target > 0.) {
                if (listed > 0)
                    list += listed % 2 == 0 ? wxString(",\n") : wxString(", ");
                ++listed;
                // TRN One heater on a printer card: %1% its name (T1, T2, bed), %2% its temperature now, %3% its target, in °C.
                list += format_wxstr(_L("%1% %2% / %3% °C"), from_u8(Fleet::heater_label(heater.name)), int(std::lround(heater.temperature)),
                                     int(std::lround(heater.target)));
            }
        // TRN %1% is a list of heaters coming up to temperature, such as "T1 28 / 210 °C, T3 30 / 220 °C".
        warming = format_wxstr(_L("Heating: %1%"), list);
    }
    if (verdict.band == Fleet::Band::Printing) {
        // TRN %1% is a file name, %2% how far the print is, such as "25%".
        wxString text = format_wxstr(_L("%1% at %2%"), from_u8(reading.filename), percent(reading.progress));
        // A job this app sent: its time left by the slicer's estimate, scaled by this printer's finished prints when
        // the person kept that scale ("Estimates and finished prints"), the same scale the send dialog shows.
        const double factor = time_factor(host);
        if (const long long left = NIANotices::remaining_s(reading.job_estimate_s, factor, reading.progress);
            left >= 0 && nia_notice_on(NIANotices::Kind::TimeLeft))
            // TRN %1% is a time such as "1h 20m".
            text += "\n" + format_wxstr(factor > 0. ? _L("About %1% left by your finished prints on this printer.") :
                                                       _L("About %1% left by the slicer's estimate."),
                                         from_u8(PrintEvidence::format_duration(left)));
        return text + (warming.empty() ? wxString() : "\n" + warming);
    }
    if (!warming.empty())
        return warming;
    if (reading.print_state == "complete")
        return _L("The last print is complete.");
    if (reading.print_state == "cancelled")
        return _L("The last print was cancelled.");
    return _L("Idle.");
}

/// One read request to one printer. Runs on the worker thread.
/// *heaters* are the heaters the printer listed at its last read, each asked for (none known yet: the first nozzle and the bed).
Fleet::Reading read_printer(const std::string &host, const std::shared_ptr<std::atomic<bool>> &stop, const std::vector<std::string> &heaters)
{
    Fleet::Reading reading;
    reading.has_address = true;
    U1ApiKeys::get("http://" + host + "/printer/objects/query?" + Fleet::status_query(heaters))
        .timeout_connect(3)
        .timeout_max(5)
        .on_progress([stop](Http::Progress, bool &cancel) { cancel = stop->load(); })
        .on_complete([&reading](std::string body, unsigned) {
            reading.reached = true;
            const auto doc  = nlohmann::json::parse(body, nullptr, false);
            if (!doc.is_discarded() && doc.is_object() && doc.contains("result") && doc["result"].is_object() && doc["result"].contains("status"))
                Fleet::read_status(doc["result"]["status"], reading);
        })
        // An HTTP status means something is there, though it did not answer this question.
        .on_error([&reading](std::string, std::string, unsigned status) { reading.reached = status != 0; })
        .perform_sync();
    return reading;
}

/// The printer's first enabled camera, from Moonraker's list of cameras: where it serves a still picture and
/// where its stream. Both empty when it lists none. One read request; runs on the worker thread.
std::pair<std::string, std::string> camera_addresses(const std::string &host, const std::shared_ptr<std::atomic<bool>> &stop)
{
    std::pair<std::string, std::string> found;
    U1ApiKeys::get("http://" + host + "/server/webcams/list")
        .timeout_connect(3)
        .timeout_max(5)
        .on_progress([stop](Http::Progress, bool &cancel) { cancel = stop->load(); })
        .on_complete([&found, &host](std::string body, unsigned) {
            const Fleet::CameraAddresses camera = Fleet::camera_addresses(body, host);
            found                               = {camera.snapshot, camera.stream};
        })
        .on_error([](std::string, std::string, unsigned) {})
        .perform_sync();
    return found;
}

/// One still picture from a camera, as the bytes it sent. Empty when there is none. Runs on the worker thread.
std::string camera_picture(const std::string &url, const std::shared_ptr<std::atomic<bool>> &stop)
{
    std::string bytes;
    U1ApiKeys::get(url)
        .timeout_connect(3)
        .timeout_max(5)
        .size_limit(PICTURE_MAX_BYTES)
        .on_progress([stop](Http::Progress, bool &cancel) { cancel = stop->load(); })
        .on_complete([&bytes](std::string body, unsigned) { bytes = std::move(body); })
        .on_error([](std::string, std::string, unsigned) {})
        .perform_sync();
    return bytes;
}

} // namespace

FleetPanel::FleetPanel(wxWindow *parent, OpenFn open)
    : wxScrolledWindow(parent, wxID_ANY)
    , m_open(std::move(open))
    , m_alive(std::make_shared<std::atomic<bool>>(true))
    , m_reading(std::make_shared<std::atomic<bool>>(false))
    , m_stop(std::make_shared<std::atomic<bool>>(false))
    , m_cameras(std::make_shared<std::map<std::string, Camera>>())
    , m_heater_lists(std::make_shared<std::map<std::string, std::vector<std::string>>>())
{
    SetScrollRate(0, FromDIP(12));
    auto *outer = new wxBoxSizer(wxVERTICAL);
    m_filters   = new wxBoxSizer(wxHORIZONTAL);
    outer->Add(m_filters, 0, wxEXPAND | wxLEFT | wxTOP | wxRIGHT, FromDIP(NIALook::kPad));
    m_empty = NIALook::text(this, wxEmptyString, NIALook::Role::Note);
    outer->Add(m_empty, 0, wxALL, FromDIP(NIALook::kPad));
    m_rows = new wxBoxSizer(wxVERTICAL);
    outer->Add(m_rows, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(NIALook::kPad));
    SetSizer(outer);
    m_timer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) { read_printers(); }, m_timer.GetId());
    // A heating card's glow breathes once every two seconds; the timer runs only while one shows.
    m_glow_timer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) {
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const double glow = 0.5 + 0.5 * std::sin(t * kPi); // a period of 2 s
        for (auto &[host, texts] : m_texts)
            if (texts.badge != nullptr)
                static_cast<StatusBadge *>(texts.badge)->set_glow(glow);
    }, m_glow_timer.GetId());
    on_sys_color_changed();
}

FleetPanel::~FleetPanel()
{
    m_alive->store(false);
    // The pass is told to stop and waited for, so no thread of this panel outlives it.
    m_stop->store(true);
    if (m_reader.joinable())
        m_reader.join();
    stop_streams();
}

void FleetPanel::stop_streams()
{
    // A stream gives its read up within about a second; that is not waited for on this thread.
    for (auto &stream : m_streams)
        m_retired.retire(std::move(stream.second));
    m_streams.clear();
    m_frame_pending.clear();
}

void FleetPanel::show_picture(const std::string &host, const wxImage &image)
{
    if (!image.IsOk() || image.GetWidth() <= 0 || image.GetHeight() <= 0) {
        m_snapshots.erase(host); // no picture now: an old one is not left standing
        return;
    }
    const wxSize box   = FromDIP(wxSize(PICTURE_W, PICTURE_H));
    const double scale = std::min(double(box.x) / image.GetWidth(), double(box.y) / image.GetHeight());
    wxImage &kept = m_snapshots[host];
    kept          = image.Scale(std::max(1, int(image.GetWidth() * scale)), std::max(1, int(image.GetHeight() * scale)), wxIMAGE_QUALITY_BILINEAR);
    if (const auto it = m_pictures.find(host); it != m_pictures.end())
        it->second->SetBitmap(wxBitmap(kept));
}

Fleet::Reading FleetPanel::read_status(const std::string &host, const std::shared_ptr<std::atomic<bool>> &stop,
                                      const std::vector<std::string> &heaters)
{
    return read_printer(host, stop, heaters);
}

std::vector<FleetPanel::Printer> FleetPanel::printers()
{
    std::vector<Printer> list;
    const PresetBundle  *bundle = wxGetApp().preset_bundle;
    if (bundle == nullptr)
        return list;
    const std::string selected = bundle->printers.get_edited_preset().name;
    std::set<std::string> seen;
    // The selected preset first, so that it is the card for its address when several presets share one.
    const auto add = [&](const Preset &preset, const DynamicPrintConfig &config) {
        const std::string host = config.has("print_host") ? lan_host_of(config.opt_string("print_host")) : std::string();
        const bool        is_selected = preset.name == selected;
        if (host.empty() ? !is_selected : !seen.insert(host).second)
            return;
        list.push_back({preset.name, host, is_selected});
    };
    add(bundle->printers.get_edited_preset(), bundle->printers.get_edited_preset().config);
    for (const Preset &preset : bundle->printers)
        if (preset.is_visible && !preset.is_default && preset.name != selected)
            add(preset, preset.config);
    return list;
}

void FleetPanel::read_printers()
{
    std::vector<std::string> hosts;
    for (const Printer &printer : printers())
        if (!printer.host.empty())
            hosts.push_back(printer.host);
    if (hosts.empty() || m_reading->exchange(true))
        return;
    if (m_reader.joinable())
        m_reader.join(); // the previous pass has finished: its flag was clear
    // A printer whose stream is playing needs no still picture. One whose stream ended is asked again where
    // its camera is: the address may have changed.
    std::set<std::string> playing, ended;
    for (const auto &[host, stream] : m_streams)
        if (stream->ended())
            ended.insert(host);
        else if (stream->frames() > 0)
            playing.insert(host);
    m_reader = std::thread([hosts, playing, ended, alive = m_alive, reading = m_reading, stop = m_stop, cameras = m_cameras, heater_lists = m_heater_lists, panel = this] {
        std::map<std::string, Fleet::Reading> readings;
        std::map<std::string, std::string>    pictures; // by address: the bytes of a still picture, empty for none
        std::map<std::string, std::string>    streams;  // by address: where the camera's stream is, empty for none
        for (const std::string &host : ended) {
            cameras->erase(host);
            heater_lists->erase(host);
        }
        // The printers are read side by side, eight at a time, so that one which does not answer holds up
        // nobody else's card. The camera list is touched only on this thread, before and after.
        struct Read
        {
            Fleet::Reading        reading;
            std::string           picture;
            std::optional<Camera> camera; // what is known of its camera after this read; none when it is no Moonraker printer
        };
        const auto read_one = [&stop, &playing](const std::string &host, std::optional<Camera> known, std::vector<std::string> heaters) {
            Read read;
            read.reading = read_printer(host, stop, heaters);
            // From this app's own record, not from the printer.
            read.reading.start_open = U1Jobs::unresolved(host).has_value();
            // The slicer's estimate of a job this app sent, while the printer prints its file (NIA A5).
            if (!read.reading.filename.empty() && (read.reading.print_state == "printing" || read.reading.print_state == "paused"))
                if (const std::optional<U1Jobs::Job> job = U1Jobs::find(host, read.reading.filename))
                    read.reading.job_estimate_s = PrintEvidence::parse_duration(job->origin.estimated_time);
            // A still picture from the printer's camera, when it answers as a Moonraker printer and lists one.
            // The list is asked for once; a printer that was away is asked again when it is back.
            if (!read.reading.moonraker || stop->load())
                return read;
            if (!known) {
                const auto found = camera_addresses(host, stop);
                known            = Camera{found.first, found.second};
            }
            read.camera = known;
            if (!known->snapshot.empty() && playing.count(host) == 0 && !stop->load())
                read.picture = camera_picture(known->snapshot, stop);
            return read;
        };
        for (size_t first = 0; first < hosts.size() && !stop->load(); first += 8) {
            std::vector<std::pair<std::string, std::future<Read>>> batch;
            for (size_t i = first; i < std::min(hosts.size(), first + 8); ++i) {
                const auto known = cameras->find(hosts[i]);
                const auto camera = known == cameras->end() ? std::optional<Camera>() : std::optional<Camera>(known->second);
                const auto listed  = heater_lists->find(hosts[i]);
                const std::vector<std::string> heaters = listed == heater_lists->end() ? std::vector<std::string>() : listed->second;
                // When no thread can be had the printer is read here, one after another, as before.
                try {
                    batch.emplace_back(hosts[i], std::async(std::launch::async, read_one, hosts[i], camera, heaters));
                } catch (const std::system_error &) {
                    batch.emplace_back(hosts[i], std::async(std::launch::deferred, read_one, hosts[i], camera, heaters));
                }
            }
            for (auto &[host, pending] : batch) {
                Read read;
                // A read that threw is a printer that was not read; the others are not lost with it.
                try {
                    read = pending.get();
                } catch (const std::exception &) {
                    read.reading.has_address = true;
                }
                if (read.camera) {
                    (*cameras)[host] = *read.camera;
                    streams.emplace(host, read.camera->stream);
                } else if (read.reading.moonraker == false)
                    cameras->erase(host);
                // The heaters the printer lists now are asked for at the next read; one it no longer lists is not.
                // Without a list in this answer the next read asks for the first nozzle and the bed, and the list again.
                if (!read.reading.available_heaters.empty())
                    (*heater_lists)[host] = read.reading.available_heaters;
                else
                    heater_lists->erase(host);
                pictures.emplace(host, std::move(read.picture));
                readings.emplace(host, std::move(read.reading));
            }
        }
        // The panel joins this thread before it goes, so the application is still there for this call.
        if (!stop->load())
            wxGetApp().CallAfter([alive, panel, readings = std::move(readings), pictures = std::move(pictures), streams = std::move(streams)] {
                if (!alive->load() || wxGetApp().is_closing() || !panel->m_timer.IsRunning())
                    return;
                for (const auto &[host, one] : readings)
                    panel->m_readings[host] = one;
                // The camera streams: one per printer that lists one, started here and dropped when the printer
                // is away, lists another address, or the stream ended (it is then started again).
                for (auto it = panel->m_streams.begin(); it != panel->m_streams.end();) {
                    const auto wanted = streams.find(it->first);
                    if (wanted == streams.end() || wanted->second.empty() || wanted->second != it->second->url() || it->second->ended()) {
                        panel->m_frame_pending.erase(it->first);
                        panel->m_retired.retire(std::move(it->second));
                        it = panel->m_streams.erase(it);
                    } else
                        ++it;
                }
                for (const auto &entry : streams) {
                    // Named, not bound: the lambdas below take the address, and a bound name cannot be captured before C++20.
                    const std::string &host = entry.first, &url = entry.second;
                    if (url.empty() || panel->m_streams.count(host) != 0)
                        continue;
                    auto pending = std::make_shared<std::atomic<bool>>(false);
                    panel->m_frame_pending[host] = pending;
                    panel->m_streams[host] = std::make_unique<MjpegStream>(url, [alive, panel, host, pending](std::string jpeg) {
                        // On the stream's thread. One picture at a time travels to the main thread.
                        if (pending->exchange(true))
                            return;
                        wxGetApp().CallAfter([alive, panel, host, pending, jpeg = std::move(jpeg)] {
                            pending->store(false);
                            if (!alive->load() || wxGetApp().is_closing() || panel->m_streams.count(host) == 0)
                                return;
                            wxImage image;
                            {
                                wxLogNull            quiet;
                                wxMemoryInputStream bytes(jpeg.data(), jpeg.size());
                                image.LoadFile(bytes, wxBITMAP_TYPE_JPEG);
                            }
                            if (!image.IsOk())
                                return; // a damaged picture is skipped; the last good one stays
                            const bool had = panel->m_snapshots.count(host) != 0;
                            panel->show_picture(host, image);
                            if (!had)
                                panel->rebuild(false); // the card gets its picture window
                        });
                    });
                }
                // Still pictures, for the printers whose stream is not playing.
                for (const auto &[host, bytes] : pictures) {
                    const auto stream = panel->m_streams.find(host);
                    if (stream != panel->m_streams.end() && !stream->second->ended() && stream->second->frames() > 0)
                        continue;
                    wxImage image;
                    if (!bytes.empty()) {
                        wxLogNull            quiet; // a camera may send something that is no picture
                        wxMemoryInputStream stream_of(bytes.data(), bytes.size());
                        image.LoadFile(stream_of, wxBITMAP_TYPE_ANY);
                    }
                    panel->show_picture(host, image);
                }
                panel->rebuild(false);
            });
        reading->store(false);
    });
}

void FleetPanel::update_glow()
{
    bool any = false;
    for (const auto &[host, texts] : m_texts)
        any = any || (texts.badge != nullptr && static_cast<StatusBadge *>(texts.badge)->look() == Fleet::Look::Heating);
    // Only while a heating card shows and this side is shown; a steady glow when motion is off (NIAMotion::allowed()).
    const bool run = any && m_timer.IsRunning() && NIAMotion::allowed();
    if (run && !m_glow_timer.IsRunning())
        m_glow_timer.Start(80);
    else if (!run && m_glow_timer.IsRunning())
        m_glow_timer.Stop();
    if (any && !run)
        for (auto &[host, texts] : m_texts)
            if (texts.badge != nullptr)
                static_cast<StatusBadge *>(texts.badge)->set_glow(1.);
}

void FleetPanel::set_active(bool active)
{
    if (active) {
        rebuild(false);
        read_printers();
        m_timer.Start(REFRESH_MS);
    } else {
        m_timer.Stop();
        m_glow_timer.Stop();
        stop_streams(); // no camera is read while the list does not show
    }
}

void FleetPanel::reload()
{
    rebuild(true);
    if (m_timer.IsRunning())
        read_printers();
}

void FleetPanel::on_sys_color_changed()
{
    // The cards are built anew for the theme; NIALook::retheme() at the end of rebuild() sets the panel's own colours.
    rebuild(true);
}

void FleetPanel::rebuild(bool force)
{
    const bool dark = wxGetApp().dark_mode();
    struct Row
    {
        Printer        printer;
        bool           read = false;
        Fleet::Reading reading;
        Fleet::Verdict verdict;
        Fleet::Look    look = Fleet::Look::Offline;
    };
    std::vector<Row> rows;
    for (const Printer &printer : printers()) {
        Row row;
        row.printer = printer;
        if (printer.host.empty()) {
            row.read    = true;
            row.verdict = Fleet::classify(row.reading); // no address
        } else if (const auto it = m_readings.find(printer.host); it != m_readings.end()) {
            row.read    = true;
            row.reading = it->second;
            row.verdict = Fleet::classify(row.reading);
            row.look    = Fleet::look(row.reading, row.verdict);
        }
        rows.push_back(std::move(row));
    }
    // A printer not read yet is listed after those that were, in the Offline group until its answer is known.
    std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        const int ka = a.read ? int(a.verdict.band) : int(Fleet::Band::NotMonitored) + 1;
        const int kb = b.read ? int(b.verdict.band) : int(Fleet::Band::NotMonitored) + 1;
        return ka != kb ? ka < kb : a.printer.name < b.printer.name;
    });

    std::string shown = std::string(dark ? "dark" : "light") + "|" + std::to_string(m_filter);
    for (const Row &row : rows)
        shown += "|" + row.printer.name + ":" + row.printer.host + ":" + (row.printer.selected ? "s" : "") + ":" + (row.read ? "r" : "") + ":" +
                 std::to_string(int(row.verdict.band)) + ":" + std::to_string(int(row.verdict.reason)) + ":" + row.reading.filename + ":" +
                 std::to_string(int(std::lround(row.reading.progress * 100.))) + ":" + row.reading.print_state + ":" + row.reading.firmware_message +
                 (m_snapshots.count(row.printer.host) != 0 ? ":pic" : "") + ":" + std::to_string(int(row.look)) + ":" +
                 heaters_key(row.reading);
    if (!force && shown == m_shown)
        return;
    m_shown = shown;
    // The same cards in the same order: only their detail lines changed (a file name, how far a print is).
    // They are written in place, so a card and the picture playing on it are not built anew every few seconds.
    std::string layout = std::string(dark ? "dark" : "light") + "|" + std::to_string(m_filter);
    for (const Row &row : rows)
        layout += "|" + row.printer.name + ":" + row.printer.host + ":" + (row.printer.selected ? "s" : "") + ":" + (row.read ? "r" : "") + ":" +
                  std::to_string(int(row.verdict.band)) + ":" + std::to_string(int(row.verdict.reason)) + (m_snapshots.count(row.printer.host) != 0 ? ":pic" : "") +
                  ":" + std::to_string(int(row.look)) +
                  // a detail line that gains or loses a line (another heater given a target) needs the card laid out again
                  ":" + std::to_string(row.read ? detail(row.reading, row.verdict, row.printer.host).Freq('\n') : 0);
    if (!force && layout == m_layout) {
        for (const Row &row : rows)
            if (const auto it = m_texts.find(row.printer.host); it != m_texts.end() && it->second.detail != nullptr && row.read) {
                const wxString text = detail(row.reading, row.verdict, row.printer.host);
                if (it->second.detail->GetLabel() != text)
                    it->second.detail->SetLabel(text);
                if (it->second.badge != nullptr)
                    static_cast<StatusBadge *>(it->second.badge)->set(row.look, row.reading.progress);
            }
        update_glow();
        Layout();
        return;
    }
    m_layout = layout;

    // The filters carry the number of printers in each group. Offline also holds what is not monitored or not read yet.
    const auto group = [](const Row &row) {
        return !row.read || row.verdict.band == Fleet::Band::NotMonitored ? int(Fleet::Band::Offline) : int(row.verdict.band);
    };
    int counts[4] = {0, 0, 0, 0};
    for (const Row &row : rows)
        ++counts[group(row)];
    Freeze();
    m_filters->Clear(true);
    m_filter_buttons.clear();
    const auto add_filter = [&](int filter, const wxString &text) {
        auto *button = NIALook::button(this, text, filter == m_filter);
        button->Bind(wxEVT_BUTTON, [this, filter](wxCommandEvent &) {
            // Not on the stack of the click: the rebuild destroys the button.
            wxGetApp().CallAfter([alive = m_alive, this, filter] {
                if (!alive->load())
                    return;
                m_filter = filter;
                rebuild(true);
            });
        });
        m_filters->Add(button, 0, wxRIGHT, FromDIP(NIALook::kGap));
        m_filter_buttons.push_back(button);
    };
    // TRN %1% is a number of printers.
    add_filter(-1, format_wxstr(_L("All (%1%)"), rows.size()));
    for (Fleet::Band band : {Fleet::Band::NeedsAttention, Fleet::Band::Printing, Fleet::Band::Ready, Fleet::Band::Offline})
        // TRN %1% is a group of printers such as "Printing", %2% the number of printers in it.
        add_filter(int(band), format_wxstr(_L("%1% (%2%)"), band_name(band), counts[int(band)]));

    // Beside the filters: a printer is added as a printer preset with its address.
    m_filters->AddStretchSpacer(1);
    auto *add_printer = NIALook::button(this, _L("Add printer"));
    add_printer->SetToolTip(_L("Searches the local network for printers, or takes an address you type, and makes a printer preset of your own with it."));
    add_printer->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        // Not on the stack of the click: the dialog is modal and the rebuild destroys the button.
        wxGetApp().CallAfter([alive = m_alive, this] {
            if (!alive->load())
                return;
            AddPrinterDialog dialog(this);
            if (dialog.ShowModal() == wxID_OK && alive->load())
                reload();
        });
    });
    m_filters->Add(add_printer, 0);
    m_filter_buttons.push_back(add_printer);

    m_rows->Clear(true);
    m_pictures.clear();
    m_texts.clear();
    int listed = 0;
    for (const Row &row : rows) {
        if (m_filter >= 0 && group(row) != m_filter)
            continue;
        ++listed;
        // One raised card per printer (NIALook::card): its state, the camera picture, the name and what is read, Open.
        StaticBox  *card = NIALook::card(this);
        wxBoxSizer *body = NIALook::body(card);
        auto       *line = new wxBoxSizer(wxHORIZONTAL);
        // A printer that needs a person, or whose print is done, is marked along the card's edge as well.
        // (A plain window, not a panel: retheme() leaves its colour alone.)
        if (row.read && (row.look == Fleet::Look::NeedsYou || row.look == Fleet::Look::Done)) {
            auto *edge = new wxWindow(card, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(4, -1)));
            edge->SetBackgroundColour(look_colour(row.look, dark));
            line->Add(edge, 0, wxEXPAND | wxRIGHT, FromDIP(NIALook::kGap));
        }
        auto *text  = new wxBoxSizer(wxVERTICAL);
        auto *state = new wxBoxSizer(wxVERTICAL);
        auto *badge = new StatusBadge(card, dark);
        badge->SetBackgroundColour(NIATheme::surface_raised(dark)); // the card's own tone, which the badge is drawn on
        badge->set(row.read ? row.look : Fleet::Look::Offline, row.reading.progress);
        state->Add(badge, 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, FromDIP(NIALook::kSmall));
        NIALook::Role state_role = NIALook::Role::Note;
        if (row.read)
            switch (row.look) {
            case Fleet::Look::NeedsYou: state_role = NIALook::Role::Danger; break;
            case Fleet::Look::Printing: state_role = NIALook::Role::Body; break;
            case Fleet::Look::Heating: state_role = NIALook::Role::Warn; break;
            case Fleet::Look::Done:
            case Fleet::Look::Ready: state_role = NIALook::Role::Good; break;
            case Fleet::Look::Offline: break;
            }
        state->Add(NIALook::text(card, row.read ? look_name(row.look) : _L("Reading…"), state_role), 0, wxALIGN_CENTER_HORIZONTAL);
        state->SetMinSize(FromDIP(110), -1);
        line->Add(state, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(NIALook::kPad));
        m_texts[row.printer.host].badge = badge;
        // The camera's last still picture, for a printer that has one.
        if (const auto shot = m_snapshots.find(row.printer.host); shot != m_snapshots.end()) {
            auto *picture = new wxStaticBitmap(card, wxID_ANY, wxBitmap(shot->second));
            picture->SetToolTip(_L("The printer's camera, while this list shows."));
            line->Add(picture, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(NIALook::kPad));
            m_pictures[row.printer.host] = picture;
        }

        text->Add(NIALook::text(card, from_u8(row.printer.name), NIALook::Role::Heading), 0, wxBOTTOM, FromDIP(NIALook::kSmall));
        wxString where = row.printer.host.empty() ? wxString() : from_u8(row.printer.host);
        if (row.printer.selected)
            where += (where.empty() ? wxString() : wxString::FromUTF8("  ·  ")) + _L("Selected for slicing");
        if (!where.empty())
            text->Add(NIALook::text(card, where, NIALook::Role::Note), 0, wxBOTTOM, FromDIP(NIALook::kSmall));
        if (row.read) {
            auto *detail_text = NIALook::text(card, detail(row.reading, row.verdict, row.printer.host), NIALook::Role::Body);
            text->Add(detail_text, 0);
            m_texts[row.printer.host].detail = detail_text;
        } else
            m_texts[row.printer.host].detail = nullptr;
        line->Add(text, 1, wxALIGN_CENTER_VERTICAL);

        auto *open = NIALook::button(card, _L("Open"));
        open->SetToolTip(_L("Shows this printer on the Monitor side. The printer selected for slicing stays as it is."));
        open->Enable(!row.printer.host.empty());
        open->Bind(wxEVT_BUTTON, [this, host = row.printer.host, name = row.printer.name](wxCommandEvent &) {
            // Not on the stack of the click: opening leaves this side.
            wxGetApp().CallAfter([alive = m_alive, this, host, name] {
                if (alive->load() && m_open)
                    m_open(host, name);
            });
        });
        line->Add(open, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(NIALook::kPad));
        body->Add(line, 1, wxEXPAND);
        m_rows->Add(card, 0, wxEXPAND | wxTOP, FromDIP(NIALook::kGap));
    }
    update_glow();
    BOOST_LOG_TRIVIAL(warning) << "Printers side: " << rows.size() << " cards";
    m_empty->SetLabel(rows.empty() ? _L("No printer has an address yet. Press Add printer, or enter an address in a printer's Connection settings.") :
                      listed == 0  ? _L("No printer is in this group.") : wxString());
    m_empty->Wrap(FromDIP(560));
    m_empty->Show(listed == 0);
    wxGetApp().UpdateDarkUIWin(this);
    NIALook::retheme(this);
    Thaw();
    FitInside();
    Layout();
}

} // namespace Slic3r::GUI
